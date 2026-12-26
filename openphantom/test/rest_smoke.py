#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the REST API of a running firmware, real or emulated.

    test/rest_smoke.py http://127.0.0.1:8080     (sim/esp32sim/run-openphantom.sh)

Plays games, 30 of which stay in the list of finished games, and changes settings, then
puts the settings back. Refuses to run unless the firmware reports safe mode, so it can
never move anything.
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

def pgn(name):
    """Status, headers and text of /games/NAME.pgn"""
    try:
        with urllib.request.urlopen(f"{base}/api/v1/games/{name}.pgn", timeout=20) as r: return r.status, r.headers, r.read().decode()
    except urllib.error.HTTPError as e: return e.code, e.headers, ""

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
error("goto beyond the frame", "/goto", {"x": 0, "y": 0}, 400, "out_of_range")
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
error("radio", "/radio", {"mode": "fm"}, 400, "bad_mode"); error("radio, nothing", "/radio", {}, 400, "bad_mode")
check("sensor test", call("/sensor_test", {"on": True})[0], 200); check("sensor test runs", call("/game")[1].get("sensor_test"), True)
error("no move meanwhile", "/game/move", {"move": "e2e4"}, 409, "sensor_test")
call("/sensor_test", {"on": False}); check("sensor test over", call("/game")[1].get("sensor_test"), None)
call("/engine", {"enabled": False}); call("/game/new", {}); error("resign before the first move", "/game/resign", {}, 409, "no_moves")
for m in "e4", "e5", "Sf3", "Nc6", "Lb5": check("notation " + m, call("/game/move", {"move": m})[0], 200)
error("no such move", "/game/move", {"move": "Qh5"}, 400, "bad_move")
check("resign", call("/game/resign", {})[0], 200); g = call("/game")[1]; check("resigned", (g["result"], g.get("winner")), ("resigned", "white"))
call("/game/new", {}); error("draw before the first move", "/game/draw", {}, 409, "no_moves")
for m in "e4", "e5", "Bc4", "Nc6", "Qh5", "Nf6": call("/game/move", {"move": m})
l = call("/game/moves")[1]; check("moves", l["moves"], "e2e4 e7e5 f1c4 b8c6 d1h5 g8f6"); check("legal", (len(l["legal"].split()), "h5f7" in l["legal"], l["fen"].split()[1]), (43, True, "w"))
check("hint", call("/game/hint", {})[0], 200)
for _ in range(50):
    h = call("/game")[1].get("hint", {})
    if h.get("san"): break
    time.sleep(0.2)
check("the hint mates", (h.get("move"), h.get("san"), h.get("mate_in"), h.get("why")), ("h5f7", "Qxf7#", 1, ["mate"]))
call("/game/move", {"move": "Nf3"}); check("the hint is gone", call("/game")[1].get("hint"), None)
check("draw", call("/game/draw", {})[0], 200); g = call("/game")[1]; check("draw agreed", (g["result"], g.get("winner")), ("agreed", None))
check("draw in the PGN", "{Draw agreed} 1/2-1/2" in pgn("current")[2], True)
error("hint after the game", "/game/hint", {}, 409, "game_over"); check("no moves after it", call("/game/moves")[1]["legal"], "")
call("/game/new", {})
error("change sides, motors locked", "/game/change_sides", {}, 409, "safe_mode")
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
for m in ("f2f3", "e7e5", "g2g4"): call("/game/move", {"move": m})
error("review of a running game", "/game/review", {}, 409, "not_over")
check("d8h4", call("/game/move", {"move": "d8h4"})[0], 200)
check("mate", call("/game")[1]["result"], "checkmate")
check("review", call("/game/review", {})[0], 200)
for _ in range(100):
    v = call("/game/review")[1]
    if not v["running"]: break
    time.sleep(0.2)
