# Custom firmware: WiFi REST API — feasibility

**Verdict: very feasible, and the hard part is already done for you.** The board's whole motion/sensor layer exists as readable, open-source C++ for the *same hardware*. You don't need to reverse-engineer motion from the stock 3.x firmware — you fork the open firmware, strip the Bluetooth layer, and bolt on WiFi + REST.

## Can the stock firmware be driven over USB-C? No.

The shipped firmware has **no serial command parser** — `Serial.read()` / `Serial.available()` appear nowhere in the source, and nothing in the stock 3.x firmware findings suggests one was added. USB-C (via the CH340 → UART0) is **debug-log output only** at 115200. The second UART (`Serial1`) is wired to the TMC2209 drivers, not the port. So to control motion over USB-C — or WiFi — you must flash your own firmware. The USB-C is still valuable: it's your **flashing + console** path (esptool over the CH340).

## The hardware, from the open-source `config.h` (matches the FCC board)

| Function | Detail |
|---|---|
| MCU | ESP32-WROOM (classic, 4 MB flash) |
| Motor X (M0) | TMC2209, STEP=GPIO33, DIR=GPIO32 |
| Motor Y (M1) | TMC2209, STEP=GPIO5, DIR=GPIO17 |
| Driver bus | `Serial1` UART to both TMC2209s; addresses `0b00` and `0b11`; R_SENSE 0.11Ω |
| Held high at start | GPIO4 on version 2 boards, GPIO18 on version 1. **Do not drive the wrong one**: see [HARDWARE-FINDINGS.md](HARDWARE-FINDINGS.md) |
| Electromagnets | four, on GPIO19/22/21/23, active-LOW, only one on at a time; see [HARDWARE-FINDINGS.md](HARDWARE-FINDINGS.md) |
| Piece sensors | reed/hall 10×10 grid read through 8-bit + 16-bit muxes (sel GPIO12/14/16 and 2/15/13; data-in GPIO35/34/39 and 18 on version 2 boards, 36 on version 1) |
| Buzzer | GPIO25 (LEDC ch5) |
| Battery sense | GPIO36 on version 2 boards, GPIO4 on version 1; muxed with GPIO16/2/15 |

The gantry is an **X/Y magnet under the board** (two steppers) that drags pieces by their magnetic base. The 10×10 matrix = the 8×8 play area plus the outer ring used as a captured-piece lane.

## The motion engine you inherit (`src/scultpureMode.cpp`, `src/main.cpp`)

Everything you need is already written and uses stock libraries (`AccelStepper`, `TMCStepper`):

- **`movimientoSimplificado(rowFrom, colFrom, rowTo, colTo, matrix)`** — move the piece on one square to another. Validates 0–9 bounds. This is your per-move primitive.
- **`generarTrayectoria(rowFrom, colFrom, rowTo, colTo, &nPoints)`** — builds the path (array of (x,y) points, spacing `distanciaEntrePuntos = 0.5` squares) including routing *around* occupied squares.
- **`accelRampV3(trajectory, nPoints, speed)`** — executes a path at a given speed with acceleration ramping across both motors. Your raw "move magnet along this path" call.
- **`centroMasCercano(x, y, …)`** — maps continuous gantry coordinates to the nearest square centre (the coordinate system).
- **`configAndCurrentPosManager(speed, &microsteps)`** — one integer **speed** knob that sets microstepping + current + drive mode together:
  - `≤200` → 128 µsteps, StealthChop (silent), 800 mA — slow/quiet
  - `200–250` → 16 µsteps, SpreadCycle, 900 mA
  - `>250` → 8 µsteps, SpreadCycle, 1000 mA — fast/strong
- **Sensors:** `matrizBin[10][10]` holds live occupancy; a read routine scans the muxes; `detectChangePlus()` diffs successive scans to detect a hand-moved piece.
- **Homing:** `mechanicalCalibration(type)` + `sensorsCalibration(row,col,…)` zero the gantry using the sensor grid / mechanical reference (no separate limit switches on the pin map — this is the one area likely to need physical tuning).

## What changed 0.1.6 → 0.3.x (and why 0.1.6 didn't work on shipping units)

Comparing debug strings across the images tells the story. **0.1.6 is the right map for the *structure*, but the *motor drive profile* that works on shipping hardware only appears from 0.3.0 on.**

| Version | StallGuard homing | Current/µstep tiers | Motor STD/NEW identity |
|---|---|---|---|
| 0.1.6 | — | — | — |
| 0.3.0–0.3.3 | yes (`STALL BOTTOM`/`LEFT`) | yes (`1200mA/128`, `400mA/8`) | — (`none, 0.3.3 behaviour`) |
| 0.3.4 | yes | yes | yes — measures, stores, **refuses on mismatch** |

