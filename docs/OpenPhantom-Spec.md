# OpenPhantom — Project Specification

**Open firmware for the Phantom magnetic chessboard: an open WiFi REST API, with optional Bluetooth compatibility for the stock app.**

Version 0.1 (draft), 2026-12-23. Derived by interoperability reverse-engineering of a device the owner purchased as open-source hardware: the open-source 0.1.6 firmware source, the official 0.3.x firmware images (analyzed), the FCC filing 2BD3K-PHANTOM internal photos, and two community driver projects. Companion documents: [API.md](API.md) (BLE protocol), [STOCK-FIRMWARE-FINDINGS.md](STOCK-FIRMWARE-FINDINGS.md) (findings from the stock 3.x firmware), [CUSTOM-FIRMWARE.md](CUSTOM-FIRMWARE.md) (feasibility + drive profile), [BRINGUP-AND-TESTING.md](BRINGUP-AND-TESTING.md) (staged bring-up + differential testing against stock, incl. the Virtual Phantom emulator).

---

## 1. Goals and non-goals

**Goals**
- Replace the vendor firmware with open firmware the owner fully controls.
- Expose a documented **WiFi REST + WebSocket API** for move, position, magnet, speed, homing and live board state.
- Preserve the stock mechanical behaviour: StallGuard homing, smooth multi-tier motion, and auto-centering/correction of pieces.
- Optional **compatibility mode**: reimplement the 0.3.x BLE GATT so the stock mobile app still works.
- Be flashable without opening the case (USB-C, or BLE OTA while stock firmware is still present).

**Non-goals**
- Shipping a chess engine on-device (clients bring their own engine; the board is an actuator + sensor).
- Reproducing the vendor cloud, accounts, or firmware-update server.
- Bit-for-bit emulation of every vendor app screen — compatibility mode targets core play, not vendor analytics.

---

## 2. System architecture

One shared motion core, three front-ends, a config/provisioning layer:

```
   stock app (BLE) ─► BleAdapter ─┐
                                  │   ┌───────────────────────────┐
   your apps (WiFi) ─► RestAdapter├──►│         MotionCore         │
                                  │   │  homing · tiers · trajectory│
   web UI (WiFi) ────► RestAdapter│   │  centering · magnet · sensor│
                                  │   └──────────────┬────────────┘
   ConfigPortal (WiFi AP/captive) ┘                  │
                                       ┌─────────────▼─────────────┐
                                       │  Hardware abstraction      │
                                       │  TMC2209 ×2 · magnet · mux │
                                       └───────────────────────────┘
```

- **MotionCore** owns all state and safety. A single serialized command queue feeds it, so BLE and REST commands can never run concurrently and corrupt position.
- **Adapters** translate a protocol into MotionCore commands and format responses/events. They hold no motion logic.
- **ConfigPortal** handles first-run WiFi provisioning and settings (SoftAP + captive portal, or BLE-based provisioning).

---

## 3. Hardware specification

ESP32-WROOM (classic, 4 MB flash, WiFi+BT in silicon; firmware is BLE-only today). Confirmed against the FCC internal photos and the open-source `config.h`. The gantry is a cable/belt-driven **X/Y carriage carrying an electromagnet** under the board; pieces have magnetic bases.

### 3.1 Pin map (GPIO)

| Function | Pin(s) | Notes |
|---|---|---|
| Motor X (M0) STEP / DIR | 33 / 32 | TMC2209, AccelStepper DRIVER mode |
| Motor Y (M1) STEP / DIR | 5 / 17 | TMC2209 |
| Held high at start | 4 (version 2) or 18 (version 1) | see [HARDWARE-FINDINGS.md](HARDWARE-FINDINGS.md); driving the wrong one shorts a sensor output |
| TMC UART bus | `Serial1` | both drivers; addresses `0b00` (M0) and `0b11` (M1) |
| Electromagnets 1 to 4 | 19, 22, 21, 23 | active-LOW, four separate magnets, only one on at a time; see [HARDWARE-FINDINGS.md](HARDWARE-FINDINGS.md) |
| Buzzer | 25 | LEDC channel |
| Sensor mux — 8-bit select | 12, 14, 16 | row/column select |
| Sensor mux — 16-bit select | 2, 15, 13 | |
| Sensor mux — data in | 35, 34, 39 and 18 (version 2) or 36 (version 1) | |
| Battery sense mux | select 16, 2, 15; output 36 (version 2) or 4 (version 1) | shared select lines |
| USB-C data | via CH340 → UART0 (1/3) | serial console + esptool flashing |
| Power in | barrel jack | separate from USB-C |

