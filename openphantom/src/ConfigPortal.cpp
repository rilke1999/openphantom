// SPDX-License-Identifier: MIT
#include "ConfigPortal.h"
#include "Memory.h"
#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <lwip/tcpip.h>
#include <ping/ping_sock.h>
#include <algorithm>

static constexpr char     NVS_NS[]   = "openphantom";
static constexpr char     SETUP_AP[] = "OpenPhantom-setup";
static constexpr char     HOST[]     = "openphantom";
// After a restart without signing off, an access point may refuse us for some seconds
// because it still counts the old connection. So: several attempts, not one long one.
static constexpr uint32_t JOIN_MS  = 10000;     // for one attempt
static constexpr int      ATTEMPTS = 3;         // before the setup network opens
static constexpr uint32_t RETRY_MS = 60000;     // between attempts while the setup network is open
static constexpr uint32_t LOST_MS  = 60000;     // without the network, until the setup network opens

static constexpr uint32_t PING_MS  = 20000;     // between two signs of life
static constexpr uint32_t SILENT   = 3;         // this many missing in a row: join again
static constexpr int      WEAK_DBM = -70;
static constexpr uint32_t SEARCH_MS = 15000;    // longest search
static constexpr uint32_t BETTER_MS = 60000;    // with a weak signal: look for a stronger access point. The
static constexpr uint32_t BETTER_MAX_MS = 3600000;  // first time earlier, then ever more rarely, up to this
static constexpr int      BETTER_DB = 12;       // so much stronger is worth changing for

// After every change of mode. 11 dBm is enough for a room and spares the supply;
// more only where the router is far away.
static void setPower(bool far = false) { WiFi.setTxPower(far ? WIFI_POWER_17dBm : WIFI_POWER_11dBm); }

static bool pingRouter(int count, esp_ping_callbacks_t cb) {
    esp_ping_config_t c = ESP_PING_DEFAULT_CONFIG();
    c.target_addr.type = IPADDR_TYPE_V4; c.target_addr.u_addr.ip4.addr = (uint32_t)WiFi.gatewayIP();
    c.count = count; c.interval_ms = 300; c.timeout_ms = 2000;
    esp_ping_handle_t h;
    return esp_ping_new_session(&c, &cb, &h) == ESP_OK && esp_ping_start(h) == ESP_OK;
}
static uint32_t endPing(esp_ping_handle_t h, uint32_t* sent = nullptr) {
    uint32_t got = 0;
    if (sent) esp_ping_get_profile(h, ESP_PING_PROF_REQUEST, sent, sizeof *sent);
    esp_ping_get_profile(h, ESP_PING_PROF_REPLY, &got, sizeof got);
    esp_ping_delete_session(h);
    return got;
}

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
    WiFi.onEvent([this](arduino_event_id_t, arduino_event_info_t) { found_ = true; }, ARDUINO_EVENT_WIFI_SCAN_DONE);
    // The library would take the first access point it finds, not the strongest
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);

    if (!ssid_.length()) { openSetup(); return; }
    WiFi.mode(WIFI_STA);
    state_ = State::Joining;
    join();
}

void ConfigPortal::join() {
    WiFi.begin(ssid_.c_str(), pass_.c_str());
    setPower(true);                             // until we know how far away the router is
    trying_ = true;
    since_ = millis();
}

void ConfigPortal::openSetup() {
    WiFi.setAutoReconnect(false);               // its searching would disturb the setup network
    if (ssid_.length()) WiFi.disconnect();
    WiFi.mode(WIFI_AP_STA);                     // the second half is for searching
    WiFi.softAP(SETUP_AP);
    setPower();
    dns_.setErrorReplyCode(DNSReplyCode::NoError);
    dns_.start(53, "*", WiFi.softAPIP());
    state_ = State::Setup;
    trying_ = false;
    since_ = changedAt_ = millis();
    search();                                   // so that the list is there when the page opens
    Serial.printf("Network: setup network '%s', http://%s%s%s\n", SETUP_AP, WiFi.softAPIP().toString().c_str(),
                  error_ ? ", because: " : "", error_ ? error_.load() : "");
}

