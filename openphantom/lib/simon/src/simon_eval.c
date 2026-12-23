/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_eval.c - what a position is worth without looking further.
 *
 * Material and squares are kept up to date by make(); here come the terms that
 * depend on how the pieces stand to each other.  Integers only.
 */
#include "simon_internal.h"

static inline int lowest_bit(int x)
{
#ifdef __GNUC__
    return __builtin_ctz((unsigned)x);
#else
    int n = 0;
    while (!(x >> n & 1)) n++;
    return n;
#endif
}

/* ---- Pawns ---------------------------------------------------------------- */

/* Ranks beyond `rank` as the pawn sees it; pawns[][] has one bit a rank. */
static inline int ahead(int rank, int colour)
{
    return colour ? (1 << rank) - 1 : 0xfe << rank & 0xff;
}

static int32_t pawn_terms(const state_t *s, int us, uint8_t *passed)
{
    const terms_t *t = &s->terms;
    int32_t sum = 0;

    *passed = 0;
    for (int file = 0; file < 8; file++) {
        const uint8_t *mine = s->pawns[us] + file + 1;
        const uint8_t *theirs = s->pawns[us ^ 1] + file + 1;
        int beside = mine[-1] | mine[1];
        int against = theirs[-1] | theirs[0] | theirs[1];

        for (int left = mine[0]; left; left &= left - 1) {
            int rank = lowest_bit(left), front = ahead(rank, us);
            if (!beside)
                sum += t->pawn_isolated;
            else if (beside & (1 << rank | (us ? 2 << rank : 1 << rank >> 1)))
                sum += t->pawn_connected;
            if (mine[0] & front) {
                sum += t->pawn_doubled;
            } else if (!(against & front)) {
                sum += t->pawn_passed[us ? 7 - rank : rank];
                *passed |= (uint8_t)(1 << file);
            }
        }
    }
    return sum;
}

/* All that depends on the pawns alone, White's less Black's. */
static const pawn_entry_t *pawn_entry(state_t *s)
{
    const uint32_t mix = 0x9e3779b1u;
    uint32_t a = s->pawn_words[1], b = s->pawn_words[2];
    uint32_t c = s->pawn_words[4], d = s->pawn_words[5];
    pawn_entry_t *e = s->pawn_cache
        + ((((a * mix + b) * mix + c) * mix + d) * mix >> 16) % PAWN_ENTRIES;

    if ((e->files[0] ^ a) | (e->files[1] ^ b)
        | (e->files[2] ^ c) | (e->files[3] ^ d)) {
        e->files[0] = a;
        e->files[1] = b;
        e->files[2] = c;
        e->files[3] = d;
        e->sum = pawn_terms(s, WHITE, &e->passed[WHITE])
               - pawn_terms(s, BLACK, &e->passed[BLACK]);
    }
    return e;
}

/* Passed pawns of one side with a piece in front of them. */
static int blocked(const state_t *s, int passed, int us)
{
    int n = 0;

    for (; passed; passed &= passed - 1) {
        int file = lowest_bit(passed), sq = file;
        /* the foremost pawn of the file is the passed one */
        if (us) while (!(s->pawns[us][file + 1] >> RANK_OF(sq) & 1)) sq += 16;
        else    while (s->pawns[us][file + 1] >> RANK_OF(sq) > 1)    sq += 16;
        n += s->board[sq + FORWARD(us)] != 0;
    }
    return n;
}

/* ---- Pieces --------------------------------------------------------------- */

/* The order of the directions is also that of the bits of `toward`. */
SIMON_HOT_DATA static const int8_t steps[8] =
    { 17, 15, -15, -17, 16, 1, -1, -16 };
SIMON_HOT_DATA static const int8_t jumps[8] =
    { 33, 31, 18, 14, -14, -18, -31, -33 };

