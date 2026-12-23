// SPDX-License-Identifier: MIT
#include "ConfigPortal.h"
#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_wifi.h>

static constexpr char     NVS_NS[]   = "openphantom";
static constexpr char     SETUP_AP[] = "OpenPhantom-setup";
static constexpr char     HOST[]     = "openphantom";
static constexpr uint32_t JOIN_MS  = 20000;     // for one attempt
static constexpr uint32_t RETRY_MS = 60000;     // between attempts while the setup network is open
static constexpr uint32_t LOST_MS  = 60000;     // without the network, until the setup network opens

// After every change of mode: enough for a room, spares the supply.
static void setPower() { WiFi.setTxPower(WIFI_POWER_11dBm); }

void ConfigPortal::begin() {
    prefs_.begin(NVS_NS, /*readOnly=*/false);
    ssid_     = prefs_.getString("wifi_ssid", "");
    pass_     = prefs_.getString("wifi_pass", "");
    hostname_ = prefs_.getString("hostname", HOST);

    WiFi.persistent(false);                     // we store the network ourselves, once
    WiFi.setHostname(hostname_.c_str());
    WiFi.onEvent([this](arduino_event_id_t, arduino_event_info_t info) {
        switch (info.wifi_sta_disconnected.reason) {
            case WIFI_REASON_ASSOC_LEAVE: break;            // our own doing
            case WIFI_REASON_NO_AP_FOUND: error_ = "network_not_found"; break;
            case WIFI_REASON_AUTH_EXPIRE: case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_HANDSHAKE_TIMEOUT: case WIFI_REASON_AUTH_FAIL: error_ = "wifi_password_refused"; break;
            default: error_ = "not_joined";
        }
    }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);

    if (!ssid_.length()) { openSetup(); return; }
    WiFi.mode(WIFI_STA);
    state_ = State::Joining;
    join();
}

void ConfigPortal::join() {
    WiFi.begin(ssid_.c_str(), pass_.c_str());
    setPower();
    trying_ = true;
    since_ = millis();
}

void ConfigPortal::openSetup() {
    WiFi.setAutoReconnect(false);               // its searching would disturb the setup network
    if (ssid_.length()) WiFi.disconnect();
    WiFi.mode(ssid_.length() ? WIFI_AP_STA : WIFI_AP);
    WiFi.softAP(SETUP_AP);
    setPower();
    state_ = State::Setup;
    trying_ = false;
    since_ = millis();
    Serial.printf("Network: setup network '%s', http://%s%s%s\n", SETUP_AP, WiFi.softAPIP().toString().c_str(),
                  error_ ? ", because: " : "", error_ ? error_.load() : "");
}

void ConfigPortal::joined() {
    if (state_ == State::Setup) { WiFi.mode(WIFI_STA); setPower(); }
    WiFi.setAutoReconnect(true);
    state_ = State::Online;
    error_ = nullptr;
    Serial.printf("Network: %s as '%s'\n", WiFi.localIP().toString().c_str(), hostname_.c_str());
    if (!named_ && MDNS.begin(hostname_.c_str())) { MDNS.addService("http", "tcp", 80); named_ = true; }
}

void ConfigPortal::tick() {
    const uint32_t now = millis();
    online_ = ssid_.length() && WiFi.status() == WL_CONNECTED;
    switch (state_.load()) {
    case State::Joining:
        if (online_) { joined(); since_ = now; }
        else if (now - since_ > JOIN_MS) openSetup();
        break;
    case State::Online:                         // the WiFi library reconnects by itself
        if (online_) since_ = now;
        else if (now - since_ > LOST_MS) openSetup();
        break;
    case State::Setup: {
        if (!ssid_.length()) break;
        const bool used = WiFi.softAPgetStationNum() > 0;       // then leave the setup network alone
        if (online_) { if (!used) { joined(); since_ = now; } }
        else if (trying_) { if (now - since_ > JOIN_MS) { WiFi.disconnect(); trying_ = false; since_ = now; } }
        else if (!used && now - since_ > RETRY_MS) join();
        break;
    }
    }
}

void ConfigPortal::saveWifi(const String& ssid, const String& pass, const String& host) {
    prefs_.putString("wifi_ssid", ssid);
    prefs_.putString("wifi_pass", pass);
    prefs_.putString("hostname", host.length() ? host : String(HOST));
}

void ConfigPortal::forget() {
    prefs_.clear();
    esp_wifi_restore();                         // earlier versions left a copy with the WiFi library
}
