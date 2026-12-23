// openphantom_engine.h  — implemented by the engine, called by the firmware.
// The contract as received.  The include guard is the only change: without it a
// file that includes both this header and simon.h does not compile.
//
// This is the stable ABI seam between the firmware and a local chess engine.
// A firmware that includes ONLY this header links and plays against any engine
// that implements these symbols (see src/engine_null.cpp for the trivial one).
// The optional, richer surface a particular engine may add lives in its own
// header (e.g. simon.h) and never changes what is below.
//
// Full spec and rationale: docs/ENGINE-API.md.
#ifndef OPENPHANTOM_ENGINE_H
#define OPENPHANTOM_ENGINE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char from[3];   // origin square, e.g. "e2"  (null-terminated)
    char to[3];     // target square, e.g. "e4"
    char promo;     // 'q','r','b','n' for a promotion, else 0
} op_move_t;

typedef struct {
    uint32_t max_millis;   // think-time budget in ms (0 = ignore, use max_depth)
    uint16_t max_depth;    // ply cap (0 = no explicit cap, bounded by time/arena)
    uint8_t  skill;        // 0..20 difficulty (0 = weakest/random-ish, 20 = full)
} op_engine_limits_t;

// One-time init. The firmware passes the dedicated work arena; the engine must
// use ONLY this memory. Returns 0 on success, <0 on error (e.g. arena too small).
int  op_engine_init(void *arena, size_t arena_bytes);

// Start a fresh game (reset any internal state, clear the TT).
void op_engine_new_game(void);

// Set the position to think about, as Forsyth–Edwards Notation (FEN), including
// side to move, castling rights, en passant, and the halfmove/fullmove counters.
// Returns 0 on success, <0 if the FEN is invalid.
int  op_engine_set_position_fen(const char *fen);

// Compute a move for the side to move, within `lim`. Returns:
//   1  = move produced in *out
//   0  = no legal move (checkmate or stalemate — *out is unset)
//  <0  = error
int  op_engine_bestmove(const op_engine_limits_t *lim, op_move_t *out);

// OPTIONAL cooperative search. If provided, the firmware calls this repeatedly
// with a small per-slice micro-budget so the search never starves the RTOS.
//   returns 1 = done (move in *out), 0 = needs more slices, <0 = error.
// If the engine cannot slice, implement it to just call bestmove once and return 1.
int  op_engine_step(uint32_t budget_micros, op_move_t *out);

// Human-readable engine name/version, e.g. "CSsim 0.1". Static string.
const char *op_engine_name(void);

#ifdef __cplusplus
}
#endif

#endif // OPENPHANTOM_ENGINE_H
