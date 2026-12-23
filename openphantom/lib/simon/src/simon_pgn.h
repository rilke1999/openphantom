/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_pgn.h - moves in short notation, and the game written down.
 *
 * Optional.  Works on the game of simon.h; op_engine_init comes first.  PGN
 * (Portable Game Notation, S. J. Edwards, 1994) is the text form of a game that
 * chess programs and web sites read.  Writing and reading go piece by piece, so
 * neither needs room for a whole text.  docs/PGN.md has an example.
 */
#ifndef SIMON_PGN_H
#define SIMON_PGN_H

#include "simon_clock.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Moves in short notation ---------------------------------------------- */

#define SIMON_MOVE_TEXT_MAX 8    /* bytes, the closing zero included          */

/* The short form of a legal move in the present position: "Nbxd7+", "O-O",
 * "e8=Q#".  May be asked during a search.  SIMON_E_MOVE if it is not legal. */
int simon_move_text(const op_move_t *move, char *buffer, size_t bytes);

/* The legal move that is meant by "Nf3", "exd5", "e8=Q", "O-O", "0-0" or "e2e4".
 * More than needed does no harm, such as "Ng1f3!?", and a missing sign for
 * capture or check does not either.  SIMON_E_MOVE if no move or more than one
 * fits.  Without a letter a promotion gives a queen. */
int simon_move_from_text(const char *text, op_move_t *move);

/* ---- Clock times ------------------------------------------------------------- */

/* The time left after each move, for the record.  The caller owns the array, two
 * bytes a half-move; if there are more, the last ones are kept.  Entries go by
 * the number of the move, so nothing needs to be done when moves are taken back. */
typedef struct {
    uint16_t *left_s;            /* seconds, 65535 = not known                */
    uint16_t  room;              /* entries in it                             */
} simon_pgn_times_t;

void simon_pgn_times_clear(simon_pgn_times_t *times);    /* for a new game    */

/* Notes the time of the side that has just moved, after simon_make_move: what
 * simon_clock_left says for it.  Call it after every move or not at all. */
int simon_pgn_time(simon_pgn_times_t *times, uint32_t left_ms);

/* ---- Writing ------------------------------------------------------------------ */

typedef enum {
    SIMON_RESULT_BOARD = 0,      /* as the board says: mate, draw, or open    */
    SIMON_RESULT_WHITE,          /* White has won, by whatever means          */
    SIMON_RESULT_BLACK,
    SIMON_RESULT_DRAW,
    SIMON_RESULT_OPEN
} simon_result_t;

/* What the engine cannot know.  All zero is allowed. */
typedef struct {
    const char *event, *site, *date, *round, *white, *black;  /* NULL = not known;
                                    date as "2026.12.23"                      */
    const char *termination;     /* "time forfeit", or NULL                   */
    const simon_time_control_t *control;                      /* or NULL      */
    const simon_pgn_times_t *times;                           /* or NULL      */
    uint8_t result;              /* simon_result_t                            */
} simon_pgn_tags_t;

/* Writes the game: calls `put` with one short text after the other, to be sent
 * to a file, a web page or a serial port.  `tags` may be NULL.  May be called
 * during a search; the game and the search are not touched.  It returns when all
 * is written, so a slow `put` holds up the caller.
 *
 * The engine keeps the last 448 half-moves at least.  A longer game begins
 * with the position where they do, given as FEN. */
int simon_pgn_write(const simon_pgn_tags_t *tags,
                    void (*put)(void *context, const char *text), void *context);

/* ---- Reading ------------------------------------------------------------------- */

/* Calls for each tag, such as "White", "Doe, Jane"; both texts are gone after
 * the call.  Names are cut after 15 bytes, values after 95. */
typedef void (*simon_pgn_tag_fn)(void *context, const char *name, const char *value);

/* The caller's; written by the functions only, except by read_start. */
typedef struct {
    simon_pgn_times_t *times;
    simon_pgn_tag_fn   tag;
    void     *context;
    size_t    used;              /* bytes of the last piece that belong to
                                    this game; the next begins behind them    */
    uint32_t  seconds, number;
    uint16_t  moves;             /* half-moves read                           */
    uint8_t   result;            /* simon_result_t, when it is over           */
    uint8_t   state, begun, depth, clock, length, line_start;
    char      name[16];
    char      text[96];          /* after SIMON_E_MOVE: the word that is none */
} simon_pgn_reader_t;

/* Gets ready to read one game.  `times` and `tag` may be NULL. */
void simon_pgn_read_start(simon_pgn_reader_t *reader, simon_pgn_times_t *times,
                          simon_pgn_tag_fn tag, void *context);

/* Reads the next piece of the text, of any length; length 0 says that the text is
 * over.  The moves are made in the engine's game, which begins anew with the
 * first tag or move and ends a search.  Comments, variations and marks are
 * passed over; clock times in comments go to `times`.
 *
 * Returns 1 = the game is complete, 0 = more is needed (after length 0: there
 * was no game), <0 = error: SIMON_E_MOVE at a move that is not legal,
 * SIMON_E_FEN at an impossible starting position.  The game then stands before
 * the error, and the rest of the text cannot be read with this reader. */
int simon_pgn_read(simon_pgn_reader_t *reader, const char *text, size_t length);

#ifdef __cplusplus
}
#endif
#endif /* SIMON_PGN_H */
