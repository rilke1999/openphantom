// SPDX-License-Identifier: MIT
// ============================================================================
//  Kinematics.h — CoreXY mapping for the Phantom carriage
// ----------------------------------------------------------------------------
//  The magnet rides on a CoreXY (H-bot) gantry: two fixed stepper motors move
//  one shared belt loop, so each board axis is a *combination* of both motors.
//  This was confirmed on hardware — the stock firmware commands the motors
//  +N/-N for one axis and +N/+N for the other (tools/serial-capture.md).
//
//  Board coordinates (bx,by) are in "squares":
//     bx = file  (0..9, 0 and 9 are the outer captured-piece lane)
//     by = rank  (0..9)
//  (0,0) is the BOTTOM-LEFT corner, which homing drives to and zeroes.
//
//  CoreXY transform (belt A = motor A, belt B = motor B):
//     A = bx + by
//     B = bx - by
//  Inverse:
//     bx = (A + B) / 2
//     by = (A - B) / 2
//
//  Multiply board units by STEPS_PER_SQUARE to get motor steps. STEPS_PER_SQUARE
//  depends on belt pitch and the active microstep setting and MUST be measured
//  on the unit (jog one square, read the step delta) — see config.h.
// ============================================================================
#pragma once
#include "config.h"
#include <math.h>
#include <string.h>

namespace kinematics {

// A carriage position in continuous board units (squares), origin bottom-left.
struct BoardPos { float x; float y; };

// A pair of motor step targets (absolute, from the homed origin).
struct MotorSteps { long a; long b; };

// Convert continuous board coordinates to absolute motor step targets.
// stepsPerSquare must be given for the microstepping in use at the moment.
inline MotorSteps toMotors(const BoardPos& p, float stepsPerSquare) {
    const float a = (p.y - p.x) * stepsPerSquare;
    const float b = (p.x + p.y - 9.0f) * stepsPerSquare;     // both 0 at the board centre
    return { lroundf(a), lroundf(b) };
}

// Convert absolute motor steps back to board coordinates (useful for telemetry).
inline BoardPos toBoard(const MotorSteps& m, float stepsPerSquare) {
    const float x = 4.5f + (m.b - m.a) / (2.0f * stepsPerSquare);
    const float y = 4.5f + (m.a + m.b) / (2.0f * stepsPerSquare);
    return { x, y };
}

// Centre of a logical square (indices 0..9) in board units. Squares are unit
// sized, so the centre of square i is simply i + 0.5 ... but the stock geometry
// treats integer square coordinates as the magnet target, so we use i directly.
inline BoardPos squareCenter(int file, int rank) {
    return { static_cast<float>(file), static_cast<float>(rank) };
}

// Snap a continuous position to the nearest square centre.
inline void nearestSquare(const BoardPos& p, int& file, int& rank) {
    file = lroundf(p.x);
    rank = lroundf(p.y);
    if (file < 0) file = 0; else if (file > BOARD_N - 1) file = BOARD_N - 1;
    if (rank < 0) rank = 0; else if (rank > BOARD_N - 1) rank = BOARD_N - 1;
}

// Parse algebraic coordinates ("e2") to play-area indices (file 1..8, rank 1..8).
// Returns false if malformed or out of the 8x8 play area.
inline bool parseAlgebraic(const char* sq, int& file, int& rank) {
    if (!sq || strlen(sq) < 2) return false;
    char f = (char)tolower(sq[0]);
    char r = sq[1];
    if (f < 'a' || f > 'h' || r < '1' || r > '8') return false;
    file = (f - 'a') + 1;   // 'a' -> file 1 (col 0 is the outer lane)
    rank = (r - '1') + 1;   // '1' -> rank 1
    return true;
}

} // namespace kinematics