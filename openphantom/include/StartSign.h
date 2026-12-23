// SPDX-License-Identifier: MIT
// ============================================================================
//  StartSign.h: pieces on the four middle squares choose the radio at start
// ----------------------------------------------------------------------------
//  Read once after power on, before a radio is chosen:
//    two of d4 e4 d5 e5   Bluetooth, for the original app
//    all four             WiFi, with web page and Simon. Three count as four: pawns put down by hand
//                         often stand too far off the middle for one of the sensors
//    anything else        as last time
//
//  Ranks 3 to 6 must be empty otherwise, so that a board switched on in the middle of a
//  game stays in its mode. After one move each (1. e4 e5) that is not enough: there, two
//  pawns stand in the middle, and just their home squares are empty. That is a game too.
//  So for Bluetooth take two that stand side by side, d4 and e4.
//
//  The pieces are pawns that were pushed there. Once the board has homed, the motors put
//  them back (signPawns).
// ============================================================================
#pragma once
#include "Position.h"

enum class StartSign : unsigned char { None, Bluetooth, WiFi };

// seen[rank][file], 1 to 8; 0 and 9 are the lane and do not count
inline StartSign startSign(const bool seen[10][10]) {
    int middle = 0, between = 0, home = 0;
    for (int f = 1; f <= 8; f++) {
        for (int r = 3; r <= 6; r++) {
            if (!seen[r][f]) continue;
            if ((r == 4 || r == 5) && (f == 4 || f == 5)) middle++; else between++;
        }
        for (int r : { 1, 2, 7, 8 }) home += seen[r][f];
    }
    if (between) return StartSign::None;
    if (middle >= 3) return StartSign::WiFi;
    if (middle != 2) return StartSign::None;
    if (home == 30) for (int white : { 4, 5 }) for (int black : { 4, 5 })
        if (seen[4][white] && seen[5][black] && !seen[2][white] && !seen[7][black]) return StartSign::None;
    return StartSign::Bluetooth;
}

// Where everything stands if the pieces in the middle are the pawns that are missing at home.
// False if they are not: then nobody knows what to put where, and nothing should move.
inline bool signPawns(const bool seen[10][10], pieces::Position& now) {
    pieces::Position p; p.fromFen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR");
    int white = 0, black = 0, middle = 0;
    for (int f = 1; f <= 8; f++) {
        for (int r : { 1, 8 }) if (!seen[r][f]) return false;
        if (!seen[2][f]) { white++; p.at[2][f] = 0; }
        if (!seen[7][f]) { black++; p.at[7][f] = 0; }
    }
    for (int r : { 4, 5 }) for (int f : { 4, 5 }) middle += seen[r][f];
    if (middle == 3 && white + black == 4) middle = 4;                          // one is not seen, but it is there
    if (!middle || white + black != middle) return false;
    // From rank 4 upwards, white ones first
    for (int r : { 4, 5 }) for (int f : { 4, 5 }) if (seen[r][f] || middle == 4) p.at[r][f] = white-- > 0 ? 'P' : 'p';
    now = p;
    return true;
}
