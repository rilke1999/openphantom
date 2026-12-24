/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_api.c - the interface: openphantom_engine.h and simon.h.
 */
#include "simon_internal.h"

#define SIMON_NAME "Simon 0.5"

/* The only two variables outside the arena. */
static state_t *engine;
simon_clock_fn simon_now;

#define TABLE_MIN   4096
#define FOREVER     0xffffffffu

/* The position of the game while the board shows another one. */
#define GAME(s)     ((const state_t *)(const void *)(s)->real)

void simon_set_clock(simon_clock_fn now_us) { simon_now = now_us; }

/* ---- Moves in text ------------------------------------------------------------ */

void simon_write_square(char *c, int sq)
{
    c[0] = (char)('a' + FILE_OF(sq));
    c[1] = (char)('1' + RANK_OF(sq));
    c[2] = 0;
}

void simon_write_move(op_move_t *out, move_t m, int promotes)
{
    simon_write_square(out->from, FROM(m));
    simon_write_square(out->to, TO(m));
    out->promo = promotes ? "??nbrq"[PROMO_TYPE(m)] : 0;
}

int simon_promotes(const state_t *s, move_t m)
{
    return TYPE(s->board[FROM(m)]) == PAWN && (RANK_OF(TO(m)) == 0 || RANK_OF(TO(m)) == 7);
}

static int read_square(const char *c)
{
    if (c[0] < 'a' || c[0] > 'h' || c[1] < '1' || c[1] > '8') return -1;
    return SQ(c[0] - 'a', c[1] - '1');
}

/* 0 if the text is no move.  A promotion without a letter means a queen. */
move_t simon_read_move(const op_move_t *in)
{
    int from = read_square(in->from), to = read_square(in->to), type = QUEEN;

    if (from < 0 || to < 0) return 0;
    switch (in->promo) {
    case 'n': case 'N': type = KNIGHT; break;
    case 'b': case 'B': type = BISHOP; break;
    case 'r': case 'R': type = ROOK;   break;
    default: break;
    }
    return MOVE_PROMO(from, to, type);
}

/* ---- The game --------------------------------------------------------------------- */

/* The game's moves are made on a frame of their own, so that the search under
 * way, whose frames begin at 0, is not disturbed by a question. */
void simon_look_at_king(state_t *s)
{
    DESK(s)->in_check =
        (uint8_t)simon_attacked(s, s->list[s->side][0], s->side ^ 1);
}

int simon_is_legal(state_t *s, move_t m)
{
    if (!simon_possible(s, m) || !simon_make(s, DESK(s), m)) return 0;
    simon_unmake(s, DESK(s));
    return 1;
}

/* Shows the game's position while a search is under way, and takes it away
 * again.  In between, anything may be done to the board. */
void simon_show_game(state_t *s)
{
    memcpy(s->aside, s, POSITION_BYTES);
    if (s->running) memcpy(s, s->real, POSITION_BYTES);
    simon_look_at_king(s);
}

void simon_show_search(state_t *s) { memcpy(s, s->aside, POSITION_BYTES); }

/* Two positions are the same for the repetition rule only if the same moves
 * are possible.  make() notes an en passant square if a pawn stands beside;
 * here it is dropped again if that pawn is pinned. */
static void settle(state_t *s)
{
    simon_look_at_king(s);
    if (s->ep) {
        int behind = s->ep - FORWARD(s->side), file = FILE_OF(s->ep);
        if (!((file > 0 && simon_is_legal(s, MOVE(behind - 1, s->ep)))
              || (file < 7 && simon_is_legal(s, MOVE(behind + 1, s->ep))))) {
            s->key_lo ^= s->ep_key[file][0];
            s->key_hi ^= s->ep_key[file][1];
            s->ep = 0;
        }
    }
}

/* Makes a legal move on the board of the game. */
void simon_step_on(state_t *s, move_t m)
{
    simon_make(s, DESK(s), m);
    s->taken_on = DESK(s)->captured ? (uint8_t)TO(m) : 0xff;
    if (s->fifty > 150) s->fifty = 150;
    if (s->side == WHITE && s->fullmove < 9999) s->fullmove++;
    settle(s);
    if (s->has_names) s->opening = simon_book_name(s, s->opening);
}

