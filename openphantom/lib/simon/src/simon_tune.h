/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_tune.h - desktop only, with -DSIMON_TUNE: change weights at run time.
 */
#ifndef SIMON_TUNE_H
#define SIMON_TUNE_H

#include "simon_internal.h"

simon_weights_t *simon_tune_weights(void);   /* the engine's own copy, after init   */
void simon_tune_refresh(void);               /* call after changing any of them     */
int  simon_tune_eval(void);                  /* static value, White's view, 1/100 pawn */
level_t *simon_tune_level(int level);         /* its row of the table, NULL if none     */

#endif
