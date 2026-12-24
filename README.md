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

- **Against [Simon](https://github.com/Markus-Apfelbeck/retro-software/tree/main/simon)**, the chess engine on the board itself. Move your pieces by hand, with a tap on the web
  page or typed in, `Nf3` or `Sf3`; the motors move his. Choose his strength, your colour and a chess clock under "New game".
- **A new game:** the motors put all pieces back, the taken ones too. If you do it by hand, the new game starts by itself.
- **Practise endings:** eight of them, from the mate with the queen to the rook endings of Lucena and Philidor. Or set up any position by
  tapping on the page. The motors put the pieces there, and Simon plays the other side.
- **Two players**, at the board or on the web page, in another room for example. Nothing has to be set: the motors make
  the moves of whoever plays on the page, and the page shows what is moved by hand.
- **Your own program** over WiFi: choose "2 players", so that Simon keeps out of it, and make the moves with the
  [REST API](docs/REST.md). The API also works while you play against Simon.
- **Chess clock** with your own time: minutes for each side and seconds for every move.
- **Ask for a hint:** Simon shows the move he would play, says why, and who stands better.
- **Look through the game** move by move on the page; the real pieces stay where they are. One tap opens it on lichess.org.
- **Review the game:** when it is over, Simon marks inaccuracies, mistakes and blunders, shows what was better, and draws who stood better when.
- **A warning after a blunder**, if you want one: Simon beeps and waits, so that you can take the move back.
- **Offer a draw.** Simon decides by his position. If you allow it, he also resigns when he is lost.
- **Take back** a move: the motors put the pieces back, the taken ones too.
- **Replay a game:** drop a PGN file on the page, or choose one of eleven famous games or one of your own. The motors play it, as
  fast as you like, with pause and single steps.
- **Change sides** without turning the board: the motors carry every piece to the other end.
- **The king** trembles in check, and his square on the page turns red. Mated, he shakes and leaves the board.
- **Beeps** for a move that is not legal, and when the time is up.
- **Games are kept** on the board, about 120 of them. Open one on the page to look through it and review it, or download it as PGN, with the names of the players if you give them.
- **With the original Phantom app** instead: [Bluetooth mode](docs/BLUETOOTH.md), without web page and Simon. The app's show of famous games
  runs there too.

**Choosing the mode without a screen:** push pawns to the middle squares, then switch the board on.
Two side by side (d4 and e4) mean Bluetooth, all four (d4, e4, d5, e5) mean WiFi. The motors
take the pawns home afterwards.

## What it does

| | Status (2026-12-24) |
|---|---|
| Homing, moves, captures, castling by the board's motors | works on one real board, each tried a few times |
| Homes by itself at start | works on the real board, tried once |
| Pulls every piece to the middle of its square after homing | works on the real board, tried once: 28 of 32 pieces seen before, all 32 after, on average 1.7 mm off the middle |
| **Simon**, a chess engine on the board | plays on the real board; no complete game yet. Complete games in emulation |
| Chess clock | runs on the real board, one game with 15 minutes and 10 seconds a move. Time running out: tested in emulation only |
| Replaying a game | works on the real board, tried once: Morphy's game of 1858, 33 half-moves with 12 captures and castling in under three minutes, no error. A PGN of your own: tested in emulation only |
| Putting all pieces back after a game, the taken ones too | works on the real board since a correction, tried once: 12 taken pieces, 92 seconds, all 32 squares right |
| Hint, draw by agreement, looking through the game, review, warning after a blunder, endings | tested in emulation only |
| Beeps, king in check and mated, change of sides by the motors, games as PGN | tested in emulation only |
| Take back, fetching the piece for a promoted pawn | tested in emulation only |
| Choosing the mode with pawns on the middle squares | tested in emulation only |
| Web page and [REST API](docs/REST.md) over WiFi | works on the real board |
| [Bluetooth mode](docs/BLUETOOTH.md) for the original Phantom app | plays with the app and its Stockfish on the real board: a game of 11 moves each, all pieces put back afterwards. Pawn promotion and the show of famous games: built, tested in emulation only |
| WiFi setup from the phone, reset without a cable | works, see [REST.md](docs/REST.md#wifi-and-reset) |

> **The board moves by itself**: it homes about 7 seconds after it is switched on, then pulls
> every piece to the middle of its square, which takes about a minute. Keep your hands off meanwhile. Both can be
> switched off in the settings.

## The two APIs

| | WiFi API | Bluetooth API |
|---|---|---|
| **Reference** | **[docs/openapi.yaml](docs/openapi.yaml)**, OpenAPI 3.1. [Read it as a page](https://redocly.github.io/redoc/?url=https://raw.githubusercontent.com/rilke1999/openphantom/main/docs/openapi.yaml) | **[docs/BLUETOOTH-API.md](docs/BLUETOOTH-API.md)**, every message, with examples |
| What it is | our own: REST and a WebSocket for events | the legacy API of the original firmware 0.3.x, which the Phantom app speaks |
| Works with | OpenPhantom in WiFi mode | the original firmware, and OpenPhantom in [Bluetooth mode](docs/BLUETOOTH.md) |
| Rules of chess, engine, clock, archive | in the board | your program has to bring them |
| Example program | below | [examples/bluetooth_game.py](examples/bluetooth_game.py), 80 lines of Python |
| Background | [docs/REST.md](docs/REST.md) | [docs/BLE-BEHAVIOUR.md](docs/BLE-BEHAVIOUR.md) |

Whatever works over Bluetooth works over WiFi too: [which command is which](docs/BLUETOOTH-API.md#the-same-over-wifi).

**WiFi**, from any shell. The motors move real pieces:

```bash
B=http://openphantom.local/api/v1
post() { curl -s -X POST -H 'Content-Type: application/json' -d "$2" "$B$1"; echo; }

curl -s $B/status                                          # what is the board doing?
post /engine    '{"enabled": true, "side": "black", "settings": {"level": 5}}'
post /game/new  '{"clock": "10+5"}'                        # ten minutes each, five seconds a move
post /game/move '{"move": "Nf3"}'                          # the motors play it, then Simon answers
post /game/takeback '{}'                                   # and back again
post /show      '{"action": "start", "list": [1]}'         # replay Deep Blue - Kasparov
```

**Events** as they happen (`uv run --with websocket-client python`):

```python
import json, websocket
ws = websocket.create_connection("ws://openphantom.local/api/v1/events")
while True:
    e = json.loads(ws.recv())
    if e["type"] == "game": print(e)      # {'type': 'game', 'event': 'move', 'move': 'g1f3', 'by': 'hand'}
```

**Bluetooth**, the messages of one move. The first byte is binary, the rest is text:

```
board    03 "M 1 e2-e4"      the person has moved
you      03 "1"              the move counts
you      02 "M e7-e5 E"      your answer; the motors play it
board    0C                  done
```

```bash
uv run examples/bluetooth_game.py                          # you play White against a very simple opponent
```

## Try it

1. **Back up your board first.** 4 MB over USB-C, no screwdriver. Only this copy brings the
   original firmware back: [how](openphantom/README.md#build--flash).
2. Build and flash: [openphantom/README.md](openphantom/README.md). The default build is **safe
   mode**: it reads the sensors and moves nothing. Start with that.
3. Read what to check before the motors are allowed to run:
   [docs/BRINGUP-AND-TESTING.md](docs/BRINGUP-AND-TESTING.md).

No board at hand, or careful with yours? The firmware also runs in an emulator with a model of
the board, motors and pieces included: [sim/esp32sim](sim/esp32sim/README.md).

## The chess engine: Simon

**[github.com/Markus-Apfelbeck/retro-software, folder simon](https://github.com/Markus-Apfelbeck/retro-software/tree/main/simon)**

Simon is written for small devices without an operating system and by the author of this project, under the MIT licence too. It runs on the board's own
processor in 64 KB of memory, with an opening book, 20 levels and, since version 0.4, a small neural network that values the positions.
Errors in its play belong [there](https://github.com/Markus-Apfelbeck/retro-software/issues), everything about the board here.

## Where to find things

| | |
|---|---|
| [openphantom/](openphantom/README.md) | the firmware, its web page and its tests |
| [sim/esp32sim/](sim/esp32sim/README.md) | the emulated board, and the comparison with the original firmware |
| [docs/ROADMAP.md](docs/ROADMAP.md) | what is missing, and the goals in numbers |
| [docs/openapi.yaml](docs/openapi.yaml), [docs/REST.md](docs/REST.md) | the WiFi API: reference, and explanations |
| [docs/BLUETOOTH-API.md](docs/BLUETOOTH-API.md) | the Bluetooth API: reference with examples |
| [docs/BLUETOOTH.md](docs/BLUETOOTH.md) | OpenPhantom's Bluetooth mode, and how to change modes |
| [docs/API.md](docs/API.md), [docs/BLE-BEHAVIOUR.md](docs/BLE-BEHAVIOUR.md) | the original's Bluetooth protocol, and how the original behaves |
| [Simon](https://github.com/Markus-Apfelbeck/retro-software/tree/main/simon) | the chess engine, an open project of its own: source, documents and strength measurements. OpenPhantom contains version 0.5, see [openphantom/lib/simon](openphantom/lib/simon/README.md) |
| [docs/ENGINE-API.md](docs/ENGINE-API.md) | plug in your own chess engine |
| [docs/HARDWARE-FINDINGS.md](docs/HARDWARE-FINDINGS.md) | pins, sensors, motors, mainboard versions |
| [docs/STOCK-FIRMWARE-FINDINGS.md](docs/STOCK-FIRMWARE-FINDINGS.md) | findings from the stock 3.x firmware |
| [docs/MEMORY-AND-RADIO.md](docs/MEMORY-AND-RADIO.md) | memory, and why WiFi and Bluetooth do not run together |

## Without new firmware

The stock firmware can be controlled over Bluetooth as it is: without pairing, by any program
that knows the [protocol](docs/BLUETOOTH-API.md). The projects below do that. [tools/phantom_probe.py](tools/phantom_probe.py)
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
