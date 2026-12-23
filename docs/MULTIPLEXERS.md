# Multiplexers

The ESP32 has too few pins for about 100 square sensors, so it reads them through
multiplexers: switches that connect one of several inputs to one output, chosen
by a binary address. One more multiplexer collects the battery and status signals.

**Preliminary.** This is the logical structure, worked out from firmware and from
readings. Nobody has traced the circuit board. Part numbers and the number of
chips are not known.

[![Preliminary schematic of mainboard version 2](schematic/phantom-mainboard-v2.svg)](schematic/phantom-mainboard-v2.svg)

How we know each fact:

| Mark | Meaning |
|---|---|
| **M** | measured on our board (version 2) |
| **P** | in the maker's published source, 0.1.6, which only knows version 1 |
| **S** | findings from the stock 3.x firmware |
| **I** | our inference |

## Reading a square

| Net | GPIO, bit 0 first | Basis |
|---|---|---|
| MUX8 address (S8 in the drawing) | 12, 14, 16 | P, S |
| MUX16 address (S16) | 2, 15, 13 | P, S |
| Data lines 1, 2, 3 | 35, 34, 39 | P, S |
| Data line 4 | 18 on version 2, 36 on version 1 | S; version 2 also M, version 1 also P |

1. Look up the square's data line, MUX16 address and MUX8 address.
2. Put the two addresses on the six select pins.
3. Wait for the signal to settle.
4. Read the data line. **Low means a magnet is above the sensor.** (P, S)

The names MUX8 and MUX16 come from the published source. "16" suggests a 16-way
part, but only three address pins exist for it, so only eight inputs can be chosen.

### The structure behind the addresses (I)

The addresses in use show a clear pattern:

- **Ranks 0 to 9, files z and a to g:** each rank has one MUX16 input to itself
  and uses all eight MUX8 addresses. That looks like one 8-way multiplexer per
  rank, ten in all.
- **Files h and i:** these 20 sensors each have a MUX16 input to themselves and
  use only MUX8 address 0. They look connected directly to the second stage. If
  so, they read the same at every MUX8 address.
- Four 8-way multiplexers, one per data line, then select among these.

This would make 14 matrix multiplexers and one auxiliary. Other parts could give
the same addresses, for example dual or 16-way ones.

## Address map

Generated from the `WIRING` table in `openphantom/src/Sensors.cpp` by
`docs/schematic/draw.py`. That table is the same in the published source and in
the stock 3.x firmware (P, S). On our board rank 8 was checked in particular (M).

Squares have their chess names. The outer lane adds file **z** left of a, file
**i** right of h, and ranks **0** and **9**.
`·` = not used, probably the same sensor as MUX8 = 0. `–` = nothing assigned.
`*` = corner: it has an address, but our firmware skips it and the stock 3.x
firmware always counts it as empty. Whether a sensor is fitted there is not known.

