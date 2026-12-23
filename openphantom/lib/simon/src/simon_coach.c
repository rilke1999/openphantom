/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_coach.c - see simon_coach.h.  Uses the engine; the engine does not use
 * it, so a firmware can leave this file out.
 */
#include "simon_internal.h"
#include "simon_coach.h"

/* Appends to a text of limited length; `end` is the last byte, for the zero. */
static char *append(char *c, char *end, const char *text)
{
    while (*text && c < end) *c++ = *text++;
    *c = 0;
    return c;
}

/* ---- A position that was set up -------------------------------------------------- */

static int fault(simon_fault_t *out, int kind, int side, int sq)
{
    out->kind = (uint8_t)kind;
    out->side = (uint8_t)side;
    if (sq >= 0) simon_write_square(out->square, sq);
    return 1;
}

/* Pieces beyond the first set can only be promoted pawns.  The two bishops of
 * the first set stand on squares of different colours. */
static int promoted(const uint8_t *number, const uint8_t *bishops)
{
    int n = 0;

    for (int type = KNIGHT; type <= QUEEN; type++)
        if (type != BISHOP && number[type] > (type == QUEEN ? 1 : 2))
            n += number[type] - (type == QUEEN ? 1 : 2);
    for (int i = 0; i < 2; i++)
        if (bishops[i] > 1) n += bishops[i] - 1;
    return n;
}

int simon_check_fen(const char *fen, simon_fault_t *out)
{
    static const char letters[] = "pnbrqk";
    state_t *s = simon_engine();
    uint8_t number[2][7] = { { 0 } }, bishops[2][2] = { { 0 } };
    int king[2] = { -1, -1 }, second[2] = { -1, -1 }, stray[2] = { -1, -1 };
    int file = 0, rank = 7, files, ranks, error, read;
    const char *c = fen;

    if (!s) return SIMON_E_STATE;
    if (!fen || !out) return SIMON_E_ARGUMENT;
    memset(out, 0, sizeof *out);
    while (*c == ' ') c++;
    for (; *c && *c != ' '; c++) {
        int side = *c >= 'a', type = 0, sq = SQ(file, rank);
        if (*c == '/') {
            if (file != 8 || rank-- == 0) return fault(out, SIMON_FAULT_TEXT, 0, -1);
            file = 0;
            continue;
        }
        if (*c >= '1' && *c <= '8') {
            file += *c - '0';
            if (file > 8) return fault(out, SIMON_FAULT_TEXT, 0, -1);
            continue;
        }
        while (letters[type] && letters[type] != (*c | 32)) type++;
        if (!letters[type++] || file > 7) return fault(out, SIMON_FAULT_TEXT, 0, -1);
        number[side][type]++;
        if (type == PAWN && (rank == 0 || rank == 7) && stray[side] < 0) stray[side] = sq;
        if (type == BISHOP) bishops[side][(file + rank) & 1]++;
        if (type == KING) {
            if (king[side] < 0) king[side] = sq;
            else                second[side] = sq;
        }
        file++;
    }
    if (file != 8 || rank != 0) return fault(out, SIMON_FAULT_TEXT, 0, -1);

    for (int side = 0; side < 2; side++) {
        if (king[side] < 0)     return fault(out, SIMON_FAULT_NO_KING, side, -1);
        if (second[side] >= 0)  return fault(out, SIMON_FAULT_KINGS, side, second[side]);
        if (stray[side] >= 0)   return fault(out, SIMON_FAULT_PAWN_ROW, side, stray[side]);
        if (number[side][PAWN] > 8) return fault(out, SIMON_FAULT_PAWNS, side, -1);
        if (promoted(number[side], bishops[side]) > 8 - number[side][PAWN])
            return fault(out, SIMON_FAULT_PIECES, side, -1);
    }
    files = FILE_OF(king[0]) - FILE_OF(king[1]);
    ranks = RANK_OF(king[0]) - RANK_OF(king[1]);
    if (files * files <= 1 && ranks * ranks <= 1)
        return fault(out, SIMON_FAULT_KINGS_TOUCH, 0, king[0]);

    /* The rest is for the reader of the engine.  It puts the pieces up only
     * after all of the text has made sense. */
    simon_show_game(s);
    s->count[0] = 0;
    error = simon_read_fen(s, fen);
    read = s->count[0];
    files = s->side;
    simon_show_search(s);
    if (!error) return 0;
    if (!read) return fault(out, SIMON_FAULT_TEXT, 0, -1);
    return fault(out, SIMON_FAULT_CHECK, files ^ 1, king[files ^ 1]);
}

