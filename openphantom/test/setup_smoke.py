#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check password, event stream ticket and settings reset of a running firmware.

    test/setup_smoke.py http://127.0.0.1:8080     (sim/esp32sim/run-openphantom.sh)

ERASES the settings at the end, network and password included, and leaves one finished
game. So it refuses to run unless the firmware reports safe mode and has neither of the
two stored.
"""
import hashlib, http.client, json, os, socket, sys, time, urllib.parse

url = urllib.parse.urlparse(sys.argv[1] if len(sys.argv) > 1 else "http://127.0.0.1:8080")
where = (url.hostname, url.port or 80)
fails = checks = 0
md5 = lambda s: hashlib.md5(s.encode()).hexdigest()

def send(method, path, body=None, auth=None, host=None):
    c = http.client.HTTPConnection(*where, timeout=10)
    h = {"Content-Type": "application/json"} if body is not None else {}
    if auth: h["Authorization"] = auth
    if host: h["Host"] = host
    c.request(method, path, None if body is None else json.dumps(body), h)
    r = c.getresponse(); data = r.read(); c.close()
    return r.status, data, r.getheader("WWW-Authenticate") or ""

def field(challenge, name): return challenge.split(name + '="')[1].split('"')[0]

def answer(nonce, method, uri, password, nc=1, user="phantom", signed=None):
    """An Authorization header; signed: another address than the one named."""
    cn = os.urandom(8).hex(); n = f"{nc:08x}"
    resp = md5(":".join((md5(f"{user}:OpenPhantom:{password}"), nonce, n, cn, "auth", md5(f"{method}:{signed or uri}"))))
    return (f'Digest username="{user}", realm="OpenPhantom", nonce="{nonce}", uri="{uri}", algorithm=MD5, '
            f'response="{resp}", qop=auth, nc={n}, cnonce="{cn}"')

def nonce(): return field(send("GET", "/api/v1/status")[2], "nonce")

def call(method, path, body=None, password=None):
    auth = answer(nonce(), method, path, password) if password else None
    s, d, _ = send(method, path, body, auth)
    try: return s, json.loads(d)
    except ValueError: return s, {}

def websocket(query="", auth=None):
    """Status code of the handshake, and the open socket."""
    s = socket.create_connection(where, 10)
    s.sendall((f"GET /api/v1/events{query} HTTP/1.1\r\nHost: 192.168.4.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               f"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n" + (f"Authorization: {auth}\r\n" if auth else "") + "\r\n").encode())
    return int(s.recv(1024).split()[1]), s

def check(name, got, want):
    global fails, checks
    checks += 1
    if got != want: fails += 1; print(f"FAIL {name}: got {got!r}, want {want!r}")

s = call("GET", "/api/v1/status")[1]
if not s.get("safe_mode"): sys.exit("The firmware is not in safe mode; not touching it.")
if s["wifi_ssid"] or s["password_set"]: sys.exit("A network or a password is stored; not erasing it.")
check("setup network", s["setup_ap"], True)
speed = next(x for x in call("GET", "/api/v1/config")[1]["settings"] if x["name"] == "speed")

# Phones ask a server on the internet whether they get through, and are sent to the page
for host, path in (("captive.apple.com", "/hotspot-detect.html"), ("connectivitycheck.gstatic.com", "/generate_204"), ("example.com", "/")):
    check("sent to the page: " + host, send("GET", path, host=host)[0], 302)
for host in ("192.168.4.1", "openphantom.local", "OpenPhantom", "localhost:8080"): check("own name " + host, send("GET", "/", host=host)[0], 200)
check("search", call("POST", "/api/v1/networks", {})[0], 200)
n = call("GET", "/api/v1/networks")[1]; check("networks", (type(n["searching"]), type(n["networks"])), (bool, list))

# Without a password everything is open
check("open page", send("GET", "/")[0], 200)
check("open events", websocket()[0], 101)
for bad in ("short", "x" * 64, "pässwörter", 5, None):
    check(f"bad password {bad!r}", call("POST", "/api/v1/password", {"password": bad})[1].get("error"), "bad_page_password")
check("bad password with the network", call("POST", "/api/v1/wifi", {"ssid": "x", "page_password": "short"})[1].get("error"), "bad_page_password")
check("nothing stored", (call("GET", "/api/v1/status")[1]["wifi_ssid"], call("GET", "/api/v1/status")[1]["password_set"]), ("", False))

# With one, nothing is
PW = 'correct horse, "battery"'
check("set", call("POST", "/api/v1/password", {"password": PW})[0], 200)
for path in ("/", "/index.html", "/api/v1/status", "/api/v1/board", "/api/v1/ticket", "/api/v1/networks", "/api/v1/games", "/api/v1/games/all.pgn", "/nothing"): check("closed " + path, send("GET", path)[0], 401)
for path in ("/stop", "/home", "/wifi", "/password", "/reset", "/config", "/time"): check("closed POST " + path, call("POST", "/api/v1" + path, {"confirm": True, "password": ""})[0], 401)
check("closed events", websocket()[0], 401)
check("page with login", send("GET", "/", None, answer(nonce(), "GET", "/", PW))[0], 200)
check("status with login", call("GET", "/api/v1/status", password=PW)[1].get("password_set"), True)
check("wrong password", call("GET", "/api/v1/status", password=PW + "x")[0], 401)
check("wrong user", send("GET", "/api/v1/status", None, answer(nonce(), "GET", "/api/v1/status", PW, user="admin"))[0], 401)
check("basic login", send("GET", "/api/v1/status", None, "Basic cGhhbnRvbTp4")[0], 401)
check("garbage login", send("GET", "/api/v1/status", None, "Digest " + "x" * 300)[0], 401)

# An answer is good for one request, to one address, with a nonce of ours
S = "/api/v1/status"; n = nonce(); a = answer(n, "GET", S, PW, 1)
check("first use", send("GET", S, None, a)[0], 200)
code, _, ch = send("GET", S, None, a); check("sent again", (code, "stale=true" in ch), (401, True))
check("next number", send("GET", S, None, answer(n, "GET", S, PW, 2))[0], 200)
check("other address", send("GET", "/api/v1/board", None, answer(n, "GET", S, PW, 3))[0], 401)
check("address not signed", send("GET", "/api/v1/board", None, answer(n, "GET", "/api/v1/board", PW, 4, signed=S))[0], 401)
check("other method", send("POST", "/api/v1/stop", {}, answer(n, "GET", "/api/v1/stop", PW, 5))[0], 401)
check("made-up nonce", send("GET", S, None, answer("0" * 32, "GET", S, PW))[0], 401)
check("still good", send("GET", S, None, answer(n, "GET", S, PW, 6))[0], 200)

# Event stream
t = call("GET", "/api/v1/ticket", password=PW)[1]["ticket"]
code, ws = websocket("?ticket=" + t); check("ticket", code, 101)
check("ticket again", websocket("?ticket=" + t)[0], 401)
check("empty ticket", websocket("?ticket=")[0], 401)
check("ticket elsewhere", send("GET", S + "?ticket=" + call("GET", "/api/v1/ticket", password=PW)[1]["ticket"])[0], 401)
check("events with login", websocket("", answer(nonce(), "GET", "/api/v1/events", PW))[0], 101)

# A new password throws everybody out
check("change", call("POST", "/api/v1/password", {"password": "another one"}, PW)[0], 200)
check("old password", call("GET", S, password=PW)[0], 401)
ws.settimeout(5)
def closed():
    try:
        while (d := ws.recv(4096)):
            if d[-4:-2] == b"\x88\x02" or d[0] == 0x88: return True      # close frame
        return True
    except socket.timeout: return False
check("stream closed", closed(), True)
check("remove", call("POST", "/api/v1/password", {"password": ""}, "another one")[0], 200)
check("open again", send("GET", S)[0], 200)

# Reset. Finished games survive it, and every restart
for m in (None, "f2f3", "e7e5", "g2g4", "d8h4"): call("POST", "/api/v1/game/" + ("move" if m else "new"), {"move": m} if m else {})
time.sleep(1); games = call("GET", "/api/v1/games")[1]["games"]; pgn = send("GET", "/api/v1/games/all.pgn")[1]
check("game kept", games[0]["result"], "0-1")
check("not confirmed", call("POST", "/api/v1/reset", {})[1].get("error"), "not_confirmed")
call("POST", "/api/v1/config", {"speed": 2}); call("POST", "/api/v1/password", {"password": PW})
low = call("GET", S, password=PW)[1]["heap_low"]
check("reset", call("POST", "/api/v1/reset", {"confirm": True}, PW)[0], 200)
time.sleep(3); s = {}
for _ in range(40):
    try: code, s = call("GET", S); break
    except OSError: time.sleep(1)
check("password gone", s.get("password_set"), False)
check("setting back", next(x["value"] for x in call("GET", "/api/v1/config")[1]["settings"] if x["name"] == "speed"), speed["default"])
check("games still there", (call("GET", "/api/v1/games")[1]["games"], send("GET", "/api/v1/games/all.pgn")[1]), (games, pgn))
print(f"{checks} checks, {fails} failed; lowest free heap {low}")
sys.exit(bool(fails))
