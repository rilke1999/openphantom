/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_hot.c - attacks, move generation, making and unmaking moves.
 *
 * The loops that run once or more per position, kept apart as small functions
 * so that each can be placed in fast memory or be replaced by an assembly
 * version.  A replacement defines SIMON_ASM_<NAME> and supplies the function.
 */
#include "simon_internal.h"

/* Which bit of `reach` a piece needs, by piece code. */
SIMON_HOT_DATA static const uint8_t reach_of[PIECES] = {
    0, 0, R_PAWN_W, R_PAWN_B, R_KNIGHT, R_KNIGHT, R_DIAGONAL, R_DIAGONAL,
    R_STRAIGHT, R_STRAIGHT, R_DIAGONAL | R_STRAIGHT, R_DIAGONAL | R_STRAIGHT,
    R_KING, R_KING };

SIMON_HOT_DATA static const int8_t knight_steps[8] =
    { 33, 31, 18, 14, -14, -18, -31, -33 };
/* Diagonals first: a bishop takes 0..3, a rook 4..7, queen and king all. */
SIMON_HOT_DATA static const int8_t line_steps[8] =
    { 17, 15, -15, -17, 16, 1, -1, -16 };

#define IS_SLIDER(piece) ((unsigned)((piece) - PIECE(BISHOP, 0)) < 6)

/* Nothing stands between two squares on one line. */
static inline int clear_between(const state_t *s, int from, int to, int step)
{
    do from += step; while (from != to && !s->board[from]);
    return from == to;
}

/* ---- Attacks --------------------------------------------------------------- */

#ifndef SIMON_ASM_ATTACKED
/* Is `sq` attacked by the side `by`?  One look at the difference table per
 * piece; a walk along the line only if the geometry fits. */
SIMON_HOT int simon_attacked(const state_t *s, int sq, int by)
{
    const uint8_t *p = s->list[by], *end = p + s->count[by];
    const uint8_t *reach = s->reach + 0x77 + sq;

    do {
        int from = *p++;
        int piece = s->board[from];
        if (reach[-from] & reach_of[piece]) {
            if (!IS_SLIDER(piece)) return 1;
            if (clear_between(s, from, sq, s->step[DIFF(from, sq)])) return 1;
        }
    } while (p != end);
    return 0;
}
#endif

/* After a piece has left `from`: does a line piece of `by` now see the king? */
SIMON_HOT int simon_ray_opened(const state_t *s, int king, int from, int by)
{
    int line = s->reach[DIFF(king, from)] & (R_DIAGONAL | R_STRAIGHT);
    int step, piece;

    if (!line) return 0;
    step = s->step[DIFF(king, from)];
    do {
        king += step;
        if (OFF_BOARD(king)) return 0;
        piece = s->board[king];
    } while (!piece);
    return COLOUR(piece) == by && IS_SLIDER(piece) && (reach_of[piece] & line);
}

/* Has the move made on ply `f` given check?  s->side is already the side that
 * would be in check. */
SIMON_HOT int simon_gives_check(const state_t *s, const frame_t *f)
{
    int from = FROM(f->made), to = TO(f->made);
    int king = s->list[s->side][0];
    int us = s->side ^ 1;
    int piece = s->board[to];
    int d = DIFF(to, king);

    if ((s->reach[d] & reach_of[piece])
        && (!IS_SLIDER(piece) || clear_between(s, to, king, s->step[d])))
        return 1;
    if (simon_ray_opened(s, king, from, us)) return 1;
    if (TYPE(piece) == KING && (to - from == 2 || from - to == 2))
        return simon_attacked(s, king, us);         /* the rook of a castling */
    if (f->ep && to == f->ep && TYPE(piece) == PAWN)   /* the pawn taken away */
        return simon_ray_opened(s, king, to - FORWARD(us), us);
    return 0;
}

/* ---- Move generation --------------------------------------------------------- */

/* Moves are pseudo-legal: simon_make() refuses those that leave the king
 * attacked.  Captures come with their sorting value, the most valuable victim
 * first and among equals the least valuable attacker.  Promotions to a queen
 * count as captures, those to lesser pieces as quiet moves. */
#define CAPTURE_VALUE(victim, attacker) \
    ((unsigned)(TYPE(victim) * 8 + KING - TYPE(attacker)))

