// SPDX-License-Identifier: MIT
// ============================================================================
//  ChessBoard.h — the rules of chess, as far as the firmware needs them
// ----------------------------------------------------------------------------
//  Keeps the position, checks moves for legality, reads and writes FEN, and
//  works out which move a person made from the sensor occupancy. It does not
//  search; that is the engine's job (openphantom_engine.h).
//
//  Plain C++ without Arduino, so test/native runs it on a desktop.
//  Squares are 0..63 with a1 = 0, b1 = 1, a2 = 8.
// ============================================================================
#pragma once
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <initializer_list>

namespace chess {

struct Move { uint8_t from = 0, to = 0; char promo = 0; };

inline int fileOf(int s) { return s & 7; }
inline int rankOf(int s) { return s >> 3; }

// "e2" -> 12, or -1. Only the first two characters are read.
inline int parseSquare(const char* s) {
    if (!s || !s[0] || !s[1]) return -1;
    const int f = tolower((unsigned char)s[0]) - 'a', r = s[1] - '1';
    return (f < 0 || f > 7 || r < 0 || r > 7) ? -1 : r * 8 + f;
}
inline void squareName(int s, char out[3]) {
    out[0] = (char)('a' + fileOf(s)); out[1] = (char)('1' + rankOf(s)); out[2] = 0;
}

// "e2e4", "e2-e4" or "e7e8q".
inline bool parseMove(const char* t, Move& m) {
    const int from = parseSquare(t);
    if (from < 0) return false;
    t += 2;
    if (*t == '-') t++;
    const int to = parseSquare(t);
    if (to < 0) return false;
    t += 2;
    const char p = *t ? (char)tolower((unsigned char)*t++) : 0;
    if (*t || (p && !strchr("qrbn", p))) return false;
    m.from = (uint8_t)from; m.to = (uint8_t)to; m.promo = p;
    return true;
}
inline void moveText(const Move& m, char out[6]) {
    squareName(m.from, out); squareName(m.to, out + 2); out[4] = m.promo; out[5] = 0;
}

enum class Result : uint8_t { Ongoing, Checkmate, Stalemate, Repetition, FiftyMoves, Material, Time, Resigned, Agreed };
inline const char* resultName(Result r) {
    static const char* const n[] = {"ongoing","checkmate","stalemate","repetition","fifty_moves","material","time","resigned","agreed"};
    return n[(int)r];
}

class Board {
public:
    Board() { setFen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"); }

    char at(int s) const { return sq_[s]; }          // 'P'..'k', 0 = empty
    bool whiteToMove() const { return white_; }
    uint16_t halfmoves() const { return half_; }
    uint16_t fullmoves() const { return full_; }     // number of the next move, from 1

    // One bit per occupied square.
    uint64_t occupancy() const {
        uint64_t o = 0;
        for (int s = 0; s < 64; s++) if (sq_[s]) o |= 1ULL << s;
        return o;
    }

    // Leaves the board unchanged and returns false if the FEN is not usable.
    // The two counters may be missing.
    bool setFen(const char* fen) {
        if (!fen) return false;
        char pos[72], side[2], cast[5], ep[3]; int half = 0, full = 1;
        if (sscanf(fen, "%71s %1s %4s %2s %d %d", pos, side, cast, ep, &half, &full) < 4) return false;
        if ((side[0] != 'w' && side[0] != 'b') || half < 0 || half > 999 || full < 1 || full > 9999) return false;
        Board b(0);
        int r = 7, f = 0, K = 0, k = 0;
        for (const char* p = pos; *p; p++) {
            if (*p == '/') { if (f != 8 || --r < 0) return false; f = 0; continue; }
            if (*p >= '1' && *p <= '8') { f += *p - '0'; if (f > 8) return false; continue; }
            if (!strchr("PNBRQKpnbrqk", *p) || f > 7) return false;
            if ((*p == 'P' || *p == 'p') && (r == 0 || r == 7)) return false;
            K += *p == 'K'; k += *p == 'k';
            b.sq_[r * 8 + f++] = *p;
        }
        if (r != 0 || f != 8 || K != 1 || k != 1) return false;
        b.white_ = side[0] == 'w'; b.half_ = (uint16_t)half; b.full_ = (uint16_t)full;
        // Castling rights count only while king and rook are still at home.
        for (const char* p = cast; *p; p++) switch (*p) {
            case 'K': if (b.sq_[4]=='K'  && b.sq_[7]=='R')  b.castle_ |= 1; break;
            case 'Q': if (b.sq_[4]=='K'  && b.sq_[0]=='R')  b.castle_ |= 2; break;
            case 'k': if (b.sq_[60]=='k' && b.sq_[63]=='r') b.castle_ |= 4; break;
            case 'q': if (b.sq_[60]=='k' && b.sq_[56]=='r') b.castle_ |= 8; break;
            case '-': break;
            default: return false;
        }
        if (ep[0] != '-') {
            const int e = parseSquare(ep);
            if (e < 0) return false;
            const int pawn = e + (b.white_ ? -8 : 8);
            if (rankOf(e) == (b.white_ ? 5 : 2) && !b.sq_[e] && b.sq_[pawn] == (b.white_ ? 'p' : 'P')) b.ep_ = (int8_t)e;
        }
        if (b.inCheck(!b.white_)) return false;      // side not to move is in check
        *this = b;
        return true;
    }

    void fen(char* out, size_t n) const {            // 90 bytes always suffice
        char pos[72]; int k = 0;
        for (int r = 7; r >= 0; r--) {
            int empty = 0;
            for (int f = 0; f < 8; f++) {
                const char p = sq_[r * 8 + f];
                if (!p) { empty++; continue; }
                if (empty) { pos[k++] = (char)('0' + empty); empty = 0; }
                pos[k++] = p;
            }
            if (empty) pos[k++] = (char)('0' + empty);
            if (r) pos[k++] = '/';
        }
        pos[k] = 0;
        char c[5]; int i = 0;
        for (int b = 0; b < 4; b++) if (castle_ & (1 << b)) c[i++] = "KQkq"[b];
        if (!i) c[i++] = '-';
        c[i] = 0;
        char e[3] = "-"; if (ep_ >= 0) squareName(ep_, e);
        snprintf(out, n, "%s %c %s %s %u %u", pos, white_ ? 'w' : 'b', c, e, (unsigned)half_, (unsigned)full_);
    }

    bool attacked(int s, bool byWhite) const {
        for (int i = 0; i < 64; i++)
            if (sq_[i] && isWhite(sq_[i]) == byWhite && reaches(i, s, true)) return true;
        return false;
    }
    bool inCheck(bool white) const {
        for (int i = 0; i < 64; i++) if (sq_[i] == (white ? 'K' : 'k')) return attacked(i, !white);
        return false;
    }
    bool inCheck() const { return inCheck(white_); }

    bool isEnPassant(const Move& m) const {
        return lower(sq_[m.from]) == 'p' && m.to == ep_ && fileOf(m.from) != fileOf(m.to);
    }
    bool isCastling(const Move& m) const {
        return lower(sq_[m.from]) == 'k' && abs(fileOf(m.from) - fileOf(m.to)) == 2;
    }
    // Where a captured piece stands (not m.to for en passant), or -1.
    int captureSquare(const Move& m) const {
        if (isEnPassant(m)) return m.to + (white_ ? -8 : 8);
        return sq_[m.to] ? m.to : -1;
    }
    // The rook's part of a castling move.
    static Move castlingRook(const Move& m) {
        const bool kingside = m.to > m.from; Move r;
        r.from = (uint8_t)(kingside ? m.to + 1 : m.to - 2);
        r.to   = (uint8_t)(kingside ? m.to - 1 : m.to + 1);
        return r;
    }
    bool needsPromotion(const Move& m) const {
        return lower(sq_[m.from]) == 'p' && (rankOf(m.to) == 0 || rankOf(m.to) == 7);
    }

    bool legal(const Move& m) const {
        if (m.from > 63 || m.to > 63) return false;
        const char p = sq_[m.from], t = sq_[m.to];
        if (!p || isWhite(p) != white_ || (t && isWhite(t) == white_)) return false;
        if (needsPromotion(m) != (m.promo != 0)) return false;
        if (m.promo && !strchr("qrbn", m.promo)) return false;
        if (isCastling(m)) { if (!castlingAllowed(m)) return false; }
        else if (!reaches(m.from, m.to, false)) return false;
        Board b(*this); b.apply(m);
        return !b.inCheck(white_);
    }

    // Play a move that has been checked with legal().
    void apply(const Move& m) {
        const char p = sq_[m.from];
        const int cap = captureSquare(m);
        const bool pawn = lower(p) == 'p';
        if (isCastling(m)) { const Move r = castlingRook(m); sq_[r.to] = sq_[r.from]; sq_[r.from] = 0; }
        if (cap >= 0) sq_[cap] = 0;
        sq_[m.from] = 0;
        sq_[m.to] = m.promo ? (white_ ? (char)toupper(m.promo) : m.promo) : p;
        for (int s : {(int)m.from, (int)m.to}) switch (s) {
            case 4: castle_ &= ~3; break;   case 60: castle_ &= ~12; break;
            case 7: castle_ &= ~1; break;   case 0:  castle_ &= ~2;  break;
            case 63: castle_ &= ~4; break;  case 56: castle_ &= ~8;  break;
        }
        ep_ = -1;
        if (pawn && abs(m.to - m.from) == 16)
            for (int d : {-1, 1}) {                  // only if a pawn could take it
                const int f = fileOf(m.to) + d;
                if (f >= 0 && f < 8 && sq_[m.to + d] == (white_ ? 'p' : 'P')) ep_ = (int8_t)((m.from + m.to) / 2);
            }
        half_ = (pawn || cap >= 0) ? 0 : (uint16_t)(half_ + 1);
        if (!white_) full_++;
        white_ = !white_;
    }

    // All legal moves (a promotion counts as four). Returns the total, which may
    // exceed `max`; at most `max` are written. No position has more than 218.
    int moves(Move* out, int max) const {
        int n = 0;
        for (int a = 0; a < 64; a++) {
            if (!sq_[a] || isWhite(sq_[a]) != white_) continue;
            for (int b = 0; b < 64; b++) {
                Move m; m.from = (uint8_t)a; m.to = (uint8_t)b;
                const bool pr = needsPromotion(m);
                m.promo = pr ? 'q' : 0;
                if (!legal(m)) continue;
                for (const char* q = pr ? "qrbn" : " "; *q; q++) {
                    if (pr) m.promo = *q;
                    if (n < max && out) out[n] = m;
                    n++;
                }
            }
        }
        return n;
    }

    // Everything except repetition, which needs the history of the game.
    Result result() const {
        if (!moves(nullptr, 0)) return inCheck() ? Result::Checkmate : Result::Stalemate;
        if (half_ >= 100) return Result::FiftyMoves;
        int minors = 0;
        for (int s = 0; s < 64; s++) {
            const char p = lower(sq_[s]);
            if (p == 'p' || p == 'r' || p == 'q') return Result::Ongoing;
            minors += p == 'n' || p == 'b';
        }
        return minors <= 1 ? Result::Material : Result::Ongoing;
    }

    // Identifies a position for the repetition rule (FNV-1a, counters ignored).
    uint64_t key() const {
        uint64_t h = 1469598103934665603ULL;
        auto add = [&h](uint8_t v) { h = (h ^ v) * 1099511628211ULL; };
        for (char c : sq_) add((uint8_t)c);
        add(white_); add(castle_); add((uint8_t)ep_);
        return h;
    }

private:
    explicit Board(int) {}                           // empty board
    char sq_[64] = {0};
    bool white_ = true;
    uint8_t castle_ = 0;                             // bits K Q k q
    int8_t ep_ = -1;
    uint16_t half_ = 0, full_ = 1;

    static bool isWhite(char p) { return p < 'a'; }
    static char lower(char p) { return p ? (char)(p | 0x20) : 0; }

    // Can the piece on a go to b, looking at geometry and blockers only?
    // attack = true asks whether it attacks b (matters for pawns).
    bool reaches(int a, int b, bool attack) const {
        const int df = fileOf(b) - fileOf(a), dr = rankOf(b) - rankOf(a), af = abs(df), ar = abs(dr);
        if (!df && !dr) return false;
        const bool diag = af == ar, line = !df || !dr;
        switch (lower(sq_[a])) {
            case 'n': return af * ar == 2;
            case 'k': return af <= 1 && ar <= 1;
            case 'b': return diag && clear(a, b);
            case 'r': return line && clear(a, b);
            case 'q': return (diag || line) && clear(a, b);
            case 'p': {
                const int up = isWhite(sq_[a]) ? 1 : -1;
                if (attack) return af == 1 && dr == up;
                if (af == 1 && dr == up) return sq_[b] || b == ep_;
                if (df || sq_[b]) return false;
                return dr == up || (dr == 2 * up && rankOf(a) == (up > 0 ? 1 : 6) && !sq_[a + 8 * up]);
            }
        }
        return false;
    }
    bool clear(int a, int b) const {
        const int sf = (fileOf(b) > fileOf(a)) - (fileOf(b) < fileOf(a));
        const int sr = (rankOf(b) > rankOf(a)) - (rankOf(b) < rankOf(a));
        for (int s = a + sr * 8 + sf; s != b; s += sr * 8 + sf) if (sq_[s]) return false;
        return true;
    }
    bool castlingAllowed(const Move& m) const {
        const int home = white_ ? 4 : 60;
        if (m.from != home || rankOf(m.to) != rankOf(home)) return false;
        const bool kingside = m.to > m.from;
        if (!(castle_ & ((white_ ? 1 : 4) << (kingside ? 0 : 1)))) return false;
        const int rook = kingside ? home + 3 : home - 4, step = kingside ? 1 : -1;
        if (!clear(home, rook) || inCheck(white_)) return false;
        return !attacked(home + step, !white_);      // the target is checked by legal()
    }
};

// ---------------------------------------------------------------------------
//  Which move did the person make? The sensors only tell occupied from empty.
//  A move counts once the board has stood still for `need` scans and exactly
//  one legal move explains what is seen. For a capture the taken piece must
//  have been lifted, because the final occupancy alone cannot tell captures by
//  the same piece apart. Castling: move the king first.
//  Promotions are reported as queens.
// ---------------------------------------------------------------------------
class MoveDetector {
public:
    explicit MoveDetector(int need = 10) : need_(need) {}
    void reset() { wrong_ = synced_ = false; lifted_ = 0; stable_ = 0; forget(); }

