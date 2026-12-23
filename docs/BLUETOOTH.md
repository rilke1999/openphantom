# Bluetooth mode

In Bluetooth mode the board talks to the original Phantom app, and to other programs written
for the original firmware. All messages with examples: **[BLUETOOTH-API.md](BLUETOOTH-API.md)**. It is written from scratch after that
interface and the behaviour in [BLE-BEHAVIOUR.md](BLE-BEHAVIOUR.md).

**State (2026-12-23).** All 62 [test cases](../sim/esp32sim/README.md) give the same result with the
original firmware and with ours, in the emulator. **The original app plays with it on the real board**: it connects by
itself, starts a game against its Stockfish, and the board carries out moves made on the phone's screen as well as
Stockfish's answers. First game (2026-12-23): 11 moves of each side, on the screen and by hand, with captures, "snap to center" and
"recalibrate" in between; then the magnet put 21 pieces back on their squares, the taken ones from the
edge too. 48 commands to the motors, none failed. The app
uses an opcode for moves on the screen, `04`, that no description mentioned. Pawn promotion
and the show of famous games are built as well, but only tested in emulation.

## One firmware, two modes

| | WiFi (as delivered) | Bluetooth |
|---|---|---|
| Web page, REST, WebSocket | yes | no |
| Simon, the built-in engine | yes | no, the app brings its own opponents |
| Original app | no | yes |
| Homing at start, centring, all motor protection | yes | yes |

The two do not run together: there is not enough memory for both to be reliable
([MEMORY-AND-RADIO.md](MEMORY-AND-RADIO.md)). Changing the mode restarts the board.

**With pawns, when switching on.** Push pawns to the middle squares d4, e4, d5, e5, then
switch the board on:

| Pawns on the middle squares | Mode |
|---|---|
| two, side by side: d4 and e4 | Bluetooth |
| all four (three seen are enough) | WiFi |

Everything else on ranks 3 to 6 has to be empty. The board keeps the mode from then on. After
homing, the motors carry the pawns back to the empty squares of ranks 2 and 7. If those do not
fit the pieces in the middle, the mode changes all the same and nothing is carried.

Only switching on counts, not a restart. **The board has to be without any power for a moment**: with the USB cable
plugged in, or with a charged battery and the switch on, it simply goes on running. Unplug USB, switch it off, wait a few
seconds, switch it on. The USB console prints what it saw ("Start sign: ..."). Exactly one white and one black pawn that have each made
one move, such as e4 and e5, change nothing: that is a game that has begun.

**With a command:**

| From | To Bluetooth | To WiFi |
|---|---|---|
| Web page | choice at the top right | |
| [REST](REST.md) | `POST /radio {"mode":"bluetooth"}` | |
| Bluetooth | | write `wifi` to SELECT_MODE (our addition). The board finishes what it is carrying first |
| USB console | `radio bluetooth` | `radio wifi` |

SELECT_MODE `0` restarts the board, as in the original; it does not change the mode.
If the firmware crashes three times in a row in Bluetooth mode, it goes back to WiFi by itself.

## Watching the messages on USB

The USB console (115200 baud) prints everything that goes over Bluetooth. `set radio_log 0` turns it off:

```
BLE * connected ""
BLE < MODE     "2"                      from the app
BLE > STATE    "Waiting Side"           to the app
BLE < GAME     0a "1"                   first byte in hex, the rest as text
BLE > GAME     03 "M 1 e2-e4"
```

A state that only repeats itself (`HOME` comes every second) is printed once.

## Where we differ from the original, on purpose

- **No firmware update over Bluetooth.** The app would write the original firmware over ours.
  The characteristic is there, takes the data and ignores it. We report version `0.3.3`.
- **Factory reset** does nothing.
- **A game start with a damaged position is ignored.** The original takes missing characters for
  empty squares and carries those pieces off the board.
- **When pieces are missing at a game start**, the board reports it and waits. The original
  switches between two states for ever.
- **A move by hand that the app missed** because the connection was lost is reported again when
  the app listens again. The original keeps it to itself.
- **`M b1-b9`**, a move to the lane, counts as nonsense: no motion.
- **After a move that failed** (something in the way), the board waits until a hand has finished
  it, then homes before its next move. If homing fails, the game ends: no second try.
- **A piece lifted and put back** causes no message; the original reports a mismatch for a moment.
- The order in which pieces are set up differs. SELECT_MODE `4` (self-test), `5` and `6` (transport lock) do nothing.
- **Show of famous games:** at the end of a game without autoplay we say once that it is over. Uploaded games are not kept, and
  there is no beep in check. The settings are forgotten when the board is switched off.
- Playlist characteristics, voice and the log are not built. Their characteristics exist, so
  that a program finds what it looks for, and give back what was written.

A lost connection does not end a game, in ours as in the original: a move under way is finished,
then the board waits.

## The code

| File | Contents |
|---|---|
| `include/PhantomLink.h` | the whole session: characteristics, message formats, states. No hardware, so it is tested on the desktop |
| `include/StartSign.h`, `include/Position.h` | the pawns that choose the mode, and their way back |
| `src/BleAdapter.*` | the radio side: puts messages into a queue, handles them in one task, turns them into motion commands |
| `test/native/test_phantom.cpp` | desktop tests of the session |
| `sim/esp32sim/ble_cases.py` | the same cases on the emulated board, for the original and for ours |
