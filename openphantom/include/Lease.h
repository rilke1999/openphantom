// SPDX-License-Identifier: MIT
// ============================================================================
//  Lease.h: one client has the board for a short time, the others only watch
// ----------------------------------------------------------------------------
//  A courtesy between the programs of one owner, not a protection: that is the
//  password. Ends by its time alone, unless it is renewed or given back. While
//  nobody has the board, everybody may do everything.
//  Knows no clock and no lock: `now` is millis(), and the caller guards it.
// ============================================================================
#pragma once
#include <stdint.h>
#include <string.h>

class Lease {
public:
    static constexpr int MIN_S = 5, MAX_S = 120, USUAL_S = 30;
    static constexpr size_t NAME = 40, TOKEN = 16;                   // bytes, without the end

    enum class Got : uint8_t { Taken, Renewed, TakenOver, Held, NoName };

    // Shown to people, so nothing invisible in it
    static bool goodName(const char* s) {
        if (!s || !*s || strlen(s) > NAME) return false;
        for (; *s; s++) if ((unsigned char)*s < 32 || *s == 127) return false;
        return true;
    }

    // fresh: the token to give out if the board changes hands. Whoever had it last and is late gets it
    // back under the old token, as long as nobody else has had it meanwhile.
    Got ask(const char* name, const char* token, bool take, int seconds, uint32_t now, const char* fresh) {
        const bool runs = held(now), mine = isMine(token);
        if (!mine && runs && !take) return Got::Held;
        if (!mine && !goodName(name)) return Got::NoName;
        if (!mine) { copy(name_, name, NAME); copy(token_, fresh, TOKEN); }
        until_ = now + (uint32_t)seconds * 1000; seconds_ = seconds; on_ = true;
        return !runs ? Got::Taken : mine ? Got::Renewed : Got::TakenOver;
    }
    // False if somebody else has it
    bool release(const char* token, uint32_t now) {
        if (held(now) && !isMine(token)) return false;
        on_ = false; token_[0] = 0;
        return true;
    }
    // May a command with this token pass?
    bool lets(const char* token, uint32_t now) const { return !held(now) || isMine(token); }

    bool held(uint32_t now) const { return on_ && (int32_t)(until_ - now) > 0; }
    int  left(uint32_t now) const { return held(now) ? (int)((until_ - now + 999) / 1000) : 0; }     // seconds
    int  seconds() const { return seconds_; }
    const char* name()  const { return name_; }
    const char* token() const { return token_; }

    // True once, when the time has run out
    bool ranOut(uint32_t now) {
        if (!on_ || held(now)) return false;
        on_ = false;
        return true;
    }

private:
    bool isMine(const char* t) const { return t && token_[0] && !strcmp(t, token_); }
    static void copy(char* to, const char* from, size_t most) { strncpy(to, from, most); to[most] = 0; }

    bool     on_ = false;
    uint32_t until_ = 0;
    int      seconds_ = 0;
    char     name_[NAME + 1] = "", token_[TOKEN + 1] = "";
};