    // The board's own move has arrived, the sensors have confirmed it: no need to see the
    // whole position at rest first. The answer may already be in a hand.
    void trust() { synced_ = true; }

    // True once the real board has matched the game position since reset().
    bool synced() const { return synced_; }

    // After feed(): the pieces have just come to rest in a way that no legal move leads to.
    // Told once. A piece in the hand, or half of a castling, is not wrong. Neither is a board
    // that differs by more than one move: somebody is setting it up.
    bool wrong() const { return wrong_; }

    bool feed(const Board& b, uint64_t occ, Move& out) {
        wrong_ = false;
        const uint64_t want = b.occupancy();
        if (synced_) {
            lifted_ |= want & ~occ;
            for (uint64_t fresh = occ & ~last_; fresh; fresh &= fresh - 1) {
                for (int i = TOUCHED - 1; i; i--) touched_[i] = touched_[i - 1];
                touched_[0] = (int8_t)__builtin_ctzll(fresh); tried_ = 0;
            }
        }
        stable_ = (occ == last_) ? stable_ + 1 : 0;
        last_ = occ;
        if (stable_ != need_) return false;          // judge each resting state once
        if (occ == want) { synced_ = true; lifted_ = 0; forget(); return false; }
        if (!synced_) return false;
        const uint64_t extra = occ & ~want, missing = want & ~occ;
        bool onTheWay = false;                       // to some legal move
        Move list[218]; int found = 0;
        int n = b.moves(list, 218);
        if (n > 218) n = 218;                        // with more queens than a game can have
        for (int i = 0; i < n; i++) {
            if (list[i].promo && list[i].promo != 'q') continue;
            const int cap = b.captureSquare(list[i]);
            Board t(b); t.apply(list[i]);
            const uint64_t then = t.occupancy();
            onTheWay |= !(extra & ~then) && !(missing & then);
            if (cap >= 0 && !(lifted_ >> cap & 1)) continue;
            if (then == occ) { out = list[i]; found++; }
        }
        // A piece was taken off, its square is full again, and the piece that is missing
        // cannot take it: an illegal capture.
        const uint64_t taken = lifted_ & ~missing;
        const bool capture = !extra && !found && taken && missing && !(missing & (missing - 1));
        const bool one = !(extra & (extra - 1)) && __builtin_popcountll(missing) <= 2;
        wrong_ = found == 0 && one && ((extra && !onTheWay) || capture);
        return found == 1;
    }