Strapping/input-only pins (2, 12, 15, 34–39) are already accounted for by the vendor layout — **reuse `config.h` rather than reassigning**.

### 3.2 Motor drivers (TMC2209)

- R_SENSE 0.11 Ω; `pwm_autoscale` + `pwm_autograd` enabled.
- Current/microstep/mode selected together by one "speed" value (see §4.3).
- Sensorless homing via StallGuard (DIAG/SG_RESULT), no endstops.

### 3.3a Kinematics — CoreXY (confirmed on hardware)

The live serial log shows the two motors commanded in **opposite directions for one axis and together for the other** (`Pos: +1000 / −1000` vs `+1000 / +1000`). That is **CoreXY / H-bot**: both steppers are stationary belts; carriage X = (Δm0+Δm1), Y = (Δm0−Δm1). Custom firmware must use CoreXY mixing, not independent per-axis steppers.

### 3.3 Sensors

- 10×10 reed/hall grid read through multiplexers into `matrizBin[10][10]`.
- The outer ring of the 10×10 is the **captured-piece lane**; the inner 8×8 is the play area.
- Health check: expected piece counts (32 full, warn `<24`, "Too many pieces → BAD SENSORS").

---

## 4. Behavioural specification

### 4.1 Coordinate system

- Logical board is a **10×10 matrix**, indices 0–9. Rows/cols 1–8 are the chess squares; row/col 0 and 9 are the outer lane.
- Gantry works in a **continuous float coordinate space** (not integer steps). From the cable-length calibration, full travel spans roughly **−199 … +196 units** per axis (≈±200; units appear to be millimetres for the ~40 cm board). `centerNearest(x,y)` maps a continuous position to the nearest square centre.
- The low-level motion primitive is `move(axis, speed, target_float)` — a target position in that float space; calibration/homing moves use drive speed ≈**209–210**.
- Origin (0,0) is the **bottom-left corner**, fixed by homing.
- Trajectories are generated as point lists at `0.5`-square spacing and routed to avoid occupied squares.

### 4.2 Homing (sensorless StallGuard)

On boot/calibration request:
1. Drive toward the **bottom** stop until TMC stall.
2. Drive toward the **left** stop until TMC stall. (Bottom-left = origin.)
3. **Back off 75 steps** off the hard stop.
4. **Zero both axes.**

`SGTHRS`/`TCOOLTHRS` are tuned per unit (load/voltage dependent) — the stock firmware measures and recalibrates; OpenPhantom exposes them as settings (§7).

**Live-observed homing (serial console):** it is a multi-stage routine — a coarse StallGuard pass (`Stall counter: 1`), then `HOMING WITH TOLERANCE` (position error vs `toleranciaM: 384`), then `HOMING WITH SENSOR` (`SENSOR INIT/END`) to fix the sensor-grid origin, ending `HOMING FINISHED`. So the origin is set by **stall + sensor cross-check**, not stall alone.

### 4.3 Motion tiers (the "speed" knob)

| Speed class | Microsteps | RMS current | Chopper | Use |
|---|---|---|---|---|
| slow | 128 | ~1200 mA | StealthChop | quiet, high torque |
| mid | 16 | ~900 mA | SpreadCycle | normal |
| fast | 8 | ~400 mA | SpreadCycle | rapid repositioning |

Acceleration ramps across both motors (AccelStepper `setAcceleration`/`setMaxSpeed`); constant-speed segments use `runSpeed`.

**Live-measured values (serial console, this unit — ground truth over the string-derived table above):** the TMC2209 driver prints its actual config each phase: homing moves run `Micro 8 / 428 mA / StealthChop / Intpol on`; a faster "tolerance" phase runs `Micro 32 / 673 mA / SpreadCycle`; an init phase uses `Micro 64 / 520 mA`. So real run currents are ~**430–670 mA** (the 1200 mA/128 figure is the config *self-test* ceiling, not normal running). TOFF 5 throughout. Use these as the starting profile.

### 4.4 Piece transport (a single move)

1. Select speed tier; enable motors.
2. Move carriage (magnet OFF) to the source square centre.
3. **Magnet ON** (engage piece base).
4. Follow the generated trajectory to the destination, routing between squares (travel along square edges/lanes to avoid dragging through other pieces). Captures route the taken piece to the outer lane first.
5. **Magnet OFF** at destination centre.
6. Confirm via sensors (source now empty, destination now occupied); on mismatch → correction (§4.5).

