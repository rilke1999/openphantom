# SPDX-License-Identifier: MIT
# /// script
# requires-python = ">=3.10"
# dependencies = ["pyyaml", "jsonschema", "openapi-spec-validator", "websocket-client"]
# ///
"""Does docs/openapi.yaml still describe the firmware?

    uv run openphantom/test/openapi_check.py                          against the source code
    uv run openphantom/test/openapi_check.py http://127.0.0.1:8080    and against a running board

The second form sends every example in the file and checks each answer and event against its schema. It starts
games and changes settings, so use it with the emulator or a safe-mode build. It refuses a board whose motors can move.
Not sent: what restarts the board or sets a password.
"""
import json, re, sys, threading, time, urllib.error, urllib.request
from pathlib import Path
import websocket, yaml
from jsonschema import Draft202012Validator
from openapi_spec_validator import validate

ROOT = Path(__file__).resolve().parents[2]
spec = yaml.safe_load((ROOT / "docs/openapi.yaml").read_text())
bad = []; checks = 0
def check(ok, text):
    global checks
    checks += 1
    if not ok: bad.append(text); print("FAIL", text)

# --- the file itself, and the source code
validate(spec)
src = ROOT / "openphantom/src"
rest = (src / "RestAdapter.cpp").read_text()
code = {("post", p) for p in re.findall(r'\bpost\("/api/v1(/[^"]+)"', rest)} | {("get", p) for p in re.findall(r'server_\.on\("/api/v1(/[^"]+)"', rest)}
code |= {("get", "/games/{name}.pgn"), ("get", "/games/{id}/moves"), ("get", "/events")}
file = {(m, p) for p, ms in spec["paths"].items() for m in ms if m in ("get", "post")}
check(code == file, f"endpoints: only in the code {sorted(code - file)}, only in the file {sorted(file - code)}")
schemas = spec["components"]["schemas"]
answers = set(re.findall(r'replyError\([^;]*?"([a-z_]+)"', rest))
game = (src / "GameController.cpp").read_text()
answers |= {c for c in re.findall(r'(?:return|\?|:) "([a-z_]+)"', game) if c.count("_") or c == "busy"} - {"fifty_moves", "wrong_move", "init_failed", "no_memory", "search_failed", "time_up"}
known = set(schemas["ErrorCode"]["enum"])
check(answers <= known, f"error codes missing in the file: {sorted(answers - known)}")
motion = set(re.findall(r'fail\("([a-z_]+)"\)', (src / "MotionCore.cpp").read_text())) | set(re.findall(r'error_ = "([a-z_]+)"', (src / "MotionCore.cpp").read_text()))
check(motion <= set(schemas["MotionError"]["enum"]), f"motion errors missing in the file: {sorted(motion - set(schemas['MotionError']['enum']))}")
table = re.findall(r'\{ "([a-z_]+)",', (src / "Settings.cpp").read_text())
check(set(table) == set(schemas["ConfigValues"]["properties"]), f"settings differ: {set(table) ^ set(schemas['ConfigValues']['properties'])}")
if len(sys.argv) < 2: print(f"{checks} checks, {len(bad)} failed (source code only)"); sys.exit(bool(bad))

# --- a running board
BASE = sys.argv[1].rstrip("/") + "/api/v1"
def validator(schema): return Draft202012Validator({**schema, "components": spec["components"]})
def deref(x): return deref(node(x["$ref"])) if "$ref" in x else x
def node(ref):
    x = spec
    for k in ref[2:].split("/"): x = x[k]
    return x
def call(method, path, body=None):
    q = urllib.request.Request(BASE + path, None if body is None else json.dumps(body).encode(), {"Content-Type": "application/json"}, method=method.upper())
    for _ in range(5):
        try:
            with urllib.request.urlopen(q, timeout=15) as r: return r.status, r.headers.get("Content-Type", ""), r.read()
        except urllib.error.HTTPError as e:
            if e.code != 503: return e.code, e.headers.get("Content-Type", ""), e.read()
            time.sleep(1)
    return 503, "", b"{}"
def judge(method, path, op, name, status, kind, raw):
    where = f"{method} {name}"
    if str(status) not in op["responses"]: check(False, f"{where}: status {status} is not in the file, {raw[:80]}"); return
    content = deref(op["responses"][str(status)]).get("content", {})
    kind = kind.split(";")[0]
    if content: check(kind in content, f"{where}: {kind} instead of {list(content)}")
    if kind != "application/json" or kind not in content: return
    errors = [f"{'/'.join(map(str, e.path))}: {e.message[:150]}" for e in validator(content[kind]["schema"]).iter_errors(json.loads(raw))]
    check(not errors, f"{where} {status}: {errors[:3]}")

status, _, raw = call("get", "/status")
if not json.loads(raw)["safe_mode"]: sys.exit("The motors of this board can move. Use the emulator or a safe-mode build.")
ws = websocket.create_connection(BASE.replace("http", "ws") + "/events", timeout=1)
messages, listening = [], True
def listen():                                          # at once: the board drops what nobody fetches
    while listening:
        try: messages.append(json.loads(ws.recv()))
        except websocket.WebSocketTimeoutException: pass