/* Squares next to the enemy king that a knight reaches. */
static int near_by_jump(const state_t *s, int sq, int king)
{
    int near = 0;

    for (int i = 0; i < 8; i++) {
        int to = sq + jumps[i];
        if (!OFF_BOARD(to)) near += s->reach[DIFF(king, to)] >> 5 & 1;
    }
    return near;
}

/* The same for the given lines of a bishop, rook or queen; the piece at the end
 * of a line counts as reached, whose ever it is. */
static int near_by_line(const state_t *s, int sq, int king, int lines)
{
    int near = 0;

    do {
        int to = sq, step = steps[lowest_bit(lines)];
        do {
            to += step;
            if (OFF_BOARD(to)) break;
            near += s->reach[DIFF(king, to)] >> 5 & 1;
        } while (!s->board[to]);
        lines &= lines - 1;
    } while (lines);
    return near;
}

/* Squares a piece reaches, and how many of them touch the enemy king.
 *
 * This is where the engine spends most of its time.  Most lines are one or two
 * squares long, so the steps are written out, and what a line costs apart from
 * its squares is kept small: the rim makes the test for the edge needless, and a
 * shift decides whether the last square counts.  Few pieces come near the king;
 * tables by the difference of the two squares say which, and only those are
 * looked at a second time. */
#define LINE(step)                                                      \
    do {                                                                \
        const uint8_t *to = from + (step);                              \
        while (!*to) { free++; to += (step); }                          \
        free += enemies >> *to & 1;                                     \
    } while (0)
#define JUMP(step) (enter >> from[step] & 1)

static inline int32_t piece_terms(const state_t *s, int sq, int type, int us)
{
    const terms_t *t = &s->terms;
    /* by way of the whole state, as the lines leave the array `board` */
    const uint8_t *from = (const uint8_t *)s + offsetof(state_t, board) + sq;
    int king = s->list[us ^ 1][0], free = 0, near = 0;
    uint32_t enemies = PIECES_OF(us ^ 1);
    int32_t sum = 0;

    if (type == KNIGHT) {
        uint32_t enter = enemies | 1;             /* an empty square as well */
        free = JUMP(33) + JUMP(31) + JUMP(18) + JUMP(14)
             + JUMP(-14) + JUMP(-18) + JUMP(-31) + JUMP(-33);
        if (s->reach[DIFF(sq, king)] & R_KNIGHT_NEAR)
            near = near_by_jump(s, sq, king);
    } else {
        int toward = s->toward[DIFF(sq, king)];
        if (type == ROOK) {
            toward &= 0xf0;
            if (!s->pawns[us][FILE_OF(sq) + 1])
                sum = s->pawns[us ^ 1][FILE_OF(sq) + 1] ? t->rook_half_open
                                                        : t->rook_open;
        } else {
            if (type == BISHOP) toward &= 0x0f;
            LINE(17); LINE(15); LINE(-15); LINE(-17);
        }
        if (type != BISHOP) {
            LINE(16); LINE(1); LINE(-1); LINE(-16);
        }
        if (toward) near = near_by_line(s, sq, king, toward);
    }
    sum += t->mobility[type - KNIGHT] * free;
    if (near) sum += t->king_ring[type - KNIGHT] * near;
    return sum;
}

/* ---- Kings ---------------------------------------------------------------- */

static inline int32_t shelter(const terms_t *t, int pawns, int near)
{
    return !pawns ? t->shelter_missing : pawns & near ? 0 : t->shelter_far;
}

static inline int32_t king_terms(const state_t *s, int sq, int us)
{
    const terms_t *t = &s->terms;
    int near = us ? 0x60 : 0x06;                  /* second and third rank */
    int file = FILE_OF(sq);
    const uint8_t *pawns;

    if (file == 0) file = 1;
    if (file == 7) file = 6;
    pawns = s->pawns[us] + file;                  /* pawns[] counts from 1 */
    return shelter(t, pawns[0], near) + shelter(t, pawns[1], near)
         + shelter(t, pawns[2], near);
}

