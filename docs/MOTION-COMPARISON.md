# Stock 3.x and OpenPhantom on the same emulated board

Both firmwares run unmodified in [esp32sim](https://github.com/mikroverk/esp32sim)
on a model of the Phantom mainboard: two TMC2209 drivers, the carriage with its
end stops, four magnets, 32 pieces and all 96 sensors. The model logs every
driver register, step, magnet and piece on one timeline.
How to repeat it: [sim/esp32sim/README.md](../sim/esp32sim/README.md).

**How far to trust it.** The stock firmware's start in emulation agrees with the
log of our real board: the same currents and microsteps in the same order, the
same target positions while centring, and the same homing result (`SENSOR INIT: 0
SENSOR END: 97`). Mechanics are modelled without friction, belt stretch or real
magnet forces, so the emulation says what the firmware commands, not what a piece
does. Our speeds and curves were fitted to these runs, so agreement here shows
that we copied the behaviour, not that it works on a real board.

## Speeds

Characteristic SPEED (`acb646cc-…`) of the stock firmware, setting `speed` of ours.
4 is what our board had stored. Speeds are those of the carriage.

| Value | Centring and setting up | | Moves of a game | |
|---|---|---|---|---|
| 1 silent | StealthChop, 64 microsteps, 428 mA | 31 mm/s | the same | 31 mm/s |
| 2 slow | StealthChop, 64, 428 mA | 77 mm/s | the same | 77 mm/s |
| 3 medium | StealthChop, 64, 520 mA | 176 mm/s | the same | 183 mm/s |
| 4 fast | SpreadCycle, 32, 673 mA | 260 mm/s | the same | 189 mm/s |
| 5 blitz | SpreadCycle, 16, 734 mA | 307 mm/s | SpreadCycle, 8, 887 mA | 262 mm/s |

StealthChop runs with interpolation, SpreadCycle without. Homing always uses
StealthChop, 8 microsteps, 428 mA and 60 mm/s.

**Without a piece** the carriage moves in a straight line at constant
acceleration: the top speed is reached after about half a second when setting up,
a third of a second in a game.

**With a piece** the speed follows an S-curve in time, mirrored at the end. At
speed 4 it starts with 28 mm/s, passes half speed after 0.22 s and reaches full
speed after 32 mm. The stock firmware takes corners without slowing down. A single diagonal line,
which one motor drives alone, starts at 20 mm/s instead.

**Standing still**, both drivers go down to 184 / 92 mA (run / hold) about 10 ms
after each move and back up about 40 ms before the next. The stock firmware did
not switch them off within 38 s of rest.

## Homing

1. 30 mm right and back, so that StealthChop can adjust itself.
2. Down to the bottom stop. Low current, magnet 4 on for 0.3 s: does the sensor
   below see it?
3. If not, 20 mm back and down again, at the same speed. The two positions must
   agree within 9.6 mm.
4. 74 mm up, then right to the stop. Magnet 3 on for 0.3 s: the sensor in the
   lane beside rank 2 must see it.

**How it feels the stop.** The stock firmware reads the motor load (StallGuard) of
both drivers in turn, as fast as the UART allows, about every 4 ms each. Once a
motor has moved 4 mm, a change of more than 80 from one reading to the next stops
both motors at once. There is no fixed limit: the load differs between boards and
speeds, the sudden change does not. Our first version compared with a fixed
limit. It passed in emulation, but on the real board it noticed the stop much too
late.

**A gap in that rule, closed in ours.** If the load falls in two steps and then
swings by less than 80, the rule sees nothing. In one emulated run with an obstacle
the carriage pushed on for 5 s. Ours therefore also stops after two readings in a row
below half of the average, unless it is braking, and its second touch aims 14 mm
further, so that it does not brake before the stop. With obstacles at seven positions
it then pushed for at most 2.8 mm.

**Outside homing** the stock firmware does not react to a collision. With an
obstacle in the way while centring at speed 3 it sent all its steps, about 7 mm
against the obstacle, and went on with a wrong position. Ours watches the load in
every move at speeds 1 to 3 and stops with `blocked`. There a jump counts only
if the load falls to less than half, as the readings swing more at speed. In emulation it pushed for
about 1 mm without a piece. With a piece it was up to 9 mm, because a slipping motor also gives high readings in between; since 0.4.2
the average of the last five readings of both motors counts too, and it was 1.3 to 2.8 mm in eight runs. It starts watching afresh at each corner, where the load changes
because the motors change speed.

**Neither can feel anything at speeds 4 and 5:** StallGuard4 works only in
StealthChop. That is why our default is 3. If a piece does not arrive, our
firmware no longer trusts its position and asks for homing.

## Side by side

The same positions, commands and speeds in both, compared by
[compare.py](../sim/esp32sim/compare.py). **60 of 64 points agreed**, before we slowed down at corners (below). Driver
settings (mode, microsteps, interpolation, chopper) and currents are identical in
every move. The other four points all come from our own way around other pieces.

| Move | Speed | Time with the piece, stock / ours | Closest to another piece, stock / ours |
|---|---|---|---|
| e2-e4 | 1 | 3.55 / 3.51 s | 49.5 / 50.0 mm |
| e2-e4 | 2 | 1.66 / 1.63 s | same |
| e2-e4 | 3 | 1.31 / 1.30 s | same |
| e2-e4 | 4 | 0.91 / 0.91 s | same |
| e2-e4 | 5 | 0.46 / 0.49 s | same |
| b1-c3 | 4 | 1.02 / 1.02 s | 24.5 / 25.0 mm |
| e4xd5, the taken pawn | 4 | 1.42 / 1.42 s | 71.4 / 70.7 mm |
| e4xd5, the capture | 4 | 0.90 / 0.90 s | 108 / 109 mm |
| e1-g1, king | 4 | 0.91 / 0.91 s | 47.5 / 47.0 mm |
| e1-g1, rook | 4 | 1.02 / 1.13 s | 24.5 / 33.2 mm |

Centring one piece at speed 4 takes 1.51 s in the stock firmware and 1.50 s in ours.

**Centring after homing** goes over every piece in both, also those in the outer lane, and
takes about a minute. Both pull twice, from two sides, and leave every piece in the same place, no matter how it stood before (tried up to
18 mm off): the stock firmware 1.5 mm to the right of the middle and 0.5 mm below it, ours 2.5 mm both ways. Those
are the places of the magnet; in emulation a piece sits exactly above it. On the real board pieces trail it:
with the stock distances they stood 1 mm to the left of the middle and 2.6 mm above it. Pieces in
the lane are pulled only along it. If a piece is missing on its square, ours also searches around
the square; the stock firmware pulls once and goes on.

**Homing** from six starting positions ends at the right place in both. How far the
motors pushed against a stop before they halted, in mm for each contact:

| Start (x, y) | Stock | OpenPhantom |
|---|---|---|
| -60, -40 | 0.3, 0.3, 0.4 | 0.3, 0.5 |
| -209, 25, near the left stop | **24.0**, 1.6, 2.3 | 0.4, 0.3 |
| 150, 150 | 0.7, 0.3, 1.7 | 0.5, 0.4, 1.4 |
| 207, 198, near the top right corner | 0.2, 0.7 | 2.5, 2.1, 1.8, 2.1 |
| -209, -198, near the bottom left corner | **24.0**, 6.1, 0.8 | 5.0, 1.2 |
| 0, -197, near the bottom stop | 2.8, 2.2, 1.7 | 2.6, 2.0, 2.1 |

Up to 5 mm remain when a movement starts right at a stop, as neither firmware
watches the first 4 mm. How the load jumps at a stop is chance, in the model as on
the board. Homing has since worked once on the real board, see
[HARDWARE-FINDINGS.md](HARDWARE-FINDINGS.md).

## Different on purpose

| | Stock | OpenPhantom | Why |
|---|---|---|---|
| Something in the way while homing | takes it for the end stop. With an obstacle at x = 100 mm it was wrong by 108 mm and went on centring | reports `magnet_not_seen` and does not move on | the next moves would run into a stop |
| Something in the way of a move | keeps pushing | stops at once at speeds 1 to 3 | protects belts and gears |
| Corners with a piece | taken at full speed | slowed down, so that no motor changes its speed by more than 77 mm/s at once. b1-c3 at speed 4 takes 1.3 s instead of 1.0 s | at speed 3 the real board stopped at a corner |
| Magnet check at the bottom stop | always | not with taken pieces in the lane there; a second touch instead | the magnet dragged a piece 13 mm out of its place, in emulation |
| Way to the right stop | beside rank 2, under ranks 1 and 2 | along the rank with the fewest pieces | the iron of the magnets drags pieces along, on our board a rook into the lane |
| Default speed | 4 (stored on our board) | 3 | a collision can be felt |
| First step of homing | 25 mm to the left, without feeling for the stop | left out | grinds if the carriage stands at the left stop |
| At power on | homes and centres all pieces | the same, but not after a crash, a voltage dip or on an untested board version. Can be turned off | a fault must not repeat itself for ever |
| Short circuit or overheating of a driver | not seen to react | stops and switches the drivers off | protects the drivers |
| Way around other pieces | own route | our route, see the table | keeps at least as much distance |
| Magnet, if several reach the piece | random choice | the one with the shortest way | repeatable |
| Taking a piece | 0.5 mm beside the centre | at the centre | no reason found for the offset |

## Not there yet

| Function of the stock firmware | OpenPhantom |
|---|---|
| Play over Bluetooth with the maker's app | built as a [mode](BLUETOOTH.md), not tried with the app yet |
| Sounds | a few tones; not heard on a real board yet |
| Homing with infrared sensors | not planned; marked as not working on our board |
| Firmware update over Bluetooth | missing; over USB only |
| Battery percentage on version 1 boards (estimated from time) | reported as unknown |
| Factory test | not planned |

Battery and charging: [BATTERY.md](BATTERY.md).
