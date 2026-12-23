# Phantom chessboard without the iOS app

> **⚠️ Experimental — and that's the whole point.** Flashing custom firmware
> replaces the manufacturer's software. If you try it, you quite possibly **void
> your warranty**, and you do it entirely at your own risk. But it's fun, and the
> board is *yours*.
>
> Phantom was sold as **open hardware with an open-source protocol** — the
> [Kickstarter campaign](https://www.kickstarter.com/projects/wondersubstance/phantom-the-most-advanced-chess-board-in-the-world)
> and its [FAQ](https://phantom-the-robotic-chessboard-made-of-real-wood.backerkit.com/faq)
> told backers the hardware *and* the software would be open source. Years later,
> that still hasn't arrived in any usable form. So we built it ourselves.
> **Free your Phantom.** 🔓♟️

> **Tested on one board only: mainboard version 2.** The Phantom exists with at
> least two mainboard versions that use some pins differently, and the wrong
> assignment can short an output. OpenPhantom recognises the version when it
> starts. On any other version it shows an **"untested"** warning on the web
> page, in the API status and on the USB console.
> Details: [docs/HARDWARE-FINDINGS.md](docs/HARDWARE-FINDINGS.md). What is missing and
> what comes next: [docs/ROADMAP.md](docs/ROADMAP.md).

Status 2026-12-23. Protocol reference: [docs/API.md](docs/API.md). Findings from the stock 3.x firmware: [docs/STOCK-FIRMWARE-FINDINGS.md](docs/STOCK-FIRMWARE-FINDINGS.md). **Custom-firmware plan (WiFi REST): [docs/CUSTOM-FIRMWARE.md](docs/CUSTOM-FIRMWARE.md).** Bring-up & testing vs stock: [docs/BRINGUP-AND-TESTING.md](docs/BRINGUP-AND-TESTING.md). Read-only probe: [tools/phantom_probe.py](tools/phantom_probe.py). Firmware images: [firmware/](firmware/).

**You very likely do not need the app, new firmware or a screwdriver.** The board is controlled over unprotected Bluetooth LE, the protocol is largely known, and two open-source projects already drive it. None of this has been tried on your board yet.

## What exists

| Item | Finding |
|---|---|
| Official firmware source | [phantomchessboard/Firmware](https://github.com/phantomchessboard/Firmware): one upload on 2025-07-24, version **0.1.6**, **no licence file** |
| Current firmware | **0.3.x**. No source, but the vendor's update server openly lists every build; images 0.0.6 → 0.3.4 are downloadable and checksum-verified. Saved in [firmware/](firmware/) |
| Official API document | None public. The Home Assistant project cites manufacturer protocol documents but does not redistribute them. The 0.3.x interface is now recovered from the stock 3.x firmware — see [docs/STOCK-FIRMWARE-FINDINGS.md](docs/STOCK-FIRMWARE-FINDINGS.md) |
| Older official code | [2023 snapshot](https://github.com/PhantomChess/PhantomChess) and [2021 prototypes](https://github.com/phantomchessboard); superseded |
| Python driver | [hopkira/phantom_chessboard](https://github.com/hopkira/phantom_chessboard) |
| Home Assistant | [luketadams/phantom-chess-ha](https://github.com/luketadams/phantom-chess-ha): Stockfish, Lichess, two-player recording |
| Browser and Android | [Chessconnect](https://chessconnect.de/phantom-boards/) lists Phantom support in desktop Chrome; an [official Android app](https://play.google.com/store/apps/details?id=com.phantomapp.flutter_ble_plus) also exists |

So the "open firmware" promise is partly met: real source was published, but it is outdated and, without a licence, not open source in the usual sense.

## Options

| | Option | Opening the board | Risk | Verdict |
|---|---|---|---|---|
| 1 | Control it from your Mac over Bluetooth with Python | No | Low | **Start here** |
| 2 | Home Assistant integration | No | Low | Good second step. Firmware 0.3.2+ needs an ESP32 as Bluetooth proxy (about $10) |
| 3 | Your own bridge (ESP32 or Mac) offering HTTP or MQTT | No | Low | The open API you were promised, built on option 1 |
| 4 | Flash the published 0.1.6 source | Maybe | **High** | Not now |

### Why not flash now

- 0.1.6 is a downgrade: older protocol, probably incompatible with the current app and both community projects.
- The 0.3.x image is not public, so **you could not go back** without first copying your board's flash.
- It drives motors and electromagnets, and hardware revisions may differ.

The source is usable, though. It does not compile as published on a Mac because of one misspelled include (`preferences.h` should be `Preferences.h`); with that corrected it builds to an 895 KB image, 68 % of its slot. Nothing was flashed.

## Firmware (findings from the stock 3.x firmware)

Full detail in [docs/STOCK-FIRMWARE-FINDINGS.md](docs/STOCK-FIRMWARE-FINDINGS.md). The headlines:

- **The chip is a classic ESP32** (Wi-Fi + Bluetooth in silicon), but the firmware **does not use Wi-Fi** — the Wi-Fi driver isn't even linked in. The board is BLE-only. Wi-Fi would need your own firmware.
- **Updates are not signature-checked.** The board accepts any valid ESP32 image over Bluetooth. Good for you (flash your own firmware, no case-opening), but it means anyone in Bluetooth range could reflash it — the link is unauthenticated.
- **Two extra characteristics in 0.3.2+** (`250e79ac-…`, `8214eea7-…`) are an on-board debug **log**, not needed for play.
- **The Linux/BlueZ write failure is not a firmware lock** — it's a 23-byte MTU issue on BlueZ. The command channel accepts 512-byte writes.

## USB-C — carries data (from the FCC internal photos)

The FCC internal photos for FCC ID **2BD3K-PHANTOM** (applicant Wonder Substance Inc, granted 2024-03-18, 2402–2480 MHz = Bluetooth only) show the mainboard. Findings:

- The MCU is an **ESP32-WROOM** module (PCB antenna, labelled "BT/WIFI ANT") — classic ESP32, matching the firmware.
- **A 16-pin SOIC sits immediately beside the USB-C connector**, in the exact spot and package of a **CH340-class USB-to-UART bridge**. So the USB-C is wired for **data (USB serial)**, not charge-only.
- **Power comes in through a separate barrel jack** next to it — the USB-C is a data/service port, not the power input.

**CONFIRMED on hardware (2026-12-23):** plugging the board into a Mac over USB-C enumerated `/dev/cu.usbserial-110`, a **CH340** bridge (USB `0x1A86:0x7523`). The ESP32 boots and streams its 115200 debug log over USB-C on USB power alone; a reset shows the full boot + calibration banner. So USB-C is a working **serial console** and the primary flash path. See [tools/serial-capture.md](tools/serial-capture.md) and [docs/OpenPhantom-Spec.md](docs/OpenPhantom-Spec.md). (esptool auto-reset into *download* mode — DTR/RTS timing — still to be confirmed for one-cable flashing.) The stock firmware accepts **no commands** over serial, so with stock firmware USB-C is good for logs, backup and flashing — control needs custom firmware ([OpenPhantom](docs/OpenPhantom-Spec.md)).

## Next steps

1. Close the Phantom app and switch the board on. **Do not accept a firmware update for now**: 0.3.2 and 0.3.3 made Linux access harder.
2. Run the probe in **Terminal.app** and allow Bluetooth when asked:
   `uv run phantom_probe.py --listen 60`
3. Move a pawn by hand while it listens. The saved JSON shows the firmware version, the protocol generation and any undocumented characteristics.
4. Plug in USB-C and do the check above.

## Not verified

- Everything on your physical board: firmware version, characteristics, behaviour.
- Whether 0.3.x accepts unsigned updates over Bluetooth, as the 0.1.6 source does.
- The points where sources disagree, listed in [docs/API.md](docs/API.md).
- The original Kickstarter wording: the page refused automated access.
