#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Chooses the puzzles that are part of the web page (openphantom/data/index.html, PUZZLES).
    uv run --with chess tools/make_puzzles.py fetch raw.json      asks lichess.org, a minute, one request at a time
    uv run --with chess tools/make_puzzles.py write raw.json      picks and writes them into the page
The puzzles of Lichess are in the public domain (CC0), https://database.lichess.org/#puzzles
Few pieces, because the motors carry them one at a time; White is always to move, the others are mirrored."""
import json, pathlib, re, sys, time, urllib.request
import chess
PAGE = pathlib.Path(__file__).resolve().parent.parent / "openphantom/data/index.html"
BANDS, EACH, MOST = ((400, 900), (900, 1200), (1200, 1500), (1500, 2100)), 60, 10
FULL = {chess.PAWN: 8, chess.KNIGHT: 2, chess.BISHOP: 2, chess.ROOK: 2, chess.QUEEN: 1, chess.KING: 1}

def fetch(name):
    seen = {}
    for angle in "pawnEndgame", "rookEndgame", "queenEndgame", "knightEndgame", "bishopEndgame", "queenRookEndgame", "endgame":
        for d in "easiest", "easier", "normal", "harder":
            for p in json.load(urllib.request.urlopen(f"https://lichess.org/api/puzzle/batch/{angle}?nb=50&difficulty={d}", timeout=20))["puzzles"]:
                seen[p["puzzle"]["id"]] = {"pgn": p["game"]["pgn"], **p["puzzle"]}
            time.sleep(1.5)
    json.dump(list(seen.values()), open(name, "w")); print(len(seen), "puzzles")

def usable(p):
    """(number of pieces, rating, row for the page, position) or None"""
    b = chess.Board()
    for m in p["pgn"].split()[:p["initialPly"] + 1]: b.push_san(m)
    line = [chess.Move.from_uci(m) for m in p["solution"]]
    if len(b.piece_map()) > MOST or not 1 < len(line) < 10 or "equality" in p["themes"]: return None
    if any(m.promotion for m in line): return None                                # the motors cannot turn a pawn into a queen
    if any(len(b.pieces(t, c)) > n for t, n in FULL.items() for c in chess.COLORS): return None      # one set of pieces
    if b.has_legal_en_passant() or b.castling_rights: return None
    if not b.turn:
        b = b.mirror(); line = [chess.Move(chess.square_mirror(m.from_square), chess.square_mirror(m.to_square)) for m in line]
    start = b.board_fen()
    c = chess.Board(start + " w - - 0 1"); assert c.is_valid(), p["id"]
    for m in line: assert m in c.legal_moves, p["id"]; c.push(m)
    return len(b.piece_map()), p["rating"], f"{p['id']} {p['rating']}{'#' if c.is_checkmate() else ''} {start} {''.join(m.uci() for m in line)}", start

def write(name):
    good = [u for u in map(usable, json.load(open(name))) if u]; rows = []; used = set()
    for a, z in BANDS:
        take = []
        for u in sorted((u for u in good if a <= u[1] < z), key=lambda u: (u[0], u[1])):
            if u[3] not in used and len(take) < EACH: used.add(u[3]); take.append(u)
        print(f"{a}-{z}: {len(take)}, up to {take[-1][0]} pieces")
        rows += [u[2] for u in sorted(take, key=lambda u: u[1])]
    s = PAGE.read_text(); new, n = re.subn(r"const PUZZLES=`[^`]*`", lambda _: "const PUZZLES=`" + "\n".join(rows) + "`", s); assert n == 1
    PAGE.write_text(new); print(len(rows), "puzzles,", sum(map(len, rows)) + len(rows), "bytes")

if __name__ == "__main__": {"fetch": fetch, "write": write}[sys.argv[1]](sys.argv[2])
