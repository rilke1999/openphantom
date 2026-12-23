/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_pgn.c - see simon_pgn.h.
 *
 * Writing plays the game through once more on the engine's board, between
 * simon_show_game and simon_show_search, which put everything back.  Nothing is
 * stored for it but the moves the engine keeps anyway.
 */
#include "simon_internal.h"
#include "simon_pgn.h"

#define UNKNOWN 65535u

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

/* ---- Short notation ------------------------------------------------------------ */

static const char LETTERS[] = "??NBRQK";

/* Moves are generated where the questions of simon_api.c do it, behind the lists
 * of the search. */
static entry_t *list_of(state_t *s) { return s->pool + MOVE_POOL; }

static int is_castling(const state_t *s, move_t m)
{
    int way = TO(m) - FROM(m);

    return TYPE(s->board[FROM(m)]) == KING && (way == 2 || way == -2);
}

/* Writes the legal move m and makes it on the board shown. */
static void write_and_step(state_t *s, move_t m, char *c)
{
    int from = FROM(m), to = TO(m), piece = s->board[from];
    int takes = s->board[to] || (TYPE(piece) == PAWN && FILE_OF(from) != FILE_OF(to));

    if (is_castling(s, m)) {
        const char *text = to > from ? "O-O" : "O-O-O";
        while (*text) *c++ = *text++;
    } else {
        if (TYPE(piece) == PAWN) {
            if (takes) *c++ = (char)('a' + FILE_OF(from));
        } else {
            int others = 0, on_file = 0, on_rank = 0;
            /* Only another piece of the kind can make it ambiguous. */
            if (TYPE(piece) != KING && s->number[piece] > 1) {
                const entry_t *list = list_of(s);
                int n = simon_legal_list(s, list_of(s));
                for (int i = 0; i < n; i++) {
                    int other = FROM(ENTRY_MOVE(list[i]));
                    if (other == from || TO(ENTRY_MOVE(list[i])) != to
                        || s->board[other] != piece) continue;
                    others = 1;
                    on_file |= FILE_OF(other) == FILE_OF(from);
                    on_rank |= RANK_OF(other) == RANK_OF(from);
                }
            }
            *c++ = LETTERS[TYPE(piece)];
            if (others && (!on_file || on_rank)) *c++ = (char)('a' + FILE_OF(from));
            if (on_file) *c++ = (char)('1' + RANK_OF(from));
        }
        if (takes) *c++ = 'x';
        simon_write_square(c, to);
        c += 2;
        if (simon_promotes(s, m)) {
            *c++ = '=';
            *c++ = LETTERS[PROMO_TYPE(m)];
        }
    }
    simon_step_on(s, m);
    if (DESK(s)->in_check) *c++ = simon_legal_list(s, list_of(s)) ? '+' : '#';
    *c = 0;
}

int simon_move_text(const op_move_t *move, char *buffer, size_t bytes)
{
    state_t *s = simon_engine();
    int result = SIMON_E_MOVE;
    move_t m;

    if (!s) return SIMON_E_STATE;
    if (!move || !buffer || bytes < SIMON_MOVE_TEXT_MAX) return SIMON_E_ARGUMENT;
    m = simon_read_move(move);
    simon_show_game(s);
    if (!simon_promotes(s, m)) m &= 0x3fff;
    if (simon_is_legal(s, m)) {
        write_and_step(s, m, buffer);
        result = SIMON_OK;
    }
    simon_show_search(s);
    return result;
}

/* What a text says about a move; -1 = nothing. */
typedef struct { int type, file, rank, to, promotion, castling; } wanted_t;

