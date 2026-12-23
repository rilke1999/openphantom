# Phantom chessboard: Bluetooth LE API

**Writing a program? Take [BLUETOOTH-API.md](BLUETOOTH-API.md)**, the reference with examples. This page collects what others had
found out before, with its sources, and the older firmware 0.1.x.

Unofficial. Compiled 2026-12-23 from public code.

> **What stock 0.3.3 really does, message by message: [BLE-BEHAVIOUR.md](BLE-BEHAVIOUR.md)**, seen by
> running it on the emulated board. Where the two pages differ, that one is right. In short: the letter
> after the matrix is the colour of the hand's side; `06` carries a number as a byte; after an app's move
> come `08`, `0C`, `Board Playing`; `02` waits for the app's turn and needs the ` E` at its end; in an
> error report `0` is a piece and `1` an empty square; `MATRIX` stays silent except in the show of famous games; `0E` moves the pieces.

Each claim carries its source:

| Tag | Source | Weight |
|---|---|---|
| **[FW]** | Manufacturer source, [phantomchessboard/Firmware](https://github.com/phantomchessboard/Firmware), version 0.1.6 | Read directly in code; applies to 0.1.6 only |
| **[HA]** | [luketadams/phantom-chess-ha](https://github.com/luketadams/phantom-chess-ha), which cites manufacturer protocol documents (0.3.0, 0.3.2) and a radio capture of the official app on 0.3.3 | Used on real 0.3.x hardware |
| **[EMU]** | The original 3.x firmware in the emulator ([method](../sim/esp32sim/README.md)); all of it in [BLE-BEHAVIOUR.md](BLE-BEHAVIOUR.md) | Measured by us, not on a real board |
| **[APP]** | The original app, version 4.1.2: messages recorded with our board, and names in its code | Real use; the names do not say which number belongs to them |
| **[PY]** | [hopkira/phantom_chessboard](https://github.com/hopkira/phantom_chessboard), standalone Python driver | Used on real hardware; firmware version not stated |

The 0.3.x protocol below is confirmed against the stock 3.x firmware — see [STOCK-FIRMWARE-FINDINGS.md](STOCK-FIRMWARE-FINDINGS.md).

## Which part applies

Read the `version` characteristic, or look for the GAME characteristic `cc68a66e-…`:

- GAME present: firmware 0.3.x, use **part A**.
- `c60c786b-…` present and GAME absent: firmware 0.1.x, use **part B**.

## Connection

- BLE peripheral, name `Phantom <number>`, advertises service `fd31a840-22e7-11eb-adc1-0242ac120002`. [FW]
- One client at a time in practice. Close the Phantom app first. [PY]
- No pairing, encryption or password: the 0.1.6 source sets none, and the app's session on 0.3.3 ran unencrypted. [FW][HA]
  **Anyone in radio range can control the board**, including factory reset.
- Use write **with** response. Write-without-response on GAME is silently dropped. [HA]
- Values are ASCII text unless noted. GAME messages start with one binary opcode byte.
- A game start is 103 bytes, so an MTU above 23 is needed.
- **Linux/BlueZ is reported not to work on 0.3.2 and 0.3.3** (ATT error 0x0D). Apple's stack and an ESP32 running ESPHome's Bluetooth proxy do. The cause is unresolved. [HA]

## Position matrix (both generations)

100 characters: a 10×10 grid whose outer ring is the tray for captured pieces.

- Sent to the board **file by file**: a border row, then files a to h, then a border row. Each file is border, rank 8 down to rank 1, border.
- `KQRBNP` white, `kqrbnp` black, `.` empty.

Start position:

```
..........
.rp....PR.
.np....PN.
.bp....PB.
.qp....PQ.
.kp....PK.
.bp....PB.
.np....PN.
.rp....PR.
..........
```

(join the lines without breaks). I ran the encoders from [HA] and [PY] on two positions and they gave identical output; the indexing in [FW] agrees.

---

## Part A: firmware 0.3.x

### Characteristics

| Name | UUID | Use |
|---|---|---|
| GAME | `cc68a66e-3bfa-4614-a77f-f46954a4c103` | Write commands, notify events |
| STATE | `acb6543c-92ca-11ee-b9d1-0242ac120002` | Read/notify status text |
| SELECT_MODE | `c08d3691-e60f-4467-b2d0-4a4b7c72777e` | `1` sculpture, `2` play, `3` pause/home |
| SPEED | `acb646cc-92ca-11ee-b9d1-0242ac120002` | `1` silent, `2` slow, `3` medium, `4` fast, `5` blitz |
| SOUND | `acb64a32-92ca-11ee-b9d1-0242ac120002` | Volume, `0` to `32` |
| BATTERY | `7b204548-40c4-11eb-adc1-0242ac120002` | `percent,wall,charging,done`; can exceed 100 |
| MATRIX | `1b034927-77e8-433e-ac4c-27302e5e853f` | `message,<100 pieces>,<100 sensor bits>` |
| VERSION | `392d9e66-937a-11ee-b9d1-0242ac120002` | Firmware version |
| SLIDE_DELAY | `b5a650ea-92ca-11ee-b9d1-0242ac120004` | 0.3.2+, ms, `0` to `1500` |
| SCULPTURE | `7eeaef37-1078-4462-9fcc-1a2a1152da45` | Playlists for display mode |

### GAME opcodes

| Byte | Name | Payload | Direction |
|---|---|---|---|
| `00` | Game start / set position | `<matrix>,W` or `<matrix>,B` | to board |
| `01` | Game end, go to HOME | none | to board |
| `02` | Move a piece | `M e7-e5 E`, capture `M f6xe4 E`. The third word is `E`, or the piece a pawn becomes: `M a7-a8 Q` [EMU] | to board |
| `03` | Human move | `M 1 e2-e4` or `M 1 d5xe4` | from board |
| `03` | Verdict on that move | `1` accept, `2` reject; `Q`, `R`, `B`, `N`: accept, and the pawn becomes that piece [EMU] | to board |
| `04` | The player has moved on the phone's screen: play it. Not in [PY], [HA] or [FW]; found by recording the app, see [BLE-BEHAVIOUR.md](BLE-BEHAVIOUR.md#moves-on-the-phones-screen-opcode-04) [EMU] | `M f2-f4 E` | to board |
| `05` | Take back | `count,FEN,side`; side `1` board next, `0` app next | to board |
| `06` | Acknowledgement | code byte | from board |
| `07` | Recalibrate | none | to board |
| `08` | What do the sensors see? Answered with `08` and 100 characters [EMU] | none | to board |
| `08` | Position report | `CLEAN: Match…` or `ERROR: …` plus matrices | from board |
| `09` | Play sound | `1` check, `2` checkmate | to board |
| `0A` | Who moves next | `0` two humans, `1` human at the board, `2` app | to board |
| `0B` | Assistance flags | `C,E,S,W,A,G,SD,JC`, each `0`/`1` | to board |
| `0C` | Mechanical move finished | | from board |
| `0D` | Centre all pieces | none | to board |
| `0E` | Resynchronise to a position; [PY] and [HA] call it "reset detection", and the app has a menu item of that name | FEN | to board |

Assistance flags: castling, en passant, snap to centre, auto-correct wrong move, advanced capture, strict play, slide detection, jump to centre. [HA] recommends `1,1,1,0,0,0,1,0`, because auto-correct fights with an external program.

The app's own names for opcodes include `gameStart`, `gameEnd`, `movement`, `movementVerify`, `takeback`, `calibrate`, `errorMsg` and
`resetDetection`. The SCULPTURE characteristic has a list of opcodes of its own, and the app brings 11 famous games (and one for tests) as PGN
that it can send to the board in pieces. [APP]

### Playing a game

1. Connect; subscribe to STATE and GAME.
2. Write `01` to GAME; wait for STATE `HOME`.
3. Write `2` to SELECT_MODE.
4. Write `00` + matrix + `,W`. The board physically arranges the pieces, which can take minutes.
5. Wait for STATE `Waiting Side`. A side sent earlier is ignored. [HA]
6. Write `0A` + `1` (human first) or `2` (program first).
7. STATE becomes `Board Playing` (human's turn) or `BLE Playing` (program's turn).
8. On `03 M 1 e2-e4`, check legality yourself and answer `03 1` or `03 2`. **The board does not know the rules of chess.**
9. Send the reply with `02 M e7-e5 E`, then wait for `0C` or the next playing state.
   If the person moves on your screen instead of on the board, send `03 1`, `04 M e2-e4 E`, `0A 2`, then your reply with `02`.
10. Finish with `01`.

A timeout means the physical position is *unknown*, not that the move failed. Do not resend blindly.

Other STATE texts: `Setting Up`, `Managing Mismatch`, `Snapping Pieces`, `Calibrating`, `Homing`. Corrections appear as `R b6-a1`: the rook on b6 belongs on a1.

### Where the sources disagree

| Topic | Conflict | Suggested handling |
|---|---|---|
| `0A` side | [PY] calls `1`/`2` white/black; [HA] says board/app to move, citing the manufacturer | Same result from the start position. Use board/app for other positions |
| `09` | [PY] sends it before captures as a "preamble"; [HA] documents it as a sound | Likely just plays a sound. Test captures without it |
| `02` | [PY] uses it for every program move; [HA] resends the whole position with `00` | Try `02` first: it is far simpler |
| `02`, with a number | A comment in [HA] says that the maker's document wants `M 1 e2-e4 E` | Wrong for 3.x: with a number the board does not move [EMU] |
| `0E` | [PY] sends a full FEN and expects pieces to move; [HA] sends only the placement and says they do not | Keep hands clear on first use |
| `0C` | [HA] found it unreliable on 0.3.3 | Also accept a new playing state as completion |

---

## Part B: firmware 0.1.6 (from published source)

One characteristic per function, all under the same service.

| Name | UUID | Use |
|---|---|---|
| SELECT_MODE | `c08d3691-e60f-4467-b2d0-4a4b7c72777e` | `1` sculpture, `2` play, `3` pause, `4` self-test, `5` tutorial, `6` transport lock, `7` calibrate during a game, `9` take back during a game |
| PLAY_INFO | `d7f0b4ea-9b52-11ee-b9d1-0242ac120002` | `1` human first, anything else app first |
| MATRIX_INIT_GAME | `e00b41ea-e840-4793-90d9-6c682cac695d` | 100-character matrix |
| STATUS_BOARD | `06034924-77e8-433e-ac4c-27302e5e853f` | Notifies human moves, `M 1 e2-e4` |
| CHECK_MOVE | `9cc3b57e-eee5-4d3e-8c1d-3fbd636d6780` | `1` accept, `2` reject |
| RECEIVE_MOVEMENT | `c60c786b-bf3f-49d8-bd9e-c268e0519a7b` | Program move, `M e7-e5`, at most 25 characters |
| TAKEBACK | `89185e7a-78ef-4bb0-b48f-c0f53f21fc1b` | `capturedPieces,FEN,side`, with mode `9` |
| SPEED | `acb646cc-92ca-11ee-b9d1-0242ac120002` | `1`, `2`, `3` |
| DIAGNOSTIC | `1b034928-77e8-433e-ac4c-27302e5e853f` | Error texts |

STATE, BATTERY, MATRIX and VERSION are as in part A. The full list is in [`include/BLE.h`](https://github.com/phantomchessboard/Firmware/blob/main/include/BLE.h).

Game: write `2` to SELECT_MODE, `1` to PLAY_INFO, then the matrix; wait for STATE `Playing`. Exchange moves through STATUS_BOARD, CHECK_MOVE and RECEIVE_MOVEMENT. Castling is sent as the king's move. Disconnecting ends the game.

## Characteristics to leave alone

| UUID | Why |
|---|---|
| `93601602-bbc2-4e53-95bd-a3ba326bc04b` | Firmware update. In 0.1.6 **one write of any content** restarts the board into update mode, where it stays until an update succeeds or fails |
| `b583ff00-b77a-42f5-a53f-a9bf4c291d80` | Any write is a factory reset, including playlists and calibration |
| `b5a650ea-92ca-11ee-b9d1-0242ac120002`, `c43f07d7-a64a-4776-a35f-6190a53c1c86` | Rotation and calibration type: any write restarts the board |

### Update protocol in 0.1.6 [FW]

1. First write of anything: the board sets a flag and restarts.
2. Reconnect. Write the image size as 4 bytes, little-endian.
3. Write the image in chunks. Replies: `01 00` next, `02 00` done, `FF <code>` error (the board erases the slot and restarts).

There is **no signature check** in this source, only ESP-IDF's image integrity check. Whether 0.3.x behaves the same is unknown.

### Recovery by power switch in 0.1.6 [FW]

The board counts starts that are cut off early in boot. Interrupt it repeatedly and then let it start: 2 to 7 counted starts run the self-test, 8 to 14 do a factory reset, which also clears a stuck update flag. Unverified on 0.3.x.
