# OpenPhantom REST API

**The reference is [openapi.yaml](openapi.yaml)** (OpenAPI 3.1), [readable as a page](https://redocly.github.io/redoc/?url=https://raw.githubusercontent.com/rilke1999/openphantom/main/docs/openapi.yaml): every
address, field, error and event. This page explains what lies behind them. A test compares both the source code and a running board
with that file (`openphantom/test/openapi_check.py`).

What the firmware implements today. Base: `http://openphantom.local/api/v1` (in
setup mode `http://192.168.4.1/api/v1`). JSON in and out. POST needs
`Content-Type: application/json` and an object as body (`{}` if there is nothing
to say).

Errors are `{"error": "<code>", "code": <http status>, "detail": "..."}`.

## Password

Without one, anyone on the network can use the board. With one, everything asks for
it: web page, API and event stream. The user name is always `phantom`.

```bash
curl --digest -u phantom http://openphantom.local/api/v1/status
```

- `POST /password` `{password}`: 8 to 63 plain characters; an empty one removes the
  login. It counts at once and closes all event streams.
- `GET /ticket`: `{ticket}`, for programs and browsers that cannot log in on a
  WebSocket: `/api/v1/events?ticket=...`. Good once, for 30 seconds.

What it protects against and what not: it is HTTP digest login (RFC 7616, MD5). The
password is not sent when logging in, and an answer counts only once, so a recorded
one is useless. But the connection is **not encrypted**. Whoever can listen in on the
network sees the rest, and also sees a password at the moment it is **set**, the WiFi
password included; the setup network is open. So do not reuse an important password,
and do not make the board reachable from the internet. The number of wrong attempts is
not limited: take a long password. Stored is a hash, but one that is enough to log in.

HTTPS is left for a later revision: a connection takes about 40 KB of memory, more
than is safe to spare next to the chess engine and Bluetooth, and browsers would warn
about the self-signed certificate.

## State

| GET | Returns |
|---|---|
| `/status` | firmware, safe_mode, board_version (0 = not recognised), board_tested (false: a version this firmware has never run on), state, homed, x, y, last_error, uptime_s, last_home (each contact of the last homing: place in mm from where it began, and whether the sensor saw the magnet), last_hit (motor loads and speed at the last collision during a move, since the start), queue_len, drivers_answered, heap, password_set, setup_ap (the setup network is open), low_point (when free memory was at its lowest, and what went on then), hostname, ip, wifi_ssid (stored), wifi_error (`network_not_found`, `wifi_password_refused`, `not_joined`). battery_pct (null: not known yet), external_power, charging, charged. External power also reads true with USB alone and does not prove that the motors have power |
| `/board` | `matrix[rank][file]`, 10x10 with the outer lane, 1 = piece |
| `/selftest` | what can be told without moving |

## Motion

These answer `202 {"ok":true,"id":N}` at once; the result follows as a `motion`
event with that id. In a safe-mode build they answer `409 safe_mode`.

When too much is asked for at once, queries answer `503 busy`: try again after a second.
Commands always get through.

| POST | Body | Does |
|---|---|---|
| `/home` | | run gently to the bottom and the right stop, then check the position with a magnet and a sensor. The board does this by itself after switching on, as soon as it has joined the WiFi, at the earliest after 7 s; the setting `home_start` = 0 turns that off. Not after a crash or a voltage dip, and not on untested board versions |
| `/centre` | | pull every piece to the middle of its square, also those the game expects and no sensor sees (unless more than 12 are missing). If the last piece either side has moved is not found on its square, it is looked for where it came from. After each homing the setting `centre_home` does it by itself: 0 never, 1 only for pieces no sensor sees, and only if nothing stands where it should not, 2 (default) for all, which takes about a minute |
| `/move` | `{from, to, speed?}` | carry one piece to a free square, around the others. Places in the lane: `"+3"` beside h3, `"-5"` beside a5, `"c+"` behind c8, `"f-"` below f1 |
| `/goto` | `{x, y, speed?}` | move the carriage without a piece; x from 0.4 to 8.6, y from 0.6 to 8.4 |
| `/setup` | `{target?}` | `startpos` while the pieces stand as in the game: every piece goes to its own square, and the game ends. Otherwise, and for a FEN, it only fills the squares: sensors cannot tell pieces apart |
| `/magnet` | `{on}` | |
| `/speed` | `{speed}` | used when a command names none; stored |
| `/stop` | | interrupt at once, empty the queue; Simon waits too. After an interrupted move, home again: if the pieces still stand as before the move, it is then made once more |

Failures: `not_homed`, `driver_silent`, `no_end_stop`, `no_piece`, `occupied`,
`no_path`, `lane_full`, `not_verified`,
`magnet_not_seen` (homing stopped at something that is not the end stop),
`blocked` (ran into something), `board_differs` (a move that waited in the queue, and a piece stood on a wrong square when its turn came), `driver_fault` (short circuit or overheating), `pieces_missing`, `stopped`, `timeout`.
After `blocked` and `not_verified` the position is no longer trusted: home again.

`speed` is a number or a name: 1 `silent`, 2 `slow`, 3 `medium`, 4 `fast`,
5 `blitz`. See [MOTION-COMPARISON.md](MOTION-COMPARISON.md).

## Settings

- `GET /config`: every setting with name, title, range, default and value.
- `POST /config` `{name: value, ...}`: all are checked before any is stored.
- `POST /wifi` `{ssid, pass, hostname, page_password?}`: stores and restarts.
- `GET /networks`: `{searching, networks: [{ssid, signal, open}]}`, strongest first.
  `POST /networks` searches again, which takes a few seconds.
- `POST /restart`: starts the board again; settings stay. Afterwards it homes and centres by itself, so it moves.
- `POST /reset` `{"confirm": true}`: erases settings, network and password, restarts.

- The same API works over the USB cable, without a network: `api GET /status` on the console, see [WORKBENCH.md](WORKBENCH.md#the-web-api-over-the-usb-cable).
- `POST /radio` `{"mode": "bluetooth"}`: restarts in [Bluetooth mode](BLUETOOTH.md), without
  this API. The way back is described there.

`/wifi`, `/radio` and `/reset` answer `409 busy` while the board is moving.

## WiFi and reset

1. Without a stored network the board opens the network `OpenPhantom-setup`, without a
   password. Most phones then open the page by themselves; if not, it is at
   `http://192.168.4.1`. Pick your network from the list; the board restarts and joins it.
   Only 2.4 GHz networks work.
2. If it cannot join within 30 seconds, it opens the setup network again and names the
   reason on the page. It keeps trying your network once a minute while nobody uses the
   setup network, so it finds its way back when the router starts slower than the board.
   The same happens when the network is gone for a minute.
   With several access points of one name it joins the strongest, and
   changes to a much stronger one if it had to take a weak one first. Every 20 seconds it
   pings the router and joins again when three answers in a row are missing.
3. **Reset without the page or a cable:** unplug the cable, since the board also runs
   from USB. Switch it on, wait two seconds, switch it off, wait two seconds. Do this
   four times, then switch it on and leave it on. The fifth start in a row that follows
   on starts of less than 6 seconds erases settings, network and password. Restarts by
   a dipping supply do not count.

On the USB console, `reset settings` does the same. `net` there shows signal strength,
memory and whether the router answers.

## Game and engine

- `GET /game`: fen, turn, check, result, last move, `board_matches`.
- **`board_matches`** says whether the real pieces stand as in the game at this moment. It is also false while a piece is in a hand and for half
  a second after each move. `differs` then names the squares, for example `{"missing": ["d2"], "extra": ["d5"]}`.
- A new game begins by itself, with the same clock, when all pieces have stood in the starting
  position for 3 seconds.
- **Taken pieces:** `GET /game` has `lane`, the ones whose place the board knows, for example `{"+3": "N"}`: a white
  knight beside h3. The motors note where they put a piece. One taken off by hand is known if just one more square of the lane is
  filled afterwards.
- **Tidying up:** with `POST /game/new` the motors carry all pieces to the new position, the taken ones too, if the
  board is homed and stands as in the game that ends. `"tidy": false` leaves that out. Pieces that lie elsewhere
  are missing afterwards; the page names their squares.
- `POST /game/new` `{fen?, clock?, tidy?}`: `clock` is your own time, `"10+5"` for ten minutes each and
  five seconds for every move, or a name from `clocks` in `GET /engine`, such as `"blitz-5"`; without it there is no clock.
- **Chess clock.** `GET /game` then has `clock: {name, title, white_ms, black_ms, running}`. It
  starts with the first move and stands still while the motors run, while the pieces change ends
  and after Stop. When a side's time is up, the result is `time` and `winner` names the other side;
  it is a draw if that side has nothing but its king. Simon plays by the clock, and
  never thinks longer for a move than `engine_ms`.
- **Sounds** (setting `sound`, 0 to 3): two falling tones for a move that is not legal, three high ones when
  the time is up. An event `wrong_move` or `time_up` goes with them.
- **The king** (setting `king_show`), in games against Simon: in check it trembles on its square, when mated it shakes and the
  motors carry it off the board.
- `POST /game/takeback` `{moves?, tidy?}`: so many half-moves never happened; without a number until the person is to move again.
  The motors put the pieces back, the taken ones too if the board knows where they are, and the clocks go back. Refused once the game is over: it is in the archive then.
- **Promotion.** The motors take the pawn to the lane and bring the new piece from there, if the board knows one; otherwise the event has
  `swap_piece` and a person exchanges them. After a move by hand the person is expected to have done it, unless the setting `promote`
  says which piece the motors shall bring (1 queen, 2 rook, 3 bishop, 4 knight).
- **Wrong moves by hand** beep; with the setting `correct` = 1 the motors also put the piece back.
- **A piece that no sensor sees.** A sensor sees a piece only near the middle of its square. If a piece of the side to move has left its
  square and nothing has arrived anywhere for `find_move` seconds (setting, 8 as delivered, 0 = never), the magnets look for it: they pull
  towards the middle of one square after the other and stop as soon as a sensor sees something. First come squares where a sensor saw
  something for a moment, then the move Simon's hint names or he expects, then the square the piece came from, then all others it may go to. A square takes about
  5 seconds. If the piece turns up, that counts as the move. If not, perhaps because it is still in a hand, the board beeps and does not look again until something
  changes. The clock stands still meanwhile. Not after Stop. Events `looks_for` and `not_found`, `state` is `searching`.
- `POST /sound` `{"sound": "check"}`: also `mate`, `wrong_move`, `time_up`, `blunder`.
- **Blunders:** with the setting `coach` = 1 Simon beeps after a blunder and waits 20 seconds. `GET /game` then has `blunder: {better, waits_ms}`. Take
  the move back, or send `POST /game/play_on` if he need not wait. Not in games with a clock.
- **Giving up:** with his setting `resign` = 1 Simon resigns when he has stood hopelessly for three moves in a row. Off as delivered.
- `POST /game/resign` `{side?}`: `"white"` or `"black"`; without it the person against Simon, or the side to move.
- `POST /game/new` `{online: true}`: the game is played on a chess server, and a program such as the web page passes the moves on. Simon
  neither plays nor gives hints, the same position ends the game after five times instead of three, and
  `POST /game/finish` `{result, winner?}` tells the board how it ended: `resigned`, `time`, `agreed`, `repetition`, `fifty_moves` or `material`.
- `POST /game/new` `{practice: true}`, usually with a `fen`: an exercise, for programs that teach. Simon neither plays nor gives hints
  (`practice_game`), and the game is not kept. The program compares the moves with its solution, takes back with `POST /game/takeback` and
  answers with `POST /game/move`. The puzzles on the page work this way.
- `POST /game/players` `{white?, black?}`: names for the PGN and the page, for this game and those after it. `POST /game/new` takes them too.
- `POST /game/draw`: a draw by agreement. Simon accepts it or answers `draw_declined`; his setting `draws` says how willing he is.
- `POST /game/hint`: Simon looks for the best move, two seconds at most and at full strength. Then `GET /game` has
  `hint: {move, san, score_cp or mate_in, why}`, for example `{"san": "exd5", "why": ["wins the queen on d5"]}`, until somebody moves.
- `POST /game/review`: once the game is over, Simon judges every move, about half a second each. `GET /game/review` has the
  verdicts, what would have been better, and who stood better after each move. It is gone when a new game begins.
  `{"game": 5}` reviews a kept game instead, also while another one is being played.
- `GET /games/5/moves`: the moves of a kept game, for a page or program that shows it.
- `GET /game/moves`: every move so far and the legal ones, for a page or program that shows the game.
- `POST /game/move` `{move: "e2e4", physical?: true}`: also in notation, `"Nf3"`, `"exd5"`, `"0-0"`, `"e8=Q"`, with English or German
  letters (`"Sf3"`). `ambiguous_move` if two pieces can go there: `"Nbd7"`.
  `physical: false` only
  records the move. Promotions default to a queen (`e7e8n` for others).
  A move that the motors cannot begin is refused and does not count: `not_homed`, `no_piece`,
  `occupied`, `busy`, and `board_differs` while a piece stands on a wrong square or the last move has not been made on the board. One or two
  pieces that no sensor sees do not matter.
- **The number of the half-move, `ply`:** 0 before the first move, one more with each, fewer after a take back. `GET /game`, the `game` and `motion`
  events and every sign of life have it. Send it along, and nothing is ever played twice: `{"move": "e2e4", "ply": 0}` means "the game stands at 0". If the
  game has exactly this move there already, the answer is `200` with `"repeated": true`, and nothing moves, also when Simon has replied meanwhile. So a
  client whose answer got lost sends the same again. Otherwise it is refused: `409 {"error": "stale_move", "ply": 3}`, where the game stands. `/game/takeback` takes
  `ply` too, but knows no repetition: after a lost answer `stale_move` with the smaller number means that it has worked. A new game
  starts again at 0, so a client that must not mix up two games takes the board for itself:
- **One plays, the others watch.** As a rule the last command wins, whoever sent it. A program that plays a whole game can have the board for itself:

  ```
  POST /lease {"name": "My chess page", "ttl_s": 30}      -> {"ok": true, "lease": "5f0c21d97ab3e846", ...}
  POST /game/move {"move": "e2e4", "lease": "5f0c21d97ab3e846"}
  POST /lease {"lease": "5f0c21d97ab3e846"}               renew it, say every 10 seconds
  POST /lease {"lease": "5f0c21d97ab3e846", "release": true}
  ```

  All other commands are then answered with `409 {"error": "lease_held", "holder": "My chess page", "expires_in_s": 17}`. Everybody may still ask, listen to the events
  and send `/stop`, and the pieces belong to the person in front of them. `GET /game` and `/status` say who has the board, the event `lease` says when that changes.
  `"take": true` takes it from somebody else; the board's own page asks the person first. It ends by its time, from 5 to 120 seconds, and with a restart.
  This keeps well-meaning programs apart and is no protection: that is the [password](#password).
- **How long something took:** the events of moves, motions and of Simon's thinking, and every sign of life, have `at_ms`, the clock of the board in milliseconds since its start; a `motion`
  event also has `took_ms`. Use these and not the time of arrival: while the motors run, events can come seconds late.
- **When the motors fail on the way:** the answer to `/game/move` only says that the move counts and has been given to the motors. It has an `id`, and so
  has the `game` event; the `motion` event with this `id` says how it ended. With `ok: false` the game has the move and the board has not: wait until somebody has put the piece right
  (`board_matches`), or take the move back with `POST /game/takeback` `{"moves": 1, "tidy": false}`. After `/home` the board makes an interrupted move
  once more by itself, if the pieces still stand as before it.
- `POST /sensor_test` `{"on": true}`: the game ignores the board and Simon waits, so that somebody can try the sensors with a
  piece. Ends with `false`, or by itself after 15 minutes. Read `/board` or the events meanwhile.
- `POST /game/change_sides`: the motors carry every piece to the other end of the board, one at
  a time (about three minutes with all of them), and Simon takes the other colour. So you play the other colour from the same seat. It
  needs a homed board whose pieces stand as in the game (`not_homed`, `board_differs`).
  Meanwhile `GET /game` has `sorting: "running"`. After `/stop` it is `"stopped"`; home, and
  the same command goes on. If a piece lies between two squares, it is `"waiting"` until somebody
  has put the piece that comes from `from` on `to` (one of them is missing for a place at the edge).
  `turned: true` means that White sits at the far end. Squares keep their names of the game.
- Simon moves only if the board fits the game: nothing on a square that should be empty, and
  at most two pieces too far off the middle to be seen.
- `GET /game` also has `opening`, its name, once Simon has recognised it.
- `GET /engine`: name, memory, colour, time, the last search, and the engine's own settings. With the setting `adapt` Simon chooses its
  level by itself after each game: up when the person has won, down after a defeat.
- Simon moves only while the board is homed (a safe-mode build does not need that).
- `POST /engine` `{enabled?, side?, max_millis?, settings?: {level: 5}}`

Moves made by hand are recognised once the board has matched the game position
and the pieces rest again. Castling: king first. For a capture, lift the taken
piece off first or together with yours. Promotions are read as queens.

## Replaying games

`POST /show` lets the board play a game by itself: `{"action": "start", "list": [1], "seconds": 3}`. `GET /show` lists the eleven famous ones.
For a game of your own send its PGN first; it is number 0:

```bash
B=http://openphantom.local/api/v1
python3 -c 'import json,sys; print(json.dumps({"pgn": sys.stdin.read()}))' < game.pgn |
  curl -s -X POST -H 'Content-Type: application/json' -d @- $B/show/pgn
curl -s -X POST -H 'Content-Type: application/json' -d '{"action": "start", "list": [0], "repeat": "off"}' $B/show
```

- `pause`, `resume`, `next`, `previous`, `stop`; while paused `forward` and `back` for one half-move. `/stop` pauses too.
- Before a game the motors carry all pieces to where it begins, and after `stop` home. That needs a homed board on which the pieces stand
  as in the game before.
- It waits if a piece is missing or in the way. Moves by hand do not count meanwhile, and the games are not kept in the archive.

## Finished games

The board keeps the last 116 to 120 games, also without power; the oldest make room.
Before version 0.6.0 there were eight more: a board that has stored more than 120 games loses up to eight with the update, so download `all.pgn` first.
Kept is every game that ended (mate, stalemate, draw), and one that was broken off by a
new game after at least 4 half-moves, with the result `*`. A game is written to flash once
the board rests; at most four can wait for that.

| | Returns |
|---|---|
| `GET /games` | `{"games": [{id, date, white, black, result, moves}]}`, newest first, at most 20. `moves` counts half-moves. `?before=ID` continues with older ones |
| `GET /games/3.pgn` | one game as PGN file |
| `GET /games/all.pgn` | all kept games, oldest first; `404` if there is none |
| `GET /games/current.pgn` | the running game, or the one just finished |
| `POST /time` | `{unix, offset_minutes?}`: seconds since 1970 (UTC), and how far local time is ahead of it. The board asks no server for the time. Without this, dates are `????.??.??`; a game under way gets its date if the time comes before its end |

Players are `Human` and `Simon <level>`, according to who made the moves: `Human and Simon 5`
if a side changed hands (a comment in the PGN says where), `Simon 3-5` if the level was
changed. A game of more than 400 half-moves is kept in several parts, each a valid PGN of
its own with a comment that says so. `POST /reset` does not erase the games. At most two
downloads at a time, or fewer while the page is loading; more get `503 busy`.

```bash
curl -OJ http://openphantom.local/api/v1/games/all.pgn
```

### The running game after switching off

Each half-move is written to flash as soon as the motors rest, and the game goes on at the next start in WiFi mode: position, moves,
names, the taken pieces the board knows, and the chess clock as it was after the last move. `GET /game` then says `resumed: true` until
somebody moves, and the clock waits as long. If it is Simon's turn, he moves once the board has homed.

- If pieces stand elsewhere, `differs` names the squares, as always, and nothing moves on its own until they are right.
- If all pieces stand at home, although they had been moved in the game (or pawns in the middle chose the radio), a new game begins, and the unfinished one is kept.
- A move that the motors were making when the power went does not count. Put its pieces back to where they were before; Simon waits for
  it, and then moves again.
- A replay does not go on.

## Events

WebSocket `/api/v1/events`, one JSON object per message: `board`, `motion`,
`alive` (a sign of life every 5 seconds, up to 20 while the motors run, with the `ply`), `lease` (who has the board), `again` (a piece was left behind, the board centres it and tries once more), `clock` (it has begun to run, or stands still), `home`, `seek` and `home_check` (steps of homing), `hit` (the load readings that
stopped a movement, also at every end stop), `game`, `engine`, `show`, `error` in
`type`. All of them are described in [openapi.yaml](openapi.yaml), schema `Event`.