check("review done", (v["done"], v["moves"], len(v["better"].split()), len(v["scores"].split())), (4, 4, 4, 4))
check("g4 is a blunder, the mate is best", (v["verdicts"][2:], v["scores"].split()[3]), ("xb", "-9999"))
top = call("/games")[1]["games"][0]; k = call(f"/games/{top['id']}/moves")[1]
check("kept game", (k["moves"], k["result"], k["fen"].split()[1]), ("f2f3 e7e5 g2g4 d8h4", "0-1", "w"))
check("no such kept game", call("/games/99999/moves")[0], 404); error("review of no game", "/game/review", {"game": 99999}, 404, "not_found")
call("/game/new", {}); call("/game/move", {"move": "e2e4"}); check("review of a kept game", call("/game/review", {"game": top["id"]})[0], 200)
call("/game/move", {"move": "e7e5"})                       # the running game goes on
for _ in range(100):
    v = call("/game/review")[1]
    if not v["running"]: break
    time.sleep(0.2)
check("kept game reviewed", (v["game"], v["done"], v["verdicts"][2:], call("/game")[1]["moves"]), (top["id"], 4, "xb", 2))
call("/game/new", {})
for m in ("f2f3", "e7e5", "g2g4", "d8h4"): call("/game/move", {"move": m})
error("after mate", "/game/move", {"move": "a2a3"}, 409, "game_over")
call("/game/new", {})
for m in ("g1f3", "g8f6", "f3g1", "f6g8") * 2: call("/game/move", {"move": m})
check("repetition", call("/game")[1]["result"], "repetition")
error("finish without a game on a server", "/game/finish", {"result": "time"}, 409, "not_online")
# A game on a server: Simon keeps out of it, five times the same position, and the server says how it ends
call("/engine", {"enabled": True, "side": "black"}); call("/game/new", {"online": True, "white": "Anna", "black": "Ben"})
for m in ("g1f3", "g8f6", "f3g1", "f6g8") * 3: call("/game/move", {"move": m})
g = call("/game")[1]; check("online: no draw after four times", (g["result"], g.get("online"), g["ply"]), ("ongoing", True, 12))
error("online: no hint", "/game/hint", {}, 409, "online_game")
for body, e in ({}, "bad_result"), ({"result": "checkmate", "winner": "white"}, "bad_result"), ({"result": "resigned"}, "bad_winner"), ({"result": "agreed", "winner": "white"}, "bad_winner"), ({"result": "time", "winner": "red"}, "bad_winner"):
    error(f"finish {body}", "/game/finish", body, 400, e)
check("online: finish", call("/game/finish", {"result": "time", "winner": "black"})[0], 200)
g = call("/game")[1]; check("online: finished", (g["result"], g.get("winner")), ("time", "black"))
error("online: finish twice", "/game/finish", {"result": "agreed"}, 409, "game_over")
call("/game/new", {"online": True})
for m in ("g1f3", "g8f6", "f3g1", "f6g8") * 4: call("/game/move", {"move": m})
check("online: a draw after five times", call("/game")[1]["result"], "repetition")
call("/engine", {"enabled": False}); call("/game/new", {"white": "", "black": ""}); check("the next game is not online", call("/game")[1].get("online"), None)
# An exercise: Simon keeps out, and it is not kept
time.sleep(3)                                            # the game before is stored a moment after its end
kept = [g["id"] for g in call("/games")[1]["games"]]
call("/engine", {"enabled": True, "side": "black"}); call("/game/new", {"practice": True, "fen": "4k3/8/8/8/8/8/3r4/3QK3 w - - 0 1"})
g = call("/game")[1]; check("practice", (g.get("practice"), g.get("online")), (True, None)); error("practice: no hint", "/game/hint", {}, 409, "practice_game")
for m in "d1d2", "e8e7", "d2d5", "e7f6": check("practice " + m, call("/game/move", {"move": m, "physical": False})[0], 200)
time.sleep(2); check("practice: Simon keeps out", call("/game")[1]["ply"], 4); check("practice: taken back", call("/game/takeback", {"moves": 1})[0], 200); check("one move back", call("/game")[1]["ply"], 3)
error("practice: finish is for servers", "/game/finish", {"result": "agreed"}, 409, "not_online"); call("/game/resign", {})
call("/engine", {"enabled": False}); call("/game/new", {}); check("practice ends", call("/game")[1].get("practice"), None)
with urllib.request.urlopen(base + "/api/v1/game") as r: check("an answer says that the line closes", r.headers["Connection"], "close")
time.sleep(3); check("practice is not kept", [g["id"] for g in call("/games")[1]["games"]], kept)
call("/game/new", {"fen": "7k/P7/8/8/8/8/8/K7 w - - 0 1"}); call("/game/move", {"move": "a7a8n"})
check("promotion", call("/game")[1]["fen"].split()[0], "N6k/8/8/8/8/8/8/K7")

