// SPDX-License-Identifier: MIT
// ============================================================================
//  Console.h — bring-up commands over USB (115200 baud, one command per line)
// ----------------------------------------------------------------------------
//  For working on the board with only the cable. Type `help`. Commands go
//  through MotionCore's queue like all others, so safe mode applies here too.
// ============================================================================
#pragma once
#include "ConfigPortal.h"
#include "MotionCore.h"
#include "Settings.h"

class Console {
public:
    Console(MotionCore& core, Settings& s, ConfigPortal& net) : core_(core), settings_(s), net_(net) {}
    void begin();          // before the motion task starts
    void (*radioReport)() = nullptr;    // "net" in Bluetooth mode, where there is no WiFi
    void tick();           // from loop()
private:
    MotionCore& core_;
    Settings&   settings_;
    ConfigPortal& net_;
    char        line_[80];
    size_t      len_ = 0;
    uint32_t    id_ = 900000;      // apart from the ids handed out over REST
    void run(char* line);
};