<!-- map:begin (written by schematic/draw.py, do not edit) -->
| Data line | MUX16 | MUX8 = 0 | MUX8 = 1 | MUX8 = 2 | MUX8 = 3 | MUX8 = 4 | MUX8 = 5 | MUX8 = 6 | MUX8 = 7 |
|---|---|---|---|---|---|---|---|---|---|
| 1 (GPIO 35) | 0 | h0 | · | · | · | · | · | · | · |
| 1 (GPIO 35) | 1 | f1 | e1 | d1 | g1 | z1 | c1 | a1 | b1 |
| 1 (GPIO 35) | 2 | h2 | · | · | · | · | · | · | · |
| 1 (GPIO 35) | 3 | h1 | · | · | · | · | · | · | · |
| 1 (GPIO 35) | 4 | i0\* | · | · | · | · | · | · | · |
| 1 (GPIO 35) | 5 | f2 | e2 | d2 | g2 | z2 | c2 | a2 | b2 |
| 1 (GPIO 35) | 6 | f0 | e0 | d0 | g0 | z0\* | c0 | a0 | b0 |
| 1 (GPIO 35) | 7 | i1 | · | · | · | · | · | · | · |
| 2 (GPIO 34) | 0 | f3 | e3 | d3 | g3 | z3 | c3 | a3 | b3 |
| 2 (GPIO 34) | 1 | f4 | e4 | d4 | g4 | z4 | c4 | a4 | b4 |
| 2 (GPIO 34) | 2 | i4 | · | · | · | · | · | · | · |
| 2 (GPIO 34) | 3 | h4 | · | · | · | · | · | · | · |
| 2 (GPIO 34) | 4 | h3 | · | · | · | · | · | · | · |
| 2 (GPIO 34) | 5 | i3 | · | · | · | · | · | · | · |
| 2 (GPIO 34) | 6 | i2 | · | · | · | · | · | · | · |
| 2 (GPIO 34) | 7 | – | – | – | – | – | – | – | – |
| 3 (GPIO 39) | 0 | h5 | · | · | · | · | · | · | · |
| 3 (GPIO 39) | 1 | i6 | · | · | · | · | · | · | · |
| 3 (GPIO 39) | 2 | f7 | e7 | d7 | g7 | z7 | c7 | a7 | b7 |
| 3 (GPIO 39) | 3 | f5 | e5 | d5 | g5 | z5 | c5 | a5 | b5 |
| 3 (GPIO 39) | 4 | f6 | e6 | d6 | g6 | z6 | c6 | a6 | b6 |
| 3 (GPIO 39) | 5 | i5 | · | · | · | · | · | · | · |
| 3 (GPIO 39) | 6 | h6 | · | · | · | · | · | · | · |
| 3 (GPIO 39) | 7 | – | – | – | – | – | – | – | – |
| 4 (GPIO 18) | 0 | i7 | · | · | · | · | · | · | · |
| 4 (GPIO 18) | 1 | f8 | e8 | d8 | g8 | z8 | c8 | a8 | b8 |
| 4 (GPIO 18) | 2 | i9\* | · | · | · | · | · | · | · |
| 4 (GPIO 18) | 3 | h7 | · | · | · | · | · | · | · |
| 4 (GPIO 18) | 4 | h9 | · | · | · | · | · | · | · |
| 4 (GPIO 18) | 5 | i8 | · | · | · | · | · | · | · |
| 4 (GPIO 18) | 6 | f9 | e9 | d9 | g9 | z9\* | c9 | a9 | b9 |
| 4 (GPIO 18) | 7 | h8 | · | · | · | · | · | · | · |

100 of 256 addresses are in the table: 10 full groups of eight, 20 single squares, 2 groups with nothing.
<!-- map:end -->

## Auxiliary multiplexer

Its output is GPIO 36 on version 2 and GPIO 4 on version 1. It has **no select
pins of its own**: address bits 0, 1, 2 are GPIO 16, 2, 15, which are also MUX8
bit 2 and MUX16 bits 0 and 1 (P, S).

| Address | Signal | Read as | Basis |
|---|---|---|---|
| 0 | External power present | digital, high = yes | P, S; reads 1 with USB connected (M) |
| 1 | Charging | digital, low = yes | P, S |
| 2 | Charging finished | digital, low = yes | P; the 3.x firmware reads it the same way (S), not checked |
| 3 | Battery voltage | analog | P, S; counts of 2676 and 2938 seen, 3200 taken as full (M) |
| 4 | Called "vsAnalog" in the stock log | analog | S; 2925 when the battery read 2938 (M), meaning unsure |
| 5 | Infrared sensor | analog | S; the stock firmware marked the pair as not working on our board |
| 6 | Board version | analog | S; steady at about 2000 on our board (M) |
| 7 | Infrared sensor | analog | S; as address 5 |

Counts are from the 12-bit converter, 0 to 4095. A missing battery shows as a
fast changing level on address 1: more than 10 large jumps within 250 ms (P). The
3.x firmware also requires external power and "vsAnalog" above 3499 (S).