# The coach: he warns, waits, and goes on when told; not with a clock. Then he gives up
def until(true, seconds=15):
    end = time.time() + seconds
    while time.time() < end:
        g = call("/game")[1]
        if true(g): return g
        time.sleep(0.1)
    return call("/game")[1]
call("/config", {"coach": 1}); call("/engine", {"enabled": True, "side": "black", "max_millis": 200})
blunder = {"fen": "4k3/8/2p5/8/8/8/3Q4/4K3 w - - 0 1"}
call("/game/new", blunder); call("/game/move", {"move": "Qd5"}); g = until(lambda g: "blunder" in g)
check("warned", (g["moves"], len(g.get("blunder", {}).get("better", "")), 0 < g.get("blunder", {}).get("waits_ms", 0) <= 20000), (1, 4, True))
time.sleep(2); check("he waits", call("/game")[1]["moves"], 1); check("play on", call("/game/play_on", {})[0], 200)
g = until(lambda g: g["moves"] == 2); check("he takes the queen", (g["last_move"], g.get("blunder")), ("c6d5", None))
call("/game/new", blunder); call("/game/move", {"move": "Qd5"}); until(lambda g: "blunder" in g); check("take the blunder back", call("/game/takeback", {})[0], 200)
g = call("/game")[1]; check("taken back", (g["moves"], g.get("blunder")), (0, None))
call("/game/new", {**blunder, "clock": "10+0"}); call("/game/move", {"move": "Qd5"}); g = until(lambda g: g["moves"] == 2, 8); check("no warning with a clock", g["moves"], 2)
call("/config", {"coach": 0}); call("/engine", {"settings": {"resign": 1}}); call("/game/new", {"fen": "4k3/7p/8/8/8/Q7/P5PP/R3K3 w - - 0 1"})
for m in ("g2g3", "h2h3", "h3h4"): call("/game/move", {"move": m}); g = until(lambda g: g["turn"] == "white" or g["result"] != "ongoing")
check("Simon gives up", (g["result"], g.get("winner"), g["moves"]), ("resigned", "white", 5))
call("/engine", {"enabled": False, "settings": {"resign": 0}}); call("/game/new", {})

# After the end: no warning any more, and the clock stands still
call("/config", {"coach": 1}); call("/engine", {"enabled": True}); call("/game/new", blunder); call("/game/move", {"move": "Qd5"}); until(lambda g: "blunder" in g)
call("/game/resign", {}); check("no warning after the end", call("/game")[1].get("blunder"), None)
call("/config", {"coach": 0}); call("/engine", {"enabled": False}); call("/game/new", {"clock": "10+0"}); call("/game/move", {"move": "e4"}); call("/game/resign", {}); time.sleep(0.3)
t = call("/game")[1]["clock"]; time.sleep(1.2); u = call("/game")[1]["clock"]
check("the last times stay", (t["white_ms"], t["black_ms"], u["running"]), (u["white_ms"], u["black_ms"], False))
# A replay does not wait for a review
g = call("/games")[1]["games"]; long = max(g, key=lambda x: x["moves"])
call("/game/new", {}); call("/game/review", {"game": long["id"]}); call("/show", {"action": "start", "list": [1], "seconds": 0})
g = until(lambda g: g["moves"] >= 2, 6); check("the replay runs at once", (g["moves"] >= 2, long["moves"] > 4 and call("/game/review")[1]["done"] == long["moves"]), (True, False)); call("/show", {"action": "stop"})
call("/game/new", {"fen": "2Q3rk/4Q1pp/1Q4Q1/3Q4/Q4Q2/2Q4Q/4Q3/1Q4QK w - - 0 1"}); check("at most 218 legal moves", len(call("/game/moves")[1]["legal"].split()), 218); call("/game/new", {})

