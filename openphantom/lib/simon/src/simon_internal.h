/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_internal.h - the state of the engine and what its files share.
 *
 * THE MACHINE BEHIND THE LAYOUT.  The first target is an Xtensa LX6: 32-bit
 * registers, no 64-bit ones, loads with an offset of up to 1020 bytes for
 * words and 255 for bytes, shift-and-add by 2, 4 and 8 in one instruction, a
 * fast multiply.  Constants in flash are read through a cache; internal SRAM,
 * where the arena lies, answers without waiting.  Therefore:
 *
 *   - no bitboards (each would be a register pair and every shift a sequence)
 *     but a 0x88 board of bytes with piece lists;
 *   - every table a hot loop reads is built in, or copied to, the arena;
 *   - a hash key is a pair of 32-bit words, never a uint64_t.
 */
#ifndef SIMON_INTERNAL_H
#define SIMON_INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#if __STDC_HOSTED__
#include <string.h>
#else                       /* the three functions a freestanding build needs */
void *memcpy(void *restrict to, const void *restrict from, size_t n);
void *memmove(void *to, const void *from, size_t n);
void *memset(void *to, int value, size_t n);
#endif

#include "simon.h"
#include "simon_port.h"
#include "simon_weights.h"

/* ---- Pieces and squares -------------------------------------------------- */

enum { PAWN = 1, KNIGHT, BISHOP, ROOK, QUEEN, KING };
enum { WHITE = 0, BLACK = 1 };

/* A piece is type * 2 + colour, 2..13; 0 is an empty square. */
#define PIECE(type, colour)  ((type) << 1 | (colour))
#define TYPE(piece)          ((piece) >> 1)
#define COLOUR(piece)        ((piece) & 1)
#define PIECES               14

/* Squares are rank * 16 + file.  A square is on the board if (sq & 0x88) is 0,
 * and the difference of two squares names their geometric relation uniquely. */
#define SQ(file, rank)       ((rank) << 4 | (file))
#define FILE_OF(sq)          ((sq) & 7)
#define RANK_OF(sq)          ((sq) >> 4)
#define OFF_BOARD(sq)        ((sq) & 0x88)
#define FORWARD(colour)      ((colour) ? -16 : 16)
/* Rank as the owner of the piece counts it. */
#define OWN_RANK(sq, colour) (RANK_OF(sq) ^ ((colour) ? 7 : 0))

/* Every byte of the board that is no square, and two rows below and above it,
 * holds EDGE or more.  A line of squares therefore ends at the first byte that
 * is not 0, at the board's edge too, and one shift of a mask with a bit per
 * piece code tells an enemy from both an own piece and the edge. */
#define EDGE                 16
#define SLOT(s, sq)          ((s)->board[(sq) + 8])     /* EDGE + list slot */
#define PIECES_OF(colour)    ((colour) ? 0x2aa8u : 0x1554u)

/* ---- Moves ---------------------------------------------------------------- */

/* 16 bits: from (7), to (7), promotion (2: queen, rook, bishop, knight).
 * Whether a move is a promotion, a castling or an en passant capture follows
 * from the piece and the squares.  0 (a1a1) is no move. */
typedef uint16_t move_t;
#define MOVE(from, to)       ((move_t)((from) | (to) << 7))
#define MOVE_PROMO(from, to, type) \
                             ((move_t)((from) | (to) << 7 | (QUEEN - (type)) << 14))
#define FROM(m)              ((m) & 127)
#define TO(m)                ((m) >> 7 & 127)
#define PROMO_TYPE(m)        (QUEEN - ((m) >> 14))

/* A move in a list carries its sorting value in the upper half, so that
 * comparing and exchanging entries are single word operations. */
typedef uint32_t entry_t;
#define ENTRY(value, m)      ((entry_t)(value) << 16 | (m))
#define ENTRY_MOVE(e)        ((move_t)(e))

/* ---- Limits ----------------------------------------------------------------- */