/* The same, with its part in the repetition rule. */
static void play(state_t *s, move_t m)
{
    if (s->history_length == HISTORY - MAX_PLY - 1) {
        s->history_length--;
        memmove(s->history, s->history + 1, s->history_length * sizeof s->history[0]);
    }
    s->history[s->history_length++] = s->key_lo;
    simon_step_on(s, m);
    if (s->fifty == 0) s->history_length = 0;
}

/* From the start of the game through its first `length` moves. */
static void replay(state_t *s, int length)
{
    s->ply = 0;
    simon_unpack(s, &s->start);
    s->history_length = 0;
    s->taken_on = 0xff;
    s->opening = NULL;
    simon_look_at_king(s);
    for (int i = 0; i < length; i++) play(s, s->game[i]);
    s->finished = 0;
    s->expected = 0;
}

/* Ends whatever search is under way; the board shows the game again. */
static void stop(state_t *s)
{
    if (s->running) simon_search_unwind(s);
    if (s->running >= RUN_PONDER) replay(s, s->game_length);
    s->running = RUN_IDLE;
    s->finished = 0;
}

/* Leaves the legal ones of the generated moves in `out`; returns how many. */
int simon_legal_list(state_t *s, entry_t *out)
{
    entry_t *end = simon_quiets(s, simon_captures(s, out));
    int n = 0;

    for (entry_t *e = out; e != end; e++)
        if (simon_is_legal(s, ENTRY_MOVE(*e))) out[n++] = *e;
    return n;
}

static void begin_game(state_t *s)
{
    simon_pack(s, &s->start);
    s->game_length = 0;
}

