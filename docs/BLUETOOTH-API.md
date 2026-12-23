# Phantom Bluetooth API

How a program talks to a Phantom chessboard over Bluetooth Low Energy: the interface of the original firmware 0.3.x, which the original
app uses, and which [OpenPhantom offers too](BLUETOOTH.md) in its Bluetooth mode. Unofficial: the maker has published no description of it.
Everything here was measured by running the original firmware 0.3.3 in an emulator, and the most important sequences were recorded
with the original app (4.1.2) on a real board.

**In a hurry?** [A complete program](#a-complete-program) of about 80 lines, or [the messages of a game](#the-messages-of-a-game).

| More | |
|---|---|
| [BLE-BEHAVIOUR.md](BLE-BEHAVIOUR.md) | the same measurements with timing and all odd cases |
| [API.md](API.md) | what others had found out before, with sources, and the older firmware 0.1.x |
| [openapi.yaml](openapi.yaml) | the WiFi API, which can do the same and knows the rules of chess |

> **The motors move real pieces**, and nothing asks for a password: whoever is in radio range can control the board.
> The board does **not know the rules of chess**. Your program has to.

## Connecting

1. Look for a device that advertises the service `fd31a840-22e7-11eb-adc1-0242ac120002`. Its name is `Phantom` and a number.
2. Connect. No pairing, no encryption. One program at a time: close the Phantom app first, the board stops advertising while somebody is connected.
3. Ask for an MTU of at least 185, better 255. A game start has 103 bytes, a report up to 252.
4. Subscribe to GAME, STATE and SELECT_MODE.

Always **write with response**. Values are ASCII text without a zero at the end. GAME and SCULPTURE messages begin with one **binary** byte, the
opcode, written here as two hex digits: `03 "1"` is the bytes `03 31`.

A write is never refused with an error. Whether something has happened is told by the notifications only.

## Characteristics

| Name | UUID | Can | Contents |
|---|---|---|---|
| **GAME** | `cc68a66e-3bfa-4614-a77f-f46954a4c103` | read, write, notify | [the game](#game-opcodes). Read: phase and [assistance flags](#assistance-flags), `4,1,1,1,1,0,0,1,0` |
| **STATE** | `acb6543c-92ca-11ee-b9d1-0242ac120002` | read, notify | [what the board is doing](#states), as text |
| **SELECT_MODE** | `c08d3691-e60f-4467-b2d0-4a4b7c72777e` | read, write, notify | [the mode](#modes) |
| SCULPTURE | `7eeaef37-1078-4462-9fcc-1a2a1152da45` | read, write, notify | [the show of famous games](#the-show-of-famous-games) |
| SPEED | `acb646cc-92ca-11ee-b9d1-0242ac120002` | read, write | `1` silent, `2` slow, `3` medium, `4` fast, `5` blitz |
| BATTERY | `7b204548-40c4-11eb-adc1-0242ac120002` | read, notify | `percent,external power,charging,full`, every 5 s: `100,1,0,1` |
| VERSION | `392d9e66-937a-11ee-b9d1-0242ac120002` | read | `0.3.3` |
| MATRIX | `1b034927-77e8-433e-ac4c-27302e5e853f` | read, notify | only in the show: the position after each half-move |
| DIAGNOSTIC | `1b034928-77e8-433e-ac4c-27302e5e853f` | read, notify | messages for people, such as how to put in the transport lock |
| SOUND | `acb64a32-92ca-11ee-b9d1-0242ac120002` | read, write | volume, `0` to `32`. OpenPhantom keeps the value but does not use it |
| SLIDE_DELAY | `b5a650ea-92ca-11ee-b9d1-0242ac120004` | read, write | ms, `0` to `1500`. OpenPhantom keeps the value but does not use it |

**Leave these alone** on the original firmware:

| UUID | Why |
|---|---|
| `b583ff00-b77a-42f5-a53f-a9bf4c291d80` | any write is a factory reset. Does nothing in OpenPhantom |
| `93601602-bbc2-4e53-95bd-a3ba326bc04b` | firmware update. Does nothing in OpenPhantom |
| `b5a650ea-92ca-11ee-b9d1-0242ac120002` | rotation; in the older firmware a write restarts the board |

## Modes

Write one of these to SELECT_MODE:

| Text | Does |
|---|---|
| `2` | play. Goes before a game start; also goes on with a game after `8` |
| `3` | leave the game; the pieces stay. During the show: put them back, then `HOME` |
| `1` | start [the show](#the-show-of-famous-games) |
| `7` | centre all pieces, about 50 s, then `HOME`. Notifies `3` at the end |
| `8` | find the zero point again, then `HOME`. Notifies `3` at the end |
| `0` | restart the board |
| `6` | park for transport. Not in OpenPhantom |
| `wifi` | **OpenPhantom only:** change to [WiFi mode](openapi.yaml); the board restarts |

## Positions

100 characters for the 10 x 10 places: the outer ring is the lane for taken pieces. `KQRBNP` are white, `kqrbnp` black, `.` is empty. The order
is **file by file**: ten places of the lane beside file a, then the files a to h, each as *lane, rank 8 to rank 1, lane*, then ten places
of the lane beside file h. The starting position, with line breaks only for reading:

```
..........
.rp....PR.
.np....PN.
.bp....PB.
.qp....PQ.
.kp....PK.
.bp....PB.
.np....PN.
.rp....PR.
..........
```

```python
def matrix(placement):                       # the first field of a FEN
    rows = ["".join("." * int(c) if c.isdigit() else c for c in r) for r in placement.split("/")]
    return "." * 10 + "".join("." + "".join(r[f] for r in rows) + "." for f in range(8)) + "." * 10
```

Sensor pictures have the same order, but there **`0` is a piece and `1` an empty place**.

## Moves

| Direction | Text | Example |
|---|---|---|
| from the board | `M 1 ` from, `-` or `x`, to | `M 1 e2-e4`, `M 1 e4xd5` |
| to the board | `M ` from, `-` or `x`, to, a space, **a third word** | `M e7-e5 E`, `M d5xe4 E`, `M a7-a8 Q` |

- The third word is `E`, or the letter of the piece a pawn becomes: `Q`, `R`, `B`, `N`. Without a third word the move is **not played but counts as played**.
- No number after `M` on the way to the board: `M 1 e7-e5 E` is not played either.
- Castling is the king's move, `M e1-g1 E`; the rook follows. En passant is `M e5xd6 E`; the pawn on d5 goes.
- A promoted pawn is exchanged by the magnet if such a piece lies in the lane. If not, it stays a pawn.

## GAME opcodes

### To the board

| Bytes | Name | Meaning |
|---|---|---|
| `00` + matrix + `,W` | start | start a game from this position. The letter is **the colour of the person at the board**, `W` or `B`. The motors bring the pieces there |
| `01` | end | end the game; the pieces go back to the starting position |
| `02 "M e7-e5 E"` | move | your program's move. Kept until it is the program's turn |
| `03 "1"` | yes | the person's move counts |
| `03 "2"` | no | it does not; the magnet takes the piece back |
| `03 "Q"` | yes, a promotion | the pawn becomes this piece: `Q`, `R`, `B`, `N` |
| `04 "M e2-e4 E"` | screen move | the person has moved on your screen: carry it out |
| `05 "2,FEN,1"` | take back | go to this position; `1` = the person is next, `0` = the program. The first number is not used |
| `07` | calibrate | find the zero point; the game goes on |
| `08` | sensors? | answered with `08` + 100 characters |
| `09 "1"` | sound | `1` check, `2` checkmate |
| `0A "1"` | side | who begins: `1` the person, `2` the program, `0` two people take turns. Counts only in the state `Waiting Side` |
| `0B "1,1,1,1,0,0,1,0"` | assistance | see [below](#assistance-flags) |
| `0D` | centre | pull all pieces to the middle of their squares, about 1.5 s each |
| `0E "FEN"` | resynchronise | the position is this one: the motors rearrange the pieces. The app calls it "reset detection" |

### From the board

| Bytes | Meaning |
|---|---|
| `03 "M 1 e2-e4"` | the person has moved. The board waits for your `03` |
| `06` + one binary byte | the phase: `00` home, `01` game is ending, `03` waiting for the side (again every 0.6 s), `04` side taken |
| `08 "CLEAN: Match.,,"` | the pieces stand as they should |
| `08 "ERROR: Chessboard and sensor matrix do not match.,"` + matrix + `,` + 100 sensors | they do not. Repeated every 5 s and at every change, until a person has put it right |
| `08` + 100 sensors | the answer to `08` |
| `0C` | the program's move is done. Not sent after `04` |

### Assistance flags

Eight digits `0` or `1`: castling, en passant, snap to centre, correct wrong moves, advanced capture, strict play, slide detection, jump to centre.
OpenPhantom keeps all of them and uses the fourth: with `0` a rejected move is not taken back by the magnet; the person has to do it.

## States

| STATE | Means |
|---|---|
| `Homing` | after switching on: finding the zero point |
| `Snapping Pieces` | centring the pieces |
| `HOME` | at rest, no game. Repeated every second |
| `Starting Game`, `Idle`, `Setting Up` | a game start; the pieces go to their squares |
| `Waiting Side` | send `0A` now |
| `Board Playing` | the person at the board is to move |
| `BLE Playing` | your program is to move |
| `Managing Mismatch` | the pieces do not stand as they should |
| `Calibrating`, `Snap to Center`, `Recalibration` | after `07`, `0D` or mode 7, mode 8 |
| `Ending Game` | the pieces go back |
| `Running`, `Paused` | the show, see below |
| `P e4-e2` | a piece is being carried: which one, from, to. `?` is the lane: `n f6-?6` |

## The messages of a game

The person plays White at the board, the program Black. `>` is written by you, `<` is notified by the board.

```
> SELECT_MODE  "2"
> GAME         00 "...........rp....PR..np....PN..bp....PB..qp....PQ..kp....PK..bp....PB..np....PN..rp....PR...........,W"
< STATE        "Starting Game", "Idle", "Setting Up"
< GAME         08 "CLEAN: Match.,,"
< GAME         0C
< GAME         06 03
< STATE        "Waiting Side"
> GAME         0A "1"                         the person begins
< GAME         06 04
< STATE        "Board Playing"

< GAME         03 "M 1 e2-e4"                 the person has moved; check the rules
> GAME         03 "1"                         yes
< STATE        "BLE Playing"
> GAME         02 "M e7-e5 E"                 the program's answer
< GAME         08 "CLEAN: Match.,,"
< GAME         0C                             about 3 s later: done
< STATE        "Board Playing"

> GAME         01                             the end
< STATE        "Ending Game"
< STATE        "P e4-e2", "p e5-e7"
< GAME         06 00
< STATE        "HOME"
```

### More examples

**A move that is not allowed.** The magnet takes it back:

```
< GAME  03 "M 1 e2-e5"
> GAME  03 "2"
< STATE "Managing Mismatch", "P e5-e2", "Snapping Pieces"
< GAME  08 "CLEAN: Match.,,"
< STATE "Board Playing"
```

**The person moves on the screen of your program**, exactly as the original app does it:

```
> GAME  03 "1"
> GAME  04 "M f2-f4 E"
> GAME  0A "2"
> GAME  02 "M e7-e6 E"
< GAME  06 04
< GAME  08 "CLEAN: Match.,,"                  f2-f4 is done
< STATE "BLE Playing"
< GAME  08 "CLEAN: Match.,,", 0C              e7-e6 is done
< STATE "Board Playing"
```

**Promotion.** By the person, then by the program:

```
< GAME  03 "M 1 a7-a8"                        > GAME  02 "M h2-h1 Q"
> GAME  03 "Q"                                < GAME  08 "CLEAN: Match.,,", 0C
< STATE "BLE Playing"                         < STATE "Board Playing"
```

**Take back** the last two half-moves; the person is next:

```
> GAME  05 "2,rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1,1"
< STATE "Idle", "Setting Up", "P e4-e2", "p e5-e7"
< GAME  08 "CLEAN: Match.,,", 0C, 06 04
< STATE "Board Playing"
```

**What do the sensors see?**

```
> GAME  08
< GAME  08 "1111111111100111100110011110011001111001100111100110011110011001111001100111100110011110011111111111"
```

**Losing the connection** does not end a game. Connect again, subscribe, read STATE, and go on. OpenPhantom then repeats a move of the person that
still waits for its `03`; the original does not.

## The show of famous games

The board plays eleven famous games by itself. The moves are in the firmware; you only send numbers, `1` to `11`. Everything goes through SCULPTURE:

| Bytes | Meaning | Notified |
|---|---|---|
| `00` | settings? | `00 "repeat,seconds,autoplay,sounds"`, at first `1,0,1,1` |
| `01`, `02` | go on, pause | only STATE, and with the texts swapped: `Running` on pause, `Paused` when it goes on |
| `05 "2"` | go to this place in the list, from `0` | `01 "1,2"` when the game has changed |
| `06 "1"` | repeat: `0` stop after the list, `1` begin again, `2` the same game | |
| `07 "3"` | seconds between two moves | |
| `08 "1"` | go on with the next game by itself | |
| `09` | list? | `09 02 "1-2-3"` |
| `09 02 "3,1-2-3"` | set the list; the first number is its length. `09 01 "..."` if more follows | |
| `0A "1"` | while paused: `1` one half-move on, `0` one back | |
| `0B` | games of your own? Only in the original | `0B 02 "201-202"` |

```
> SCULPTURE    09 02 "2,1-7"                  Deep Blue - Kasparov, then Morphy's opera game
> SCULPTURE    01
> SELECT_MODE  "1"
< STATE        "Snapping Pieces"              all pieces are centred first
< STATE        "Running"
< GAME         08 "CLEAN: Match.," + matrix + "," + sensors      after every half-move, on MATRIX too
> SELECT_MODE  "3"                            the end; the pieces go back
< STATE        "HOME"
```

## A complete program

Plays the first legal move it finds against the person at the board, who has White. It is [examples/bluetooth_game.py](../examples/bluetooth_game.py);
with [uv](https://docs.astral.sh/uv/) it runs without installing anything else:

```bash
uv run examples/bluetooth_game.py
```

```python
"""You play White on a Phantom chessboard, this program answers. Ctrl-C ends the game. THE MOTORS MOVE PIECES."""
import asyncio
import chess
from bleak import BleakClient, BleakScanner

SERVICE = "fd31a840-22e7-11eb-adc1-0242ac120002"
GAME = "cc68a66e-3bfa-4614-a77f-f46954a4c103"
STATE = "acb6543c-92ca-11ee-b9d1-0242ac120002"
SELECT_MODE = "c08d3691-e60f-4467-b2d0-4a4b7c72777e"


def matrix(board):
    rows = ["".join("." * int(c) if c.isdigit() else c for c in r) for r in board.board_fen().split("/")]
    return "." * 10 + "".join("." + "".join(r[f] for r in rows) + "." for f in range(8)) + "." * 10


def move_text(board, m):
    sign = "x" if board.is_capture(m) else "-"
    last = chess.piece_symbol(m.promotion).upper() if m.promotion else "E"
    return f"M {chess.square_name(m.from_square)}{sign}{chess.square_name(m.to_square)} {last}"


async def main():
    device = await BleakScanner.find_device_by_filter(lambda d, a: SERVICE in a.service_uuids, timeout=20)
    if not device:
        raise SystemExit("No Phantom found. Is it on, and the Phantom app closed?")
    async with BleakClient(device) as board:
        states, moves = asyncio.Queue(), asyncio.Queue()

        def on_game(_, data):
            if data[0] == 0x03:                                    # the person has moved: "M 1 e2-e4"
                moves.put_nowait(data[1:].decode())

        async def send(opcode, text=""):
            await board.write_gatt_char(GAME, bytes([opcode]) + text.encode(), response=True)

        async def wait_for(state):
            while (await states.get()) != state:
                pass

        await board.start_notify(STATE, lambda _, data: states.put_nowait(data.decode()))
        await board.start_notify(GAME, on_game)
        game = chess.Board()
        await board.write_gatt_char(SELECT_MODE, b"2", response=True)
        await send(0x00, matrix(game) + ",W")                      # the person has White
        await wait_for("Waiting Side")
        await send(0x0A, "1")                                      # and begins
        print("Your move, on the board")
        try:
            while not game.is_game_over():
                text = (await moves.get())[4:]
                m = chess.Move.from_uci(text[:2] + text[3:5])
                if game.piece_type_at(m.from_square) == chess.PAWN and text[4] == "8":
                    m.promotion = chess.QUEEN
                if m not in game.legal_moves:
                    print(text, "is not allowed")
                    await send(0x03, "2")                          # the magnet takes it back
                    continue
                await send(0x03, "Q" if m.promotion else "1")
                print("You:", game.san(m))
                game.push(m)
                if game.is_game_over():
                    break
                answer = next(iter(game.legal_moves))              # put your engine here
                print("Board:", game.san(answer))
                while not states.empty():
                    states.get_nowait()
                await send(0x02, move_text(game, answer))
                game.push(answer)
                await wait_for("Board Playing")
            print("Result:", game.result())
        finally:
            await send(0x01)                                       # the pieces go back


if __name__ == "__main__":
    asyncio.run(main())
```

## The same over WiFi

OpenPhantom's [WiFi API](openapi.yaml) can do everything above, and there the board itself knows the rules, has an engine, a clock and an archive.

| Bluetooth | WiFi |
|---|---|
| `00` start, `0E` resynchronise | `POST /game/new` `{fen?, tidy?}` |
| `01` end | `POST /game/new`, or `POST /game/resign` |
| `02`, `04` moves, promotion | `POST /game/move` `{move}` |
| `03` the person's move, yes or no | done by the board. Event `game` with `move` or `wrong_move`; the setting `correct` puts wrong ones back |
| `03 "N"` promotion by hand | setting `promote` |
| `05` take back | `POST /game/takeback` `{moves?}` |
| `07`, mode `8` | `POST /home` |
| `0D`, mode `7` | `POST /centre` |
| `08`, MATRIX | `GET /board`, event `board` |
| `09` sound, SOUND | `POST /sound`, setting `sound` |
| `0A` side | `POST /engine` `{enabled, side}` |
| STATE, `0C` | events `motion`, `game`; `GET /status`, `GET /game` |
| SCULPTURE, mode `1` | `GET` and `POST /show`; your own games with `POST /show/pgn` |
| SPEED, BATTERY, VERSION | `POST /speed`, `GET /status` |
| mode `0`, `wifi` | `POST /restart`, `POST /radio` |
