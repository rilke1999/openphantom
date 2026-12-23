# Bring-up & testing against the stock firmware

How we get from "it compiles" to "it plays," and how we prove each step is
correct by comparing against the stock 3.x firmware. The guiding idea:

> **The stock firmware is our oracle.** For any given physical board state or
> command, stock already produces a known-correct result. OpenPhantom is correct
> when it produces the *same* result. Every test below is a comparison against
> that reference — and the full 4 MB stock backup means we can always flash stock
> back and re-measure.

## Why this is safe to attempt

- **Reversible.** We have a full flash backup (`firmware/stock-backup/…bin`) and
  the layout is standard dual-OTA. Restore at any time:
  `esptool --port <port> --baud 230400 write-flash 0 firmware/stock-backup/<file>.bin`.
- **Staged.** Motion stays *disabled* until the read-only stage passes, so the
  first flash carries zero mechanical risk.
- **Self-checking.** The board senses its own pieces, so the firmware (like
  stock) can verify every move actually landed — the hall matrix is a built-in
  ground truth.

## Milestones — "when do we see the first firmware?"

### M0 — Buildable artifact ✅ (done)
`pio run` produces a flashable `firmware.bin` (RAM 14%, Flash 72%). Nothing on
the board yet.

### M1 — First light (read-only) — **this is the first firmware you'll "see"**
*Risk: low. Motors disabled. ~1 bench session.*

1. Flash over USB-C: `pio run -t upload` then `pio run -t uploadfs` (web UI).
2. Serial monitor (`pio device monitor -b 115200`) → boot banner, no TMC error.
3. Board starts the `OpenPhantom-setup` WiFi AP → enter your network → it joins
   and serves the web UI at `http://openphantom.local`.
4. `curl http://openphantom.local/api/v1/status` and `/api/v1/board` respond.
5. Place pieces → they light up in the web UI's live 8×8 grid.

**Test vs stock:** set an identical physical layout and compare our occupancy
matrix to the one the stock firmware prints on its serial console (we already
captured a stock reference in [tools/serial-capture.md](../tools/serial-capture.md)).
They must match cell-for-cell. If they don't, the **sensor mux mapping** (a
`TUNE` item in `Sensors.cpp`) is off — fix it here, with no motor risk.
**Go/no-go:** matrix matches → proceed to M2.

### M2 — Motion bring-up
*Risk: medium (mechanical). Keep the board nearly empty; hand on the power.*

1. **Direction & kinematics.** Jog a few steps via `POST /api/v1/goto` and check
   that +X/+Y on the board match +X/+Y physically (confirms the CoreXY sign
   convention; flip a sign in `Kinematics`/`config.h` if mirrored).
2. **Homing.** Run `POST /api/v1/home`; tune `HOMING_SGTHRS` so StallGuard trips
   when the carriage meets the frame — not early (stops mid-travel) or late
   (grinds the stop).
3. **Scale.** Calibrate `STEPS_PER_SQUARE`: jog a known number of steps, measure
   the travel, set the constant so one square = one square.
4. **Magnet + one move.** Toggle the magnet, then `POST /api/v1/move {e2→e4}`.

**Test vs stock — geometry oracle:** have stock execute `e2→e4`, note where the
piece lands (dead-center of e4). Our firmware must land in the *same* square
centers. The sensor matrix self-verifies arrival (`moveSquare` returns
`verified` only when the from-cell clears and the to-cell fills) — the same
check stock uses for "snapping." A piece that lands off-center or clips a
neighbour means `STEPS_PER_SQUARE` or the magnet timing needs trimming.
**Go/no-go:** a handful of moves land clean and sensor-verified → M3.

### M3 — Gameplay parity
*Risk: medium. Full board.*

Reliable `moveSquare` with edge-routing between pieces, auto-setup / centering,
and captured pieces routed to the outer lane. At this point OpenPhantom is a
usable open replacement over WiFi/REST.

### Phase 2 — BLE compatibility (the strongest conformance test)
Reimplement the 0.3.x GATT so the **real stock iOS/Android app** connects to our
firmware. The stock app then *becomes the test harness*: if it connects, shows
the board, and plays moves exactly as it does on stock firmware, we have
protocol parity. UUIDs and the opcode map are already recovered in
[API.md](API.md) and [STOCK-FIRMWARE-FINDINGS.md](STOCK-FIRMWARE-FINDINGS.md).

## The four ways we test "toward stock"