/* 0 if it is not the text of a move. */
static int understand(const char *c, wanted_t *w)
{
    int file = -1, rank = -1;

    w->type = PAWN;
    w->file = w->rank = w->to = w->promotion = -1;
    w->castling = 0;
    if (*c == 'O' || *c == '0' || *c == 'o') {
        const char o = *c;
        for (w->castling = 1; c[1] == '-' && c[2] == o; c += 2) w->castling++;
        c++;
        if (w->castling < 2 || w->castling > 3) return 0;
    } else {
        for (int type = KNIGHT; type <= KING; type++)
            if (*c == LETTERS[type]) { w->type = type; c++; break; }
        /* The last square named is the target; what comes before it says from
         * where. */
        for (;; c++) {
            if (*c >= 'a' && *c <= 'h') {
                if (file >= 0 || rank >= 0) {
                    if (w->file >= 0 || w->rank >= 0) return 0;
                    w->file = file;
                    w->rank = rank;
                    rank = -1;
                }
                file = *c - 'a';
            } else if (*c >= '1' && *c <= '8') {
                if (rank >= 0) return 0;
                rank = *c - '1';
            } else if (*c != 'x' && *c != ':' && *c != '-') {
                break;
            }
        }
        if (file < 0 || rank < 0) return 0;
        w->to = SQ(file, rank);
        if (*c == '=' || *c == '(' || *c == '/') c++;
        for (int type = KNIGHT; type <= QUEEN; type++)
            if (*c == LETTERS[type] || *c == LETTERS[type] + 'a' - 'A') {
                w->promotion = type;
                c++;
                break;
            }
        if (*c == ')') c++;
    }
    while (*c == '+' || *c == '#' || *c == '!' || *c == '?') c++;
    return !*c;
}

static int fits(const state_t *s, move_t m, const wanted_t *w)
{
    int from = FROM(m);

    if (w->castling) return is_castling(s, m) && (TO(m) > from) == (w->castling == 2);
    return TYPE(s->board[from]) == w->type && TO(m) == w->to
        && (w->file < 0 || FILE_OF(from) == w->file)
        && (w->rank < 0 || RANK_OF(from) == w->rank)
        && (simon_promotes(s, m) ? PROMO_TYPE(m) == (w->promotion < 0 ? QUEEN : w->promotion)
                                 : w->promotion < 0);
}

int simon_move_from_text(const char *text, op_move_t *move)
{
    state_t *s = simon_engine();
    const entry_t *list;
    wanted_t wanted;
    move_t found = 0;
    int n, fitting = 0;

    if (!s) return SIMON_E_STATE;
    if (!text || !move) return SIMON_E_ARGUMENT;
    if (!understand(text, &wanted)) return SIMON_E_MOVE;
    simon_show_game(s);
    list = list_of(s);
    n = simon_legal_list(s, list_of(s));
    for (int i = 0; i < n; i++)
        if (fits(s, ENTRY_MOVE(list[i]), &wanted)) {
            found = ENTRY_MOVE(list[i]);
            fitting++;
        }
    if (fitting == 1) simon_write_move(move, found, simon_promotes(s, found));
    simon_show_search(s);
    return fitting == 1 ? SIMON_OK : SIMON_E_MOVE;
}

/* ---- Clock times ------------------------------------------------------------------ */

/* Half-moves by the count of the FEN, which goes on from any starting position. */
static unsigned number_of(const state_t *s) { return s->fullmove * 2u + s->side; }

void simon_pgn_times_clear(simon_pgn_times_t *times)
{
    for (unsigned i = 0; i < times->room; i++) times->left_s[i] = UNKNOWN;
}

static int note_seconds(simon_pgn_times_t *times, uint32_t seconds)
{
    state_t *s = simon_engine();
    unsigned number;

    if (!s) return SIMON_E_STATE;
    if (!times || !times->left_s || !times->room) return SIMON_E_ARGUMENT;
    simon_show_game(s);
    number = number_of(s);
    simon_show_search(s);
    times->left_s[number % times->room] = (uint16_t)(seconds < UNKNOWN ? seconds : UNKNOWN);
    return SIMON_OK;
}

int simon_pgn_time(simon_pgn_times_t *times, uint32_t left_ms)
{
    if (left_ms == SIMON_NO_LIMIT) return note_seconds(times, UNKNOWN);
    /* Rounded up, as on a display: 0 is only a flag that has fallen. */
    return note_seconds(times, left_ms / 1000 + (left_ms % 1000 != 0));
}

/* ---- Writing ------------------------------------------------------------------------- */

typedef struct {
    void (*put)(void *context, const char *text);
    void *context;
    unsigned column;
} out_t;

static void put(const out_t *o, const char *text) { o->put(o->context, text); }

/* Decimal, with `width` digits at least; returns the end. */
static char *decimal(char *c, uint32_t value, int width)
{
    char digits[10];
    int n = 0;

    do digits[n++] = (char)('0' + value % 10); while (value /= 10);
    while (n < width) digits[n++] = '0';
    while (n) *c++ = digits[--n];
    *c = 0;
    return c;
}

