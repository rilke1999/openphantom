// SPDX-License-Identifier: MIT
#include "Settings.h"
#include "config.h"

// Same order as enum Set. Keys: at most 15 characters (NVS limit), never renamed.
static const SettingDef DEFS[] = {
    { "steps_per_sq",  "Steps per square (at 32 microsteps)", "motion", 1000, 16000, (int32_t)STEPS_PER_SQUARE },
    { "max_speed",     "Top speed (1/32 steps per second)",   "motion", 200, 24000, 10000 },
    { "accel",         "Acceleration (1/32 steps per s2)",    "motion", 500, 80000, 20000 },
    { "current_slow",  "Current, slow tier (mA)",             "motion", 100, 1000,  DRIVE_TIERS[SPEED_SLOW].rms_mA },
    { "current_mid",   "Current, mid tier (mA)",              "motion", 100, 1000,  DRIVE_TIERS[SPEED_MID].rms_mA },
    { "current_fast",  "Current, fast tier (mA)",             "motion", 100, 1000,  DRIVE_TIERS[SPEED_FAST].rms_mA },
    { "hold_current",  "Holding current (mA)",                "motion", 50,  600,   TMC_HOLD_mA },
    { "home_speed",    "Homing speed (1/32 steps per second)","homing", 400, 16000, HOMING_SEEK_SPEED },
    { "sgthrs",        "StallGuard threshold",                "homing", 1,   255,   HOMING_SGTHRS },
    { "backoff_steps", "Back-off from the stop (1/32 steps)", "homing", 0,   2000,  HOMING_BACKOFF },
    { "invert_a",      "Reverse motor A",                     "wiring", 0,   1,     0 },
    { "invert_b",      "Reverse motor B",                     "wiring", 0,   1,     0 },
    { "flip_ranks",    "Sensor row 1 is rank 8",              "wiring", 0,   1,     0 },
    { "engine_on",     "Engine plays",                        "engine", 0,   1,     0 },
    { "engine_side",   "Engine colour (0 white, 1 black)",    "engine", 0,   1,     1 },
    { "engine_ms",     "Engine time per move (ms)",           "engine", 50,  600000, 3000 },
};
static_assert(sizeof DEFS / sizeof DEFS[0] == (size_t)Set::Count, "one line per setting");

const SettingDef& Settings::def(int i) { return DEFS[i]; }

int Settings::find(const char* key) {
    for (int i = 0; i < count(); i++) if (!strcmp(DEFS[i].key, key)) return i;
    return -1;
}
void Settings::begin() {
    prefs_.begin("op_settings", /*readOnly=*/false);
    for (int i = 0; i < count(); i++) {
        const int32_t v = prefs_.getInt(DEFS[i].key, DEFS[i].preset);
        values_[i] = (v < DEFS[i].min || v > DEFS[i].max) ? DEFS[i].preset : v;
    }
}
bool Settings::set(Set id, int32_t v) {
    const SettingDef& d = DEFS[(int)id];
    if (v < d.min || v > d.max) return false;
    if (values_[(int)id] != v) { values_[(int)id] = v; prefs_.putInt(d.key, v); }
    return true;
}
