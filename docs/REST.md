# OpenPhantom REST API

What the firmware implements today. Base: `http://openphantom.local/api/v1` (in
setup mode `http://192.168.4.1/api/v1`). JSON in and out. POST needs
`Content-Type: application/json` and an object as body (`{}` if there is nothing
to say). There is no login: anyone on the network can use the board.

Errors are `{"error": "<code>", "code": <http status>, "detail": "..."}`.

## State

| GET | Returns |
|---|---|
| `/status` | firmware, safe_mode, state, homed, x, y, last_error, queue_len, drivers_answered, network, heap. `battery_pct` is null until the input is known |
| `/board` | `matrix[rank][file]`, 10x10 with the outer lane, 1 = piece |
| `/selftest` | what can be told without moving |

## Motion

These answer `202 {"ok":true,"id":N}` at once; the result follows as a `motion`
event with that id. In a safe-mode build they answer `409 safe_mode`.

| POST | Body | Does |
|---|---|---|
| `/home` | | find the stops, set the origin |
| `/calibrate` | | measure travel and motor load, report, change nothing |
| `/move` | `{from, to, speed?}` | carry one piece to a free square, around the others |
| `/goto` | `{x, y, speed?}` | move the carriage without a piece |
| `/setup` | `{target?}` | fill the squares of `startpos` or a FEN. Sensors cannot tell pieces apart: it does not sort them |
| `/magnet` | `{on}` | |
| `/speed` | `{class}` | `slow`, `mid`, `fast`; used by `/setup` |
| `/stop` | | interrupt at once, empty the queue. After an interrupted move, home again |

Failures: `not_homed`, `driver_silent`, `no_end_stop`, `no_piece`, `occupied`,
`no_path`, `lane_full`, `not_verified`, `pieces_missing`, `stopped`, `timeout`.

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
`home`, `calibration`, `game`, `engine`, `error` in `type`.
