#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare what two firmwares did on the emulated board.

    compare.py STOCK.tl@FROM[-TO] OURS.tl@FROM[-TO] ...    (any number of pairs)

Give the seconds in which both did the same thing. Prints, for every pair, the
driver settings (chopper: toff/hstrt/hend/blank), currents, speeds, times, magnets and where the pieces ended, and
whether they agree within the tolerances below. Ends with the number of points
that agree.
"""
import math, re, sys

TOLERANCE = {"time s": (0.05, 0.06), "peak speed mm/s": (3, 0.03), "distance mm": (2, 0.02),
             "beyond target mm": (1, 0), "clearance mm": (2, 0), "stop contact mm": (0.5, 0)}

def load(spec):
    name, _, span = spec.partition("@")
    a, _, b = span.partition("-")
    a, b = float(a or 0), float(b or 1e9)
    # Registers as they stand when the span begins count too
    regs, out = {}, {"drivers": set(), "rest": set(), "moves": [], "pieces": [], "warnings": 0}
    path, held = [], None
    def settings():
        r = regs.get("1", {})
        g, c, i = r.get(0, 0), r.get(0x6C, 0), r.get(0x10, 0)
        return {"mode": "SpreadCycle" if g & 4 else "StealthChop", "microsteps": 1 << (8 - min(c >> 24 & 15, 8)),
                "interpolation": c >> 28 & 1, "chopper": "%d/%d/%d/%d" % (c & 15, c >> 4 & 7, c >> 7 & 15, c >> 15 & 3), "run": i >> 8 & 31, "hold": i & 31, "vsense": c >> 17 & 1}
    for line in open(name):
        p = line.split()
        if len(p) < 2: continue
        t, kind = float(p[0]), p[1]
        d = dict(x.split("=", 1) for x in p[2:] if "=" in x)
        if kind == "tmc" and "reg" in d:
            regs.setdefault(d["m"], {})[int(d["reg"], 0)] = int(d["value"], 0)
        if not a <= t <= b: continue
        if kind == "at": path.append((t, float(d["x"]), float(d["y"])))
        elif kind == "warning": out["warnings"] += 1
        elif kind == "grab": held = (t, d.get("magnet"))
        elif kind == "drop":
            out["pieces"].append({"piece": d["piece"], "to": d["x"].split(">")[1] + "," + d["y"].split(">")[1],
                                  "from": d["x"].split(">")[0] + "," + d["y"].split(">")[0],
                                  "clearance": float(d["clearance"]), "seconds": t - held[0] if held else 0})
        elif kind == "move":
            begin = float(d["from"])
            if begin < a: continue
            x, y = (list(map(float, d[k].split(">"))) for k in "xy")
            way = [q for q in path if begin - 0.02 <= q[0] <= t + 0.001]
            speed = [math.hypot(q[1] - o[1], q[2] - o[2]) / (q[0] - o[0]) for o, q in zip(way, way[3:]) if q[0] > o[0]]
            out["moves"].append({"begin": begin, "seconds": t - begin, "distance": math.hypot(x[1] - x[0], y[1] - y[0]),
                                 "peak": max(speed, default=0), "lost": int(d["lost"]), "set": settings()})
            out["drivers"].add(tuple(settings().items()))
        elif kind == "tmc":
            s = settings()
            if s["run"] < 9: out["rest"].add((s["run"], s["hold"]))
    return out

same = total = 0
def show(what, stock, ours, ok=None):
    global same, total
    if ok is None:
        slack = TOLERANCE.get(what)
        ok = stock == ours if slack is None else abs(stock - ours) <= max(slack[0], slack[1] * abs(stock))
    total += 1; same += ok
    f = lambda v: f"{v:.2f}" if isinstance(v, float) else str(v)
    print(f"  {'same ' if ok else 'DIFF '} {what:18} {f(stock):34} {f(ours)}")

for s, o in zip(sys.argv[1::2], sys.argv[2::2]):
    a, b = load(s), load(o)
    print(f"{s}  /  {o}")
    text = lambda d: "; ".join(" ".join(f"{v}" for _, v in t) for t in sorted(d))
    show("driver settings", text(a["drivers"]), text(b["drivers"]))
    show("current at rest", str(sorted(a["rest"])), str(sorted(b["rest"])))
    for i, (p, q) in enumerate(zip(a["pieces"], b["pieces"])):
        show("piece", p["piece"], q["piece"])
        show("time s", p["seconds"], q["seconds"])
        show("clearance mm", p["clearance"], q["clearance"])
        dx, dy = (float(u) - float(v) for u, v in zip(p["to"].split(","), q["to"].split(",")))
        show("ends at (1.5 mm)", p["to"], q["to"], math.hypot(dx, dy) <= 1.5)
    if len(a["pieces"]) != len(b["pieces"]): show("pieces moved", len(a["pieces"]), len(b["pieces"]))
    # Only moves long enough to reach the top speed say something about it
    pa, pb = (max((m["peak"] for m in r["moves"]), default=0.0) for r in (a, b))
    show("peak speed mm/s", pa, pb)
print(f"{same} of {total} points agree")
