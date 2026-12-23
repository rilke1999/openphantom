#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the REST API of a running firmware, real or emulated.

    test/rest_smoke.py http://127.0.0.1:8080     (sim/esp32sim/run-openphantom.sh)

Starts new games and changes settings, then puts the settings back. Refuses to
run unless the firmware reports safe mode, so it can never move anything.
"""
import gzip, json, sys, time, urllib.error, urllib.request

base = (sys.argv[1] if len(sys.argv) > 1 else "http://127.0.0.1:8080").rstrip("/")
fails = checks = 0

def call(path, body=None, raw=None, ctype="application/json"):
    data = raw if raw is not None else None if body is None else json.dumps(body).encode()
    q = urllib.request.Request(base + "/api/v1" + path, data=data, headers={"Content-Type": ctype} if data is not None else {})
    try:
        with urllib.request.urlopen(q, timeout=10) as r: return r.status, json.loads(r.read())
    except urllib.error.HTTPError as e:
        t = e.read()
        try: return e.code, json.loads(t)
        except ValueError: return e.code, {"raw": t.decode(errors="replace")}

def check(name, got, want):
    global fails, checks
    checks += 1
    if got != want: fails += 1; print(f"FAIL {name}: got {got!r}, want {want!r}")

def error(name, path, body, code, err):
    c, j = call(path, body); check(name, (c, j.get("error")), (code, err))

s = call("/status")[1]
if not s.get("safe_mode"): sys.exit("The firmware is not in safe mode; not touching it.")
check("tested board", (s["board_version"], s["board_tested"]), (2, True))
with urllib.request.urlopen(base + "/", timeout=10) as r: check("web page", (r.status, b"Open<span>Phantom" in gzip.decompress(r.read())), (200, True))

# Motion is refused, bad input is named
for p in ("/home", "/centre", "/setup"): error("safe " + p, p, {}, 409, "safe_mode")
error("safe move", "/move", {"from": "e2", "to": "e4"}, 409, "safe_mode")
error("bad square", "/move", {"from": "z9", "to": "e4"}, 400, "bad_square")
error("bad goto", "/goto", {"x": 99, "y": 0}, 400, "out_of_range")
error("setup fen", "/setup", {"target": "nonsense"}, 400, "bad_fen")
check("stop", call("/stop", {})[0], 202)
check("not found", call("/nothing")[0], 404)
check("broken json", call("/config", raw=b"{oops")[0] >= 400, True)
check("array body", call("/config", raw=b"[1]")[0], 400)
check("form post is refused", call("/stop", raw=b"{}", ctype="text/plain")[0] >= 400, True)

# Settings: all or nothing, kept, restored
cfg = {x["name"]: x for x in call("/config")[1]["settings"]}
error("unknown", "/config", {"nope": 1}, 400, "unknown_setting")
error("range", "/config", {"speed": 2, "stall_jump": 99999}, 400, "out_of_range")
error("type", "/config", {"speed": "fast"}, 400, "not_a_number")
val = lambda n: next(x["value"] for x in call("/config")[1]["settings"] if x["name"] == n)
check("nothing half stored", val("speed"), cfg["speed"]["value"])
check("store", call("/config", {"speed": 2})[0], 200); check("stored", val("speed"), 2)
call("/config", {"speed": cfg["speed"]["value"]})
error("wifi ssid", "/wifi", {"ssid": ""}, 400, "bad_ssid")
error("wifi pass", "/wifi", {"ssid": "x", "pass": "short"}, 400, "bad_password")
error("wifi host", "/wifi", {"ssid": "x", "hostname": "a b"}, 400, "bad_hostname")

# Rules
old = call("/engine")[1]
call("/engine", {"enabled": False}); check("new", call("/game/new", {})[0], 200)
error("illegal", "/game/move", {"move": "e2e5"}, 409, "illegal_move")
error("garbage", "/game/move", {"move": "hello"}, 400, "bad_move")
error("fen", "/game/new", {"fen": "x"}, 400, "bad_fen")
for m in ("f2f3", "e7e5", "g2g4", "d8h4"): check(m, call("/game/move", {"move": m})[0], 200)
check("mate", call("/game")[1]["result"], "checkmate")
error("after mate", "/game/move", {"move": "a2a3"}, 409, "game_over")
call("/game/new", {})
for m in ("g1f3", "g8f6", "f3g1", "f6g8") * 2: call("/game/move", {"move": m})
check("repetition", call("/game")[1]["result"], "repetition")
call("/game/new", {"fen": "7k/P7/8/8/8/8/8/K7 w - - 0 1"}); call("/game/move", {"move": "a7a8n"})
check("promotion", call("/game")[1]["fen"].split()[0], "N6k/8/8/8/8/8/8/K7")

# Play against the engine: always our first pawn or knight move that is legal
error("engine side", "/engine", {"side": "green"}, 400, "bad_side")
error("engine setting", "/engine", {"settings": {"level": 99}}, 400, "out_of_range")
check("engine on", call("/engine", {"enabled": True, "side": "black", "max_millis": 500})[0], 200)
call("/game/new", {}); t0 = time.time(); replies = 0
for m in ("e2e4", "d2d4", "g1f3", "b1c3", "a2a3", "h2h3"):
    code, j = call("/game/move", {"move": m})
    if code != 200: continue                      # taken or blocked by a random reply
    for _ in range(40):
        g = call("/game")[1]
        if g["result"] != "ongoing" or g["turn"] == "white": break
        time.sleep(0.1)
    check("engine replied to " + m, (g["turn"], g["last_by"]), ("white", "engine")); replies += 1
check("engine played", replies >= 3, True)
# A new game during a search must not receive the old search's move
call("/engine", {"side": "white"}); call("/game/new", {}); call("/engine", {"enabled": False}); call("/game/new", {})
time.sleep(1); check("no stray move", call("/game")[1]["moves"], 0)
call("/engine", {k: old[k] for k in ("enabled", "side", "max_millis")})

e = call("/status")[1]
print(f"{checks} checks, {fails} failed; engine {old['name']}, heap free {e['heap_free']}, lowest {e['heap_low']}")
sys.exit(bool(fails))