# Names: in the game, in the PGN, in the list; the next game keeps them
check("names", call("/game/new", {"white": "Anna", "black": 'J\u00f6rg "J"'})[0], 200); g = call("/game")[1]; check("names in the game", (g.get("white"), g.get("black")), ("Anna", "J\u00f6rg J"))
for m in ("f2f3", "e7e5", "g2g4", "d8h4"): call("/game/move", {"move": m})
check("names in the PGN", '[White "Anna"]\n[Black "J\u00f6rg J"]' in pgn("current")[2], True)
for _ in range(20):
    n = call("/games")[1]["games"][0]
    if n["white"] == "Anna": break
    time.sleep(0.2)
check("names in the list", (n["white"], n["black"]), ("Anna", "J\u00f6rg J"))
call("/game/new", {}); check("names stay", call("/game")[1].get("white"), "Anna")
call("/game/players", {"white": "", "black": ""}); check("names gone", call("/game")[1].get("white"), None)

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
set_draws = lambda v: call("/engine", {"settings": {"draws": v}})
set_draws(0); c, j = call("/game/draw", {}); check("draw offered", (c, j.get("error")) in ((409, "draw_declined"), (200, None)), True)
set_draws(next(x["value"] for x in old["settings"] if x["name"] == "draws"))
# A new game during a search must not receive the old search's move
call("/engine", {"side": "white"}); call("/game/new", {}); call("/engine", {"enabled": False}); call("/game/new", {})
time.sleep(1); check("no stray move", call("/game")[1]["moves"], 0)
call("/engine", {k: old[k] for k in ("enabled", "side", "max_millis")})

# Finished games are kept and come back as PGN
def games(query=""): return call("/games" + query)[1]["games"]
def kept_after(last):
    for _ in range(30):                           # written when the board is at rest
        g = games()
        if g and g[0]["id"] > last: return g[0]
        time.sleep(0.1)
    return {}
for bad in ({}, {"unix": 5}, {"unix": "now"}, {"unix": 1798070399, "offset_minutes": 9999}): error(f"time {bad}", "/time", bad, 400, "bad_time")
check("time", call("/time", {"unix": 1798066799, "offset_minutes": 60})[0], 200)     # one second to midnight, local time
call("/game/new", {}); time.sleep(0.5); last = games()[0]["id"]
check("nothing to keep", call("/game/new", {})[0], 200); call("/game/move", {"move": "e2e4"}); call("/game/new", {}); time.sleep(0.5)
check("one move is not kept", games()[0]["id"], last)
for m in ("f2f3", "e7e5", "g2g4", "d8h4"): call("/game/move", {"move": m})
g = kept_after(last); check("kept", (g.get("white"), g.get("black"), g.get("result"), g.get("moves")), ("Human", "Human", "0-1", 4))
last = g["id"]; code, head, text = pgn(last)
check("date", g["date"] in ("2026.12.23", "2026.12.24"), True)
check("file", (code, head["Content-Type"], head["Content-Disposition"]), (200, "application/x-chess-pgn", f'attachment; filename="openphantom-{last}.pgn"'))
check("text", (text.split("\n\n")[1], f'[Date "{g["date"]}"]' in text, '[Result "0-1"]' in text), ("1. f3 e5 2. g4 Qh4# 0-1", True, True))
check("same as the running game", pgn("current")[2], text)
call("/game/new", {}); time.sleep(0.5); check("kept once", games()[0]["id"], last)
fen = "4k3/P7/8/8/8/8/8/4K3 w - - 0 60"; call("/game/new", {"fen": fen})
for m in ("a7a8n", "e8e7", "a8c7", "e7d6"): call("/game/move", {"move": m})
check("running", pgn("current")[2].split("\n\n")[1], "60. a8=N Ke7 61. Nc7 Kd6 *" if call("/game")[1]["result"] == "ongoing" else "60. a8=N {Not enough material} 1/2-1/2")
g = kept_after(last); check("draw", (g["result"], g["moves"], f'[FEN "{fen}"]' in pgn(g["id"])[2]), ("1/2-1/2", 1, True)); last = g["id"]
call("/game/new", {})
for m in ("e2e4", "e7e5", "g1f3", "b8c6", "f1b5"): call("/game/move", {"move": m})
call("/game/new", {}); g = kept_after(last); check("broken off", (g["result"], g["moves"], pgn(g["id"])[2].split("\n\n")[1]), ("*", 5, "1. e4 e5 2. Nf3 Nc6 3. Bb5 *")); last = g["id"]
# Sides that change hands
call("/engine", {"enabled": True, "side": "black", "max_millis": 50, "settings": {"level": 3}})
def turn(m, who="white"):
    call("/game/move", {"move": m})
    for _ in range(50):
        if call("/game")[1]["turn"] == who: return
        time.sleep(0.1)
