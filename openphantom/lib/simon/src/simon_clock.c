/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_clock.c - see simon_clock.h.
 *
 * left_ms changes only when a move is made or time is given; in between the
 * turn is described by used_ms alone.  That makes takeback a matter of one
 * number a half-move: the period and the moves still to make in it follow from
 * the number of moves made.
 */
#include "simon_clock.h"

#define MINUTES(n) ((n) * 60000u)
#define SECONDS(n) ((n) * 1000u)

#define ONE_PERIOD(kind, time, bonus) { { { time, bonus, 0 } }, kind }

static const simon_time_preset_t presets[] = {
    { "none", "No limit", ONE_PERIOD(SIMON_TIME_NONE, 0, 0) },
    { "bullet-1", "Bullet, 1 min",
      ONE_PERIOD(SIMON_TIME_INCREMENT, MINUTES(1), 0) },
    { "bullet-2-1", "Bullet, 2 min + 1 s a move",
      ONE_PERIOD(SIMON_TIME_INCREMENT, MINUTES(2), SECONDS(1)) },
    { "blitz-3-2", "Blitz, 3 min + 2 s a move",
      ONE_PERIOD(SIMON_TIME_INCREMENT, MINUTES(3), SECONDS(2)) },
    { "blitz-5", "Blitz, 5 min",
      ONE_PERIOD(SIMON_TIME_INCREMENT, MINUTES(5), 0) },
    { "rapid-10", "Rapid, 10 min",
      ONE_PERIOD(SIMON_TIME_INCREMENT, MINUTES(10), 0) },
    { "rapid-15-10", "Rapid, 15 min + 10 s a move",
      ONE_PERIOD(SIMON_TIME_INCREMENT, MINUTES(15), SECONDS(10)) },
    { "rapid-25-delay", "Rapid, 25 min, 5 s delay",
      ONE_PERIOD(SIMON_TIME_DELAY, MINUTES(25), SECONDS(5)) },
    { "classical-60", "Classical, 60 min",
      ONE_PERIOD(SIMON_TIME_INCREMENT, MINUTES(60), 0) },
    { "classical-90-30", "Classical, 90 min + 30 s a move",
      ONE_PERIOD(SIMON_TIME_INCREMENT, MINUTES(90), SECONDS(30)) },
    { "tournament-90-30", "Tournament, 40 moves in 90 min, then 30 min, + 30 s a move",
      { { { MINUTES(90), SECONDS(30), 40 }, { MINUTES(30), SECONDS(30), 0 } },
        SIMON_TIME_INCREMENT } },
    { "tournament-120-60", "Tournament, 40 moves in 2 h, then 1 h",
      { { { MINUTES(120), 0, 40 }, { MINUTES(60), 0, 0 } }, SIMON_TIME_INCREMENT } },
    { "move-10", "10 s for each move",
      ONE_PERIOD(SIMON_TIME_PER_MOVE, SECONDS(10), 0) },
    { "move-30", "30 s for each move",
      ONE_PERIOD(SIMON_TIME_PER_MOVE, SECONDS(30), 0) },
    { "days-3", "Correspondence, 3 days for each move",
      ONE_PERIOD(SIMON_TIME_PER_MOVE, 3 * 24 * MINUTES(60), 0) },
};

#define PRESETS ((int)(sizeof presets / sizeof presets[0]))

int simon_time_preset_count(void) { return PRESETS; }

const simon_time_preset_t *simon_time_preset(int index)
{
    return index >= 0 && index < PRESETS ? &presets[index] : NULL;
}

/* ---- Arithmetic of a time control --------------------------------------------- */

/* Stops at the largest time below SIMON_NO_LIMIT, 49 days, instead of starting
 * again at 0: a clock never loses time by being given some. */
static uint32_t add(uint32_t a, uint32_t b)
{
    uint32_t sum = a + b;

    return sum < a || sum == SIMON_NO_LIMIT ? SIMON_NO_LIMIT - 1 : sum;
}

static int is_limited(const simon_time_control_t *t) { return t->kind != SIMON_TIME_NONE; }

static int makes_sense(const simon_time_control_t *t)
{
    if (t->kind > SIMON_TIME_PER_MOVE) return 0;
    if (is_limited(t) != (t->period[0].time_ms != 0)) return 0;
    if (t->kind == SIMON_TIME_PER_MOVE && (t->period[0].bonus_ms || t->period[1].time_ms))
        return 0;
    for (int i = 0; i < SIMON_PERIODS; i++) {
        const simon_period_t *p = &t->period[i];
        if (p->time_ms == SIMON_NO_LIMIT || p->bonus_ms == SIMON_NO_LIMIT) return 0;
        /* A period can only be reached if the one before has an end. */
        if (i && p->time_ms && (!p[-1].time_ms || !p[-1].moves)) return 0;
    }
    return 1;
}

