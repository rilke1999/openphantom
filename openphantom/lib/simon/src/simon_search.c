/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_search.c - looking ahead.
 *
 * Iterative deepening with a principal variation search, a transposition
 * table, null move, late move reductions and a quiescence search: all of it
 * textbook material.  What is less usual is the form.  The search is a loop
 * over an array of plies instead of a function that calls itself:
 *
 *        enter      a position has been reached, its frame holds the window
 *        next_move  take the frame's next move, make it, enter the child
 *        leave      the value is known, hand it to the frame above
 *
 * All that the search knows lies in the frames, so it can stop at any `enter`,
 * return to the firmware, and go on there later.  The C stack stays at one
 * small frame whatever the depth.
 */
#include "simon_internal.h"

enum { STAGE_HASH, STAGE_CAPTURES_NEW, STAGE_CAPTURES, STAGE_KILLER_1,
       STAGE_KILLER_2, STAGE_QUIETS_NEW, STAGE_QUIETS, STAGE_LOSING,
       STAGE_END, STAGE_ROOT };

enum { MODE_FULL, MODE_SCOUT, MODE_REDUCED, MODE_NULL };

enum { GO, PAUSE, STOP };

/* ---- Limits ------------------------------------------------------------------ */

/* Adds the time since the last look at the clock. */
void simon_advance_time(state_t *s)
{
    uint32_t now, passed;

    if (simon_now) {
        now = simon_now();
        passed = now - s->last_tick;
    } else {
        now = s->nodes;
        passed = (now - s->last_tick) * SIMON_NODE_MICROS;
    }
    s->last_tick = now;
    s->elapsed = s->elapsed + passed < passed ? 0xffffffffu : s->elapsed + passed;
    s->slice_spent += passed;
}

static int limits(state_t *s)
{
    if (s->nodes >= s->node_limit) return STOP;
    if (s->nodes % SIMON_CLOCK_INTERVAL) return GO;
    simon_advance_time(s);
    if (s->elapsed >= s->hard_limit) return STOP;
    return s->slice_spent >= s->slice_length && s->nodes != s->slice_first ? PAUSE : GO;
}

/* ---- Transposition table ------------------------------------------------------- */

/* Pairs of entries: the first keeps the deeper search, the second the latest. */
static slot_t *pair_of(const state_t *s)
{
    return s->table + 2 * (uint32_t)((uint64_t)s->key_hi * s->table_pairs >> 32);
}

#define CHECK(key, depth, bound, age) \
    (((key) & 0xfffffc00u) | (uint32_t)(depth) << 4 | (uint32_t)(bound) << 2 | (age))
#define SLOT_DEPTH(t) ((int)((t)->check >> 4 & 63))
#define SLOT_BOUND(t) ((t)->check >> 2 & 3)
#define SLOT_AGE(t)   ((t)->check & 3)

static const slot_t *probe(const state_t *s)
{
    const slot_t *t = pair_of(s);

    if (!((t[0].check ^ s->key_lo) & 0xfffffc00u) && SLOT_BOUND(t)) return t;
    if (!((t[1].check ^ s->key_lo) & 0xfffffc00u) && SLOT_BOUND(t + 1)) return t + 1;
    return NULL;
}

/* Mate values count from the root in the search, from the position here. */
static void store(state_t *s, int depth, int bound, int score, move_t move)
{
    slot_t *t = pair_of(s);

    if (score >= MATE_BOUND) score += s->ply;
    else if (score <= -MATE_BOUND) score -= s->ply;
    if (((t->check ^ s->key_lo) & 0xfffffc00u) && SLOT_AGE(t) == s->age
        && SLOT_DEPTH(t) > depth)
        t++;
    if (!move && !((t->check ^ s->key_lo) & 0xfffffc00u)) move = t->move;
    t->check = CHECK(s->key_lo, depth, bound, s->age);
    t->score = (int16_t)score;
    t->move = move;
}

static int from_table(const slot_t *t, int ply)
{
    if (t->score >= MATE_BOUND) return t->score - ply;
    if (t->score <= -MATE_BOUND) return t->score + ply;
    return t->score;
}

move_t simon_table_move(const state_t *s)
{
    const slot_t *t = probe(s);

    return t ? t->move : 0;
}

/* ---- Draws --------------------------------------------------------------------- */

/* How often the position has been on the board before, back to the last
 * capture or pawn move. */
int simon_repetitions(const state_t *s)
{
    int now = s->history_length + s->ply, n = 0;
    int first = now > s->fifty ? now - s->fifty : 0;

    for (int i = now - 4; i >= first; i -= 2)
        n += s->history[i] == s->key_lo;
    return n;
}