/* A line ends at the first byte that is not 0, on the board or on its rim, and
 * the mask knows whether that is an enemy: see EDGE. */
#define CAPTURE(to)                                                          \
    do {                                                                     \
        const uint8_t *target = (to);                                        \
        if (enemies >> *target & 1)                                          \
            *out++ = ENTRY(CAPTURE_VALUE(*target, piece),                    \
                           MOVE(from, target - board));                      \
    } while (0)
#define CAPTURE_ON_LINE(step)                                                \
    do {                                                                     \
        const uint8_t *to = at + (step);                                     \
        while (!*to) to += (step);                                           \
        CAPTURE(to);                                                         \
    } while (0)

SIMON_HOT entry_t *simon_captures(const state_t *s, entry_t *out)
{
    /* by way of the whole state, as the lines leave the array `board` */
    const uint8_t *board = (const uint8_t *)s + offsetof(state_t, board);
    int us = s->side;
    uint32_t enemies = PIECES_OF(us ^ 1);
    const uint8_t *p = s->list[us], *end = p + s->count[us];

    do {
        int from = *p++;
        const uint8_t *at = board + from;
        int piece = *at;

        if (TYPE(piece) == PAWN) {
            int up = from + FORWARD(us);
            int promotes = OWN_RANK(up, us) == 7 ? 6 * 8 : 0;
            if (!(promotes | s->ep)) {               /* nearly all pawns */
                CAPTURE(board + up - 1);
                CAPTURE(board + up + 1);
                continue;
            }
            for (int to = up - 1; to <= up + 1; to += 2) {
                int target = board[to];
                if (enemies >> target & 1)
                    *out++ = ENTRY(CAPTURE_VALUE(target, piece) + promotes,
                                   MOVE(from, to));
                else if (to == s->ep && to)
                    *out++ = ENTRY(CAPTURE_VALUE(piece, piece), MOVE(from, to));
            }
            if (promotes && !board[up])
                *out++ = ENTRY(promotes, MOVE(from, up));
        } else if (TYPE(piece) == KNIGHT) {
            CAPTURE(at + 33); CAPTURE(at + 31); CAPTURE(at + 18); CAPTURE(at + 14);
            CAPTURE(at - 14); CAPTURE(at - 18); CAPTURE(at - 31); CAPTURE(at - 33);
        } else if (TYPE(piece) == KING) {
            CAPTURE(at + 17); CAPTURE(at + 15); CAPTURE(at - 15); CAPTURE(at - 17);
            CAPTURE(at + 16); CAPTURE(at + 1);  CAPTURE(at - 1);  CAPTURE(at - 16);
        } else {
            if (TYPE(piece) != ROOK) {
                CAPTURE_ON_LINE(17);  CAPTURE_ON_LINE(15);
                CAPTURE_ON_LINE(-15); CAPTURE_ON_LINE(-17);
            }
            if (TYPE(piece) != BISHOP) {
                CAPTURE_ON_LINE(16);  CAPTURE_ON_LINE(1);
                CAPTURE_ON_LINE(-1);  CAPTURE_ON_LINE(-16);
            }
        }
    } while (p != end);
    return out;
}

/* Castling: rights, empty squares, and no attack on the king's way.  The
 * square of arrival is tested like that of every king move, by make(). */
static entry_t *castlings(const state_t *s, entry_t *out)
{
    int us = s->side, king = s->list[us][0];
    int rights = s->castle >> us * 2 & 3;
    const uint8_t *k = s->board + king;

    if (!rights || simon_attacked(s, king, us ^ 1)) return out;
    if ((rights & 1) && !k[1] && !k[2] && !simon_attacked(s, king + 1, us ^ 1))
        *out++ = ENTRY(0, MOVE(king, king + 2));
    if ((rights & 2) && !k[-1] && !k[-2] && !k[-3]
        && !simon_attacked(s, king - 1, us ^ 1))
        *out++ = ENTRY(0, MOVE(king, king - 2));
    return out;
}

