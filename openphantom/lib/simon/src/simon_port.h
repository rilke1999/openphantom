/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Markus Apfelbeck
 *
 * simon_port.h - the few things that differ from one target to the next.
 *
 * Everything has a default that is right for a desktop computer.  A port
 * defines its own values with -D or in a file named by SIMON_PORT_FILE.
 */
#ifndef SIMON_PORT_H
#define SIMON_PORT_H

#ifdef SIMON_PORT_FILE
#include SIMON_PORT_FILE
#elif defined(ESP_PLATFORM)     /* ESP-IDF and Arduino on the ESP32 define it */
#include "simon_port_esp32.h"
#endif

/* Functions that run once or more per position.  Fast code memory is scarce on
 * the ESP32 and everything else runs from flash through a small cache, so
 * only src/simon_hot.c uses this mark. */
#ifndef SIMON_HOT
#define SIMON_HOT
#endif

/* Small constant tables read in the same loops. */
#ifndef SIMON_HOT_DATA
#define SIMON_HOT_DATA
#endif

/* 1 values positions with the small network, 0 with the hand-set evaluation, which
 * needs 21 to 22 KB less flash and 6 KB less memory (docs/NETWORK.md). */
#ifndef SIMON_NET
#define SIMON_NET 1
#endif

/* The network's weights, 24 KB, and a hook with which the speed estimate follows
 * which of them are read. */
#ifndef SIMON_NET_DATA
#define SIMON_NET_DATA
#endif
#ifndef SIMON_NET_SEEN
#define SIMON_NET_SEEN(row) ((void)0)
#endif

/* Inner loops in assembly for the Xtensa LX6, each beside its C twin.  0 takes the
 * twins; both give the same results (tests/xtensa). */
#ifndef SIMON_ASM
#ifdef __XTENSA__
#define SIMON_ASM 1
#else
#define SIMON_ASM 0
#endif
#endif

/* A function that must not be merged into its caller, because its loop needs the
 * registers for itself. */
#ifndef SIMON_APART
#ifdef __GNUC__
#define SIMON_APART __attribute__((noinline))
#else
#define SIMON_APART
#endif
#endif

/* A function that a build may leave without a caller: the C twin of a loop in
 * assembly, which the tests still compare with it. */
#ifndef SIMON_SPARE
#ifdef __GNUC__
#define SIMON_SPARE __attribute__((unused))
#else
#define SIMON_SPARE
#endif
#endif

/* A condition that seldom holds: a branch taken costs three times one not taken. */
#ifndef SIMON_RARELY
#ifdef __GNUC__
#define SIMON_RARELY(condition) __builtin_expect(!!(condition), 0)
#else
#define SIMON_RARELY(condition) (condition)
#endif
#endif

/* What one position costs, used only when the firmware has set no clock: time
 * is then counted in positions.  An estimate for the ESP32 at 240 MHz, on the
 * slow side, so that a limit is rather undercut (sim/README.md). */
#ifndef SIMON_NODE_MICROS
#define SIMON_NODE_MICROS 40
#endif

/* The clock is read once in this many positions. */
#ifndef SIMON_CLOCK_INTERVAL
#define SIMON_CLOCK_INTERVAL 8
#endif

#endif