const char *simon_fault_text(int kind)
{
    static const char *const text[SIMON_FAULTS] = {
        "The position is possible.",
        "This is not a position.",
        "A king is missing.",
        "There are two kings of one colour.",
        "A pawn stands on the first or last row.",
        "There are more than eight pawns of one colour.",
        "There are too many pieces of one colour.",
        "The kings stand next to each other.",
        "The side that has just moved is in check."
    };
    return kind >= 0 && kind < SIMON_FAULTS ? text[kind] : "";
}

/* ---- Why this move? ----------------------------------------------------------------- */

#define INDEX(sq)  (FILE_OF(sq) + 8 * RANK_OF(sq))

/* What the side to move can win by capturing, for each square, in pawns. */
static void gains(state_t *s, int8_t *gain)
{
    entry_t *list = s->pool + MOVE_POOL;
    int n;

    memset(gain, 0, 64);
    simon_look_at_king(s);
    n = simon_legal_list(s, list);
    for (int i = 0; i < n; i++) {
        move_t m = ENTRY_MOVE(list[i]);
        int g;
        if (!s->board[TO(m)]) continue;
        g = simon_exchange(s, m);
        if (g > gain[INDEX(TO(m))]) gain[INDEX(TO(m))] = (int8_t)g;
    }
}

/* The other side may move, as if this one had passed. */
static void pass(state_t *s)
{
    s->side ^= 1;
    s->ep = 0;
}

static int is_mate(state_t *s)
{
    simon_look_at_king(s);
    return DESK(s)->in_check && !simon_legal_list(s, s->pool + MOVE_POOL);
}

/* Can the side to move mate at once? */
static int can_mate_now(state_t *s)
{
    entry_t *list = s->pool + MOVE_POOL;
    frame_t f;
    int n;

    simon_look_at_king(s);
    n = simon_legal_list(s, list);
    for (int i = 0; i < n; i++) {
        int mate, check;
        f.in_check = DESK(s)->in_check;
        if (!simon_make(s, &f, ENTRY_MOVE(list[i]))) continue;
        check = simon_attacked(s, s->list[s->side][0], s->side ^ 1);
        mate = check && is_mate(s);
        simon_unmake(s, &f);
        if (mate) return 1;
        if (check) {                       /* the replies were listed there */
            simon_look_at_king(s);
            simon_legal_list(s, list);
        }
    }
    return 0;
}

typedef struct { simon_why_t *out; int n, max; } reasons_t;

static void reason(reasons_t *r, int kind, int moves, int piece, int sq)
{
    simon_why_t *w = r->out + r->n;

    if (r->n == r->max) return;
    memset(w, 0, sizeof *w);
    w->kind = (uint8_t)kind;
    w->moves = (uint8_t)moves;
    if (piece) w->piece = "??pnbrqk"[TYPE(piece) + 1];
    if (sq >= 0) simon_write_square(w->square, sq);
    r->n++;
}

/* The square whose piece is worth most among those marked, or -1. */
static int dearest(const uint8_t *board, const int8_t *mark)
{
    int best = -1;

    for (int i = 0; i < 64; i++) {
        int sq = SQ(i & 7, i >> 3);
        if (mark[i] > 0 && (best < 0 || TYPE(board[sq]) > TYPE(board[best]))) best = sq;
    }
    return best;
}