So:
- **0.1.6 → 0.3.0 was a big rewrite.** The Spanish debug strings (`escaque`, `trayectoria`, `SC-MOV`) vanish; **sensorless StallGuard homing** is added (drive into the bottom-left corner, detect the TMC2209 stall — no endstops), and the drive is reorganised into **two current/microstep tiers** (~1200 mA @ 128 µsteps for slow/strong, 400 mA @ 8 µsteps for fast) — higher current than 0.1.6's 800–1000 mA.
- **0.3.4 adds a motor-type gate.** It distinguishes `MOTOR STD` from `MOTOR NEW`, measures the fitted motor, stores an identity, and will print `MOTOR: REFUSED (measured motor type stored: …)` and not run on a mismatch. This is strong evidence the **shipping units use a different ("NEW") motor** than early units — exactly why a 0.1.6-era profile (wrong current, wrong homing) wouldn't drive them properly.

**Consequence for your firmware:** take the **algorithms/logic** (coordinate mapping, trajectory generation, magnet, sensor-matrix scan) from the readable 0.1.6 source, but take the **motor drive profile** — run/hold current (~1200 mA peak tier), microstep tiers, StallGuard homing thresholds (`SGTHRS`/`TCOOLTHRS`) — from your actual board rather than from 0.1.6. You have three ways to get the right numbers:
1. **Empirical tuning** on your unit (safest, most reliable): start conservative, raise current until moves are reliable without skipping, set StallGuard threshold so corner-homing triggers cleanly.
2. **Read the TMC2209 registers** the stock firmware programs (dump IHOLD_IRUN, CHOPCONF, SGTHRS over the driver UART while stock firmware runs its calibration).
3. **Dig into the stock 3.x firmware's TMC setup** for the exact register writes (more work; the empirical route usually wins).

You do **not** need the vendor's motor-type "identity/refuse" logic — that's self-protection, irrelevant to your own firmware. Just drive the fitted motor correctly.

## Build plan

1. **Fork** `phantomchessboard_Firmware` (the official open-source 0.1.6 repo). Keep `config.h`, the TMC/AccelStepper setup, the motion functions above, the magnet control, and the sensor scan.
2. **Delete** `BLE.cpp`/`BLE.h`. Replace the `BleChess.*` calls (speed, calib type, move strings) with values coming from HTTP instead.
3. **Add** `WiFi` + `ESPAsyncWebServer` (or `WebServer`). Fits easily — 0.1.6 already builds at ~68% of one 1.3 MB app partition, and WiFi + REST adds well under 1 MB with an OTA slot to spare.
4. **Expose** endpoints that call the primitives:

   | Endpoint | Calls | Purpose |
   |---|---|---|
   | `POST /move {from:"e2",to:"e4"}` | `movimientoSimplificado` / `automaticMechanicMovement` | play a move |
   | `POST /goto {x,y,speed}` | `accelRampV3` | raw gantry move |
   | `POST /magnet {on\|off\|pwm}` | magnet pins / LEDC | pick up / drop |
   | `POST /speed {value}` | `configAndCurrentPosManager` | speed/torque tier |
   | `POST /home` | `mechanicalCalibration` | re-zero |
   | `GET /board` | `matrizBin` | occupancy readout |
   | `GET /sensors/stream` (SSE/WebSocket) | `detectChangePlus` | live piece-move events |

   This deliberately mirrors the Bluetooth opcode surface in [API.md](API.md), so clients port over easily.
5. **Flash** via USB-C (`esptool` over the CH340 — confirm the serial device first) or via the unsigned BLE OTA path while you still run stock firmware. Keep a copy of the stock image ([firmware/0.3.4.bin](../firmware/0.3.4.bin)) so you can always revert over OTA.

## Recovered motor drive + safety profile (from the stock 3.x firmware)

Enough is legible to reproduce the behaviour; the rest is the kind of thing that is tuned per unit anyway.

**Drivers** (from `config.h`, unchanged in hardware): 2× TMC2209 on `Serial1`, UART addresses `0b00` / `0b11`, `R_SENSE = 0.11Ω`, `pwm_autograd` + `pwm_autoscale` on.

**Current / microstep / mode tiers** (strings in 0.3.x + 0.1.6 logic): one integer "speed" selects all three together:

| Speed | Microsteps | RMS current | Chopper |
|---|---|---|---|
| slow / strong | 128 | ~1200 mA | StealthChop (quiet) |
| mid | 16 | ~900 mA | SpreadCycle |
| fast | 8 | ~400 mA | SpreadCycle |

