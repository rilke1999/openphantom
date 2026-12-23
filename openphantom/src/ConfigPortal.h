// SPDX-License-Identifier: MIT
// ============================================================================
//  ConfigPortal.h: joins the WiFi network, or opens the setup network
// ----------------------------------------------------------------------------
//    * With a stored network the board joins it. Starting does not wait for that.
//    * With none, or if it cannot be joined, it opens "OpenPhantom-setup", where
//      the web page is at http://192.168.4.1.
//    * It then keeps trying the stored network while nobody uses the setup
//      network: after a power cut the router often starts slower than the board.
//    * If the network is lost for a minute, the setup network opens as well.
//    * In the setup network every name leads to the board, so that a phone opens
//      the page by itself, as in a hotel.
//    * With several access points of one name it takes the strongest. Now and then
//      it asks the router for a sign of life: a router that no longer hears the
//      board does not tell it so.
//  Network, host name and login hash are stored in NVS.
// ============================================================================
#pragma once
#include <Arduino.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <atomic>
#include <mutex>
#include <vector>

class ConfigPortal {
public:
    void begin();                            // returns at once
    // From loop(). While the motors run nothing new is begun: joining or searching keeps the processor
    // so busy that the motor load cannot be read, and then the motors have to stop.
    void tick(bool motorsRun);
    bool settled() const { return state_ != State::Joining; }  // joined, or given up for now

    bool   online() const { return online_; }                 // joined the stored network
    bool   isAccessPoint() const { return state_ == State::Setup; }
    const String& hostname() const { return hostname_; }
    const String& ssid() const { return ssid_; }              // empty: none stored
    const char* error() const { return error_; }              // why joining failed, or nullptr

    // Networks nearby, strongest first. A search takes a few seconds.
    struct Network { String ssid; int signal; bool open; };
    void search() { searchWanted_ = true; }
    bool searching() const { return searchWanted_ || searching_; }
    std::vector<Network> networks() { std::lock_guard<std::mutex> l(listLock_); return list_; }

    void saveWifi(const String& ssid, const String& pass, const String& host);   // used from the next start on
    String loginHash() { return prefs_.getString("login", ""); }
    void   saveLoginHash(const String& h) { prefs_.putString("login", h); }
    void   report();                         // state and a ping to the router, on the USB console
    void   leave();                          // sign off before a restart
    void   forget();                         // erase all of it

private:
    enum class State : uint8_t { Joining, Online, Setup };
    Preferences prefs_;
    String  ssid_, pass_, hostname_;
    std::atomic<State> state_{State::Setup};
    std::atomic<bool> online_{false};
    std::atomic<const char*> error_{nullptr};
    bool     trying_ = false, named_ = false;
    uint32_t since_ = 0, changedAt_ = 0;
    DNSServer dns_;
    std::atomic<bool> searchWanted_{false}, searching_{false}, found_{false};
    uint32_t searchAt_ = 0, betterAt_ = 0, betterWait_ = 10000;
    int      attempt_ = 0;
    bool     compare_ = false;
    std::mutex listLock_;
    std::vector<Network> list_;
    // Signs of life from the router; pings_ and answers_ are counted by the ping task
    std::atomic<uint32_t> pings_{0}, answers_{0};
    uint32_t pingAt_ = 0, silent_ = 0;
    bool     answersPings_ = false;          // some routers never do

    void join();
    void openSetup();
    void joined();
    void startSearch(uint32_t now);
    void collect(int found);
    void askRouter(uint32_t now);
    void lookForBetter(uint32_t now);
    void joinAgain();
};
