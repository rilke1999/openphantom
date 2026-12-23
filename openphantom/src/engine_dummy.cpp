// SPDX-License-Identifier: MIT
// ============================================================================
//  engine_dummy.cpp — PLACEHOLDER for the Simon engine
// ----------------------------------------------------------------------------
//  Implements openphantom_engine.h and simon.h so that the firmware can be
//  built and tried before the engine exists. It plays RANDOM LEGAL MOVES after
//  pretending to think, and evaluates nothing (score, depth and pv stay empty).
//
//  To put the real engine in: add its sources to src/ and build with
//  -DOPENPHANTOM_ENGINE_SIMON. Nothing else in the firmware changes.
// ============================================================================
#ifndef OPENPHANTOM_ENGINE_SIMON
#include "simon.h"
#include "ChessBoard.h"
#include <new>

namespace {

constexpr int MAX_HISTORY = 448;
constexpr uint32_t PRETEND_US = 300000;      // looks like thinking, stays short

struct State {
    chess::Board board, start;
    chess::Move  hist[MAX_HISTORY];
    int      moves;
    bool     busy;
    uint32_t t0, budgetUs, waitedUs, nodes, rng;
};
State* S = nullptr;                           // lives in the arena
simon_clock_fn now_ = nullptr;

const simon_setting_t SETTINGS[] = {
    { "level",     "Playing strength",         nullptr, 0,  20,         20,   SIMON_NUMBER },
    { "move_time", "Time per move (ms)",       nullptr, 50, 3600000,    5000, SIMON_NUMBER },
    { "depth",     "Half-moves to look ahead", nullptr, 0,  60,         0,    SIMON_NUMBER },
    { "nodes",     "Positions per move",       nullptr, 0,  1000000000, 0,    SIMON_NUMBER },
    { "seed",      "Seed (0 = random)",        nullptr, 0,  2147483647, 0,    SIMON_NUMBER },
};
constexpr int SETTING_COUNT = sizeof SETTINGS / sizeof SETTINGS[0];
int32_t values_[SETTING_COUNT];

int find(const char* name) {
    for (int i = 0; name && i < SETTING_COUNT; i++) if (!strcmp(SETTINGS[i].name, name)) return i;
    return -1;
}
void toApi(const chess::Move& m, op_move_t* o) {
    chess::squareName(m.from, o->from); chess::squareName(m.to, o->to); o->promo = m.promo;
}
bool fromApi(const op_move_t* o, chess::Move& m) {
    const int a = chess::parseSquare(o->from), b = chess::parseSquare(o->to);
    if (a < 0 || b < 0) return false;
    m.from = (uint8_t)a; m.to = (uint8_t)b; m.promo = o->promo;
    return true;
}
bool pick(op_move_t* out) {
    chess::Move list[218];
    const int n = S->board.moves(list, 218);
    if (!n) return false;
    S->rng ^= S->rng << 13; S->rng ^= S->rng >> 17; S->rng ^= S->rng << 5;   // xorshift
    S->nodes = (uint32_t)n;
    toApi(list[S->rng % (uint32_t)n], out);
    return true;
}
bool isRepetition() {
    chess::Board b = S->start; int same = 0;
    const uint64_t k = S->board.key();
    for (int i = 0; ; i++) { same += b.key() == k; if (i == S->moves) break; b.apply(S->hist[i]); }
    return same >= 3;
}

} // namespace

