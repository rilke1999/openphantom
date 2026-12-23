# OpenPhantom: open firmware for the Phantom chessboard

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

OpenPhantom runs on the board itself. Plug it in, open `http://openphantom.local`, play.
No app, no account, no cloud. MIT licence.

## Playing

- **Against Simon**, the chess engine on the board itself. Move your pieces by hand, with a tap on the web
  page or typed in, `Nf3` or `Sf3`; the motors move his. Choose his strength, your colour and a chess clock under "New game".
- **A new game:** the motors put all pieces back, the taken ones too. If you do it by hand, the new game starts by itself.
- **Change sides** without turning the board: the motors carry every piece to the other end.
- **The king** trembles in check. Mated, he shakes and leaves the board.
- **Beeps** for a move that is not legal, and when the time is up.
- **Games are kept** on the board, about 120 of them. Download them from the page as PGN.
- **With the original Phantom app** instead: [Bluetooth mode](docs/BLUETOOTH.md), without web page and Simon. The app's show of famous games
  runs there too.

**Choosing the mode without a screen:** push pawns to the middle squares, then switch the board on.
Two side by side (d4 and e4) mean Bluetooth, all four (d4, e4, d5, e5) mean WiFi. The motors
take the pawns home afterwards.

## What it does

| | Status (2026-12-23) |
|---|---|
| Homing, moves, captures, castling by the board's motors | works on one real board, each tried a few times |
| Homes by itself at start | works on the real board, tried once |
| Pulls every piece to the middle of its square after homing | works on the real board, tried once: 28 of 32 pieces seen before, all 32 after, up to 3 mm off the middle; a correction is not tried yet |
| **Simon**, a chess engine on the board | plays on the real board; no complete game yet. Complete games in emulation |
| Chess clock, beeps, king in check and mated, change of sides by the motors, games as PGN | tested in emulation only |
| Choosing the mode with pawns on the middle squares | tested in emulation only |
| Web page and [REST API](docs/REST.md) over WiFi | works on the real board |
| [Bluetooth mode](docs/BLUETOOTH.md) for the original Phantom app | plays with the app and its Stockfish on the real board: a game of 11 moves each, all pieces put back afterwards. Pawn promotion and the show of famous games: built, tested in emulation only |
| WiFi setup from the phone, reset without a cable | works, see [REST.md](docs/REST.md#wifi-and-reset) |

> **The board moves by itself**: it homes about 7 seconds after it is switched on, then pulls
> every piece to the middle of its square, which takes about a minute. Keep your hands off meanwhile. Both can be
> switched off in the settings.

## Try it

1. **Back up your board first.** 4 MB over USB-C, no screwdriver. Only this copy brings the
   original firmware back: [how](openphantom/README.md#build--flash).
2. Build and flash: [openphantom/README.md](openphantom/README.md). The default build is **safe
   mode**: it reads the sensors and moves nothing. Start with that.
3. Read what to check before the motors are allowed to run:
   [docs/BRINGUP-AND-TESTING.md](docs/BRINGUP-AND-TESTING.md).

No board at hand, or careful with yours? The firmware also runs in an emulator with a model of
the board, motors and pieces included: [sim/esp32sim](sim/esp32sim/README.md).

## Where to find things

| | |
|---|---|
| [openphantom/](openphantom/README.md) | the firmware, its web page and its tests |
| [sim/esp32sim/](sim/esp32sim/README.md) | the emulated board, and the comparison with the original firmware |
| [docs/ROADMAP.md](docs/ROADMAP.md) | what is missing, and the goals in numbers |
| [docs/REST.md](docs/REST.md) | the WiFi interface |
| [docs/BLUETOOTH.md](docs/BLUETOOTH.md) | Bluetooth mode |
| [docs/API.md](docs/API.md), [docs/BLE-BEHAVIOUR.md](docs/BLE-BEHAVIOUR.md) | the original's Bluetooth protocol, and how the original behaves |
| [docs/ENGINE-API.md](docs/ENGINE-API.md) | plug in your own chess engine |
| [docs/HARDWARE-FINDINGS.md](docs/HARDWARE-FINDINGS.md) | pins, sensors, motors, mainboard versions |
| [docs/STOCK-FIRMWARE-FINDINGS.md](docs/STOCK-FIRMWARE-FINDINGS.md) | findings from the stock 3.x firmware |
| [docs/MEMORY-AND-RADIO.md](docs/MEMORY-AND-RADIO.md) | memory, and why WiFi and Bluetooth do not run together |

## Without new firmware

The stock firmware can be controlled over Bluetooth as it is: without pairing, by any program
that knows the [protocol](docs/API.md). The projects below do that. [tools/phantom_probe.py](tools/phantom_probe.py)
only reads: it shows the firmware version and what a board offers
(`uv run tools/phantom_probe.py --listen 60`).

## What else exists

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

## Not verified

- The original Kickstarter wording: the page refused automated access.
- Mainboard version 1: never tried.
- The points where sources disagree, listed in [docs/API.md](docs/API.md).
