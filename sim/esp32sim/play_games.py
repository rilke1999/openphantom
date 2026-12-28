#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Play against Simon on the emulated board, motors included, and check every move.

    play_games.py [--build DIR] [--sim FILE] [--out DIR] [--jobs N] [--seed N] [SCENARIO ...]

DIR is a motion build (PLATFORMIO_BUILD_FLAGS="-DOPENPHANTOM_SAFE_MODE=0" pio run),
FILE an esp32sim with the board model (README.md).
Without names all scenarios run, each on a board of its own (about 15 minutes);
--list names them.

The tool makes the person's moves over the API or by hand: it lifts a piece in the
emulator and puts it down elsewhere. It knows the rules itself, so it notices when
the game, the real pieces and the rules disagree. Exit code 1 if anything is wrong.
"""
import argparse, json, math, os, random, re, socket, subprocess, sys, time, traceback
import urllib.error, urllib.request
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"
MIDDLE_MM, CLEAR_MM = 5, 20       # allowed: off the middle, and between a carried piece and others
HAND_MM = 4                       # a person puts pieces down so far off the middle, per axis


# --- the rules ---------------------------------------------------------------
def name(s): return "abcdefgh"[s % 8] + str(s // 8 + 1)
def number(t): return "abcdefgh".index(t[0]) + 8 * (int(t[1]) - 1)

class Pos:
    """A position: b = 64 characters, a1 first; moves are texts such as e7e8q."""
    LINES = {"R": [(1, 0), (-1, 0), (0, 1), (0, -1)], "B": [(1, 1), (1, -1), (-1, 1), (-1, -1)],
             "N": [(1, 2), (2, 1), (-1, 2), (-2, 1), (1, -2), (2, -1), (-1, -2), (-2, -1)]}
    LINES["Q"] = LINES["K"] = LINES["R"] + LINES["B"]

    def __init__(self, fen=START):
        rows, turn, self.castle, ep = fen.split()[:4]
        rows = re.sub(r"\d", lambda m: "." * int(m[0]), rows).split("/")
        self.b, self.white = list("".join(reversed(rows))), turn == "w"
        self.ep = None if ep == "-" else number(ep)

    def placement(self):
        rows = ["".join(self.b[8 * r:8 * r + 8]) for r in range(7, -1, -1)]
        return re.sub(r"\.+", lambda m: str(len(m[0])), "/".join(rows))

    def key(self): return f"{self.placement()} {'w' if self.white else 'b'} {self.castle}"
    def mine(self, p, white=None): return p != "." and p.isupper() == (self.white if white is None else white)

    def targets(self, s):
        """Where the piece on s can go, its king's safety aside, castling left out."""
        p, x, y = self.b[s], s % 8, s // 8
        if p in "Pp":
            d = 1 if p == "P" else -1
            for dx in (-1, 0, 1):
                if not (0 <= x + dx < 8 and 0 <= y + d < 8): continue
                t = 8 * (y + d) + x + dx
                if dx and (self.b[t] != "." and self.mine(self.b[t], p == "p") or t == self.ep): yield t
                if not dx and self.b[t] == ".":
                    yield t
                    if y == (1 if d == 1 else 6) and self.b[t + 8 * d] == ".": yield t + 8 * d
            return
        for dx, dy in self.LINES[p.upper()]:
            u, v = x + dx, y + dy
            while 0 <= u < 8 and 0 <= v < 8 and not self.mine(self.b[8 * v + u], p.isupper()):
                yield 8 * v + u
                if self.b[8 * v + u] != "." or p in "NnKk": break
                u, v = u + dx, v + dy

    def attacked(self, s, white):
        """Does this side attack the square? Put a piece there, so that pawns count too."""
        was, self.b[s] = self.b[s], "p" if white else "P"
        ep, self.ep = self.ep, None
        hit = any(s in self.targets(i) for i, p in enumerate(self.b) if self.mine(p, white))
        self.b[s], self.ep = was, ep
        return hit

    def check(self, white=None):
        white = self.white if white is None else white
        return self.attacked(self.b.index("K" if white else "k"), not white)

    def moves(self):
        out = []
        for s, p in enumerate(self.b):
            if not self.mine(p): continue
            last = p in "Pp" and s // 8 == (6 if self.white else 1)
            for t in self.targets(s):
                if self.b[t] not in "Kk": out += [name(s) + name(t) + q for q in ("qrbn" if last else [""])]
        out = [m for m in out if not self.apply(m).check(self.white)]
        r = 0 if self.white else 56
        for right, way, king, rook in ("K", (5, 6), 6, 7), ("Q", (3, 2, 1), 2, 0):
            if (right if self.white else right.lower()) in self.castle and all(self.b[r + f] == "." for f in way) \
                    and not any(self.attacked(r + f, not self.white) for f in (4, *way[:2])):
                out.append(name(r + 4) + name(r + king))
        return out

    def result(self, before=(), quiet=0):
        """before: the keys since the last capture or pawn move, quiet: the half-moves since then."""
        if not self.moves(): return "checkmate" if self.check() else "stalemate"
        if quiet >= 100: return "fifty_moves"
        left = "".join(self.b).replace(".", "").upper().replace("K", "")
        if not left or left in "BN": return "material"
        return "repetition" if [*before].count(self.key()) >= 3 else "ongoing"

    def parts(self, m):
        """What a move does on the board: (captured square or None, rook's way or None)."""
        s, t = number(m), number(m[2:])
        taken = t if self.b[t] != "." else (s // 8 * 8 + t % 8 if self.b[s] in "Pp" and t == self.ep else None)
        rook = None
        if self.b[s] in "Kk" and abs(s - t) == 2: rook = (t + 1, t - 1) if t > s else (t - 2, t + 1)
        return taken, rook

    def apply(self, m):
        n = Pos.__new__(Pos)
        n.b, n.white, n.ep = self.b[:], not self.white, None
        s, t = number(m), number(m[2:])
        taken, rook = self.parts(m)
        if taken is not None: n.b[taken] = "."
        n.b[t], n.b[s] = n.b[s], "."
        if m[4:]: n.b[t] = m[4].upper() if self.white else m[4]
        if rook: n.b[rook[1]], n.b[rook[0]] = n.b[rook[0]], "."
        if self.b[s] in "Pp" and abs(s - t) == 16: n.ep = (s + t) // 2
        lost = {0: "Q", 4: "KQ", 7: "K", 56: "q", 60: "kq", 63: "k"}
        n.castle = "".join(c for c in self.castle if c not in lost.get(s, "") + lost.get(t, "")) or "-"
        return n


# --- the emulated board ------------------------------------------------------
class Failed(Exception): pass

def flash_image(build, path):
    app0 = os.path.expanduser("~/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin")
    flash = bytearray(b"\xff" * 0x400000)
    for at, f in (0x1000, build + "/bootloader.bin"), (0x8000, build + "/partitions.bin"), (0xE000, app0), (0x10000, build + "/firmware.bin"):
        data = open(f, "rb").read()
        flash[at:at + len(data)] = data
    open(path, "wb").write(flash)

class Board:
    def __init__(self, a, name, fen=START, options="", wait=True, there=None):
        self.name, self.problems, self.notes = name, [], []
        self.file = os.path.join(a.out, name)
        self.pos, self.moves, self.simon = Pos(fen), 0, None        # simon: None or "white"/"black"
        self.misses = False                                         # a magnet without a piece is part of the test
        self.turned = False                                         # White sits at the far end
        self.flag = False                                           # somebody's time is up
        self.ended = False                                          # said once: a finished game is not compared
        self.quiet, self.keys, self.tray = int(fen.split()[4]), [self.pos.key()], []    # for draws; pieces in the outer lane
        self.stepped = 0.0                                          # when a motor was last seen to run
        self.off = {}                                               # squares filled by hand, and how far off
        self.closest, self.farthest, self.done, self.low = 999, 0, 0, 0
        self.now, self.asked, self.lines, self.judged = 0.0, 0, [], 0.0     # the timeline since the last check
        self.rnd = random.Random(f"{a.seed} {name}")
        with socket.socket() as s: s.bind(("127.0.0.1", 0)); port = s.getsockname()[1]
        self.url = f"http://127.0.0.1:{port}/api/v1"
        flash_image(a.build, self.file + ".bin")
        open(self.file + ".hand", "w").close(); open(self.file + ".tl", "w").close()
        self.timeline = open(self.file + ".tl")
        self.run = subprocess.Popen(
            [a.sim, "--chip", "esp32", "--flash-image", self.file + ".bin", "--boot", "rom", "--rom", a.rom,
             "--console", "uart0", "--wifi-sta", "ssid=OpenPhantom-setup", "--hostfwd", f"tcp:127.0.0.1:{port}-192.168.4.1:80",
             "--adc-raw", "36=1900", "--max-seconds", "36000", "--no-dump", "--board",
             f"phantom,fen={there or self.pos.placement()},hands={self.file}.hand,log={self.file}.tl{options}"],
            stdout=open(self.file + ".log", "w"), stderr=subprocess.STDOUT)
        try:
            self.until(lambda: self.get("/status"), 5, "the web server")
            if wait:                # centring everything first takes a minute; the scenario "centre" does it
                self.post("/config", centre_home=0); self.homed()
        except BaseException:
            self.close(); raise

    def close(self):
        self.run.terminate(); self.run.wait()
        log = open(self.file + ".log", errors="replace").read()
        for bad in "Guru Meditation", "Backtrace", "abort()", "Stack canary":
            if bad in log: self.wrong(f"console: {bad}")

    def wrong(self, text): self.say("WRONG " + text); self.problems.append(text)
    def note(self, text): self.say("note  " + text); self.notes.append(text)
    def say(self, text): print(f"{self.name:9} {self.now:7.1f}s  {text}", flush=True)

    # The API. Commands are never repeated: they could count twice.
    def api(self, path, body=None):
        r = urllib.request.Request(self.url + path, None if body is None else json.dumps(body).encode(), {"Content-Type": "application/json"})
        for tries in range(8):
            try: return json.load(urllib.request.urlopen(r, timeout=20 if body is not None else 5))
            except urllib.error.HTTPError as e:
                if e.code != 503 or body is not None: return json.load(e)
            except (OSError, ValueError, urllib.error.URLError) as e:
                if self.run.poll() is not None: raise Failed("the emulator has ended")
                if body is not None: raise Failed(f"POST {path}: {e!r}")
            time.sleep(0.3)
        raise Failed(f"GET {path}: no answer")
    def text(self, path):
        """A file from the board, None if this firmware does not have it."""
        try: return urllib.request.urlopen(self.url + path, timeout=20).read().decode()
        except urllib.error.HTTPError: return None
    def get(self, path): return self.api(path)
    def post(self, path, **body):
        r = self.api(path, body)
        if "error" in r: raise Failed(f"POST {path} {body}: {r['error']}")
        return r

    # The person. The emulator carries out every line within 20 ms of the board's time.
    def hand(self, *lines):
        if self.turned:                 # the tool speaks of the squares of the game, the emulator of places
            def place(m): return name(63 - number(m[1])) + (f"={m[2]}/{-float(m[3] or 0)}/{-float(m[4] or 0)}" if m[2] else "")
            lines = [l if l.startswith(("show", "wall", "fen")) else re.sub(r"\b([a-h][1-8])(?:=(\w)(?:/([-\d.]+)/([-\d.]+))?)?", place, l) for l in lines]
        with open(self.file + ".hand", "a") as f: f.write("".join(l + "\n" for l in lines))
    def look(self):
        """The real pieces: [(letter, x, y)] in mm from the board's centre. Also sets now."""
        self.asked += 1
        self.hand(f"show {self.asked}")
        real, end = [], time.time() + 20
        while time.time() < end:
            at = self.timeline.tell()
            line = self.timeline.readline()
            if not line.endswith("\n"): self.timeline.seek(at); time.sleep(0.01); continue
            t, text = line.rstrip().split(None, 1)
            if text.startswith("piece name="):
                w = text.split(); real.append((w[1][5:], float(w[2][2:]), float(w[3][2:])))
            elif text == f"hand show {self.asked}":
                self.now = float(t); return real
            elif text.startswith("at "): self.stepped = float(t)
            elif not text.startswith(("sg ", "tmc ", "hand show")): self.lines.append((float(t), text))
        raise Failed("the emulator has ended" if self.run.poll() is not None else "no answer to `show`: is phantom-board.patch up to date?")
    def pause(self, seconds):
        self.look(); end = self.now + seconds
        while self.now < end: time.sleep(0.01); self.look()
    def until(self, true, seconds, what):
        self.look(); end = self.now + seconds
        while not (r := true()):
            if self.now > end: raise Failed(f"waited {seconds} s for {what}; {self.state()}")
            time.sleep(0.05); self.look()
        return r

    def state(self):
        s, g = self.get("/status"), self.get("/game")
        return f"{s['state']} homed={s['homed']} error={s.get('last_error')} hit={s.get('last_hit')} matches={g['board_matches']} {g['fen']}"
    def idle(self):
        s = self.get("/status")
        return s if not s["busy"] and not s["queue_len"] else None
    def rest(self, seconds=60):
        """Wait until nothing is moving and nothing is planned."""
        self.pause(0.1)
        return self.until(lambda: self.idle() and (self.pause(0.1) or self.idle()), seconds, "the motors to rest")
    def homed(self):
        """Homing and what follows it; collisions belong to it."""
        self.until(lambda: (s := self.get("/status"))["homed"] or not s["busy"] and s.get("last_error"), 60, "homing")
        self.pause(0.3)
        s = self.rest(200)
        self.events(ignore=True)
        return s
    def home(self): self.post("/home"); self.pause(0.1); return self.homed()

    def events(self, ignore=False):
        """Judge what the motors have done since the last call."""
        self.look()
        lines, self.lines = self.lines, []
        if ignore: self.judged = self.now; return
        for i, (t, l) in enumerate(lines):
            begun = float(l[10:].split()[0]) if l.startswith("move from=") else t      # logged when it is over
            if begun < self.judged: continue
            if l.startswith(("warning", "reset", "stop")) or re.search(r" lost=[1-9]", l): self.wrong(f"timeline at {t} s: {l}")
            if l.startswith("magnet on=") and not self.misses and not any(x[1].startswith("grab") for x in lines[i + 1:i + 2]):
                self.wrong(f"timeline at {t} s: no piece where the magnet is: {l}")
            if l.startswith("drop"):
                near = float(l.rsplit("=", 1)[1])
                self.closest = min(self.closest, near)
                if near < CLEAR_MM: self.wrong(f"timeline at {t} s: {near} mm from another piece: {l}")

    def check(self, what):
        """Game, rules and real pieces agree, and nothing went wrong on the way."""
        real, g, s, bad = self.look(), self.get("/game"), self.get("/status"), len(self.problems)
        if " ".join(g["fen"].split()[:3]) != self.pos.key(): self.wrong(f"{what}: the game says {g['fen']}, expected {self.pos.key()}")
        want = {i: p for i, p in enumerate(self.pos.b) if p != "."}
        tray = []
        for p, x, y in real:
            if self.turned: x, y = -x, -y
            f, r = round(x / 50 + 4.5), round(y / 50 + 4.5)
            sq = 8 * (r - 1) + f - 1 if 1 <= f <= 8 and 1 <= r <= 8 else None
            place = name(sq) if sq is not None else f"tray {f},{r}"
            if sq is not None and want.pop(sq, None) != p: self.wrong(f"{what}: {p} stands on {place}, the game has {self.pos.b[sq]}")
            if sq is None: tray.append(p)
            ox, oy = self.off.get(sq, (0, 0))
            dx, dy = x - (f - 4.5) * 50, y - (r - 4.5) * 50
            off = min(math.hypot(dx - ox, dy - oy), math.hypot(dx, dy))     # as the hand left it, or put right by the motors
            if (ox, oy) == (0, 0): self.farthest = max(self.farthest, off)
            if off > MIDDLE_MM: self.wrong(f"{what}: {p} is {off:.1f} mm off the middle of {place}")
        if g["result"] == "checkmate" and self.simon:               # the king has left the board
            king = "K" if self.pos.white else "k"
            gone = [q for q, p in want.items() if p == king]
            if gone and king in tray: want.pop(gone[0]); tray.remove(king)
            elif s["homed"]: self.wrong(f"{what}: the mated king is still there")
        for sq, p in want.items(): self.wrong(f"{what}: no {p} on {name(sq)}")
        if sorted(tray) != sorted(self.tray): self.wrong(f"{what}: in the tray {tray}, expected {self.tray}")
        if s.get("last_error"): self.wrong(f"{what}: last_error {s['last_error']}; {s.get('last_hit')}")
        if not s["homed"]: self.wrong(f"{what}: not homed any more")
        if not g["board_matches"]:
            if g["result"] == "ongoing": self.wrong(f"{what}: board_matches is false")
            elif not self.ended: self.ended = True; self.wrong(f"{what}: board_matches stays false after the last move")
        due = "time" if self.flag else self.pos.result(self.keys, self.quiet)
        if g["result"] != due: self.wrong(f"{what}: result {g['result']}, expected {due}")
        self.events()
        if len(self.problems) == bad: self.say("ok    " + what)
        self.low = s["heap_low"]
        return g

    # --- playing
    def setup(self, fen=START, simon=None):
        """Another position on the board and in the game; the person sets up the pieces."""
        self.post("/engine", enabled=False)
        self.rest()
        self.simon = None
        self.anew(fen); self.refill()
        self.post("/game/new", fen=fen)
        self.matches()
        if simon: self.engine(simon)
    def anew(self, fen=START):
        self.pos, self.moves, self.off, self.quiet = Pos(fen), 0, {}, int(fen.split()[4])
        self.keys = [self.pos.key()]
    def refill(self): self.hand("fen " + (self.pos.placement()[::-1] if self.turned else self.pos.placement())); self.off, self.tray = {}, []
    def matches(self): return self.until(lambda: self.get("/game")["board_matches"], 5, "board_matches")
    def engine(self, side, level=1, millis=200):
        """Simon plays this colour, None: off."""
        self.simon = side
        if side: self.post("/engine", enabled=True, side=side, max_millis=millis, settings={"level": level})
        else: self.post("/engine", enabled=False)
    def simons(self): return self.simon == ("white" if self.pos.white else "black") and bool(self.pos.moves())

    def track(self, m, by="motor"):
        """Keep our own position; squares touched by the motors must be exact again."""
        if m not in self.pos.moves(): raise Failed(f"{m} is not legal in {self.pos.key()}")
        taken, rook = self.pos.parts(m)
        if by != "hand":
            for sq in number(m), number(m[2:]), taken, *(rook or ()): self.off.pop(sq, None)
            if taken is not None: self.tray.append(self.pos.b[taken])
            if (new := (m[4:].upper() if self.pos.white else m[4:])) and new in self.tray:      # the motors exchange the pawn
                self.tray.remove(new); self.tray.append("P" if self.pos.white else "p")
        if taken is not None or self.pos.b[number(m)] in "Pp": self.quiet, self.keys = -1, []
        self.pos, self.moves, self.quiet = self.pos.apply(m), self.moves + 1, self.quiet + 1
        # With an en passant to take it is another position than the same pieces later
        if not any(self.pos.b[number(n)] in "Pp" and number(n[2:]) == self.pos.ep for n in self.pos.moves()): self.keys.append(self.pos.key())
    def put(self, m, miss=None):
        """Make a move by hand: lift what is taken, then the piece, king before rook."""
        taken, rook = self.pos.parts(m)
        if taken is not None: self.hand(name(taken)); self.pause(0.3)
        for a, b in [(m[:2], m[2:4])] + ([(name(rook[0]), name(rook[1]))] if rook else []):
            d = miss or [round(self.rnd.uniform(-HAND_MM, HAND_MM), 1) for _ in range(2)]
            self.hand(a); self.pause(0.4)
            self.hand(f"{b}={self.pos.apply(m).b[number(b)]}/{d[0]}/{d[1]}"); self.off[number(b)] = d
    def swap(self, m):
        """The board cannot turn a pawn into a queen; the person does it."""
        p = self.pos.b[number(m[2:])]
        if m[4:] and p != ".": self.hand(m[2:4], f"{m[2:4]}={p}"); self.pause(0.8)

    def person(self, m, by):
        """The person's move, then wait until the game knows it."""
        if m not in self.pos.moves(): raise Failed(f"{m} is not legal in {self.pos.key()}")
        if by == "api": self.post("/game/move", move=m)
        else: self.put(m)
        self.until(lambda: self.get("/game")["moves"] > self.moves, 5, f"{m} by {by}")
        self.track(m, by); self.done += 1
    def reply(self):
        """Wait for Simon's move and take it over."""
        g = self.until(lambda: (g := self.get("/game")) and g["moves"] > self.moves and g, 90, "Simon's move")
        if g["last_by"] != "engine": self.wrong(f"last_by is {g['last_by']}")
        self.track(g["last_move"]); self.done += 1
        return g["last_move"]
    def settle(self, what, *moves):
        """All motors at rest, the board recognised: check it."""
        def ready():
            s, g = self.get("/status"), self.get("/game")
            return not s["busy"] and not s["queue_len"] and "sorting" not in g and (g["board_matches"] or s.get("last_error") or g["result"] != "ongoing")
        self.until(ready, 90, what)
        if self.get("/game")["result"] != "ongoing": self.pause(2); self.rest(); self.pause(1)      # the mated king leaves
        for m in moves: self.swap(m)
        return self.check(what)
    def play(self, m, by="api"):
        """One move of the person, Simon's answer, all checks."""
        self.person(m, by)
        moves, what = [m] if by == "api" else [], f"{m} by {by}"
        if self.simons(): moves.append(self.reply()); what += f", Simon {moves[-1]}"
        return self.settle(what, *moves)


# --- scenarios ---------------------------------------------------------------
def game(a):
    """a whole game: strong Simon against random moves, by hand and over the API in turn"""
    b = Board(a, "game"); yield b
    b.engine("black", level=8, millis=300)
    g = {"result": "ongoing"}
    while g["result"] == "ongoing" and b.moves < 160:
        g = b.play(b.rnd.choice(b.pos.moves()), "hand" if b.moves % 4 else "api")
    pgn = b.text("/games/current.pgn")
    if pgn and len(re.findall(r"\b[a-hKQRBNO]\S+", pgn.split("\n\n", 1)[1])) != b.moves: b.wrong(f"the PGN does not have {b.moves} half-moves: {pgn}")
    b.note(f"result {g['result']} after {b.moves} half-moves, {sum(p != '.' for p in b.pos.b)} pieces left")

def captures(a):
    """without Simon: both sides take whatever they can, so that the tray fills up"""
    b = Board(a, "captures"); yield b
    g = {"result": "ongoing"}
    while g["result"] == "ongoing" and b.moves < 44:
        moves = b.pos.moves()
        g = b.play(b.rnd.choice([m for m in moves if b.pos.parts(m)[0] is not None] or moves))
    b.note(f"{32 - sum(p != '.' for p in b.pos.b)} pieces taken in {b.moves} half-moves")

def simon_first(b, fen, want):
    """Simon has one good move here; he must find it and the board must make it."""
    b.setup(fen, "white" if " w " in fen else "black")
    m = b.reply()
    if m[:4] != want: b.wrong(f"Simon plays {m} instead of {want}")
    b.settle(f"Simon {m}", m)

def castling(a):
    """castling, both colours and sides: over the API, by hand, and by Simon as the only mate"""
    ready = "r3k2r/pppq1ppp/2npbn2/2b1p3/2B1P3/2NPBN2/PPPQ1PPP/R3K2R w KQkq - 0 1"
    b = Board(a, "castling", ready); yield b
    for by in "api", "hand":
        for pair in ("e1g1", "e8c8"), ("e1c1", "e8g8"):
            b.setup(ready)
            for m in pair: b.play(m, by)
    simon_first(b, "4Q1n1/8/8/8/3P3P/P4k2/6R1/4K2R w K - 0 1", "e1g1")
    simon_first(b, "8/8/6p1/4P3/5Q2/3k4/P1R4p/R3K3 w Q - 0 1", "e1c1")
    simon_first(b, "4k2r/8/5Kp1/3P3q/2p2P2/8/4r3/8 b k - 0 1", "e8g8")
    simon_first(b, "r3k3/p7/3K4/6r1/2P1q3/6p1/7P/8 b q - 0 1", "e8c8")

def pawns(a):
    """en passant and promotion: over the API, by hand, and by Simon"""
    ep, last = "4k3/2p5/8/3P1p2/4p1P1/8/3P4/4K3 b - - 0 1", "2r1k3/1P5P/8/8/8/8/p5p1/4KN2 w - - 0 1"
    b = Board(a, "pawns", ep); yield b
    for by in "api", "hand":
        b.setup(ep)
        for m in "c7c5", "d5c6", "f5g4", "d2d4", "e4d3": b.play(m, by)
        b.setup(last)
        for m in "b7c8q", "e8e7", "h7h8" + ("n" if by == "api" else "q"), "a2a1q", "e1f2", "g2f1q": b.play(m, by)
    b.setup("8/2K5/1P6/B2Pk3/3p3Q/3R4/4P3/8 w - - 0 1", "black"); b.play("e2e4", "hand")     # d4e3 is forced
    b.setup("8/3p4/4q3/4P3/4pb2/1r5k/7b/7K b - - 0 1", "white"); b.play("d7d5")              # e5d6 is forced
    simon_first(b, "7k/P5pp/8/8/8/8/6PP/6K1 w - - 0 1", "a7a8")
    simon_first(b, "6k1/6pp/8/8/8/8/p5PP/1N5K b - - 0 1", "a2b1")

def sides(a):
    """in mid-game: Simon changes colour and back, is switched off and on, and a new game starts"""
    b = Board(a, "sides"); yield b
    def some(): return b.rnd.choice(b.pos.moves())
    def simon(what): m = b.reply(); b.settle(f"Simon, {what}, {m}", m)
    b.engine("black"); b.play("e2e4"); b.play("g1f3", "hand")
    b.engine("white"); simon("now white")
    for by in "api", "hand": b.play(some(), by)
    b.engine("black"); simon("black again"); b.play(some(), "hand")
    b.engine(None)
    for by in "api", "hand", "hand", "api": b.play(some(), by)
    b.pause(3); b.check("Simon off, 3 s later")
    b.engine("black"); b.play(some())
    # Switched off while he carries a piece: he finishes the move
    b.person(some(), "hand"); m = b.reply(); b.pause(0.5); b.engine(None); b.settle(f"off during {m}", m)
    # At full strength he may have mated a player of random moves by now
    b.setup("r1bqk2r/ppp2ppp/2np1n2/2b1p3/2B1P3/2NP1N2/PPP2PPP/R1BQK2R w KQkq - 0 1"); b.engine("black", level=20, millis=5000)
    # A new game while he thinks, then one while he carries a piece
    for when in "thinks", "moves":
        b.person(some(), "hand")
        if when == "moves": b.engine("black"); b.events(ignore=True); b.reply(); carrying(b)
        else: b.until(lambda: b.get("/game")["engine_thinking"], 5, "Simon to think")
        b.post("/game/new", tidy=False); b.anew()
        b.pause(6); b.rest(); b.refill(); b.matches(); b.check(f"a new game while Simon {when}")
        b.play("d2d4", "hand"); b.play("c2c4")
    b.setup(START, "white"); simon("opening a new game"); b.play(some(), "hand")

def carried(b, what):
    """Wait for the end of a change of sides."""
    t = b.now
    b.until(lambda: "sorting" not in b.get("/game"), 600, "the pieces to change ends"); b.rest(); b.matches()
    b.note(f"{what}: {b.now - t:.0f} s"); b.check(what)

def turn(a):
    """the motors carry all pieces to the other end, and the game goes on there"""
    b = Board(a, "turn"); yield b
    for m in "e2e4", "d7d5", "e4d5": b.play(m)                # one piece in the tray
    b.engine("white"); b.engine(None)                         # so that Simon is black after the change
    b.post("/game/change_sides"); b.turned = True
    if b.api("/game/move", {"move": "d8d5"}).get("error") != "busy": b.wrong("a move is accepted while the pieces change ends")
    carried(b, "everything at the other end")
    b.play("d8d5"); b.play("b1c3", "hand"); b.play("d5a5", "hand")
    b.engine("black"); b.play("g1f3"); b.play(b.rnd.choice(b.pos.moves()), "hand")

def turnstop(a):
    """Stop while the pieces change ends; the person puts one right, and it goes on"""
    b = Board(a, "turnstop"); yield b
    b.setup("4k3/pp6/8/8/8/8/6PP/4K3 w - - 0 1")
    b.post("/game/change_sides"); b.turned = True; b.pause(4); b.events()
    # Until it has let go of a piece between two squares
    b.until(lambda: any(abs((v / 50 + 3.5) % 1 - 0.5) < 0.2 for _, *at in b.look() for v in at), 60, "a piece between two squares")
    b.post("/stop"); b.rest(); b.pause(1)
    if b.get("/game").get("sorting") != "stopped": b.wrong("Stop does not stop the change of sides")
    b.home(); b.post("/game/change_sides"); b.pause(3)
    g = b.get("/game"); b.note(f"after Stop: {g.get('sorting')}, from {g.get('from')} to {g.get('to')}")
    if g.get("sorting") == "waiting":                         # the person puts the piece where the page says
        there = ["."] * 64
        for p, x, y in b.look():
            f, r = 3.5 - x / 50, 3.5 - y / 50
            off = 50 * math.hypot(f - round(f), r - round(r))
            if off > 8 and -0.5 < f < 7.5 and -0.5 < r < 7.5: sq = number(g["to"]) if g.get("to") else None
            else: sq = 8 * round(r) + round(f) if 0 <= round(f) < 8 and 0 <= round(r) < 8 else None
            if sq is not None: there[sq] = p
        b.hand("fen " + "/".join("".join(c if c != "." else "1" for c in there[8 * r:8 * r + 8]) for r in range(7, -1, -1))[::-1]); b.tray = []
    carried(b, "goes on after Stop"); b.play(b.rnd.choice(b.pos.moves()))

def beside(a):
    """a piece put down so far beside the middle that the magnet leaves it behind: the board tries again"""
    b = Board(a, "beside", options=",grab=9"); b.misses = True; yield b
    b.setup("4k3/8/8/3p4/8/8/8/R3K2R w - - 0 1")
    def push(sq, dx, dy): b.hand(sq, f"{sq}={b.pos.b[number(sq)]}/{dx}/{dy}"); b.off[number(sq)] = (dx, dy); b.pause(1.5)
    push("a1", 9, 9); b.play("a1a4")
    push("d5", -9, 8); b.play("e8d7"); b.play("a4d4"); b.play("d7d6"); b.play("d4d5")       # and one to be taken
    n = open(b.file + ".log", errors="replace").read().count("left_behind")
    b.note(f"tried once more: {n} times")
    if n != 2: b.wrong(f"tried once more {n} times, expected 2")

def tidy(a):
    """a game with captures by the motors and by hand; "new game" puts every piece back, the taken ones too"""
    b = Board(a, "tidy"); yield b
    b.play("e2e4"); b.play("d7d5")
    # By hand, the taken pawn into the lane beside h5, then the own piece
    b.hand("d5", "h5=p/50/0"); b.pause(0.8); b.hand("e4", "d5=P"); b.until(lambda: b.get("/game")["moves"] > b.moves, 5, "e4d5"); b.track("e4d5")
    b.play("d8d5"); b.play("b1c3", "hand"); b.play("d5g2"); b.play("f1g2"); b.play("g8f6", "hand"); b.play("c3e4"); b.play("f6e4")
    g = b.get("/game"); b.note(f"in the lane: {g['lane']}")
    if sorted(g["lane"].values()) != sorted("pPPqN"): b.wrong(f"the taken pieces are not known: {g['lane']}")
    b.post("/game/new"); t = b.now
    if b.get("/game").get("sorting") != "running": b.wrong("it does not tidy up")
    b.until(lambda: "sorting" not in b.get("/game"), 200, "the pieces to go back"); b.rest(); b.anew(); b.tray = []; b.off = {}; b.matches()
    b.note(f"tidied up in {b.now - t:.0f} s"); b.check("everything back"); b.play("e2e4", "hand")

def hurry(a):
    """the game of 2026-12-23 on the real board: the next move comes while the motors still carry a taken piece away; then everything goes home"""
    b = Board(a, "hurry"); yield b
    for m in "e2e4 e7e5 d2d3 b8c6 g1f3 g8f6 c1g5 h7h6 h2h4".split(): b.play(m)
    for m in "h6g5 h4g5 h8h1 g5f6 d8f6".split(): b.post("/game/move", move=m); b.track(m); b.pause(1.2)      # five captures, nobody waits
    b.until(lambda: not (s := b.get("/status"))["busy"] and not s["queue_len"], 120, "the motors to finish"); b.pause(1); b.matches(); g = b.check("five captures in a hurry")
    b.note(f"in the lane: {g['lane']}")
    if sorted(g["lane"].values()) != sorted("BPRnp"): b.wrong(f"the taken pieces are not known: {g['lane']}")
    b.play("c2c4"); b.play("f8b4"); b.play("b1d2"); b.play("b4e7"); b.post("/game/resign"); b.post("/game/new"); b.anew(); b.tray = []; tidied(b, "every piece at home"); b.play("e2e4", "hand")
    # A new game while a taken piece is on its way
    b.play("d7d5"); b.events(); b.post("/game/move", move="e4d5"); b.pause(0.6); b.post("/game/new"); b.anew(); b.tray = []; tidied(b, "a new game while a piece is carried away")

def startpos(a):
    """setting up the starting position out of a game: the knight on f6 is nearer to e7 than the pawn on e5, but does not belong there"""
    b = Board(a, "startpos"); yield b
    for m in "e2e4", "e7e5", "f2f3", "g8f6": b.play(m)                       # as on the real board on 2026-12-23
    b.post("/setup", target="startpos"); b.anew(); b.tray = []; tidied(b, "every piece on its own square"); b.play("e2e4", "hand")
    b.play("d7d5"); b.play("e4d5"); b.play("d8d5"); b.post("/setup"); b.anew(); b.tray = []; tidied(b, "the taken ones too")

def kept(b): return b.pos, b.moves, b.quiet, list(b.keys), list(b.tray)
def back_to(b, was): b.pos, b.moves, b.quiet, b.keys, b.tray = was[0], was[1], was[2], list(was[3]), list(was[4]); b.off = {}
def tidied(b, what):
    b.until(lambda: "sorting" not in b.get("/game"), 120, what); b.rest(); b.off = {}; b.matches(); return b.check(what)

def takeback(a):
    """moves are taken back: a capture, castling, a promotion, and two at once against Simon"""
    b = Board(a, "takeback"); yield b
    b.setup("r3k3/1P6/8/3p4/4P3/8/8/R3K2R w KQq - 0 1")
    for m in "e4d5", "e1g1":
        was = kept(b); b.play(m); b.post("/game/takeback"); back_to(b, was); tidied(b, m + " taken back"); b.play(m); b.play(b.pos.moves()[0])
    was = kept(b); b.play(b.pos.moves()[0]); b.play(b.pos.moves()[-1]); b.play(b.pos.moves()[0]); b.post("/game/takeback", moves=3); back_to(b, was); tidied(b, "three moves taken back")
    b.setup(); b.engine("black"); was = kept(b); b.play("e2e4"); b.post("/game/takeback"); back_to(b, was); tidied(b, "two half-moves against Simon"); b.play("d2d4", "hand")
    for what, body in ("too many", {"moves": 99}),:
        try: b.post("/game/takeback", **body); b.wrong(what + " was accepted")
        except Failed as e: b.note(f"{what}: {str(e)[-40:]}")

def fetch(a):
    """a promoted pawn: the motors bring the piece from the lane, after a move by the API, and by hand if the setting says so"""
    b = Board(a, "fetch"); yield b
    b.setup("3qk3/P7/8/8/8/8/7p/3QK3 w - - 0 1")
    b.play("d1d8"); b.play("e8d8")                                 # both queens are in the lane now
    b.person("a7a8q", "api"); tidied(b, "a7a8q, the motors bring the queen")
    b.play("d8d7"); b.play("a8b8"); b.post("/config", promote=1)
    b.hand("h2"); b.pause(0.4); b.hand("h1=p"); b.until(lambda: b.get("/game")["moves"] > b.moves, 5, "h2h1"); b.track("h2h1q", "hand"); b.tray.remove("q"); b.tray.append("p"); b.pause(1); tidied(b, "h2h1q by hand, the motors bring the queen")
    b.post("/config", promote=0)

def correct(a):
    """a wrong move by hand: with the setting the motors put the piece back"""
    b = Board(a, "correct"); yield b
    b.post("/config", correct=1); b.play("e2e4")
    b.hand("e7"); b.pause(0.5); b.hand("d4=p"); b.off[number("d4")] = (0, 0)      # e7 to d4
    b.pause(1.5); b.rest(); b.off = {}; b.matches(); b.check("the wrong move is put back"); b.play("e7e5", "hand"); b.post("/config", correct=0)

def find(a):
    """a piece put down where no sensor sees it: the magnets look for it, on the likely squares first"""
    b = Board(a, "find"); yield b
    b.misses = True                                                 # pulling at empty squares belongs to it
    def told(): return b.get("/game")["moves"] > b.moves
    def lands(m, dx, dy, seconds, how):
        """The move m by hand, the piece dx, dy mm beside the middle."""
        b.events(); b.put(m, miss=(dx, dy)); b.pause(3)
        if told(): b.wrong(f"{m}, {dx}/{dy} mm beside the middle, is seen, so this tests nothing")
        t = b.now; b.until(told, seconds, f"{m}, {how}"); took = b.now - t + 3
        b.track(m, "hand"); b.off = {}; b.rest(); b.matches(); b.check(f"{m}, {how}: known after {took:.0f} s"); b.events(ignore=True)
        return took
    lands("e2e4", 0, 21, 40, "a pawn")
    lands("g8f6", -15, 15, 40, "a knight")
    lands("d2d4", 18, 0, 40, "a pawn"); lands("e7e5", 0, -21, 40, "a pawn")
    lands("d4e5", 0, 21, 25, "a capture"); lands("f6e4", 15, 15, 25, "a capture")
    # A queen can go far; a sensor that has seen her for a moment saves the way
    slow = lands("d1d4", 0, 21, 150, "a queen")
    b.play("b8c6", "hand"); b.events()
    b.hand("d4"); b.pause(0.4); b.hand("a4=Q"); b.pause(0.2); b.hand("a4", "a4=Q/0/21"); t = b.now
    b.until(told, 25, "a queen that a sensor has seen for a moment"); b.note(f"{b.now - t:.0f} s instead of {slow:.0f}")
    b.track("d4a4", "hand"); b.rest(); b.matches(); b.check("d4a4, seen for a moment"); b.events(ignore=True)

def findhand(a):
    """the same with a piece put back badly, one that stays in the hand, castling, the setting, White at the far end"""
    b = Board(a, "findhand"); yield b
    b.misses = True
    def told(): return b.get("/game")["moves"] > b.moves
    b.play("e2e4", "hand"); b.events()
    # Put back, badly: no move
    b.hand("a7"); b.pause(0.4); b.hand("a7=p/0/-21"); b.pause(9); b.rest(120); b.matches(); b.check("a7 put back"); b.events(ignore=True)
    # In the hand: looked for once, then no more; put down during the search it counts as ever
    b.hand("h7"); b.pause(9); b.rest(120); b.pause(12)
    if (s := b.idle()) is None or s.get("last_error"): b.wrong(f"after a search for a piece in a hand: {b.state()}")
    b.hand("h7=p"); b.matches(); b.hand("h7"); b.until(lambda: b.get("/status")["state"] == "searching", 15, "the search")
    b.hand("h5=p"); b.until(told, 20, "h7h5 during the search"); b.track("h7h5", "hand"); b.rest(); b.matches(); b.check("h7h5 during the search"); b.events(ignore=True)
    # Castling, the king badly, then the rook
    b.setup("4k3/8/8/8/8/8/8/4K2R w K - 0 1"); b.misses = True
    b.hand("e1"); b.pause(0.4); b.hand("g1=K/0/21"); b.pause(9); b.rest(60); b.hand("h1"); b.pause(0.4); b.hand("f1=R/0/21")
    b.until(told, 60, "castling"); b.track("e1g1", "hand"); b.off = {}; b.rest(); b.matches(); b.check("castling, both beside the middle"); b.events(ignore=True)
    # After Stop, or with the setting at 0, nothing moves
    b.post("/config", find_move=0); b.hand("e8"); b.pause(0.4); b.hand("e7=k/0/21"); b.pause(15)
    if told() or b.idle() is None: b.wrong("it looks for a piece although the setting is 0")
    b.post("/config", find_move=8); b.hand("e7", "e7=k"); b.until(told, 5, "e8e7"); b.track("e8e7", "hand"); b.off = {}; b.matches(); b.check("e8e7")
    # White at the far end, against Simon
    b.post("/config", turned=1); b.turned = True; b.post("/game/new", tidy=False); b.anew(); b.refill(); b.pause(1); b.matches(); b.events(ignore=True)
    b.engine("black"); b.hand("g1"); b.pause(0.4); b.hand("f3=N/0/-21"); b.until(told, 60, "g1f3, turned"); b.track("g1f3", "hand"); b.off = {}
    b.events(ignore=True); b.misses = False; m = b.reply(); b.settle(f"g1f3 found with White at the far end, Simon {m}", m)

def ahead(a):
    """Simon thinks on the person's time: with the move he expects he answers sooner, with another one as well as ever"""
    b = Board(a, "ahead"); yield b
    b.setup("r1bqk2r/pp2bppp/2n1pn2/3p4/3P4/2N2N2/PP2BPPP/R1BQ1RK1 w kq - 4 9", "black"); b.engine("black", level=20, millis=4000); b.post("/engine", settings={"book": 0})
    took = {True: [], False: []}
    for i in range(7):
        expects = i and b.until(lambda: b.get("/engine").get("expects"), 5, "Simon to think ahead")
        if i: b.pause(5)
        expected = i % 2 == 1
        m = expects if expected else b.rnd.choice([m for m in b.pos.moves() if m != expects and b.pos.parts(m) == (None, None) and not m[4:]])
        r = b.post("/game/move", move=m)
        if not r.get("id"): b.wrong(f"the answer to a move names no movement: {r}")
        b.until(lambda: b.get("/game")["moves"] > b.moves, 5, m); b.track(m); m2 = b.reply(); e = b.get("/engine")
        b.settle(f"{m}{' as expected' if expected else ''}, Simon {m2} after {e['last_search']['millis']} ms, depth {e['last_search']['depth']}", m, m2)
        if "error" in e: b.wrong(f"Simon: {e['error']}")
        if i: took[expected].append(e["last_search"]["millis"])
    b.note(f"he thought for {took[True]} ms after the expected move, {took[False]} ms after another one")
    if sum(took[False]) < 2 * sum(took[True]): b.wrong("he is not sooner after the move he expects")

def twice(a):
    """the answer to a move gets lost, and it is sent again; another page comes too late; then one has the board and the others watch"""
    b = Board(a, "twice"); yield b
    def want(what, got, **fields):
        if any(got.get(k) != v for k, v in fields.items()): b.wrong(f"{what}: {got}, expected {fields}")
    def quiet(): return b.rnd.choice([m for m in b.pos.moves() if b.pos.parts(m) == (None, None) and not m[4:]])
    first = b.post("/game/move", move="e2e4", ply=0); want("the first move", first, ply=1, repeated=None)
    want("again while the motors run", b.post("/game/move", move="e2e4", ply=0), ply=1, repeated=True, id=first.get("id"))
    want("another move, too late", b.api("/game/move", {"move": "d2d4", "ply": 0}), error="stale_move", ply=1)
    b.track("e2e4"); b.settle("e2e4 sent twice", "e2e4")
    b.engine("black"); m = b.reply(); b.settle(f"Simon {m}", m)
    for sends in 1, 2:                       # at once, and when everything has long been over
        m, n = quiet(), b.moves
        first = b.post("/game/move", move=m, ply=n); b.track(m); m2 = b.reply()
        if sends == 2: b.settle(f"{m}, Simon {m2}", m, m2)
        want("again after Simon's answer", b.post("/game/move", move=m, ply=n), ply=n + 1, repeated=True, id=first.get("id"))
        b.settle(f"{m} again after Simon's {m2}", *(() if sends == 2 else (m, m2)))
        if b.get("/game")["ply"] != n + 2: b.wrong(f"the game stands at {b.get('/game')['ply']}, expected {n + 2}")
    # The lease
    key = b.post("/lease", name="Arena", ttl_s=120)["lease"]; m = quiet()
    for path, body in ("/game/move", {"move": m}), ("/home", {}), ("/game/new", {}): want(f"{path} of another page", b.api(path, body), error="lease_held", holder="Arena")
    b.post("/game/move", move=m, ply=b.moves, lease=key); b.track(m); m2 = b.reply(); b.settle(f"the holder {m}, Simon {m2}", m, m2)
    m = quiet(); b.person(m, "hand"); m2 = b.reply(); b.settle(f"a hand is never refused: {m}, Simon {m2}", m, m2)
    b.post("/lease", lease=key, release=True); m = quiet(); b.person(m, "api"); m2 = b.reply(); b.settle(f"given back: {m}, Simon {m2}", m, m2)

def misplaced(a):
    """a piece on a wrong square: the board says so, and neither the page nor Simon moves until it is put right"""
    b = Board(a, "misplaced"); yield b
    b.play("e2e4"); b.play("e7e5", "hand")
    def wrong(squares):
        b.until(lambda: b.get("/game").get("differs") == squares, 3, f"differs to be {squares}")
        if b.get("/game")["board_matches"]: b.wrong("board_matches is true")
    def refused(m, error):
        r = b.api("/game/move", {"move": m})
        if r.get("error") != error: b.wrong(f"{m}: answer {r}, expected {error}")
        b.pause(1)
        if b.get("/game")["moves"] != b.moves: b.wrong(f"{m} counts although the pieces stand wrong")
    b.hand("a2", "a5=P"); wrong({"missing": ["a2"], "extra": ["a5"]}); refused("g1f3", "board_differs"); refused("a2a3", "no_piece")
    b.hand("a5", "a2=P"); b.off.pop(number("a2"), None); b.matches(); b.play("g1f3")
    b.hand("h7"); wrong({"missing": ["h7"], "extra": []}); b.person("b8c6", "api"); b.rest()      # one in the hand is no obstacle
    b.hand("h7=p"); b.settle("b8c6 with a pawn in the hand")
    b.post("/game/move", move="f1c4", physical=False); b.track("f1c4", "hand"); b.pause(1); refused("g8f6", "board_differs")
    b.hand("f1", "c4=B"); b.matches(); b.play("g8f6")
    # The same while a move waits for the one before it: it is not made
    b.post("/game/move", move="b1c3"); b.track("b1c3"); carrying(b); b.hand("a7", "a4=p"); b.pause(0.2)
    b.post("/game/move", move="d7d6"); b.track("d7d6", "hand"); s = b.rest()
    if s.get("last_error") != "board_differs": b.wrong(f"a move that waited: error {s.get('last_error')}")
    b.hand("a4", "a7=p"); b.pause(0.5); b.hand("d7", "d6=p"); b.matches(); b.play("c3b1"); b.play("d6d5")
    # Somebody moves a piece while Simon is thinking
    b.engine("black", level=20, millis=4000)
    b.person("f3g1", "hand"); b.until(lambda: b.get("/game")["engine_thinking"], 5, "Simon to think"); b.hand("h2", "h5=P")
    b.until(lambda: not b.get("/game")["engine_thinking"], 30, "the end of his thinking"); b.pause(3)
    if b.get("/game")["moves"] != b.moves: b.wrong("Simon moves although a piece stands wrong")
    b.hand("h5", "h2=P"); m = b.reply(); b.settle(f"Simon {m}, now that the board is right", m)

SHORT = """[White "Anna"]
[Black "Ben"]

1. e4 d5 2. exd5 Qxd5 3. Nf3 {a comment} Bg4 4. Be2 Nc6 5. O-O O-O-O 1/2-1/2"""
def replay(a):
    """a PGN is played by the motors: pause, a move back and on, to its end; then a famous game, and everything goes home"""
    b = Board(a, "replay"); yield b
    b.post("/show/pgn", pgn=SHORT); b.post("/show", action="start", list=[0], repeat="off", seconds=0)
    moves = "e2e4 d7d5 e4d5 d8d5 g1f3 c8g4 f1e2 b8c6 e1g1 e8c8".split(); before = []
    def at(n, seconds=60):
        b.until(lambda: b.get("/game")["moves"] >= n, seconds, f"half-move {n}")
        while b.moves < b.get("/game")["moves"]: before.append(kept(b)); b.track(moves[b.moves])
    at(4); b.post("/show", action="pause"); b.rest(); at(4); b.pause(1); b.check("paused")
    n = b.moves
    b.post("/show", action="back"); back_to(b, before[n - 1]); del before[n - 1:]; tidied(b, "one move back")
    b.pause(2); b.check("still paused")
    b.post("/show", action="forward"); at(n); b.rest(); b.pause(0.5); b.check("one move on")
    b.post("/show", action="resume"); at(10, 120); b.rest(); b.pause(0.5); b.check("the end of the game")
    b.until(lambda: b.get("/show")["paused"], 30, "the pause at the end")
    if b.get("/games")["games"]: b.wrong("the replay is in the archive")
    b.post("/show", action="start", list=[7, 1], position=1); b.anew(); b.tray = []
    b.until(lambda: "sorting" not in b.get("/game"), 150, "the pieces to go back")
    b.until(lambda: b.get("/game")["moves"] >= 6, 90, "six moves of Morphy"); g = b.get("/game")
    if not g["show"]["title"].startswith("Paul Morphy"): b.wrong(f"plays {g['show']}")
    b.post("/show", action="stop"); b.anew(); b.tray = []; tidied(b, "everything home")
    if b.get("/show")["on"]: b.wrong("the show goes on")
    b.play("e2e4", "hand")

def afresh(a):
    """in the middle of a game the person sets up the pieces: a new game begins"""
    b = Board(a, "afresh"); yield b
    b.play("e2e4"); b.play("e7e5", "hand"); b.play("g1f3"); b.events(); b.look(); b.lines.clear()
    for x, y, p in ("f3", "g1", "N"), ("e5", "e7", "p"), ("e4", "e2", "P"): b.hand(x); b.pause(1.2); b.hand(f"{y}={p}"); b.pause(1.2)
    # The first and the last piece on their way back still look like one wrong move
    if sum(l == "sound hz=440" for _, l in b.lines) > 2: b.wrong("it beeps while the pieces are set up")
    b.until(lambda: b.get("/game")["moves"] == 0, 6, "a new game"); b.anew(); b.matches(); b.check("a new game by itself"); b.play("d2d4", "hand")

def blind(a):
    """the motor load cannot be read for a second while the pieces are centred, as when the WiFi is joined: home again, once, and go on"""
    b = Board(a, "blind", options=",mute=26/27.2", wait=False); yield b
    b.until(lambda: b.now > 27.5, 60, "the outage"); b.note(f"after it: {b.get('/status').get('last_error')}, homed {b.get('/status')['homed']}")
    b.until(lambda: b.get("/status")["homed"], 60, "homing again"); b.rest(200); b.events(ignore=True); b.matches(); b.check("all centred"); b.play("e2e4"); b.play("e7e5", "hand")
    if (n := open(b.file + ".log", errors="replace").read().count('"home","result":"start"')) != 2: b.wrong(f"homed {n} times")

def signhand(a):
    """four pawns choose WiFi, but a hand puts them back before the motors do: the game must not hang"""
    b = Board(a, "signhand", there="rnbqkbnr/ppp2ppp/8/3pp3/3PP3/8/PPP2PPP/RNBQKBNR", wait=False); yield b
    b.until(lambda: b.get("/status")["state"] == "homing", 20, "homing to begin")
    b.hand("d4", "d2=P", "e4", "e2=P", "d5", "d7=p", "e5", "e7=p")
    b.until(lambda: b.get("/status")["homed"] and "sorting" not in b.get("/game"), 90, "the game to be free"); b.rest(200); b.events(ignore=True); b.matches()
    b.note("last_home: " + str(b.get("/status").get("last_home"))); b.check("put back by hand"); b.play("e2e4", "hand")

def king(a):
    """check: the king trembles on its square; mate: it shakes and leaves the board. Simon on and off"""
    b = Board(a, "king"); yield b
    def pulls(since): return sum(l.startswith("grab piece=k") for t, l in b.lines if t > since)
    b.setup("4k3/8/8/8/8/8/4P3/R3K3 w - - 0 1", "black"); b.events(ignore=True)
    b.person("a1a8", "hand"); t = b.now; b.pause(6); b.look()
    if pulls(t) < 1: b.wrong("in check, but the king does not move")
    m = b.reply(); b.settle(f"check, Simon {m}", m)
    # Mate by hand, and by the motors
    for by in "hand", "api":
        b.setup("6k1/5ppp/8/8/8/8/8/R3K3 w - - 0 1", "black"); b.events(ignore=True)
        b.person("a1a8", by); b.pause(1); b.rest(); b.pause(1); b.rest(); b.check(f"mate, {by}")
        if b.get("/game").get("winner") != "white": b.wrong("White has won, the game says " + str(b.get("/game").get("winner")))
    b.setup("4k3/8/8/8/8/8/4P3/R3K3 w - - 0 1"); b.events(ignore=True); t = b.now
    b.person("a1a8", "hand"); b.pause(5); b.look()
    if pulls(t): b.wrong("without Simon the king has to stand still")

def resume(a):
    """the board is switched off in the middle of games: each goes on, with its clock, names and taken pieces"""
    b = Board(a, "resume"); yield b
    def off(what, matches=True):
        b.rest(); b.pause(1)
        was = b.get("/game"); pgn = b.text("/games/current.pgn"); b.events()
        b.post("/restart"); b.pause(1.5)
        b.until(lambda: b.get("/status")["homed"], 90, "homing after the restart"); b.pause(0.3); b.rest(200); b.events(ignore=True)
        if matches: b.matches()
        g = b.get("/game")
        for k in "fen", "ply", "moves", "last_move", "white", "black", "lane", "result":
            if g.get(k) != was.get(k): b.wrong(f"{what}: {k} is {g.get(k)}, before it was {was.get(k)}")
        if (g.get("clock") or {}).get("name") != (was.get("clock") or {}).get("name"): b.wrong(f"{what}: clock {g.get('clock')}, before {was.get('clock')}")
        if "clock" in g:
            d = [round(g["clock"][k] - was["clock"][k]) for k in ("white_ms", "black_ms")]; b.note(f"{what}: the clocks differ by {d} ms")
            if min(d) < -5 or max(d) > 9000 or g["clock"]["running"]: b.wrong(f"{what}: clock {g['clock']}, before {was['clock']}")
        if not g.get("resumed"): b.wrong(f"{what}: `resumed` is missing")
        if (now := b.text("/games/current.pgn")) != pgn: b.wrong(f"{what}: another PGN\n{pgn}\n{now}")
    b.post("/game/players", white="Anna"); b.post("/game/new", clock="10+5"); b.post("/config", centre_home=0)
    for m in "e2e4", "d7d5", "e4d5": b.play(m)
    b.play("d8d5", "hand"); b.play("b1c3")
    off("two pieces taken"); b.check("after the first restart")
    w = b.get("/game")["clock"]["black_ms"]; b.pause(3)
    if b.get("/game")["clock"]["black_ms"] != w: b.wrong("the clock runs although nobody has moved yet")
    b.play("d5e5", "hand")
    if b.get("/game").get("resumed"): b.wrong("`resumed` stays after a move")
    b.play("f1e2"); b.play("c8g4"); b.post("/game/takeback"); b.until(lambda: "sorting" not in b.get("/game"), 60, "the bishop to go back"); b.rest()
    b.pos = Pos(b.get("/game")["fen"]); b.moves -= 1; b.keys = [b.pos.key()]; b.quiet = int(b.get("/game")["fen"].split()[4]); b.matches(); b.check("one move taken back")
    off("a move taken back"); b.play("g8f6"); b.play("g1f3"); b.play("b8c6", "hand"); b.play("e1g1")
    off("castled"); b.check("after castling")

    # The power goes while the motors make a capture: the move does not count, and Simon waits until its pieces are back
    was = b.get("/game")["fen"]; b.rest(); b.pause(1); b.post("/restart"); b.post("/game/move", move="e5h2"); b.pause(2.5)
    b.until(lambda: b.get("/status")["homed"], 90, "homing"); b.rest(200); b.pause(1); b.events(ignore=True)
    if b.get("/game")["fen"] != was: b.wrong(f"after the interrupted move: {b.get('/game')['fen']}, expected {was}")
    if b.get("/game")["board_matches"]: b.wrong("the interrupted move has left no trace, so this test is worth nothing")
    b.post("/engine", enabled=True, side="black", settings={"level": 1}); b.pause(5)
    if b.get("/game")["ply"] != b.moves: b.wrong("Simon moves although pieces are missing")
    b.simon = "black"; b.refill(); m = b.reply(); b.settle(f"Simon {m} once the pieces are back", m); b.engine(None)
    if not b.pos.white: b.wrong("White should be to move")
    b.play(next(m for m in b.pos.moves() if b.pos.parts(m) == (None, None)))

    # Simon was to move: he does so without being asked
    b.rest(); b.pause(1); was = b.moves; b.post("/engine", enabled=True, side="black", max_millis=20000, settings={"level": 20}); b.simon = "black"; b.pause(1)
    b.post("/restart"); b.pause(2)
    if b.get("/game")["ply"] != was: b.wrong("Simon was too fast for this test")
    m = b.reply(); b.events(ignore=True); b.settle(f"Simon {m} after the restart", m)

    # A piece has been moved meanwhile: the board says which, and goes on when it is back
    b.engine(None); b.rest(); b.pause(0.5); b.hand("a7", "a5=p"); off("a pawn moved while it was off", matches=False)
    if b.get("/game").get("differs") != {"missing": ["a7"], "extra": ["a5"]}: b.wrong(f"differs: {b.get('/game').get('differs')}")
    b.hand("a5", "a7=p"); b.off = {}; b.matches(); b.play(next(m for m in b.pos.moves() if b.pos.parts(m) == (None, None)))

    # All pieces at home: a new game, and the old one is kept
    n = len(b.get("/games")["games"]); b.rest(); b.pause(1); b.anew(); b.refill(); b.post("/restart"); b.pause(1.5)
    b.until(lambda: b.get("/status")["homed"], 90, "homing"); b.rest(200); b.until(lambda: b.get("/game")["ply"] == 0, 10, "a new game"); b.matches(); b.events(ignore=True)
    if len(b.get("/games")["games"]) != n + 1: b.wrong("the unfinished game was not kept")
    b.play("d2d4", "hand"); b.play("d7d5")

    # A game that is over does not come back
    b.post("/game/resign"); b.pause(1); b.post("/restart"); b.pause(1.5); b.until(lambda: b.get("/status")["homed"], 90, "homing"); b.rest(200)
    if (g := b.get("/game"))["ply"] or g.get("resumed"): b.wrong(f"a game that was over goes on: {g['fen']}")

def clock(a):
    """a chess clock: stands still while the motors run, ends the game; beeps for wrong moves and at the end"""
    b = Board(a, "clock"); yield b
    def left(): c = b.get("/game")["clock"]; return c["white_ms"] / 1000, c["black_ms"] / 1000
    def heard(what):
        b.look(); n = [l for _, l in b.lines if l.startswith("sound hz")]; b.note(f"{what}: {n}"); return len(n)
    if b.api("/game/new", {"clock": "sand"}).get("error") != "bad_clock": b.wrong("a clock that does not exist is accepted")
    b.post("/game/new", clock="bullet-1"); b.engine("black", level=1, millis=300); b.matches(); b.pause(2)
    if left() != (60, 60): b.wrong(f"the clock runs before the first move: {left()}")
    b.play("e2e4", "hand"); w0, s0 = left(); t = b.now
    b.pause(5); w1, _ = left(); b.note(f"White thinks {b.now - t:.1f} s, the clock says {w0 - w1:.1f} s")
    if abs((w0 - w1) - (b.now - t)) > 1: b.wrong("the clock is wrong")
    m = "g1f3"; b.post("/game/move", move=m); b.track(m); w2, _ = left(); carrying(b); w3, s3 = left()
    if w2 - w3 > 0.3 or s0 - s3 > 0.3: b.wrong(f"the clock runs while the motors run: White {w2} to {w3}, Black {s0} to {s3}")
    m = b.reply(); b.settle(f"g1f3, Simon {m}", m)
    b.events(); b.look(); b.lines.clear()
    far = next(q for q in ("d5", "c5", "h5", "a5") if b.pos.b[number(q)] == ".")
    b.hand("d2", far + "=P"); b.pause(2.5)
    if heard(f"d2{far}, not a legal move") < 1: b.wrong("no beep for a wrong move")
    b.lines.clear(); b.hand(far); b.pause(1.5); b.hand("d2=P"); b.pause(2)
    if heard("the pawn is back"): b.wrong("a beep although nothing is wrong")
    b.until(lambda: b.get("/game")["result"] != "ongoing", 70, "White's time to be up"); b.flag = True
    if b.get("/game").get("winner") != "black": b.wrong("Black has won on time, the game says " + str(b.get("/game").get("winner")))
    b.pause(2)
    if heard("time is up") < 2: b.wrong("no beep when the time is up")
    if b.api("/game/move", {"move": "d2d4"}).get("error") != "game_over": b.wrong("a move after the time is up")
    t = b.text("/games/current.pgn") or ""
    if 'TimeControl "60"' not in t or "time forfeit" not in t or "0-1" not in t: b.wrong("PGN: " + t)
    b.check("time is up")

def checkclock(a):
    """a chess clock: nobody pays for the king that trembles in check, Simon does for his thinking"""
    b = Board(a, "checkclock"); yield b
    b.post("/engine", enabled=False); b.rest(); fen = "4k3/8/8/8/8/8/R7/4K3 w - - 0 1"
    b.anew(fen); b.refill(); b.post("/game/new", fen=fen, clock="10+0"); b.matches(); b.engine("black", level=1, millis=200)
    for m in "a2e2", "e2d2", "d2e2":
        if m not in b.pos.moves(): m = b.pos.moves()[0]
        t = b.get("/game")["clock"]["black_ms"]; b.play(m); u = b.get("/game")["clock"]["black_ms"]; b.note(f"{m}: Simon has used {(t - u) / 1000:.2f} s")
        if t - u > 700: b.wrong("he thinks 0.2 s; the rest was the board's")
    # But he pays for his own thinking
    b.setup(); b.post("/game/new", clock="10+0"); b.matches(); b.engine("black", level=20, millis=1500); b.post("/engine", settings={"book": 0})
    for m in "e2e4", "g1f3":
        t = b.get("/game")["clock"]["black_ms"]; b.play(m); u, n = b.get("/game")["clock"]["black_ms"], b.get("/engine")["last_search"]["millis"]
        b.note(f"{m}: Simon has thought {n / 1000:.2f} s and used {(t - u) / 1000:.2f} s")
        if abs(t - u - n) > 300: b.wrong("the clock does not agree with his thinking")
    b.post("/engine", settings={"book": 1})

def hint(a):
    """Simon advises the person: the move and why; a hand may move while he still thinks, also taking a piece. Then a draw, and the review of the game"""
    b = Board(a, "hint"); yield b
    def told(): h = b.get("/game").get("hint", {}); return h if h.get("san") else None
    def advise(): b.post("/game/hint"); return b.until(told, 10, "the hint")
    b.setup("4k3/8/8/3q4/4P3/8/8/4K3 w - - 0 1"); h = advise(); b.note(str(h))
    if h["move"] != "e4d5" or not h.get("why"): b.wrong(f"the queen hangs, the hint is {h}")
    b.check("a hint moves nothing")
    b.post("/game/hint"); b.play("e4d5", "hand")                   # asked again: the answer stays
    b.setup("r1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 0 1")
    b.post("/game/hint"); b.play("g8f6", "hand"); b.post("/game/hint"); b.play("f3e5", "hand"); b.post("/game/hint"); b.play("c6e5", "hand")
    if told(): b.wrong("the hint stays after a move")
    b.setup(); b.engine("black", level=3); b.play("e2e4"); h = advise(); b.play(h["move"])
    b.post("/engine", settings={"draws": 2, "book": 0}); b.play("h2h3" if "h2h3" in b.pos.moves() else b.pos.moves()[0]); b.post("/game/draw")
    g = b.get("/game")
    if g["result"] != "agreed" or g.get("winner"): b.wrong(f"a draw was agreed, the game says {g['result']}")
    b.post("/engine", settings={"draws": 1, "book": 1})
    if "1/2-1/2" not in (b.text("/games/current.pgn") or ""): b.wrong("the PGN does not say 1/2-1/2")
    try: b.post("/game/hint"); b.wrong("a hint after the end")
    except Failed: pass
    b.post("/game/review"); r = b.until(lambda: (r := b.get("/game/review"))["done"] == r["moves"] and r, 60, "the review")
    if len(r["verdicts"]) != b.moves or "-" in r["verdicts"]: b.wrong(f"the review says {r}")
    b.note(str(r)); b.rest()
    b.engine(None); b.post("/game/new"); b.anew(); b.tray = []; tidied(b, "a new game after the review")
    for m in "f2f3", "e7e5", "g2g4", "d8h4": b.play(m)
    b.post("/game/review"); b.post("/game/new"); b.anew(); tidied(b, "a new game during the review")
    if b.get("/game").get("review"): b.wrong("the review of the old game is still there")
    b.play("e2e4", "hand")

def coach(a):
    """a blunder by hand: Simon warns and waits; it is taken back; made again, he goes on by himself after 20 s. Then he gives up"""
    b = Board(a, "coach"); yield b
    b.post("/config", coach=1); b.setup("4k3/8/2p5/8/8/8/3Q4/4K3 w - - 0 1", simon="black")
    warned = lambda: b.get("/game").get("blunder")
    was = kept(b); b.person("d2d5", "hand"); b.note(f"warned: {b.until(warned, 10, 'the warning')}"); b.pause(5)
    if b.get("/game")["moves"] != b.moves: b.wrong("Simon does not wait")
    b.post("/game/takeback"); back_to(b, was); tidied(b, "the blunder is taken back")
    b.person("d2d5", "hand"); b.until(warned, 10, "the second warning"); t = b.now; m = b.reply(); b.note(f"Simon went on after {b.now - t:.0f} s")
    if not 15 < b.now - t < 24: b.wrong("that should be 20 s")
    b.settle(f"d2d5 by hand, Simon {m}")
    b.post("/config", coach=0); b.setup("4k3/7p/8/8/8/Q7/P5PP/R3K3 w - - 0 1", simon="black"); b.engine("black", level=20); b.post("/engine", settings={"resign": 1})
    b.play("g2g3"); b.play("h2h3", "hand"); b.person("h3h4", "api")
    b.until(lambda: b.get("/game")["result"] != "ongoing", 20, "Simon to give up"); g = b.get("/game")
    if (g["result"], g.get("winner")) != ("resigned", "white"): b.wrong(f"he should have given up: {g['result']}")
    b.post("/engine", settings={"resign": 0}); b.rest()

def endgame(a):
    """an endgame to practise: the motors carry 29 pieces to the edge, Simon defends; then everything goes home"""
    b = Board(a, "endgame"); yield b
    fen = "4k3/8/8/8/8/8/8/3QK3 w - - 0 1"
    b.post("/engine", enabled=False); b.post("/game/new", fen=fen); b.anew(fen)
    start = [p for p in Pos(START).b if p != "."]; [start.remove(p) for p in "kQK"]; b.tray = start; t = b.now
    b.until(lambda: "sorting" not in b.get("/game"), 400, "the endgame to be set up"); b.rest(); b.off = {}; b.matches(); b.check(f"set up in {b.now - t:.0f} s")
    b.engine("black"); b.play("d1d6"); b.play(b.pos.moves()[0], "hand"); t = b.now
    b.engine(None); b.post("/game/new"); b.anew(); b.tray = []
    b.until(lambda: "sorting" not in b.get("/game"), 600, "everything to go home"); b.rest(); b.off = {}; b.matches(); b.check(f"home again in {b.now - t:.0f} s")

def sign(a):
    """switched on with four pawns on the middle squares: WiFi, and the pawns go home"""
    b = Board(a, "sign", there="rnbqkbnr/ppp2ppp/8/3pp3/3PP3/8/PPP2PPP/RNBQKBNR", wait=False); yield b
    b.until(lambda: b.get("/status")["homed"], 60, "homing")
    b.until(lambda: "sorting" not in b.get("/game"), 60, "the pawns to go home"); b.pause(0.5); b.rest(200); b.matches()
    b.events(ignore=True)                                     # homing touches the end stops
    b.check("the pawns are back"); b.play("e2e4"); b.play("e7e5", "hand")

def unequal(b, what):
    """Where the real board differs from the game."""
    there = {}
    for p, x, y in b.look():
        if b.turned: x, y = -x, -y
        f, r = x / 50 + 3.5, y / 50 + 3.5
        off = 50 * math.hypot(f - round(f), r - round(r))
        if -0.5 < f < 7.5 and -0.5 < r < 7.5: there[8 * round(r) + round(f)] = p + (f" {off:.0f} mm off" if off > MIDDLE_MM else "")
    want = {i: p for i, p in enumerate(b.pos.b) if p != "."}
    diff = [f"{name(s)}: game {want.get(s, 'empty')}, board {there.get(s, 'empty')}" for s in range(64) if want.get(s) != there.get(s)]
    b.note(f"{what}: " + ("; ".join(diff) or "game and board are equal"))
    return diff

def repair(b, what):
    """The person puts every piece where the game wants it."""
    b.refill(); b.matches(); b.events(ignore=True); b.check(what + ", put right by hand")

def carrying(b):
    b.until(lambda: any(l.startswith("grab") for _, l in b.lines), 30, "a piece on the magnet"); b.pause(0.5)

def stop(a):
    """Stop during Simon's move, during the person's, and while he thinks; then home and go on"""
    b = Board(a, "stop"); yield b
    def stopped(what, carried=True):
        b.look(); at = b.now; b.post("/stop"); s = b.rest(); b.pause(1)
        if b.stepped > at + 0.5: b.wrong(f"{what}: the motors run {b.stepped - at:.1f} s longer")
        if carried and s["homed"]: b.wrong(f"{what}: still homed, although steps may be lost")
        b.note(f"{what}: error {s.get('last_error')}, homed {s['homed']}")
    b.engine("black"); b.play("e2e4")
    b.person("d2d4", "hand"); b.events(ignore=True); m = b.reply()
    carrying(b); stopped(f"Stop while Simon carries {m}"); b.home()
    unequal(b, "homed again"); repair(b, "Stop during Simon's move"); b.play(b.rnd.choice(b.pos.moves()), "hand")

    # The longest way, so that Stop comes in the middle of it
    m = max((m for m in b.pos.moves() if b.pos.parts(m) == (None, None)), key=lambda m: math.dist(divmod(number(m), 8), divmod(number(m[2:]), 8)))
    b.events(ignore=True); b.post("/game/move", move=m); b.track(m)
    carrying(b); stopped(f"Stop during the person's {m}"); b.pause(5)
    if b.get("/game")["moves"] != b.moves: b.wrong("Simon moves although the board is not homed")
    b.home()
    diff = unequal(b, "homed again"); b.pause(2)
    if b.get("/game")["moves"] > b.moves:     # the motors have made the move once more, and he has answered
        m = b.reply(); b.settle(f"the move was made again, Simon {m}", m)
    else:                                    # he waits for the right board, then answers at once
        if diff: b.refill()
        b.events(ignore=True); m = b.reply(); b.settle(f"Simon {m}, now that the board is right", m)

    b.engine("black", level=20, millis=4000)
    b.person(b.rnd.choice(b.pos.moves()), "hand"); b.until(lambda: b.get("/game")["engine_thinking"], 5, "Simon to think"); b.pause(0.5)
    stopped("Stop while Simon thinks", carried=False); b.events(ignore=True); b.pause(6)
    if any(l.startswith(("move", "magnet")) for _, l in b.lines): b.wrong("Stop while Simon thinks: afterwards the carriage starts by itself")
    if not b.get("/status")["homed"]: b.home()
    if b.simons(): b.post("/engine"); m = b.reply(); b.settle(f"Simon {m} after Stop", m)

def unhomed(a):
    """a move over the API before the board is homed, and one during homing"""
    b = Board(a, "unhomed", wait=False); yield b
    b.matches()
    for m, after in ("e2e4", 0), ("e7e5", 9):
        b.until(lambda: b.now > after, 10, "homing")
        s, r = b.get("/status"), b.api("/game/move", {"move": m})
        b.pause(0.5)
        b.note(f"{m} with homed={s['homed']}, {s['state']}: answer {r}, then last_error {b.get('/status').get('last_error')}")
        if "error" not in r: b.track(m)
    b.until(lambda: b.get("/status")["homed"], 30, "homing"); b.rest()
    if d := unequal(b, "after homing"): b.wrong(f"accepted, but never made by the motors: {'; '.join(d)}")

def quick(a):
    """by hand: an illegal move put right, and answers as soon as Simon's piece has landed"""
    b = Board(a, "quick"); yield b
    b.engine("black"); b.play("e2e4")
    f = next(f for f in "dac" if all(b.pos.b[number(f + r)] == "." for r in "345"))      # Simon may stand there
    b.hand(f + "2", f + "5=P"); b.pause(3)
    if b.get("/game")["moves"] != b.moves: b.wrong(f"{f}2{f}5 by hand is taken for a move")
    b.hand(f + "5", f + "4=P"); b.until(lambda: b.get("/game")["moves"] > b.moves, 5, f"{f}2{f}4, after {f}2{f}5 by mistake"); b.track(f"{f}2{f}4")
    m = b.reply(); b.settle(f"an illegal move put right, Simon {m}", m)
    for wait in 1.5, 1.0, 0.5:
        b.person(b.rnd.choice(b.pos.moves()), "hand"); b.events(ignore=True)
        was = b.pos; pieces = 1 + sum(x is not None for x in was.parts(b.reply()))       # a taken piece and a rook land too
        landed = b.until(lambda: [t for t, l in b.lines if l.startswith("drop")][pieces - 1:], 40, "Simon's piece to land")[0]
        m = b.rnd.choice([m for m in b.pos.moves() if b.pos.parts(m) == (None, None) and not m[4:]])
        b.hand(f"{landed + wait:.3f} {m[:2]}", f"{landed + wait + 0.4:.3f} {m[2:4]}={b.pos.b[number(m)]}")
        b.pause(wait + 5)
        if b.get("/game")["moves"] == b.moves:
            b.wrong(f"{m}, lifted {wait} s after Simon's piece has landed, is never recognised; board_matches {b.get('/game')['board_matches']}")
            b.hand(m[2:4], f"{m[:2]}={b.pos.b[number(m)]}"); b.pause(3); b.hand(m[:2], f"{m[2:4]}={b.pos.b[number(m)]}")
        b.until(lambda: b.get("/game")["moves"] > b.moves, 5, f"{m} once more"); b.track(m)
        m = b.reply(); b.settle(f"answer after {wait} s, Simon {m}", m)

def centre(a):
    """pieces that stand badly or that no sensor sees: centring at the start, by command, in a game"""
    b = Board(a, "centre", options=",off=e2/19/0,off=b8/-14/14,off=h1/0/-20,off=c7/9/-9", wait=False); yield b
    def push(sq, dx, dy): b.hand(sq, f"{sq}={b.pos.b[number(sq)]}/{dx}/{dy}"); b.off[number(sq)] = (dx, dy); b.pause(1)
    def middle(): b.off = {}; b.matches(); b.events()
    b.note(f"{b.get('/status')['pieces_detected']} of 32 pieces seen at the start")
    b.homed(); b.matches(); b.check("centred at the start, all pieces")      # board_matches comes half a second after the last piece
    b.post("/centre"); b.rest(200); middle(); b.check("/centre, all pieces")

    # In a game: an unseen piece hides the person's move, centring brings both back
    b.play("e2e4", "hand"); push("a2", 0, 21); b.put("d7d5"); b.pause(3)
    if b.get("/game")["moves"] == b.moves: b.note("a move by hand is not recognised while a2 is not seen")
    b.post("/centre"); b.rest(200); b.until(lambda: b.get("/game")["moves"] > b.moves, 5, "d7d5 after /centre")
    b.track("d7d5"); b.off = {}; b.matches(); b.events(ignore=True); b.check("/centre in a game")

    # Centring after homing, setting 0, 1 and 2
    for how in 0, 1, 2:
        b.post("/config", centre_home=how); push("h2", 12, 15); push("g8", 7, 0); b.home()
        if how: b.off.pop(number("h2"))
        if how == 2: b.off = {}
        if how: b.matches(); b.check(f"homed with centre_home={how}")
        else: unequal(b, "homed with centre_home=0")

    # The person's own piece lands beside the sensor
    b.post("/config", find_move=0); b.put("g1f3", miss=(0, -21)); b.pause(3)      # find_move has its own scenario
    b.post("/centre"); b.rest(200); b.pause(2)
    if b.get("/game")["moves"] == b.moves: b.note("g1f3, put down 21 mm beside the middle: not recognised, /centre does not find it either")
    b.hand("f3", "f3=N"); b.until(lambda: b.get("/game")["moves"] > b.moves, 5, "g1f3 put right")
    b.track("g1f3"); b.off = {}; b.matches(); b.events(ignore=True); b.check("g1f3 put right by hand")

def put_back(b, m, dx, dy, how):
    """The last move m, or the one before it, is taken back by hand, to the edge of the square, where no
    sensor sees the piece. Centring has to bring it to the middle. If its side is to move, that is a move."""
    home, sq, p = m[:2], m[2:4], b.pos.b[number(m[2:4])]
    count, moves = sum(q != "." for q in b.pos.b), b.pos.white == p.isupper()
    b.hand(sq); b.pause(0.4); b.hand(f"{home}={p}/{dx}/{dy}"); b.pause(2)
    if b.get("/status")["pieces_detected"] != count - 1: b.wrong(f"{p} beside {home} is seen, so this tests nothing")
    t = b.now
    if how == "home": b.home()
    else: b.post("/centre"); b.rest(200)
    b.note(f"{p} beside {home}, {how}: {b.now - t:.0f} s"); b.events(ignore=True)
    x0, y0 = (number(home) % 8 - 3.5) * 50, (number(home) // 8 - 3.5) * 50
    if b.turned: x0, y0 = -x0, -y0
    off = min(math.hypot(x - x0, y - y0) for q, x, y in b.look() if q == p)
    seen = b.get("/status")["pieces_detected"]
    if off > MIDDLE_MM or seen != count: b.wrong(f"{how}: {p} is {off:.1f} mm from the middle of {home}, {seen} of {count} pieces seen")
    if moves and off <= MIDDLE_MM: b.until(lambda: b.get("/game")["moves"] > b.moves, 5, f"{sq}{home}"); b.track(sq + home)
    else: b.hand(home); b.pause(0.4); b.hand(f"{sq}={p}")
    b.pause(1); b.matches(); b.check(f"{how}, {p} was beside {home}")

def putback(a):
    """a piece put back badly after its move, so that no sensor sees it: centring looks where it came from"""
    b = Board(a, "putback"); yield b
    b.play("g1f3", "hand"); put_back(b, "g1f3", 0, 21, "centre")
    b.play("b8c6", "hand"); put_back(b, "g1f3", 15, 15, "centre")     # the other side has moved since

def putbackhome(a):
    """the same by the centring after homing, all pieces or only the unseen ones, and with White at the far end"""
    b = Board(a, "putbackhome"); yield b
    b.play("g1f3", "hand"); b.play("b8c6", "hand")
    for how in 1, 2: b.post("/config", centre_home=how); put_back(b, "b8c6", -15, -15, "home")
    b.post("/config", centre_home=1, turned=1); b.turned = True
    b.post("/game/new", tidy=False); b.anew(); b.refill(); b.pause(1); b.matches()
    b.play("b1c3", "hand"); put_back(b, "b1c3", 0, -21, "home")

def obstacle(a):
    """something in the way of the carriage, empty and with a piece; homing against it; going on"""
    b = Board(a, "obstacle"); yield b
    def blocked(what, m, at):
        b.events(); b.hand(f"wall {at}"); b.pause(0.1)
        b.post("/game/move", move=m); b.track(m); s = b.rest()
        if s.get("last_error") != "blocked" or s["homed"]: b.wrong(f"{what}: error {s.get('last_error')}, homed {s['homed']}, expected blocked and not homed")
        b.post("/home"); b.pause(1)              # a movement is logged when the next one starts
        lost = max(int(l.rsplit("=", 1)[1]) for _, l in b.lines if l.startswith("move from")) / 640     # both motors, 320 pulses per mm
        if lost > 5: b.wrong(f"{what}: pushes {lost:.1f} mm against the obstacle")
        s = b.homed()
        if s["homed"]: b.wrong(f"{what}: homing against the obstacle succeeds")
        b.note(f"{what}: homing against the obstacle says {s.get('last_error')}; it was felt after {lost:.1f} mm: {json.dumps(s.get('last_hit'))}")
        b.hand("wall off"); b.home(); unequal(b, f"{what}, homed again"); repair(b, what)
    b.play("a2a4"); b.play("a7a5"); blocked("on the way to a piece", "h2h4", 0)
    b.engine("black"); m = b.reply(); b.settle(f"Simon {m} after the obstacle", m); b.play("g1f3", "hand")
    b.setup("4k3/8/8/8/R7/8/8/4K3 w - - 0 1"); blocked("with a piece", "a4h4", 40)
    b.play("e8e7"); b.play("h4a4")

SCENARIOS = {f.__name__: f for f in (game, captures, castling, pawns, sides, turn, turnstop, beside, tidy, hurry, startpos, takeback, fetch, correct, find, findhand, misplaced, twice, ahead, replay, afresh, sign, signhand, blind, king, clock, checkclock, hint, coach, endgame, stop, unhomed, quick, centre, putback, putbackhome, obstacle, resume)}


def run(a, key):
    b, t = None, time.time()
    steps = SCENARIOS[key](a)
    try:
        b = next(steps)
        for _ in steps: pass
    except Exception as e:
        if not b: print(f"{key}: {e!r}"); return key, [repr(e)], "did not start"
        if not isinstance(e, Failed): traceback.print_exc()
        b.wrong(f"given up: {e}")
    finally:
        if b: b.close()
    return key, b.problems, (f"{b.done} moves, {b.now:.0f} s on the board in {time.time() - t:.0f} s, pieces at most {b.farthest:.1f} mm off, "
                             f"clearance at least {b.closest:.1f} mm, least free memory {b.low}" + "".join("\n    note: " + n for n in b.notes))

def main():
    root = os.path.dirname(os.path.dirname(HERE))
    sim = os.environ.get("ESP32SIM", os.path.join(os.path.dirname(root), "esp32sim"))
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("scenario", nargs="*")
    p.add_argument("--build", default=os.path.join(root, "openphantom/.pio/build/phantom"))
    p.add_argument("--sim", default=os.path.join(sim, "target/release/esp32sim"))
    p.add_argument("--rom", default=os.path.join(sim, "roms/esp32_rev300_rom.elf"))
    p.add_argument("--out", default="play_games.out", help="logs and timelines")
    p.add_argument("--jobs", type=int, default=3)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--list", action="store_true")
    a = p.parse_args()
    if a.list: return print("\n".join(f"{k:9} {f.__doc__}" for k, f in SCENARIOS.items()))
    if unknown := set(a.scenario) - set(SCENARIOS): p.error(f"unknown: {', '.join(unknown)}; there are {', '.join(SCENARIOS)}")
    os.makedirs(a.out, exist_ok=True)
    a.out = os.path.abspath(a.out)
    with ThreadPoolExecutor(a.jobs) as pool: results = list(pool.map(lambda k: run(a, k), a.scenario or SCENARIOS))
    print()
    for key, problems, text in results:
        print(f"{'FAILED' if problems else 'ok    '} {key}: {text}" + "".join("\n    WRONG " + x for x in problems))
    sys.exit(any(r[1] for r in results))

if __name__ == "__main__": main()
