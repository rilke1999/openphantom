# Roadmap to excellence

As of 2026-12-23. OpenPhantom plays, but it is not good yet. This page says what "good"
means, in numbers, and in which order we get there. A stage is finished when its goals
have been **measured on a real board**, not when the code is written.

## Where we stand

| Works on one real board | Does not, or is not proven |
|---|---|
| Homing, moves, captures, castling | A false stop before a pawn move; fixed, the fix only tested in emulation |
| Simon plays, 4 moves in a row with motors | No complete game yet |
| WiFi, web page, REST API | Free memory once fell to 9 KB during a game |
| Recognising moves made by hand | Stops working when a piece stands too far off the middle |
| Homing by itself at start, then centring: all 32 pieces seen, on average 1.7 mm off the middle | |
| The original app plays over Bluetooth, moves on its screen and by hand, against its Stockfish | One game of 11 moves each so far; promotion and the show of famous games only tested in emulation |
| | Mainboard version 1: never tried |

## Rules for every stage

1. **Every fault becomes a test first.** It is reproduced in the emulator or in a desktop
   test, then fixed, and the test stays.
2. **Emulator before motors.** New motion code moves a real board only after it has run in
   emulation, obstacles included.
3. **No stage is skipped.** New features wait while a goal of an earlier stage is missed.

## Stage 1: motion you can trust

The gears are small, so this comes first.

- Record the motor load of every real move and set the stop rule from these recordings.
- Test obstacles in every phase of a move: starting, at speed, at corners, while braking.
- After each move check the piece with the sensors. If it is not there, pull it to the
  middle; if that fails, say so.
- After a stop: home and finish the interrupted move, instead of leaving game and board
  different.
- Centre after homing, and also pieces that no sensor sees.
- Step pulses from a timer instead of a waiting loop, so that nothing can disturb them.

**Goals:** 500 moves in a row on a real board without a false stop. In emulation, every
obstacle stops the motors within 5 mm. All 32 pieces visible after centring, 20 times out of 20.

## Stage 2: whole games without help

- Recognise moves by hand even if some other piece stands badly.
- Try on a real board how soon an obstacle is felt while a piece is carried. In the emulator it is 1.3 to 2.8 mm since version 0.4.2, up to 9 mm before.
- Change sides without sticking at the edge: once a rook stayed behind there on the real board.
- Point out illegal and unclear moves on the page, and how to put them right.
- Promotion, en passant, take back, resigning and draws, also against Simon.
- Room for all captured pieces, and a new game that sets up the pieces by itself.

**Goals:** 10 complete games in a row, two of them with promotion, without touching the page
or straightening a piece. In emulation 1,000 games without a difference between game and board.

## Stage 3: a system that keeps running

- A fixed memory budget for every part, checked by the tests.
- Recover from lost WiFi, a restarted router, a power cut and a low battery.
- Keep the reason of the last restart and the last events, so that faults can be examined.

**Goals:** 72 hours with games and an open page, no restart, never less than 20 KB free.
Every reply of the page within 1 s.

## Stage 4: the original app over Bluetooth

**Required, not optional:** the original Phantom app has to work with OpenPhantom as it
does with the stock firmware. The protocol is described in [API.md](API.md).

- Same name, services, characteristics and answers as the stock firmware.
- Compare both firmwares side by side in emulation: the same Bluetooth commands have to
  give the same answers and equivalent movements ([method](../sim/esp32sim/README.md)).
- Then the real app: connect, new game, moves of both sides, captures, castling, settings.
- Bluetooth and WiFi together do not leave enough memory next to Simon
  ([audit](MEMORY-AND-RADIO.md)). Decided: one firmware with two modes. WiFi mode has the page, the API and
  Simon; Bluetooth mode has the original app and no Simon. Changing the mode restarts the board.
- A way to change the mode without the page: pawns on the middle squares when switching on. Built, only tested in emulation.
- The app's own firmware update must not damage the board or our settings.

**Goals:** every command in API.md compared, no unexplained difference. 5 complete games with
the original app. The goals of stage 3 still hold.

## Stage 5: ready for others

- Every change built and tested automatically on GitHub.
- Releases with ready-made firmware, instructions, and a tested way back to the stock firmware.
- Updating without a cable, if the space allows it.
- Tested on mainboard version 1 and on at least three boards of other people.

**Goals:** a stranger with a Phantom gets from the README to the first game without asking.

## Later

Two players over the internet (needs encryption and a way in from outside), thinking on the person's time, a show mode with famous games, online
play, encrypted connections.

## Smaller code, assembler?

The firmware has 1,055 KB. Of these our own code has about 42 KB and Simon about 21 KB
(plus 20 KB for the opening book); nearly all the rest is WiFi, network and system. Rewriting our part in
assembler could save perhaps a few dozen KB of program space, which is not what we lack, and
would make every later fault harder to find. What we lack is working memory. That is won by smaller buffers, less text in
memory and not running everything at once. Assembler is worth it only where a measurement
shows a bottleneck, most likely in Simon's search.

Cheap savings, measured: without the log texts of the libraries the program is 19 KB smaller.