void op_engine_new_game(void)
{
    state_t *s = engine;

    if (!s) return;
    stop(s);
    memset(s->table, 0, s->table_pairs * 2 * sizeof *s->table);
    for (int piece = 2; piece < PIECES; piece++)
        for (int i = 0; i < 64; i++)
            CELL_HISTORY(CELL(s, piece, SQ(i & 7, i >> 3))) = 0;
    s->age = 0;
    s->random = 0;
    s->hopeless[0] = s->hopeless[1] = 0;
    s->expected = 0;
    s->taken_on = 0xff;
    simon_read_fen(s, "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    s->history_length = 0;
    s->opening = NULL;
    simon_look_at_king(s);
    begin_game(s);
}

int op_engine_set_position_fen(const char *fen)
{
    state_t *s = engine;
    int error;

    if (!s) return SIMON_E_STATE;
    if (!fen) return SIMON_E_ARGUMENT;
    stop(s);
    s->expected = 0;
    error = simon_read_fen(s, fen);
    if (error) {
        replay(s, s->game_length);             /* the old position stays */
        return error;
    }
    s->hopeless[0] = s->hopeless[1] = 0;
    s->history_length = 0;
    s->taken_on = 0xff;
    s->opening = NULL;
    settle(s);
    begin_game(s);
    return SIMON_OK;
}

static int state_of_game(state_t *s)
{
    simon_look_at_king(s);
    if (!simon_legal_list(s, s->pool + MOVE_POOL))
        return DESK(s)->in_check ? SIMON_CHECKMATE : SIMON_STALEMATE;
    if (simon_repetitions(s) >= 2) return SIMON_DRAW_REPETITION;
    if (s->fifty >= 100) return SIMON_DRAW_FIFTY;
    if (simon_material_draw(s)) return SIMON_DRAW_MATERIAL;
    return SIMON_ONGOING;
}

int simon_make_move(const op_move_t *move)
{
    state_t *s = engine;
    move_t m, expected;
    int legal;

    if (!s) return SIMON_E_STATE;
    if (!move) return SIMON_E_ARGUMENT;
    if (s->running == RUN_SEARCH) return SIMON_E_BUSY;
    m = simon_read_move(move);
    simon_show_game(s);
    if (!simon_promotes(s, m)) m &= 0x3fff;
    legal = simon_is_legal(s, m);
    if (legal && s->running == RUN_PONDER && m == s->guess
        && s->game_length < GAME_MOVES) {
        /* Guessed right: the board of the search is the board of the game. */
        simon_step_on(s, m);
        memcpy(s->real, s, POSITION_BYTES);
        simon_show_search(s);
        s->game[s->game_length++] = m;
        s->game_state = SIMON_ONGOING;
        s->running = RUN_HIT;
        return SIMON_OK;
    }
    simon_show_search(s);
    if (!legal) return SIMON_E_MOVE;
    expected = s->finished && s->done_pv_length > 1 && m == s->root_best
               && m == s->done_pv[0] ? s->done_pv[1] : 0;
    stop(s);
    simon_look_at_king(s);
    if (s->game_length == GAME_MOVES) {
        /* A very long game: its first moves can no longer be taken back. */
        const int drop = 64;
        replay(s, drop);
        simon_pack(s, &s->start);
        s->game_length -= drop;
        memmove(s->game, s->game + drop, s->game_length * sizeof s->game[0]);
        replay(s, s->game_length);
    }
    s->game[s->game_length++] = m;
    play(s, m);
    s->expected = expected;
    return SIMON_OK;
}

int simon_undo_move(void)
{
    state_t *s = engine;

    if (!s) return SIMON_E_STATE;
    if (s->running == RUN_SEARCH) return SIMON_E_BUSY;
    if (!s->game_length) return SIMON_E_MOVE;
    stop(s);
    s->hopeless[0] = s->hopeless[1] = 0;
    replay(s, --s->game_length);
    return SIMON_OK;
}

int simon_state(void)
{
    state_t *s = engine;

    if (!s) return SIMON_E_STATE;
    /* While a search runs the list of repetitions is in its hands. */
    if (s->running) return s->game_state;
    s->ply = 0;
    return state_of_game(s);
}

int simon_in_check(void)
{
    state_t *s = engine;
    int in_check;

    if (!s) return SIMON_E_STATE;
    simon_show_game(s);
    in_check = DESK(s)->in_check;
    simon_show_search(s);
    return in_check;
}

int simon_side_to_move(void)
{
    if (!engine) return SIMON_E_STATE;
    return engine->running ? GAME(engine)->side : engine->side;
}

int simon_can_mate(int side)
{
    state_t *s = engine;
    int able;

    if (!s) return SIMON_E_STATE;
    if (side < 0 || side > 1) return SIMON_E_ARGUMENT;
    simon_show_game(s);
    /* A bare king never; a lone minor piece only if the other side has men of
     * its own to stand in its king's way. */
    able = s->count[side] > 1 && !simon_material_draw(s)
        && !(s->count[side] == 2 && s->count[side ^ 1] == 1
             && TYPE(s->board[s->list[side][1]]) <= BISHOP
             && TYPE(s->board[s->list[side][1]]) != PAWN);
    simon_show_search(s);
    return able;
}

int simon_legal_moves(const char *square, op_move_t *out, int max)
{
    state_t *s = engine;
    entry_t *list;
    int n, sq = -1, found = 0;

    if (!s) return SIMON_E_STATE;
    if (square && (sq = read_square(square)) < 0) return SIMON_E_ARGUMENT;
    simon_show_game(s);
    list = s->pool + MOVE_POOL;
    n = simon_legal_list(s, list);
    for (int i = 0; i < n; i++) {
        move_t m = ENTRY_MOVE(list[i]);
        if (sq >= 0 && FROM(m) != sq) continue;
        if (out && found < max) simon_write_move(&out[found], m, simon_promotes(s, m));
        found++;
    }
    simon_show_search(s);
    return found;
}

int simon_get_fen(char *buffer, size_t bytes)
{
    state_t *s = engine;
    int result;

    if (!s) return SIMON_E_STATE;
    if (!buffer) return SIMON_E_ARGUMENT;
    simon_show_game(s);
    result = simon_write_fen(s, buffer, bytes);
    simon_show_search(s);
    return result;
}

/* ---- Settings ------------------------------------------------------------------------ */

static const char *const repertoires[] =
    { "Any", "Classical", "Sharp", "Quiet", "Rare" };
static const char *const draw_habits[] = { "Never", "When not better", "Always" };

static const simon_setting_t settings[SETTINGS] = {
    [SET_LEVEL]     = { "level", "Playing strength", simon_level_names, 0, 20, 8, SIMON_CHOICE },
    [SET_MOVE_TIME] = { "move_time", "Thinking time per move, ms", NULL,
                        50, 3600000, 5000, SIMON_NUMBER },
    [SET_DEPTH]     = { "depth", "Look ahead at most, half-moves (0 = no limit)", NULL,
                        0, 60, 0, SIMON_NUMBER },
    [SET_NODES]     = { "nodes", "Positions per move at most (0 = no limit)", NULL,
                        0, 1000000000, 0, SIMON_NUMBER },
    [SET_SEED]      = { "seed", "Seed for repeatable games (0 = different each time)",
                        NULL, 0, 0x7fffffff, 0, SIMON_NUMBER },
    [SET_BOOK]      = { "book", "Use the opening book", NULL, 0, 1, 1, SIMON_SWITCH },
    [SET_VARIETY]   = { "variety", "Vary the openings", NULL, 0, 1, 1, SIMON_SWITCH },
    [SET_REPERTOIRE] = { "repertoire", "Kind of openings", repertoires, 0, 4, 0, SIMON_CHOICE },
    [SET_RESERVE]   = { "reserve", "Time per move lost outside the engine, ms", NULL,
                        0, 30000, 100, SIMON_NUMBER },
    [SET_PONDER]    = { "ponder", "Think on the person's time", NULL, 0, 1, 1, SIMON_SWITCH },
    [SET_RESIGN]    = { "resign", "Give up when hopeless", NULL, 0, 1, 1, SIMON_SWITCH },
    [SET_ADAPT]     = { "adapt", "Level follows the person", NULL, 0, 1, 0, SIMON_SWITCH },
    [SET_DRAWS]     = { "draws", "Accept a draw", draw_habits, 0, 2, 1, SIMON_CHOICE },
};

int simon_setting_count(void) { return SETTINGS; }

const simon_setting_t *simon_setting(int index)
{
    return index >= 0 && index < SETTINGS ? &settings[index] : NULL;
}

static int find_setting(const char *name)
{
    if (!engine) return SIMON_E_STATE;
    for (int i = 0; name && i < SETTINGS; i++) {
        const char *a = settings[i].name, *b = name;
        while (*a && *a == *b) a++, b++;
        if (*a == *b) return i;
    }
    return SIMON_E_ARGUMENT;
}

int simon_get(const char *name, int32_t *value)
{
    int i = find_setting(name);

    if (i < 0) return i;
    if (!value) return SIMON_E_ARGUMENT;
    *value = engine->setting[i];
    return SIMON_OK;
}

int simon_set(const char *name, int32_t value)
{
    int i = find_setting(name);

    if (i < 0) return i;
    if (value < settings[i].min || value > settings[i].max) return SIMON_E_ARGUMENT;
    engine->setting[i] = value;
    return SIMON_OK;
}

int simon_set_book(const void *bytes, size_t length)
{
    int sound;

    if (!engine) return SIMON_E_STATE;
    engine->book = NULL;
    engine->opening = NULL;
    engine->has_names = 0;
    if (!bytes) return SIMON_OK;
    sound = simon_book_check(bytes, length);
    if (!sound) return SIMON_E_ARGUMENT;
    engine->book = bytes;
    engine->has_names = sound == 2;
    return SIMON_OK;
}

/* One level up or down a game finds the person within a few games and then
 * stays near; from the third equal result in a row on it is two, for whoever
 * begins far off.  tune/adapt.py shows how fast. */
int simon_game_over(int person)
{
    state_t *s = engine;
    int32_t level;

    if (!s) return SIMON_E_STATE;
    if (person < -1 || person > 1) return SIMON_E_ARGUMENT;
    level = s->setting[SET_LEVEL];
    if (!s->setting[SET_ADAPT]) return (int)level;
    if (person && person == s->last_result) {
        if (s->equal_results < 3) s->equal_results++;
    }
    else s->equal_results = 1;
    s->last_result = (int8_t)person;
    level += person * (s->equal_results == 3 ? 2 : 1);
    s->setting[SET_LEVEL] = level < 0 ? 0 : level > LEVELS - 1 ? LEVELS - 1 : level;
    return (int)s->setting[SET_LEVEL];
}

const char *simon_opening(void)
{
    if (!engine) return NULL;
    return engine->running ? GAME(engine)->opening : engine->opening;
}

/* ---- Thinking ---------------------------------------------------------------------------- */

static uint32_t to_micros(uint32_t ms) { return ms > 4000000 ? 4000000000u : ms * 1000; }

static uint32_t lesser(uint32_t a, uint32_t b) { return a < b ? a : b; }

static void set_limits(state_t *s, const simon_limits_t *given)
{
    simon_limits_t lim = *given;
    int level = lim.base.skill == SIMON_SKILL_FROM_SETTINGS ? s->setting[SET_LEVEL]
              : lim.base.skill > 20 ? 20 : lim.base.skill;
    const level_t *l = &simon_levels[level];
    uint32_t hard = lim.base.max_millis, soft = 0, depth;

    if (!hard && !lim.base.max_depth && !lim.max_nodes && !lim.remaining_ms) {
        hard = (uint32_t)s->setting[SET_MOVE_TIME];
        lim.base.max_depth = (uint16_t)s->setting[SET_DEPTH];
        lim.max_nodes = (uint32_t)s->setting[SET_NODES];
    }
    /* A new depth costs about as much as all before it: with more than half
     * of the time gone it would not be finished. */
    if (hard) soft = hard / 2 + hard / 16;
    if (lim.remaining_ms) {
        uint32_t clock_soft, clock_hard;
        simon_share_clock(&lim, (uint32_t)s->setting[SET_RESERVE], s->fullmove,
                          &clock_soft, &clock_hard);
        soft = hard ? lesser(soft, clock_soft) : clock_soft;
        hard = hard ? lesser(hard, clock_hard) : clock_hard;
    }

    depth = lim.base.max_depth && lim.base.max_depth < 60 ? lim.base.max_depth : 60;
    if (l->depth) depth = lesser(depth, l->depth);
    s->depth_limit = (uint8_t)depth;
    s->node_limit = lim.max_nodes ? lim.max_nodes : FOREVER;
    if (l->nodes) s->node_limit = lesser(s->node_limit, l->nodes);
    s->hard_limit = hard ? to_micros(hard) : FOREVER;
    s->soft_limit = hard ? to_micros(soft) : FOREVER;
    s->level = (uint8_t)level;
    s->overlook = l->overlook;
    s->margin = l->margin;
    s->restless = l->restless;
}

static const simon_limits_t from_settings =
    { .base = { .skill = SIMON_SKILL_FROM_SETTINGS } };

/* Everything a search needs, for the position on the board.  0: no move. */
static int prepare(state_t *s, const simon_limits_t *limits)
{
    int n;

    s->ply = 0;
    s->nodes = 0;
    s->last_tick = simon_now ? simon_now() : 0;
    s->elapsed = 0;
    s->credit = 0;
    s->from_book = 0;
    s->ponder_done = 0;
    set_limits(s, limits ? limits : &from_settings);
    if (s->setting[SET_SEED]) s->random = (uint32_t)s->setting[SET_SEED];
    else                      s->random = simon_scramble(s->random + s->last_tick + 1);
    s->noise = simon_scramble(s->random ^ s->key_lo ^ (uint32_t)s->fullmove << 20);

    simon_look_at_king(s);
    s->frames[0].in_check = DESK(s)->in_check;
    n = simon_legal_list(s, s->pool);
    s->root_moves = (uint16_t)n;
    if (n) simon_search_start(s);
    return n;
}

static move_t book_move(const state_t *s)
{
    if (!s->book || !s->setting[SET_BOOK]) return 0;
    return simon_book_move(s, s->pool, simon_levels[s->level].book,
                           (1u << s->setting[SET_REPERTOIRE]) >> 1,
                           s->setting[SET_VARIETY] ? s->noise >> 1 : 0);
}

/* Counts for each side by itself, and each move once: a hint for the person says
 * nothing about the engine's game. */
static void note_prospects(state_t *s)
{
    int us = s->side;

    if (s->done_score > -900) {
        s->hopeless[us] = 0;
    } else if (!s->hopeless[us] || s->hopeless_at[us] != s->fullmove) {
        s->hopeless_at[us] = s->fullmove;
        if (s->hopeless[us] < 255) s->hopeless[us]++;
    }
}

static void finish(state_t *s)
{
    simon_search_unwind(s);
    if (!s->from_book && s->depth_done) note_prospects(s);
    s->running = RUN_IDLE;
    s->finished = 1;
}

/* The person has made the move that was pondered.  The search gets the limits
 * of a real one; what it has done already counts as time spent.  0: it was a
 * search for another level and is of no use. */
static int go_on(state_t *s, const simon_limits_t *limits)
{
    int level = s->level;

    simon_advance_time(s);
    set_limits(s, limits ? limits : &from_settings);
    if (s->level != level) return 0;
    s->credit = s->elapsed;
    s->elapsed = 0;
    s->running = RUN_SEARCH;
    if (s->ponder_done || s->depth_done >= s->depth_limit
        || (s->depth_done && s->credit >= s->soft_limit))
        finish(s);
    return 1;
}

int simon_begin(const simon_limits_t *limits)
{
    state_t *s = engine;
    move_t m;

    if (!s) return SIMON_E_STATE;
    if (s->running == RUN_HIT && go_on(s, limits)) return 1;
    stop(s);
    s->game_state = (uint8_t)state_of_game(s);
    memcpy(s->real, s, POSITION_BYTES);
    if (!prepare(s, limits)) return 0;
    s->running = RUN_SEARCH;
    m = book_move(s);
    if (m) {
        s->root_best = m;
        s->from_book = 1;
        finish(s);
    }
    return 1;
}

int simon_ponder(const simon_limits_t *limits, op_move_t *guess)
{
    state_t *s = engine;
    move_t m;

    if (!s) return SIMON_E_STATE;
    if (s->running == RUN_SEARCH) return SIMON_E_BUSY;
    if (!s->setting[SET_PONDER]) return 0;
    m = s->expected;
    stop(s);
    simon_look_at_king(s);
    if (!m || !simon_is_legal(s, m)) m = simon_table_move(s);
    if (!m || !simon_is_legal(s, m)) return 0;
    if (state_of_game(s) != SIMON_ONGOING) return 0;

    s->game_state = SIMON_ONGOING;
    memcpy(s->real, s, POSITION_BYTES);
    s->guess = m;
    if (guess) simon_write_move(guess, m, simon_promotes(s, m));
    play(s, m);
    s->running = RUN_PONDER;
    if (state_of_game(s) != SIMON_ONGOING || !prepare(s, limits) || book_move(s)) {
        stop(s);
        return 0;
    }
    s->hard_limit = s->soft_limit = FOREVER;
    return 1;
}

/* Lets the search run until it ends or its slice is over. */
static int think(state_t *s, uint32_t micros)
{
    simon_advance_time(s);
    s->slice_first = s->nodes;
    s->slice_spent = 0;
    s->slice_length = micros;
    return simon_search_run(s);
}

static int answer(const state_t *s, op_move_t *out)
{
    simon_write_move(out, s->root_best, simon_promotes(s, s->root_best));
    return 1;
}

int op_engine_bestmove(const op_engine_limits_t *lim, op_move_t *out)
{
    simon_limits_t limits;
    int started;

    if (!engine) return SIMON_E_STATE;
    if (!out) return SIMON_E_ARGUMENT;
    memset(&limits, 0, sizeof limits);
    if (lim) limits.base = *lim;
    started = simon_begin(lim ? &limits : NULL);
    if (started <= 0) return started;
    if (engine->running) {
        while (!think(engine, FOREVER)) { }
        finish(engine);
    }
    return answer(engine, out);
}

int op_engine_step(uint32_t budget_micros, op_move_t *out)
{
    state_t *s = engine;

    if (!s) return SIMON_E_STATE;
    if (!out) return SIMON_E_ARGUMENT;
    if (s->running == RUN_PONDER) {
        if (!s->ponder_done) s->ponder_done = (uint8_t)think(s, budget_micros);
        return 0;
    }
    if (s->running == RUN_HIT || (!s->running && !s->finished)) {
        int started = simon_begin(NULL);
        if (started < 0) return started;
        if (!started) return SIMON_E_NO_MOVE;
    }
    if (s->running) {
        if (!think(s, budget_micros)) return 0;
        finish(s);
    }
    return answer(s, out);
}

int simon_abort(op_move_t *out)
{
    state_t *s = engine;

    if (!s) return SIMON_E_STATE;
    if (!out) return SIMON_E_ARGUMENT;
    if (s->running == RUN_SEARCH) finish(s);
    else if (s->running) stop(s);
    return s->finished ? answer(s, out) : 0;
}

int simon_info(simon_info_t *out)
{
    state_t *s = engine;
    int score, n = 0;

    if (!s) return SIMON_E_STATE;
    if (!out) return SIMON_E_ARGUMENT;
    memset(out, 0, sizeof *out);
    if (!s->running && !s->finished) return SIMON_OK;
    score = s->done_score;
    out->score_cp = score;
    if (score >= MATE_BOUND) out->mate_in = (int16_t)((MATE - score + 1) / 2);
    if (score <= -MATE_BOUND) out->mate_in = (int16_t)-((MATE + score + 1) / 2);
    out->depth = s->depth_done;
    out->seldepth = s->seldepth;
    out->nodes = s->nodes;
    out->micros = simon_now ? s->elapsed : 0;
    out->from_book = s->from_book;
    out->resign = s->finished && s->setting[SET_RESIGN] && s->hopeless[s->side] >= 3;
    /* Late in the game an even position is enough, before it must be worse. */
    out->accept_draw = s->finished && !s->from_book
        && (s->setting[SET_DRAWS] == 2
            || (s->setting[SET_DRAWS] == 1 && s->depth_done
                && score <= (s->fullmove > 40 ? 10 : -30)));

    /* Follow the line to know which of its moves are promotions.  A move found
     * after the last finished depth has no line yet. */
    simon_show_game(s);
    if (s->running >= RUN_PONDER) {
        /* the line begins after the guessed move */
        if (s->running == RUN_PONDER) simon_step_on(s, s->guess);
    }
    if (s->done_pv_length && s->done_pv[0] == s->root_best) {
        while (n < s->done_pv_length) {
            move_t m = s->done_pv[n];
            if (!simon_is_legal(s, m)) break;
            simon_write_move(&out->pv[n++], m, simon_promotes(s, m));
            simon_step_on(s, m);
        }
    } else {
        simon_write_move(&out->pv[n++], s->root_best, simon_promotes(s, s->root_best));
    }
    out->pv_length = (uint8_t)n;
    simon_show_search(s);
    return SIMON_OK;
}

/* ---- Memory and start -------------------------------------------------------------------- */

size_t simon_arena_min(void) { return sizeof(state_t) + TABLE_MIN + 7; }

size_t simon_arena_used(void) { return engine ? engine->arena_used : 0; }

int op_engine_init(void *arena, size_t arena_bytes)
{
    size_t skew = (size_t)(-(uintptr_t)arena & 7);
    state_t *s;

    engine = NULL;
    if (!arena || arena_bytes < simon_arena_min()) return SIMON_E_ARENA;
    s = (state_t *)((uint8_t *)arena + skew);
    memset(s, 0, sizeof *s);
    s->table = (slot_t *)(s + 1);
    s->table_pairs = (uint32_t)((arena_bytes - skew - sizeof *s) / (2 * sizeof(slot_t)));
    s->arena_used = (uint32_t)(skew + sizeof *s + s->table_pairs * 2 * sizeof(slot_t));
    simon_build_tables(s);
    for (int i = 0; i < SETTINGS; i++) s->setting[i] = settings[i].preset;
    engine = s;
    op_engine_new_game();
    return SIMON_OK;
}

state_t *simon_engine(void) { return engine; }

const char *op_engine_name(void) { return SIMON_NAME; }

#ifdef SIMON_TUNE
#include "simon_tune.h"

/* Desktop only: the evaluation from outside, for the tuning tools. */
simon_weights_t *simon_tune_weights(void) { return engine ? &engine->weights : NULL; }

void simon_tune_refresh(void)
{
    if (!engine) return;
    simon_build_scores(engine);
    replay(engine, engine->game_length);
}

level_t *simon_tune_level(int level)
{
    return level >= 0 && level < LEVELS ? &simon_levels[level] : NULL;
}

int simon_tune_eval(void)
{
#if SIMON_NET
    if (engine) simon_net_refresh(engine);
#endif
    int score = engine ? simon_evaluate(engine, -INFINITE, INFINITE) : 0;
    return engine && engine->side ? -score : score;
}
#endif
