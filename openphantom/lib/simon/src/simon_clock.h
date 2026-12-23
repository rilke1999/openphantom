/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_clock.h - both players' chess clocks, for the firmware.
 *
 * Optional: the engine does not need it, and it does not need the engine.  It
 * is a piece of arithmetic on one structure that belongs to the caller; it
 * reads no timer, allocates nothing and keeps nothing elsewhere.
 * docs/CLOCKS.md explains the kinds of time control with examples.
 *
 *     simon_clock_setup(&clock, &control, &control);
 *     simon_clock_start(&clock, 0, now_us);          White thinks
 *     simon_clock_move(&clock, now_us);              White has moved, Black thinks
 *
 * Conventions
 *   - `now_us` is the counter that simon_set_clock wants as well: free-running
 *     MICROseconds, 32 bits, may start anywhere and wrap.  Because it wraps
 *     after 71 minutes, a running clock must be looked at once an hour at
 *     least, with any function that takes now_us.  A display does so by itself.
 *     A reading up to a minute older than the last one counts as no time.
 *   - Times are in milliseconds.  How often the clock is looked at makes no
 *     difference to them.
 *   - `side` is 0 = White, 1 = Black, as in simon.h.
 *   - The error numbers are those of simon.h.  A null `clock` is not looked for.
 */
#ifndef SIMON_CLOCK_H
#define SIMON_CLOCK_H

#include "simon.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Time controls ------------------------------------------------------- */

typedef enum {
    SIMON_TIME_NONE = 0,         /* no limit; the clock only tells the time used */
    SIMON_TIME_INCREMENT,        /* bonus_ms is added after each move         */
    SIMON_TIME_DELAY,            /* the clock waits bonus_ms before it runs   */
    SIMON_TIME_BRONSTEIN,        /* after the move the time used comes back,
                                    but at most bonus_ms                      */
    SIMON_TIME_PER_MOVE          /* period[0].time_ms for each single move,
                                    what is left of it is lost                */
} simon_time_kind_t;

typedef struct {
    uint32_t time_ms;            /* added to the clock when the period begins */
    uint32_t bonus_ms;           /* for the moves made in it, 0 = none        */
    uint16_t moves;              /* moves to make in it, 0 = rest of the game */
} simon_period_t;

#define SIMON_PERIODS 4

/* Periods follow each other; time_ms 0 ends the list.  A last period with a
 * number of moves repeats for ever.  All zero means: no limit. */
typedef struct {
    simon_period_t period[SIMON_PERIODS];
    uint8_t kind;                /* simon_time_kind_t                         */
} simon_time_control_t;

/* The usual ones, for a menu.  Store the choice by `name`. */
typedef struct {
    const char *name;            /* "blitz-3-2": stable                       */
    const char *title;           /* "Blitz, 3 min + 2 s a move": for people   */
    simon_time_control_t control;
} simon_time_preset_t;

int simon_time_preset_count(void);
const simon_time_preset_t *simon_time_preset(int index); /* NULL past the end */

/* ---- The clock ------------------------------------------------------------ */

/* So many half-moves can be taken back: 16 moves of each side. */
#define SIMON_CLOCK_TAKEBACK 32

/* 160 bytes on a 32-bit processor.  To be read if wanted, but written by the
 * functions below only.  A paused clock may be stored and used again after a
 * restart; `control` must then be pointed to the time controls anew. */
typedef struct {
    const simon_time_control_t *control[2];
    uint32_t left_ms[2];         /* at the beginning of the turn              */
    uint32_t used_ms;            /* in this turn so far                       */
    uint32_t counted_us;         /* now_us up to which used_ms has counted    */
    uint32_t before_ms[SIMON_CLOCK_TAKEBACK]; /* left_ms of the side that made
                                    the move, before it; a ring               */
    uint16_t moves[2];           /* made by each side                         */
    uint8_t  kept;               /* entries of before_ms that are valid       */
    uint8_t  side;               /* whose turn it is                          */
    uint8_t  running;            /* 0 = paused                                */
    uint8_t  fallen;             /* simon_flag_t                              */
} simon_clock_t;

/* Both clocks full and paused, White's turn.  NULL = no limit for that side.
 * The controls are not copied and must stay in place, in flash or in memory.
 * SIMON_E_ARGUMENT, and nothing changed, if a control makes no sense. */
int simon_clock_setup(simon_clock_t *clock, const simon_time_control_t *white,
                      const simon_time_control_t *black);

/* The game begins, `side` is to move.  SIMON_E_STATE once a move was made. */
int simon_clock_start(simon_clock_t *clock, int side, uint32_t now_us);

/* The side to move has moved: its clock stops, the other's runs.  If the clock
 * is paused, the turn passes and it stays paused.
 * Returns 1 = done, 0 = too late: the flag had fallen, nothing is changed. */
int simon_clock_move(simon_clock_t *clock, uint32_t now_us);

/* Neither clock runs: a menu is open, or pieces are being set up or driven.
 * Pausing a paused clock and resuming a running one do nothing.  Resume
 * returns SIMON_E_STATE after a flag has fallen. */
int simon_clock_pause(simon_clock_t *clock, uint32_t now_us);
int simon_clock_resume(simon_clock_t *clock, uint32_t now_us);

/* Takes back the last move: both clocks are as they were when the turn of that
 * move began, a fallen flag is up again.  The clock is paused until
 * simon_clock_resume, since the pieces have to go back first.
 * SIMON_E_MOVE if there is no move, or none remembered any more. */
int simon_clock_takeback(simon_clock_t *clock);

/* Gives a side more time, as an arbiter does, or to play on after its flag has
 * fallen: the flag is up again then, and the clock paused until resumed.  Time
 * given stays given when moves are taken back.
 * SIMON_E_ARGUMENT for no time at all or a side without a limit. */
int simon_clock_give(simon_clock_t *clock, int side, uint32_t ms, uint32_t now_us);

/* ---- Reading it ------------------------------------------------------------ */

#define SIMON_NO_LIMIT 0xffffffffu

/* What the clock of `side` shows, in ms; SIMON_NO_LIMIT without a limit.
 * It is 0 exactly when the flag has fallen. */
uint32_t simon_clock_left(simon_clock_t *clock, int side, uint32_t now_us);

/* Time used in this turn, in ms, pauses not counted. */
uint32_t simon_clock_used(simon_clock_t *clock, uint32_t now_us);

/* What remains of the delay before the clock of the side to move runs, in ms;
 * 0 with every kind but SIMON_TIME_DELAY. */
uint32_t simon_clock_delay(simon_clock_t *clock, uint32_t now_us);

typedef enum { SIMON_FLAG_NONE = 0, SIMON_FLAG_WHITE, SIMON_FLAG_BLACK } simon_flag_t;

/* Whose flag has fallen; it falls when the time shown reaches 0.  Both clocks
 * then stand still.  Whether that loses or, for want of material, draws is for
 * the rules of the game to say. */
int simon_clock_flag(simon_clock_t *clock, uint32_t now_us);

/* Tells the engine about the clock of the side to move, right before
 * simon_begin.  Sets remaining_ms, increment_ms and moves_to_go, and with time
 * per move base.max_millis, where a smaller value of the caller stays.
 * Everything else in *limits is left alone, so fill it anew for every move.
 * Returns 1 = done, 0 = the flag has fallen, *limits unchanged. */
int simon_clock_limits(simon_clock_t *clock, uint32_t now_us, simon_limits_t *limits);

#ifdef __cplusplus
}
#endif
#endif /* SIMON_CLOCK_H */
