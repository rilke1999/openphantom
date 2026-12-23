/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_coach.h - for the person at the board: is the position set up right,
 * was the last move good, and what speaks for the move the engine suggests.
 *
 * Works on the engine and the game of simon.h; op_engine_init comes first.  A
 * firmware that calls none of this pays nothing for it if it links with
 * --gc-sections, as both ESP32 build systems do.
 *
 * All texts are English.  Each has a number beside it, so that a firmware can
 * show its own words in another language.
 */
#ifndef SIMON_COACH_H
#define SIMON_COACH_H

#include "simon.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- A position that was set up ------------------------------------------- */

typedef enum {
    SIMON_FAULT_NONE = 0,
    SIMON_FAULT_TEXT,            /* not a FEN at all                          */
    SIMON_FAULT_NO_KING,
    SIMON_FAULT_KINGS,           /* more than one king of a colour            */
    SIMON_FAULT_PAWN_ROW,        /* a pawn on the first or last row           */
    SIMON_FAULT_PAWNS,           /* more than eight pawns                     */
    SIMON_FAULT_PIECES,          /* more pieces than promotions can explain   */
    SIMON_FAULT_KINGS_TOUCH,
    SIMON_FAULT_CHECK,           /* the side that is not to move is in check:
                                    a misread piece, or the wrong side to move*/
    SIMON_FAULTS
} simon_fault_kind_t;

typedef struct {
    uint8_t kind;                /* simon_fault_kind_t                        */
    uint8_t side;                /* whose fault it is: 0 = White, 1 = Black   */
    char    square[3];           /* where, or ""                              */
} simon_fault_t;

/* Looks at a FEN without touching the game.  Returns 0 = possible, 1 = not,
 * and why in *fault; <0 = error.  A little stricter than
 * op_engine_set_position_fen, which also takes nine queens and nine pawns. */
int simon_check_fen(const char *fen, simon_fault_t *fault);

const char *simon_fault_text(int kind);        /* "There is no king." */

/* ---- Why this move? ------------------------------------------------------------ */

typedef enum {
    SIMON_WHY_NOTHING = 0,
    SIMON_WHY_MATE,              /* mates, or forces mate in `moves`          */
    SIMON_WHY_WINS,              /* takes this piece and comes out ahead      */
    SIMON_WHY_PROMOTES,
    SIMON_WHY_THREATENS_MATE,    /* mate next move, if nothing is done        */
    SIMON_WHY_SAVES,             /* this piece was about to be lost           */
    SIMON_WHY_THREATENS,         /* could win this piece next                 */
    SIMON_WHY_EXCHANGES,         /* takes a piece for one of equal value      */
    SIMON_WHY_CHECK,
    SIMON_WHY_CASTLES,
    SIMON_WHYS
} simon_why_kind_t;

typedef struct {
    uint8_t kind;                /* simon_why_kind_t                          */
    uint8_t moves;               /* with SIMON_WHY_MATE                       */
    char    piece;               /* 'p', 'n', 'b', 'r', 'q' or 0              */
    char    square[3];           /* where it stands, or ""                    */
} simon_why_t;

/* What speaks for a legal move in the present position, most important first;
 * at most `max` reasons.  Returns how many.  Seen from the board, one move
 * ahead; the distance to mate comes from the last search if it was about this
 * move.  0 means a quiet move that needs a longer explanation than this. */
int simon_why(const op_move_t *move, simon_why_t *out, int max);

/* "wins the knight on e5".  48 bytes always suffice. */
int simon_why_text(const simon_why_t *why, char *buffer, size_t bytes);

/* ---- Was the last move good? ------------------------------------------------------ */

typedef enum {
    SIMON_MOVE_BEST = 0,         /* the engine would have played it           */
    SIMON_MOVE_GOOD,
    SIMON_MOVE_INACCURACY,
    SIMON_MOVE_MISTAKE,
    SIMON_MOVE_BLUNDER
} simon_verdict_t;

typedef struct {
    /* the result */
    uint8_t   verdict;           /* simon_verdict_t                           */
    op_move_t played, better;    /* `better` is what the engine prefers       */
    int32_t   played_cp;         /* both values in hundredths of a pawn, for  */
    int32_t   better_cp;         /* the side that has moved                   */
    /* the engine's own */
    uint8_t   phase, hopeless[2];
    uint16_t  hopeless_at[2];
    simon_limits_t limits;
} simon_judge_t;

/* Judges the last move made, in slices like a search: start, then step until it
 * returns 1 (0 = not yet, <0 = error, and it is over).  `limits` holds for each
 * of two searches (NULL: 1 s); its skill is ignored.  In between the last move
 * is taken back for a while, so ask nothing about the game and make no moves.
 * Afterwards the game is as before; thinking on the person's time has ended.
 * cancel ends it early and restores the game as well.
 *
 * Start returns SIMON_E_MOVE if there is no last move, SIMON_E_BUSY during a
 * search.
 *
 * The verdict weighs what the move cost by what was at stake: a pawn lost from an
 * even position is a mistake, a pawn less with a queen ahead is nothing. */
int simon_judge_start(simon_judge_t *judge, const simon_limits_t *limits);
int simon_judge_step(simon_judge_t *judge, uint32_t budget_micros);
int simon_judge_cancel(simon_judge_t *judge);

const char *simon_verdict_text(int verdict);   /* "mistake" */

#ifdef __cplusplus
}
#endif
#endif /* SIMON_COACH_H */
