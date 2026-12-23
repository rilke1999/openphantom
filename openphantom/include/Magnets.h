// SPDX-License-Identifier: MIT
// ============================================================================
//  Magnets.h — the four electromagnets on the carriage and what each can reach
// ----------------------------------------------------------------------------
//  The carriage cannot reach the whole board, so it carries four magnets, each
//  beside its centre. To hold a piece at P with magnet m, the carriage centre
//  must stand at P + offset(m). Only one magnet is ever switched on.
//
//  Millimetres from the board centre, x towards the h-file, y towards rank 8.
//  Offsets and limits: the maker's published firmware [VENDOR]. The offsets of
//  magnets 1 and 2 match the positions the stock 3.x firmware prints. [LIVE]
//
//  Plain C++ without Arduino, so test/native runs it on a desktop.
// ============================================================================
#pragma once

namespace magnets {

constexpr float SQUARE_MM = 50.0f;

struct Magnet { float dx, dy; float left, right, bottom, top; };   // limits: of the held piece

constexpr Magnet MAGNET[4] = {
    {  20.58f,   0.00f, -225, 182, -192, 197 },
    {  10.54f, -39.96f, -214, 192, -152, 234 },
    { -25.42f,   0.00f, -178, 228, -192, 197 },
    {  10.54f,  39.96f, -214, 192, -234, 152 },
};

// Squares (0..9, lane included) to millimetres.
constexpr float mm(float square) { return (square - 4.5f) * SQUARE_MM; }

inline bool reaches(int m, float x, float y) {      // m = 0..3; x, y in squares
    const Magnet& g = MAGNET[m];
    return mm(x) >= g.left && mm(x) <= g.right && mm(y) >= g.bottom && mm(y) <= g.top;
}
// False only in the corners of the outer lane.
inline bool reachable(float x, float y) {
    for (int m = 0; m < 4; m++) if (reaches(m, x, y)) return true;
    return false;
}
// One magnet reaches both ends, and so all of the straight way between them. Around the
// corners of the lane there are places that can be reached, but not from one another.
inline bool carries(float x, float y, float tx, float ty) {
    for (int m = 0; m < 4; m++) if (reaches(m, x, y) && reaches(m, tx, ty)) return true;
    return false;
}

} // namespace magnets