/* Where a side is that has made `made` moves. */
typedef struct {
    const simon_period_t *now, *next;
    uint32_t to_go;              /* moves until `next` begins, 0 = never      */
} place_t;

static place_t find_place(const simon_time_control_t *t, uint32_t made)
{
    const simon_period_t *p = t->period, *end = p + SIMON_PERIODS;
    place_t place;

    while (p->moves && made >= p->moves && p + 1 < end && p[1].time_ms)
        made -= p++->moves;
    place.now = p;
    place.next = p + 1 < end && p[1].time_ms ? p + 1 : p;
    place.to_go = p->moves ? p->moves - made % p->moves : 0;
    return place;
}

static place_t whose_turn(const simon_clock_t *c)
{
    return find_place(c->control[c->side], c->moves[c->side]);
}

/* The time used less the bonus, if the bonus covers time used. */
static uint32_t beyond_bonus(const simon_clock_t *c)
{
    uint32_t bonus = whose_turn(c).now->bonus_ms;

    return c->used_ms > bonus ? c->used_ms - bonus : 0;
}

/* What is off the clock while the turn lasts. */
static uint32_t gone(const simon_clock_t *c)
{
    return c->control[c->side]->kind == SIMON_TIME_DELAY ? beyond_bonus(c) : c->used_ms;
}

/* Memory is short on the target. */
_Static_assert(sizeof(void *) > 4 || sizeof(simon_clock_t) <= 160, "the clock has grown");

/* ---- Running -------------------------------------------------------------------- */

/* A reading taken a little before one already used, say by a display that was
 * held up.  Taken at its word it would mean that 71 minutes have passed. */
static int is_old(const simon_clock_t *c, uint32_t now_us)
{
    return c->counted_us - now_us - 1 < SECONDS(60) * 1000;
}

/* Brings the turn up to now.  counted_us moves on by whole milliseconds, so the
 * rest is counted next time and nothing gets lost by looking often. */
static void count(simon_clock_t *c, uint32_t now_us)
{
    uint32_t ms, off;

    if (!c->running || is_old(c, now_us)) return;
    ms = (now_us - c->counted_us) / 1000;
    c->counted_us += ms * 1000;
    c->used_ms = add(c->used_ms, ms);
    off = gone(c);
    if (is_limited(c->control[c->side]) && off >= c->left_ms[c->side]) {
        c->used_ms -= off - c->left_ms[c->side];   /* it fell then, not now */
        c->fallen = c->side ? SIMON_FLAG_BLACK : SIMON_FLAG_WHITE;
        c->running = 0;
    }
}

int simon_clock_setup(simon_clock_t *clock, const simon_time_control_t *white,
                      const simon_time_control_t *black)
{
    static const simon_time_control_t no_limit;

    if (!white) white = &no_limit;
    if (!black) black = &no_limit;
    if (!makes_sense(white) || !makes_sense(black)) return SIMON_E_ARGUMENT;
    *clock = (simon_clock_t){ { white, black },
                              { white->period[0].time_ms, black->period[0].time_ms },
                              .side = 0 };
    return SIMON_OK;
}

int simon_clock_start(simon_clock_t *clock, int side, uint32_t now_us)
{
    if (side != 0 && side != 1) return SIMON_E_ARGUMENT;
    if (clock->running || clock->used_ms || clock->moves[0] || clock->moves[1])
        return SIMON_E_STATE;
    clock->side = (uint8_t)side;
    return simon_clock_resume(clock, now_us);
}

int simon_clock_pause(simon_clock_t *clock, uint32_t now_us)
{
    count(clock, now_us);
    clock->running = 0;
    return SIMON_OK;
}

int simon_clock_resume(simon_clock_t *clock, uint32_t now_us)
{
    if (clock->fallen) return SIMON_E_STATE;
    if (!clock->running) {
        clock->running = 1;
        clock->counted_us = now_us;
    }
    return SIMON_OK;
}

/* Half-moves made; its remainder is the place in the ring. */
static unsigned half_moves(const simon_clock_t *c) { return (unsigned)c->moves[0] + c->moves[1]; }

/* Settles the turn of the side to move on its clock. */
static void settle(simon_clock_t *c)
{
    place_t place = whose_turn(c);
    uint32_t *left = &c->left_ms[c->side];

    switch (c->control[c->side]->kind) {
    case SIMON_TIME_NONE:
        return;
    case SIMON_TIME_PER_MOVE:
        *left = place.now->time_ms;
        return;
    case SIMON_TIME_INCREMENT:
        *left = add(*left - c->used_ms, place.now->bonus_ms);
        break;
    default:                     /* after the move, both delays come to the same */
        *left -= beyond_bonus(c);
        break;
    }
    if (place.to_go == 1) *left = add(*left, place.next->time_ms);
}

