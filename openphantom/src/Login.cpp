// SPDX-License-Identifier: MIT
#include "Login.h"
#include <MD5Builder.h>

static constexpr uint32_t TICKET_MS = 30000;

static String md5(const String& s) {
    MD5Builder m; m.begin(); m.add(s); m.calculate();
    return m.toString();
}

bool Login::acceptable(const String& p) {
    if (p.length() < 8 || p.length() > 63) return false;
    for (char c : p) if (c < ' ' || c > '~') return false;   // browsers encode others differently
    return true;
}

void Login::setPassword(const String& p) {
    hash_ = p.length() ? md5(String(USER) + ':' + REALM + ':' + p) : String();
    net_.saveLoginHash(hash_);
    for (Ticket& t : tickets_) t.text = "";
}

bool Login::allowed(AsyncWebServerRequest* r) {
    stale_ = false;
    if (!required()) return true;
    if (r->url() == EVENTS && r->hasParam("ticket") && takeTicket(r->getParam("ticket")->value())) return true;
    return r->authType() == AsyncAuthType::AUTH_DIGEST && answered(r);
}

bool Login::answered(AsyncWebServerRequest* r) {
    const char* h = r->authChallenge().c_str();
    char user[16], nonce[40], uri[160], nc[12], cnonce[128], qop[8], response[40];
    if (!digestField(h, "username", user, sizeof user) || !digestField(h, "nonce", nonce, sizeof nonce) ||
        !digestField(h, "uri", uri, sizeof uri) || !digestField(h, "nc", nc, sizeof nc) ||
        !digestField(h, "cnonce", cnonce, sizeof cnonce) || !digestField(h, "qop", qop, sizeof qop) ||
        !digestField(h, "response", response, sizeof response)) return false;
    if (strcmp(user, USER) || strcmp(qop, "auth")) return false;

    // The answer must be for this very address, not one recorded for another
    String path(uri);
    const int query = path.indexOf('?');
    if (query >= 0) path = path.substring(0, query);
    if (path != r->url()) return false;

    const String want = md5(hash_ + ':' + nonce + ':' + nc + ':' + cnonce + ':' + qop + ':' + md5(String(r->methodToString()) + ':' + uri));
    if (!want.equalsIgnoreCase(response)) return false;
    if (nonces_.use(nonce, strtoul(nc, nullptr, 16))) return true;
    stale_ = true;                                        // the browser tries again by itself
    return false;
}

void Login::refuse(AsyncWebServerRequest* r) {
    uint32_t random[4];
    for (uint32_t& x : random) x = esp_random();
    auto* reply = r->beginResponse(401, "application/json",
        String("{\"error\":\"login_required\",\"code\":401,\"detail\":\"user name: ") + USER + "\"}");
    reply->addHeader("WWW-Authenticate", String("Digest realm=\"") + REALM + "\", qop=\"auth\", algorithm=MD5, nonce=\"" +
        nonces_.add(random) + "\"" + (stale_ ? ", stale=true" : ""));
    r->send(reply);
}

String Login::ticket() {
    char t[33];
    snprintf(t, sizeof t, "%08x%08x%08x%08x", (unsigned)esp_random(), (unsigned)esp_random(), (unsigned)esp_random(), (unsigned)esp_random());
    Ticket& slot = tickets_[next_];
    next_ = (next_ + 1) % 4;
    slot.text = t; slot.since = millis();
    return slot.text;
}

bool Login::takeTicket(const String& s) {
    for (Ticket& t : tickets_) {
        if (!t.text.length() || t.text != s) continue;
        t.text = "";
        return millis() - t.since < TICKET_MS;
    }
    return false;
}