/* The next word of the moves, on a new line if it would go beyond column 79. */
static void put_word(out_t *o, const char *word)
{
    unsigned length = 0;

    while (word[length]) length++;
    if (o->column && o->column + 1 + length > 79) {
        put(o, "\n");
        o->column = 0;
    } else if (o->column) {
        put(o, " ");
        o->column++;
    }
    put(o, word);
    o->column += length;
}

static void put_tag(const out_t *o, const char *name, const char *value)
{
    char one[3] = { '\\', 0, 0 };

    put(o, "[");
    put(o, name);
    put(o, " \"");
    for (; *value; value++) {
        if ((unsigned char)*value < ' ') continue;         /* no line breaks */
        one[1] = *value;
        put(o, *value == '"' || *value == '\\' ? one : one + 1);
    }
    put(o, "\"]\n");
}

/* "40/7200:3600", "180+2", "1/30" for 30 s a move, "-" without a limit.  The
 * standard has no word for a delay and knows whole seconds only: "?". */
static void put_time_control(const out_t *o, const simon_time_control_t *t)
{
    char number[12];
    int sayable = t->kind == SIMON_TIME_INCREMENT || t->kind == SIMON_TIME_PER_MOVE;

    for (int i = 0; i < SIMON_PERIODS; i++)
        if (t->period[i].time_ms % 1000 || t->period[i].bonus_ms % 1000) sayable = 0;
    put(o, "[TimeControl \"");
    if (t->kind == SIMON_TIME_NONE) put(o, "-");
    else if (!sayable) put(o, "?");
    else for (int i = 0; i < SIMON_PERIODS && t->period[i].time_ms; i++) {
        const simon_period_t *p = &t->period[i];
        uint32_t moves = t->kind == SIMON_TIME_PER_MOVE ? 1 : p->moves;
        if (i) put(o, ":");
        if (moves) {
            decimal(number, moves, 1);
            put(o, number);
            put(o, "/");
        }
        decimal(number, p->time_ms / 1000, 1);
        put(o, number);
        if (p->bonus_ms) {
            put(o, "+");
            decimal(number, p->bonus_ms / 1000, 1);
            put(o, number);
        }
    }
    put(o, "\"]\n");
}

static void put_clock_time(out_t *o, unsigned seconds)
{
    static const char BEFORE[] = "{[%clk ";
    char text[sizeof BEFORE + 12], *c = text;

    for (const char *b = BEFORE; *b; b++) *c++ = *b;
    c = decimal(c, seconds / 3600, 1);
    *c++ = ':';
    c = decimal(c, seconds / 60 % 60, 2);
    *c++ = ':';
    c = decimal(c, seconds % 60, 2);
    *c++ = ']';
    *c++ = '}';
    *c = 0;
    put_word(o, text);
}

static int result_on_board(int state, int side)
{
    if (state == SIMON_ONGOING) return SIMON_RESULT_OPEN;
    if (state != SIMON_CHECKMATE) return SIMON_RESULT_DRAW;
    return side == WHITE ? SIMON_RESULT_BLACK : SIMON_RESULT_WHITE;
}

static const char *or_unknown(const char *text) { return text ? text : "?"; }

static int is_usual_start(const packed_t *p)
{
    static const uint8_t back[4] = {
        PIECE(ROOK, WHITE) | PIECE(KNIGHT, WHITE) << 4, PIECE(BISHOP, WHITE) | PIECE(QUEEN, WHITE) << 4,
        PIECE(KING, WHITE) | PIECE(BISHOP, WHITE) << 4, PIECE(KNIGHT, WHITE) | PIECE(ROOK, WHITE) << 4 };

    if (p->side != WHITE || p->castle != 15 || p->fifty || p->fullmove != 1) return 0;
    for (int i = 0; i < 32; i++) {
        int row = i >> 2, white = row == 0 ? back[i & 3] : row == 1 ? 0x11 * PIECE(PAWN, WHITE) : 0;
        int black = row == 7 ? back[i & 3] + 0x11 : row == 6 ? 0x11 * PIECE(PAWN, BLACK) : 0;
        if (p->half[i] != white + black) return 0;
    }
    return 1;
}

