/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_net.c - a small network in the place of the evaluation.
 *
 * Each piece on its square adds a row of weights to a row of sums, once as White
 * sees the board and once as Black does.  The sums, clipped to 0..127, times the
 * output weights give the value for the side to move.
 *
 * A move changes two or three rows, so the sums of a position follow from those
 * of the position before.  They are kept in the frame of each ply and are worked
 * out only when a position is valued: a move that turns out to be illegal, or a
 * position known from the table, costs nothing, and taking a move back neither.
 */
#include "simon_internal.h"

#if SIMON_NET

/* Two sums share a word, first + second * 65536, and are added to in one step.
 * If the first is below 0 the second reads one too small; that is part of the
 * definition, and an assembly version has to do the same.
 *
 * Four weights share a word.  One mask takes every other byte of it, which gives
 * the weights for two sums in the form of the sums.  For that they are stored in
 * the order 0, 2, 1, 3 and plus 128, so that no byte is negative.  Rows are read
 * by words only and may therefore lie in instruction RAM. */
#define ROW_WORDS (NET_H / 4)
#define BIAS      128
#define EVEN      0x00ff00ffu
#define BOTH(x)   ((uint32_t)(x) * 0x10001u)

#define NET_ROWS
#define FOUR(a, b, c, d) (a) + BIAS, (c) + BIAS, (b) + BIAS, (d) + BIAS
SIMON_NET_DATA _Alignas(32) static const union {
    uint8_t  weight[12 * 64][NET_H];
    uint32_t word[12 * 64][ROW_WORDS];
} rows = { {
#include NET_FILE
} };

#define PAIR(first, second) (uint32_t)((first) + (second) * 65536),
#define EACH(at, first, second) first, second,
SIMON_HOT_DATA static const uint32_t start[NET_WORDS] = { NET_BIAS(PAIR) };
SIMON_HOT_DATA _Alignas(4) static const int16_t out[2][NET_H] = { { NET_OUT0(EACH) }, { NET_OUT1(EACH) } };

/* 0 to 63 instead of 0x00 to 0x77 */
static inline int square(int sq) { return (sq + (sq & 7)) >> 1; }

/* The rows of White's pieces begin at 0, those of Black's at 384; the types follow
 * one another by 64.  As Black sees it the board is turned over and the colours are
 * exchanged: ROW ^ TURNED, and FIRST_ROW of the other colour. */
#define ROW(piece, square) (TYPE(piece) * 64 + (square))
#define FIRST_ROW(colour)  ((colour) ? 384 - 64 : -64)
#define TURNED             56

static inline const uint32_t *row(int number)
{
    SIMON_NET_SEEN(number);
    return rows.word[number];
}

void simon_net_refresh(state_t *s)
{
    frame_t *f = &s->frames[s->ply];

    for (int view = 0; view < 2; view++) {
        uint32_t *sum = f->sums[view];
        memcpy(sum, start, sizeof start);
        for (int side = 0; side < 2; side++)
            for (int i = 0; i < s->count[side]; i++) {
                int sq = s->list[side][i];
                const uint32_t *w = row(FIRST_ROW(side ^ view)
                                        + (ROW(s->board[sq], square(sq)) ^ (view ? TURNED : 0)));
                for (int k = 0; k < ROW_WORDS; k++) {
                    sum[2 * k]     += (w[k] & EVEN) - BOTH(BIAS);
                    sum[2 * k + 1] += (w[k] >> 8 & EVEN) - BOTH(BIAS);
                }
            }
    }
    f->summed = 1;
}

/* The rows are short and of one length: their loops are written out. */
#ifdef __GNUC__
#define WRITTEN_OUT _Pragma("GCC unroll 16")
#else
#define WRITTEN_OUT
#endif

/* to = from + a row - another */
static inline void replace(uint32_t *to, const uint32_t *from,
                           const uint32_t *on, const uint32_t *off)
{
    WRITTEN_OUT
    for (int k = 0; k < ROW_WORDS; k++) {
        uint32_t a = *on++, b = *off++;
        *to++ = *from++ + (a & EVEN) - (b & EVEN);
        *to++ = *from++ + (a >> 8 & EVEN) - (b >> 8 & EVEN);
    }
}

static inline void take_off(uint32_t *sum, const uint32_t *off)
{
    WRITTEN_OUT
    for (int k = 0; k < ROW_WORDS; k++) {
        uint32_t b = *off++;
        *sum++ += BOTH(BIAS) - (b & EVEN);
        *sum++ += BOTH(BIAS) - (b >> 8 & EVEN);
    }
}

/* Both views of the ply after `f`: a piece of the colour `us` comes on the board at
 * the row `on` and leaves the row `off`. */
