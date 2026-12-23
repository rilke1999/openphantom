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
//  Network, host name and login hash are stored in NVS.
// ============================================================================
#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <atomic>

class ConfigPortal {
public:
    void begin();                            // returns at once
    void tick();                             // from loop()

    bool   online() const { return online_; }                 // joined the stored network
    bool   isAccessPoint() const { return state_ == State::Setup; }
    const String& hostname() const { return hostname_; }
    const String& ssid() const { return ssid_; }              // empty: none stored
    const char* error() const { return error_; }              // why joining failed, or nullptr

    void saveWifi(const String& ssid, const String& pass, const String& host);   // used from the next start on
    String loginHash() { return prefs_.getString("login", ""); }
    void   saveLoginHash(const String& h) { prefs_.putString("login", h); }
    void   forget();                         // erase all of it

private:
    enum class State : uint8_t { Joining, Online, Setup };
    Preferences prefs_;
    String  ssid_, pass_, hostname_;
    std::atomic<State> state_{State::Setup};
    std::atomic<bool> online_{false};
    std::atomic<const char*> error_{nullptr};
    bool     trying_ = false, named_ = false;
    uint32_t since_ = 0;

    void join();
    void openSetup();
    void joined();
};
