// SPDX-License-Identifier: MIT
// ============================================================================
//  BoardPins.h — the three pins that differ between mainboard versions
// ----------------------------------------------------------------------------
//  The mainboard exists with two pin assignments. [STOCK] They differ in what
//  GPIO 4, 18 and 36 do:
//
//      pin       version 1                    version 2
//      GPIO 18   output, held high            fourth piece-sensor line (input)
//      GPIO 36   fourth piece-sensor line     battery and charger multiplexer
//      GPIO 4    battery and charger          output, held high
//
//  Driving the wrong pin as an output works against the output of a sensor
//  multiplexer. On a version 2 board, GPIO 18 held high made the whole board
//  lose power within seconds. [LIVE] So nothing may drive GPIO 4 or 18 before
//  the version is known, and nothing drives them if it stays unknown.
//
//  The version is read as the stock firmware does it: with address 6 on the
//  battery multiplexer, a version 2 board has a steady middle voltage on
//  GPIO 36.
// ============================================================================
#pragma once
#include <stdint.h>

struct BoardPins {
    uint8_t version;        // 1 or 2; 0 = not recognised
    uint8_t sensorData4;    // fourth data line of the piece sensors
    uint8_t battery;        // output of the battery and charger multiplexer
    int8_t  power;          // held high by the stock firmware; -1 = drive nothing
};

// The only version this firmware has run on. On any other it warns: on the USB
// console, in GET /status and at the top of the web page.
constexpr uint8_t TESTED_BOARD_VERSION = 2;

// Reads the version on the first call (about 10 ms), then returns the same
// result. Call it before anything else uses these pins or the multiplexers.
const BoardPins& boardPins();

// The decision alone, for the tests: smallest and largest of several ADC counts.
inline uint8_t boardVersion(int lowest, int highest) {
    if (highest - lowest > 50) return 0;                         // floating or changing
    if (lowest >= 1750 && lowest <= 2100) return 2;
    if (lowest < 300 || lowest > 3796) return 1;
    return 0;
}