#define MAX_PLY      64      /* half-moves from the root, quiescence included  */
#define MOVE_POOL    1408    /* entries shared by the move lists of all plies  */
#define MOVE_RESERVE 224     /* a list never grows beyond 218                  */
#define HISTORY      (104 + MAX_PLY)  /* keys for repetitions                  */
#define GAME_MOVES   512     /* half-moves that can be taken back              */
#define PV_LINES     (SIMON_PV_MAX + 1)

#define INFINITE     32000
#define MATE         31000
#define MATE_BOUND   (MATE - 2 * MAX_PLY)

/* ---- Tables per piece and square ----------------------------------------- */

/* Twelve pieces times the 0x88 board of 128, eight bytes a cell: the address
 * is one shift-and-add from (piece << 7 | square).  The half of the 0x88 board
 * that no square uses holds two further values of the same square eight cells
 * on, so all four are reached from one address and nothing is wasted. */
typedef struct { int32_t a; uint32_t b; } cell_t;
#define CELL(s, piece, sq)   (&(s)->cells[((piece) << 7 | (sq)) - (2 << 7)])
#define CELL_SCORE(c)        ((c)[0].a)   /* material + square, see PACK     */
#define CELL_KEY_LO(c)       ((c)[0].b)
#define CELL_KEY_HI(c)       ((c)[8].b)
#define CELL_HISTORY(c)      ((c)[8].a)   /* success of quiet moves to here  */

/* Middlegame and endgame value travel in one word and are added in one step. */
#define PACK(mg, eg)         ((int32_t)((uint32_t)(mg) << 16) + (eg))
#define MG(p)                ((int16_t)((uint32_t)((p) + 0x8000) >> 16))
#define EG(p)                ((int16_t)(p))

/* Bits of `reach`: which pieces can go from one square to another. */
enum { R_PAWN_W = 1, R_PAWN_B = 2, R_KNIGHT = 4, R_DIAGONAL = 8,
       R_STRAIGHT = 16, R_KING = 32,
       R_KNIGHT_NEAR = 64 };         /* a knight's jump ends next to `to`    */
#define DIFF(from, to)       ((to) - (from) + 0x77)

/* ---- The network ----------------------------------------------------------- */

/* See simon_net.c.  For each side NET_H sums, two in a word. */
#if SIMON_NET
#ifndef NET_FILE
#define NET_FILE "simon_net_weights.h"     /* written by tune/nettrain.c */
#endif
#include NET_FILE
#define NET_WORDS (NET_H / 2)
_Static_assert(NET_H % 4 == 0, "four weights share a word");
#endif

/* ---- One ply ----------------------------------------------------------------- */

/* The search does not call itself: a ply lives here, so that it can stop at
 * any position and go on later, and so that the C stack stays small. */
typedef struct {
    /* what make() changes and unmake() puts back */
    uint32_t key_lo, key_hi;
    int32_t  psq;
    move_t   made;
    uint8_t  moved;                  /* the piece, a pawn if it was promoted  */
    uint8_t  captured, captured_slot, promoted;
    uint8_t  castle, ep, fifty, phase;

    /* the search of this ply */
    int16_t  alpha, beta, best, eval;
    move_t   best_move, hash_move;
    move_t   killer[2];
    uint16_t list, next, end, bad;   /* indices into the move pool */
    int8_t   depth;
    uint8_t  stage;
    uint8_t  mode;                   /* how the child is being searched */
    uint8_t  in_check;
    uint8_t  tried;                  /* legal moves met so far */
    uint8_t  skipped;                /* a move was not seen, see simon_level.c */
    int8_t   next_depth;             /* of the child, before any reduction */
#if SIMON_NET
    uint8_t  summed;                 /* `sums` belong to the position here    */
    uint32_t sums[2][NET_WORDS];     /* as White and as Black sees it         */
#endif
} frame_t;

/* ---- Transposition table --------------------------------------------------- */

/* Eight bytes.  check: 22 bits of key, 6 of depth, 2 of bound, 2 of age. */
typedef struct { uint32_t check; int16_t score; move_t move; } slot_t;
enum { BOUND_NONE = 0, BOUND_UPPER, BOUND_LOWER, BOUND_EXACT };

/* ---- Levels -------------------------------------------------------------------- */