int simon_pgn_write(const simon_pgn_tags_t *tags,
                    void (*put_text)(void *context, const char *text), void *context)
{
    static const simon_pgn_tags_t nothing;
    static const char *const results[] = { "*", "1-0", "0-1", "1/2-1/2", "*" };
    state_t *s = simon_engine();
    const simon_pgn_times_t *times;
    out_t o = { put_text, context, 0 };
    const char *result;
    char text[90];
    unsigned last;
    int board, number_due = 1;

    if (!s) return SIMON_E_STATE;
    if (!tags) tags = &nothing;
    if (!put_text || tags->result > SIMON_RESULT_OPEN) return SIMON_E_ARGUMENT;
    times = tags->times && tags->times->left_s && tags->times->room ? tags->times : NULL;
    board = result_on_board(simon_state(), simon_side_to_move());
    result = results[tags->result == SIMON_RESULT_BOARD ? board : tags->result];

    put_tag(&o, "Event", or_unknown(tags->event));
    put_tag(&o, "Site", or_unknown(tags->site));
    put_tag(&o, "Date", tags->date ? tags->date : "????.??.??");
    put_tag(&o, "Round", or_unknown(tags->round));
    put_tag(&o, "White", or_unknown(tags->white));
    put_tag(&o, "Black", or_unknown(tags->black));
    put_tag(&o, "Result", result);

    simon_show_game(s);
    last = number_of(s);
    if (s->opening) put_tag(&o, "Opening", s->opening);
    if (tags->control) put_time_control(&o, tags->control);
    if (tags->termination) put_tag(&o, "Termination", tags->termination);
    simon_unpack(s, &s->start);
    if (!is_usual_start(&s->start)) {
        simon_write_fen(s, text, sizeof text);
        put_tag(&o, "SetUp", "1");
        put_tag(&o, "FEN", text);
    }
    put(&o, "\n");

    for (int i = 0; i < s->game_length; i++) {
        if (s->side == WHITE || number_due) {
            char *end = decimal(text, s->fullmove, 1);
            *end++ = '.';
            if (s->side == BLACK) { *end++ = '.'; *end++ = '.'; }
            *end = 0;
            put_word(&o, text);
        }
        write_and_step(s, s->game[i], text);
        put_word(&o, text);
        number_due = 0;
        if (times && last - number_of(s) < times->room) {
            unsigned seconds = times->left_s[number_of(s) % times->room];
            if (seconds != UNKNOWN) {
                put_clock_time(&o, seconds);
                number_due = 1;                /* after a comment Black needs it */
            }
        }
    }
    simon_show_search(s);
    put_word(&o, result);
    put(&o, "\n");
    return SIMON_OK;
}

/* ---- Reading --------------------------------------------------------------------------- */

enum { BETWEEN, WORD, COMMENT, REST_OF_LINE, TAG_NAME, TAG_BEFORE, TAG_VALUE,
       TAG_ESCAPE, TAG_AFTER, OVER, FAILED };

static const char CLOCK_MARK[] = "[%clk ";
#define IN_CLOCK (sizeof CLOCK_MARK - 1)

void simon_pgn_read_start(simon_pgn_reader_t *reader, simon_pgn_times_t *times,
                          simon_pgn_tag_fn tag, void *context)
{
    memset(reader, 0, sizeof *reader);
    reader->times = times;
    reader->tag = tag;
    reader->context = context;
    reader->result = SIMON_RESULT_OPEN;
    reader->line_start = 1;
}

/* The game before this one stays until there is something to put in its place. */
static void begin(simon_pgn_reader_t *r)
{
    if (r->begun) return;
    r->begun = 1;
    op_engine_new_game();
    if (r->times) simon_pgn_times_clear(r->times);
}

static void keep(simon_pgn_reader_t *r, char c)
{
    if (r->length < sizeof r->text - 1) {
        r->text[r->length++] = c;
        r->text[r->length] = 0;
    }
}