(0.1.6 used 800–1000 mA; 0.3.x raised the strong tier to ~1200 mA — consistent with the heavier shipping motor.)

**Homing (sensorless StallGuard), decoded from the routine at `0x400e4ac5`:**
1. Drive toward the **bottom** stop until the TMC2209 reports stall.
2. Drive toward the **left** stop until stall. (Bottom-left = origin corner.)
3. **Back off 75 steps** off the hard stop (constant `-75` in the code; drive parameter `210`).
4. **Zero both axes** (`setCurrentPosition(0)`) — that fixes the coordinate origin.

**Safety:** a watchdog disables the electromagnet and both motors after an idle/safety timeout (`Safety Time, Electromagnet and motors disabled`); the magnet pins default HIGH = off at boot.

**What you must tune on your unit, not copy:** the **StallGuard threshold** (`SGTHRS`) and `TCOOLTHRS` that make corner-homing trigger cleanly — these depend on motor, supply voltage and friction, which is why the stock firmware *measures* and recalibrates. Start mid-range, home repeatedly, and adjust until it catches the stop without false-triggering mid-travel. Treat the ~1200 mA strong tier as a ceiling to approach from below.

## Dual-stack: compatibility mode (BLE) + open WiFi REST, in one firmware

Architecture — one core, two front-ends:

```
         ┌──────────── BleAdapter ──────────┐
 stock   │  reimplements the 0.3.x GATT:     │
 app  ───┤  service fd31a840…, GAME char      ├──┐
 (BLE)   │  cc68a66e…, opcodes, notifications │  │
         └───────────────────────────────────┘  │   ┌──────────────┐
                                                 ├──►│  MotionCore  │
         ┌──────────── RestAdapter ──────────┐   │   │ homing/tiers │
 your    │  HTTP/JSON: /move /goto /magnet    │   │   │ trajectory   │
 apps ───┤  /home /speed, GET /board,         ├──┘   │ magnet/sensor│
 (WiFi)  │  WebSocket board stream            │      └──────────────┘
         └───────────────────────────────────┘      (single command queue)
```

Both adapters marshal into **one command queue** feeding a single `MotionCore`, so a BLE move and a REST move can never run concurrently and corrupt position.

**Feasible? Yes.** The ESP32 runs BLE + WiFi coexistence fine at this (tiny) data rate — the radio is time-sliced, costing only a little latency. The work splits cleanly:

- **Phase 1 — WiFi REST only.** Fork 0.1.6 for structure, drop in the drive profile above, expose the REST endpoints. Fastest route to a working, fully-controlled board. Flash over USB-C (esptool) or BLE OTA.
- **Phase 2 — add the BLE compatibility adapter.** Reimplement the 0.3.x GATT so the stock app still works. We already have the service/characteristic UUIDs and the GAME opcode map ([API.md](API.md), [STOCK-FIRMWARE-FINDINGS.md](STOCK-FIRMWARE-FINDINGS.md)); the effort is matching the app's expected status notifications and matrix framing closely enough.

**Two risks to design around in Phase 2:**

1. **The app's OTA could overwrite your firmware.** The stock app updates firmware over the unencrypted OTA characteristic. If it decides your board is "out of date" it may push a stock image and undo everything. Mitigate by reporting a firmware-version string the app accepts as current, and by making your OTA characteristic a **no-op or scratch-only** handler that never sets the boot partition from an app-driven write. (Keep your own out-of-band update path — USB-C or a REST `/ota` you control.)
2. **The 0.3.4 motor-type gate.** If you present as 0.3.4, keep the motor-type NVS value consistent so you don't trip `MOTOR: REFUSED`. Simplest is to present as a **pre-0.3.4** version (no motor-type handshake) while still using the correct drive profile for your motor.

**Recommendation:** build Phase 1 first — it delivers the thing you actually want (open control, no app dependency) with far less fragility. Treat BLE-compatibility as a Phase 2 "nice to have," since it means continuously matching an undocumented, changing app.

## Caveats

- The open source is **0.1.6**; 0.3.x refined the sensor-matrix handling and (in 0.3.4) added motor-type identity. The motion model is unchanged, but **three pins differ on version 2 boards** ([HARDWARE-FINDINGS.md](HARDWARE-FINDINGS.md)); you may want to re-tune calibration against your unit.
- **Homing** has no dedicated endstops — budget bench time to get re-zeroing reliable.
- Several sensor inputs are input-only pins (34/35/36/39) and a few strapping pins (2/12/15) are in use; the vendor `config.h` already accounts for this, so reuse it rather than re-assigning.
- You lose the vendor app, cloud, and engine assistance — which is the point.
