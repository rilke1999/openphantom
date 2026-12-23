/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_weights.h - every number of the evaluation, in one place.
 *
 * All members are int16_t, so the struct can be walked as one array by the
 * tuning tools.  Pairs are {middlegame, endgame}, in hundredths of a pawn.
 * The evaluation is linear in all of them, apart from the taper.
 */
#ifndef SIMON_WEIGHTS_H
#define SIMON_WEIGHTS_H

#include <stdint.h>

typedef int16_t simon_pair_t[2];

typedef struct {
    /* index 0..5 = pawn, knight, bishop, rook, queen, king */
    simon_pair_t material[6];
    /* piece-square tables from White's side, a1 first, h8 last */
    int16_t      square[6][2][64];

    simon_pair_t mobility[4];        /* knight..queen, per square reached     */
    simon_pair_t king_ring[4];       /* knight..queen, per square attacked
                                        next to the enemy king                */
    simon_pair_t bishop_pair;
    simon_pair_t rook_open;          /* no pawn on the file                   */
    simon_pair_t rook_half_open;     /* no own pawn on the file               */

    simon_pair_t pawn_isolated;
    simon_pair_t pawn_doubled;
    simon_pair_t pawn_connected;     /* own pawn beside or diagonally behind  */
    simon_pair_t pawn_passed[8];     /* by rank as its owner counts, 0..7     */
    simon_pair_t passed_blocked;     /* a piece stands in front of it         */

    simon_pair_t shelter_missing;    /* per file at the king without own pawn */
    simon_pair_t shelter_far;        /* pawn there, but more than one step off*/

    simon_pair_t tempo;              /* for the side to move                  */

    simon_pair_t pawn_backward;      /* no own pawn beside or behind, and the
                                        square ahead taken by an enemy pawn   */
    simon_pair_t outpost[2];         /* knight, bishop guarded by a pawn where
                                        no enemy pawn can ever attack it      */
    simon_pair_t pawn_attacks[2];    /* a minor, a major piece attacked by an
                                        enemy pawn                            */
    simon_pair_t king_danger;        /* squares attacked next to the enemy
                                        king by all pieces, squared, over 4   */
    simon_pair_t passed_foe_king;    /* steps from the enemy king to the square
                                        ahead of a passed pawn, times 1 to 4
                                        from its fourth rank on               */
    simon_pair_t passed_own_king;    /* the same for the own king             */
    simon_pair_t passed_free;        /* nothing stands on its way, times 1 to 4 */
    simon_pair_t shelter_open;       /* per file at the king without any pawn */
    simon_pair_t pawn_storm;         /* per file at the king with an enemy pawn
                                        on the third or fourth rank           */
    simon_pair_t attacks_major[2];   /* a rook or queen attacked by a minor
                                        piece, a queen attacked by a rook     */
} simon_weights_t;

extern const simon_weights_t simon_weights_default;

#endif