extern "C" {

int op_engine_init(void* arena, size_t bytes) {
    S = nullptr;
    if (!arena || bytes < simon_arena_min()) return SIMON_E_ARENA;
    const uintptr_t a = ((uintptr_t)arena + 7) & ~(uintptr_t)7;
    S = new ((void*)a) State();
    S->rng = 2463534242u;
    for (int i = 0; i < SETTING_COUNT; i++) values_[i] = SETTINGS[i].preset;
    return SIMON_OK;
}
void op_engine_new_game(void) {
    if (!S) return;
    S->board = S->start = chess::Board(); S->moves = 0; S->busy = false;
}
int op_engine_set_position_fen(const char* fen) {
    if (!S) return SIMON_E_STATE;
    chess::Board b;
    if (!b.setFen(fen)) return SIMON_E_FEN;
    S->board = S->start = b; S->moves = 0; S->busy = false;
    return SIMON_OK;
}
int op_engine_bestmove(const op_engine_limits_t* lim, op_move_t* out) {
    if (!S) return SIMON_E_STATE;
    if (S->busy) return SIMON_E_BUSY;
    if (!lim || !out) return SIMON_E_ARGUMENT;
    return pick(out) ? 1 : 0;
}
int op_engine_step(uint32_t budget, op_move_t* out) {
    if (!S) return SIMON_E_STATE;
    if (!out) return SIMON_E_ARGUMENT;
    if (!S->busy) {
        const int r = simon_begin(nullptr);
        if (r < 0) return r;
        if (r == 0) return SIMON_E_NO_MOVE;
    }
    S->waitedUs += budget ? budget : 1;
    if ((now_ ? now_() - S->t0 : S->waitedUs) < S->budgetUs) return 0;
    S->busy = false;
    return pick(out) ? 1 : SIMON_E_NO_MOVE;
}
const char* op_engine_name(void) { return "Dummy (random moves)"; }

void simon_set_clock(simon_clock_fn f) { now_ = f; }
int simon_begin(const simon_limits_t* l) {
    if (!S) return SIMON_E_STATE;
    if (S->busy) return SIMON_E_BUSY;
    if (!S->board.moves(nullptr, 0)) return 0;
    const uint32_t ms = l && l->base.max_millis ? l->base.max_millis : (uint32_t)values_[1];
    S->budgetUs = ms < PRETEND_US / 1000 ? ms * 1000 : PRETEND_US;
    S->t0 = now_ ? now_() : 0; S->waitedUs = 0; S->busy = true;
    S->rng = values_[4] ? (uint32_t)values_[4] + (uint32_t)S->moves : (S->rng ^ S->t0 ^ 0x9E3779B9u);
    if (!S->rng) S->rng = 1;
    return 1;
}
int simon_abort(op_move_t* out) {
    if (!S) return SIMON_E_STATE;
    if (!out) return SIMON_E_ARGUMENT;
    S->busy = false;
    return pick(out) ? 1 : 0;
}
int simon_make_move(const op_move_t* mv) {
    if (!S) return SIMON_E_STATE;
    if (S->busy) return SIMON_E_BUSY;
    chess::Move m;
    if (!mv) return SIMON_E_ARGUMENT;
    if (!fromApi(mv, m) || !S->board.legal(m)) return SIMON_E_MOVE;
    if (S->moves == MAX_HISTORY) { S->start = S->board; S->moves = 0; }
    S->hist[S->moves++] = m; S->board.apply(m);
    return SIMON_OK;
}
int simon_undo_move(void) {
    if (!S) return SIMON_E_STATE;
    if (S->busy) return SIMON_E_BUSY;
    if (!S->moves) return SIMON_E_MOVE;
    S->moves--; S->board = S->start;
    for (int i = 0; i < S->moves; i++) S->board.apply(S->hist[i]);
    return SIMON_OK;
}
int simon_state(void) {
    if (!S) return SIMON_E_STATE;
    if (S->busy) return SIMON_E_BUSY;
    switch (S->board.result()) {
        case chess::Result::Checkmate:  return SIMON_CHECKMATE;
        case chess::Result::Stalemate:  return SIMON_STALEMATE;
        case chess::Result::FiftyMoves: return SIMON_DRAW_FIFTY;
        case chess::Result::Material:   return SIMON_DRAW_MATERIAL;
        default: return isRepetition() ? SIMON_DRAW_REPETITION : SIMON_ONGOING;
    }
}
int simon_in_check(void)     { return !S ? SIMON_E_STATE : S->busy ? SIMON_E_BUSY : S->board.inCheck(); }
int simon_side_to_move(void) { return !S ? SIMON_E_STATE : S->busy ? SIMON_E_BUSY : !S->board.whiteToMove(); }
int simon_legal_moves(const char* square, op_move_t* out, int max) {
    if (!S) return SIMON_E_STATE;
    if (S->busy) return SIMON_E_BUSY;
    const int from = square ? chess::parseSquare(square) : -1;
    if ((square && from < 0) || max < 0 || (max && !out)) return SIMON_E_ARGUMENT;
    chess::Move list[218]; int k = 0;
    const int n = S->board.moves(list, 218);
    for (int i = 0; i < n; i++) if (!square || list[i].from == from) { if (k < max) toApi(list[i], &out[k]); k++; }
    return k;
}
int simon_get_fen(char* buffer, size_t bytes) {
    if (!S) return SIMON_E_STATE;
    if (!buffer || bytes < 90) return SIMON_E_ARGUMENT;
    S->board.fen(buffer, bytes);
    return SIMON_OK;
}
int simon_info(simon_info_t* out) {
    if (!S) return SIMON_E_STATE;
    if (!out) return SIMON_E_ARGUMENT;
    memset(out, 0, sizeof *out);
    out->nodes = S->nodes; out->micros = now_ ? now_() - S->t0 : 0;
    return SIMON_OK;
}
int simon_setting_count(void) { return SETTING_COUNT; }
const simon_setting_t* simon_setting(int i) { return i >= 0 && i < SETTING_COUNT ? &SETTINGS[i] : nullptr; }
int simon_get(const char* name, int32_t* v) {
    const int i = find(name);
    if (i < 0 || !v) return SIMON_E_ARGUMENT;
    *v = values_[i]; return SIMON_OK;
}
int simon_set(const char* name, int32_t v) {
    const int i = find(name);
    if (i < 0 || v < SETTINGS[i].min || v > SETTINGS[i].max) return SIMON_E_ARGUMENT;
    values_[i] = v; return SIMON_OK;
}
size_t simon_arena_min(void)  { return sizeof(State) + 8; }
size_t simon_arena_used(void) { return S ? sizeof(State) : 0; }

} // extern "C"
#endif // OPENPHANTOM_ENGINE_SIMON