int simon_why(const op_move_t *move, simon_why_t *out, int max)
{
    state_t *s = simon_engine();
    reasons_t r = { out, 0, max };
    int8_t mine[64], lost[64], now[64];
    uint8_t before[128];
    int from, to, piece, victim, victim_sq, gain, sq, mate = 0, check, worst = 0, castles;
    move_t m;

    if (!s) return SIMON_E_STATE;
    if (!move || !out || max < 1) return SIMON_E_ARGUMENT;
    m = simon_read_move(move);
    if (s->finished && m && s->done_pv_length && s->done_score >= MATE_BOUND) mate = -1;

    simon_show_game(s);
    if (!simon_promotes(s, m)) m &= 0x3fff;
    if (!simon_is_legal(s, m)) {
        simon_show_search(s);
        return SIMON_E_MOVE;
    }
    if (mate) mate = m == s->root_best && m == s->done_pv[0]
                   ? (MATE - s->done_score + 1) / 2 : 0;

    /* Before the move: what could be won, and what is about to be lost. */
    memcpy(before, s->board, sizeof before);
    from = FROM(m);
    to = TO(m);
    piece = s->board[from];
    victim = s->board[to];
    victim_sq = to;
    castles = TYPE(piece) == KING && (to - from == 2 || from - to == 2);
    gain = castles ? 0 : simon_exchange(s, m);
    if (TYPE(piece) == PAWN && to == s->ep && to) {
        victim = piece ^ 1;                /* en passant: it stands behind */
        victim_sq = to - FORWARD(COLOUR(piece));
        gain++;
    }
    gains(s, mine);
    if (DESK(s)->in_check) {
        memset(lost, 0, sizeof lost);
    } else {
        pass(s);
        gains(s, lost);
        pass(s);
        simon_look_at_king(s);
    }

    simon_step_on(s, m);
    check = DESK(s)->in_check;
    if (is_mate(s)) mate = 1;
    gains(s, now);
    for (int i = 0; i < 64; i++) if (now[i] > worst) worst = now[i];

    if (mate) reason(&r, SIMON_WHY_MATE, mate, 0, -1);
    if (mate != 1) {
        if (victim && gain > 0) reason(&r, SIMON_WHY_WINS, 0, victim, victim_sq);
        if (TYPE(piece) != TYPE(s->board[to]))
            reason(&r, SIMON_WHY_PROMOTES, 0, 0, to);

        /* What stood under attack and no longer does. */
        for (int i = 0; i < 64; i++) {
            int stands = SQ(i & 7, i >> 3) == from ? INDEX(to) : i;
            if (now[stands] > 0 || worst >= lost[i]) lost[i] = 0;
        }
        sq = dearest(before, lost);

        /* What could be won next, and could not before. */
        if (!check && gain >= 0) {
            pass(s);
            if (!mate && can_mate_now(s)) reason(&r, SIMON_WHY_THREATENS_MATE, 0, 0, -1);
            if (sq >= 0) reason(&r, SIMON_WHY_SAVES, 0, before[sq], sq);
            gains(s, now);
            for (int i = 0; i < 64; i++) if (now[i] <= mine[i]) now[i] = 0;
            sq = dearest(s->board, now);
            if (sq >= 0) reason(&r, SIMON_WHY_THREATENS, 0, s->board[sq], sq);
        } else if (sq >= 0) {
            reason(&r, SIMON_WHY_SAVES, 0, before[sq], sq);
        }
        if (victim && gain == 0) reason(&r, SIMON_WHY_EXCHANGES, 0, victim, victim_sq);
        if (check) reason(&r, SIMON_WHY_CHECK, 0, 0, -1);
        if (castles) reason(&r, SIMON_WHY_CASTLES, 0, 0, -1);
    }
    simon_show_search(s);
    return r.n;
}

int simon_why_text(const simon_why_t *why, char *buffer, size_t bytes)
{
    static const char *const text[SIMON_WHYS] = {
        "", "mate", "wins", "promotes", "threatens mate", "saves", "threatens",
        "exchanges", "gives check", "castles" };
    static const char *const names[] = {
        "pawn", "knight", "bishop", "rook", "queen", "piece" };
    char *c = buffer, *end = buffer + bytes - 1;
    int piece = 0;

    if (!why || !buffer || !bytes || why->kind >= SIMON_WHYS) return SIMON_E_ARGUMENT;
    c = append(c, end, text[why->kind]);
    if (why->kind == SIMON_WHY_MATE && why->moves > 1) {
        char number[4] = { (char)('0' + why->moves / 10), (char)('0' + why->moves % 10), 0, 0 };
        c = append(c, end, " in ");
        c = append(c, end, number + (why->moves < 10));
    }
    if (why->piece) {
        while (piece < 5 && "pnbrq"[piece] != why->piece) piece++;
        c = append(c, end, " the ");
        c = append(c, end, names[piece]);
        if (why->square[0]) {
            c = append(c, end, " on ");
            append(c, end, why->square);
        }
    }
    return SIMON_OK;
}

/* ---- Was the last move good? ------------------------------------------------------------- */

enum { JUDGE_IDLE, JUDGE_BEFORE, JUDGE_AFTER };

/* From -1000 to 1000, what a value means for the game: the step from 0 to 1 pawn
 * counts for much more than that from 5 to 6, and beyond 10 nothing changes. */
static int prospects(int32_t cp)
{
    if (cp > 1000) cp = 1000;
    if (cp < -1000) cp = -1000;
    return (int)(1000 * cp / ((cp < 0 ? -cp : cp) + 400));
}

