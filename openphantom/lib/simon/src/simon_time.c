/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_time.c - how long to think.
 *
 * Two limits come out of a chess clock.  The hard one is never passed.  The
 * soft one is the time after which no new depth is begun; it stretches when the
 * search is unsure and shrinks when the move is clear.
 */
#include "simon_internal.h"

#define FOREVER   0xffffffffu
#define OWN_COST  3u                  /* ms a move: starting, looking at the clock */
#define LONGEST   4000000u            /* ms; the counter of the search holds 71 min */

static uint32_t lesser(uint32_t a, uint32_t b) { return a < b ? a : b; }

/* The share of a chess clock for one move, in ms.
 *
 * `reserve` is what every move costs outside the engine: motors, network, the
 * firmware's own pauses.  That much is always left on the clock, and it is
 * planned for in all the moves still to come. */
void simon_share_clock(const simon_limits_t *lim, uint32_t reserve, int fullmove,
                       uint32_t *soft, uint32_t *hard)
{
    uint32_t left = lesser(lim->remaining_ms, 4000000000u);
    uint32_t increment = lesser(lim->increment_ms, LONGEST);
    uint32_t moves, usable, gain, loss, pool, share, most;

    /* A game that has not ended has some twenty to thirty-five moves to go,
     * more at its start than later. */
    moves = 36 - lesser((uint32_t)fullmove / 2, 14);
    if (left < 1000) moves = 60;            /* now only the flag matters */
    if (lim->moves_to_go) moves = lesser(lim->moves_to_go, moves + 8);

    reserve += OWN_COST;
    if (left <= reserve) {
        *soft = *hard = 1;
        return;
    }
    usable = left - reserve;
    gain = (moves - 1) * increment;
    loss = (moves - 1) * reserve;
    pool = usable + gain;
    pool = pool > loss + usable / 2 ? pool - loss : usable / 2;
    share = pool / moves;

    /* One move may take four shares, but only the last move before new time
     * comes may take nearly all there is. */
    most = lim->moves_to_go == 1 ? usable - usable / 16
         : lim->moves_to_go == 2 ? usable / 2 + usable / 8
         : usable / 4 + lesser(increment, usable / 4);
    *hard = lesser(lesser(share, LONGEST) * 4, most);
    *hard = lesser(*hard, LONGEST);
    *soft = lesser(lesser(share, most), LONGEST);
    if (!*hard) *hard = 1;
    /* A new depth costs about as much as all before it. */
    *soft = *soft / 2 + *soft / 16;
}

/* Called when a depth is finished: has enough time been spent?
 * All parts are in sixteenths of the soft limit. */
int simon_time_spent(state_t *s, int drop, uint32_t depth_nodes)
{
    static const uint8_t by_stability[8] = { 26, 21, 18, 16, 15, 14, 13, 12 };
    int part = by_stability[s->stable < 7 ? s->stable : 7];
    int clear;                      /* nearly all work went into the best move */
    uint32_t wanted;
    uint32_t spent = s->elapsed + s->credit < s->credit ? FOREVER
                   : s->elapsed + s->credit;

    if (s->soft_limit == FOREVER) return 0;
    if (s->root_moves == 1) return 1;

    if (drop > 15) part += drop > 100 ? 14 : drop > 40 ? 9 : 4;
    clear = s->best_nodes >= depth_nodes - depth_nodes / 8;
    if (clear) part -= 3;
    else if (s->best_nodes < depth_nodes / 2) part += 3;
    if (clear && s->recapture && s->stable >= 3) part /= 3;

    wanted = lesser(s->soft_limit / 16, FOREVER / 64) * (uint32_t)part;
    return spent >= wanted || spent >= s->hard_limit;
}
