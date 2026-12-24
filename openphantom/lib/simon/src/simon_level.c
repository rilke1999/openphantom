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
    {     600,    1,    118,      84,    165,     2 },
    {     700,    1,     97,      66,    147,     3 },
    {     900,    2,     89,      59,    135,     4 },
    {    1000,    2,     75,      47,    112,     4 },
    {    1200,    3,     67,      39,     99,     6 },
    {    1600,    3,     58,      33,     84,     6 },
    {    2000,    3,     48,      28,     72,     7 },
    {    2700,    3,     38,      23,     60,     8 },
    {    3800,    4,     31,      19,     48,     9 },
    {    5600,    5,     25,      14,     37,    10 },
    {    7200,    5,     19,      11,     30,    11 },
    {    8900,    6,     15,       8,     24,    12 },
    {   12100,    6,     10,       4,     18,    13 },
    {   17000,    6,      6,       1,     10,    15 },
    {   19500,    7,      4,       0,      7,    17 },
    {   23300,    8,      3,       0,      5,    18 },
    {   26200,    0,      2,       0,      2,    19 },
    {   33100,    0,      0,       0,      0,    22 },
    {   58800,    0,      0,       0,      0,    39 },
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