/* The sorting value is the success the same move had elsewhere in the tree. */
SIMON_HOT entry_t *simon_quiets(const state_t *s, entry_t *out)
{
    const uint8_t *board = s->board;
    int us = s->side;
    const uint8_t *p = s->list[us], *end = p + s->count[us];

    do {
        int from = *p++;
        int piece = board[from];
        const cell_t *c = CELL(s, piece, 0);

        if (TYPE(piece) == PAWN) {
            int up = FORWARD(us);
            int to = from + up;
            if (OWN_RANK(to, us) == 7) {
                for (int side = -1; side <= 1; side++) {
                    int t = to + side;
                    if (OFF_BOARD(t)) continue;
                    if (side ? !board[t] || COLOUR(board[t]) == us : board[t]) continue;
                    for (int type = KNIGHT; type <= ROOK; type++)
                        *out++ = ENTRY(0, MOVE_PROMO(from, t, type));
                }
            } else if (!board[to]) {
                *out++ = ENTRY(CELL_HISTORY(c + to), MOVE(from, to));
                if (OWN_RANK(from, us) == 1 && !board[to + up])
                    *out++ = ENTRY(CELL_HISTORY(c + to + up), MOVE(from, to + up));
            }
        } else if (IS_SLIDER(piece)) {
            const int8_t *step = line_steps + (TYPE(piece) == ROOK ? 4 : 0);
            const int8_t *last = line_steps + (TYPE(piece) == BISHOP ? 4 : 8);
            do {
                int to = from + *step;
                while (!OFF_BOARD(to) && !board[to]) {
                    *out++ = ENTRY(CELL_HISTORY(c + to), MOVE(from, to));
                    to += *step;
                }
            } while (++step != last);
        } else {
            const int8_t *step = TYPE(piece) == KNIGHT ? knight_steps : line_steps;
            for (int i = 0; i < 8; i++) {
                int to = from + step[i];
                if (!OFF_BOARD(to) && !board[to])
                    *out++ = ENTRY(CELL_HISTORY(c + to), MOVE(from, to));
            }
        }
    } while (p != end);
    return castlings(s, out);
}

/* Could the generators above have produced this move here?  For moves out of
 * the hash table and killer moves, which come from other positions. */
int simon_possible(const state_t *s, move_t m)
{
    const uint8_t *board = s->board;
    int from = FROM(m), to = TO(m), us = s->side;
    int piece = board[from], target = board[to];

    if (!m || !piece || COLOUR(piece) != us) return 0;
    if (target && COLOUR(target) == us) return 0;
    if (TYPE(piece) == PAWN) {
        int up = FORWARD(us);
        if (m >> 14 && OWN_RANK(to, us) != 7) return 0;
        if (to == from + up) return !target;
        if (to == from + 2 * up)
            return OWN_RANK(from, us) == 1 && !target && !board[from + up];
        return (to == from + up - 1 || to == from + up + 1)
            && (target || (to == s->ep && to));
    }
    if (m >> 14) return 0;
    if (TYPE(piece) == KING && (to - from == 2 || from - to == 2)) {
        entry_t list[2], *end = castlings(s, list);
        for (entry_t *e = list; e != end; e++)
            if (ENTRY_MOVE(*e) == m) return 1;
        return 0;
    }
    if (!(s->reach[DIFF(from, to)] & reach_of[piece])) return 0;
    return !IS_SLIDER(piece) || clear_between(s, from, to, s->step[DIFF(from, to)]);
}

/* ---- Making moves --------------------------------------------------------------- */

static inline void move_piece(state_t *s, int from, int to)
{
    int piece = s->board[from], slot = SLOT(s, from);

    s->board[from] = 0;
    s->board[to] = (uint8_t)piece;
    SLOT(s, to) = (uint8_t)slot;
    s->list[COLOUR(piece)][slot - EDGE] = (uint8_t)to;
}

static inline void score_piece(state_t *s, int piece, int from, int to)
{
    const cell_t *c = CELL(s, piece, 0);

    s->psq += CELL_SCORE(c + to) - CELL_SCORE(c + from);
    s->key_lo ^= CELL_KEY_LO(c + to) ^ CELL_KEY_LO(c + from);
    s->key_hi ^= CELL_KEY_HI(c + to) ^ CELL_KEY_HI(c + from);
}

SIMON_HOT_DATA static const uint8_t phase_of[8] = { 0, 0, 1, 1, 2, 4, 0, 0 };

/* Makes a pseudo-legal move and keeps in *f what unmake() needs.  Returns 0,
 * with everything as before, if the own king would be left attacked. */
