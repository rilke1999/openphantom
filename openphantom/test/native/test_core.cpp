// SPDX-License-Identifier: MIT
// Desktop tests for the parts that need no hardware. Run: test/native/run.sh
#include "BoardPins.h"
#include "StallDetector.h"
#include "LineMover.h"
#include "BatteryMeter.h"
#include "Digest.h"
#include <initializer_list>
#include "ChessBoard.h"
#include "PathPlanner.h"
#include "Pgn.h"
#include "Lease.h"
#include "LowPoint.h"
#include "simon.h"
#include <string>
#include <vector>
using namespace chess;

static int fails = 0, checks = 0;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static uint64_t perft(const Board& b, int d) {
    Move l[218]; const int n = b.moves(l, 218);
    if (d == 1) return (uint64_t)n;
    uint64_t t = 0;
    for (int i = 0; i < n; i++) { Board c(b); c.apply(l[i]); t += perft(c, d - 1); }
    return t;
}
static Move mv(const char* s) { Move m; if (!parseMove(s, m)) { printf("bad move %s\n", s); fails++; } return m; }

static void rules() {
    // Published perft counts: any rule error shows as a wrong number.
    struct { const char* fen; int d; uint64_t n; } P[] = {
        {"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 3, 8902},
        {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 3, 97862},
        {"8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 4, 43238},
        {"r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 3, 9467},
        {"rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 3, 62379},
    };
    for (auto& p : P) {
        Board b; CHECK(b.setFen(p.fen));
        const uint64_t n = perft(b, p.d);
        if (n != p.n) printf("  perft %s = %llu, expected %llu\n", p.fen, (unsigned long long)n, (unsigned long long)p.n);
        CHECK(n == p.n);
        char f[90]; b.fen(f, sizeof f); CHECK(!strcmp(f, p.fen));
    }
    Board b; const uint64_t k = b.key();
    for (const char* bad : {"", "x", "8/8/8/8/8/8/8/8 w - - 0 1", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBN w KQkq - 0 1",
                            "k7/8/8/8/8/8/8/K6R x - - 0 1", "k6R/8/8/8/8/8/8/K7 w - - 0 1", "9/8/8/8/8/8/8/Kk6 w - - 0 1"})
        CHECK(!b.setFen(bad));
    CHECK(b.key() == k);
    for (const char* s : {"f2f3", "e7e5", "g2g4", "d8h4"}) { CHECK(b.legal(mv(s))); b.apply(mv(s)); }
    CHECK(b.result() == Result::Checkmate);
    CHECK(b.setFen("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1") && b.result() == Result::Stalemate);
    CHECK(b.setFen("7k/8/6K1/8/8/8/8/6N1 b - - 0 1") && b.result() == Result::Material);
    CHECK(b.setFen("7k/8/6K1/8/8/8/8/6R1 w - - 100 90") && b.result() == Result::FiftyMoves);
}

static void login() {
    char v[40];
    const char* h = "username=\"phantom\", realm=\"a, uri=x\", uri=\"/api/v1/stop\",nc=0000000a, qop=auth, response=\"\"";
    CHECK(digestField(h, "uri", v, sizeof v) && !strcmp(v, "/api/v1/stop"));       // not the one inside the quotes
    CHECK(digestField(h, "nc", v, sizeof v) && !strcmp(v, "0000000a"));
    CHECK(digestField(h, "qop", v, sizeof v) && !strcmp(v, "auth"));
    CHECK(digestField(h, "response", v, sizeof v) && !*v);
    CHECK(!digestField(h, "nonce", v, sizeof v)); CHECK(!digestField(h, "uri", v, 5));
    for (const char* bad : {"", "=", "uri", "uri=\"/a\", uri=\"/b\"", "xuri=\"/a\"", ",,, ,"}) CHECK(!digestField(bad, "uri", v, sizeof v));
    CHECK(digestField("uri=\"/a", "uri", v, sizeof v) && !strcmp(v, "/a"));        // quote never closed: must not run over the end

    Nonces n; const uint32_t r1[4] = {1, 2, 3, 4};
    char a[33]; strcpy(a, n.add(r1));
    CHECK(strlen(a) == 32); CHECK(!n.use("", 1)); CHECK(!n.use("00", 1)); CHECK(!n.use(a, 0));
    CHECK(n.use(a, 1)); CHECK(!n.use(a, 1));                                       // sent again
    CHECK(n.use(a, 5)); CHECK(n.use(a, 3)); CHECK(!n.use(a, 3)); CHECK(!n.use(a, 5)); CHECK(n.use(a, 2)); CHECK(!n.use(a, 1));
    CHECK(n.use(a, 100)); CHECK(!n.use(a, 68)); CHECK(n.use(a, 69)); CHECK(!n.use(a, 4)); CHECK(n.use(a, 0xffffffff)); CHECK(!n.use(a, 0xffffffff));
    for (uint32_t i = 0; i < 200; i++) { const uint32_t r[4] = {i, 9, 9, 9}; n.add(r); }
    CHECK(!n.use(a, 100)); CHECK(n.use(a, 0xfffffff0));                            // many strangers do not push out who is logged in
    char last[33] = "";
    for (uint32_t i = 0; i < 2 * Nonces::COUNT; i++) { const uint32_t r[4] = {i, 8, 8, 8}; strcpy(last, n.add(r)); CHECK(n.use(last, 1)); }
    CHECK(!n.use(a, 0xfffffff1)); CHECK(n.use(last, 2));                           // but the oldest makes room at some point
}

// Feed a resting state long enough to be judged.
static bool rest(MoveDetector& d, const Board& b, uint64_t occ, Move& m) {
    bool r = false; for (int i = 0; i < 15; i++) r |= d.feed(b, occ, m); return r;
}
static uint64_t bit(const char* s) { return 1ULL << parseSquare(s); }

static void detector() {
    Move m; Board b; MoveDetector d(10);
    CHECK(!rest(d, b, 0, m) && !d.synced());                          // nothing set up yet
    const uint64_t start = b.occupancy();
    CHECK(!rest(d, b, start, m) && d.synced());
    CHECK(!rest(d, b, start & ~bit("e2"), m));                        // lifted, held
    CHECK(rest(d, b, (start & ~bit("e2")) | bit("e4"), m) && m.from == 12 && m.to == 28);
    CHECK(!rest(d, b, (start & ~bit("e2")) | bit("e5"), m));          // illegal
    // A queen that can take on two squares: the lifted piece decides which.
    CHECK(b.setFen("4k3/8/8/p2p4/8/8/8/K2Q4 w - - 0 1"));
    const uint64_t o = b.occupancy(); d.reset(); rest(d, b, o, m);
    CHECK(!rest(d, b, o & ~bit("d1"), m));                            // only the queen lifted
    CHECK(!rest(d, b, o & ~bit("d1") & ~bit("d5"), m));
    CHECK(rest(d, b, o & ~bit("d1"), m) && m.to == parseSquare("d5"));
    // Castling, king first; en passant; promotion.
    CHECK(b.setFen("4k3/8/8/8/8/8/8/4K2R w K - 0 1"));
    uint64_t c = b.occupancy(); d.reset(); rest(d, b, c, m);
    CHECK(!rest(d, b, (c & ~bit("e1")) | bit("g1"), m));
    CHECK(rest(d, b, bit("e8") | bit("g1") | bit("f1"), m) && m.from == 4 && m.to == 6);
    CHECK(b.setFen("4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1"));
    d.reset(); rest(d, b, b.occupancy(), m);
    CHECK(rest(d, b, bit("e8") | bit("e1") | bit("d6"), m) && m.to == parseSquare("d6"));
    CHECK(b.setFen("4k3/P7/8/8/8/8/8/4K3 w - - 0 1"));
    d.reset(); rest(d, b, b.occupancy(), m);
    CHECK(rest(d, b, bit("e8") | bit("e1") | bit("a8"), m) && m.promo == 'q');
}

// The beep: only for a position at rest that no legal move leads to, and only once.
static int beeps(MoveDetector& d, const Board& b, uint64_t occ) {
    Move m; int n = 0; for (int i = 0; i < 40; i++) { d.feed(b, occ, m); n += d.wrong(); } return n;
}
static void wrongMoves() {
    Board b; MoveDetector d(10); const uint64_t o = b.occupancy();
    CHECK(beeps(d, b, o & ~bit("e2") & ~bit("a1")) == 0);             // still being set up
    CHECK(beeps(d, b, o) == 0 && beeps(d, b, o & ~bit("e2")) == 0);   // in the hand
    CHECK(beeps(d, b, (o & ~bit("e2")) | bit("e5")) == 1);            // too far
    CHECK(beeps(d, b, o & ~bit("e2")) == 0 && beeps(d, b, o) == 0);   // and back
    CHECK(beeps(d, b, (o & ~bit("e7")) | bit("e5")) == 1);            // the other side's piece
    CHECK(beeps(d, b, o) == 0 && beeps(d, b, (o & ~bit("e2")) | bit("e4")) == 0);
    CHECK(beeps(d, b, (o & ~bit("d2") & ~bit("d7")) | bit("d5") | bit("d3")) == 0);     // more than one move: being set up
    beeps(d, b, o);
    // Castling, king first; without the right to castle it is wrong
    CHECK(b.setFen("4k3/8/8/8/8/8/8/4K2R w K - 0 1")); uint64_t c = b.occupancy(); d.reset(); beeps(d, b, c);
    CHECK(beeps(d, b, (c & ~bit("e1")) | bit("g1")) == 0);
    CHECK(b.setFen("4k3/8/8/8/8/8/8/4K2R w - - 0 1")); d.reset(); beeps(d, b, c);
    CHECK(beeps(d, b, (c & ~bit("e1")) | bit("g1")) == 1);
    // En passant, the pawn that is taken still there
    CHECK(b.setFen("4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1")); c = b.occupancy(); d.reset(); beeps(d, b, c);
    CHECK(beeps(d, b, (c & ~bit("e5")) | bit("d6")) == 0);
    // An illegal capture: a2 takes d5
    CHECK(b.setFen("4k3/8/8/3p4/8/8/P7/4K3 w - - 0 1")); c = b.occupancy(); d.reset(); beeps(d, b, c);
    CHECK(beeps(d, b, c & ~bit("d5")) == 0 && beeps(d, b, c & ~bit("d5") & ~bit("a2")) == 0 && beeps(d, b, c & ~bit("a2")) == 1);
}

// Where a piece may stand that no sensor sees
static std::string searched(MoveDetector& d, const Board& b, uint64_t occ, std::initializer_list<const char*> likely = {}) {
    Move m, l[2]; int n = 0; for (const char* t : likely) parseMove(t, l[n++]);
    uint8_t out[MoveDetector::MAX_SEARCH]; rest(d, b, occ, m);
    std::string s; const int k = d.search(b, occ, l, n, out);
    for (int i = 0; i < k; i++) { char t[3]; squareName(out[i], t); s += (i ? " " : "") + std::string(t); }
    return s;
}
static void search() {
    Move m; Board b; MoveDetector d(10); const uint64_t o = b.occupancy();
    CHECK(searched(d, b, o & ~bit("e2")).empty());                    // the board has never been right
    rest(d, b, o, m); CHECK(searched(d, b, o).empty());
    CHECK(searched(d, b, o & ~bit("e2")) == "e2 e4 e3");
    CHECK(searched(d, b, o & ~bit("e2")).empty());                    // only once
    d.feed(b, (o & ~bit("e2")) | bit("e4"), m); CHECK(searched(d, b, o & ~bit("e2")) == "e4 e2 e3");       // a sensor saw it for a moment
    rest(d, b, o, m); CHECK(searched(d, b, o & ~bit("g1"), {"e2e4", "g1h3"}) == "h3 g1 f3");
    rest(d, b, o, m); CHECK(searched(d, b, o & ~bit("e7")).empty());  // the other side's piece
    rest(d, b, o, m); CHECK(searched(d, b, (o & ~bit("e2")) | bit("e5")).empty());   // seen, on a wrong square
    // A capture: what has been taken off says where. While it still stands there, that square is out
    CHECK(b.setFen("4k3/8/8/p2p4/8/8/8/K2Q4 w - - 0 1")); const uint64_t c = b.occupancy(); d.reset(); rest(d, b, c, m);
    const std::string free = searched(d, b, c & ~bit("d1"));
    CHECK(free.find("d1") == 0 && free.find("d4") != free.npos && free.find("d5") == free.npos && free.find("a5") == free.npos);
    rest(d, b, c, m); CHECK(searched(d, b, c & ~bit("d1") & ~bit("d5")) == "d5");
    // Castling: the king not seen, then the rook
    CHECK(b.setFen("4k3/8/8/8/8/8/8/4K2R w K - 0 1")); const uint64_t k = b.occupancy(); d.reset(); rest(d, b, k, m);
    CHECK((" " + searched(d, b, k & ~bit("e1"))).find(" g1") != std::string::npos);
    rest(d, b, k, m); CHECK((" " + searched(d, b, bit("e8") | bit("g1"))).find(" f1") != std::string::npos);     // or Rg1, the king still on e1
    // En passant, and one more piece that stands badly: first the move, then both
    CHECK(b.setFen("4k3/8/8/3pP3/8/8/P7/4K3 w - d6 0 1")); const uint64_t p = b.occupancy(); d.reset(); rest(d, b, p, m);
    CHECK(searched(d, b, p & ~bit("e5") & ~bit("d5")) == "d6");
    rest(d, b, p, m); CHECK(searched(d, b, (p & ~bit("e5") & ~bit("a2")) | bit("e6")) == "a2");
    // As many as a queen can have
    CHECK(b.setFen("8/7k/8/8/3Q4/8/8/1K6 w - - 0 1")); d.reset(); rest(d, b, b.occupancy(), m);
    const std::string all = searched(d, b, b.occupancy() & ~bit("d4")); CHECK(all.size() == 28 * 3 - 1);
}

// Along the rim and round the corners: each step of half a square within reach of one magnet
// Moves in notation. Everything our own writer prints has to be read again as the same move.
static void readNotation() {
    Board b; Move m; char san[8], t[6];
    auto is = [&](const char* text, const char* want) { const int n = pgn::readSan(b, text, m); chess::moveText(m, t); return n == 1 && !strcmp(t, want); };
    CHECK(is("e4", "e2e4") && is("Nf3", "g1f3") && is("Sf3", "g1f3") && is("e2-e4", "e2e4") && is("e2e4", "e2e4") && is("Ng1-f3", "g1f3") && is(" e4! ", "e2e4"));
    CHECK(!pgn::readSan(b, "e5", m) && !pgn::readSan(b, "Ke2", m) && !pgn::readSan(b, "", m) && !pgn::readSan(b, "Nf9", m) && !pgn::readSan(b, "xyzxyzxyzxyz", m) && !pgn::readSan(b, "O-O", m));
    CHECK(b.setFen("r3k2r/1P6/8/3pP3/8/2N3N1/8/R3K2R w KQkq d6 0 1"));
    CHECK(is("0-0", "e1g1") && is("O-O-O", "e1c1") && is("exd6 e.p.", "e5d6") && is("ed", "e5d6") == false && is("exd6", "e5d6") && is("e1g1", "e1g1"));
    CHECK(pgn::readSan(b, "Ne4", m) == 2 && is("Nce4", "c3e4") && is("Sge4", "g3e4") && is("N3e4", "c3e4") == false);
    CHECK(is("b8=Q", "b7b8q") && is("b8", "b7b8q") && is("b8D", "b7b8q") && is("bxa8=N+", "b7a8n") && is("bxa8S", "b7a8n") && is("Lb8", "b7b8q") == false);
    uint32_t seed = 7; int moves = 0;
    for (int g = 0; g < 60; g++) {
        b = Board();
        for (int ply = 0; ply < 120 && b.result() == Result::Ongoing; ply++) {
            Move all[218]; const int n = b.moves(all, 218);
            for (int i = 0; i < n; i += 5) { pgn::san(b, all[i], san); Move r; const bool ok = pgn::readSan(b, san, r) == 1 && r.from == all[i].from && r.to == all[i].to && r.promo == all[i].promo; CHECK(ok); moves++; }
            seed = seed * 1664525u + 1013904223u; b.apply(all[(seed >> 8) % n]);
        }
    }
    CHECK(moves > 10000);
}

static void readGames() {
    pgn::Reader r;
    CHECK(r.read("[Event \"x\"]\n[White \"Anna\"]\n[Black \"Ben\"]\n[Date \"1999.01.02\"]\n\n1. e4 {good (really)} e5 (1... c5 2. Nf3 (2. c3 d5) d6) 2.Nf3! $1 Nc6 ; the rest\n3. Bb5 a6 4. O-O?! 1/2-1/2\n\n[Event \"y\"]\n1. d4 *"));
    CHECK(r.moves.size() == 7 && !strcmp(r.title, "Anna - Ben, 1999"));
    CHECK(r.read("1.e4 e5 2.Sf3 Sc6 3.Lb5") && r.moves.size() == 5 && !strcmp(r.title, "Game from a file"));
    CHECK(r.read("[FEN \"4k3/P7/8/8/8/8/8/4K3 w - - 0 1\"]\n\n1. a8=Q+ Kd7 *") && r.moves.size() == 2 && pgn::unpack(r.moves[0]).promo == 'q');
    CHECK(!r.read("1. e4 e5 2. Ke3 Nc6") && !strcmp(r.bad, "2. Ke3"));
    CHECK(!r.read("") && !r.read("[White \"x\"]\n\n*") && !r.read("{never closed") && !r.read("((((") && !r.read("[FEN \"rubbish\"]\n1. e4"));
    char san[8]; std::string text; Board b; uint32_t seed = 3; int n = 0;      // a long one, as our own writer has it
    for (; n < 300 && b.result() == Result::Ongoing; n++) {
        Move all[218]; const int c = b.moves(all, 218); seed = seed * 1664525u + 1013904223u; const Move m = all[(seed >> 8) % c];
        pgn::san(b, m, san); if (n % 2 == 0) text += std::to_string(n / 2 + 1) + ". "; text += san; text += n % 7 ? " " : "\n"; b.apply(m);
    }
    CHECK(r.read(text.c_str()) && (int)r.moves.size() == n);
    for (int round = 0; round < 3000; round++) {                                // nonsense must not hurt
        std::string t = text.substr(0, 200); for (int k = 0; k < 4; k++) { seed = seed * 1664525u + 1013904223u; t[(seed >> 8) % t.size()] = (char)(seed >> 20); } r.read(t.c_str());
    }
    uint32_t t, i;
    CHECK(pgn::readClock("10+5", t, i) && t == 600000 && i == 5000 && pgn::readClock("0.5", t, i) && t == 30000 && !i && pgn::readClock("600+600", t, i));
    for (const char* x : { "", "+5", "10+", "10+5s", "0+3", "601", "-3", "blitz-9", "10+601", "nan", "1e9" }) CHECK(!pgn::readClock(x, t, i));
}

static void corners() {
    bool g[path::N][path::N] = {}; path::Point p[path::MAX_POINTS]; int ways = 0;
    for (int a = 0; a < 100; a += 1) for (int b = 0; b < 100; b++) {
        const int ff = a % 10, fr = a / 10, tf = b % 10, tr = b / 10;
        const bool rim = ff % 9 == 0 || fr % 9 == 0;
        if (a == b || !rim || !magnets::reachable(ff, fr) || !magnets::reachable(tf, tr)) continue;
        const int n = path::plan(g, ff, fr, tf, tr, p, path::MAX_POINTS); CHECK(n > 0); ways++;
        float x = ff, y = fr;
        for (int i = 0; i < n; i++) {
            const int parts = (int)lroundf(2 * fmaxf(fabsf(p[i].x - x), fabsf(p[i].y - y)));
            const float dx = (p[i].x - x) / parts, dy = (p[i].y - y) / parts;
            for (int k = 0; k < parts; k++) CHECK(magnets::carries(x + dx * k, y + dy * k, x + dx * (k + 1), y + dy * (k + 1)));
            x = p[i].x; y = p[i].y;
        }
    }
    CHECK(ways == 32 * 95);                                           // 32 places in the lane, each to all others
}

static void toGrid(const Board& b, bool g[path::N][path::N]) {
    memset(g, 0, sizeof(bool) * path::N * path::N);
    for (int s = 0; s < 64; s++) g[rankOf(s) + 1][fileOf(s) + 1] = b.at(s) != 0;
}
// Sample the whole route and measure the real clearance.
static float clearance(const bool g[path::N][path::N], int ff, int fr, const path::Point* p, int n) {
    float best = 9, x = (float)ff, y = (float)fr;
    for (int i = 0; i < n; i++) {
        const float dx = p[i].x - x, dy = p[i].y - y;
        CHECK(fabsf(dx) < 1e-4f || fabsf(dy) < 1e-4f || fabsf(fabsf(dx) - fabsf(dy)) < 1e-4f);
        for (int k = 0; k <= 100; k++) for (int r = 0; r < path::N; r++) for (int f = 0; f < path::N; f++)
            if (g[r][f] && !(r == fr && f == ff)) best = fminf(best, hypotf(x + dx * k / 100 - f, y + dy * k / 100 - r));
        x = p[i].x; y = p[i].y;
    }
    return best;
}
static void planner() {
    bool g[path::N][path::N]; path::Point p[path::MAX_POINTS]; Board b; toGrid(b, g);
    int n = path::plan(g, 2, 1, 3, 3, p, path::MAX_POINTS);           // b1-c3 out of the full rank
    CHECK(n > 0 && p[n - 1].x == 3 && p[n - 1].y == 3);
    CHECK(clearance(g, 2, 1, p, n) > 0.49f);
    printf("  b1c3:"); for (int i = 0; i < n; i++) printf(" (%.1f,%.1f)", p[i].x, p[i].y); puts("");
    CHECK(path::plan(g, 5, 2, 5, 4, p, path::MAX_POINTS) == 1);       // e2-e4 is one straight leg
    CHECK(path::plan(g, 5, 2, 5, 7, p, path::MAX_POINTS) == 0);       // occupied destination
    // Play random games and route every move, captures to the lane included.
    uint32_t rng = 12345; int routed = 0; float worst = 9;
    for (int game = 0; game < 20; game++) {
        Board c; toGrid(c, g);
        for (int ply = 0; ply < 120; ply++) {
            Move l[218]; const int k = c.moves(l, 218); if (!k) break;
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            const Move m = l[rng % (unsigned)k];
            auto carry = [&](int ff, int fr, int tf, int tr) {
                const int q = path::plan(g, ff, fr, tf, tr, p, path::MAX_POINTS);
                CHECK(q > 0); if (!q) return;
                worst = fminf(worst, clearance(g, ff, fr, p, q)); routed++;
                g[fr][ff] = false; g[tr][tf] = true;
            };
            const int cap = c.captureSquare(m);
            if (cap >= 0) {
                int lf = 0, lr = 0; const bool ok = path::nearestLane(g, fileOf(cap) + 1, rankOf(cap) + 1, lf, lr);
                CHECK(ok); if (ok) carry(fileOf(cap) + 1, rankOf(cap) + 1, lf, lr);
            }
            carry(fileOf(m.from) + 1, rankOf(m.from) + 1, fileOf(m.to) + 1, rankOf(m.to) + 1);
            if (c.isCastling(m)) { const Move r = Board::castlingRook(m); carry(fileOf(r.from) + 1, rankOf(r.from) + 1, fileOf(r.to) + 1, rankOf(r.to) + 1); }
            c.apply(m);
        }
    }
    printf("  %d moves routed, closest approach %.3f squares\n", routed, worst);
    CHECK(worst > 0.49f);
}

static uint32_t fakeNow = 0; static uint32_t fakeClock() { return fakeNow; }
static uint32_t tickingClock() { return fakeNow += 200; }
static void engine() {
    static uint8_t arena[65536]; op_move_t m; simon_limits_t lim = {};
    CHECK(op_engine_bestmove(&lim.base, &m) == SIMON_E_STATE);
    CHECK(op_engine_init(arena, 16) == SIMON_E_ARENA);
    CHECK(op_engine_init(arena + 1, sizeof arena - 1) == 0);
    simon_set_clock(fakeClock); op_engine_new_game();
    lim.base.max_millis = 1000; lim.base.skill = SIMON_SKILL_FROM_SETTINGS;
    int plies = 0;
    while (simon_state() == SIMON_ONGOING && plies < 300) {
        CHECK(simon_begin(&lim) == 1); CHECK(simon_undo_move() == SIMON_E_BUSY); CHECK(simon_state() == SIMON_ONGOING);
        int r, slices = 0; while ((r = op_engine_step(2000, &m)) == 0 && ++slices < 1000) fakeNow += 3000;
        CHECK(r == 1); CHECK(simon_make_move(&m) == 0); plies++;
    }
    printf("  engine self-play: %d plies, state %d\n", plies, simon_state());
    // On the person's time, the way GameController does it: the position is set anew, then he guesses
    op_engine_new_game(); int hits = 0, pondered = 0;
    simon_set("book", 0); simon_set("level", 20); simon_set_clock(tickingClock); lim.base.max_millis = 200;
    auto search = [&] {
        int r, k = 0; while ((r = op_engine_step(2000, &m)) == 0 && ++k < 2000) {}
        CHECK(r == 1); CHECK(simon_make_move(&m) == 0);
    };
    CHECK(simon_begin(&lim) == 1); search();
    for (int i = 0; i < 12 && simon_state() == SIMON_ONGOING; i++) {
        char fen[90]; simon_get_fen(fen, sizeof fen); CHECK(op_engine_set_position_fen(fen) >= 0);
        op_move_t guess = {}, none;
        if (simon_ponder(&lim, &guess) == 1) {
            pondered++;
            for (int k = 0; k < 20; k++) CHECK(op_engine_step(2000, &none) == 0);
            CHECK(simon_make_move(&guess) == 0); CHECK(simon_begin(&lim) == 1);
            simon_info_t info; CHECK(simon_info(&info) >= 0); hits += info.depth > 0;       // it has gone on, not begun anew
        } else CHECK(simon_begin(&lim) == 1);
        search();
    }
    CHECK(pondered > 6); CHECK(hits == pondered);
    printf("  thinking ahead: %d of %d searches went on\n", hits, pondered);
    simon_set("book", 1); simon_set_clock(fakeClock); op_engine_new_game();
    op_engine_new_game();
    for (int i = 0; i < 2; i++) for (const char* s : {"g1f3", "g8f6", "f3g1", "f6g8"}) {
        op_move_t o = {{s[0], s[1], 0}, {s[2], s[3], 0}, 0}; CHECK(simon_make_move(&o) == 0);
    }
    CHECK(simon_state() == SIMON_DRAW_REPETITION); CHECK(simon_undo_move() == 0 && simon_state() == SIMON_ONGOING);
    CHECK(op_engine_set_position_fen("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1") == 0);
    CHECK(op_engine_bestmove(&lim.base, &m) == 0 && op_engine_step(100, &m) == SIMON_E_NO_MOVE);
    CHECK(simon_set("level", 21) < 0 && simon_set("level", 3) == 0);
}

// The board version decides which pins may be driven, so doubt must give 0.
// Feeds a list of readings; returns after how many a stop was reported, or 0.
static int stopAfter(std::initializer_list<int> readings, float mmPerReading = 1) {
    StallDetector d(80); int n = 0;
    for (int r : readings) { if (d.add(r, n * mmPerReading)) return n + 1; n++; }
    return 0;
}
static void stallDetection() {
    CHECK(stopAfter({0, 30, 90, 160, 185, 172, 190, 150, 175, 140, 168, 124, 190}) == 0);     // moving freely
    CHECK(stopAfter({0, 30, 90, 160, 185, 172, 190, 150, 175, 44}) == 10);                    // at the first jump
    CHECK(stopAfter({0, 30, 90, 160, 185, 172, 90, 175}) == 7);                               // whatever the level
    // In a move: the readings of a false alarm on the real board, and those of real stops
    auto move = [](int before, int after) { StallDetector d(80, StallDetector::Rule::Move); d.add(before, 10); return d.add(after, 11); };
    CHECK(!move(336, 436)); CHECK(!move(436, 336)); CHECK(!move(20, 160));
    CHECK(move(104, 2)); CHECK(move(112, 2)); CHECK(move(122, 4)); CHECK(move(436, 40));
    // Braking to a stop: the load falls with the speed. An obstacle makes it fall much more.
    auto brake = [](std::initializer_list<int> r) { StallDetector d(80, StallDetector::Rule::Move); float v = 176; int n = 0; for (int x : r) { n++; if (d.add(x, 10, false, v)) return n; v *= 0.5f; } return 0; };
    CHECK(brake({336, 215, 120, 30, 8}) == 0); CHECK(brake({336, 180, 75, 20}) == 0);
    CHECK(brake({336, 215, 4}) == 3); CHECK(brake({336, 20}) == 2);
    // The real board, 2026-12-25: twice in the last millimetres of braking, with nothing in the way. An obstacle there still counts.
    auto crawl = [](int before, int after) { StallDetector d(80, StallDetector::Rule::Move); d.add(before, 131, false, 12); d.add(before, 132, false, 10); return d.add(after, 132.7f, false, 9); };
    CHECK(!crawl(132, 50)); CHECK(!crawl(142, 58)); CHECK(crawl(132, 30)); CHECK(crawl(142, 4));
    // Falls in two steps, then swings by less than 80: missed by the stock rule alone
    auto steady = [](std::initializer_list<int> r, bool same) { StallDetector d(80); int n = 0; for (int x : r) { n++; if (d.add(x, 10, same)) return n; } return 0; };
    CHECK(steady({158, 188, 178, 162, 152, 178, 168, 158, 182, 172, 158, 108, 60, 60, 138, 90}, true) == 14);
    CHECK(steady({158, 188, 178, 162, 152, 178, 168, 158, 182, 172, 158, 108, 60, 60, 138, 90}, false) == 0);   // braking
    CHECK(steady({134, 212, 150, 190, 140, 205, 134, 200, 212, 140, 160, 134, 134, 200}, true) == 0);           // free, real board
    // Both motors together: which reading makes it stop? a and b in turn, after ten quiet ones each
    auto dip = [](std::initializer_list<int> r, bool steadily) {
        StallDetector s[2] = { StallDetector(80, StallDetector::Rule::Move), StallDetector(80, StallDetector::Rule::Move) }; LoadDip both; int n = 0;
        for (int i = 0; i < 20; i++) { s[i % 2].add(170 + i % 5 * 4, 10, true); if (both.add(s[i % 2].share())) return -1; }
        for (int x : r) { s[n % 2].add(x, 10, steadily); if (both.add(s[n % 2].share())) return n + 1; n++; }
        return 0;
    };
    CHECK(dip({ 90, 120, 95, 130, 100 }, true) >= 3);                 // never below half, but low together: slipping
    CHECK(dip({ 60, 170, 180, 165, 175, 170, 172 }, true) == 0);      // one low reading is noise
    CHECK(dip({ 150, 210, 145, 205, 150, 215, 140, 150 }, true) == 0);
    CHECK(dip({ 120, 110, 100, 90, 80, 70, 60 }, false) == 0);        // braking
    StallDetector corner(80); corner.add(170, 10); corner.restart();
    CHECK(!corner.add(60, 10)); CHECK(!corner.add(130, 10)); CHECK(corner.add(20, 10));
    CHECK(stopAfter({0, 200, 10, 200, 10}, 0.5f) == 0);                                       // still starting
}

// Runs a path and returns the time it took in ms; checks where it ends and that
// the way in between is straight.
static float runLine(linemover::LineMover& m, const linemover::Leg* legs, int n, float* top = nullptr, float* first = nullptr) {
    long a = 0, b = 0, wantA = 0, wantB = 0, startA = 0, startB = 0; int leg = -1; bool fa = true, fb = true, straight = true;
    for (int i = 0; i < n; i++) { wantA += legs[i].a; wantB += legs[i].b; }
    uint32_t t = 0xFFFFF000u; const uint32_t t0 = t;          // across the overflow of the clock
    if (first) *first = m.speed();
    while (m.busy() && t - t0 < 60000000u) {
        if (m.leg() != leg) { leg = m.leg(); fa = m.forward(0); fb = m.forward(1); startA = a; startB = b; }
        const int now = m.leg();
        const int s = m.tick(t);
        if (s & 1) a += fa ? 1 : -1;
        if (s & 2) b += fb ? 1 : -1;
        // cross product of the way so far and the leg, in steps beside the line
        const double len = hypot((double)legs[now].a, (double)legs[now].b);
        if (len > 0 && fabs((double)(a - startA) * legs[now].b - (double)(b - startB) * legs[now].a) / len > 1.01) straight = false;
        if (top && m.speed() > *top) *top = m.speed();
        t += 2;
    }
    CHECK(a == wantA); CHECK(b == wantB); CHECK(straight);
    return (t - t0) / 1000.0f;
}
static linemover::Leg mmLeg(float dx, float dy) { return { lroundf((dy - dx) * 160), lroundf((dx + dy) * 160), hypotf(dx, dy) }; }
static void lineMoving() {
    linemover::LineMover m;
    // Times and top speeds of the stock firmware in emulation, setting 4
    float top = 0;
    linemover::Leg far = mmLeg(-13.4f, 300);
    m.beginTravel(&far, 1, 260, 520);
    float ms = runLine(m, &far, 1, &top);
    CHECK(fabsf(ms - 1660) < 50); CHECK(fabsf(top - 260) < 3);
    linemover::Leg little = mmLeg(-10, 10);
    m.beginTravel(&little, 1, 260, 520);
    CHECK(fabsf(runLine(m, &little, 1) - 330) < 20);
    // e2-e4 with the piece: 103 mm in 0.91 s, starting slowly
    top = 0; float first = 0;
    linemover::Leg pawn = mmLeg(0, 103);
    m.beginCarry(&pawn, 1, 189, { 28, 24, 0.22f }, 160);
    ms = runLine(m, &pawn, 1, &top, &first);
    CHECK(fabsf(ms - 908) < 50); CHECK(first < 32); CHECK(fabsf(top - 189) < 3);
    // The step interval here is 32.97 us: cut to whole microseconds it would run
    // 3 % too fast. 1.0 s at full speed and 0.32 s for speeding up and braking.
    linemover::Leg slanted = mmLeg(-188.5f, -0.6f);
    m.beginTravel(&slanted, 1, 189, 586);
    CHECK(fabsf(runLine(m, &slanted, 1) - (188.5f / 189 + 189 / 586.0f) * 1000) < 8);
    // e4xd5: the diagonal is shorter but takes as long as e2-e4, 0.90 s
    linemover::Leg takes = mmLeg(-52.12f, 52.12f);
    first = 0;
    m.beginCarry(&takes, 1, 189, { 28, 24, 0.22f }, 160);
    CHECK(fabsf(runLine(m, &takes, 1, nullptr, &first) - 904) < 50); CHECK(first < 22);
    // Around corners without stopping
    const linemover::Leg knight[] = { mmLeg(18.9f, 6.4f), mmLeg(12.5f, 87.5f), mmLeg(21.6f, 6.1f) };
    m.beginCarry(knight, 3, 189, { 28, 24, 0.22f }, 160);
    // The stock firmware needs 1.02 s; we take the corners more slowly
    ms = runLine(m, knight, 3);
    CHECK(ms > 1050); CHECK(ms < 1700);
    // At no corner may a motor change its speed by more than 77 mm/s, fast or slow,
    // also if the corners follow each other closely
    const linemover::Leg back[] = { mmLeg(-25, -25), mmLeg(0, -50), mmLeg(-25, -25) };
    const linemover::Leg zigzag[] = { mmLeg(25, 0), mmLeg(0, 5), mmLeg(-5, 0), mmLeg(0, 25) };
    struct { const linemover::Leg* legs; int n; } paths[] = { { knight, 3 }, { back, 3 }, { zigzag, 4 } };
    for (const auto& p : paths) for (float v : { 31.f, 77.f, 183.f, 262.f }) {
        m.beginCarry(p.legs, p.n, v, { 14, 21, 0.42f }, 160);
        float before = 0; int leg = 0; bool gentle = true;
        for (uint32_t t = 0; m.busy(); t += 2) {
            if (m.leg() != leg) {
                const linemover::Leg &x = p.legs[leg], &y = p.legs[m.leg()];
                const float now = m.speed();
                if (fabsf(y.a / y.mm * now - x.a / x.mm * before) / 160 > 80 || fabsf(y.b / y.mm * now - x.b / x.mm * before) / 160 > 80) gentle = false;
                leg = m.leg();
            }
            before = m.speed(); m.tick(t);
        }
        CHECK(gentle);
    }
    // Nothing to do, and odd slopes
    linemover::Leg none = { 0, 0, 0 };
    m.beginTravel(&none, 1, 100, 200); CHECK(!m.busy());
    for (int i = 0; i < 40; i++) {
        linemover::Leg l = { (i * 7919) % 2001 - 1000, (i * 104729) % 1777 - 888, 0 };
        l.mm = hypotf(l.a, l.b) / 226.3f;
        m.beginTravel(&l, 1, 200, 400); runLine(m, &l, 1);
    }
}

static void batteryMeter() {
    BatteryMeter m; CHECK(m.percent() == -1);
    m.add(2938); CHECK(m.percent() == 62);                        // as stock shows it
    BatteryMeter low;  low.add(2300);  CHECK(low.percent() == 0);
    BatteryMeter high; high.add(3900); CHECK(high.percent() == 100);
    m.add(2500); CHECK(m.percent() == 60);                        // slowly
    for (int i = 0; i < 60; i++) m.add(2676);
    CHECK(m.percent() == 25 || m.percent() == 24);
}

static void boardVersions() {
    CHECK(boardVersion(1900, 1920) == 2);
    CHECK(boardVersion(4095, 4095) == 1);
    CHECK(boardVersion(0, 3) == 1);
    CHECK(boardVersion(1748, 1748) == 0);      // just outside version 2
    CHECK(boardVersion(2101, 2110) == 0);
    CHECK(boardVersion(1800, 2000) == 0);      // not steady
}

static std::string sanOf(const char* fen, const char* move) {
    Board b; char out[8]; CHECK(b.setFen(fen));
    const Move m = mv(move); CHECK(b.legal(m));
    CHECK(pgn::san(b, m, out) == (int)strlen(out));
    return out;
}
static std::string textOf(const pgn::Record& r, size_t piece) {
    pgn::Writer w(r); std::string s; char buf[2000];
    while (size_t n = w.fill(buf, piece)) s.append(buf, n);
    CHECK(w.fill(buf, piece) == 0);
    size_t col = 0;
    for (char c : s) { col = c == '\n' ? 0 : col + 1; CHECK(col <= 80); }
    return s;
}
static void notation() {
    #define SAN(fen, move, want) CHECK(sanOf(fen, move) == want)
    SAN(pgn::startPos(), "e2e4", "e4"); SAN(pgn::startPos(), "g1f3", "Nf3");
    SAN("4k3/8/8/8/8/8/8/R3K2R w KQ - 0 1", "e1g1", "O-O"); SAN("4k3/8/8/8/8/8/8/R3K2R w KQ - 0 1", "e1c1", "O-O-O");
    SAN("3k4/8/8/8/8/8/8/R3K2R w KQ - 0 1", "e1c1", "O-O-O+");
    SAN("4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "e5d6", "exd6");               // en passant
    SAN("1n2k3/P7/8/8/8/8/8/4K3 w - - 0 1", "a7b8q", "axb8=Q+"); SAN("1n2k3/P7/8/8/8/8/8/4K3 w - - 0 1", "a7a8n", "a8=N");
    SAN("3k4/8/8/8/8/1N3N2/8/4K3 w - - 0 1", "b3d2", "Nbd2");               // file
    SAN("3k4/8/8/1N6/8/1N6/8/4K3 w - - 0 1", "b5d4", "N5d4");               // same file: rank
    SAN("1k6/8/8/8/4Q2Q/8/8/K6Q w - - 0 1", "h4e1", "Qh4e1");                // both
    SAN("1k6/8/8/8/4Q2Q/8/8/K6Q w - - 0 1", "e4e1", "Qee1");
    SAN("4k3/4r3/8/8/8/4N3/8/3NK3 w - - 0 1", "d1f2", "Nf2");               // the other one is pinned
    SAN("4k3/8/8/8/8/2N3N1/8/4K3 b - - 0 1", "e8d7", "Kd7");
    SAN("6k1/5ppp/8/8/8/8/8/R3K3 w Q - 0 1", "a1a8", "Ra8#"); SAN("6k1/6pp/8/8/8/8/8/R3K3 w Q - 0 1", "a1a8", "Ra8+");
    #undef SAN
    // No two moves of a position may look the same
    uint32_t dice = 1;
    for (int game = 0; game < 30; game++) {
        Board b; Move l[218]; char t[218][8];
        for (int ply = 0; ply < 120 && b.result() == Result::Ongoing; ply++) {
            const int n = b.moves(l, 218);
            bool good = true;
            for (int i = 0; i < n; i++) {
                const int len = pgn::san(b, l[i], t[i]); good &= len >= 2 && len <= 7;
                for (int k = 0; k < i; k++) good &= strcmp(t[i], t[k]) != 0;
            }
            CHECK(good);
            dice = dice * 1103515245 + 12345; b.apply(l[(dice >> 16) % n]);
        }
    }

    // Moves in 16 bits
    for (const char* t : { "a1h8", "h8a1", "e7e8q", "a2a1n", "b7c8r", "g2h1b" }) for (bool simon : { false, true }) {
        const uint16_t v = pgn::pack(mv(t), simon); char back[6];
        moveText(pgn::unpack(v), back); CHECK(!strcmp(back, t)); CHECK(!!(v & pgn::BY_SIMON) == simon);
    }
    char d[11];
    pgn::dateText(0, d); CHECK(!strcmp(d, "\?\?\?\?.\?\?.\?\?"));
    pgn::dateText(1798070399, d); CHECK(!strcmp(d, "2026.12.23"));

    // A whole game, in pieces of any size
    pgn::Record r; Board b; r.start(b);
    auto play = [&](const char* t, bool simon, int level) { const Move m = mv(t); CHECK(b.legal(m)); r.add(m, b.whiteToMove(), simon, level); b.apply(m); };
    play("f2f3", false, 0); play("e7e5", true, 5); play("g2g4", false, 0); play("d8h4", true, 5);
    r.score = pgn::Score::Black; r.reason = b.result(); r.date = 1798070399;
    CHECK(r.bytes() == 128 && b.result() == Result::Checkmate);
    const std::string mate = "[Event \"Casual game\"]\n[Site \"OpenPhantom board\"]\n[Date \"2026.12.23\"]\n[Round \"-\"]\n[White \"Human\"]\n[Black \"Simon 5\"]\n[Result \"0-1\"]\n\n1. f3 e5 2. g4 Qh4# 0-1\n\n";
    for (size_t n : { 1, 7, 100, 2000 }) CHECK(textOf(r, n) == mate);

    // Black begins, from a set-up position; Simon at two levels takes over a side
    CHECK(b.setFen("4k3/8/8/8/8/8/4P3/4K3 b - - 3 40")); r.start(b);
    play("e8e7", false, 0); play("e2e4", false, 0); play("e7e6", true, 3); play("e1e2", false, 0); play("e6e5", true, 7); play("e2e3", false, 0);
    std::string s = textOf(r, 33);
    CHECK(s.find("[SetUp \"1\"]\n[FEN \"4k3/8/8/8/8/8/4P3/4K3 b - - 3 40\"]\n\n") != std::string::npos);
    CHECK(s.find("[Black \"Human and Simon 3-7\"]") != std::string::npos);
    CHECK(s.find("40... Ke7 41. e4 {Simon 3-7 takes over} 41... Ke6 42. Ke2 Ke5 43. Ke3 *\n\n") != std::string::npos);

    // More legal moves than any real game can have: nothing may read or write past the lists
    CHECK(b.setFen("2Q3rk/4Q1pp/1Q4Q1/3Q4/Q4Q2/2Q4Q/4Q3/1Q4QK w - - 0 1")); CHECK(b.moves(nullptr, 0) > 218);
    { Move m; CHECK(pgn::readSan(b, "Zz9", m) == 0); CHECK(pgn::readSan(b, "Kh2", m) == 1);
      chess::MoveDetector d(1); for (int i = 0; i < 3; i++) d.feed(b, b.occupancy(), m);
      for (int i = 0; i < 3; i++) d.feed(b, b.occupancy() & ~(1ULL << chess::parseSquare("h1")), m); }

    // Names: of one or two people, against Simon for either colour, without what breaks a PGN, not cut within a letter
    memset(r.names, 0, sizeof r.names); b = Board(); r.start(b); r.name(true, "  Anna \"A\\\" "); r.name(false, "");
    play("e2e4", false, 0); play("e7e5", false, 0); s = textOf(r, 50);
    CHECK(s.find("[White \"Anna A\"]\n[Black \"Human\"]") != std::string::npos); CHECK(r.bytes() == sizeof r);
    r.name(false, "J\xC3\xB6rg \xC3\x84\xC3\x84\xC3\x84\xC3\x84\xC3\x84\xC3\x84\xC3\x84\xC3\x84\xC3\x84\xC3\x84"); CHECK(!strcmp(r.names[1], "J\xC3\xB6rg \xC3\x84\xC3\x84\xC3\x84\xC3\x84\xC3\x84\xC3\x84\xC3\x84\xC3\x84"));
    r.start(b, pgn::Record::NAMED); r.name(true, "Ben"); r.name(false, ""); b = Board(); play("e2e4", true, 5); play("e7e5", false, 0); s = textOf(r, 50);
    CHECK(s.find("[White \"Simon 5\"]\n[Black \"Ben\"]") != std::string::npos);
    play("g1f3", false, 0); CHECK(textOf(r, 50).find("[White \"Ben and Simon 5\"]") != std::string::npos);
    r.name(true, ""); CHECK(!(r.flags & pgn::Record::NAMED)); CHECK(textOf(r, 50).find("[White \"Human and Simon 5\"]") != std::string::npos);

    // No move at all, and a full record that goes on in the next
    b = Board(); r.start(b); s = textOf(r, 50); CHECK(s.find("]\n\n*\n\n") != std::string::npos);
    static const char* const walk[] = { "g1f3", "g8f6", "f3g1", "f6g8" };
    for (int i = 0; i < pgn::MAX_MOVES; i++) play(walk[i % 4], false, 0);
    r.flags |= pgn::Record::GOES_ON; s = textOf(r, 1400);
    while (s.find('\n') != std::string::npos) s[s.find('\n')] = ' ';
    CHECK(s.find(" 200. Ng1 Ng8 {The game goes on in the next one} * ") != std::string::npos);
    CHECK(r.bytes() == pgn::Record::HEAD + 2 * pgn::MAX_MOVES);
    r.add(mv("e2e4"), true, false, 0); CHECK(r.count == pgn::MAX_MOVES);      // no writing past the end
    r.moves[0] = pgn::pack(mv("a1a8"), false); CHECK(textOf(r, 50).find("Rxa8") == std::string::npos);
}

// A move sent twice is found in the game, in whatever notation, and only at its own place
static void repeatedMoves() {
    Board b; pgn::Record r{};
    r.start(b, 0);
    for (const char* t : { "e2e4", "e7e5", "g1f3", "b8c6", "f1c4", "g8f6", "e1g1", "f6e4" }) { const Move m = mv(t); r.add(m, b.whiteToMove(), false, 0); b.apply(m); }
    CHECK(pgn::isMove(r, 0, "e2e4")); CHECK(pgn::isMove(r, 0, "e4")); CHECK(!pgn::isMove(r, 0, "d4")); CHECK(!pgn::isMove(r, 0, "e2e3"));
    CHECK(pgn::isMove(r, 2, "Nf3")); CHECK(pgn::isMove(r, 2, "Sf3")); CHECK(!pgn::isMove(r, 2, "Nc3")); CHECK(!pgn::isMove(r, 1, "e4"));
    CHECK(pgn::isMove(r, 6, "0-0")); CHECK(pgn::isMove(r, 6, "e1g1")); CHECK(pgn::isMove(r, 7, "Nxe4"));
    for (int i : { -1, 8, 400 }) CHECK(!pgn::isMove(r, i, "e4"));
    for (const char* t : { "", "x", "Kxz", "e9e4", "e2" }) CHECK(!pgn::isMove(r, 0, t));
    // Promotion: without a letter a queen
    Board p; CHECK(p.setFen("8/P6k/8/8/8/8/8/K7 w - - 0 1"));
    pgn::Record q{}; q.start(p, 0); q.add(mv("a7a8q"), true, false, 0);
    CHECK(pgn::isMove(q, 0, "a7a8")); CHECK(pgn::isMove(q, 0, "a8=Q")); CHECK(pgn::isMove(q, 0, "a7a8q")); CHECK(!pgn::isMove(q, 0, "a7a8n")); CHECK(!pgn::isMove(q, 0, "a8=N"));
}

static void leases() {
    using Got = Lease::Got;
    for (const uint32_t t0 : { 1000u, 0xFFFFF000u }) {                 // also when millis() starts again from 0
        Lease l; const char *A = "aaaaaaaaaaaaaaaa", *B = "bbbbbbbbbbbbbbbb", *C = "cccccccccccccccc";
        CHECK(!l.held(t0) && l.lets(nullptr, t0) && l.lets("x", t0) && !l.ranOut(t0));     // nobody: everybody may
        CHECK(l.ask(nullptr, nullptr, false, 30, t0, A) == Got::NoName); CHECK(!l.held(t0));
        CHECK(l.ask("One", nullptr, false, 30, t0, A) == Got::Taken); CHECK(l.left(t0) == 30 && !strcmp(l.name(), "One") && !strcmp(l.token(), A));
        CHECK(l.lets(A, t0) && !l.lets(nullptr, t0) && !l.lets("", t0) && !l.lets(B, t0));
        CHECK(l.ask("Two", nullptr, false, 30, t0 + 1, B) == Got::Held); CHECK(!strcmp(l.name(), "One"));
        CHECK(l.ask(nullptr, A, false, 10, t0 + 20000, B) == Got::Renewed); CHECK(l.left(t0 + 20000) == 10 && !strcmp(l.token(), A));
        CHECK(l.left(t0 + 29999) == 1 && l.held(t0 + 29999) && !l.held(t0 + 30000));
        CHECK(!l.ranOut(t0 + 29999) && l.ranOut(t0 + 30000) && !l.ranOut(t0 + 30001));     // said once
        CHECK(l.ask(nullptr, A, false, 30, t0 + 31000, C) == Got::Taken); CHECK(!strcmp(l.token(), A));       // late, but nobody else had it
        CHECK(l.ask("Two", nullptr, true, 30, t0 + 32000, B) == Got::TakenOver); CHECK(!strcmp(l.name(), "Two") && l.lets(B, t0 + 32000) && !l.lets(A, t0 + 32000));
        CHECK(l.ask("One", A, false, 30, t0 + 33000, C) == Got::Held); CHECK(!l.release(A, t0 + 33000)); CHECK(!l.release(nullptr, t0 + 33000)); CHECK(l.held(t0 + 33000));
        CHECK(l.release(B, t0 + 34000)); CHECK(!l.held(t0 + 34000) && !l.ranOut(t0 + 99000)); CHECK(l.release(B, t0 + 34000));
        CHECK(l.ask(nullptr, B, false, 30, t0 + 35000, C) == Got::NoName);                 // given back is given back
        CHECK(l.ask("One", A, false, 30, t0 + 35000, C) == Got::Taken); CHECK(!strcmp(l.token(), C));
    }
    CHECK(!Lease::goodName("")); CHECK(!Lease::goodName(nullptr)); CHECK(!Lease::goodName("a\nb")); CHECK(Lease::goodName("J\xC3\xB6rg's page"));
    CHECK(Lease::goodName(std::string(40, 'x').c_str())); CHECK(!Lease::goodName(std::string(41, 'x').c_str()));
}

static void lowPoint() {
    LowPoint l; const std::string far(60, 'p');
    CHECK(l.note({ 50000, 30000, 100, "idle", false, 0, 0, nullptr })); CHECK(l.bytes == 50000 && l.ms == 100 && !*l.path);
    CHECK(!l.note({ 50000, 1, 200, "moving", true, 1, 1, "/x" })); CHECK(!l.note({ 50001, 1, 200, "moving", true, 1, 1, "/x" }));
    CHECK(l.ms == 100 && !strcmp(l.doing, "idle"));                                     // the same again is no new low
    CHECK(l.note({ 15432, 9000, 300, "moving", true, 2, 3, far.c_str() }));
    CHECK(l.bytes == 15432 && l.largest == 9000 && l.ms == 300 && l.engine && l.viewers == 2 && l.requests == 3 && !strcmp(l.doing, "moving"));
    CHECK(strlen(l.path) == sizeof l.path - 1);
}

int main() {
    lowPoint();
    boardVersions();
    stallDetection();
    lineMoving();
    batteryMeter();
    leases(); repeatedMoves();
    login(); rules(); notation(); detector(); search(); wrongMoves(); corners(); readNotation(); readGames(); planner(); engine();
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
