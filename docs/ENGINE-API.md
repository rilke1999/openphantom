# OpenPhantom local engine API — spec for an on-device chess engine

This is the contract for a **local chess engine** that runs on the board itself,
so the Phantom can play fully offline — no app, no cloud. Hand this document to
the engine author (e.g. calcsim). The engine is pure chess: position in, move
out. It never touches the motors, sensors, Bluetooth, WiFi, files or the RTOS —
the firmware does all of that and simply asks the engine for a move, then drives
it through `MotionCore`.

## Target hardware

| | |
|---|---|
| MCU | ESP32-D0WDQ6, dual-core Xtensa **LX6 @ 240 MHz** |
| FPU | **single-precision only** — no hardware `double`; avoid doubles |
| PSRAM | **none** (ESP32-WROOM-32 module) — internal SRAM only |
| Flash | 4 MB, dual-OTA; two program slots of 1920 KB; **about 880 KB free in each**, engine included, before Bluetooth (about 230 KB) |
| SPIFFS | ~1.40 MB data partition (available for an opening book, if wanted) |
| Toolchain | xtensa-esp32 GCC (ESP-IDF 4.4 / Arduino), C or C++ |

## Resource budget for the engine

Measured from the current firmware build (app 71% full, RAM 14% static):

- **Code (flash):** target **≤ 64 KB** with the opening book (Simon 0.2.1: about 47 KB; 0.5 with its network about 35 KB more), to
  leave room for Bluetooth and growth ([memory and radio](MEMORY-AND-RADIO.md)).
- **Working RAM:** the firmware hands the engine **one fixed arena** at startup:
  **64 KB** (65,536 bytes), contiguous internal SRAM. Earlier versions of this
  document named 128 and then 108 KB. That was too much: WiFi ran out of memory and the
  board could not be reached ([findings](HARDWARE-FINDINGS.md)). Expect less once Bluetooth
  is added, so size tables from `arena_bytes`, never from a constant. The engine
  must live entirely inside it: board state, move stack, and any transposition /
  hash table. **No `malloc`/`new` outside the arena, no unbounded growth, no
  recursion deeper than the arena can hold.** (A transposition table inside
  the arena is fine.)
- **CPU / timing:** assume **one core at 240 MHz** (the other runs WiFi/BT and the
  web server). The engine must be **cooperative** — either return within the
  given time budget, or implement the `step()` call so the firmware can slice the
  search and keep motion/WiFi responsive. No busy-wait, no OS calls.
- **No floating point** needed; integer evaluation preferred. No exceptions, no
  RTTI, freestanding-friendly (`-fno-exceptions -fno-rtti` build).
- **No I/O:** the engine performs no file, network or console access. If an
  opening book is wanted, the firmware will pass its bytes in; the engine does
  not open files itself.

- **Language:** C or C++ for the core (it also keeps the engine portable to the
  other platforms you target). **Hand-written Xtensa LX6 assembly is allowed and
  welcome** for the hot inner loops — move generation, evaluation — where it buys
  speed or tightness in the budget. The *only* hard requirement is the C ABI seam
  below: behind it, C, C++ or asm is entirely the author's choice.

"You can do a lot in 128 KB": a solid alpha-beta engine with quiescence,
iterative deepening and a small TT fits this budget comfortably.

## Interface (C ABI)

The engine is delivered as source (preferred) or a static lib exposing this
header. C linkage so a C or C++ engine both work. One engine instance, not
reentrant — the firmware calls it from a single dedicated task.

```c
// openphantom_engine.h  — implemented by the engine, called by the firmware.
#ifndef OPENPHANTOM_ENGINE_H
#define OPENPHANTOM_ENGINE_H
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char from[3];   // origin square, e.g. "e2"  (null-terminated)
    char to[3];     // target square, e.g. "e4"
    char promo;     // 'q','r','b','n' for a promotion, else 0
} op_move_t;

typedef struct {
    uint32_t max_millis;   // think-time budget in ms (0 = ignore, use max_depth)
    uint16_t max_depth;    // ply cap (0 = no explicit cap, bounded by time/arena)
    uint8_t  skill;        // 0..20 difficulty (0 = weakest/random-ish, 20 = full)
} op_engine_limits_t;

// One-time init. The firmware passes the dedicated work arena; the engine must
// use ONLY this memory. Returns 0 on success, <0 on error (e.g. arena too small).
int  op_engine_init(void *arena, size_t arena_bytes);

// Start a fresh game (reset any internal state, clear the TT). 
void op_engine_new_game(void);

// Set the position to think about, as Forsyth–Edwards Notation (FEN), including
// side to move, castling rights, en passant, and the halfmove/fullmove counters.
// Returns 0 on success, <0 if the FEN is invalid.
int  op_engine_set_position_fen(const char *fen);

// Compute a move for the side to move, within `lim`. Returns:
//   1  = move produced in *out
//   0  = no legal move (checkmate or stalemate — *out is unset)
//  <0  = error
int  op_engine_bestmove(const op_engine_limits_t *lim, op_move_t *out);

// OPTIONAL cooperative search. If provided, the firmware calls this repeatedly
// with a small per-slice micro-budget so the search never starves the RTOS.
//   returns 1 = done (move in *out), 0 = needs more slices, <0 = error.
// If the engine cannot slice, implement it to just call bestmove once and return 1.
int  op_engine_step(uint32_t budget_micros, op_move_t *out);

// Human-readable engine name/version, e.g. "CSsim 0.1". Static string.
const char *op_engine_name(void);

#ifdef __cplusplus
}
#endif
#endif
```

