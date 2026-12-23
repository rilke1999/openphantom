# OpenPhantom

Open firmware for the Phantom magnetic chessboard. It replaces the stock firmware
with an **open WiFi REST API** — move pieces, read the board, home and calibrate
over HTTP — and has a **[Bluetooth mode](../docs/BLUETOOTH.md)** for the original
app, so far tested in emulation only.

- **MCU:** ESP32-WROOM (ESP32-D0WDQ6, 4 MB flash)
- **Motion:** two TMC2209 steppers on a CoreXY gantry carrying an electromagnet
- **Sensing:** 10×10 reed/hall matrix (inner 8×8 play area + outer captured-piece lane)
- **Flashing:** over USB-C (on-board CH340, auto-reset)

> **⚠️ Experimental — and that's the whole point.** Flashing OpenPhantom
> replaces the manufacturer's firmware. If you try it, you quite possibly **void
> your warranty**, and you do it entirely at your own risk. But it's fun, and the
> board is *yours*. Phantom was sold as **open hardware with an open-source
> protocol** — the
> [Kickstarter campaign](https://www.kickstarter.com/projects/wondersubstance/phantom-the-most-advanced-chess-board-in-the-world)
> and its [FAQ](https://phantom-the-robotic-chessboard-made-of-real-wood.backerkit.com/faq)
> promised backers the hardware *and* the software would be open source. Years
> later, that still hasn't arrived in any usable form. So we built it ourselves.
> **Free your Phantom.** 🔓♟️

> Status: **experimental, but it plays.** Homing, moves, a capture and castling have
> worked on one real board, of mainboard version 2, each of them only a few times
> ([findings](../docs/HARDWARE-FINDINGS.md)). Bluetooth mode has only
> run in emulation. The
> chess engine [Simon](lib/simon/README.md) plays on the board itself. The default build is **safe mode**: it
> reads the sensors but moves nothing.

## Why

The board was sold as open hardware with an open API, but neither materialised in
usable form. OpenPhantom is an independent reimplementation for people who own the
hardware and want to control it without the vendor app or cloud.

## Hardware notes

The pin map, drive currents and homing behaviour were established from the board's
own firmware and from its live serial console. Key facts baked into `include/config.h`:

- **CoreXY kinematics** — the two motors mix to produce board X/Y (`dA = dx+dy`,
  `dB = dx−dy`). Confirmed from the stock homing log.
- **Speeds** — 1 silent to 5 blitz, each with its own microstepping, current and
  chopper, as in the stock firmware ([comparison](../docs/MOTION-COMPARISON.md)).
- **Homing** — sensorless, against the bottom and the right stop, then checked with a
  magnet and a sensor.
- **Battery** — 12-bit ADC, full ≈ 3200 raw counts.

## Build & flash

Requires [PlatformIO](https://platformio.org/).

```bash
git clone https://github.com/rilke1999/openphantom
cd openphantom/openphantom
pio run                 # build, safe mode
pio run -t upload       # flash over USB-C (board auto-resets)
pio device monitor -b 115200
```

**Back up the stock firmware first.** A full 4 MB dump lets you return to the
original at any time:

```bash
esptool --port /dev/cu.usbserial-XXX --baud 230400 \
        read-flash 0 0x400000 stock-backup.bin
# restore with:  esptool ... write-flash 0 stock-backup.bin
```

## Using it

On first boot with no WiFi saved, the board starts an access point
**`OpenPhantom-setup`**; connect and open `http://192.168.4.1` to enter your WiFi.
After that it joins your network and is reachable at `http://openphantom.local`.
You can set a password for the page and the API there. If you forget it, or the
network has changed: [reset without a cable](../docs/REST.md#wifi-and-reset).

REST API ([full contract](../docs/REST.md)):

```bash
curl http://openphantom.local/api/v1/status
curl http://openphantom.local/api/v1/board
post() { curl -H 'Content-Type: application/json' -d "$2" "http://openphantom.local/api/v1$1"; }
post /home  '{}'
post /move  '{"from":"e2","to":"e4","speed":"medium"}'
post /setup '{"target":"startpos"}'
```

**The board moves by itself:** 7 seconds after switching on it finds its zero point, then it
pulls every piece to the middle of its square, which takes about a minute. Keep your hands off, or
choose "Stop the motors" in the board menu before. Both can be turned off in the settings (`home_start`, `centre_home`).

A WebSocket at `/api/v1/events` streams live board changes and motion phases, and
the built-in web UI (served at `/`) wraps all of this.

## Architecture

```
  REST / WebSocket ─┐
  web UI ───────────┼─► RestAdapter ─► command queue ─► MotionCore ─► TMC2209 ×2
  or, in Bluetooth mode:                                 │  CoreXY · homing
  original app ─► BleAdapter ─► command queue ─► …       │  magnet · sensors
```

`MotionCore` is the single owner of motion, state and safety; adapters only
enqueue commands, so two sources can never move the carriage at once.

| File | Role |
|---|---|
| `include/config.h` | pin map + tuned constants (every value sourced) |
| `include/Kinematics.h` | CoreXY mixing, square ↔ coordinate mapping |
| `src/HardwareTMC.*` | TMC2209 setup, drive tiers, StallGuard |
| `src/MotionCore.*` | homing, transport, centering, magnet, command queue |
| `src/Sensors.*` | mux scan → occupancy matrix, change detection |
| `src/RestAdapter.*` | HTTP + WebSocket API, serves the web UI |
| `src/BleAdapter.*`, `include/PhantomLink.h` | Bluetooth mode: radio side, and the session without hardware |
| `src/GameController.*`, `lib/simon` | the game: rules, moves by hand, Simon |
| `src/Login.*`, `include/Digest.h` | optional password |
| `src/ConfigPortal.*` | WiFi provisioning + NVS settings |
| `data/index.html` | web configuration/control UI |

## Roadmap

What is missing, in which order, and the goals in numbers: [../docs/ROADMAP.md](../docs/ROADMAP.md).

## Bring-up & testing

The first flash boots in **safe mode** (`OPENPHANTOM_SAFE_MODE` in `config.h`):
WiFi, REST, the web UI and sensor scanning all work, but the motor drivers stay
de-energized and motion is refused — so you can verify the board sensing against
the stock firmware with zero mechanical risk before enabling motion. The staged
plan, the differential tests against stock, and the off-hardware **Virtual
Phantom** emulator (diffing our move paths against the stock behaviour) are in
[../docs/BRINGUP-AND-TESTING.md](../docs/BRINGUP-AND-TESTING.md).

## Safety

Motors and the electromagnet are disabled on idle and on low battery; the magnet
is off at boot. Motion is queued and serialized. Treat the first homing runs with
caution and keep the board clear.

## License

MIT — see [LICENSE](LICENSE). OpenPhantom is an independent reimplementation and
contains no vendor firmware code.