SIMON_HOT int simon_make(state_t *s, frame_t *f, move_t m)
{
    int from = FROM(m), to = TO(m);
    int us = s->side, them = us ^ 1;
    int piece = s->board[from], type = TYPE(piece);
    int target = to, captured, legal, king;

    f->key_lo = s->key_lo;
    f->key_hi = s->key_hi;
    f->psq = s->psq;
    f->castle = s->castle;
    f->ep = s->ep;
    f->fifty = s->fifty;
    f->phase = s->phase;
    f->made = m;
    f->promoted = 0;

    if (s->ep) {
        s->key_lo ^= s->ep_key[FILE_OF(s->ep)][0];
        s->key_hi ^= s->ep_key[FILE_OF(s->ep)][1];
        if (type == PAWN && to == s->ep) target = to - FORWARD(us);
        s->ep = 0;
    }
    s->fifty++;

    captured = s->board[target];
    f->captured = (uint8_t)captured;
    if (captured) {
        const cell_t *c = CELL(s, captured, target);
        int slot = SLOT(s, target) - EDGE;
        int last = s->list[them][--s->count[them]];
        s->list[them][slot] = (uint8_t)last;       /* the last fills the gap */
        SLOT(s, last) = (uint8_t)(EDGE + slot);
        f->captured_slot = (uint8_t)slot;
        s->board[target] = 0;
        s->number[captured]--;
        s->phase -= phase_of[TYPE(captured)];
        s->psq -= CELL_SCORE(c);
        s->key_lo ^= CELL_KEY_LO(c);
        s->key_hi ^= CELL_KEY_HI(c);
        if (TYPE(captured) == PAWN)
            s->pawns[them][FILE_OF(target) + 1] ^= (uint8_t)(1 << RANK_OF(target));
        s->fifty = 0;
    }

    move_piece(s, from, to);
    score_piece(s, piece, from, to);

    if (type == PAWN) {
        s->fifty = 0;
        s->pawns[us][FILE_OF(from) + 1] ^= (uint8_t)(1 << RANK_OF(from));
        if (OWN_RANK(to, us) == 7) {
            int made = PIECE(PROMO_TYPE(m), us);
            const cell_t *pawn = CELL(s, piece, to), *c = CELL(s, made, to);
            f->promoted = 1;
            s->board[to] = (uint8_t)made;
            s->number[piece]--;
            s->number[made]++;
            s->phase += phase_of[TYPE(made)];
            s->psq += CELL_SCORE(c) - CELL_SCORE(pawn);
            s->key_lo ^= CELL_KEY_LO(c) ^ CELL_KEY_LO(pawn);
            s->key_hi ^= CELL_KEY_HI(c) ^ CELL_KEY_HI(pawn);
        } else {
            s->pawns[us][FILE_OF(to) + 1] ^= (uint8_t)(1 << RANK_OF(to));
            if (to - from == 2 * FORWARD(us)) {
                int enemy = PIECE(PAWN, them);
                if ((!OFF_BOARD(to + 1) && s->board[to + 1] == enemy)
                    || (!OFF_BOARD(to - 1) && s->board[to - 1] == enemy)) {
                    s->ep = (uint8_t)((from + to) >> 1);
                    s->key_lo ^= s->ep_key[FILE_OF(to)][0];
                    s->key_hi ^= s->ep_key[FILE_OF(to)][1];
                }
            }
        }
    } else if (type == KING) {
        if (to - from == 2) {
            move_piece(s, to + 1, to - 1);
            score_piece(s, PIECE(ROOK, us), to + 1, to - 1);
        } else if (from - to == 2) {
            move_piece(s, to - 2, to + 1);
            score_piece(s, PIECE(ROOK, us), to - 2, to + 1);
        }
    }
    if (s->castle) {
        int left = s->castle & s->castle_keep[from] & s->castle_keep[to];
        if (left != s->castle) {
            s->key_lo ^= s->castle_key[s->castle][0] ^ s->castle_key[left][0];
            s->key_hi ^= s->castle_key[s->castle][1] ^ s->castle_key[left][1];
            s->castle = (uint8_t)left;
        }
    }
    s->side = (uint8_t)them;
    s->key_lo ^= s->side_key[0];
    s->key_hi ^= s->side_key[1];

    /* A king move or an en passant capture can expose the king in any way, and
     * a king in check may still be attacked; any other move only by opening
     * the line it left. */
    king = s->list[us][0];
    if (type == KING || f->in_check || target != to)
        legal = !simon_attacked(s, king, them);
    else
        legal = !simon_ray_opened(s, king, from, them);
    if (!legal) simon_unmake(s, f);
    return legal;
}

