# How the original firmware behaves over Bluetooth

Findings from the stock 3.x firmware (it calls itself `0.3.3`), run on the emulated
board (`sim/esp32sim`). It goes beyond [API.md](API.md), which has the message formats.
The test cases for all this: `sim/esp32sim/ble_cases.py`.

**[S]** seen in a run. **[C]** from the source of a client only. **[?]** unknown.
Times are emulated seconds. "Notify" always means: to a client that has subscribed.

## Radio and link

- Advertises the service `fd31a840-22e7-11eb-adc1-0242ac120002` and the name `Phantom <number>`
  about 0.7 s after power on, before homing. A client can connect, read and write at once. [S]
- MTU: the board answers a request for 512 with **255**. [S]
- Without an MTU exchange (23 bytes) a game start still works as a long write in parts (prepare, then execute). [S]
  The same bytes in one packet that is too long for the MTU get no answer, not even an error.
- No pairing, no encryption. [S] Reads and writes without them succeed.
- After a write, the notifications it causes often arrive **before** the write response. [S]

## Characteristics

R read, W write with response, N notify. Every N has a `2902` descriptor and no other. There are
no `2901` texts. Handles are of this one image: find them by UUID. [S]

| Name | UUID | Handle | Can | Read at rest, exact bytes as text |
|---|---|---|---|---|
| VERSION | `392d9e66-937a-11ee-b9d1-0242ac120002` | 0x10 | R W | `0.3.3` |
| SELECT_MODE | `c08d3691-e60f-4467-b2d0-4a4b7c72777e` | 0x12 | R W N | `3`; the last value written, or `3` after a game's end |
| STATE | `acb6543c-92ca-11ee-b9d1-0242ac120002` | 0x15 | R W N | `Homing`, `Snapping Pieces`, `HOME`, ... |
| SPEED | `acb646cc-92ca-11ee-b9d1-0242ac120002` | 0x18 | R W | `4` |
| SOUND | `acb64a32-92ca-11ee-b9d1-0242ac120002` | 0x1a | R W | `32,11110,0` until something is written, then that |
| rotation | `b5a650ea-92ca-11ee-b9d1-0242ac120002` | 0x1c | R W N | `0`; a read also notifies. Do not write |
| BATTERY | `7b204548-40c4-11eb-adc1-0242ac120002` | 0x1f | R N | `-` in the first seconds, then `50,1,1,1` |
| factory reset | `b583ff00-b77a-42f5-a53f-a9bf4c291d80` | 0x22 | W N | not readable. Do not write |
| MATRIX | `1b034927-77e8-433e-ac4c-27302e5e853f` | 0x25 | R N | empty |
| DIAG | `1b034928-77e8-433e-ac4c-27302e5e853f` | 0x28 | R N | empty |
| update | `93601602-bbc2-4e53-95bd-a3ba326bc04b` | 0x2b | R W N | one byte `00`. Do not write |
| voice | `3e42feb6-7c91-4e17-a1ed-31b51840613f` | 0x2e | R W | empty |
| playlist | `4f1c9720-939a-11ee-b9d1-0242ac120002` | 0x30 | R W N | a read notifies `START`, `1-2-3`, `END`, then answers empty |
| playlist database | `a00125d2-cf9e-494a-b834-6dad6360729c` | 0x33 | R W N | empty |
| playlist sync | `ea41f202-d149-4a1d-80a7-09b4a613be7f` | 0x36 | R W N | empty |
| playlist delete | `855fce26-94df-4b3f-b5a8-735a85d220fe` | 0x39 | W N | not readable |
| GAME | `cc68a66e-3bfa-4614-a77f-f46954a4c103` | 0x3c | R W N | `0,1,1,1,1,0,0,1,0` |
| SCULPTURE | `7eeaef37-1078-4462-9fcc-1a2a1152da45` | 0x3f | R W N | empty; subscribing notifies `01` + `0,1` and `00` + `1,0,1,1` |
| LOG | `250e79ac-f0d7-43cc-ad6a-63544b5c6663` | 0x42 | R W N | empty; subscribing notifies one byte `00` |
| LOG control | `8214eea7-9748-4b70-809b-5a45b6096ccc` | 0x45 | R W | `0` |
| SLIDE_DELAY | `b5a650ea-92ca-11ee-b9d1-0242ac120004` | 0x47 | R W | `250` |

