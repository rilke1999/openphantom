// SPDX-License-Identifier: MIT
#include "ConfigPortal.h"
#include <WiFi.h>

static constexpr char NVS_NS[] = "openphantom";

bool ConfigPortal::begin() {
    prefs_.begin(NVS_NS, /*readOnly=*/false);
    ssid_     = prefs_.getString("wifi_ssid", "");
    pass_     = prefs_.getString("wifi_pass", "");
    hostname_ = prefs_.getString("hostname", "openphantom");

    WiFi.setHostname(hostname_.c_str());
    if (ssid_.length() && connectSTA(15000)) {
        apMode_ = false;
        return true;
    }
    startAP();
    apMode_ = true;
    return false;
}

bool ConfigPortal::connectSTA(uint32_t timeoutMs) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid_.c_str(), pass_.c_str());
    WiFi.setTxPower(WIFI_POWER_11dBm);
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) delay(200);
    return WiFi.status() == WL_CONNECTED;
}

void ConfigPortal::startAP() {
    // Open the setup AP; the web UI lets the user enter real credentials.
    WiFi.mode(WIFI_AP);
    WiFi.softAP("OpenPhantom-setup");
    WiFi.setTxPower(WIFI_POWER_11dBm);     // enough for a room, spares the supply
    // (A captive-portal DNS redirect can be added here if desired.)
}

void ConfigPortal::saveWifi(const String& ssid, const String& pass, const String& host) {
    prefs_.putString("wifi_ssid", ssid);
    prefs_.putString("wifi_pass", pass);
    prefs_.putString("hostname", host.length() ? host : "openphantom");
    // Caller decides when to restart; a reboot applies the new network cleanly.
}

uint32_t ConfigPortal::getU32(const char* key, uint32_t def) { return prefs_.getUInt(key, def); }
void     ConfigPortal::setU32(const char* key, uint32_t val) { prefs_.putUInt(key, val); }