### 4.5 Auto-centering & correction ("snapping")

A reconciliation routine compares the detected matrix to a target matrix:
- "Matrix already matches the target. No correction needed." → done.
- Otherwise it computes a diff ("Difference found at (r,c)"), builds a **Pieces-To-Snap** list, and nudges each off-centre/misplaced piece to its correct square centre, tracking Taken/Placed counts. Emits `SNAPPING PIECES` → `SNAPPING FINISHED` (or `INTERRUPTED`).
- "still do not match. Recalibrating…" → re-home and retry.
- Used at startup ("Robot Configured, Centering pieces affected…"), after a hand-move, and to auto-set-up the board.

### 4.6 Move detection (sensor-driven)

From successive matrix diffs the firmware classifies board changes: normal move, **direct capture** ("two pieces"), **castling** ("Detecting Castling move…"), and infers the **colour to move** from the moved piece. OpenPhantom exposes these as events (§6) so a client/engine can react without its own vision.

### 4.7 Safety

- Magnet pins default HIGH (off) at boot.
- Idle/safety watchdog disables electromagnet and motors after a timeout ("Safety Time, Electromagnet and motors disabled").
- Brownout detector enabled; motion refused on low battery / bad-sensor counts.
- All motion is queued and serialized — no concurrent moves.

### 4.8 Calibration & self-test (decoded from 0.3.4)

The stock firmware runs a structured calibration/self-test; OpenPhantom reproduces it as a sequence behind `POST /api/v1/calibrate` and `GET /api/v1/selftest`. Four subsystems:

**A. Motor-driver config test.** Programs each TMC2209 at `1200 mA / 128 µsteps` and at `400 mA / 8 µsteps` and verifies the driver responds (register read-back). Failure → `Configuration Failed at <mA> and <µsteps>` → drivers not communicating (check the `Serial1` bus / addresses `0b00`,`0b11`).

**B. Mechanical / cable-length.** Homes both corners (StallGuard: bottom, then left; back-off 75; zero), then drives the carriage to the span extremes — float targets **150.0, 180.0, 196.0, −199.0** at speed ≈209 — and checks the measured travel matches the expected belt length. Pass → `Cable Length is correct`; fail → `Cable Length Failed` (belt slip, obstruction, or mis-home). This both validates the drive and fixes the working envelope.

**C. Sensor self-test.** With the board empty:
- **Off-stability** — every sensor must read off and stay stable (`Stability of sensors when off passed`).
- **Ghost/stuck detection** — flags sensors stuck on (`… is On. Ghost sensors at: …`).
- **Bounce** — flags chattering sensors (`Sensor bouncing: …`).
- **Per-sensor report** — `Sensor X:%d Y:%d`; failures listed (`Sensors that failed: …`).
- **Population sanity** — `%d/32 pieces detected`; `< 24` warns; too many → `BAD SENSORS`.
- **Match check** — physical layout vs expected (`Chessboard and sensor matrix match.` / `… do not match. Please check the board`).

**D. Battery calibration.** Battery read as a **12-bit ADC** value via the battery mux (full-scale ≈4094). `maxBattery` (≈**3200** raw counts = full charge) is calibrated and stored in NVS (`Calibrated MaxBattery: %.0f`); readings are **rate-limited/smoothed** (`Battery rate limiter: raw=… clamped=… elapsed=…ms`). Detects a disconnected pack (`Battery Disconnected`). Report percent from `raw / maxBattery`.

**Hardware-version guard.** A stored hardware-version value triggers a factory reset of calibration when it changes (`Hardware version changed from %d to %d, resetting to factory settings`). OpenPhantom keeps its own calibration in NVS and should expose a manual "reset calibration".

Calibration outputs to persist: `sgthrs`/`tcoolthrs`, `backoff_steps`, the cable-length span (envelope), per-sensor fault map, and `maxBattery`. All are editable via §7.

**Live validation (this unit, over the USB-C serial console):** battery prints `RAW VBAT: 2676` against `Max Battery: 3200` (confirms the 12-bit ADC + `maxBattery≈3200` model exactly); `wallConnected: 1` when USB-powered. An **IR subsystem** exists for piece colour/validation but was `previously marked as non-functional, skipping IR capture` on this board — so colour detection may be optional/absent and OpenPhantom should treat it as non-essential. The sensor matrix prints the live board as the 10×10 grid with the outer ring empty and the start position populated (black rows 1–2, white rows 7–8), confirming §4.1. Full details in `tools/` capture notes.