/* One row a level; see simon_level.c. */
typedef struct {
    uint32_t nodes;      /* positions looked at, 0 = no cap                    */
    uint8_t  depth;      /* half-moves looked ahead, 0 = no cap                */
    uint8_t  overlook;   /* chance in 256 not to see a move                    */
    uint8_t  margin;     /* plays any move at most this much worse, 1/100 pawn */
    uint8_t  restless;   /* how bad a repetition looks to it, 1/100 pawn       */
    uint8_t  book;       /* half-moves of opening theory it knows              */
} level_t;
#define LEVELS 21
extern const char *const simon_level_names[LEVELS];
#ifdef SIMON_TUNE
extern level_t simon_levels[LEVELS];
#else
extern const level_t simon_levels[LEVELS];
#endif

/* ---- Settings ----------------------------------------------------------------- */

enum { SET_LEVEL, SET_MOVE_TIME, SET_DEPTH, SET_NODES, SET_SEED, SET_BOOK,
       SET_VARIETY, SET_REPERTOIRE, SET_RESERVE, SET_PONDER,
       SET_RESIGN, SET_DRAWS, SET_ADAPT, SETTINGS };

/* ---- The whole engine ------------------------------------------------------- */

/* The start of the game, small enough to keep: takeback replays from here. */
typedef struct {
    uint8_t  half[32];               /* two squares a byte */
    uint8_t  side, castle, ep, fifty;
    uint16_t fullmove;
} packed_t;

/* The weights the evaluation adds, middlegame and endgame packed in one word. */
typedef struct {
    int32_t mobility[4], king_ring[4];
    int32_t bishop_pair, rook_open, rook_half_open;
    int32_t pawn_isolated, pawn_doubled, pawn_connected, pawn_passed[8];
    int32_t passed_blocked, passed_supported, passed_own_king, passed_enemy_king;
    int32_t threat_minor, threat_major, outpost, outpost_supported;
    int32_t shelter_missing, shelter_far, tempo;
} terms_t;

/* What the pawns are worth by themselves.  They change in few moves, so most
 * positions find the answer here.  `files` is the whole content of pawns[][]. */
typedef struct {
    uint32_t files[4];
    int32_t  sum;                    /* White's less Black's                 */
    uint8_t  passed[2];              /* a bit per file                       */
} pawn_entry_t;
#define PAWN_ENTRIES 64