static inline void move_rows(uint32_t (*to)[NET_WORDS], uint32_t (*from)[NET_WORDS],
                             int us, int on, int off)
{
    int first = FIRST_ROW(us), other = FIRST_ROW(0) + FIRST_ROW(1) - first;

    replace(to[0], from[0], row(first + on), row(first + off));
    replace(to[1], from[1], row(other + (on ^ TURNED)), row(other + (off ^ TURNED)));
}

SIMON_APART static void move_rook(frame_t *f, int us, int right)
{
    int home = us ? 56 : 0;

    move_rows(f[1].sums, f[1].sums, us, ROW(ROOK * 2, home + (right ? 5 : 3)),
              ROW(ROOK * 2, home + (right ? 7 : 0)));
}

/* The sums of the ply after `f` from those of `f` and the move between them. */
static inline void step(frame_t *f)
{
    int from = FROM(f->made), to = TO(f->made), piece = f->moved, us = COLOUR(piece);
    int captured = f->captured;

    f[1].summed = 1;
    if (SIMON_RARELY(!f->made)) {                  /* the null move */
        memcpy(f[1].sums, f->sums, sizeof f->sums);
        return;
    }
    move_rows(f[1].sums, f->sums, us,
              ROW(SIMON_RARELY(f->promoted) ? PROMO_TYPE(f->made) * 2 : piece, square(to)),
              ROW(piece, square(from)));
    if (captured) {
        int first = FIRST_ROW(us ^ 1), other = FIRST_ROW(us), gone;
        if (SIMON_RARELY(f->ep) && to == f->ep && TYPE(piece) == PAWN)
            to -= FORWARD(us);
        gone = ROW(captured, square(to));
        take_off(f[1].sums[0], row(first + gone));
        take_off(f[1].sums[1], row(other + (gone ^ TURNED)));
    } else if (TYPE(piece) == KING && SIMON_RARELY(to - from == 2 || from - to == 2)) {
        move_rook(f, us, to > from);
    }
}

static inline int clip(int x)
{
    x = x < 0 ? 0 : x;
    return x > 127 ? 127 : x;
}

/* The sums of one view, clipped, times the output weights. */
int simon_net_weigh_c(const uint32_t *sums, const int16_t *w)
{
    int sum = 0;

    for (int i = 0; i < NET_WORDS; i++) {
        int two = (int)sums[i];
        sum += clip((int16_t)two) * w[2 * i] + clip(two >> 16) * w[2 * i + 1];
    }
    return sum;
}

#if SIMON_ASM
/* The same for the Xtensa LX6.  MIN and MAX clip without a branch, MAC16 adds up
 * the products without holding up the pipeline, and the second load stands where
 * the first would be waited for.  (MULA.DA...LDINC would multiply and load in one
 * step, but on the emulator it does not refill m0, so it could not be tested.) */
static inline int weigh(const uint32_t *sums, const int16_t *w)
{
    int two, first, second, pair, sum;

    __asm__(
        "movi.n %[sum], 0\n"
        "wsr    %[sum], acclo\n"
        "wsr    %[sum], acchi\n"
        ".set   simon_at, 0\n"
        ".rept  %c[words]\n"
        "l32i   %[two], %[sums], simon_at\n"
        "l32i   %[pair], %[w], simon_at\n"
        ".set   simon_at, simon_at + 4\n"
        "sext   %[first], %[two], 15\n"
        "srai   %[second], %[two], 16\n"
        "max    %[first], %[first], %[zero]\n"
        "max    %[second], %[second], %[zero]\n"
        "min    %[first], %[first], %[top]\n"
        "min    %[second], %[second], %[top]\n"
        "mula.aa.ll %[pair], %[first]\n"
        "mula.aa.hl %[pair], %[second]\n"
        ".endr\n"
        "rsr    %[sum], acclo\n"
        : [two] "=&a"(two), [first] "=&a"(first), [second] "=&a"(second),
          [pair] "=&a"(pair), [sum] "=&a"(sum)
        : [sums] "a"(sums), [w] "a"(w), [zero] "a"(0), [top] "a"(127), [words] "i"(NET_WORDS),
          "m"(*(const uint32_t (*)[NET_WORDS])sums), "m"(*(const int16_t (*)[NET_H])w)
        : "acc");
    return sum;
}
#else
#define weigh simon_net_weigh_c
#endif

int simon_net_weigh(const uint32_t *sums, const int16_t *w) { return weigh(sums, w); }

int simon_net_value(state_t *s)
{
    frame_t *last = &s->frames[s->ply], *f = last;

    if (!f->summed) {
        do f--; while (SIMON_RARELY(!f->summed));  /* the root always is */
        do step(f); while (SIMON_RARELY(++f != last));
    }

    return (NET_OUT_BIAS + weigh(f->sums[s->side], out[0])
            + weigh(f->sums[s->side ^ 1], out[1])) >> NET_SHIFT;
}
#endif
