// SPDX-License-Identifier: MIT
// ============================================================================
//  LowPoint.h: when free memory was at its lowest, and what the board was doing
// ----------------------------------------------------------------------------
//  The system only remembers how little was left, not when. note() is called very
//  often: about every 20 ms, and after each request. So a dip is noted a moment
//  after it has happened, with what goes on then. Logic only, tested on a computer.
// ============================================================================
#pragma once
#include <stdint.h>
#include <string.h>

struct LowPoint {
    struct Now {
        uint32_t    lowest;             // since the start, as the system says
        uint32_t    largest;            // largest free piece at this moment
        uint32_t    ms;
        const char* doing;              // idle, moving...; a constant
        bool        engine;             // Simon thinks
        uint8_t     viewers, requests;  // event streams that are open, requests being answered
        const char* path;               // of the last request
    };
    uint32_t    bytes = UINT32_MAX, largest = 0, ms = 0;
    const char* doing = "";
    bool        engine = false;
    uint8_t     viewers = 0, requests = 0;
    char        path[40] = "";

    // True if it is a new low
    bool note(const Now& n) {
        if (n.lowest >= bytes) return false;
        bytes = n.lowest; largest = n.largest; ms = n.ms; doing = n.doing; engine = n.engine;
        viewers = n.viewers; requests = n.requests;
        strncpy(path, n.path ? n.path : "", sizeof path - 1); path[sizeof path - 1] = 0;
        return true;
    }
};
