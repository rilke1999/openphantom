/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_board.c - tables, positions in and out.  Nothing here is time-critical.
 */
#include "simon_internal.h"

/* ---- Tables --------------------------------------------------------------- */

static uint32_t next_key(uint32_t *x)
{
    *x += 0x9e3779b9u;
    return simon_scramble(*x);
}

static void build_reach(state_t *s)
{
    static const int8_t knight[8] = { 14, 18, 31, 33, -14, -18, -31, -33 };
    static const int8_t line[8]   = { 1, 16, -1, -16, 15, 17, -15, -17 };

    memset(s->reach, 0, sizeof s->reach);
    memset(s->step, 0, sizeof s->step);
    for (int i = 0; i < 8; i++) {
        s->reach[0x77 + knight[i]] |= R_KNIGHT;
        for (int n = 1; n < 8; n++) {
            s->reach[0x77 + n * line[i]] |= i < 4 ? R_STRAIGHT : R_DIAGONAL;
            s->step[0x77 + n * line[i]] = line[i];
        }
        s->reach[0x77 + line[i]] |= R_KING;
    }
    for (int d = 0; d < 240; d++) {               /* d - 0x77 = king - square */
        for (int i = 0; i < 8; i++) {
            int rest = d - knight[i];
            if (rest >= 0 && rest < 240 && (s->reach[rest] & R_KING))
                s->reach[d] |= R_KNIGHT_NEAR;
        }
        static const int8_t lines[8] = { 17, 15, -15, -17, 16, 1, -1, -16 };
        for (int i = 0; i < 8; i++)
            for (int n = 1; n < 8; n++) {
                int rest = d - n * lines[i];
                if (rest >= 0 && rest < 240 && (s->reach[rest] & R_KING))
                    s->toward[d] |= (uint8_t)(1 << i);
            }
    }
    s->reach[0x77 + 15] |= R_PAWN_W;
    s->reach[0x77 + 17] |= R_PAWN_W;
    s->reach[0x77 - 15] |= R_PAWN_B;
    s->reach[0x77 - 17] |= R_PAWN_B;
}

static int32_t packed(const simon_pair_t pair)
{
    return PACK(pair[0], pair[1]);
}

void simon_build_scores(state_t *s)
{
    const simon_weights_t *w = &s->weights;
    terms_t *t = &s->terms;

    for (int i = 0; i < 4; i++) {
        t->mobility[i] = packed(w->mobility[i]);
        t->king_ring[i] = packed(w->king_ring[i]);
    }
    for (int i = 0; i < 8; i++) t->pawn_passed[i] = packed(w->pawn_passed[i]);
    t->bishop_pair = packed(w->bishop_pair);
    t->rook_open = packed(w->rook_open);
    t->rook_half_open = packed(w->rook_half_open);
    t->pawn_isolated = packed(w->pawn_isolated);
    t->pawn_doubled = packed(w->pawn_doubled);
    t->pawn_connected = packed(w->pawn_connected);
    t->passed_blocked = packed(w->passed_blocked);
    t->shelter_missing = packed(w->shelter_missing);
    t->shelter_far = packed(w->shelter_far);
    t->tempo = packed(w->tempo);
    t->pawn_backward = packed(w->pawn_backward);
    for (int i = 0; i < 2; i++) {
        t->outpost[i] = packed(w->outpost[i]);
        t->pawn_attacks[i] = packed(w->pawn_attacks[i]);
    }
    t->king_danger = packed(w->king_danger);
    t->passed_foe_king = packed(w->passed_foe_king);
    t->passed_own_king = packed(w->passed_own_king);
    t->passed_free = packed(w->passed_free);
    t->shelter_open = packed(w->shelter_open);
    t->pawn_storm = packed(w->pawn_storm);
    t->attacks_major[0] = packed(w->attacks_major[0]);
    t->attacks_major[1] = packed(w->attacks_major[1]);
    /* An entry of zeros is right, not only empty: no pawns, no value. */
    memset(s->pawn_cache, 0, sizeof s->pawn_cache);

    for (int type = PAWN; type <= KING; type++)
        for (int i = 0; i < 64; i++) {
            int sq = SQ(i & 7, i >> 3);
            int mg = w->material[type - 1][0] + w->square[type - 1][0][i];
            int eg = w->material[type - 1][1] + w->square[type - 1][1][i];
            CELL_SCORE(CELL(s, PIECE(type, WHITE), sq))        = PACK(mg, eg);
            CELL_SCORE(CELL(s, PIECE(type, BLACK), sq ^ 0x70)) = PACK(-mg, -eg);
        }
}

