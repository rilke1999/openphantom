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

**Installing, updating, going back to the original:** with the **[workbench](https://rilke1999.github.io/openphantom/workbench/)** ([how it works](docs/WORKBENCH.md)), a page in your browser that does it over the USB cable.
It saves a backup first if you like, and it also has a console, every request of the API, Bluetooth, and test scripts to put together by dragging.

## Playing

- **Against [Simon](https://github.com/Markus-Apfelbeck/retro-software/tree/main/simon)**, the chess engine on the board itself. Move your pieces by hand, with a tap on the web
  page or typed in, `Nf3` or `Sf3`; the motors move his. Choose his strength, your colour and a chess clock under "New game".
- **A piece put down carelessly** may stand where no sensor sees it. After 8 seconds the magnets look for it, on the likely squares first, and pull it to the middle.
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
- **Play on Lichess:** against anybody, a friend, a bot or the computer there. The motors make the other player's moves, you make yours by hand ([how](docs/LICHESS.md)).
- **Puzzles** from real games, 235 in four strengths: the motors set up the position, you find the moves by hand, wrong ones are taken back ([how](docs/PUZZLES.md)).
- **A game goes on after the board was switched off**, with its clock and the taken pieces.
- **Games are kept** on the board, about 120 of them. Open one on the page to look through it and review it, or download it as PGN, with the names of the players if you give them.
- **With the original Phantom app** instead: [Bluetooth mode](docs/BLUETOOTH.md), without web page and Simon. The app's show of famous games
  runs there too.

**Choosing the mode without a screen:** push pawns to the middle squares, then switch the board on.
Two side by side (d4 and e4) mean Bluetooth, all four (d4, e4, d5, e5) mean WiFi. The motors
take the pawns home afterwards.

## What it does

| | Status (2026-12-25). "Real board" is one board, mainboard version 2 |
|---|---|
| Homing, moves, captures, castling, en passant by the motors | works on the real board |
| Homes by itself at start, then pulls every piece to the middle of its square | works on the real board. A pawn 22 mm off its square, seen by no sensor, was found again |
| **Simon**, a chess engine on the board | works on the real board: a complete game with 27 moves, 16 captures, castling and checkmate, all 32 pieces put back afterwards in two minutes |
| Chess clock, time running out, draw, resigning, kept games | works on the real board, each tried once or twice |
| Hint, review, warning after a blunder, take back | works on the real board, tried once |
| A piece on a wrong square: the motors make no move until it is put right | new in 0.4.1, tested in emulation only |
| Simon thinks on your time: if you play what he expects, he answers at once | works on the real board since 0.4.2: in a game of 52 half-moves about a third of his answers came at once |
| For programs: a move sent twice is played once, and one program can [have the board for itself](docs/REST.md#game-and-engine) while others watch | works on the real board: one game of 52 half-moves with 13 captures to checkmate, two repeated and two late moves among them |
| Moves by hand: recognising them, a wrong one, putting it back | works on the real board, with the motors in the place of a hand |
| A piece put down where no sensor sees it: the magnets look for it | works on the real board, tried with a pawn and a bishop: found 19 and 30 seconds after they were put down, 8 of them waiting |
| Replaying a game, your own PGN too, with pause and single steps | works on the real board, tried twice |
| Setting up a position, fetching the queen for a promoted pawn | works on the real board, tried once: 28 pieces to the edge and back |
| Changing sides | works on the real board, tried once. A rook stuck at the edge on the way and had to be freed |
| King in check and mated | done by the motors in that game, but nobody watched it |
| Stop, and going on after it | works on the real board, tried twice |
| A false collision while braking | stopped version 0.3.1 twice in about 250 movements. 0.4.0 judges the end of braking more strictly; it runs on the real board, but has not made many movements yet |
| Choosing the mode with pawns on the middle squares | tested in emulation only |
| Web page and [REST API](docs/REST.md) over WiFi | works on the real board |
| **[Workbench](docs/WORKBENCH.md)**: install, back up and restore over USB, console, scripts | its code has installed 0.4.0 on the real board and used the API over the cable. Back up, restore, the way back and the page itself: tried with the emulated board only, not yet with a real board in Chrome |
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
processor in 64 KB of memory, with an opening book, 21 levels and, since version 0.4, a small neural network that values the positions.
At level 19 it has an Elo of 2395 ± 73 [among chess programs](https://challenge.calcsim.de/), after 500 games on the emulated board in December 2026. That is no rating among people.
Errors in its play belong [there](https://github.com/Markus-Apfelbeck/retro-software/issues), everything about the board here.

## Where to find things

| | |
|---|---|
| [openphantom/](openphantom/README.md) | the firmware, its web page and its tests |
| [sim/esp32sim/](sim/esp32sim/README.md) | the emulated board, and the comparison with the original firmware |
| [workbench/](workbench/), [docs/WORKBENCH.md](docs/WORKBENCH.md) | the page to install, repair and test a board from the browser |
| [docs/ROADMAP.md](docs/ROADMAP.md) | what is missing, and the goals in numbers |
| [docs/openapi.yaml](docs/openapi.yaml), [docs/REST.md](docs/REST.md) | the WiFi API: reference, and explanations |
| [docs/BLUETOOTH-API.md](docs/BLUETOOTH-API.md) | the Bluetooth API: reference with examples |
| [docs/BLUETOOTH.md](docs/BLUETOOTH.md) | OpenPhantom's Bluetooth mode, and how to change modes |
| [docs/API.md](docs/API.md), [docs/BLE-BEHAVIOUR.md](docs/BLE-BEHAVIOUR.md) | the original's Bluetooth protocol, and how the original behaves |
| [Simon](https://github.com/Markus-Apfelbeck/retro-software/tree/main/simon) | the chess engine, an open project of its own: source, documents and strength measurements. OpenPhantom contains version 0.6, see [openphantom/lib/simon](openphantom/lib/simon/README.md) |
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
| Current firmware | **0.3.x**. No source, but the vendor's update server openly lists every build; images 0.0.6 → 0.3.4 are downloadable and checksum-verified |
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
