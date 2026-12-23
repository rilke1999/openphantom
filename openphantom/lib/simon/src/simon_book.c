/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_book.c - moves from an opening book, and the names of openings.  The
 * bytes are described in book/FORMAT.md; they stay where the firmware has them.
 *
 * They are read one by one: a book may lie at any address, and one look-up a
 * move is no place to save time.
 */
#include "simon_internal.h"

enum { HEADER = 8, BOOK_ENTRY = 8, NAMES_HEADER = 12, NAME_ENTRY = 6 };

static uint32_t word(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* 32-bit FNV-1a (Fowler, Noll, Vo) over the packed position.  Deliberately not
 * the key of the search, which may change without spoiling a book. */
static uint32_t book_key(const state_t *s)
{
    packed_t p;
    uint32_t h = 2166136261u;

    simon_pack(s, &p);
    for (int i = 0; i < 32; i++) h = (h ^ p.half[i]) * 16777619u;
    h = (h ^ p.side) * 16777619u;
    h = (h ^ p.castle) * 16777619u;
    h = (h ^ (p.ep ? RANK_OF(p.ep) * 8u + FILE_OF(p.ep) + 1u : 0u)) * 16777619u;
    return h * 16777619u;                         /* a zero byte at the end */
}

/* The section of names behind the moves, or NULL if there is none. */
static const uint8_t *names_of(const uint8_t *book)
{
    return book + HEADER + word(book + 4) * BOOK_ENTRY;
}

static int is_names(const uint8_t *p)
{
    return p[0] == 'N' && p[1] == 'A' && p[2] == 'M' && p[3] == '1';
}

/* Do the names fit into `bytes`, and does each begin inside the text?  The
 * text ends with a zero byte, so none runs over its end. */
static int names_sound(const uint8_t *names, size_t bytes)
{
    uint32_t n = word(names + 4), text = word(names + 8);

    bytes -= NAMES_HEADER;
    if (n > bytes / NAME_ENTRY || !text || text > bytes - n * NAME_ENTRY) return 0;
    names += NAMES_HEADER;
    if (names[n * NAME_ENTRY + text - 1]) return 0;
    for (uint32_t i = 0; i < n; i++, names += NAME_ENTRY) {
        if ((names[4] | (uint32_t)names[5] << 8) >= text) return 0;
        if (i && word(names - NAME_ENTRY) >= word(names)) return 0;
    }
    return 1;
}

/* Is this a sound book?  Header, length, the order of the keys, the names.
 * Returns 1, or 2 if it has names, or 0. */
int simon_book_check(const uint8_t *book, size_t bytes)
{
    uint32_t n;

    if (bytes < HEADER || book[0] != 'S' || book[1] != 'I' || book[2] != 'B'
        || book[3] != '1') return 0;
    n = word(book + 4);
    if (n > (bytes - HEADER) / BOOK_ENTRY) return 0;
    for (uint32_t i = 1; i < n; i++)
        if (word(book + HEADER + (i - 1) * BOOK_ENTRY)
            > word(book + HEADER + i * BOOK_ENTRY)) return 0;
    bytes -= HEADER + n * BOOK_ENTRY;
    if (bytes < NAMES_HEADER || !is_names(names_of(book))) return 1;
    return names_sound(names_of(book), bytes) ? 2 : 0;
}

/* The name of the opening after a move, given the one before it (or NULL).
 * Names are listed where they change; a shorter form of the present name only
 * says that two ways have met, and is no news. */
const char *simon_book_name(const state_t *s, const char *before)
{
    const uint8_t *names = names_of(s->book), *e = names + NAMES_HEADER;
    uint32_t key = book_key(s), n = word(names + 4), low = 0, high = n;
    const char *name;
    size_t i = 0;

    while (low < high) {
        uint32_t middle = (low + high) / 2;
        if (word(e + middle * NAME_ENTRY) < key) low = middle + 1;
        else                                     high = middle;
    }
    if (low == n || word(e + low * NAME_ENTRY) != key) return before;
    name = (const char *)e + n * NAME_ENTRY
         + (e[low * NAME_ENTRY + 4] | (uint32_t)e[low * NAME_ENTRY + 5] << 8);
    if (!before) return name;
    while (name[i] && name[i] == before[i]) i++;
    return name[i] || (before[i] && before[i] != ',') ? name : before;
}

/* A move for the position, or 0.  Only positions up to `plies` half-moves into
 * a game count.  With `lot` 0 it is the move with the greatest weight, else one
 * drawn by weight.  Moves of the wanted repertoire (a bit of the four, 0 = any)
 * come first; where it has none, the others do.  Another position can share the
 * key, so a move is taken only if it is among the `legal` root moves. */
move_t simon_book_move(const state_t *s, const entry_t *legal, int plies,
                       unsigned repertoire, uint32_t lot)
{
    const uint8_t *first = s->book + HEADER, *e;
    uint32_t key = book_key(s), n = word(s->book + 4), low = 0, high = n, sum = 0;

    while (low < high) {
        uint32_t middle = (low + high) / 2;
        if (word(first + middle * BOOK_ENTRY) < key) low = middle + 1;
        else                                         high = middle;
    }
    for (int choosing = 0; choosing < 2; choosing++) {
        uint32_t rest = choosing && sum ? lot % sum : 0;
        for (uint32_t i = low; i < n; i++) {
            unsigned from, to;
            e = first + i * BOOK_ENTRY;
            if (word(e) != key) break;
            if (e[7] >= plies) continue;
            if (repertoire && !(e[5] >> 4 & repertoire)) continue;
            from = SQ(e[4] & 7, e[4] >> 3 & 7);
            to = (unsigned)(e[4] >> 6 | (e[5] & 15) << 2);
            to = SQ(to & 7, to >> 3);
            for (int k = 0; k < s->root_moves; k++) {
                if (ENTRY_MOVE(legal[k]) != MOVE(from, to)) continue;
                if (!choosing)      sum += e[6];
                else if (rest < e[6]) return MOVE(from, to);
                else                rest -= e[6];
            }
        }
        if (sum) continue;
        if (!repertoire) return 0;
        repertoire = 0;                        /* once more, with all of them */
        choosing = -1;
    }
    return 0;
}
