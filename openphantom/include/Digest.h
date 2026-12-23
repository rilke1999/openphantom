// SPDX-License-Identifier: MIT
// ============================================================================
//  Digest.h: reading an HTTP digest login, and letting each answer count once
// ----------------------------------------------------------------------------
//  With digest login (RFC 7616) the browser never sends the password. The board
//  hands out a random number, the nonce, and the browser answers with a hash of
//  password, nonce, address and a counter that rises with every request. Whoever
//  listens in could send a recorded answer again; so every counter value is
//  accepted only once.
//
//  Plain C++ without Arduino: tested on the desktop (test/native).
// ============================================================================
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

// The value of one field of an Authorization header, without its quotes. False
// if it is missing, too long, or there twice.
inline bool digestField(const char* h, const char* name, char* out, size_t size) {
    int found = 0;
    while (*h) {
        while (*h == ' ' || *h == ',') h++;
        const char* key = h;
        while (*h && *h != '=' && *h != ',') h++;
        if (*h != '=') continue;
        const size_t len = (size_t)(h++ - key);
        const bool quoted = *h == '"';
        if (quoted) h++;
        const char* value = h;
        while (*h && (quoted ? *h != '"' : *h != ',')) h++;
        if (len == strlen(name) && !strncmp(key, name, len)) {
            const size_t n = (size_t)(h - value);
            if (n >= size) return false;
            memcpy(out, value, n); out[n] = 0;
            found++;
        }
        if (quoted && *h) h++;
    }
    return found == 1;
}

// The nonces handed out, each with the counter values already used. Browsers send
// requests side by side, so a value may arrive up to 31 places late.
class Nonces {
public:
    static constexpr int COUNT = 16;

    const char* add(const uint32_t random[4]) {
        // Replace one that nobody has logged in with, before one that is in use:
        // requests without a login must not push out those who have one.
        int at = 0;
        for (int i = 1; i < COUNT; i++) {
            const Entry &a = e_[i], &b = e_[at];
            if ((a.max > 0) != (b.max > 0) ? a.max == 0 : a.age < b.age) at = i;
        }
        Entry& e = e_[at];
        snprintf(e.text, sizeof e.text, "%08x%08x%08x%08x", (unsigned)random[0], (unsigned)random[1], (unsigned)random[2], (unsigned)random[3]);
        e.max = 0; e.seen = 0; e.age = ++clock_;
        return e.text;
    }
    // Call only when the answer itself was right. False: unknown nonce, or used before.
    bool use(const char* nonce, uint32_t counter) {
        if (!*nonce || !counter) return false;
        for (Entry& e : e_) {
            if (strcmp(e.text, nonce)) continue;
            if (counter > e.max) {
                const uint32_t up = counter - e.max;
                e.seen = up < 32 ? e.seen << up | 1u : 1u;
                e.max = counter;
            } else {
                const uint32_t back = e.max - counter;
                if (back >= 32 || (e.seen >> back & 1u)) return false;
                e.seen |= 1u << back;
            }
            e.age = ++clock_;
            return true;
        }
        return false;
    }

private:
    struct Entry { char text[33] = ""; uint32_t max = 0, seen = 0, age = 0; };
    Entry e_[COUNT];
    uint32_t clock_ = 0;
};