void simon_build_tables(state_t *s)
{
    uint32_t seed = 0x51303031u;

    build_reach(s);
    memset(s->castle_keep, 15, sizeof s->castle_keep);
    s->castle_keep[SQ(4, 0)] = 15 & ~3;
    s->castle_keep[SQ(7, 0)] = 15 & ~1;
    s->castle_keep[SQ(0, 0)] = 15 & ~2;
    s->castle_keep[SQ(4, 7)] = 15 & ~12;
    s->castle_keep[SQ(7, 7)] = 15 & ~4;
    s->castle_keep[SQ(0, 7)] = 15 & ~8;

    for (int piece = 2; piece < PIECES; piece++)
        for (int i = 0; i < 64; i++) {
            cell_t *c = CELL(s, piece, SQ(i & 7, i >> 3));
            CELL_KEY_LO(c) = next_key(&seed);
            CELL_KEY_HI(c) = next_key(&seed);
            CELL_HISTORY(c) = 0;
        }
    for (int i = 0; i < 32; i++)
        s->castle_key[i >> 1][i & 1] = i < 2 ? 0 : next_key(&seed);
    for (int i = 0; i < 16; i++)
        s->ep_key[i >> 1][i & 1] = next_key(&seed);
    s->side_key[0] = next_key(&seed);
    s->side_key[1] = next_key(&seed);

    s->weights = simon_weights_default;
    simon_build_scores(s);
}

/* ---- Packed positions ------------------------------------------------------ */

void simon_pack(const state_t *s, packed_t *p)
{
    for (int i = 0; i < 64; i += 2)
        p->half[i >> 1] = (uint8_t)(s->board[SQ(i & 7, i >> 3)]
                                  | s->board[SQ((i + 1) & 7, i >> 3)] << 4);
    p->side = s->side;
    p->castle = s->castle;
    p->ep = s->ep;
    p->fifty = s->fifty;
    p->fullmove = s->fullmove;
}

static void put(state_t *s, int sq, int piece)
{
    const cell_t *c = CELL(s, piece, sq);
    int side = COLOUR(piece);
    int slot = s->count[side]++;

    if (TYPE(piece) == KING && slot != 0) {      /* the king has slot 0 */
        int moved = s->list[side][0];
        s->list[side][slot] = (uint8_t)moved;
        SLOT(s, moved) = (uint8_t)(EDGE + slot);
        slot = 0;
    }
    s->list[side][slot] = (uint8_t)sq;
    s->board[sq] = (uint8_t)piece;
    SLOT(s, sq) = (uint8_t)(EDGE + slot);
    s->number[piece]++;
    s->phase = (uint8_t)(s->phase + (0x042110 >> (TYPE(piece) - 1) * 4 & 15));
    if (TYPE(piece) == PAWN)
        s->pawns[side][FILE_OF(sq) + 1] |= (uint8_t)(1 << RANK_OF(sq));
    s->psq += CELL_SCORE(c);
    s->key_lo ^= CELL_KEY_LO(c);
    s->key_hi ^= CELL_KEY_HI(c);
}

/* An en passant square counts only if a pawn stands ready to capture there;
 * otherwise equal positions would have different keys. */
static int ep_usable(const state_t *s, int ep)
{
    int them = s->side ^ 1;
    int pawn_sq = ep + FORWARD(them);
    int mine = PIECE(PAWN, s->side);

    if (ep == 0 || OFF_BOARD(ep) || OWN_RANK(ep, them) != 2) return 0;
    if (s->board[ep] || s->board[ep - FORWARD(them)]) return 0;
    if (s->board[pawn_sq] != PIECE(PAWN, them)) return 0;
    return (!OFF_BOARD(pawn_sq - 1) && s->board[pawn_sq - 1] == mine)
        || (!OFF_BOARD(pawn_sq + 1) && s->board[pawn_sq + 1] == mine);
}

