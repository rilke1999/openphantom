// SPDX-License-Identifier: MIT
// ============================================================================
//  ConfigPortal.h — WiFi provisioning + persisted settings (NVS)
// ----------------------------------------------------------------------------
//  Loads settings from NVS and brings up networking:
//    * if station credentials exist and connect, we join that network;
//    * otherwise we fall back to a SoftAP ("OpenPhantom-setup") so the user can
//      open the web UI and enter WiFi details.
//  Tunable calibration values (StallGuard, currents, maxBattery...) also live in
//  NVS and default to the constants in config.h when unset.
// ============================================================================
#pragma once
#include <Arduino.h>
#include <Preferences.h>

class ConfigPortal {
public:
    // Load NVS, attempt STA connect, else start the setup AP. Returns true if
    // joined a real network (false means we are in SoftAP setup mode).
    bool begin();

    String hostname() const { return hostname_; }
    bool   isAccessPoint() const { return apMode_; }

    // Persist WiFi credentials and reconnect on next boot (or immediately).
    void saveWifi(const String& ssid, const String& pass, const String& host);

    // Generic settings access (used by the /config and /calibrate endpoints).
    uint32_t getU32(const char* key, uint32_t def);
    void     setU32(const char* key, uint32_t val);

private:
    Preferences prefs_;
    String  ssid_, pass_, hostname_ = "openphantom";
    bool    apMode_ = false;

    bool connectSTA(uint32_t timeoutMs);
    void startAP();
};
