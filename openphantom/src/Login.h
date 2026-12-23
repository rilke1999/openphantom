// SPDX-License-Identifier: MIT
// ============================================================================
//  Login.h: the optional password for the web page and the REST API
// ----------------------------------------------------------------------------
//  HTTP digest login with the fixed user name "phantom". Stored is not the
//  password but the hash that digest login works with. The connection itself is
//  not encrypted (see docs/REST.md).
//
//  Not every browser can log in on a WebSocket, so for the event stream a
//  logged-in page asks for a ticket: good once, for 30 seconds.
//  Used from the web server's task only.
// ============================================================================
#pragma once
#include "ConfigPortal.h"
#include "Digest.h"
#include <ESPAsyncWebServer.h>

class Login {
public:
    static constexpr const char* USER  = "phantom";
    static constexpr const char* REALM = "OpenPhantom";
    static constexpr const char* EVENTS = "/api/v1/events";

    explicit Login(ConfigPortal& net) : net_(net) {}
    void begin() { hash_ = net_.loginHash(); }

    bool required() const { return hash_.length() > 0; }
    static bool acceptable(const String& password);      // 8 to 63 printable characters
    void setPassword(const String& password);            // empty: no login

    bool allowed(AsyncWebServerRequest* r);
    void refuse(AsyncWebServerRequest* r);
    String ticket();

private:
    ConfigPortal& net_;
    String hash_;
    Nonces nonces_;
    struct Ticket { String text; uint32_t since = 0; } tickets_[4];
    int  next_ = 0;
    bool stale_ = false;                                  // right password, used-up answer

    bool answered(AsyncWebServerRequest* r);
    bool takeTicket(const String& t);
};
