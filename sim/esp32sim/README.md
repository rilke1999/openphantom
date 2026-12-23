# Level 2 — ground truth with esp32sim

[esp32sim](https://github.com/mikroverk/esp32sim) (Rust, MIT) boots real ESP32
firmware — mask ROM, bootloader, app — for the **classic ESP32 (Xtensa LX6)**,
our exact chip. We use it to run the *actual* stock `0.3.4` binary and
OpenPhantom side by side, and diff what reaches the motors.

## What we get from it

- **Motor-driver commands** — classic-ESP32 GPIO is modelled in full. `--buslog`
  dumps GPIO edges (and SPI byte runs) as readable text; `--vcd` as a waveform.
  UART TX reaches the console, so the TMC2209 register writes are visible.
- **Start-up & calibration order** — `--regtrace` (+ the repo's `hw/compare.py`)
  and `--trace-fn` capture boot/homing/calibration; compare register-for-register.
- **REST side, headless** — the classic ESP32's WiFi is modelled, so OpenPhantom
  runs in-emulator and takes REST calls over the virtual network.
- **Stock-app / BLE** — esp32sim models a BLE LE controller with the same
  one-link / MTU-23 / no-pairing limits the real board has.

## The board model

esp32sim models the chip, not what is around it. `phantom-board.patch` adds the
Phantom's mainboard (`--board phantom`): TMC2209 drivers with their registers,
the CoreXY carriage and its stops, magnets, pieces, sensors, both board versions.
Its limits are listed at the top of `phantom.rs`. The register design is in
[TMC2209-MODEL.md](TMC2209-MODEL.md).

## Setup

```sh
git clone https://github.com/mikroverk/esp32sim      # next to this repository
cd esp32sim && git checkout df873fe
git apply ../openPhantom/sim/esp32sim/phantom-board.patch
cargo build --release && cargo test -p esp32 --lib phantom
tools/fetch-demo-assets.sh                           # the mask ROMs
```

## Use

```sh
# stock firmware from your own backup: a knight move, or a speed setting
sim/esp32sim/run-stock.sh /tmp/knight 29 b1-c3
sim/esp32sim/run-stock.sh /tmp/slow 22 --speed 1

# our firmware with its web page on http://127.0.0.1:8080/ ; BUILD= a motion build to move
BOARD=phantom,log=/tmp/ours.tl SIM_ARGS="--adc-raw 36=1900" sim/esp32sim/run-openphantom.sh
sim/esp32sim/timeline.py /tmp/ours.tl
```

Options of the board, joined with commas: `rev=1`, `fen=PLACEMENT`, `at=X/Y` (where
the carriage starts, mm), `wall=MM@SECONDS` (an obstacle in the way to the right from
that time on), `see=MM` (range of the sensors), `off=e2/DX/DY` (a piece beside the middle of its square, may be repeated),
`mute=SECONDS` (the drivers do not answer from then on), `log=FILE`.

To compare, name the second at which the same action starts in each log:

```sh
sim/esp32sim/compare.py /tmp/knight.tl@24 /tmp/ours.tl@17
```

One emulated second takes two to three real ones; several runs side by side are
fine. The backup and everything taken from it stay on your computer.

| File | Purpose |
|---|---|
| `run-stock.sh`, `run-openphantom.sh` | run one of the two firmwares |
| `ble_script.py` | Bluetooth commands for a speed and a move |
| `stock_symbols.py` | names the emulator needs to provide Bluetooth |
| `timeline.py` | readable log of motors, drivers, magnets, pieces |
| `compare.py` | the same action in two logs: settings, currents, times, speeds, positions |

## Next

Offer the board model to esp32sim.
