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
does. Currents are calculated from the register values.

## What the Bluetooth speed setting changes

Characteristic SPEED (`acb646cc-…`), written while the board starts. The time is
that of the same 300 mm move across the board. Not stored: 4 is what the backup had.

| Value | Chopper | Microsteps | Interpolation | Run / hold current | Belt speed, peak | Time |
|---|---|---|---|---|---|---|
| 1 silent | StealthChop | 64 | on | 428 / 214 mA | 32 mm/s | over 7 s |
| 2 slow | StealthChop | 64 | on | 428 / 214 mA | 80 mm/s | 4.4 s |
| 3 medium | StealthChop | 64 | on | 520 / 275 mA | 184 mm/s | 2.2 s |
| 4 fast | SpreadCycle | 32 | off | 673 / 337 mA | 272 mm/s | 1.7 s |
| 5 blitz | SpreadCycle | 16 | off | 734 / 367 mA | 321 mm/s | 1.5 s |

Whatever the speed, both drivers go down to 184 / 92 mA about 10 ms after each
move and back up about 40 ms before the next. They are never switched off.
Homing always uses StealthChop, 8 microsteps and 428 mA.

## The same moves

Stock at speed 4, started over Bluetooth (GAME `00`, `0A`, `02`); ours at its
default `slow`, started over USB or the REST API. All end in the same position,
with the captured pawn on the same lane square.

| Move | Stock | OpenPhantom | Closest to another piece, stock / ours |
|---|---|---|---|
| e2-e4 | straight, 0.9 s | straight, 2.3 s | 49.5 / 50.0 mm |
| b1-c3 | b1, between the pawns, c3; 1.0 s | same way, 4.1 s | 24.5 / 24.6 mm |
| e4xd5 | pawn to the lane first, then the capture | same | 71 / 71 mm |
| e1-g1 | king, then rook around the king | same | 24.5 / 35 mm (rook) |

The times are from grabbing to releasing the piece.

## Differences

| | Stock | OpenPhantom | Worth taking over? |
|---|---|---|---|
| Speed | up to 272 mm/s at speed 4 | 62 mm/s | later, step by step |
| Target | about 3 mm too far in the direction of travel | exact centre | yes: a piece trails its magnet. To be measured |
| After release | moves about 10 mm away | stays | yes: the magnet's core still attracts |
| Grabbing | sets off at once | waits 150 ms | no |
| Between moves | 184 / 92 mA | drivers off | open: ours saves power, but the carriage can be pushed |
| Homing order | bottom, then right | left, then bottom | no |
| Homing, second touch | 15 mm/s | 50 mm/s | **yes**: a softer stop |
| Homing check | magnet 3 on at the right stop; the sensor below must see it | none | **yes** |
| Homing current after a stop | reduced within 10 ms | unchanged | **yes** |

## The homing check

The mainboard has no end switch we found in use. At the right stop the stock
firmware switches on magnet 3 for 0.3 s and reads one piece sensor (lane, rank
2). If that sensor sees the magnet, the position is right. There is also code for
two infrared sensors on version 2 boards. On our board they are marked as not
working in its settings, so it does not use them.