**Because the select pins are shared, one read at a time.** A battery reading
moves the matrix address and a sensor scan moves the auxiliary address. Code that
does both must not let them overlap. Our firmware so far uses only address 6,
once at the start.

## Version 1 and version 2

| Pin | Version 1 | Version 2 |
|---|---|---|
| GPIO 18 | output, held high | **input**, data line 4 |
| GPIO 36 | input, data line 4 | input, auxiliary multiplexer |
| GPIO 4 | input, auxiliary multiplexer | output, held high |

A steady count of 1750 to 2100 on GPIO 36 with address 6 means version 2 (S, M).
Everything else in the drawing is the same on both, as far as we know.

On version 1 the auxiliary output is on GPIO 4, which belongs to the ESP32's
second converter. That one cannot be used while Wi-Fi is on, so our firmware
could not read the battery there without a workaround (I, from the ESP32 manual).

### Hazard

**Never drive GPIO 18 on a version 2 board.** It is the output of a multiplexer.
Two outputs then work against each other: a short circuit. Our board lost power
within seconds with GPIO 18 held high, and now and then with it held low (M). The
same holds for GPIO 4 on version 1 (I). `include/BoardPins.h` finds the version
first and drives neither pin if it does not recognise the board.

## Timing

| Who | Wait after setting the address | Filter |
|---|---|---|
| Our firmware | 5 µs | none in the scan |
| Published source, squares | 1 µs | none in the scan |
| Published source, auxiliary | 1 µs digital, 5 ms analog | mean over 250 ms for the battery |
| Stock 3.x | 1 µs | five scans 50 µs apart; a piece counts if at least four see it |

The console command `raw` shows all addresses after 5 µs and after 1 ms. Both
should agree.

## Open questions

Checks with a meter: **board switched off, USB, power supply and battery
disconnected**, meter set to continuity. The numbers are the pads of the
ESP32-WROOM-32 module.

| Question | How to check |
|---|---|
| Which chips, and how many? | Read the markings on both sides and on any separate sensor board. Then look for continuity from their address pins to pads 14, 13, 27 (GPIO 12, 14, 16) and 24, 23, 16 (GPIO 2, 15, 13). |
| Is there one second-stage part per data line? | Follow pads 7, 6, 5 and 30 (GPIO 35, 34, 39, 18) to the chip outputs. |
| Are the sensors of files h and i direct? | No meter needed. Run `raw` with a magnet over h1 and nothing else on the board. If direct, the whole column MUX16 = 3 changes, all eight rows. |
| What does GPIO 4 switch? The published source calls the version 1 pin "enable". It keeps it high while the motors run, so it cannot go straight to the drivers' enable input, which is active low. | Follow pad 26 to the nearest transistor or chip, and check it against the enable pins of the TMC2209s. |
| Is address 2 really "charging finished"? | Follow auxiliary inputs 1 and 2 to the charger chip and read its data sheet. Or log addresses 0 to 2 through a full charge. |
| What is "vsAnalog"? | Follow input 4 to its resistor divider. Its other end is the voltage measured. |
| What are the battery and "vsAnalog" scales? | With the board running, compare the battery voltage on the meter with the count. Take care not to slip. |
| Are the corner sensors fitted? | No meter needed. Run `raw` with a magnet over a corner. |
| How are the ESP32's RX and TX joined to the drivers' single UART pin? | Measure the resistance between pads 11 and 12 (GPIO 26 and 27). |

One hint, not proof: the FCC photos show 12 solder points in a row along the edge
of the mainboard. Six address lines, four data lines, supply and ground would be
exactly 12, so the matrix multiplexers may sit on a separate sensor board. The
version of the board in the photos is not known.

## Changing the drawing

Edit `schematic/draw.py` and run `python3 docs/schematic/draw.py`. It writes the
SVG and the address map above.