turn("a2a3"); turn("h2h3"); call("/engine", {"enabled": False})
for m in ("a7a6", "a7a5", "b7b6", "h7h6"):
    call("/game/move", {"move": "b2b3" if call("/game")[1]["turn"] == "white" else m})
    if call("/game/move", {"move": m})[0] == 200: break
call("/game/new", {}); g = kept_after(last); check("both names", (g["white"], g["black"]), ("Human", "Human and Simon 3"))
check("comment", "{Human takes over}" in pgn(g["id"])[2].replace("\n", " "), True); last = g["id"]
# Lists and files
ids = [x["id"] for x in games()]; check("newest first", (ids, len(ids) <= 20), (sorted(ids, reverse=True), True))
check("older ones", [x["id"] for x in games(f"?before={ids[1]}")][:2], ids[2:4]); check("before all", games("?before=1"), [])
error("before what", "/games?before=x", None, 400, "bad_id")
for bad in ("0", "999999", "x", "", "4294967295", "99999999999", str(last) + "x"): check(f"no file {bad!r}", pgn(bad)[0], 404)
check("no such thing", call("/games/3")[0], 404)
for i in range(22):                               # longer than one reply
    call("/game/new", {})
    for m in ("f2f3", "e7e5", "g2g4", "d8h4"): call("/game/move", {"move": m})
    last = kept_after(last).get("id", last)
check("one page of the list", len(games()), 20)
code, _, text = pgn("all"); n = text.count("[Event "); listed = 0; before = ""
while g := games(before): listed += len(g); before = f"?before={g[-1]['id']}"
check("all of them", (code, n, text.endswith("0-1\n\n"), max(map(len, text.split("\n"))) <= 80), (200, listed, True, True))
call("/engine", {k: old[k] for k in ("enabled", "side", "max_millis")})
call("/engine", {"settings": {"level": next(x["value"] for x in old["settings"] if x["name"] == "level")}}); call("/game/new", {})

# The number of the half-move: a repeated one is not played again, a late one is refused
check("features", s["features"], ["ply", "lease", "alive", "times", "online", "practice"])
l = s["low_point"]; check("low point", (l["bytes"] >= s["heap_low"], l["bytes"] < 200000, l["at_ms"] <= s["uptime_s"] * 1000 + 999, isinstance(l["engine"], bool)), (True, True, True, True))
call("/engine", {"enabled": False}); call("/game/new", {}); check("new game", call("/game")[1]["ply"], 0)
def move(**b): c, j = call("/game/move", b); return c, j.get("error"), j.get("ply"), j.get("repeated", False)
check("first", move(move="e4", ply=0), (200, None, 1, False)); check("again", move(move="e4", ply=0), (200, None, 1, True)); check("again, other notation", move(move="e2e4", ply=0), (200, None, 1, True))
check("another one, late", move(move="d4", ply=0), (409, "stale_move", 1, False)); check("too early", move(move="e5", ply=2), (409, "stale_move", 1, False))
check("without a number", move(move="e5"), (200, None, 2, False)); check("again, after an answer", move(move="e4", ply=0), (200, None, 1, True))
check("the game is as it was", (call("/game")[1]["ply"], call("/game/moves")[1]["ply"], call("/game/moves")[1]["moves"]), (2, 2, "e2e4 e7e5"))
check("not legal", move(move="e2e4", ply=2), (409, "illegal_move", None, False))
for bad in (-1, "2", 1.5, True): error(f"ply {bad!r}", "/game/move", {"move": "d4", "ply": bad}, 400, "out_of_range")
check("take back, late", (call("/game/takeback", {"moves": 1, "ply": 1})[1].get("ply"), call("/game")[1]["ply"]), (2, 2))
check("take back", (call("/game/takeback", {"moves": 1, "ply": 2})[0], call("/game")[1]["ply"]), (200, 1)); check("and on", move(move="c5", ply=1), (200, None, 2, False))
call("/game/new", {})
for m in ("f3", "e5", "g4"): call("/game/move", {"move": m})
check("mate", move(move="Qh4", ply=3), (200, None, 4, False)); check("mate again", move(move="Qh4#", ply=3), (200, None, 4, True)); call("/game/new", {})