> **USB-C serial is confirmed working on real hardware:** bridge chip **CH340** (USB `0x1A86:0x7523`), `/dev/cu.usbserial-110` on macOS, 115200 8N1. The board boots and runs on USB power alone (logic only — motor rail needs the barrel jack). A reset (CH340 RTS→EN) triggers the full boot + calibration log. This is the primary flash/console path for OpenPhantom.

---

## 5. REST API specification

> This is the design. What the firmware implements today is in [REST.md](REST.md).

Base: `http://<board-ip>/api/v1`. JSON request/response. All motion endpoints enqueue and return when the motion completes unless `async=true`.

### 5.1 State & health

| Method | Path | Response |
|---|---|---|
| GET | `/status` | `{firmware, state, homed, battery_pct, queue_len, motor_type}` |
| GET | `/board` | `{matrix:[[0/1 ×10] ×10], fen?, pieces_detected}` occupancy grid |
| GET | `/config` | current settings (§7) |
| GET | `/health` | `{sensors_ok, pieces_detected, warnings:[…]}` |
| GET | `/selftest` | runs §4.8 A–D; `{driver, cable, sensors:{ghost:[],bouncing:[],failed:[]}, battery}` |

### 5.2 Motion

| Method | Path | Body | Action |
|---|---|---|---|
| POST | `/home` | `{}` | StallGuard homing (§4.2) |
| POST | `/move` | `{from:"e2", to:"e4", capture?:bool, speed?:"slow\|mid\|fast"}` | transport a piece (§4.4) |
| POST | `/goto` | `{x:float, y:float, speed?}` | raw carriage move (no magnet) |
| POST | `/magnet` | `{on:bool, power?:0-100}` | engage/release (PWM optional) |
| POST | `/speed` | `{class:"slow\|mid\|fast"}` or `{current_mA, microsteps}` | set drive tier |
| POST | `/setup` | `{target:"startpos"\|fen}` | auto-arrange via correction (§4.5) |
| POST | `/stop` | `{}` | abort current motion, release magnet, disable motors |
| POST | `/calibrate` | `{sgthrs?, tcoolthrs?, backoff_steps?}` | tune homing |

### 5.3 Errors

`4xx` for bad requests (illegal square, not homed), `409` if busy and not async, `503` on safety lockout (low battery/bad sensors). Body: `{error, code, detail}`.

### 5.4 Example

```
POST /api/v1/move   {"from":"g1","to":"f3","speed":"mid"}
→ 200 {"ok":true, "from":"g1","to":"f3","duration_ms":2140,"verified":true}
```

---

## 6. Event stream (WebSocket)

`ws://<board-ip>/api/v1/events` — server pushes JSON events:

- `{type:"board", matrix:[…], pieces_detected:N}` on every detected change.
- `{type:"move_detected", from, to, kind:"move|capture|castle", color}` (hand-moves).
- `{type:"motion", phase:"start|snapping|finished|interrupted", move?}`.
- `{type:"safety", event:"watchdog_disable|brownout|bad_sensors"}`.
- `{type:"home", result:"ok|recalibrating"}`.

SSE (`GET /api/v1/stream`) offered as a fallback for simple clients.

---

## 7. Configuration & settings

Persisted in NVS; editable via `GET/PUT /api/v1/config` and the web UI.

| Key | Default | Meaning |
|---|---|---|
| `wifi_ssid` / `wifi_pass` | — | station credentials |
| `hostname` | `openphantom` | mDNS `openphantom.local` |
| `sgthrs` | tune | StallGuard threshold (homing sensitivity) |
| `tcoolthrs` | tune | StallGuard enable speed threshold |
| `backoff_steps` | 75 | back-off after stall |
| `current_slow/mid/fast` | 1200/900/400 mA | per-tier RMS current |
| `microsteps_slow/mid/fast` | 128/16/8 | per-tier microstep |
| `magnet_power` | 100 | default magnet PWM % |
| `ble_compat` | off | enable stock-app compatibility (§8) |
| `safety_timeout_s` | (match stock) | idle motor/magnet cutoff |

---

## 8. BLE compatibility mode (optional, Phase 2)

Reimplements the 0.3.x GATT so the stock app treats OpenPhantom as a genuine board. Full protocol in [API.md](API.md).