void simon_unpack(state_t *s, const packed_t *p)
{
    static const uint8_t corner[4][3] = {        /* right: king, rook, colour */
        { SQ(4, 0), SQ(7, 0), WHITE }, { SQ(4, 0), SQ(0, 0), WHITE },
        { SQ(4, 7), SQ(7, 7), BLACK }, { SQ(4, 7), SQ(0, 7), BLACK } };

    memset(s->rim_below, EDGE, sizeof s->rim_below);
    memset(s->board, EDGE, sizeof s->board);
    memset(s->rim_above, EDGE, sizeof s->rim_above);
    for (int rank = 0; rank < 8; rank++) memset(s->board + SQ(0, rank), 0, 8);
    memset(s->list, 0, sizeof s->list);
    memset(s->count, 0, sizeof s->count);
    memset(s->number, 0, sizeof s->number);
    memset(s->pawns, 0, sizeof s->pawns);
    s->phase = 0;
    s->psq = 0;
    s->key_lo = s->key_hi = 0;
    for (int i = 0; i < 64; i++) {
        int piece = p->half[i >> 1] >> (i & 1) * 4 & 15;
        if (piece) put(s, SQ(i & 7, i >> 3), piece);
    }
    s->side = p->side;
    s->castle = 0;
    for (int i = 0; i < 4; i++)
        if ((p->castle >> i & 1)
            && s->board[corner[i][0]] == PIECE(KING, corner[i][2])
            && s->board[corner[i][1]] == PIECE(ROOK, corner[i][2]))
            s->castle |= (uint8_t)(1 << i);
    s->ep = ep_usable(s, p->ep) ? p->ep : 0;
    s->fifty = p->fifty;
    s->fullmove = p->fullmove;

    if (s->side) { s->key_lo ^= s->side_key[0]; s->key_hi ^= s->side_key[1]; }
    s->key_lo ^= s->castle_key[s->castle][0];
    s->key_hi ^= s->castle_key[s->castle][1];
    if (s->ep) {
        s->key_lo ^= s->ep_key[FILE_OF(s->ep)][0];
        s->key_hi ^= s->ep_key[FILE_OF(s->ep)][1];
    }
}

/* ---- FEN --------------------------------------------------------------------- */

static const char letters[] = "??PpNnBbRrQqKk";

static const char *read_number(const char *c, unsigned limit, unsigned *out)
{
    unsigned n = 0;

    while (*c == ' ') c++;
    if (*c < '0' || *c > '9') return c;            /* absent: keep the preset */
    while (*c >= '0' && *c <= '9') {
        n = n * 10 + (unsigned)(*c++ - '0');
        if (n > limit) n = limit;
    }
    *out = n;
    return c;
}

/* The counters may be missing.  Castling rights without king and rook in
 * place, and an en passant square nobody can use, are dropped, not refused. */
static int parse_fen(const char *c, packed_t *p)
{
    int file = 0, rank = 7, kings[2] = { 0, 0 }, men[2] = { 0, 0 };
    unsigned fifty = 0, fullmove = 1;

    memset(p, 0, sizeof *p);
    while (*c == ' ') c++;
    for (; *c && *c != ' '; c++) {
        if (*c == '/') {
            if (file != 8 || rank == 0) return SIMON_E_FEN;
            file = 0;
            rank--;
        } else if (*c >= '1' && *c <= '8') {
            file += *c - '0';
            if (file > 8) return SIMON_E_FEN;
        } else {
            int piece = 2;
            while (piece < PIECES && letters[piece] != *c) piece++;
            if (piece == PIECES || file > 7) return SIMON_E_FEN;
            if (TYPE(piece) == PAWN && (rank == 0 || rank == 7)) return SIMON_E_FEN;
            if (++men[COLOUR(piece)] > 16) return SIMON_E_FEN;
            if (TYPE(piece) == KING) kings[COLOUR(piece)]++;
            p->half[(rank * 8 + file) >> 1] |= (uint8_t)(piece << (file & 1) * 4);
            file++;
        }
    }
    if (rank != 0 || file != 8 || kings[0] != 1 || kings[1] != 1) return SIMON_E_FEN;

    while (*c == ' ') c++;
    if (*c != 'w' && *c != 'b') return SIMON_E_FEN;
    p->side = *c++ == 'b';
    if (*c && *c != ' ') return SIMON_E_FEN;
    while (*c == ' ') c++;
    for (; *c && *c != ' '; c++) {
        static const char rights[] = "KQkq";
        int i = 0;
        if (*c == '-') continue;
        while (i < 4 && rights[i] != *c) i++;
        if (i == 4) return SIMON_E_FEN;
        p->castle |= (uint8_t)(1 << i);
    }
    while (*c == ' ') c++;
    if (*c >= 'a' && *c <= 'h') {
        if (c[1] != '3' && c[1] != '6') return SIMON_E_FEN;
        p->ep = (uint8_t)SQ(c[0] - 'a', c[1] - '1');
        c += 2;
    } else if (*c == '-') {
        c++;
    } else if (*c) {
        return SIMON_E_FEN;
    }
    if (*c && *c != ' ') return SIMON_E_FEN;
    c = read_number(c, 255, &fifty);
    c = read_number(c, 9999, &fullmove);
    while (*c == ' ' || *c == '\n' || *c == '\r') c++;
    if (*c) return SIMON_E_FEN;
    p->fifty = (uint8_t)fifty;
    p->fullmove = (uint16_t)(fullmove ? fullmove : 1);
    return SIMON_OK;
}

