#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Talk to the board over USB. Needs pyserial.

    tools/console.py [-p PORT] [-t SECONDS] [--reset] [command ...]

Sends each command (quote those with spaces), prints what comes back for the
given time after the last one. Stops early with --until TEXT. Opening the port
does not reset the board; --reset does. Commands: see `help` on the board.
"""
import argparse, glob, sys, time
import serial

a = argparse.ArgumentParser()
a.add_argument("-p", "--port", default=(glob.glob("/dev/cu.usbserial*") + glob.glob("/dev/ttyUSB*") + [None])[0])
a.add_argument("-t", "--time", type=float, default=3)
a.add_argument("--reset", action="store_true"); a.add_argument("--until")
a.add_argument("commands", nargs="*"); a = a.parse_args()
if not a.port: sys.exit("no serial port found")

s = serial.Serial(); s.port, s.baudrate, s.timeout = a.port, 115200, 0.05
s.dtr = s.rts = False; s.open()
if a.reset: s.rts = True; time.sleep(0.12); s.rts = False
seen = ""; start = time.time()
def listen(seconds, until=None):
    global seen
    end = time.time() + seconds
    while time.time() < end:
        try: t = s.read(4096).decode(errors="replace")
        except (serial.SerialException, OSError):      # cable or power: say so, wait for the board
            print(f"\n*** USB connection lost after {time.time() - start:.1f} s"); s.close()
            while time.time() < end:
                try: s.open(); print(f"*** back after {time.time() - start:.1f} s"); break
                except (serial.SerialException, OSError): time.sleep(0.1)
            else: return
            continue
        if t: seen += t; sys.stdout.write(t); sys.stdout.flush()
        if until and until in seen: return
try:
    if a.reset and a.commands: listen(12, "Ready on port")
    for c in a.commands: s.write((c + "\n").encode()); listen(0.3)
    listen(a.time, a.until)
except KeyboardInterrupt:
    s.write(b"stop\n")
