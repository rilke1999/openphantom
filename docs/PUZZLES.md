# Puzzles

The motors set up a position from a real game, and you find the best moves with the real pieces. 235 puzzles are part of the board's web page,
so they work without internet.

## How it goes

1. On the page choose *Game*, *Puzzles*, then a strength, and press *Start*.
2. The motors set up the pieces. From the usual position that takes about two minutes, because most pieces go to the edge. The next puzzle
   is always one of the three that need the fewest pieces moved.
3. Make your move by hand or on the page. If it is right, the motors answer it. If not, the board beeps, and the motors take it back.
4. *Give me a hint* shows the piece that has to move, after that *Show the move* makes the move for you.

You always play the side in front of you: White, or Black after *Change sides*. Any mate counts as solved, not only the one in the solution.
*Stop* ends the puzzles, and if you like, the motors put all pieces back.

## Good to know

- **The page has to stay open.** It knows the solution; the board only knows that this is an exercise. Loaded again, the page goes on with the puzzle.
- **What you have solved** is kept in this browser only.
- **Simon keeps out**, whatever his settings say, and puzzles do not appear among the kept games. A game that was running is kept, unfinished.

| Strength | Rated on Lichess |
|---|---|
| Easy | below 900 |
| Medium | 900 to 1200 |
| Hard | 1200 to 1500 |
| Very hard | above 1500 |

## Where they come from

From [lichess.org](https://lichess.org/training), whose [puzzles](https://database.lichess.org/#puzzles) are in the public domain (CC0).
[tools/make_puzzles.py](../tools/make_puzzles.py) chooses those with at most ten pieces, leaves out pawns that turn into another piece, because
the motors cannot exchange it, and mirrors the ones in which Black is to move.

`node openphantom/test/puzzles_page.mjs http://127.0.0.1:8080` solves some of them in a browser without a window, on an emulated board, and plays all
of them to the end.

Measured on the real board, 2026-12-26, version 0.7.0, a puzzle with ten pieces: set up in 101 s, a wrong move taken back in 9 s, all pieces
put back in 108 s, no error. The moves were made by the motors; by hand it was tried on the emulated board only.