/* On error the position may be spoilt; the caller restores the old one. */
int simon_read_fen(state_t *s, const char *fen)
{
    packed_t p;
    int error = parse_fen(fen, &p);

    if (error) return error;
    simon_unpack(s, &p);
    if (simon_attacked(s, s->list[s->side ^ 1][0], s->side))
        return SIMON_E_FEN;                    /* the king could be captured */
    return SIMON_OK;
}

static char *write_number(char *c, unsigned n)
{
    char digit[10];
    int k = 0;

    do digit[k++] = (char)('0' + n % 10); while (n /= 10);
    while (k) *c++ = digit[--k];
    return c;
}

int simon_write_fen(const state_t *s, char *buffer, size_t bytes)
{
    char text[96], *c = text;

    for (int rank = 7; rank >= 0; rank--) {
        int empty = 0;
        for (int file = 0; file < 8; file++) {
            int piece = s->board[SQ(file, rank)];
            if (!piece) { empty++; continue; }
            if (empty) *c++ = (char)('0' + empty);
            empty = 0;
            *c++ = letters[piece];
        }
        if (empty) *c++ = (char)('0' + empty);
        *c++ = rank ? '/' : ' ';
    }
    *c++ = s->side ? 'b' : 'w';
    *c++ = ' ';
    for (int i = 0; i < 4; i++)
        if (s->castle >> i & 1) *c++ = "KQkq"[i];
    if (!s->castle) *c++ = '-';
    *c++ = ' ';
    if (s->ep) {
        *c++ = (char)('a' + FILE_OF(s->ep));
        *c++ = (char)('1' + RANK_OF(s->ep));
    } else {
        *c++ = '-';
    }
    *c++ = ' ';
    c = write_number(c, s->fifty);
    *c++ = ' ';
    c = write_number(c, s->fullmove);
    *c++ = 0;
    if ((size_t)(c - text) > bytes) return SIMON_E_ARGUMENT;
    memcpy(buffer, text, (size_t)(c - text));
    return SIMON_OK;
}

/* Positions in which no sequence of legal moves gives mate: bare kings, one
 * minor piece, or bishops that all move on squares of one colour. */
int simon_material_draw(const state_t *s)
{
    int minors, colours = 0;

    for (int side = 0; side < 2; side++)
        if (s->number[PIECE(PAWN, side)] || s->number[PIECE(ROOK, side)]
            || s->number[PIECE(QUEEN, side)]) return 0;
    minors = s->count[0] + s->count[1] - 2;
    if (minors <= 1) return 1;
    if (s->number[PIECE(KNIGHT, 0)] || s->number[PIECE(KNIGHT, 1)]) return 0;
    for (int side = 0; side < 2; side++)
        for (int i = 1; i < s->count[side]; i++) {
            int sq = s->list[side][i];
            colours |= 1 << ((FILE_OF(sq) + RANK_OF(sq)) & 1);
        }
    return colours != 3;
}
