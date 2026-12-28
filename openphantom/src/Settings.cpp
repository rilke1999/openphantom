// SPDX-License-Identifier: MIT
#include "Settings.h"
#include "config.h"

// Same order as enum Set. Keys: at most 15 characters (NVS limit), never renamed.
static const SettingDef DEFS[] = {
    { "steps_per_sq",  "Steps per square (at 32 microsteps)", "motion", 1000, 16000, (int32_t)STEPS_PER_SQUARE },
    { "speed",         "Speed (1 silent to 5 blitz)",           "motion", SPEED_MIN, SPEED_MAX, SPEED_DEFAULT },
    { "hold_current",  "Current between moves (mA)",            "motion", 50,  600,   TMC_REST_mA },
    { "stall_jump",    "Load change that means a collision",    "motion", 20,  500,   STALL_JUMP },
    { "home_start",    "Home by itself after switching on",   "motion", 0,   1,     1 },
    { "centre_home",   "Centre after homing (0 no, 1 unseen pieces, 2 all)", "motion", 0, 2, 2 },
    { "invert_a",      "Reverse motor A",                     "wiring", 0,   1,     0 },
    { "invert_b",      "Reverse motor B",                     "wiring", 0,   1,     0 },
    { "flip_ranks",    "Sensor row 1 is rank 8",              "wiring", 0,   1,     0 },
    { "turned",        "White sits at the far end (0 no, 1 yes)",      "board",  0, 1, 0 },
    { "sound",         "Sound (0 off, 1 quiet, 3 loud)",       "board",  0,   3,     2 },
    { "king_show",     "The king shakes in check and leaves when mated",   "board",  0, 1, 1 },
    { "promote",       "Pawn promoted by hand (0 a person swaps it, the motors bring 1 queen, 2 rook, 3 bishop, 4 knight)", "board", 0, 4, 0 },
    { "correct",       "The motors put a wrong move back",    "board",  0, 1, 0 },
    { "find_move",     "Look for a piece put down where no sensor sees it, after so many seconds (0 never)", "board", 0, 60, 8 },
    { "coach",         "Simon warns after a blunder and waits 20 s", "board", 0, 1, 0 },
    { "engine_on",     "Engine plays",                        "engine", 0,   1,     0 },
    { "engine_side",   "Engine colour (0 white, 1 black)",    "engine", 0,   1,     1 },
    { "engine_ms",     "Engine time per move (ms)",           "engine", 50,  600000, 5000 },
    { "radio",         "Radio (0 WiFi, 1 Bluetooth for the original app)", "radio", 0, 1, 0 },
    { "radio_log",     "Copy Bluetooth messages to the USB console",       "radio", 0, 1, 1 },
};
static constexpr uint32_t EXTRAS = 1u << 31;
static_assert((int)Set::Count < 31, "one bit each in changed_");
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
    if (values_[(int)id] != v) { values_[(int)id] = v; changed_ |= 1u << (int)id; }
    return true;
}
void Settings::saveExtra(const char* key, int32_t v) {
    xSemaphoreTake(lock_, portMAX_DELAY);
    bool known = false;
    for (Extra& e : extras_) if (e.key == key) { e.value = v; known = true; }
    if (!known) extras_.push_back({ key, v });
    xSemaphoreGive(lock_);
    changed_ |= EXTRAS;
}
void Settings::flush() {
    if (!changed_) return;
    const uint32_t c = changed_.exchange(0);
    for (int i = 0; i < count(); i++) if (c >> i & 1) prefs_.putInt(DEFS[i].key, values_[i]);
    if (!(c & EXTRAS)) return;
    xSemaphoreTake(lock_, portMAX_DELAY);
    const std::vector<Extra> list = std::move(extras_);
    extras_.clear();
    xSemaphoreGive(lock_);
    for (const Extra& e : list) prefs_.putInt(e.key.c_str(), e.value);
}
void Settings::forget() {
    xSemaphoreTake(lock_, portMAX_DELAY); extras_.clear(); xSemaphoreGive(lock_);
    changed_ = 0;
    prefs_.clear();
}
