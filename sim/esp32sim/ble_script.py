#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Print an emulator script that plays one move on the stock 3.x firmware over Bluetooth.

    ble_script.py [--speed 1..5] [--fen PLACEMENT] [MOVE]      MOVE: e2-e4, e4xd5, e1-g1

Without a move it only sets the speed, 3 seconds after power on, so homing and
the centring of the pieces show its effect. The commands are described in
docs/API.md, the handles were found by discovery.
"""
import argparse

START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR"
a = argparse.ArgumentParser()
a.add_argument("move", nargs="?")
a.add_argument("--speed", type=int, choices=range(1, 6), default=4)
a.add_argument("--fen", default=START, help="first field of a FEN; give the board model the same one")
a = a.parse_args()

MODE, SPEED, GAME = 0x12, 0x18, 0x3C
def write(t, handle, data): print(f"{t} ble att 12{handle:02x}00{data.hex()}")

# The board's version, then the battery, both read on GPIO 36
print("0 adc 36 1.68\n0.22 adc 36 2.45\n1 ble connect\n1.2 ble att 020002")
write(1.3, 0x16, b"\1\0")                        # notifications of STATE and GAME
write(1.4, 0x3D, b"\1\0")
write(3, SPEED, str(a.speed).encode())
if a.move:
    rows = ["".join("." * int(c) if c.isdigit() else c for c in r) for r in a.fen.split("/")]
    matrix = "." * 10 + "".join("." + "".join(r[f] for r in rows) + "." for f in range(8)) + "." * 10
    write(16, MODE, b"2")                        # homing is done after 15 s: play
    write(17, GAME, b"\0" + matrix.encode() + b",W")
    write(19, GAME, b"\x0a2")                    # the program moves first
    write(22, GAME, b"\2M " + a.move.encode() + b" E")