| # | Method | Stage | Destructive? | What it proves |
|---|---|---|---|---|
| 1 | **Sensor oracle** — same layout → same matrix as stock's serial dump | M1 | No | Sensor wiring + mux mapping |
| 2 | **Geometry oracle** — pieces land in the same square centers stock reaches | M2 | Moves pieces | Kinematics + steps/square + magnet |
| 3 | **Reversible A/B** — flash ours, measure; restore stock from backup, measure; compare | any | No (backup) | Any behaviour, head-to-head |
| 4 | **Protocol conformance** — the stock app drives our BLE identically | Phase 2 | No | GATT/opcode parity |

## Off-hardware: the Virtual Phantom (emulator)

Rather than *only* diffing against stock on real hardware, model the board in
software and run **both** move engines against it, then compare the motor and
piece motion they produce. This is the calcsim approach, and it is where most
correctness bugs are cheapest to catch — no board, no mechanical risk, and it
runs in CI.

**The model.** A `VirtualPhantom` holds:

- a **CoreXY gantry** — motor A/B step counts → carriage (x, y) through the same
  transform as `Kinematics.h`;
- an **electromagnet** — on/off; grabs the piece nearest the carriage within
  tolerance and carries it as the carriage moves;
- a **10×10 piece map** — the hall matrix, updated as the carried piece moves;
- **frame limits** — so a homing seek "stalls" at the edges.

**Two players, one board.** Drive the identical model from two sources and
compare:

1. **OpenPhantom** — our real `MotionCore` / `Kinematics` trajectory generator,
   compiled natively (PlatformIO `native` env) against the virtual board instead
   of ESP32 pins.
2. **Stock model** — the 0.3.x move semantics recovered in the findings (CoreXY
   mixing, homing order, edge-routing, drive tiers), re-expressed as a reference
   generator.

For each move (say `Nb1→c3`) both emit a **step / segment stream**; replay each
on the virtual board and diff:

- the **carriage path** — does the knight weave along the half-square gridlines
  between pieces the same way?
- whether a **neighbouring piece is disturbed** — the *"figure nudged slightly
  to the side when the horse moves"* case: if stock nudges a neighbour aside and
  we drive straight through it (or vice-versa), the diff shows it immediately;
- the **final matrix** — every piece where stock leaves it;
- segment **speeds / drive tiers** — did we pick the same profile?

A move passes when our path is equivalent to the stock model's within tolerance.
The divergences are exactly the interesting bugs: a knight that clips a pawn, a
capture routed to the wrong lane, an off-centre drop.

**What it needs in the firmware.** A thin hardware seam: `MotionCore` talks to
stepper / sensor / magnet *interfaces* with two backends — `Esp32Hardware` (real
pins) and `VirtualPhantom` (the emulator). We are close already: `HardwareTMC`,
`Sensors` and the AccelStepper wrapper are the seams to abstract.

**Honesty about "stock" here.** We have the **0.1.6** firmware source but not the
3.x source, so the stock player is a *behavioural model* built from the findings,
not the real binary — it is only as correct as those findings. Two ways to raise
confidence:

- **Ground-truth the model** against the real board for a handful of moves (the
  on-hardware tests above), then trust it for the combinatorial rest.
- *(Heavy, optional)* run the actual stock `firmware/0.3.4.bin` under an
  Xtensa / QEMU-style emulator and capture its real GPIO step pulses — true
  ground truth in software, but a large effort and probably unnecessary if the
  trajectory model already matches hardware on the sampled moves.

**Emulator first for logic; hardware for calibration.** The virtual board turns
"does a knight weave correctly past a full back rank?" into a fast, deterministic
test over *every* piece type and crowded position. It cannot settle the physical
unknowns — sensor mux mapping, real StallGuard thresholds, belt slop, magnet
strength — those still need M1–M2 on the board.

## First-session checklist (copy/paste)

```bash
cd openphantom
pio run -t upload           # flash firmware over USB-C
pio run -t uploadfs         # flash the web UI
pio device monitor -b 115200   # watch the boot log
# → join the OpenPhantom-setup AP, enter WiFi, then:
curl http://openphantom.local/api/v1/status
curl http://openphantom.local/api/v1/board   # compare to stock matrix
# STOP here. Motion stays disabled until the matrix matches stock.
```

To return to stock at any point:

```bash
esptool --port /dev/cu.usbserial-XXX --baud 230400 \
        write-flash 0 ../firmware/stock-backup/<backup>.bin
```
