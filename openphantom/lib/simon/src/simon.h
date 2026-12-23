/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon.h - what Simon offers beyond openphantom_engine.h.
 *
 * openphantom_engine.h is the contract as it was received and stays untouched:
 * a firmware that includes only that header links and works.  Everything here
 * is additional and may be called in any mixture with the op_engine_* calls;
 * the move and limits types are shared.
 *
 * Conventions
 *   - One engine, one calling task, not reentrant (as in the contract).
 *   - Functions return 0 or a positive value on success and a negative
 *     SIMON_E_* on error, unless their comment says otherwise.
 *   - No call allocates, blocks, prints or touches the operating system.
 */
#ifndef SIMON_H
#define SIMON_H

#include "openphantom_engine.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Grows by one whenever this header gains something; nothing is ever removed. */
#define SIMON_API 2

enum {
    SIMON_OK         =  0,
    SIMON_E_STATE    = -1,  /* op_engine_init has not succeeded yet           */
    SIMON_E_ARENA    = -2,  /* arena missing or smaller than simon_arena_min()*/
    SIMON_E_FEN      = -3,  /* not a FEN, or not a possible position          */
    SIMON_E_MOVE     = -4,  /* move is not legal here                         */
    SIMON_E_ARGUMENT = -5,  /* null pointer, unknown setting, out of range    */
    SIMON_E_BUSY     = -6,  /* a sliced search is under way: finish or abort  */
    SIMON_E_NO_MOVE  = -7   /* op_engine_step only: mate or stalemate, there
                               is nothing to search (its 0 means "go on")     */
};

/* ---- Clock ------------------------------------------------------------- */

/* A free-running counter of MICROseconds.  It may start anywhere and wrap at
 * 2^32 (71 minutes): only differences are used.  One clock in microseconds
 * serves both max_millis and the slices of op_engine_step, which a
 * millisecond clock could not resolve.  On the ESP32: a wrapper around
 * esp_timer_get_time() or micros().
 *
 * May be called before op_engine_init and survives it.  Without a clock the
 * engine converts time into positions searched with a fixed, documented rate,
 * so a time limit always ends the search, though only roughly on time. */
typedef uint32_t (*simon_clock_fn)(void);
void simon_set_clock(simon_clock_fn now_us);

/* ---- Thinking in slices ------------------------------------------------ */

/* Use the "level" setting rather than a level given with the limits. */
#define SIMON_SKILL_FROM_SETTINGS 255

typedef struct {
    op_engine_limits_t base;     /* as received; skill may be ..FROM_SETTINGS */
    uint32_t remaining_ms;       /* until the flag of the side to move falls,
                                    0 = no chess clock                        */
    uint32_t increment_ms;       /* comes back after the move (also a delay)  */
    uint32_t max_nodes;          /* positions to search, 0 = no cap;
                                    with a fixed seed this is repeatable      */
    uint16_t moves_to_go;        /* moves to the next time control, 0 = all   */
} simon_limits_t;

/* Starts a sliced search of the current position and returns at once.
 * NULL takes everything from the settings.  Then call op_engine_step until it
 * returns 1.  op_engine_step without simon_begin starts one by itself with the
 * limits from the settings.
 * Returns 1 = started, 0 = no legal move, <0 = error. */
int simon_begin(const simon_limits_t *limits);

/* Ends a sliced search now.  Returns 1 with the best move so far in *out - a
 * legal move even if not a single step was made - or 0 if there is none. */
int simon_abort(op_move_t *out);

/* ---- Thinking on the person's time --------------------------------------- */

/* Call it when the engine's move has been made and the person is to move.  The
 * engine guesses the reply (in *guess, which may be NULL) and thinks about its
 * own answer to it in the same slices: op_engine_step works on and returns 0
 * every time.
 *
 * Nothing else changes for the firmware.  It reports the person's move with
 * simon_make_move and starts the engine with simon_begin or op_engine_bestmove
 * as usual.  If the guess was right, that search goes on instead of beginning
 * anew, and the time already spent counts; if not, the engine starts afresh.
 *
 * Returns 1 = thinking, 0 = nothing to think about (no guess, the reply leads
 * into the opening book, the setting "ponder" is off), <0 = error. */
int simon_ponder(const simon_limits_t *limits, op_move_t *guess);

/* ---- The game ----------------------------------------------------------- */

/* A FEN cannot tell a threefold repetition.  Set the starting position once
 * (op_engine_new_game sets the normal one), then report every move of both
 * sides here, and the engine knows the whole game. */
int simon_make_move(const op_move_t *move);

/* Takes back the last move reported.  SIMON_E_MOVE if there is none. */
int simon_undo_move(void);