### Semantics / rules

- **Moves are from/to squares** in lowercase algebraic (`a1`–`h8`), plus a promo
  piece letter when promoting. Castling is expressed as the **king's** move
  (`e1`→`g1` etc.); the firmware moves the rook. En-passant captures are given as
  the pawn's from/to; the firmware removes the captured pawn.
- **Legality is the engine's job** — the firmware trusts the returned move is
  legal for the given FEN. (The firmware still sensor-verifies the physical move.)
- **The engine owns no clock.** It stops at `max_millis` / `max_depth`, whichever
  binds first, or when the search is exhausted.
- **Determinism** is not required; a little randomness at low skill is welcome.

## Simon: the extended interface

The engine is [Simon](https://github.com/Markus-Apfelbeck/retro-software/tree/main/simon) 0.6, a copy is in [lib/simon](../openphantom/lib/simon/README.md).

Measured by us before each change of version, on a desktop, with the 64 KB of memory it has here. Both sides open from the
same positions, once with each colour:

| Version | Positions a move | Level | Games | Elo points |
|---|---|---|---|---|
| 0.5 against 0.4 | 57,600 against 60,000, the same work on the chip | full strength | 600 | +75 [+53, +98] |
| 0.5 against 0.4 | the same | 19, "Strong 6" | 600 | +86 [+61, +111] |
| 0.5 against 0.4 | 48,000 against 60,000, if 0.5 were 20 % slower | full strength | 600 | +28 [+6, +51] |
| 0.4 against 0.2.1 | 60,000 against 60,000 | full strength | 300 | +211 [+175, +253] |
| 0.4 against 0.2.1 | 40,000 against 80,000 | full strength | 300 | +114 [+77, +154] |

**Among other programs:** level 19 of 0.6 has Elo 2395 ± 73 in the [ranking of chess programs](https://challenge.calcsim.de/) (26 December 2026): 500 games on the emulated board against six
opponents, 456 won, 25 drawn, 19 lost, with 60,000 positions a move and without book and `ponder`. In games against himself the levels are about 130 points apart; the page derives its
estimates for the levels 10 to 18 from that.

**Speed at level 19**, one search each. The emulated chip is about 1.8 times as fast as the real one, so only its comparison
between versions counts:

| Position | Version | Positions | Real board | Emulated chip |
|---|---|---|---|---|
| Start, without the book | 0.5 | 58,800 | 0.89 s, 66,000 a second | 121,000 a second |
| Start, without the book | 0.4 | 60,400 | not measured | 129,000 a second |
| After 9 moves of a game | 0.5 | 58,800 | not measured | 100,000 a second |
| After 9 moves of a game | 0.4 | 60,400 | 1.07 s, 56,000 a second | 103,000 a second |

So 0.5 is about 4 to 6 % slower than 0.4. `last_search` in `GET /engine` tells positions and time of the last move.

The firmware uses the
additional calls in `openphantom/lib/simon/src/simon.h`: a
microsecond clock, sliced search (`simon_begin` / `op_engine_step` /
`simon_abort`), the move history (for repetitions) and the settings table, from
which the web page builds its form. With no legal move `op_engine_step` returns
`SIMON_E_NO_MOVE`, because its 0 means "call again".

With its opening book it adds about 47 KB to the firmware. The hint uses the
coach (`simon_coach.h`): `simon_why` says what speaks for the move. The review of a finished game calls
`simon_judge_*` for each move, with 20,000 positions for each of its two searches, so that a game always gets the same review. The warning after a blunder uses
it too. Whether to resign the firmware decides itself by Simon's last three scores, because his own counter begins anew with every
position that is set. While the person thinks, he thinks too (`simon_ponder`, setting `ponder`, for two minutes at most): about the answer to the move he expects. If it
is played, he goes on with that search, so he answers sooner. Not together with the warning after a blunder, which asks him about the person's move first.

## Firmware side (for reference — not the engine's concern)

- The firmware registers the engine, reserves the arena, and exposes a REST
  endpoint `POST /api/v1/engine` to enable it and set side, time and settings.
- On the engine's turn: firmware sets the starting position, replays the game,
  loops `op_engine_step` in slices of 10 ms, checks the answer, then executes the move via `MotionCore.moveSquare`, routing
  captures to the outer lane.
- An invalid or illegal engine move is rejected and surfaced over the event
  stream rather than driven to the motors.

## Deliverable we'd like back

Source for the engine (C or C++), building under the ESP32 Arduino/ESP-IDF
toolchain, implementing `openphantom_engine.h`, within the budget above — plus a
one-line note of its measured flash size and peak arena use. A desktop test main
(reads FEN on stdin, prints the move) is handy for diffing against our native
harness, but optional.
