# Hardware findings

Measured on one board on 2026-12-23 with our own firmware, unless marked
otherwise. "Published" means the maker's published firmware source; "stock log"
means what the stock 3.x firmware prints while it starts.

| Subject | Finding | Basis |
|---|---|---|
| Motor driver UART | RX 26, TX 27, 115200 baud, addresses 0 and 3, both report version 0x21 | measured |
| Steps | 8000 per 50 mm square at 32 microsteps (160 per mm) | published, matches stock log |
| Motor mixing | A = y - x, B = x + y (x to the h-file, y to rank 8) | published, matches stock log |
| Magnets | Four, each beside the carriage centre, one on at a time, active low | published; offsets of magnets 1 and 2 match the stock log |
| Reach | No magnet reaches the lane corners; see `include/Magnets.h` | published |
| Sensors | One address per square; see the table in `src/Sensors.cpp` | published, identical in the stock 3.x firmware; rank 8 read correctly once GPIO 18 was used |
| Board version | Two pin assignments exist, see below. Ours is version 2 | stock firmware, measured |
| Motor load | StallGuard reads 134 to 214 at 50 mm/s and 428 mA, lower while the speed changes | measured |

## Two board versions

The stock 3.x firmware holds two pin assignments and picks one at start:

| Pin | Version 1 | Version 2 |
|---|---|---|
| GPIO 18 | output, held high | input: fourth data line of the piece sensors |
| GPIO 36 | input: fourth data line of the piece sensors | input: battery and charger |
| GPIO 4 | input: battery and charger | output, held high |

It tells them apart by the ADC count on GPIO 36 with address 6 on the battery
multiplexer: a steady 1750 to 2100 means version 2. Our board reads about 2000.
The firmware the maker published only knows version 1.

**This was our bug.** Following the published source, our firmware drove GPIO 18
as an output. On a version 2 board that works against the output of a sensor
multiplexer. Held high, the board lost power within seconds, also at rest; held
low, it still did now and then. Reading GPIO 36 instead of 18 also hid the pieces
on rank 8. Now `include/BoardPins.h` finds the version first, and drives neither
pin if it is not recognised.

After the correction all of rank 8 is read, and the board ran 11 minutes at rest
without losing power; the longest run before was 50 s. Motion with the corrected
pins is still to be tested.

Address map, auxiliary channels and a preliminary schematic: [MULTIPLEXERS.md](MULTIPLEXERS.md).

## Open

- Does the supply hold while the motors run, with the corrected pins?
- What GPIO 4 switches on version 2.
- Homing has not completed on the real board yet, and no piece has been moved by
  this firmware there. Both work in emulation.

## Trying it

`tools/flash.sh` writes our firmware to app slot 0 and leaves slot 1, where the
stock firmware is on this board, alone. `tools/console.py help` talks to the
board over USB. Motion needs a build with `-DOPENPHANTOM_SAFE_MODE=0`; keep hands
off the board and the power switch in reach.
