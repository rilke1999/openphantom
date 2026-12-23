#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Draws phantom-mainboard-v2.svg and writes the address map in ../MULTIPLEXERS.md.

    python3 docs/schematic/draw.py

Both come from the WIRING table in openphantom/src/Sensors.cpp, so run it again
after a change there. Standard library only.
"""
import re
from html import escape
from pathlib import Path

HERE = Path(__file__).resolve().parent
SENSORS = HERE.parents[1] / "openphantom/src/Sensors.cpp"
PAGE = HERE.parent / "MULTIPLEXERS.md"
SVG = HERE / "phantom-mainboard-v2.svg"

DATA = [35, 34, 39, 18]                     # data lines 1..4 on a version 2 board
FILES = "zabcdefghi"                        # z and i: the lane beside files a and h
CORNERS = {(0, 0), (0, 9), (9, 0), (9, 9)}  # in the table, but ignored by the firmware


# --------------------------------------------------------------- address map
def read_wiring():
    """{(data line 1..4, MUX16 address, MUX8 address): (rank, file)}"""
    body = re.search(r"WIRING\[.*?\]\s*=\s*\{[^\n]*\n(.*?)\n\};", SENSORS.read_text(), re.S).group(1)
    rows = [[int(n) for n in re.findall(r"\d+", line.split("//")[0])] for line in body.splitlines()]
    assert len(rows) == 10 and all(len(r) == 10 for r in rows), "unexpected WIRING table"
    where = {(w // 100, w // 10 % 10, w % 10): (r, f) for r, row in enumerate(rows) for f, w in enumerate(row)}
    assert len(where) == 100, "an address is used twice"
    return where


def name(square):
    rank, file = square
    return f"{FILES[file]}{rank}"


def group(where, line, a16):
    """The squares behind one MUX16 input: eight, one (at MUX8 address 0) or none."""
    g = {a8: where[line, a16, a8] for a8 in range(8) if (line, a16, a8) in where}
    assert len(g) in (0, 8) or list(g) == [0], "the two-stage structure no longer fits"
    return g


def write_map(where):
    out = ["| Data line | MUX16 | " + " | ".join(f"MUX8 = {i}" for i in range(8)) + " |", "|---|---|" + "---|" * 8]
    used = {0: 0, 1: 0, 8: 0}
    for line in range(1, 5):
        for a16 in range(8):
            g = group(where, line, a16)
            used[len(g)] += 1
            cells = [(name(g[i]) + ("\\*" if g[i] in CORNERS else "")) if i in g else ("·" if g else "–") for i in range(8)]
            out.append(f"| {line} (GPIO {DATA[line - 1]}) | {a16} | " + " | ".join(cells) + " |")
    out += ["", f"{len(where)} of 256 addresses are in the table: {used[8]} full groups of eight, "
                f"{used[1]} single squares, {used[0]} groups with nothing."]
    text = PAGE.read_text()
    new, n = re.subn(r"(<!-- map:begin[^\n]*-->\n).*?(<!-- map:end -->)", lambda m: m[1] + "\n".join(out) + "\n" + m[2], text, flags=re.S)
    assert n == 1, "map markers not found"
    PAGE.write_text(new)


# ------------------------------------------------------------------- drawing
INK, GREY, RED, BLUE, GREEN, VIOLET = "#1a1a1a", "#555555", "#b3261e", "#0b57a4", "#1b6e3c", "#7a3e9d"
svg = []


def add(s): svg.append(s)


def dash(on): return ' stroke-dasharray="6 4"' if on else ""


def text(x, y, s, size=12, anchor="start", color=INK, bold=False):
    weight = ' font-weight="bold"' if bold else ""
    add(f'<text x="{x}" y="{y}" font-size="{size}" text-anchor="{anchor}" fill="{color}"{weight}>{escape(s)}</text>')


def wire(*points, dashed=False, color=INK, width=1.6):
    path = " ".join(f"{x},{y}" for x, y in points)
    add(f'<polyline points="{path}" fill="none" stroke="{color}" stroke-width="{width}"{dash(dashed)}/>')


def box(x, y, w, h, dashed=False, fill="#ffffff", color=INK, width=1.6):
    add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="{fill}" stroke="{color}" '
        f'stroke-width="{width}"{dash(dashed)}/>')


def dot(x, y): add(f'<circle cx="{x}" cy="{y}" r="4" fill="{INK}"/>')


def tag(x, y, w, s, color, point="right"):
    """A net flag: equal flags are connected. (x, y) is its tip."""
    d = -1 if point == "right" else 1
    pts = [(x, y), (x + d * 9, y - 10), (x + d * w, y - 10), (x + d * w, y + 10), (x + d * 9, y + 10)]
    path = " ".join(f"{a},{b}" for a, b in pts)
    add(f'<polygon points="{path}" fill="#ffffff" stroke="{color}" stroke-width="1.4"/>')
    text(x + d * (w + 9) / 2, y + 4, s, 11, "middle", color, True)


def pin_left(y, gpio, label):       # a net that arrives at the ESP32 from the left
    text(ESP_L - 8, y - 5, f"GPIO {gpio}", 11, "end")
    text(ESP_L + 8, y + 4, label, 11)


def pin_right(y, gpio, label, to, dashed=False):
    wire((ESP_R, y), (to, y), dashed=dashed)
    text(ESP_R + 8, y - 5, f"GPIO {gpio}", 11)
    text(ESP_R - 8, y + 4, label, 11, "end")


W, H = 1900, 1520
TOP = 160                                   # first multiplexer
ESP_L, ESP_R = 900, 1080
MUX_L, MUX_R, ROW = 420, 560, 22


def matrix(where):
    text(90, 132, "First stage: one 8-way multiplexer per", 11, color=GREY)
    text(90, 147, "rank, or a sensor connected directly", 11, color=GREY)
    text(MUX_L, 132, "Second stage: one 8-way", 11, color=GREY)
    text(MUX_L, 147, "multiplexer per data line", 11, color=GREY)
    for line in range(1, 5):
        top = TOP + (line - 1) * 224
        mid = top + 97
        box(MUX_L, top, MUX_R - MUX_L, 194, fill="#f3f6fa")
        text(500, mid - 8, "8-way", 13, "middle", bold=True)
        text(500, mid + 10, f"line {line}", 12, "middle")
        for a16 in range(8):
            y = top + 20 + a16 * ROW
            g = group(where, line, a16)
            text(MUX_L + 7, y + 4, str(a16), 11, color=GREY)
            if len(g) == 8:
                ranks = {r for r, _ in g.values()}
                files = sorted(f for _, f in g.values())
                assert len(ranks) == 1 and files == list(range(8))
                box(110, y - 9, 220, 18, dashed=True, width=1.2)
                text(220, y + 4, f"8-way: rank {ranks.pop()}, files {FILES[0]}, a to g", 11, "middle")
                tag(110, y, 42, "S8", BLUE)
                wire((330, y), (MUX_L, y), dashed=True, width=1.3)
            elif g:
                sq = g[0]
                add(f'<circle cx="322" cy="{y}" r="6" fill="#ffffff" stroke="{INK}" stroke-width="1.3"/>')
                text(308, y + 4, f"sensor {name(sq)}" + (" (corner, not used)" if sq in CORNERS else ""), 11, "end")
                wire((328, y), (MUX_L, y), dashed=True, width=1.3)
            else:
                text(308, y + 4, "nothing assigned", 11, "end", GREY)
        wire((MUX_R, mid), (ESP_L, mid))
        text(730, mid - 6, f"data line {line}, low = magnet", 11, "middle")
        pin_left(mid, DATA[line - 1], ["input only", "input only", "input only", "input"][line - 1])
        wire((MUX_R, mid + 58), (MUX_R + 14, mid + 58), color=GREEN)
        tag(MUX_R + 14, mid + 58, 44, "S16", GREEN, "left")
    text(730, TOP + 3 * 224 + 97 + 18, "Never drive GPIO 18 on this version:", 12, "middle", RED, True)
    text(730, TOP + 3 * 224 + 97 + 34, "it shorts this multiplexer's output.", 12, "middle", RED, True)

    y = TOP + 97 + 75
    for i, (gpio, also) in enumerate([(12, ""), (14, ""), (16, "AUX bit 0")]):
        select(y + i * 36, gpio, f"S8 bit {i}", BLUE, also)
    y += 224
    for i, (gpio, also) in enumerate([(2, "AUX bit 1"), (15, "AUX bit 2"), (13, "")]):
        select(y + i * 36, gpio, f"S16 bit {i}", GREEN, also)


def select(y, gpio, net, color, also):
    wire((820, y), (ESP_L, y), color=color)
    pin_left(y, gpio, "output")
    tag(820, y, 78, net, color)
    if also:
        wire((734, y), (742, y), color=VIOLET)
        tag(734, y, 82, also, VIOLET)


def auxiliary():
    top = TOP + 4 * 224 + 26
    mid = top + 97
    text(90, top - 8, "Auxiliary multiplexer", 13, bold=True)
    box(MUX_L, top, MUX_R - MUX_L, 194, fill="#f8f3fb")
    text(500, mid - 8, "8-way", 13, "middle", bold=True)
    text(500, mid + 10, "auxiliary", 12, "middle")
    rows = [("external power, high = present", 0), ("charging, low = yes", 0), ("charging finished, low = yes", 0),
            ("battery voltage, analog", 0), ("\"vsAnalog\", analog, meaning unsure", 1), ("infrared sensor, analog", 1),
            ("board version, analog, count near 2000", 0), ("infrared sensor, analog", 1)]
    for i, (label, guess) in enumerate(rows):
        y = top + 20 + i * ROW
        text(MUX_L + 7, y + 4, str(i), 11, color=GREY)
        text(322, y + 4, label, 11, "end")
        wire((330, y), (MUX_L, y), dashed=bool(guess), width=1.3)
    wire((MUX_R, mid), (ESP_L, mid))
    text(730, mid - 6, "auxiliary output, digital and analog", 11, "middle")
    pin_left(mid, 36, "input only, ADC")
    wire((MUX_R, mid + 58), (MUX_R + 14, mid + 58), color=VIOLET)
    tag(MUX_R + 14, mid + 58, 48, "AUX", VIOLET, "left")


def driver(y, letter, address, uart, step, direction, belt):
    box(1260, y, 190, 120, fill="#f3f6fa")
    for py, s in ((uart, "UART"), (step, "STEP"), (direction, "DIR")): text(1268, py + 4, s, 11)
    text(1378, y + 40, f"TMC2209 {letter}", 13, "middle", bold=True)
    text(1378, y + 62, f"address {address}", 12, "middle")
    text(1378, y + 80, "R_sense 0.11 Ω", 12, "middle")
    wire((1378, y), (1378, y - 14), dashed=True)
    text(1386, y - 5, "motor supply", 11)
    wire((1450, y + 60), (1560, y + 60))
    wire((1500, y + 67), (1508, y + 53))
    text(1504, y + 45, "4 wires", 11, "middle")
    add(f'<circle cx="1588" cy="{y + 60}" r="28" fill="#ffffff" stroke="{INK}" stroke-width="1.6"/>')
    text(1588, y + 66, "M", 16, "middle", bold=True)
    text(1630, y + 56, f"Motor {letter}", 13, bold=True)
    text(1630, y + 74, f"belt {letter} = {belt}", 12)


def right_side():
    y = TOP + 10
    driver(y, "A", 0, y + 95, y + 30, y + 57, "y − x")
    pin_right(y + 30, 33, "STEP A", 1260)
    pin_right(y + 57, 32, "DIR A", 1260)
    pin_right(y + 140, 27, "TX1", 1200)
    pin_right(y + 167, 26, "RX1", 1200)
    driver(y + 192, "B", 3, y + 217, y + 252, y + 279, "x + y")
    pin_right(y + 252, 5, "STEP B", 1260)
    pin_right(y + 279, 17, "DIR B", 1260)
    wire((1260, y + 95), (1200, y + 95), (1200, y + 217), (1260, y + 217))
    dot(1200, y + 140)
    dot(1200, y + 167)
    text(1212, y + 146, "one UART for both,", 11)
    text(1212, y + 161, "115200 baud", 11)

    y = TOP + 380
    box(1260, y - 30, 190, 180, dashed=True)
    text(1355, y + 36, "Four magnet switches", 12, "middle", bold=True)
    text(1355, y + 56, "on when the GPIO is low,", 11, "middle")
    text(1355, y + 72, "one at a time", 11, "middle")
    text(1355, y + 92, "parts unknown", 11, "middle", GREY)
    for i, gpio in enumerate((19, 22, 21, 23)):
        yy = y + i * 40
        pin_right(yy, gpio, f"magnet {i + 1}", 1260)
        wire((1450, yy), (1530, yy))
        add(f'<path d="M1530 {yy}' + ' a8 8 0 0 1 16 0' * 4 + f'" fill="none" stroke="{INK}" stroke-width="1.6"/>')
        text(1610, yy + 4, f"Magnet {i + 1} on the carriage", 12)

    y = TOP + 580
    pin_right(y, 25, "buzzer", 1260)
    box(1260, y - 17, 190, 34)
    text(1355, y + 4, "Buzzer", 13, "middle", bold=True)

    y = TOP + 650
    pin_right(y, 1, "TX0", 1260)
    pin_right(y + 30, 3, "RX0", 1260)
    box(1260, y - 20, 190, 70, fill="#f3f6fa")
    text(1355, y + 12, "CH340", 13, "middle", bold=True)
    text(1355, y + 30, "USB to serial, 115200", 11, "middle")
    wire((1450, y + 15), (1560, y + 15))
    text(1505, y + 9, "USB data", 11, "middle")
    box(1560, y - 5, 130, 40)
    text(1625, y + 20, "USB-C socket", 12, "middle", bold=True)

    y = TOP + 760
    pin_right(y, 4, "held high", 1260, dashed=True)
    box(1260, y - 24, 190, 48, dashed=True)
    text(1355, y - 3, "Unknown", 13, "middle", bold=True)
    text(1355, y + 14, "stock holds this pin high", 11, "middle")

    y = TOP + 850
    box(1290, y, 250, 190, dashed=True)
    text(1415, y + 80, "Charger and supply", 13, "middle", bold=True)
    text(1415, y + 100, "not examined", 12, "middle", GREY)
    wire((1290, y + 30), (ESP_R, y + 30), dashed=True)
    text(1185, y + 24, "3.3 V", 11, "middle")
    text(ESP_R - 8, y + 34, "3V3", 11, "end")
    wire((1290, y + 95), (1250, y + 95), dashed=True)
    text(1242, y + 99, "motor and magnet supply", 11, "end")
    wire((1290, y + 160), (1250, y + 160), dashed=True)
    text(1242, y + 156, "status and voltages to", 11, "end")
    text(1242, y + 171, "auxiliary inputs 0 to 4", 11, "end")
    for i, (a, b) in enumerate((("Barrel jack", "needed by the motors"), ("USB-C socket", "enough for the ESP32"), ("Battery", "type not known"))):
        yy = y + 30 + i * 65
        wire((1540, yy), (1600, yy), dashed=True)
        box(1600, yy - 22, 170, 44)
        text(1685, yy - 3, a, 12, "middle", bold=True)
        text(1685, yy + 13, b, 11, "middle")


def footer(y):
    h = H - y - 30
    box(40, y, 560, h)
    text(56, y + 24, "Legend", 14, bold=True)
    wire((56, y + 46), (116, y + 46))
    text(130, y + 50, "seen on our board, or used by the maker's published source", 12)
    wire((56, y + 70), (116, y + 70), dashed=True)
    text(130, y + 74, "inferred, from the address map or the stock 3.x firmware", 12)
    tag(104, y + 95, 48, "S8", BLUE)
    text(130, y + 99, "net flag: flags of the same name are connected, bit 0 is the lowest", 12)
    text(56, y + 124, "Boxes are functions, not chips. Part numbers and chip count are not known.", 12)
    text(56, y + 146, "Squares: z and i are the lane files beside a and h, 0 and 9 the lane ranks.", 12)

    box(630, y, 620, h)
    text(646, y + 24, "What differs on version 1 (from the stock firmware and the published source)", 13, bold=True)
    rows = [("Pin", "Version 1", "Version 2 (this drawing)"), ("GPIO 18", "output, held high", "input, data line 4"),
            ("GPIO 36", "input, data line 4", "input, auxiliary multiplexer"), ("GPIO 4", "input, auxiliary multiplexer", "output, held high")]
    for i, r in enumerate(rows):
        yy = y + 54 + i * 26
        for x, s in zip((646, 750, 990), r): text(x, yy, s, 12, bold=i == 0)
        wire((646, yy + 8), (1234, yy + 8), color="#b8b8b8", width=1)

    box(1280, y, 580, h, width=2.4)
    text(1300, y + 32, "PRELIMINARY: logical, not traced on the board", 19, color=RED, bold=True)
    wire((1280, y + 48), (1860, y + 48))
    text(1300, y + 74, "Phantom chessboard, mainboard version 2", 15, bold=True)
    text(1300, y + 98, "Block-level schematic for the OpenPhantom project", 12)
    text(1300, y + 120, "Explanation and sources: docs/MULTIPLEXERS.md", 12)
    text(1300, y + 142, "Drawn by docs/schematic/draw.py. Not a document of the maker.", 12)


def draw(where):
    add(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" '
        f'font-family="Helvetica, Arial, sans-serif">')
    add("<title>Phantom mainboard version 2, preliminary logical schematic</title>")
    add(f'<rect width="{W}" height="{H}" fill="#ffffff"/>')
    text(40, 48, "Phantom mainboard, version 2", 28, bold=True)
    text(40, 78, "PRELIMINARY: logical, not traced on the board", 18, color=RED, bold=True)
    text(90, 110, "Piece sensors", 13, bold=True)
    end = TOP + 4 * 224 + 26 + 194           # bottom of the auxiliary multiplexer
    box(ESP_L, TOP - 30, ESP_R - ESP_L, end - TOP + 30, fill="#fbfaf3", width=2.4)
    text((ESP_L + ESP_R) / 2, TOP - 6, "ESP32-WROOM", 15, "middle", bold=True)
    matrix(where)
    auxiliary()
    right_side()
    footer(end + 40)
    add("</svg>")
    SVG.write_text("\n".join(svg) + "\n")


if __name__ == "__main__":
    wiring = read_wiring()
    draw(wiring)
    write_map(wiring)