/* ---- Choosing the next move ------------------------------------------------------ */

static move_t take_best(state_t *s, frame_t *f)
{
    entry_t *pool = s->pool;
    unsigned best = f->next;
    entry_t e;

    for (unsigned i = best + 1; i < f->end; i++)
        if (pool[i] > pool[best]) best = i;
    e = pool[best];
    pool[best] = pool[f->next];
    pool[f->next++] = e;
    return ENTRY_MOVE(e);
}

/* All captures are searched to their end, which takes a few hundred positions as
 * a rule.  With many queens on the board it may take millions, and not even the
 * first depth would be finished.  When that shows, by so many positions without a
 * finished depth, only the piece that moved last may still be taken, from the
 * third half-move of the capture search on. */
#ifndef CROWDED
#define CROWDED 4000
#endif

/* The next move worth trying, 0 at the end.  Lists are generated only when
 * the moves before them have not cut the ply off. */
static move_t next_move(state_t *s, frame_t *f)
{
    move_t m;
    int quiescent = f->depth <= 0 && !f->in_check;

    for (;;) switch (f->stage) {
    case STAGE_ROOT:
        return f->next < f->end ? ENTRY_MOVE(s->pool[f->next++]) : 0;

    case STAGE_HASH:
        f->stage = STAGE_CAPTURES_NEW;
        if (f->hash_move) {
            if (simon_possible(s, f->hash_move)) return f->hash_move;
            f->hash_move = 0;
        }
        break;

    case STAGE_CAPTURES_NEW:
        f->next = f->bad = f->list;
        f->end = (uint16_t)(simon_captures(s, s->pool + f->list) - s->pool);
        f->stage = STAGE_CAPTURES;
        break;

    case STAGE_CAPTURES:
        if (f->next == f->end) {
            f->stage = quiescent ? STAGE_END : STAGE_KILLER_1;
            break;
        }
        m = take_best(s, f);
        if (m == f->hash_move) break;
        if (quiescent && f->depth <= -2 && TO(m) != TO(f[-1].made)
            && s->nodes > CROWDED && !s->depth_done) break;
        /* A capture that loses material waits until last; in the quiescence
         * search it is left out. */
        if (s->board[TO(m)] && TYPE(s->board[FROM(m)]) > TYPE(s->board[TO(m)])
            && simon_exchange(s, m) < 0) {
            if (!quiescent) s->pool[f->bad++] = m;
            break;
        }
        return m;

    case STAGE_KILLER_1:
    case STAGE_KILLER_2:
        m = f->killer[f->stage++ - STAGE_KILLER_1];
        if (m && m != f->hash_move && !s->board[TO(m)] && simon_possible(s, m)
            && !(s->ep && TO(m) == s->ep && TYPE(s->board[FROM(m)]) == PAWN))
            return m;
        break;

    case STAGE_QUIETS_NEW:
        f->next = f->end;
        f->end = (uint16_t)(simon_quiets(s, s->pool + f->next) - s->pool);
        f->stage = STAGE_QUIETS;
        break;

    case STAGE_QUIETS:
        if (f->next == f->end) {
            f->next = f->list;
            f->stage = STAGE_LOSING;
            break;
        }
        m = take_best(s, f);
        if (m == f->hash_move || m == f->killer[0] || m == f->killer[1]) break;
        return m;

    case STAGE_LOSING:
        if (f->next < f->bad) return ENTRY_MOVE(s->pool[f->next++]);
        f->stage = STAGE_END;
        break;

    default:
        return 0;
    }
}

/* ---- What a cutoff teaches --------------------------------------------------------- */

static void reward(state_t *s, frame_t *f, move_t m)
{
    cell_t *c = CELL(s, s->board[FROM(m)], TO(m));
    int32_t gain = f->depth > 15 ? 225 * 32 : f->depth * f->depth * 32;

    if (f->killer[0] != m) {
        f->killer[1] = f->killer[0];
        f->killer[0] = m;
    }
    /* Approaches 65535 and never passes it. */
    CELL_HISTORY(c) += gain - (int32_t)((uint32_t)CELL_HISTORY(c) * (uint32_t)gain >> 16);
}