- **GAME can be read**: a decimal number for the phase, a comma, and the eight assistance flags as they
  were last written (default `1,1,1,1,0,0,1,0`). Phases seen: `0` home, `3` waiting for the side, `4` playing
  (whoever's turn it is), `6` putting a mismatch right, `7` centring after `0D`, `8` after `05`, `9` start received,
  `10` after `0E`.
- BATTERY is notified every 5 s, changed or not: `percent,wall,charging,done`. [S]

## From power on to HOME [S]

| Time | STATE |
|---|---|
| before 15 s | `Homing` (no notification: it is there from the start) |
| 14.90 | an **empty** text |
| 14.92 | `Snapping Pieces`: goes over the squares and centres the pieces. About 50 s |
| 66 | `HOME`, and again **every second** as long as the board stays home |

A write of `2` to SELECT_MODE and a game start during `Snapping Pieces` are obeyed at once.

## A game [S]

What is notified, in this order. Position already on the board, so nothing had to move:

| Client writes | Then notified |
|---|---|
| SELECT_MODE `2` | nothing at once |
| GAME `00` matrix `,W` | SELECT_MODE `2`; STATE `Starting Game`; 0.35 s later STATE `Idle`, STATE `Setting Up`, GAME `08` + `CLEAN: Match.,,`, GAME `0C`, GAME `06 03`, STATE `Waiting Side`, GAME `06 03` (again 0.6 s later) |
| GAME `0A` `1` | GAME `06 04`, then the write response; 0.15 s later STATE `Board Playing` |
| (hand moves e2 to e4) | GAME `03` + `M 1 e2-e4`, 0.3 s after the piece stands. STATE stays |
| GAME `03` `1` | STATE `BLE Playing`, before the write response. No `06` |
| GAME `02` + `M e7-e5 E` | nothing while it moves; at the end (3 s) GAME `08` + `CLEAN: Match.,,`, GAME `0C`, STATE `Board Playing`, in this order |
| GAME `01` | STATE `Ending Game`, GAME `06 01`; the pieces go back to the start position, each announced on STATE as piece, from, to: `P e4-e2`, `p e5-e7`; then GAME `06 00`, STATE `Idle`, SELECT_MODE `3`, STATE `Ending Game`, STATE `HOME` |

- The byte after `06` is **binary**, not a digit: a phase as above. `00` home, `01` ending, `03` waiting for the
  side, `04` side taken.
- **`06 03` is repeated every 0.6 s** for as long as the board waits for the side.
- `CLEAN: Match.` is followed by **two commas and nothing**: no pieces and no sensor bits. MATRIX stayed
  empty and silent in games, in a mismatch too. Only the show uses it.
- `Board Playing` after an app's move comes last, after `08` and `0C`.
- If pieces must be moved for the start, each is announced on STATE before the carriage takes it
  (`N g1-f3`). About 2 s a piece. A square in the lane at the rim has `?` for the file or rank: `B f1-f?`.
- A start may be sent before homing is done: STATE `Starting Game` at once, the rest after homing, and the
  centring is left out.

### Whose turn, which colour [S]

- **The letter after the matrix is the colour of the hand's side**, `W` or `B`. The board looks at the colour of the
  piece the hand moved. If it is the wrong one, the board does not send `03` but puts the piece back by itself:
  STATE `Managing Mismatch`, `p e5-e7`, `Snapping Pieces`, GAME `08 CLEAN: Match.,,`, STATE `Board Playing`.
  So `,W` with side `2` means that nobody can move black. A program that plays white needs `,B`.
- Side `0` (two people): after `03 1` STATE is `Board Playing` again, and the colours alternate. A rejected
  move does not change the turn.
- Every other side value (`7`, `x`) and an empty one get `06 04`; `7` acted like `2`.
- `0A` counts only in `Waiting Side`. During a game it gets `06 04` and changes nothing.

### Moves by hand [S]

| Hand | Client gets |
|---|---|
| normal, also against the rules of chess (a2 to a5) | `03` + `M 1 a2-a5` |
| captures (own piece in the hand, other piece taken off) | `03` + `M 1 e5xd4` |
| castling | one message, `03` + `M 1 e8-g8`, as soon as the king stands. After `03 1` **the magnet brings the rook** (2 to 3 s), then STATE `BLE Playing`. The rook may also have been moved by hand meanwhile |
| a pawn to the last rank | `03` + `M 1 a7-a8`. The app answers with the piece instead of `1`, see "Promotion" |
| a piece lifted and put back on its square | no GAME message; STATE `Managing Mismatch` and at once `Board Playing` |
| a piece about 17 mm off the middle of its square | nothing: no sensor sees it, the board waits |
| a second piece moved while the first waits for its verdict | nothing |
| something the sensors cannot make a move of (queen put on the enemy king) | see "Mismatch" |

- **`03 2`, reject**: STATE `Managing Mismatch`, STATE `P e4-e2`, the magnet takes the piece back (2 s), STATE
  `Snapping Pieces`, GAME `08 CLEAN: Match.,,`, STATE `Board Playing`. No `06`, no `0C`. The hand can move again.
- **The verdict is exactly `1`**, or the letter of a piece (see "Promotion"). `1` with a space, `M 1`, the move itself or a byte `01` are not taken as a yes, and the
  board goes on waiting. An app's move that came first is played after the `1`.
- **A verdict that comes when nothing was asked is kept** and used for the next hand move. After an early `03 1` the
  board sends `03 M 1 e2-e4` and STATE `BLE Playing` in the same moment; after an early `03 2` it sends the move and
  takes the piece back at once. If several came early, the last one counts.

### Moves by the app [S]

- `02` works for normal moves, captures (the captured piece goes to the lane first), en passant (`M e5xd6 E`, the
  pawn on d5 goes) and castling as the king's move (`M e1-c1 E`, the rook follows). One `08`, `0C` and STATE for the
  whole.
- With `E` a pawn that reaches the last rank stays a pawn. For another piece see "Promotion".
- The piece's colour and the rules do not matter: `M d6-d5 E` with an enemy pawn was carried out.
- **`02` in any phase of a game is kept in a queue and carried out when it is the app's turn.** Two moves sent in
  `Board Playing` were played one after the other, each after the next `BLE Playing`. A new start empties the queue.
- A `02` sent while a move is running waits in the same queue: it is not played when that move ends (then it is the
  hand's turn) but after the next accepted hand move.

### Moves on the phone's screen: opcode `04`

The player may also move on the screen of the phone. The app then sends the player's own move for the board to carry out.
Nobody had described this command. Recorded between the original app (version not noted) and our board
on 2026-12-23, game against its Stockfish, hand's side `1`, all within 0.2 s:

```
GAME 03 "1"            yes to the player's move
GAME 04 "M f2-f4 E"    the player's move, to be carried out
GAME 0a "2"            now the app plays; answered with 06 04
GAME 02 "M e7-e6 E"    Stockfish's answer
```

What the original does with it, in the emulator [S]. Ours does the same, and with it the app's game runs on the real board:

- The magnet plays the move, then GAME `08 CLEAN: Match.,,` and STATE `BLE Playing`. **No `0C`.** Then comes the
  move of `02` with its `08`, `0C` and `Board Playing`.
- Captures and castling work as with `02`. The form of the text is the same.
- It counts for the hand's side and has a queue of its own: sent in `BLE Playing`, it waits until `Board Playing`.
- `03 1` is not needed. It is used up by the move: the next move by hand is reported and waits for a new `03 1`.
- A move from an empty square is not played but counts: STATE `BLE Playing` at once, without `08`.

A board that ignores `04` looks as if it did not play the app's moves at all: it still waits for the hand, and
the `02` stays in the queue. "Reset detection" in the app's menu then sends `0E` with the FEN of the app, followed by `,W`, and
the pieces are carried there.

### Promotion [S]

The board brings the new piece from the lane, if one of that kind lies there; the pawn goes to the lane.

| Who | Messages |
|---|---|
| Hand, a7 to a8 | board: `03 M 1 a7-a8`; app: **`03 Q`** (or `R`, `B`, `N`, small letters too) instead of `03 1`; the pieces are exchanged, then STATE `BLE Playing` |
| App | `02 M a7-a8 Q`, `02 M a7xb8 Q`; then `08`, `0C`, `Board Playing` as usual |
| Screen of the phone | `04 M a7-a8 Q`, ends like every `04` without `0C` |
| No such piece on the lane | the move counts, the pawn stays where it is |

### Mismatch [S]

When the sensors do not fit and the board cannot repair it (or auto-correct, the fourth flag, is off):

- STATE `Managing Mismatch`, `Snapping Pieces`; the phase is `6`.
- GAME `08` + `ERROR: Chessboard and sensor matrix do not match.,` + 100 pieces (what should stand) + `,` + 100 sensor
  characters, **every 5 s and at every change of a sensor**. Same order as the matrix. **`0` is a piece, `1` is an
  empty square.** The notification is 252 bytes, more than an MTU of 185 carries.
- It waits for the hand. App moves and verdicts are not carried out in this phase. As soon as the sensors fit: GAME
  `08 CLEAN: Match.,,` and the state from before (`Board Playing`).
- With auto-correct off, `03 2` leads here: the player must put the piece back.
- If the board believes in pieces that are not there at all at a game start, STATE alternates between `Setting Up`
  and `Managing Mismatch` hundreds of times a second and does not end. Do not copy this.

## Other commands during a game [S]

| Write | Notified |
|---|---|
| `05` `n,FEN,1` or `,0` | STATE `Idle`, `Setting Up`, one text per piece to move, GAME `08 CLEAN`, `0C`, `06 04`, then `Board Playing` for `1`, `BLE Playing` for `0`. The number is not used. |
| `05` with rubbish | the same, with the position and side it had |
| `07` | STATE `Calibrating`, `Homing`, after 14 s an empty text, 3.6 s later the state from before. The game goes on |
| `09 1`, `09 2` | nothing |
| SELECT_MODE `2` | nothing, the game goes on |
| SELECT_MODE `3` | STATE `HOME` at once, then every second. The pieces stay where they are; the phase in GAME stays `4` |
| SELECT_MODE `8` | STATE `Recalibration`, `Homing`, then SELECT_MODE `3` and `HOME`; SELECT_MODE `2` goes on with the game |
| `08` without anything | `08` + 100 characters, what the sensors see: `0` is a piece, order as in the matrix. The app asks this now and then |
| GAME `01` during an app's move that has just begun | the move is not played; the pieces go back as usual |
| GAME `01` at home | nothing: no `06` |
| `0D` | STATE `Snap to Center`, `Snapping Pieces`; takes about 1.5 s for each piece |
| `0E` + placement | STATE `Idle`, `Setting Up`, then **it moves the pieces** to that position, one text for each, GAME `08 CLEAN`, `0C`, STATE `Waiting Side`, 0.1 s later `Board Playing`. No `06` |
| `0B` + flags | nothing |

## The app's menu [S]

| SELECT_MODE | At HOME |
|---|---|
| `7` | centre all pieces: STATE `Snap to Center`, `Snapping Pieces`, after 51 s SELECT_MODE `3`, `HOME` |
| `8` | find the zero point again: STATE `Recalibration`, `Homing`, after 15 s an empty text, then SELECT_MODE `3`, `HOME` |
| `6` | park for transport: STATE `Lock Position`, `Homing`, then a request on DIAG to put in the lock and switch off |
| `5` | nothing, but `HOME` is not repeated any more |

## The show of famous games ("sculpture") [S]

SELECT_MODE `1` starts it, `3` ends it. The board plays both sides. The games are in the firmware; the app only sends
their numbers, `1` to `11`. Everything else goes through SCULPTURE, whose first byte is an opcode:

| Opcode | Sent to the board | Notified |
|---|---|---|
| `00` | nothing: ask for the settings | `00` + `repeat,seconds,autoplay,sounds`, at first `1,0,1,1` |
| `01`, `02` | go on, pause | nothing here, see below |
| `05` | position in the list, from `0` | when it has changed games: `01` + `1,position` |
| `06` | repeat: `0` stop after the list, `1` the whole list, `2` the same game | |
| `07` | seconds between two moves | |
| `08` | `1`: go on with the next game by itself | |
| `09` | nothing: ask for the list | `09 02` + `1-2-3` |
| `09 02` | `11,1-2-3-4-5-6-7-8-9-10-11`: set the list, with its length. `09 01` if more follows | |
| `0A` | while paused: `1` one move on, `0` one back | |
| `0B` | nothing: ask for games the app has uploaded | `0B 02` + their numbers, from 201 |
| `0C` | beep in check | |

`01` + `runs,position` tells whether the show runs, and where in the list. It also comes on subscribing.

What the app sends when somebody presses play: `09 02 11,1-2-...-11`, `01`, SELECT_MODE `1`, `05 1` (the position).

| Then | Notified |
|---|---|
| at once | STATE `Snapping Pieces`; all pieces are centred, 51 s |
| start | GAME `08` and MATRIX, both `CLEAN: Match.,` + 100 pieces + `,` + more; STATE `Running` |
| after each half-move | GAME `08` and MATRIX again. No `0C` |
| pause | the move is finished; STATE **`Running`** |
| go on | STATE **`Paused`**. The two texts are swapped, the original tells the state it leaves |
| another game, or the next one | STATE `Setting Up`; the pieces go back, GAME `08` and MATRIX after each; SCULPTURE `01 1,position` (twice if the game was over); STATE `Running` |
| the game is over, autoplay off | SCULPTURE `01 0,position`, fifty times a second. Do not copy that |
| SELECT_MODE `3` | the same tidying, SCULPTURE `01 0,next position` twice, STATE `HOME` |
| GAME `00`, a normal game | tidying, then the start as usual |

## Game start with a bad matrix [S]

| Write | Effect |
|---|---|
| fewer than 100 characters | **taken as it is, the rest counts as empty**: the pieces of the missing files are carried to the lane |
| 104 characters | the first 100 count, as usual |
| no `,W` | accepted |
| `,X` | accepted |
| a letter that is no piece (`Z`) | accepted; the piece there is moved away, then a mismatch that never ends |
| a new start during a game | accepted in every phase: STATE `Starting Game` at once, then the pieces go to the new position, then `Waiting Side`. A move that is under way is finished first, with its `08`, `0C` and `Board Playing` |

## Bad moves from the app [S]

| `02` with | Effect |
|---|---|
| a move from an empty square; `hello` | no motion. GAME `0C`, STATE `Board Playing` at once, without `08`: as if it had been played |
| `M e2-e4`, also with only a space after it | the same: **not played**. A third word is needed |
| `M e2-e4 E`, `e`, `S`, `P`, `1`, `Engine`, `E extra` | played. The third word is `E`, or the piece a pawn becomes; others are searched for on the lane and not found |
| `M 1 e2-e4 E` (also `0`, `12`, `M1`), `M P e2-e4 E`, `M Pe2-e4 E`, two spaces between the words | not played. The number belongs only to the board's own message `03` |
| `e2-e4 E` without `M`; `M e2xe4 E` onto an empty square | not played |
| nothing after the opcode | nothing at all; still `BLE Playing` |
| `M b1-b9 E` | the piece is carried to the lane; ends like a normal move |

## Losing the link [S]

- The board advertises again and a client can come back.
- **The game goes on.** A move that is under way is finished. After 8 s without a client and a new connection, STATE
  still read `Board Playing` and GAME phase `4`. Nothing is sent on connecting: read STATE.
- A hand move that waited for its verdict still takes it after the reconnection.
- **A hand move made while no client is connected is lost for the client**: it is not notified again. But the board
  still holds it: `03 1` after the reconnection made STATE `BLE Playing`.
- Subscriptions are gone after a reconnection.

## Wrong input

**No write is refused with an ATT error.** Every write below got a normal write response. [S]

At home:

| Write | Effect |
|---|---|
| GAME, unknown opcode `63`; empty write; `02` with a move; `03`, `03 1`; `05` alone; `0E` alone; `09 1`; `09` alone; `04 x` | none that a client sees |
| GAME `0A 1` | GAME `06 04`, but the state stays |
| GAME `0B` with flags | kept, and seen in the value of GAME: `0,1,1,1,0,0,0,1,0` |
| GAME `0B` alone, or with one flag | kept as it is, so the value becomes `0,` or `0,1` |
| GAME `0E` + placement | no notification; the value of GAME becomes `10,...` |
| SPEED `0`, `6`, `9`, `x`, `44`, `-1`, empty | accepted; a read gives back exactly what was written |
| SOUND `33`, `-1`, `x`, `100`, empty | the same |
| SLIDE_DELAY `-1`, `x`, empty / `1501`, `9999` | becomes `0` / `1500` |
| SELECT_MODE `0` | **the board restarts** 0.2 s later: the link drops, advertising is back after 0.7 s, homing starts again |

SELECT_MODE `4` starts a self-test that moves the carriage and names its steps on STATE (texts that begin with `►`, such
as `► Drivers Check`); SELECT_MODE is then notified as `1`, and writes of `3` did not stop it.

## Compared on 2026-12-23

`ble_cases.py --compare` with our Bluetooth build of that day, emulator only:

| | passed |
|---|---|
| original | 46 of 46 |
| OpenPhantom | 46 of 46 |

What still differs, seen in the messages of the same run (`-v` shows them). No case depends on it:

- After homing, ours shows `Snapping Pieces` for a moment and then `HOME`; the original centres for about 50 s.
- A piece lifted and put back: the original sends `Managing Mismatch` and `Board Playing`, ours sends nothing.
- The order in which several pieces are set up is not the same, nor is the time for each.

The cases do not cover self-test, uploaded games of the show, the log, damaged start positions, an early `03 2` and
pieces that are missing at a game start. For these see [BLUETOOTH.md](BLUETOOTH.md), or the sections above.

## What only clients say [C]

Seen on real boards by the Home Assistant project, not in these runs:

- The official app starts a game with `01`, SELECT_MODE `2`, `00`.
- One slow slide by hand can give two `03` messages for the same move.
- `03` messages can come for moves the magnet makes. In our runs none did.
- Moves of black pieces may be reported turned by 180 degrees. In our runs they were not.
- Some computers get ATT error `0x0D` for every write to GAME. In our runs no write to GAME was refused, whatever the
  mode.

## Unknown [?]

- How long the real board takes: the emulated one has no friction and no lost pieces.
- What the phone app does with each text. That STATE `HOME` is repeated every second and `06 03` every 0.6 s
  suggests, but does not prove, that it relies on them after a late subscription.
- Strict play, advanced capture and jump to centre (flags 5, 6 and 8), the playlist characteristics and the log.
- Promotion with a queen from the lane; whether the app expects help from the board there.
- MATRIX and DIAG never sent anything in any run.
- What the board does when a client is gone for more than some seconds.
- Whether 0.3.4 differs.

## For another firmware: what matters most

1. Send `06 03` in `Waiting Side` and `06 04` for the side: one client waits for `06 04` and gives up without it.
2. After an app's move: `08`, `0C`, then `Board Playing`.
3. Keep the game when the link drops.
4. Notify pieces the magnet corrects on STATE only, never as `03`.
5. Accept every write. Take the colour in the start into account.
6. In the `ERROR` report `0` means a piece.