- **Service** `fd31a840-22e7-11eb-adc1-0242ac120002`.
- **GAME** characteristic `cc68a66e-…` (READ|WRITE|NOTIFY, 512-byte): opcode protocol (start, move, move-verify, takeback, side, assistance, reset-detection, sound). SCULPTURE `7eeaef37-…`. Slide-delay `b5a650ea-…`.
- **Log** characteristics `250e79ac-…` / `8214eea7-…` may be stubbed (debug only).
- Status notifications and the 100-char 10×10 matrix framing must match what the app expects.

**Risks to engineer around:**
1. **App OTA could overwrite OpenPhantom.** Report a firmware version the app accepts as current; make the OTA characteristic a no-op/scratch handler that never sets the boot partition from app writes. Keep your own update path (USB-C / `POST /api/v1/ota`).
2. **0.3.4 motor-type gate** (`MOTOR: REFUSED`). Present as a **pre-0.3.4** version to skip the motor-type handshake, while still using your tuned drive profile.

---

## 9. Web configuration frontend (Phase 1)

A single self-contained page served from flash (`/`), no external assets, works offline on the board's AP or LAN. See `web/index.html` in this repo for a working starter. Panels:

1. **Connection** — board IP/mDNS, live status (state, homed, battery, firmware).
2. **WiFi setup** — SSID/password, hostname; save → reconnect.
3. **Board view** — 8×8 grid rendered from `GET /board`, live-updated over WebSocket; outer lane shown for captures.
4. **Manual control** — Home, Stop, magnet on/off, speed-tier selector, "move from→to" inputs, "auto-setup start position".
5. **Calibration** — StallGuard threshold, back-off steps, per-tier current/microsteps, with a "test home" button.
6. **BLE compat** — toggle, with the two risk notes inline.

Served by the `RestAdapter`; all actions are REST calls above.

---

## 10. Firmware project layout (PlatformIO)

```
openphantom/
├─ platformio.ini        # esp32dev, arduino; AccelStepper, TMCStepper,
│                        # NimBLE-Arduino, ESPAsyncWebServer, ArduinoJson
├─ include/
│  └─ config.h           # pin map (from vendor), tunables
├─ src/
│  ├─ main.cpp           # setup/loop, task wiring
│  ├─ MotionCore.*       # homing, tiers, trajectory, centering, magnet, sensors
│  ├─ HardwareTMC.*      # TMC2209 init + drive profile
│  ├─ Sensors.*          # mux scan → matrix, diff/detect
│  ├─ RestAdapter.*      # HTTP + WebSocket API (§5,6)
│  ├─ BleAdapter.*       # optional GATT compat (§8)
│  └─ ConfigPortal.*     # provisioning + NVS settings (§7)
└─ data/
   └─ index.html         # web UI (§9), uploaded to LittleFS/SPIFFS
```

Partitions: default dual-OTA (two ~1.3 MB app slots) + LittleFS for the UI and logs — fits comfortably in 4 MB.

---

## 11. Build, flash, update

- **Build:** `pio run`. **UI:** `pio run -t uploadfs`.
- **First flash:** USB-C (`esptool`/`pio run -t upload` over the CH340). If the port shows no `cu.wchusbserial*`, flash the initial image via **BLE OTA** while stock firmware is present (OTA is unsigned).
- **Updates thereafter:** USB-C, OTA over WiFi (`POST /api/v1/ota`), or BLE OTA.
- **Keep a copy of the stock image** (`firmware/0.3.4.bin`) to revert.

---

## 12. Phased roadmap

- **Phase 0 — Bring-up.** Fork vendor `config.h`; drive one motor; confirm USB-C serial; read the sensor matrix.
- **Phase 1 — Open board.** MotionCore (homing, tiers, transport, centering) + RestAdapter + web UI + ConfigPortal. Ships the core goal.
- **Phase 2 — Compatibility.** BleAdapter for the stock app, with OTA-defense and the motor-type workaround.
- **Phase 3 — Polish.** Move-detection events, auto-setup from FEN, StallGuard auto-tune, mDNS/Home-Assistant discovery.

---

## 13. Open items to confirm on hardware

- Exact `SGTHRS`/`TCOOLTHRS` for reliable homing on this unit (tune).
- Whether USB-C exposes `esptool` auto-reset (DTR/RTS transistors fitted?) — else manual bootloader entry.
- Steps-per-square calibration (belt pitch × microsteps) for your unit's geometry.
- Magnet drive detail: how the 4 magnet pins combine (strength levels vs polarity) — verify before PWM tuning.
- Confirmed firmware version on the owner's board (run `tools/phantom_probe.py`).
