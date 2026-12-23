// SPDX-License-Identifier: MIT
// ============================================================================
//  Sensors.h — piece-detection matrix (reed/hall grid via multiplexers)
// ----------------------------------------------------------------------------
//  Reads the 10x10 occupancy grid into a bitmap and offers simple change
//  detection. The exact mux addressing order is board-specific; the scan()
//  below follows the vendor wiring (8-bit group select + 16-bit line select,
//  four data lines read in parallel). Verify the index mapping against the
//  stock serial dump, which prints the live matrix with the start position
//  (black on ranks 1-2, white on 7-8, outer ring empty).
// ============================================================================
#pragma once
#include "config.h"

// Occupancy of the whole 10x10 board. [rank][file], true = piece present.
struct Matrix {
    bool cell[BOARD_N][BOARD_N] = {{false}};

    bool operator==(const Matrix& o) const {
        for (int r = 0; r < BOARD_N; r++)
            for (int f = 0; f < BOARD_N; f++)
                if (cell[r][f] != o.cell[r][f]) return false;
        return true;
    }
    int count() const {
        int n = 0;
        for (int r = 0; r < BOARD_N; r++)
            for (int f = 0; f < BOARD_N; f++) n += cell[r][f] ? 1 : 0;
        return n;
    }
};

// A detected change between two scans (one square that appeared or vanished).
struct CellChange { int file; int rank; bool nowOccupied; };

class Sensors {
public:
    void begin();

    // Read the full grid once (blocking; a scan is well under a millisecond).
    Matrix scan(bool corners = false);   // corners: only homing uses them

    // Battery and charger, through the auxiliary multiplexer (docs/BATTERY.md).
    struct Power { int lowest; bool wall, charging, charged; };   // lowest: ADC count, -1 = cannot be read
    Power readPower();

    // Every select address with the four data lines, unmapped. For working out
    // the wiring during bring-up.
    void printRaw();

    // Compare two matrices; fills `out` (up to `max`) and returns the count.
    static int diff(const Matrix& a, const Matrix& b, CellChange* out, int max);

    // Health heuristics used by /selftest (mirrors the stock checks):
    //  - with the board empty, every cell must read off (ghost/stuck detection);
    //  - a populated board should report ~32 pieces (warn < 24, fail if too many).
    static bool looksHealthy(const Matrix& m, int& piecesDetected);

private:
    // Select one group/line on the muxes and read the four quadrant data pins.
    void selectAddress(uint8_t group8, uint8_t line16);
};