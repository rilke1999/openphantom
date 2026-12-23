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

## The gap we close: a TMC2209 device model

esp32sim models the SoC, not the devices on our board. With no TMC2209 on the
driver UART, the stock firmware's `test_connection()` and StallGuard reads get no
answer and driver init can stall. We add a **TMC2209 UART peripheral** (design in
[TMC2209-MODEL.md](TMC2209-MODEL.md)) that answers those reads, and later reports
StallGuard load from the step stream so sensorless homing completes. It is
generically useful, so we upstream it to esp32sim (MIT, welcomes peripherals).

## Setup

```sh
# 1. Build esp32sim (cloned outside this repo — it is a separate project)
git clone https://github.com/mikroverk/esp32sim
cd esp32sim && cargo build --release
tools/fetch-demo-assets.sh            # downloads the mask ROMs (not in the repo)

# 2. Extract the three images esp32sim needs from our stock backup
#    (writes to sim/esp32sim/stock/, which is gitignored — vendor binaries)
cd /path/to/openPhantom
sim/esp32sim/extract-stock-images.sh

# 3. Boot the stock firmware (classic ESP32)
esp32sim --chip esp32 \
    --bootloader sim/esp32sim/stock/bootloader.bin \
    --ptable     sim/esp32sim/stock/ptable.bin \
    --app        sim/esp32sim/stock/app.bin \
    --buslog stock-bus.txt --vcd stock.vcd --max-seconds 10
```

`stock/` holds vendor binaries sliced from the backup and is **never committed**.

## Status / next steps

1. ⏳ Build esp32sim, confirm the classic-ESP32 path boots a known-good image.
2. ⏳ Boot stock `0.3.4`; find exactly where driver init stalls without a TMC2209.
3. ⏳ Implement the TMC2209 peripheral ([TMC2209-MODEL.md](TMC2209-MODEL.md)).
4. ⏳ Capture stock's motor bus; run OpenPhantom the same way; build the diff.
