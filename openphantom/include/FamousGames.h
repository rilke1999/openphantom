// SPDX-License-Identifier: MIT
// ============================================================================
//  FamousGames.h: the games of the show (sculpture mode), numbered as the app does
// ----------------------------------------------------------------------------
//  Only the moves, four characters each: from and to. A fifth, a letter, is a promotion.
// ============================================================================
#pragma once

namespace famous {

struct Game { const char* who; const char* moves; };

// The app counts from 1
static const Game GAMES[] = {
    // 37 half-moves
    { "Deep Blue - Garry Kasparov, 1997",
      "e2e4c7c6d2d4d7d5b1c3d5e4c3e4b8d7e4g5g8f6f1d3e7e6g1f3h7h6g5e6d8e7e1g1f7e6d3g6e8d8c1f4b7b5"
      "a2a4c8b7f1e1f6d5f4g3d8c8a4b5c6b5d1d3b7c6g6f5e6f5e1e7f8e7c2c4" },
    // 81 half-moves
    { "Robert James Fischer - Boris Spassky, 1972",
      "c2c4e7e6g1f3d7d5d2d4g8f6b1c3f8e7c1g5e8g8e2e3h7h6g5h4b7b6c4d5f6d5h4e7d8e7c3d5e6d5a1c1c8e6"
      "d1a4c7c5a4a3f8c8f1b5a7a6d4c5b6c5e1g1a8a7b5e2b8d7f3d4e7f8d4e6f7e6e3e4d5d4f2f4f8e7e4e5c8b8"
      "e2c4g8h8a3h3d7f8b2b3a6a5f4f5e6f5f1f5f8h7c1f1e7d8h3g3a7e7h2h4b8b7e5e6b7c7g3e5d8e8a2a4e8d8"
      "f1f2d8e8f2f3e8d8c4d3d8e8e5e4h7f6f5f6g7f6f3f6h8g8d3c4g8h8e4f4" },
    // 87 half-moves
    { "Garry Kasparov - Veselin Topalov, 1999",
      "e2e4d7d6d2d4g8f6b1c3g7g6c1e3f8g7d1d2c7c6f2f3b7b5g1e2b8d7e3h6g7h6d2h6c8b7a2a3e7e5e1c1d8e7"
      "c1b1a7a6e2c1e8c8c1b3e5d4d1d4c6c5d4d1d7b6g2g3c8b8b3a5b7a8f1h3d6d5h6f4b8a7h1e1d5d4c3d5b6d5"
      "e4d5e7d6d1d4c5d4e1e7a7b6f4d4b6a5b2b4a5a4d4c3d6d5e7a7a8b7a7b7d5c4c3f6a4a3f6a6a3b4c2c3b4c3"
      "a6a1c3d2a1b2d2d1h3f1d8d2b7d7d2d7f1c4b5c4b2h8d7d3h8a8c4c3a8a4d1e1f3f4f7f5b1c1d3d2a4a7" },
    // 61 half-moves
    { "Richard Reti - Jose Raul Capablanca, 1924",
      "g1f3g8f6c2c4g7g6b2b4f8g7c1b2e8g8g2g3b7b6f1g2c8b7e1g1d7d6d2d3b8d7b1d2e7e5d1c2f8e8f1d1a7a5"
      "a2a3h7h6d2f1c7c5b4b5d7f8e2e3d8c7d3d4b7e4c2c3e5d4e3d4f6d7c3d2c5d4b2d4c7c4d4g7g8g7d2b2g7g8"
      "d1d6c4c5a1d1a8a7f1e3c5h5f3d4e4g2g1g2h5e5e3c4e5c5d4c6a7c7c4e3d7e5d1d5" },
    // 80 half-moves
    { "Anatoly Karpov - Garry Kasparov, 1985",
      "e2e4c7c5g1f3e7e6d2d4c5d4f3d4b8c6d4b5d7d6c2c4g8f6b1c3a7a6b5a3d6d5c4d5e6d5e4d5c6b4f1e2f8c5"
      "e1g1e8g8e2f3c8f5c1g5f8e8d1d2b7b5a1d1b4d3a3b1h7h6g5h4b5b4c3a4c5d6h4g3a8c8b2b3g7g5g3d6d8d6"
      "g2g3f6d7f3g2d6f6a2a3a6a5a3b4a5b4d2a2f5g6d5d6g5g4a2d2g8g7f2f3f6d6f3g4d6d4g1h1d7f6f1f4f6e4"
      "d2d3e4f2f4f2g6d3f2d2d4e3d2d3c8c1a4b2e3f2b1d2c1d1b2d1e8e1" },
    // 81 half-moves
    { "Mikhail Botvinnik - Jose Raul Capablanca, 1938",
      "d2d4g8f6c2c4e7e6b1c3f8b4e2e3d7d5a2a3b4c3b2c3c7c5c4d5e6d5f1d3e8g8g1e2b7b6e1g1c8a6d3a6b8a6"
      "c1b2d8d7a3a4f8e8d1d3c5c4d3c2a6b8a1e1b8c6e2g3c6a5f2f3a5b3e3e4d7a4e4e5f6d7c2f2g7g6f3f4f7f5"
      "e5f6d7f6f4f5e8e1f1e1a8e8e1e6e8e6f5e6g8g7f2f4a4e8f4e5e8e7b2a3e7a3g3h5g6h5e5g5g7f8g5f6f8g8"
      "e6e7a3c1g1f2c1c2f2g3c2d3g3h4d3e4h4h5e4e2h5h4e2e4g2g4e4e1h4h5" },
    // 33 half-moves
    { "Paul Morphy - Duke Karl / Count Isouard, 1858",
      "e2e4e7e5g1f3d7d6d2d4c8g4d4e5g4f3d1f3d6e5f1c4g8f6f3b3d8e7b1c3c7c6c1g5b7b5c3b5c6b5c4b5b8d7"
      "e1c1a8d8d1d7d8d7h1d1e7e6b5d7f6d7b3b8d7b8d1d8" },
    // 82 half-moves
    { "Donald Byrne - Robert James Fischer, 1956",
      "g1f3g8f6c2c4g7g6b1c3f8g7d2d4e8g8c1f4d7d5d1b3d5c4b3c4c7c6e2e4b8d7a1d1d7b6c4c5c8g4f4g5b6a4"
      "c5a3a4c3b2c3f6e4g5e7d8b6f1c4e4c3e7c5f8e8e1f1g4e6c5b6e6c4f1g1c3e2g1f1e2d4f1g1d4e2g1f1e2c3"
      "f1g1a7b6a3b4a8a4b4b6c3d1h2h3a4a2g1h2d1f2h1e1e8e1b6d8g7f8f3e1c4d5e1f3f2e4d8b8b7b5h3h4h7h5"
      "f3e5g8g7h2g1f8c5g1f1e4g3f1e1c5b4e1d1d5b3d1c1g3e2c1b1e2c3b1c1a2c2" },
    // 61 half-moves
    { "Robert James Fischer - Lhamsuren Myagmarsuren, 1967",
      "e2e4e7e6d2d3d7d5b1d2g8f6g2g3c7c5f1g2b8c6g1f3f8e7e1g1e8g8e4e5f6d7f1e1b7b5d2f1b5b4h2h4a7a5"
      "c1f4a5a4a2a3b4a3b2a3c6a5f1e3c8a6g2h3d5d4e3f1d7b6f3g5b6d5f4d2e7g5d2g5d8d7d1h5f8c8f1d2d5c3"
      "g5f6d7e8d2e4g7g6h5g5c3e4e1e4c5c4h4h5c4d3e4h4a8a7h3g2d3c2g5h6e8f8h6h7" },
    // 47 half-moves
    { "Albert Einstein - Robert Oppenheimer, 1933",
      "e2e4e7e5g1f3b8c6f1b5a7a6b5a4b7b5a4b3g8f6e1g1f6e4f1e1d7d5a2a4b5b4d2d3e4c5f3e5c6e7d1f3f7f6"
      "f3h5g7g6e5g6h7g6h5h8c5b3c2b3d8d6c1h6e8d7h6f8c8b7h8g7a8e8b1d2c7c5a1d1a6a5d2c4d5c4d3c4d6d1"
      "e1d1d7c8f8e7" },
    // 105 half-moves
    { "Beth Harmon - Vasily Borgov, 2020",
      "d2d4d7d5c2c4e7e5e2e4d5c4c1e3g8f6b1c3b8c6d4d5c6e7f1c4e7g6f2f3f8d6d1d2c8d7g1e2a7a6c4b3b7b5"
      "a2a4e8g8e1g1d8e7a1c1f6h5g2g3h7h6b3c2a8b8a4b5a6b5c1a1b8a8c2d3d6b4a1a8f8a8d2c2b4c5c3d1c5d6"
      "d1f2h5f4f1c1e7g5g1h1g5h5e2g1f4d3f2d3f7f5d3c5d7c8c1f1g6e7c2d3f5e4f3e4h5g6h1g2g8h7g1f3e7g8"
      "f3h4g6g4h4f5g8f6h2h3g4g6c5e6a8a4b2b3a4e4f5d6c8e6d5e6c7d6e6e7d6d5e3c5g6e8d3f3e8c6b3b4c6e8"
      "f3f5h7h8f5f6g7f6f1f6e8h5f6f8h8g7e7e8qe4e2g2f1h5h3f1e2h3g2f8f2g2e4e2d2" },
};
static constexpr int COUNT = sizeof GAMES / sizeof GAMES[0];

// Half-move number n (from 0) of such a text: a pointer to its four characters, and the letter
// behind them if there is one. nullptr: the game is over.
inline const char* move(const char* t, int n, char& letter) {
    for (;; n--) {
        if (!*t) return nullptr;
        letter = t[4] && !(t[5] >= '1' && t[5] <= '8') ? t[4] : 0;
        if (!n) return t;
        t += letter ? 5 : 4;
    }
}
inline int length(const char* t) { int n = 0; char c; while (move(t, n, c)) n++; return n; }

} // namespace famous
