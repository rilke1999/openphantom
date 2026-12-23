// SPDX-License-Identifier: MIT
// Desktop tests for the parts that need no hardware. Run: test/native/run.sh
#include "BoardPins.h"
#include "ChessBoard.h"
#include "PathPlanner.h"
#include "simon.h"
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
static void engine() {
    static uint8_t arena[32768]; op_move_t m; simon_limits_t lim = {};
    CHECK(op_engine_bestmove(&lim.base, &m) == SIMON_E_STATE);
    CHECK(op_engine_init(arena, 16) == SIMON_E_ARENA);
    CHECK(op_engine_init(arena + 1, sizeof arena - 1) == 0);
    simon_set_clock(fakeClock); op_engine_new_game();
    lim.base.max_millis = 1000; lim.base.skill = SIMON_SKILL_FROM_SETTINGS;
    int plies = 0;
    while (simon_state() == SIMON_ONGOING && plies < 300) {
        CHECK(simon_begin(&lim) == 1); CHECK(simon_begin(&lim) == SIMON_E_BUSY); CHECK(simon_state() == SIMON_E_BUSY);
        int r, slices = 0; while ((r = op_engine_step(2000, &m)) == 0 && ++slices < 1000) fakeNow += 3000;
        CHECK(r == 1 && slices > 10); CHECK(simon_make_move(&m) == 0); plies++;
    }
    printf("  engine self-play: %d plies, state %d\n", plies, simon_state());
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
static void boardVersions() {
    CHECK(boardVersion(1900, 1920) == 2);
    CHECK(boardVersion(4095, 4095) == 1);
    CHECK(boardVersion(0, 3) == 1);
    CHECK(boardVersion(1748, 1748) == 0);      // just outside version 2
    CHECK(boardVersion(2101, 2110) == 0);
    CHECK(boardVersion(1800, 2000) == 0);      // not steady
}

int main() {
    boardVersions();
    rules(); detector(); planner(); engine();
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
