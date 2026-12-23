/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_level.c - playing worse than possible, the way a person does.
 *
 * A strong engine that throws in random moves is an unpleasant opponent: it
 * plays like a master and then gives its queen away.  A person of modest
 * strength looks only a little ahead and, on the way, does not notice some of
 * the moves on the board, the opponent's replies above all.  A level is
 * therefore a short view (nodes, depth), a chance to overlook a move, and a
 * margin within which moves count as equally good.  And it does not see the
 * point of moving to and fro: a repetition looks worse to it than it is.
 *
 * The caps of the lowest levels only guard against extremes: a search that does
 * not even finish its first depth plays whatever move comes first.
 *
 * The numbers were set so that the steps come out about even in matches between
 * the levels; docs/LEVELS.md has the distances measured.
 */
#include "simon_internal.h"

#ifndef SIMON_TUNE
const
#endif
level_t simon_levels[LEVELS] = {
    /*   nodes  depth  overlook  margin restless book */
    {     600,    1,    140,     100,    180,     2 },
    {     600,    1,    118,      84,    164,     2 },
    {     600,    1,     89,      62,    145,     3 },
    {     900,    2,     88,      55,    127,     4 },
    {    1000,    2,     72,      44,    107,     4 },
    {    1200,    3,     60,      36,     90,     6 },
    {    1800,    3,     53,      31,     78,     6 },
    {    2200,    3,     42,      25,     66,     7 },
    {    3000,    3,     36,      21,     55,     8 },
    {    4100,    4,     31,      18,     45,     9 },
    {    6000,    5,     24,      13,     35,    10 },
    {    7400,    5,     19,      11,     30,    11 },
    {    9500,    6,     14,       8,     23,    12 },
    {   11900,    6,     10,       5,     18,    13 },
    {   14600,    6,      8,       2,     13,    15 },
    {   18000,    7,      5,       0,      9,    16 },
    {   22200,    8,      3,       0,      5,    18 },
    {   26200,    0,      1,       0,      2,    19 },
    {   33200,    0,      0,       0,      0,    21 },
    {   53300,    0,      0,       0,      0,    27 },
    {       0,    0,      0,       0,      0,   255 },
};

/* For the person at the board.  The steps are ours; they have not been measured
 * against people. */
const char *const simon_level_names[LEVELS] = {
    "Beginner 1", "Beginner 2", "Beginner 3", "Beginner 4",
    "Casual 1", "Casual 2", "Casual 3", "Casual 4", "Casual 5",
    "Club 1", "Club 2", "Club 3", "Club 4", "Club 5",
    "Strong 1", "Strong 2", "Strong 3", "Strong 4", "Strong 5", "Strong 6",
    "Full strength"
};

/* Is this move not noticed in the present search?  The answer depends on
 * position, move and search, not on when it is asked, so a move overlooked
 * once stays overlooked wherever the same position turns up.  What nobody
 * overlooks: taking back on the square of the last capture, and that the own
 * king is in check. */
int simon_overlooked(const state_t *s, const frame_t *f, move_t m)
{
    if (f->in_check) return 0;
    if (f[-1].captured && TO(m) == TO(f[-1].made)) return 0;
    return (simon_scramble(s->key_lo ^ s->noise ^ m * 0x9e3779b1u) & 255) < s->overlook;
}

/* One of the root moves within the margin of the best, each equally likely. */
move_t simon_choose(state_t *s)
{
    unsigned best = 0, n = 0, pick;

    for (unsigned i = 0; i < s->root_moves; i++)
        if (s->pool[i] >> 16 > best) best = s->pool[i] >> 16;
    for (unsigned i = 0; i < s->root_moves; i++)
        n += (s->pool[i] >> 16) + s->margin >= best;
    pick = (simon_scramble(s->noise + 1) & 0xffff) * n >> 16;
    for (unsigned i = 0; i < s->root_moves; i++)
        if ((s->pool[i] >> 16) + s->margin >= best && pick-- == 0)
            return ENTRY_MOVE(s->pool[i]);
    return ENTRY_MOVE(s->pool[0]);
}
