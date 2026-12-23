/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_esp32.h - memory and clock for the engine on an ESP32.
 *
 * For the firmware, not for the engine: the engine takes what it is given.
 */
#ifndef SIMON_ESP32_H
#define SIMON_ESP32_H

#include <stdio.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "simon.h"

/* 108 KB.  The chip's ROM keeps data of its own at 0x3FFE0000 and 0x3FFE3F20 and
 * so cuts the data memory in two; the part above, 113840 bytes up to 0x40000000,
 * is the one piece that neither the program's variables nor Bluetooth touch. */
#define SIMON_ESP32_ARENA (108u * 1024u)

static inline uint32_t simon_esp32_clock(void) { return (uint32_t)esp_timer_get_time(); }

/* Between two slices.  Tasks of higher priority interrupt the engine anyway, equal
 * ones get their turn here.  Only the idle task needs a real pause; one tick is
 * 10 ms long in ESP-IDF's default configuration, so it comes once in 25 slices. */
static inline void simon_esp32_pause(void)
{
    static unsigned calls;
    if (++calls % 25u) taskYIELD();
    else               vTaskDelay(1);
}

/* The largest free block up to 108 KB, with its size in *bytes.  Less than that is
 * taken too: the hash table shrinks, nothing else changes.  A message tells of it
 * if more than 1 KB is missing; the 48 bytes that are with Arduino's core 4.0.0
 * make no difference.  NULL if there is not even simon_arena_min().  Call it before
 * WiFi and Bluetooth start, keep the block, and give it back with heap_caps_free(). */
static inline void *simon_esp32_take_arena(size_t *bytes)
{
    const uint32_t kind = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    size_t largest = heap_caps_get_largest_free_block(kind);
    void *arena = NULL;

    /* Aligned to 8, as the engine would otherwise do inside at the cost of a hash
     * entry; the 32 bytes leave the heap room for that. */
    if (largest >= SIMON_ESP32_ARENA + 32u) *bytes = SIMON_ESP32_ARENA;
    else *bytes = largest > 32u ? (largest - 32u) & ~(size_t)15 : 0;
    if (*bytes >= simon_arena_min())
        arena = heap_caps_aligned_alloc(8, *bytes, kind);
    if (!arena) {
        printf("Simon: no memory, the largest free block has %u bytes, %u are needed\n",
               (unsigned)largest, (unsigned)simon_arena_min());
        *bytes = 0;
    } else if (*bytes + 1024u < SIMON_ESP32_ARENA) {
        printf("Simon: %u bytes instead of %u, the hash table is smaller\n",
               (unsigned)*bytes, (unsigned)SIMON_ESP32_ARENA);
    }
    return arena;
}

#endif
