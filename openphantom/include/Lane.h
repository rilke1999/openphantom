// SPDX-License-Identifier: MIT
// ============================================================================
//  Lane.h: which taken piece stands where in the lane around the board
// ----------------------------------------------------------------------------
//  The sensors only tell that something is there. But a piece that has just been taken and a
//  lane square that has just been filled belong together, no matter whether the magnet or
//  a hand has put it there, and a hand may do it before it moves the own piece. If more than one
//  square comes into question, or the piece is beside the board, it stays unknown.
//  Plain C++ without Arduino, tested on the desktop (test/native).
// ============================================================================
#pragma once
#include "Position.h"

// A place by its name: "e4", and in the lane "+3" beside h3, "-5" beside a5, "c+" behind c8, "f-" below f1.
// The four corners are not places for a piece.
inline bool parsePlace(const char* sq, int& file, int& rank) {
    if (!sq || strlen(sq) != 2) return false;
    const char f = (char)(sq[0] >= 'A' && sq[0] <= 'H' ? sq[0] + 32 : sq[0]), r = sq[1];
    file = f == '-' ? 0 : f == '+' ? 9 : f >= 'a' && f <= 'h' ? f - 'a' + 1 : -1;
    rank = r == '-' ? 0 : r == '+' ? 9 : r >= '1' && r <= '8' ? r - '0' : -1;
    return file >= 0 && rank >= 0 && (file % 9 || rank % 9);
}

class Lane {
public:
    // A new game: whatever stands in the lane now is not known
    void reset(const bool seen[10][10]) { known_ = pieces::Position(); taken_ = 0; remember(seen); }
    // A move has been made. `piece` is the one it takes, 0 = none.
    void moved(char piece, const bool seen[10][10]) {
        // The answer can come before anybody has looked: what a hand has taken off lies there already
        if (taken_) look(seen);
        if (!piece) { if (!taken_) remember(seen); return; }
        if (taken_) remember(seen);                    // the one before was never found
        taken_ = piece;
        look(seen);
    }
    // The motors have put a piece here
    void put(char piece, int f, int r) { known_.at[r][f] = piece; before_[r][f] = true; }
    // Whenever nothing moves: what the sensors see
    void look(const bool seen[10][10]) {
        int f = 0, r = 0, n = 0;
        for (int q = 0; q < 10; q++) for (int g = 0; g < 10; g++) {
            if (q % 9 && g % 9) continue;
            if (!seen[q][g]) { known_.at[q][g] = 0; before_[q][g] = false; }
            else if (!before_[q][g] && !known_.at[q][g]) { n++; f = g; r = q; }
        }
        if (!taken_ || n != 1) return;
        known_.at[r][f] = taken_; taken_ = 0;
        remember(seen);
    }
    // The motors have rearranged the pieces and know where they have put them
    void settle(const pieces::Position& p, const bool seen[10][10]) {
        for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) {
            if (r % 9 && f % 9) continue;
            if (!seen[r][f]) known_.at[r][f] = 0; else if (p.at[r][f]) known_.at[r][f] = p.at[r][f];
        }
        taken_ = 0; remember(seen);
    }
    bool has(char piece) const { for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) if (known_.at[r][f] == piece) return true; return false; }
    // The other way round, when White changes ends
    void turn() {
        known_ = known_.turned();
        bool b[10][10];
        for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) b[9 - r][9 - f] = before_[r][f];
        memcpy(before_, b, sizeof b);
    }
    char at(int f, int r) const { return known_.at[r][f]; }
    // The lane's known pieces, added to a position
    void addTo(pieces::Position& p) const { for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) if (!(r % 9 && f % 9)) p.at[r][f] = known_.at[r][f]; }

private:
    pieces::Position known_;
    bool before_[10][10] = {};                         // stood there before the last capture
    char taken_ = 0;                                   // looked for in the lane
    void remember(const bool seen[10][10]) { memcpy(before_, seen, sizeof before_); }
};
