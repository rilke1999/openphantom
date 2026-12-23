// SPDX-License-Identifier: MIT
// ============================================================================
//  Settings.h — tunable values, stored in NVS, described by one table
// ----------------------------------------------------------------------------
//  Every value has a name, a title, a range and a default. The REST endpoint
//  /config and the web form are generated from the table, so a new setting
//  needs one line in Settings.cpp and nothing else.
//  Reading is safe from any task (aligned 32-bit values).
// ============================================================================
#pragma once
#include <Arduino.h>
#include <Preferences.h>

enum class Set : uint8_t {
    StepsPerSquare, Speed, HoldCurrent, StallJump, CentreAfterHome, InvertA, InvertB, FlipRanks,
    EngineOn, EngineSide, EngineMillis,
    Count
};

struct SettingDef { const char* key; const char* title; const char* group; int32_t min, max, preset; };

class Settings {
public:
    void begin();
    int32_t get(Set id) const { return values_[(int)id]; }
    bool    set(Set id, int32_t v);                    // false if out of range

    static constexpr int count() { return (int)Set::Count; }
    static const SettingDef& def(int i);
    static int find(const char* key);                  // -1 if unknown

    void    forget() { prefs_.clear(); }               // defaults from the next start on

    // Values owned by somebody else (engine settings), stored by name.
    int32_t loadExtra(const char* key, int32_t preset) { return prefs_.getInt(key, preset); }
    void    saveExtra(const char* key, int32_t v) { prefs_.putInt(key, v); }

private:
    Preferences prefs_;
    volatile int32_t values_[(int)Set::Count] = {0};
};