void ConfigPortal::joined() {
    if (state_ == State::Setup) { dns_.stop(); WiFi.mode(WIFI_STA); }
    setPower(WiFi.RSSI() < WEAK_DBM);
    WiFi.setAutoReconnect(true);
    state_ = State::Online;
    trying_ = false;
    error_ = nullptr;
    pingAt_ = betterAt_ = changedAt_ = millis(); silent_ = 0; compare_ = false;
    Serial.printf("Network: %s as '%s', signal %d dBm, access point %s\n", WiFi.localIP().toString().c_str(), hostname_.c_str(),
                  (int)WiFi.RSSI(), WiFi.BSSIDstr().c_str());
    // With an IPv6 address too, "openphantom.local" is found at once: computers and
    // phones ask for both kinds and wait 5 seconds for one that is not there. Here and
    // not earlier: it fails while the interface is still coming up.
    if (!WiFi.enableIpV6()) Serial.println("Network: no IPv6 address, finding the board by name will be slow");
    if (!named_ && MDNS.begin(hostname_.c_str())) { MDNS.addService("http", "tcp", 80); named_ = true; }
}

void ConfigPortal::tick(bool motorsRun) {
    const uint32_t now = millis();
    online_ = ssid_.length() && WiFi.status() == WL_CONNECTED;
    if (motorsRun) { if (state_ == State::Setup) dns_.processNextRequest(); return; }
    if (searching_) {
        if (found_) { collect(WiFi.scanComplete()); searching_ = false; }
        else if (now - searchAt_ > SEARCH_MS) searching_ = false;
    } else if (searchWanted_ && !trying_ && now - changedAt_ > 500) {    // the interface needs a moment after a change
        startSearch(now);
    }
    switch (state_.load()) {
    case State::Joining:
        if (online_) { joined(); since_ = now; }
        else if (now - since_ > JOIN_MS) {
            if (++attempt_ < ATTEMPTS) { WiFi.disconnect(); join(); } else openSetup();
        }
        break;
    case State::Online:                         // the WiFi library reconnects by itself
        if (online_) { since_ = now; askRouter(now); lookForBetter(now); }
        else if (now - since_ > LOST_MS) openSetup();
        break;
    case State::Setup: {
        dns_.processNextRequest();
        if (!ssid_.length() || searching_) break;
        const bool used = WiFi.softAPgetStationNum() > 0;       // then leave the setup network alone
        if (online_) { if (!used) { joined(); since_ = now; } }
        else if (trying_) { if (now - since_ > JOIN_MS) { WiFi.disconnect(); trying_ = false; since_ = now; } }
        else if (!used && now - since_ > RETRY_MS) join();
        break;
    }
    }
}

// Not with WiFi.scanNetworks(): next to an open network of our own the search takes
// longer than the library allows for, and its results are thrown away.
void ConfigPortal::startSearch(uint32_t now) {
    searchWanted_ = false;
    WiFi.scanDelete();
    found_ = false;
    wifi_scan_config_t c = {};                  // all channels, default times
    searching_ = esp_wifi_scan_start(&c, /*block=*/false) == ESP_OK;
    searchAt_ = now;
}

