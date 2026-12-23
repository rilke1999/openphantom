/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_port_esp32.h - where the hot parts of the engine go on an ESP32.
 *
 * Code runs from flash through a 32 KB cache for each core; code marked
 * IRAM_ATTR runs from internal memory and never waits.  Internal instruction
 * memory is shared with the radio drivers, so a firmware short of it defines
 * SIMON_IN_IRAM as 0: the engine then runs from flash alone, which costs time
 * whenever something else on the same core has displaced it from the cache.
 */
#ifndef SIMON_PORT_ESP32_H
#define SIMON_PORT_ESP32_H

#include "esp_attr.h"

#ifndef SIMON_IN_IRAM
#define SIMON_IN_IRAM 1
#endif

#if SIMON_IN_IRAM
#define SIMON_HOT       IRAM_ATTR
#define SIMON_HOT_DATA  DRAM_ATTR
#endif

/* Arduino compiles everything for size and gives a library no say in it.  The three
 * files in which the engine spends its time ask for speed themselves. */
#if defined(__GNUC__) && defined(__OPTIMIZE_SIZE__) && !defined(SIMON_FOR_SPEED)
#define SIMON_FOR_SPEED
#endif

#endif
