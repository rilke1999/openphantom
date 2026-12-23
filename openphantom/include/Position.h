// SPDX-License-Identifier: MIT
// ============================================================================
//  Position.h: which piece stands where, taken ones included, and how to get from one
//  position to another, one piece at a time
// ----------------------------------------------------------------------------
//  For whoever knows the pieces: the Bluetooth mode between games, and the change of sides
//  in WiFi mode. Plain C++ without Arduino, tested on the desktop (test/native).
// ============================================================================
#pragma once
#include <stdint.h>
#include <string.h>
#include <string>

namespace pieces {

// What stands where; 0 = nothing. at[rank][file]
struct Position {
    char at[10][10] = {};

    // 100 characters, file by file, each from rank 9 down to rank 0
    bool fromMatrix(const char* t) {
        Position p;
        for (int i = 0; i < 100; i++) {
            if (!t[i] || !strchr(".KQRBNPkqrbnp", t[i])) return false;
            p.at[9 - i % 10][i / 10] = t[i] == '.' ? 0 : t[i];
        }
        *this = p;
        return true;
    }
    std::string matrix() const {
        std::string s(100, '.');
        for (int i = 0; i < 100; i++) if (const char c = at[9 - i % 10][i / 10]) s[i] = c;
        return s;
    }
    // Only the first field of a FEN counts
    bool fromFen(const char* t) {
        Position p; int r = 8, f = 1;
        for (; *t && *t != ' '; t++) {
            if (*t == '/') { if (f != 9 || --r < 1) return false; f = 1; }
            else if (*t >= '1' && *t <= '8') { f += *t - '0'; if (f > 9) return false; }
            else if (strchr("KQRBNPkqrbnp", *t) && f <= 8) p.at[r][f++] = *t;
            else return false;
        }
        if (r != 1 || f != 9) return false;
        *this = p;
        return true;
    }
    std::string fen() const {
        std::string s;
        for (int r = 8; r >= 1; r--) {
            int gap = 0;
            for (int f = 1; f <= 8; f++) {
                if (!at[r][f]) { gap++; continue; }
                if (gap) s += (char)('0' + gap);
                gap = 0; s += at[r][f];
            }
            if (gap) s += (char)('0' + gap);
            if (r > 1) s += '/';
        }
        return s;
    }
    // The same pieces, seen from the other end of the board
    Position turned() const {
        Position p;
        for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) p.at[9 - r][9 - f] = at[r][f];
        return p;
    }
    uint64_t squares() const {                         // bit 0 = a1
        uint64_t b = 0;
        for (int i = 0; i < 64; i++) if (at[i / 8 + 1][i % 8 + 1]) b |= 1ULL << i;
        return b;
    }
};

// The next piece to carry on the way from `now` to `goal`; false if there is none left.
// The nearest piece that can go straight to a free square of its kind. If there is none, one
// that blocks such a square, or that nobody wants, goes to the lane. `seen` is what the
// sensors say: pieces in the lane that `now` does not know are in the way too.
inline bool nextCarry(const Position& now, const Position& goal, const bool seen[10][10], int& ff, int& fr, int& tf, int& tr) {
    int best = 1000;
    for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) {
        const char p = now.at[r][f];
        if (!p || p == goal.at[r][f]) continue;
        for (int q = 1; q <= 8; q++) for (int g = 1; g <= 8; g++) {
            const int d = (g - f) * (g - f) + (q - r) * (q - r);
            if (goal.at[q][g] == p && !now.at[q][g] && d < best) { best = d; ff = f; fr = r; tf = g; tr = q; }
        }
    }
    if (best < 1000) return true;
    for (int r = 1; r <= 8; r++) for (int f = 1; f <= 8; f++) {
        if (!now.at[r][f] || now.at[r][f] == goal.at[r][f]) continue;
        for (int q = 0; q < 10; q++) for (int g = 0; g < 10; g++) {
            if ((q % 9 && g % 9) || (q % 9 == 0 && g % 9 == 0) || now.at[q][g] || seen[q][g]) continue;    // no magnet reaches the corners
            const int d = (g - f) * (g - f) + (q - r) * (q - r);
            if (d < best) { best = d; ff = f; fr = r; tf = g; tr = q; }
        }
    }
    return best < 1000;
}

} // namespace pieces