SIMON_HOT void simon_unmake(state_t *s, const frame_t *f)
{
    move_t m = f->made;
    int from = FROM(m), to = TO(m);
    int them = s->side, us = them ^ 1;
    int piece = s->board[to], target = to;

    s->side = (uint8_t)us;
    s->key_lo = f->key_lo;
    s->key_hi = f->key_hi;
    s->psq = f->psq;
    s->castle = f->castle;
    s->ep = f->ep;
    s->fifty = f->fifty;
    s->phase = f->phase;

    move_piece(s, to, from);
    if (TYPE(piece) == KING) {
        if (to - from == 2)      move_piece(s, to - 1, to + 1);
        else if (from - to == 2) move_piece(s, to + 1, to - 2);
    } else {
        /* A pawn that has just reached the last rank stands there as a piece. */
        int was_pawn = 0;
        if (TYPE(piece) == PAWN) {
            was_pawn = 1;
            s->pawns[us][FILE_OF(to) + 1] ^= (uint8_t)(1 << RANK_OF(to));
            if (f->ep && to == f->ep) target = to - FORWARD(us);
        } else if (f->promoted) {
            was_pawn = 1;
            s->number[piece]--;
            s->number[PIECE(PAWN, us)]++;
            s->board[from] = (uint8_t)PIECE(PAWN, us);
        }
        if (was_pawn)
            s->pawns[us][FILE_OF(from) + 1] ^= (uint8_t)(1 << RANK_OF(from));
    }
    if (f->captured) {
        int slot = f->captured_slot, last = s->count[them]++;
        int moved = s->list[them][slot];
        s->list[them][last] = (uint8_t)moved;
        SLOT(s, moved) = (uint8_t)(EDGE + last);
        s->list[them][slot] = (uint8_t)target;
        s->board[target] = f->captured;
        SLOT(s, target) = (uint8_t)(EDGE + slot);
        s->number[f->captured]++;
        if (TYPE(f->captured) == PAWN)
            s->pawns[them][FILE_OF(target) + 1] ^= (uint8_t)(1 << RANK_OF(target));
    }
}

/* ---- Exchanges ------------------------------------------------------------------- */

SIMON_HOT_DATA static const uint8_t worth[8] = { 0, 1, 3, 3, 5, 9, 100, 0 };

/* The square of the least valuable piece of `side` that attacks `sq`, or -1.
 * Pieces already used in the exchange are gone from the board. */
SIMON_APART static int least_attacker(const state_t *s, int sq, int side)
{
    const uint8_t *p = s->list[side], *end = p + s->count[side];
    const uint8_t *reach = s->reach + 0x77 + sq, *board = s->board;
    int best = -1, best_worth = 255;

    do {
        int from = *p++;
        int piece = board[from];
        if (!(reach[-from] & reach_of[piece])) continue;
        if (worth[TYPE(piece)] >= best_worth) continue;
        if (IS_SLIDER(piece)
            && !clear_between(s, from, sq, s->step[DIFF(from, sq)])) continue;
        best = from;
        best_worth = worth[TYPE(piece)];
    } while (p != end);
    return best;
}

/* What a capture wins or loses, in pawns, if both sides go on capturing on the
 * same square as long as it pays, each time with the least piece.  (The usual
 * swap algorithm.)  The board is changed on the way and put back. */
int simon_exchange(state_t *s, move_t m)
{
    int16_t gain[32];
    uint8_t used[32], piece_at[32];
    int to = TO(m), from = FROM(m), side = s->side, n = 0;

    gain[0] = worth[TYPE(s->board[to])];
    for (;;) {
        int piece = s->board[from];
        used[n] = (uint8_t)from;
        piece_at[n] = (uint8_t)piece;
        s->board[from] = 0;
        n++;
        side ^= 1;
        from = least_attacker(s, to, side);
        if (from < 0 || n == 31) break;
        gain[n] = (int16_t)(worth[TYPE(piece)] - gain[n - 1]);
    }
    for (int i = 0; i < n; i++) s->board[used[i]] = piece_at[i];
    while (--n)
        if (-gain[n] < gain[n - 1]) gain[n - 1] = (int16_t)-gain[n];
    return gain[0];
}