listener = threading.Thread(target=listen); listener.start()
LEAVE = {"/restart", "/reset", "/wifi", "/password"}
LOCKED = {p for p, m in spec["paths"].items() if "Motion" in m.get("post", {}).get("tags", [])} - {"/stop", "/speed"} | {"/game/change_sides"}   # safe mode refuses them
def prepare(path):                                     # so that the example has something to do
    for p, b in ("/sensor_test", {"on": False}), ("/show", {"action": "stop"}), ("/engine", {"enabled": False}), ("/game/new", {}): call("post", p, b)
    if path == "/game/finish": call("post", "/game/new", {"online": True}); call("post", "/game/move", {"move": "d4"})
    if path in ("/game/takeback", "/game/resign", "/game/draw"): [call("post", "/game/move", {"move": m}) for m in ("d4", "d5", "c4", "e6")]
    if path == "/game/review": [call("post", "/game/move", {"move": m}) for m in ("f3", "e5", "g4", "Qh4")]
    if path == "/show": call("post", "/show/pgn", {"pgn": "1. e4 e5 2. Nf3 Nc6 3. Bb5 a6"}); call("post", "/show", {"action": "start", "list": [1]})
for path, methods in spec["paths"].items():
    if "post" not in methods or path in LEAVE: continue
    op = methods["post"]
    media = deref(op["requestBody"])["content"]["application/json"]
    examples = {k: v["value"] for k, v in media.get("examples", {}).items()} or {"example": media["example"]}
    for name, body in examples.items():
        errors = [e.message for e in validator(media["schema"]).iter_errors(body)]
        check(not errors, f"{path} example {name} does not fit its own schema: {errors}")
        prepare(path)
        answer = call("post", path, body)
        judge("post", path, op, f"{path} {name}", *answer)
        check(answer[0] == 409 if path in LOCKED else answer[0] in (200, 202), f"{path} example {name}: {answer[0]} {answer[2][:80]}")
        if path == "/lease":                           # one has the board: what the others get to see, and that it ends
            got = json.loads(answer[2])["lease"]
            judge("post", "/game/move", spec["paths"]["/game/move"]["post"], "/game/move of another client", *call("post", "/game/move", {"move": "e4"}))
            for p in "/status", "/game": judge("get", p, spec["paths"][p]["get"], p + " with a lease", *call("get", p))
            for b in {}, {"lease": got, "ttl_s": 5}, {"lease": got, "release": True}, {}: judge("post", path, op, f"{path} {list(b)}", *call("post", path, b))
        if path == "/show": time.sleep(2.5); judge("get", path, methods["get"], "/show running", *call("get", "/show")); judge("get", "/game", spec["paths"]["/game"]["get"], "/game in the show", *call("get", "/game"))
call("post", "/sensor_test", {"on": False}); call("post", "/show", {"action": "stop"})
# A little game, so that the answers have something in them
call("post", "/engine", {"enabled": False}); call("post", "/game/new", {"clock": "1+1"})
for m in "e4", "d5", "exd5", "Qxd5", "Nc3": check(call("post", "/game/move", {"move": m})[0] == 200, f"move {m}")
for path, body in ("/game/move", {"move": "Kxz"}), ("/game/move", {"move": "e4", "ply": 0}), ("/game/move", {"move": "d4", "ply": 0}), ("/game/takeback", {"ply": 0}), ("/game/move", {"move": "Qh7"}), ("/move", {"from": "z9", "to": "e4"}), ("/config", {"nothing": 1}), ("/show", {"action": "dance"}), \
                  ("/engine", {"side": "red"}), ("/game/takeback", {"moves": 99}), ("/games", None), ("/show/pgn", {"pgn": "1. e5"}), ("/time", {"unix": 5}), ("/sound", {"sound": "drum"}):
    if body is not None: judge("post", path, spec["paths"][path]["post"], f"{path} {body}", *call("post", path, body))
judge("get", "/games", spec["paths"]["/games"]["get"], "/games?before=x", *call("get", "/games?before=x"))
for path, methods in spec["paths"].items():
    if "get" in methods and path != "/events": judge("get", path, methods["get"], path, *call("get", path.replace("{name}", "current")))
judge("get", "", spec["paths"]["/games/{name}.pgn"]["get"], "a game that does not exist", *call("get", "/games/99999.pgn"))
call("post", "/game/resign", {}); call("post", "/game/new", {}); time.sleep(1)
listening = False; listener.join()
types, event = {}, validator(schemas["Event"])
for m in messages:
    key = m["type"] + "/" + m.get("event", "")
    types[key] = types.get(key, 0) + 1
    e = [x.message[:120] for x in event.iter_errors(m)]
    if e: check(False, f"event {json.dumps(m)[:140]}: {e[:2]}")
check(len(types) > 5, f"few events: {types}")
print("events seen:", ", ".join(sorted(types)))
print(f"{checks} checks, {len(bad)} failed")
sys.exit(bool(bad))