typedef struct {
    /* the position: everything up to `reach` is copied as one block */
    uint8_t  rim_below[36];          /* EDGE, see below                      */
    uint8_t  board[128];             /* piece at sq; at sq + 8 EDGE + its slot
                                        in the list                          */
    uint8_t  rim_above[28];
    uint8_t  list[2][16];            /* squares of the pieces, king first    */
    uint8_t  count[2];
    uint8_t  side;
    uint8_t  castle;                 /* 1 K, 2 Q, 4 k, 8 q                   */
    uint8_t  ep;                     /* square behind the pawn, 0 = none     */
    uint8_t  fifty;
    uint8_t  phase;                  /* 24 with all pieces, 0 with pawns only*/
    uint8_t  number[PIECES];         /* how many of each piece               */
    union {
        struct {
            uint8_t before[3];
            uint8_t pawns[2][12];    /* a bit per rank; file + 1, so that the
                                        neighbours of a and h files exist    */
        };
        uint32_t pawn_words[7];      /* White's files are words 1 and 2,
                                        Black's 4 and 5                      */
    };
    uint32_t key_lo, key_hi;
    int32_t  psq;                    /* sum of CELL_SCORE, White's view      */
    uint16_t fullmove;
    uint8_t  taken_on;               /* where the last move captured, or 0xff */
    union {                          /* name of the opening, in the bytes of */
        const char *opening;         /* the book, or NULL.  The unions keep  */
        uint64_t opening_room;       /* the size the same on 32 and 64 bits. */
    };

    /* geometry, built by init */
    uint8_t  reach[240];
    int8_t   step[240];
    uint8_t  toward[240];            /* which lines from a square come next to a
                                        king: a bit per direction, simon_eval.c */
    uint8_t  castle_keep[128];       /* rights left after touching a square  */

    uint32_t castle_key[16][2];
    uint32_t ep_key[8][2];
    uint32_t side_key[2];

    simon_weights_t weights;
    terms_t  terms;                  /* the same, by simon_build_scores()    */
    pawn_entry_t pawn_cache[PAWN_ENTRIES];

    /* the search */
    union { slot_t *table; uint64_t table_room; };  /* as large on 32 bits as on
                                        64: equal arenas, equal hash tables,
                                        equal games on chip and desktop */
    uint32_t table_pairs;
    int      ply;
    uint32_t nodes;
    uint32_t node_limit;             /* absolute, 0xffffffff = none          */
    uint32_t soft_limit, hard_limit; /* microseconds, 0xffffffff = none      */
    uint32_t elapsed;                /* microseconds, saturating             */
    uint32_t last_tick;              /* clock, or nodes if there is no clock */
    uint32_t slice_length, slice_spent;
    uint32_t slice_first;            /* nodes when the slice began           */
    uint32_t credit;                 /* time spent on the person's time      */
    uint32_t depth_first;            /* nodes when this depth began          */
    uint32_t move_first;             /* nodes when this root move began      */
    uint32_t best_nodes;             /* spent on the best move of this depth */
    uint8_t  stable;                 /* depths since the best move changed   */
    uint8_t  recapture;              /* the best move takes back             */
    uint8_t  running;                /* one of the RUN_ values               */
    uint8_t  finished, age;
    uint8_t  ponder_done;            /* nothing left to look at              */
    uint8_t  game_state;             /* of the game, while a search runs     */
    uint8_t  hopeless[2];            /* for each side: moves in a row whose    */
    uint16_t hopeless_at[2];         /* search found so, and the last of them  */
    move_t   guess;                  /* the reply being pondered             */
    move_t   expected;               /* what the last search expects next    */
    uint8_t  depth, depth_limit, seldepth;
    uint8_t  depth_done;
    uint8_t  level;
    uint8_t  overlook, margin, restless;
    int16_t  window_low, window_high;/* of the iteration at the root         */
    uint16_t root_moves;
    move_t   root_best;
    int16_t  done_score;
    uint32_t noise;                  /* seed of what this search overlooks   */
    uint32_t random;
    move_t   pv[PV_LINES][PV_LINES];
    uint8_t  pv_length[PV_LINES];
    move_t   done_pv[SIMON_PV_MAX];
    uint8_t  done_pv_length;

    /* the game */
    packed_t start;
    uint16_t game_length;
    uint16_t history_length;
    move_t   game[GAME_MOVES];
    int32_t  setting[SETTINGS];
    union {                          /* the firmware's bytes, or NULL        */
        const uint8_t *book;
        uint64_t book_room;
    };
    uint8_t  has_names;
    int8_t   last_result;            /* for the level that adapts */
    uint8_t  equal_results;
    uint8_t  from_book;
    uint32_t arena_used;

    uint32_t history[HISTORY];
    frame_t  frames[MAX_PLY + 2];    /* the last one belongs to the interface */
    entry_t  pool[MOVE_POOL + MOVE_RESERVE];            /* the end of it too  */
    cell_t   cells[12 * 128];

    /* While a search runs, the board shows what it looks at.  The game's own
     * position waits in `real`; `aside` takes the other one during a question. */
    _Alignas(8) uint32_t real[76];
    _Alignas(8) uint32_t aside[76];
} state_t;

#define POSITION_BYTES offsetof(state_t, reach)
_Static_assert(POSITION_BYTES <= sizeof(uint32_t[76]), "position does not fit");
_Static_assert(POSITION_BYTES > sizeof(uint32_t[68]), "room wasted");
_Static_assert(offsetof(state_t, pawns) + 1 == offsetof(state_t, pawn_words[1]),
               "pawn files are not words");
#define DESK(s)        (&(s)->frames[MAX_PLY + 1])

enum { RUN_IDLE, RUN_SEARCH, RUN_PONDER,
       RUN_HIT };                    /* guessed right, not begun yet         */