static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int is_blank(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

/* A word of the moves is complete.  1 = it was the result, <0 = error. */
static int read_word(simon_pgn_reader_t *r)
{
    static const char *const results[] = { "1-0", "0-1", "1/2-1/2", "*" };
    const char *c = r->text;
    op_move_t move;
    int error;

    r->state = BETWEEN;
    if (r->depth) return 0;                    /* of a variation */
    begin(r);
    for (int i = 0; i < 4; i++)
        if (same(c, results[i])) {
            r->result = (uint8_t)(SIMON_RESULT_WHITE + i);
            return 1;
        }
    while (is_digit(*c)) c++;
    if (!*c || *c == '$' || *c == '!' || *c == '?' || *c == '+' || *c == '=') return 0;
    if (same(r->text, "e") || same(r->text, "p")) return 0;      /* "e.p." */
    error = simon_move_from_text(r->text, &move);
    if (!error) error = simon_make_move(&move);
    if (!error) r->moves++;
    return error;
}

static int read_tag(simon_pgn_reader_t *r)
{
    if (r->tag) r->tag(r->context, r->name, r->text);
    return same(r->name, "FEN") ? op_engine_set_position_fen(r->text) : 0;
}

/* Looks for "[%clk 1:02:03]" in a comment. */
static void read_comment(simon_pgn_reader_t *r, char c)
{
    if (r->clock < IN_CLOCK) {
        if (c != CLOCK_MARK[r->clock]) r->clock = c == CLOCK_MARK[0];
        else if (++r->clock == IN_CLOCK) r->seconds = r->number = 0;
    } else if (is_digit(c)) {
        if (r->number < 100000) r->number = r->number * 10 + (uint32_t)(c - '0');
    } else if (c == ':') {
        r->seconds = (r->seconds + r->number) % 100000 * 60;
        r->number = 0;
    } else {
        /* the end, or parts of a second, which are left out */
        if (r->times && r->moves && !r->depth) note_seconds(r->times, r->seconds + r->number);
        r->clock = 0;
    }
}

/* One character.  1 = the game is complete, 2 = it was before this character. */
static int read_one(simon_pgn_reader_t *r, char c)
{
    int result = 0, line_start = r->line_start;

    r->line_start = c == '\n';
    switch (r->state) {
    case WORD:
        if (!is_blank(c) && c != '.' && c != '{' && c != '(' && c != ')' && c != ';'
            && c != '[' && c != '$') {
            keep(r, c);
            return 0;
        }
        result = read_word(r);
        if (result) return result < 0 ? result : 2;
        break;                                 /* and now c itself, below */
    case COMMENT:
        if (c == '}') r->state = BETWEEN;
        else read_comment(r, c);
        return 0;
    case REST_OF_LINE:
        if (c == '\n') r->state = BETWEEN;
        return 0;
    case TAG_NAME:
        if (c == '"') { r->state = TAG_VALUE; r->length = 0; r->text[0] = 0; return 0; }
        if (c == ']') { r->state = BETWEEN; return 0; }
        if (is_blank(c)) { if (r->length) r->state = TAG_BEFORE; return 0; }
        if (r->length < sizeof r->name - 1) {
            r->name[r->length++] = c;
            r->name[r->length] = 0;
        }
        return 0;
    case TAG_BEFORE:
        if (c == '"') { r->state = TAG_VALUE; r->length = 0; r->text[0] = 0; }
        else if (c == ']') r->state = BETWEEN;
        return 0;
    case TAG_VALUE:
        if (c == '\\') r->state = TAG_ESCAPE;
        else if (c == '"') { r->state = TAG_AFTER; return read_tag(r); }
        else keep(r, c);
        return 0;
    case TAG_ESCAPE:
        keep(r, c);
        r->state = TAG_VALUE;
        return 0;
    case TAG_AFTER:
        if (c == ']') r->state = BETWEEN;
        return 0;
    default:
        break;
    }

    /* between two words */
    if (c == '{') { r->state = COMMENT; r->clock = 0; }
    else if (c == ';' || (c == '%' && line_start)) r->state = REST_OF_LINE;
    else if (c == '(') { if (r->depth < 255) r->depth++; }
    else if (c == ')') { if (r->depth) r->depth--; }
    else if (c == '[' && !r->depth) {
        if (r->moves) return 2;                /* the next game, this one has no result */
        begin(r);
        r->state = TAG_NAME;
        r->length = 0;
        r->name[0] = 0;
    } else if (!is_blank(c) && c != '.' && c != '[' && (unsigned char)c < 0x80) {
        r->state = WORD;
        r->length = 0;
        keep(r, c);
    }
    return 0;
}

int simon_pgn_read(simon_pgn_reader_t *reader, const char *text, size_t length)
{
    int result = 0;

    if (!simon_engine()) return SIMON_E_STATE;
    if (!text && length) return SIMON_E_ARGUMENT;
    reader->used = 0;
    if (reader->state >= OVER) return SIMON_E_STATE;
    if (!length) {
        if (reader->state == WORD) result = read_word(reader);
        if (!result && reader->begun) result = 1;
    }
    for (size_t i = 0; i < length && !result; i++) {
        result = read_one(reader, text[i]);
        if (result == 1 || result == 0) reader->used = i + 1;
    }
    if (result > 0) { reader->state = OVER; return 1; }
    if (result < 0) reader->state = FAILED;
    return result;
}