# The lease: one plays, the others watch
check("nobody has the board", (call("/status")[1]["lease"], call("/game")[1]["lease"]), (None, None))
for b, e in ({}, "bad_name"), ({"name": "x" * 41}, "bad_name"), ({"name": "a\nb"}, "bad_name"), ({"name": "A", "ttl_s": 4}, "out_of_range"), ({"name": "A", "ttl_s": 121}, "out_of_range"), ({"name": "A", "ttl_s": "x"}, "out_of_range"):
    error(f"lease {b}", "/lease", b, 400, e)
c, a = call("/lease", {"name": 'Jörg "1"', "ttl_s": 20}); check("taken", (c, a["holder"], a["ttl_s"], len(a["lease"])), (200, 'Jörg "1"', 20, 16)); A = a["lease"]
g = call("/game")[1]["lease"]; check("everybody sees who", (g["holder"], 0 < g["expires_in_s"] <= 20, A in json.dumps(call("/status")[1])), ('Jörg "1"', True, False))
for p, b in ("/game/move", {"move": "e4"}), ("/game/move", {"move": "e4", "lease": "wrong"}), ("/game/new", {}), ("/engine", {}), ("/config", {"speed": 3}), ("/home", {}), ("/lease", {"name": "B"}), ("/lease", {"lease": "wrong", "release": True}), ("/restart", {}):
    c, j = call(p, b); check(f"held {p} {b}", (c, j.get("error"), j.get("holder")), (409, "lease_held", 'Jörg "1"'))
check("stop is for all", call("/stop", {})[0], 202); check("time too", call("/time", {"unix": int(time.time())})[0], 200); check("asking too", call("/game/moves")[0], 200)
speed = next(x["value"] for x in call("/config")[1]["settings"] if x["name"] == "speed")
check("the holder plays", (call("/game/move", {"move": "e4", "lease": A})[0], call("/config", {"speed": speed, "lease": A})[0]), (200, 200))
check("renewed", {k: v for k, v in call("/lease", {"lease": A, "ttl_s": 60})[1].items() if k != "ok"}, {"lease": A, "holder": 'Jörg "1"', "ttl_s": 60})
c, b = call("/lease", {"name": "B", "take": True, "ttl_s": 5}); check("taken over", (c, b["holder"], b["lease"] != A), (200, "B", True)); error("the first one is out", "/game/move", {"move": "e5", "lease": A}, 409, "lease_held")
time.sleep(5.5); check("ran out", (call("/game")[1]["lease"], call("/game/move", {"move": "e5"})[0]), (None, 200))
check("late, but nobody came", call("/lease", {"lease": b["lease"]})[1]["lease"], b["lease"]); check("given back", (call("/lease", {"lease": b["lease"], "release": True})[1], call("/status")[1]["lease"]), ({"ok": True}, None))
check("given back twice", call("/lease", {"lease": b["lease"], "release": True})[0], 200); call("/game/new", {})

e = call("/status")[1]
print(f"{checks} checks, {fails} failed; engine {old['name']}, heap free {e['heap_free']}, lowest {e['heap_low']}")
sys.exit(bool(fails))