void ConfigPortal::collect(int found) {
    std::vector<Network> l;
    for (int i = 0; i < found; i++) {           // -1, -2: no result, keep the old list
        const String name = WiFi.SSID(i);
        if (!name.length() || name == SETUP_AP) continue;
        auto same = std::find_if(l.begin(), l.end(), [&](const Network& n) { return n.ssid == name; });
        if (same == l.end()) l.push_back({name, WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
        else same->signal = std::max(same->signal, (int)WiFi.RSSI(i));
    }
    std::sort(l.begin(), l.end(), [](const Network& a, const Network& b) { return a.signal > b.signal; });
    if (l.size() > 20) l.resize(20);
    WiFi.scanDelete();
    setPower(state_ == State::Online && WiFi.RSSI() < WEAK_DBM);
    if (found >= 0) { std::lock_guard<std::mutex> g(listLock_); list_.swap(l); }
}

void ConfigPortal::joinAgain() {
    WiFi.disconnect();
    attempt_ = 0;
    join();
    state_ = State::Joining;
}

// Joined a distant access point because the near one was not to be had at the time?
void ConfigPortal::lookForBetter(uint32_t now) {
    if (now - betterAt_ < betterWait_ || searching_ || searchWanted_) return;
    const int here = WiFi.RSSI();
    if (here >= WEAK_DBM) { betterAt_ = now; return; }
    if (!compare_) { compare_ = true; search(); return; }    // look first, compare when that is done
    compare_ = false; betterAt_ = now;
    for (const Network& n : networks())
        if (n.ssid == ssid_ && n.signal >= here + BETTER_DB) {
            Serial.printf("Network: changing to a stronger access point, %d instead of %d dBm\n", n.signal, here);
            betterWait_ = betterWait_ < BETTER_MS ? BETTER_MS : min(betterWait_ * 2, BETTER_MAX_MS);
            joinAgain();
            return;
        }
}

// A router that no longer hears us does not say so; WiFi.status() stays "connected".
void ConfigPortal::askRouter(uint32_t now) {
    if (now - pingAt_ < PING_MS) return;
    pingAt_ = now;
    if (answers_) { answersPings_ = true; silent_ = 0; }
    else if (pings_ && answersPings_) silent_++;
    pings_ = 0; answers_ = 0;
    if (silent_ >= SILENT) {
        Serial.println("Network: the router does not answer any more, joining again");
        joinAgain();
        return;
    }
    esp_ping_callbacks_t cb = {};
    cb.cb_args = this;
    cb.on_ping_end = [](esp_ping_handle_t h, void* me) {
        auto* p = static_cast<ConfigPortal*>(me);
        p->answers_ += endPing(h); p->pings_ += 1;
    };
    if (!pingRouter(1, cb)) silent_++;          // out of memory: joining again gives some back
}

void ConfigPortal::report() {
    wifi_ap_record_t ap = {}; wifi_ps_type_t ps = WIFI_PS_NONE; int8_t power = 0;
    const bool known = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
    esp_wifi_get_ps(&ps); esp_wifi_get_max_tx_power(&power);
    Serial.printf("state=%d status=%d ip=%s router=%s error=%s\n", (int)state_.load(), (int)WiFi.status(),
                  WiFi.localIP().toString().c_str(), WiFi.gatewayIP().toString().c_str(), error_ ? error_.load() : "-");
    Serial.printf("signal=%d dBm channel=%d security=%d power_save=%d tx=%.1f dBm\n", known ? ap.rssi : 0, ap.primary, (int)ap.authmode, (int)ps, power / 4.0);
    Serial.printf("heap free=%u lowest=%u largest=%u\n", (unsigned)freeMemory(), (unsigned)lowestMemory(), (unsigned)largestMemory());
    // Does the network task still take work?
    static std::atomic<bool> alive; alive = false;
    const err_t e = tcpip_try_callback([](void*) { alive = true; }, nullptr);
    delay(300);
    Serial.printf("network task: %s\n", e != ERR_OK ? "queue full" : alive ? "running" : "STUCK");

    esp_ping_callbacks_t cb = {};
    cb.on_ping_end = [](esp_ping_handle_t h, void*) {
        uint32_t sent = 0; const uint32_t got = endPing(h, &sent);
        Serial.printf("router answered %u of %u pings\n", (unsigned)got, (unsigned)sent);
    };
    if (!pingRouter(5, cb)) Serial.println("no memory for a ping");
}

void ConfigPortal::saveWifi(const String& ssid, const String& pass, const String& host) {
    prefs_.putString("wifi_ssid", ssid);
    prefs_.putString("wifi_pass", pass);
    prefs_.putString("hostname", host.length() ? host : String(HOST));
}

void ConfigPortal::leave() { WiFi.setAutoReconnect(false); WiFi.disconnect(); delay(100); }

void ConfigPortal::forget() {
    prefs_.begin(NVS_NS, false);                // in Bluetooth mode nobody has opened it yet
    prefs_.clear();
    esp_wifi_restore();                         // earlier versions left a copy with the WiFi library
}