/* Leaves the game as it was found, except for the hash table. */
static void end_judging(simon_judge_t *j)
{
    state_t *s = simon_engine();

    memcpy(s->hopeless, j->hopeless, sizeof s->hopeless);
    memcpy(s->hopeless_at, j->hopeless_at, sizeof s->hopeless_at);
    j->phase = JUDGE_IDLE;
}

static int pronounce(simon_judge_t *j)
{
    int cost = prospects(j->better_cp) - prospects(j->played_cp);

    j->verdict = simon_read_move(&j->better) == simon_read_move(&j->played) ? SIMON_MOVE_BEST
               : cost < 60  ? SIMON_MOVE_GOOD
               : cost < 150 ? SIMON_MOVE_INACCURACY
               : cost < 300 ? SIMON_MOVE_MISTAKE : SIMON_MOVE_BLUNDER;
    end_judging(j);
    return 1;
}

/* The book knows moves, not values, so it stays closed. */
static int begin_without_book(const simon_limits_t *limits)
{
    int32_t *book = &simon_engine()->setting[SET_BOOK], kept = *book;
    int result;

    *book = 0;
    result = simon_begin(limits);
    *book = kept;
    return result;
}

int simon_judge_start(simon_judge_t *j, const simon_limits_t *limits)
{
    state_t *s = simon_engine();
    move_t m;
    int result;

    if (!s) return SIMON_E_STATE;
    if (!j) return SIMON_E_ARGUMENT;
    memset(j, 0, sizeof *j);
    if (s->running == RUN_SEARCH) return SIMON_E_BUSY;
    if (!s->game_length) return SIMON_E_MOVE;
    if (limits) j->limits = *limits;
    else        j->limits.base.max_millis = 1000;
    j->limits.base.skill = 20;
    memcpy(j->hopeless, s->hopeless, sizeof j->hopeless);
    memcpy(j->hopeless_at, s->hopeless_at, sizeof j->hopeless_at);

    m = s->game[s->game_length - 1];
    result = simon_undo_move();
    if (result < 0) return result;
    simon_write_move(&j->played, m, simon_promotes(s, m));
    begin_without_book(&j->limits);              /* there is a move: it was played */
    j->phase = JUDGE_BEFORE;
    return SIMON_OK;
}

int simon_judge_cancel(simon_judge_t *j)
{
    state_t *s = simon_engine();
    op_move_t ignored;

    if (!s) return SIMON_E_STATE;
    if (!j) return SIMON_E_ARGUMENT;
    if (j->phase == JUDGE_IDLE) return SIMON_OK;
    simon_abort(&ignored);
    if (j->phase == JUDGE_BEFORE) simon_make_move(&j->played);
    end_judging(j);
    return SIMON_OK;
}

/* The move before: what was best?  The move after: what does the other side make
 * of it, one half-move less deep, so that both values look equally far. */
int simon_judge_step(simon_judge_t *j, uint32_t budget_micros)
{
    state_t *s = simon_engine();
    op_move_t reply;
    int result, depth;

    if (!s) return SIMON_E_STATE;
    if (!j || j->phase == JUDGE_IDLE) return SIMON_E_ARGUMENT;
    result = op_engine_step(budget_micros, j->phase == JUDGE_BEFORE ? &j->better : &reply);
    if (result == 0) return 0;
    if (result > 0 && !s->depth_done) result = SIMON_E_ARGUMENT;  /* limits too small */
    if (result < 0) {
        simon_judge_cancel(j);
        return result;
    }
    if (j->phase == JUDGE_AFTER) {
        j->played_cp = -s->done_score;
        return pronounce(j);
    }

    j->better_cp = j->played_cp = s->done_score;
    depth = s->depth_done;
    simon_make_move(&j->played);
    if (simon_read_move(&j->better) == simon_read_move(&j->played)) return pronounce(j);
    result = simon_state();
    if (result != SIMON_ONGOING) {
        j->played_cp = result == SIMON_CHECKMATE ? MATE - 1 : 0;
        return pronounce(j);
    }
    j->limits.base.max_depth = (uint16_t)(depth > 1 ? depth - 1 : 1);
    begin_without_book(&j->limits);
    j->phase = JUDGE_AFTER;
    return 0;
}

const char *simon_verdict_text(int verdict)
{
    static const char *const text[] =
        { "best move", "good move", "inaccuracy", "mistake", "blunder" };
    return verdict >= 0 && verdict <= SIMON_MOVE_BLUNDER ? text[verdict] : "";
}