static inline int distance(int a, int b)
{
    int files = FILE_OF(a) - FILE_OF(b), ranks = RANK_OF(a) - RANK_OF(b);

    if (files < 0) files = -files;
    if (ranks < 0) ranks = -ranks;
    return files > ranks ? files : ranks;
}

/* Winning against a bare king: drive it to the edge and bring the own king
 * near.  With bishop and knight only the corners of the bishop's colour do. */
static int drive(const state_t *s, int winner)
{
    int king = s->list[winner][0], prey = s->list[winner ^ 1][0];
    int file = FILE_OF(prey), rank = RANK_OF(prey);
    int edge = (file < 4 ? 3 - file : file - 4) + (rank < 4 ? 3 - rank : rank - 4);
    int value = 10 * edge + 6 * (7 - distance(king, prey));

    if (s->count[winner] == 3 && s->number[PIECE(BISHOP, winner)] == 1
        && s->number[PIECE(KNIGHT, winner)] == 1) {
        int bishop = s->list[winner][1];
        int a, b;
        if (TYPE(s->board[bishop]) != BISHOP) bishop = s->list[winner][2];
        /* a1 and h8 are dark: file + rank is even there */
        if ((FILE_OF(bishop) + RANK_OF(bishop)) & 1) file = 7 - file;
        a = file + rank;                  /* steps to a1 or its mirror      */
        b = 14 - a;                       /* steps to the opposite corner   */
        value += 20 * (7 - (a < b ? a : b));
    }
    return value;
}

/* phase 24 is a full board; the share of the middlegame runs from 0 to 256 */
static inline int taper(const state_t *s, int32_t sum)
{
    int share = (s->phase < 24 ? s->phase : 24) * 171 >> 4;

    return (MG(sum) * share + EG(sum) * (256 - share)) >> 8;
}

/* The value for the side to move.  Outside the window by more than LAZY the
 * search does not need it exactly: material and squares, which are at hand,
 * decide, and the costly look at every piece is saved. */
#ifndef LAZY
#define LAZY 250
#endif

int simon_evaluate(state_t *s, int alpha, int beta)
{
    int32_t sum = s->psq, side_sum[2];
    const pawn_entry_t *pawns;
    int score, ahead_side;

    if (s->phase > 2) {
        score = taper(s, sum);
        if (s->side) score = -score;
        if (score - LAZY >= beta || score + LAZY <= alpha) return score;
    }
    pawns = pawn_entry(s);
    sum += pawns->sum;
    for (int us = 0; us < 2; us++) {
        const uint8_t *p = s->list[us], *end = p + s->count[us];
        int32_t part = king_terms(s, *p, us);

        for (;;) {
            int piece;
            do {                                  /* pawns are done already */
                if (++p == end) goto side_done;
                piece = s->board[*p];
            } while (piece <= PIECE(PAWN, BLACK));
            part += piece_terms(s, *p, TYPE(piece), us);
        }
    side_done:
        if (s->number[PIECE(BISHOP, us)] > 1) part += s->terms.bishop_pair;
        if (pawns->passed[us])
            part += s->terms.passed_blocked * blocked(s, pawns->passed[us], us);
        side_sum[us] = part;
    }
    side_sum[s->side] += s->terms.tempo;
    score = taper(s, sum + side_sum[0] - side_sum[1]);

    ahead_side = score < 0;
    if (!s->number[PIECE(PAWN, ahead_side)]) {
        if (s->count[ahead_side ^ 1] == 1)
            score += ahead_side ? -drive(s, BLACK) : drive(s, WHITE);
        /* Without pawns a lead of less than a rook rarely wins, and two
         * knights alone never do. */
        if ((score < 400 && score > -400)
            || (s->count[ahead_side] == 3 && s->number[PIECE(KNIGHT, ahead_side)] == 2))
            score /= 8;
    }
    return s->side ? -score : score;
}