/* ---- simon_board.c ------------------------------------------------------------ */

void simon_build_tables(state_t *s);          /* geometry, keys and weights */
void simon_build_scores(state_t *s);          /* weights to cells           */
int  simon_read_fen(state_t *s, const char *fen);
int  simon_write_fen(const state_t *s, char *buffer, size_t bytes);
void simon_pack(const state_t *s, packed_t *p);
void simon_unpack(state_t *s, const packed_t *p);
int  simon_material_draw(const state_t *s);

/* ---- simon_api.c, for the optional files -------------------------------------- */

state_t *simon_engine(void);                  /* NULL before op_engine_init */
void   simon_write_square(char *c, int sq);
void   simon_write_move(op_move_t *out, move_t m, int promotes);
move_t simon_read_move(const op_move_t *in);  /* 0 if the text is no move   */
int    simon_promotes(const state_t *s, move_t m);

/* Between the first and the second of these the board shows the position of the
 * game, whether a search is under way or not, and anything may be done to it. */
void   simon_show_game(state_t *s);
void   simon_show_search(state_t *s);
/* For the board as it is then: */
void   simon_look_at_king(state_t *s);        /* before asking is_legal     */
int    simon_is_legal(state_t *s, move_t m);
void   simon_step_on(state_t *s, move_t m);   /* makes a legal move         */

/* ---- simon_hot.c ---------------------------------------------------------------- */

int      simon_attacked(const state_t *s, int sq, int by);
int      simon_ray_opened(const state_t *s, int king, int from, int by);
int      simon_gives_check(const state_t *s, const frame_t *f);
entry_t *simon_captures(const state_t *s, entry_t *out);
entry_t *simon_quiets(const state_t *s, entry_t *out);
int      simon_possible(const state_t *s, move_t m);
int      simon_make(state_t *s, frame_t *f, move_t m); /* 0: undone, illegal */
void     simon_unmake(state_t *s, const frame_t *f);
int      simon_exchange(state_t *s, move_t m);         /* in pawns           */

/* ---- simon_eval.c --------------------------------------------------------------- */

int  simon_evaluate(state_t *s, int alpha, int beta);  /* for the side to move */

/* ---- simon_net.c ---------------------------------------------------------- */

#if SIMON_NET
void simon_net_refresh(state_t *s);           /* sums of the present ply      */
int  simon_net_value(state_t *s);             /* for the side to move         */
int  simon_net_weigh(const uint32_t *sums, const int16_t *w);     /* for tests */
int  simon_net_weigh_c(const uint32_t *sums, const int16_t *w);   /* its C twin */
#endif

/* ---- simon_search.c --------------------------------------------------------------- */

void simon_search_start(state_t *s);          /* limits are set, root is legal */
int  simon_search_run(state_t *s);            /* 1 finished, 0 slice over */
void simon_search_unwind(state_t *s);
void simon_advance_time(state_t *s);
move_t simon_table_move(const state_t *s);    /* 0 if it knows none       */
int  simon_repetitions(const state_t *s);     /* earlier occurrences      */
int  simon_legal_list(state_t *s, entry_t *out);

/* ---- simon_level.c -------------------------------------------------------- */

int    simon_overlooked(const state_t *s, const frame_t *f, move_t m);
move_t simon_choose(state_t *s);              /* the move to play, at the end */

/* ---- simon_time.c --------------------------------------------------------- */

void simon_share_clock(const simon_limits_t *lim, uint32_t reserve, int fullmove,
                       uint32_t *soft, uint32_t *hard);
int  simon_time_spent(state_t *s, int drop, uint32_t depth_nodes);

/* ---- simon_book.c --------------------------------------------------------- */

int    simon_book_check(const uint8_t *book, size_t bytes);
move_t simon_book_move(const state_t *s, const entry_t *legal, int plies,
                       unsigned repertoire, uint32_t lot);
const char *simon_book_name(const state_t *s, const char *before);

/* The clock survives op_engine_init, so it lives outside the arena. */
extern simon_clock_fn simon_now;

static inline uint32_t simon_scramble(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    return x ^ x >> 16;
}

#endif