    // The pieces have been at rest for so many ticks. True once.
    bool rested(int ticks) const { return synced_ && stable_ == ticks; }

    // A piece of the side to move is missing: in a hand, or put down so far off the middle that
    // no sensor sees it. All squares where it may stand, the most likely first: where a sensor saw
    // something for a moment, then the moves in `likely`, then where it came from, then the others, a pawn's
    // two steps before one, else each the nearest to the one before. Returns how many; 0 if there is nothing to look for, or if
    // we have looked already and no sensor has seen anything new.
    static constexpr int MAX_SEARCH = 64;
    int search(const Board& b, uint64_t occ, const Move* likely, int count, uint8_t (&out)[MAX_SEARCH]) {
        const uint64_t want = b.occupancy(), missing = want & ~occ;
        int home = -1;                               // where the first missing piece of this side came from
        for (int s = 63; s >= 0; s--) if (missing >> s & 1 && (b.at(s) < 'a') == b.whiteToMove()) home = s;
        if (!synced_ || home < 0 || occ == tried_) return 0;
        uint64_t one = 0, two = 0;                   // squares to look at if one piece is not seen, or two
        auto consider = [&](uint64_t then) {
            const uint64_t unseen = then & ~occ;
            const int n = __builtin_popcountll(unseen);
            if (!(occ & ~then)) { if (n == 1) one |= unseen; if (n == 2) two |= unseen; }
        };
        consider(want);
        Move list[218];
        int n = b.moves(list, 218);
        if (n > 218) n = 218;
        for (int i = 0; i < n; i++) {
            const Move& m = list[i];
            if ((m.promo && m.promo != 'q') || !(missing >> m.from & 1)) continue;
            const int cap = b.captureSquare(m);
            if (cap >= 0 && !(lifted_ >> cap & 1)) continue;
            Board t(b); t.apply(m);
            consider(t.occupancy());
            if (!b.isCastling(m)) continue;          // the king is there, the rook has not moved yet
            const Move r = Board::castlingRook(m);
            consider((t.occupancy() & ~(1ULL << r.to)) | 1ULL << r.from);
        }
        uint64_t left = one ? one : two;
        int k = 0;
        auto take = [&](int s) { if (s >= 0 && left >> s & 1) { left &= ~(1ULL << s); out[k++] = (uint8_t)s; } };
        for (int s : touched_) take(s);
        for (int i = 0; i < count; i++) if (missing >> likely[i].from & 1) take(likely[i].to);
        for (int s = 0; s < 64; s++) if (missing >> s & 1) take(s);
        if ((b.at(home) | 32) == 'p') take(home < 32 ? home + 16 : home - 16);      // two steps are played more often than one
        for (int at = k ? out[k - 1] : home; left; at = out[k - 1]) {
            int best = -1, way = 0;
            for (int s = 0; s < 64; s++) if (left >> s & 1) {
                const int df = fileOf(s) - fileOf(at), dr = rankOf(s) - rankOf(at), d = df * df + dr * dr;
                if (best < 0 || d < way) { best = s; way = d; }
            }
            take(best);
        }
        tried_ = occ;
        return k;
    }

private:
    static constexpr int TOUCHED = 4;
    int8_t touched_[TOUCHED] = { -1, -1, -1, -1 };   // squares where a piece has appeared, the last one first
    uint64_t tried_ = 0;                             // searched already with the pieces like this
    void forget() { for (int8_t& s : touched_) s = -1; tried_ = 0; }
    int need_, stable_ = 0;
    uint64_t last_ = 0, lifted_ = 0;
    bool synced_ = false, wrong_ = false;
};

} // namespace chess