static void keep_line(state_t *s, int ply, move_t m)
{
    int n;

    if (ply >= SIMON_PV_MAX) return;
    n = s->pv_length[ply + 1];
    if (n > SIMON_PV_MAX - 1 - ply) n = SIMON_PV_MAX - 1 - ply;
    s->pv[ply][0] = m;
    for (int i = 0; i < n; i++) s->pv[ply][i + 1] = s->pv[ply + 1][i];
    s->pv_length[ply] = (uint8_t)(n + 1);
}

/* ---- Null move ------------------------------------------------------------------- */

static void make_null(state_t *s, frame_t *f)
{
    f->key_lo = s->key_lo;
    f->key_hi = s->key_hi;
    f->ep = s->ep;
    f->fifty = s->fifty;
    f->made = 0;
    f->captured = f->promoted = 0;
    if (s->ep) {
        s->key_lo ^= s->ep_key[FILE_OF(s->ep)][0];
        s->key_hi ^= s->ep_key[FILE_OF(s->ep)][1];
        s->ep = 0;
    }
    s->fifty = 0;                       /* no repetition across a null move */
    s->side ^= 1;
    s->key_lo ^= s->side_key[0];
    s->key_hi ^= s->side_key[1];
}

static void unmake_null(state_t *s, const frame_t *f)
{
    s->side ^= 1;
    s->key_lo = f->key_lo;
    s->key_hi = f->key_hi;
    s->ep = f->ep;
    s->fifty = f->fifty;
}

/* ---- The root ----------------------------------------------------------------------- */

static void start_iteration(state_t *s)
{
    frame_t *f = s->frames;

    f->alpha = s->window_low;
    f->beta = s->window_high;
    f->best = -INFINITE;
    f->best_move = 0;
    f->depth = (int8_t)s->depth;
    f->stage = STAGE_ROOT;
    f->list = f->next = 0;
    f->end = f->bad = s->root_moves;
    f->tried = f->skipped = 0;
    s->depth_first = s->nodes;
    s->best_nodes = 0;
}

/* The best move goes to the front, the others keep their order. */
static void root_move_to_front(state_t *s, move_t m)
{
    unsigned i = 0;
    entry_t e;

    while (i < s->root_moves && ENTRY_MOVE(s->pool[i]) != m) i++;
    if (i == s->root_moves) return;
    e = s->pool[i];
    for (; i; i--) s->pool[i] = s->pool[i - 1];
    s->pool[0] = e;
}

/* All root moves are done.  Returns 1 if the search is over. */
static int end_iteration(state_t *s)
{
    frame_t *f = s->frames;
    int score = f->best, drop;

    if (score <= s->window_low && s->window_low > -INFINITE) {
        s->window_low = -INFINITE;           /* worse than expected: again */
        return 0;
    }
    root_move_to_front(s, f->best_move);
    if (score >= s->window_high && s->window_high < INFINITE) {
        s->window_high = INFINITE;           /* better than expected: again */
        return 0;
    }
    drop = s->depth_done ? s->done_score - score : 0;
    if (s->depth_done && f->best_move == s->done_pv[0]) s->stable++;
    else                                                s->stable = 0;
    s->recapture = TO(f->best_move) == s->taken_on;
    s->depth_done = s->depth;
    s->done_score = (int16_t)score;
    s->root_best = s->margin ? simon_choose(s) : f->best_move;
    s->done_pv_length = s->pv_length[0];
    memcpy(s->done_pv, s->pv[0], sizeof s->done_pv);

    if (s->depth >= s->depth_limit) return 1;
    simon_advance_time(s);
    if (simon_time_spent(s, drop, s->nodes - s->depth_first)) return 1;
    if (score >= MATE - s->depth || score <= -MATE + s->depth) return 1;
    if (s->root_moves == 1 && s->depth >= 4) return 1;

    s->depth++;
    s->window_low = -INFINITE;
    s->window_high = INFINITE;
    if (s->depth > 3 && !s->margin && score > -2000 && score < 2000) {
        s->window_low = (int16_t)(score - 35);
        s->window_high = (int16_t)(score + 35);
    }
    return 0;
}

void simon_search_start(state_t *s)
{
    s->ply = 0;
    s->nodes = 0;
    s->depth = 1;
    s->depth_done = 0;
    s->seldepth = 0;
    s->done_score = 0;
    s->done_pv_length = 0;
    s->age = (s->age + 1) & 3;
    s->window_low = -INFINITE;
    s->window_high = INFINITE;
    s->root_best = ENTRY_MOVE(s->pool[0]);
    s->stable = s->recapture = 0;
    s->history[s->history_length] = s->key_lo;
    memset(s->pv_length, 0, sizeof s->pv_length);
    for (int i = 0; i < MAX_PLY + 2; i++)
        s->frames[i].killer[0] = s->frames[i].killer[1] = 0;
    for (int piece = 2; piece < PIECES; piece++)
        for (int sq = 0; sq < 128; sq = (sq + 9) & ~8)
            CELL_HISTORY(CELL(s, piece, sq)) >>= 2;
    start_iteration(s);
}

