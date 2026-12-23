# OpenPhantom REST API

What the firmware implements today. Base: `http://openphantom.local/api/v1` (in
setup mode `http://192.168.4.1/api/v1`). JSON in and out. POST needs
`Content-Type: application/json` and an object as body (`{}` if there is nothing
to say). There is no login: anyone on the network can use the board.

Planned: one optional password for the web page and the API, set during the WiFi
setup, removed by the settings reset. It will use HTTP digest login, so the
password itself is not sent. HTTPS is left for a later revision: a connection
takes about 40 KB of memory, more than is safe to spare next to the chess engine
and Bluetooth, and browsers would warn about the self-signed certificate.

Errors are `{"error": "<code>", "code": <http status>, "detail": "..."}`.

## State

| GET | Returns |
|---|---|
| `/status` | firmware, safe_mode, board_version (0 = not recognised), board_tested (false: a version this firmware has never run on), state, homed, x, y, last_error, queue_len, drivers_answered, network, heap. battery_pct (null: not known yet), external_power, charging, charged. External power also reads true with USB alone and does not prove that the motors have power |
| `/board` | `matrix[rank][file]`, 10x10 with the outer lane, 1 = piece |
| `/selftest` | what can be told without moving |

## Motion

These answer `202 {"ok":true,"id":N}` at once; the result follows as a `motion`
event with that id. In a safe-mode build they answer `409 safe_mode`.

| POST | Body | Does |
|---|---|---|
| `/home` | | run gently to the bottom and the right stop, then check the position with a magnet and a sensor |
| `/centre` | | pull every piece to the middle of its square |
| `/move` | `{from, to, speed?}` | carry one piece to a free square, around the others |
| `/goto` | `{x, y, speed?}` | move the carriage without a piece |
| `/setup` | `{target?}` | fill the squares of `startpos` or a FEN. Sensors cannot tell pieces apart: it does not sort them |
| `/magnet` | `{on}` | |
| `/speed` | `{speed}` | used when a command names none; stored |
| `/stop` | | interrupt at once, empty the queue. After an interrupted move, home again |

Failures: `not_homed`, `driver_silent`, `no_end_stop`, `no_piece`, `occupied`,
`no_path`, `lane_full`, `not_verified`,
`magnet_not_seen` (homing stopped at something that is not the end stop),
`blocked` (ran into something), `driver_fault` (short circuit or overheating), `pieces_missing`, `stopped`, `timeout`.
After `blocked` and `not_verified` the position is no longer trusted: home again.

`speed` is a number or a name: 1 `silent`, 2 `slow`, 3 `medium`, 4 `fast`,
5 `blitz`. See [MOTION-COMPARISON.md](MOTION-COMPARISON.md).

## Settings

- `GET /config`: every setting with name, title, range, default and value.
- `POST /config` `{name: value, ...}`: all are checked before any is stored.
- `POST /wifi` `{ssid, pass, hostname}`: stores and restarts.

## Game and engine

- `GET /game`: fen, turn, check, result, last move, `board_matches`.
- `POST /game/new` `{fen?}`
- `POST /game/move` `{move: "e2e4", physical?: true}`: `physical: false` only
  records the move. Promotions default to a queen (`e7e8n` for others).
- `GET /engine`: name, memory, colour, time, and the engine's own settings.
- `POST /engine` `{enabled?, side?, max_millis?, settings?: {level: 5}}`

Moves made by hand are recognised once the board has matched the game position
and the pieces rest again. Castling: king first. For a capture, lift the taken
piece off first or together with yours. Promotions are read as queens.

## Events

WebSocket `/api/v1/events`, one JSON object per message: `board`, `motion`,
`home`, `seek` and `home_check` (steps of homing), `hit` (the load readings that
stopped a movement, also at every end stop), `game`, `engine`, `error` in
`type`.