typedef enum {
    SIMON_ONGOING = 0,
    SIMON_CHECKMATE,             /* the side to move has lost                 */
    SIMON_STALEMATE,
    SIMON_DRAW_REPETITION,       /* the position is there for the third time  */
    SIMON_DRAW_FIFTY,            /* fifty moves without capture or pawn move  */
    SIMON_DRAW_MATERIAL          /* neither side can give mate any more       */
} simon_state_t;

int simon_state(void);           /* a simon_state_t, or <0                    */
int simon_in_check(void);        /* 1 = the king of the side to move          */
int simon_side_to_move(void);    /* 0 = White, 1 = Black                      */

/* Can this side still give mate by any series of moves?  When the time of one
 * side has run out and this is 0 for the other, the game is drawn. */
int simon_can_mate(int side);

/* These questions, and the ones below, may be asked while a search is under
 * way: they are about the game, not about what the engine is looking at. */

/* Legal moves of the piece on `square` ("e2"), or of all pieces if NULL.
 * Writes at most `max` of them and returns how many there are; a promotion
 * counts as four moves.  No position has more than 218. */
int simon_legal_moves(const char *square, op_move_t *out, int max);

/* Writes the current position as FEN.  90 bytes always suffice. */
int simon_get_fen(char *buffer, size_t bytes);

/* ---- What the engine thinks --------------------------------------------- */

#define SIMON_PV_MAX 8

typedef struct {
    int32_t   score_cp;          /* hundredths of a pawn, + = good for the
                                    side to move                              */
    int16_t   mate_in;           /* moves to mate: + giving, - receiving, 0 = none */
    uint8_t   depth;             /* last depth finished, in half-moves        */
    uint8_t   seldepth;          /* deepest line looked at                    */
    uint32_t  nodes;             /* positions searched                        */
    uint32_t  micros;            /* time used, 0 without a clock              */
    uint8_t   from_book;
    uint8_t   resign;            /* 1 = the engine gives up: hopeless for the
                                    third move running (setting "resign")     */
    uint8_t   accept_draw;       /* 1 = the engine takes a draw if offered now
                                    (setting "draws")                         */
    uint8_t   pv_length;
    op_move_t pv[SIMON_PV_MAX];  /* the line expected; pv[0] is the move      */
} simon_info_t;

/* About the search under way or the last one finished. */
int simon_info(simon_info_t *out);

/* ---- Settings ----------------------------------------------------------- */

/* A self-describing table, so that a settings page can be built from it.
 * Settings hold for all following searches and games, until changed or until
 * op_engine_init.  Store them by `name`: names stay, numbers may move. */

typedef enum { SIMON_SWITCH = 0, SIMON_NUMBER, SIMON_CHOICE } simon_kind_t;

typedef struct {
    const char *name;            /* "level": stable, for storage and requests */
    const char *title;           /* "Playing strength": for people            */
    const char *const *choices;  /* SIMON_CHOICE: max-min+1 texts, else NULL  */
    int32_t min, max, preset;
    uint8_t kind;                /* simon_kind_t                              */
} simon_setting_t;

int simon_setting_count(void);
const simon_setting_t *simon_setting(int index);         /* NULL past the end */
int simon_get(const char *name, int32_t *value);
int simon_set(const char *name, int32_t value);

/* ---- A level that follows the person -------------------------------------- */

/* Call it when a game is over: 1 = the person has won, 0 = drawn, -1 = lost,
 * by whatever way it ended.  With the setting "adapt" on, the setting "level"
 * goes up after a win and down after a defeat.  Returns the level for the next
 * game; store it, so that it survives a restart.  Off, nothing changes. */
int simon_game_over(int person);

/* ---- Opening book ------------------------------------------------------- */

/* Hands the engine the bytes of a book (book/FORMAT.md), which must stay in
 * place: they are read where they are, flash included.  NULL takes the book
 * away.  Call after op_engine_init.  SIMON_E_ARGUMENT if the bytes are no book.
 * The settings "book", "variety" and "repertoire" say whether and how it is
 * used.  Call it before the first move of a game: names count from there. */
int simon_set_book(const void *bytes, size_t length);

/* What the opening is called, for a display: "Sicilian, Dragon".  Plain ASCII,
 * at most 63 letters.  It becomes more exact as the game goes on and then
 * stays.  NULL as long as it has no name, or if the book has none.  The text
 * lies in the bytes of the book. */
const char *simon_opening(void);

/* ---- Memory ------------------------------------------------------------- */

size_t simon_arena_min(void);    /* the smallest arena op_engine_init takes   */
size_t simon_arena_used(void);   /* bytes of the arena in use (hash included) */

#ifdef __cplusplus
}
#endif
#endif /* SIMON_H */