int simon_clock_move(simon_clock_t *clock, uint32_t now_us)
{
    int side = clock->side;

    count(clock, now_us);
    if (clock->fallen) return 0;
    clock->before_ms[half_moves(clock) % SIMON_CLOCK_TAKEBACK] = clock->left_ms[side];
    if (clock->kept < SIMON_CLOCK_TAKEBACK) clock->kept++;
    settle(clock);
    clock->moves[side]++;
    clock->side = (uint8_t)(side ^ 1);
    clock->used_ms = 0;
    if (!is_old(clock, now_us)) clock->counted_us = now_us;
    return 1;
}

int simon_clock_takeback(simon_clock_t *clock)
{
    int side = clock->side ^ 1;

    if (!clock->kept) return SIMON_E_MOVE;
    clock->kept--;
    clock->moves[side]--;
    clock->side = (uint8_t)side;
    clock->left_ms[side] = clock->before_ms[half_moves(clock) % SIMON_CLOCK_TAKEBACK];
    clock->used_ms = 0;
    clock->running = 0;
    clock->fallen = SIMON_FLAG_NONE;
    return SIMON_OK;
}

int simon_clock_give(simon_clock_t *clock, int side, uint32_t ms, uint32_t now_us)
{
    unsigned last = half_moves(clock);

    if ((side != 0 && side != 1) || !ms || !is_limited(clock->control[side]))
        return SIMON_E_ARGUMENT;
    count(clock, now_us);
    clock->left_ms[side] = add(clock->left_ms[side], ms);
    /* The sides take turns, so every other remembered time is this side's. */
    for (unsigned back = side == clock->side ? 2 : 1; back <= clock->kept; back += 2) {
        uint32_t *before = &clock->before_ms[(last - back) % SIMON_CLOCK_TAKEBACK];
        *before = add(*before, ms);
    }
    if (side == clock->side) clock->fallen = SIMON_FLAG_NONE;
    return SIMON_OK;
}

/* ---- Reading -------------------------------------------------------------------- */

uint32_t simon_clock_left(simon_clock_t *clock, int side, uint32_t now_us)
{
    count(clock, now_us);
    side &= 1;
    if (!is_limited(clock->control[side])) return SIMON_NO_LIMIT;
    return clock->left_ms[side] - (side == clock->side ? gone(clock) : 0);
}

uint32_t simon_clock_used(simon_clock_t *clock, uint32_t now_us)
{
    count(clock, now_us);
    return clock->used_ms;
}

uint32_t simon_clock_delay(simon_clock_t *clock, uint32_t now_us)
{
    uint32_t bonus = whose_turn(clock).now->bonus_ms;

    count(clock, now_us);
    if (clock->control[clock->side]->kind != SIMON_TIME_DELAY) return 0;
    return clock->used_ms < bonus ? bonus - clock->used_ms : 0;
}

int simon_clock_flag(simon_clock_t *clock, uint32_t now_us)
{
    count(clock, now_us);
    return clock->fallen;
}

int simon_clock_limits(simon_clock_t *clock, uint32_t now_us, simon_limits_t *limits)
{
    int side = clock->side;
    place_t place = whose_turn(clock);
    uint32_t left = simon_clock_left(clock, side, now_us);

    if (!limits) return SIMON_E_ARGUMENT;
    if (clock->fallen) return 0;
    limits->remaining_ms = limits->increment_ms = 0;
    limits->moves_to_go = 0;

    switch (clock->control[side]->kind) {
    case SIMON_TIME_NONE:
        break;
    case SIMON_TIME_PER_MOVE:
        /* The flag falls at the very end of the time and the engine may use all
         * it is given: a sixteenth is kept back for the firmware's own work, and
         * 2 ms, the length of a slice.  0 would mean no limit. */
        left = left > left / 16 + 2 ? left - left / 16 - 2 : 1;
        if (!limits->base.max_millis || left < limits->base.max_millis)
            limits->base.max_millis = left;
        break;
    default:
        /* The engine wants to know when the flag falls if it thinks on from
         * here; a delay not yet over puts that off. */
        limits->remaining_ms = add(left, simon_clock_delay(clock, now_us));
        limits->increment_ms = place.now->bonus_ms;
        limits->moves_to_go = (uint16_t)place.to_go;
        break;
    }
    return 1;
}