void simon_search_unwind(state_t *s)
{
    while (s->ply) {
        const frame_t *f = &s->frames[--s->ply];
        if (f->mode == MODE_NULL) unmake_null(s, f);
        else                      simon_unmake(s, f);
    }
}

/* ---- The search ------------------------------------------------------------------------ */

/* Hand a window and a depth to the ply below and go there. */
#define CHILD(low, high, plies) \
    (f[1].alpha = (int16_t)(low), f[1].beta = (int16_t)(high), \
     f[1].depth = (int8_t)(plies), s->ply++, f++)

int simon_search_run(state_t *s)
{
    frame_t *f = s->frames + s->ply;
    const slot_t *t;
    move_t m;
    int v, reduction, quiet;

    if (s->ply == 0) goto next;

enter:
    switch (limits(s)) {
    case PAUSE: return 0;
    case STOP:
        simon_search_unwind(s);
        return 1;
    default: break;
    }
    s->nodes++;
    if (s->ply > s->seldepth) s->seldepth = (uint8_t)s->ply;
    if (s->ply <= SIMON_PV_MAX) s->pv_length[s->ply] = 0;
    s->history[s->history_length + s->ply] = s->key_lo;

    v = 0;
    if (f[-1].mode != MODE_NULL) {
        if (s->fifty >= 4 && simon_repetitions(s)) {
            v = s->ply & 1 ? s->restless : -s->restless;
            goto leave;
        }
        if (s->fifty >= 100 && !f->in_check) goto leave;
        if (s->count[0] + s->count[1] < 5 && simon_material_draw(s)) goto leave;
    }
    f->list = f[-1].end;
    if (s->ply >= MAX_PLY || f->list > MOVE_POOL - MOVE_RESERVE) {
        v = simon_evaluate(s, f->alpha, f->beta);
        goto leave;
    }

    f->best = -INFINITE;
    f->best_move = 0;
    f->hash_move = 0;
    f->tried = f->skipped = 0;
    f->next = f->end = f->bad = f->list;
    f->stage = STAGE_HASH;

    if (f->depth <= 0 && !f->in_check) {
        /* Quiescence: the side to move may stop capturing at any time. */
        f->stage = STAGE_CAPTURES_NEW;
        f->eval = (int16_t)simon_evaluate(s, f->alpha, f->beta);
        f->best = f->eval;
        v = f->best;
        if (v >= f->beta) goto leave;
        if (v > f->alpha) f->alpha = (int16_t)v;
        goto next;
    }
    t = probe(s);
    if (t) {
        f->hash_move = t->move;
        v = from_table(t, s->ply);
        if (SLOT_DEPTH(t) >= f->depth && f->beta - f->alpha == 1
            && (SLOT_BOUND(t) & (v >= f->beta ? BOUND_LOWER : BOUND_UPPER)))
            goto leave;
    }

    if (!f->in_check) {
        f->eval = (int16_t)simon_evaluate(s, f->alpha, f->beta);
        if (f->beta - f->alpha == 1 && f->beta < MATE_BOUND && f->beta > -MATE_BOUND) {
            /* So far ahead that the few plies left will not change it. */
            v = f->eval - 80 * f->depth;
            if (f->depth <= 6 && v >= f->beta) goto leave;
            /* If even passing keeps the advantage, a move will too - except
             * in endgames, where having to move can be the whole trouble. */
            if (f->depth >= 2 && f->eval >= f->beta && f[-1].mode != MODE_NULL
                && s->count[s->side] - s->number[PIECE(PAWN, s->side)] > 1) {
                make_null(s, f);
                f->mode = MODE_NULL;
                f[1].in_check = 0;
                CHILD(-f->beta, -f->beta + 1, f->depth - 3 - f->depth / 5);
                goto enter;
            }
        }
    }

next:
    m = next_move(s, f);
    if (!m) {
        if (s->ply == 0) {
            if (end_iteration(s)) return 1;
            start_iteration(s);
            goto next;
        }
        v = f->best;
        if (!f->tried && (f->depth > 0 || f->in_check)) {
            if (f->skipped)       v = f->eval;
            else if (f->in_check) v = s->ply - MATE;
            else                  v = 0;
            goto leave;
        }
        if (f->depth > 0)
            store(s, f->depth, f->best_move ? BOUND_EXACT : BOUND_UPPER, v, f->best_move);
        goto leave;
    }
    if (s->overlook && s->ply && simon_overlooked(s, f, m)) {
        f->skipped = 1;
        goto next;
    }
    if (s->ply == 0) s->move_first = s->nodes;
    /* Near the leaves the list of quiet moves, best first, is not followed to its
     * end: after the ninth move at depth 1, the 18th at 2, the 33rd at 3 hardly
     * any changes the result.  Only the losing captures are still tried. */
    if (f->stage == STAGE_QUIETS && f->depth <= 3 && !f->in_check
        && f->beta - f->alpha == 1 && f->best > -MATE_BOUND
        && f->tried >= 6 + 3 * f->depth * f->depth) {
        f->next = f->list;
        f->stage = STAGE_LOSING;
        goto next;
    }
    if (!simon_make(s, f, m)) goto next;
    f->tried++;
    f[1].in_check = (uint8_t)simon_gives_check(s, f);
    quiet = !f->captured && !f->promoted;

    /* Close to the leaves a quiet move will not make up for a large deficit. */
    if (quiet && s->ply && f->depth > 0 && f->depth <= 2 && f->tried > 1
        && !f->in_check && !f[1].in_check && f->best > -MATE_BOUND
        && f->eval + 60 + 110 * f->depth <= f->alpha) {
        simon_unmake(s, f);
        goto next;
    }

    f->next_depth = (int8_t)(f->depth - 1);
    if (f[1].in_check && f->depth > 0 && s->ply < 2 * s->depth) f->next_depth++;

    if (f->depth <= 0 || f->tried == 1 || (s->ply == 0 && s->margin)) {
        f->mode = MODE_FULL;
        CHILD(-f->beta, -f->alpha, f->next_depth);
        goto enter;
    }
    reduction = 0;
    if (f->depth >= 3 && f->tried > 3 && quiet && !f->in_check && !f[1].in_check)
        reduction = 1 + (f->tried > 10) + (f->depth > 7);
    f->mode = reduction ? MODE_REDUCED : MODE_SCOUT;
    CHILD(-f->alpha - 1, -f->alpha, f->next_depth - reduction);
    goto enter;

leave:
    s->ply--;
    f--;
    v = -v;
    switch (f->mode) {
    case MODE_NULL:
        unmake_null(s, f);
        if (v < f->beta) goto next;
        if (v >= MATE_BOUND) v = f->beta;     /* not proven by a real move */
        goto leave;
    case MODE_REDUCED:
        if (v > f->alpha) {
            f->mode = MODE_SCOUT;
            CHILD(-f->alpha - 1, -f->alpha, f->next_depth);
            goto enter;
        }
        break;
    case MODE_SCOUT:
        if (v > f->alpha && v < f->beta) {
            f->mode = MODE_FULL;
            CHILD(-f->beta, -f->alpha, f->next_depth);
            goto enter;
        }
        break;
    default:
        break;
    }
    simon_unmake(s, f);
    m = f->made;

    if (s->ply == 0 && s->margin) {
        /* A weak level chooses among moves of nearly equal value, so all of
         * those need their exact value: keep the window open below the best. */
        s->pool[f->next - 1] = ENTRY(v > f->alpha ? v + 32768 : 0, m);
        if (v > f->best) {
            f->best = (int16_t)v;
            f->best_move = m;
            s->best_nodes = s->nodes - s->move_first;
            if (!s->depth_done) s->root_best = m;   /* better than the first move */
            keep_line(s, 0, m);
            if (v - s->margin - 1 > f->alpha) f->alpha = (int16_t)(v - s->margin - 1);
        }
        goto next;
    }
    if (v > f->best) {
        f->best = (int16_t)v;
        if (v > f->alpha) {
            f->best_move = m;
            keep_line(s, s->ply, m);
            if (s->ply == 0) {
                s->root_best = m;                   /* counts even if cut short */
                s->best_nodes = s->nodes - s->move_first;
            }
            if (v >= f->beta) {
                if (s->ply == 0) {
                    f->next = f->end;               /* wider window, same depth */
                    goto next;
                }
                if (f->depth > 0) {
                    if (!f->captured && !f->promoted) reward(s, f, m);
                    store(s, f->depth, BOUND_LOWER, v, m);
                }
                goto leave;
            }
            f->alpha = (int16_t)v;
        }
    }
    goto next;
}
