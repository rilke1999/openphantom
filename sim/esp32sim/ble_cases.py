#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Test cases for the Bluetooth interface, run on the emulated board.

    ble_cases.py [--firmware stock|BUILD_DIR] [--jobs N] [-v] [CASE ...]
    ble_cases.py --compare BUILD_DIR [CASE ...]        the original and ours, side by side
    ble_cases.py --list

`stock` is the original firmware from your own backup (a copy is used), BUILD_DIR a
PlatformIO build of ours (bootloader.bin, partitions.bin, firmware.bin, firmware.elf).
CASE is a name or the start of one. What the original does: docs/BLE-BEHAVIOUR.md.

Needs esp32sim with the board model (README.md) in $ESP32SIM. $BACKUP names another
backup, $OBJCOPY the ESP32 toolchain's objcopy (only for our build). The emulator
offers a WebSocket on this computer only; the tool talks to it as the phone would, so
a case waits for answers instead of trusting fixed times. Seconds are emulated ones.

The cases are data: one emulator per session, its cases in order. One step per line:

    write NAME BYTES     with response; BYTES are hex pairs, "text" and $NAMES of POSITIONS.
                         Expects success; `write!` expects an ATT error
    command NAME BYTES   write without response
    read NAME ~ REGEX    the value now
    see NAME ~ REGEX [in S]     a notification since the last action, any order
    then NAME ~ REGEX [in S]    the same, but after the one found last
    not NAME ~ REGEX [in S]     no such notification for S seconds from now
    hand e2e4 | e2 | e2=P       a hand moves, takes off, puts on a piece
    piece e4 P | piece e4 -     what stands there now (from the emulator's timeline)
    sleep S, connect, disconnect, home, game POSITION COLOUR SIDE

A step with `?` in front is not needed by a phone app: a difference is noted, not failed.
"""
import argparse, json, os, re, shutil, signal, socket, struct, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
SIM = Path(os.environ.get("ESP32SIM") or ROOT.parent / "esp32sim")

UUID = {
    "GAME": "cc68a66e-3bfa-4614-a77f-f46954a4c103", "STATE": "acb6543c-92ca-11ee-b9d1-0242ac120002",
    "SELECT_MODE": "c08d3691-e60f-4467-b2d0-4a4b7c72777e", "SPEED": "acb646cc-92ca-11ee-b9d1-0242ac120002",
    "SOUND": "acb64a32-92ca-11ee-b9d1-0242ac120002", "BATTERY": "7b204548-40c4-11eb-adc1-0242ac120002",
    "MATRIX": "1b034927-77e8-433e-ac4c-27302e5e853f", "DIAG": "1b034928-77e8-433e-ac4c-27302e5e853f",
    "VERSION": "392d9e66-937a-11ee-b9d1-0242ac120002", "SLIDE_DELAY": "b5a650ea-92ca-11ee-b9d1-0242ac120004",
    "SCULPTURE": "7eeaef37-1078-4462-9fcc-1a2a1152da45", "LOG": "250e79ac-f0d7-43cc-ad6a-63544b5c6663",
    "LOG_CONTROL": "8214eea7-9748-4b70-809b-5a45b6096ccc",
}
SUBSCRIBE = ("GAME", "STATE", "SELECT_MODE", "MATRIX", "DIAG", "BATTERY", "SCULPTURE")


def matrix(fen):
    rows = ["".join("." * int(c) if c.isdigit() else c for c in r) for r in fen.split("/")]
    return "." * 10 + "".join("." + "".join(r[f] for r in rows) + "." for f in range(8)) + "." * 10


START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR"
POSITIONS = {
    "START": matrix(START),
    "CASTLE": matrix("rnbqkbnr/pppppppp/8/8/2B5/5N2/PPPPPPPP/RNBQK2R"),
    "CENTRE": matrix("rnbqkbnr/pppp1ppp/8/4p3/3P4/8/PPP1PPPP/RNBQKBNR"),
    "PROMOTE": matrix("1nbqkbnr/Pppppppp/8/8/8/8/1PPPPPPP/RNB1KBNR"),     # the white queen lies in the lane
    "OPEN": matrix("rnbqkbnr/pppp1ppp/4p3/8/3P4/5N2/PPP1PPPP/RNBQKB1R"),
}

# session: [(case, what it shows, steps)]. The first case of a session starts at power on.
CASES = {}

CASES["start"] = [
    ("power_on", "a client can connect, read and write while the board is still homing", r"""
        connect
        read VERSION ~ ^0\.3\.\d+$
        read STATE ~ ^Homing$
        ?read GAME ~ ^0,1,1,1,1,0,0,1,0$
        ?read SOUND ~ ^\d+
        read SPEED ~ ^[1-5]$
        see BATTERY ~ ^\d+,[01],[01],[01]$ in 12"""),
    ("characteristics", "the ones clients use, and what they allow", r"""
        can GAME read write notify
        can STATE read notify
        can SELECT_MODE read write
        can SPEED read write
        can SOUND read write
        can BATTERY read notify
        can MATRIX read notify
        can VERSION read
        can SLIDE_DELAY read write
        can SCULPTURE read write notify
        ?can SELECT_MODE notify
        ?can LOG read write notify
        ?can LOG_CONTROL read write"""),
    ("start_early", "a start sent while homing is carried out afterwards; pieces are moved into place", r"""
        write SELECT_MODE "2"
        write GAME 00 $OPEN ",W"
        ?see STATE ~ ^Starting Game$ in 2
        see STATE ~ ^Setting Up$ in 60
        ?see STATE ~ ^N g1-f3$ in 20
        see STATE ~ ^Waiting Side$ in 60
        see GAME ~ ^\x08CLEAN: Match in 2
        see GAME ~ ^\x0c$ in 2
        piece f3 N
        piece g1 -
        piece d4 P
        piece e6 p"""),
    ("waiting_side", "the board asks for the side again and again", r"""
        read STATE ~ ^Waiting Side$
        see GAME ~ ^\x06\x03$ in 3
        ?read GAME ~ ^3,"""),
    ("side", "the side is acknowledged and the board plays", r"""
        write GAME 0a "1"
        see GAME ~ ^\x06\x04$ in 2
        see STATE ~ ^Board Playing$ in 3
        ?read GAME ~ ^4,"""),
    ("end", "the end of a game", r"""
        write GAME 01
        ?see STATE ~ ^Ending Game$ in 2
        ?see GAME ~ ^\x06\x01$ in 2
        see STATE ~ ^HOME$ in 90
        ?see GAME ~ ^\x06\x00$ in 1
        read STATE ~ ^HOME$
        ?read SELECT_MODE ~ ^3$
        ?piece g1 N
        ?piece d2 P"""),
    ("home_repeats", "HOME is notified again every second", r"""
        sleep 1.5
        ?see STATE ~ ^HOME$ in 2"""),
    ("start_like_the_app", "end, play mode, start without a pause between them", r"""
        write GAME 01
        write SELECT_MODE "2"
        write GAME 00 $START ",W"
        see STATE ~ ^Waiting Side$ in 60
        write GAME 0a "1"
        see STATE ~ ^Board Playing$ in 3
        write GAME 01
        see STATE ~ ^HOME$ in 60"""),
    ("start_without_mode", "a start while SELECT_MODE is still 3", r"""
        write GAME 00 $START ",W"
        ?see STATE ~ ^Waiting Side$ in 25"""),
]

CASES["hand"] = [
    ("hand_move", "a move by hand, accepted", r"""
        connect
        see STATE ~ ^(Snapping Pieces|HOME)$ in 60
        game START W 1
        hand e2e4
        see GAME ~ ^\x03M 1 e2-e4$ in 5
        read STATE ~ ^Board Playing$
        write GAME 03 "1"
        see STATE ~ ^BLE Playing$ in 5
        piece e4 P"""),
    ("app_move", "the answer: report, done, then the hand's turn", r"""
        game START B 2
        write GAME 02 "M e2-e4 E"
        see GAME ~ ^\x0c$ in 30
        see GAME ~ ^\x08CLEAN: Match in 3
        see STATE ~ ^Board Playing$ in 3
        ?see GAME ~ ^\x08CLEAN: Match\.,,$ in 1
        piece e4 P
        piece e2 -"""),
    ("hand_reject", "a rejected move is taken back by the magnet and may be tried again", r"""
        game START W 1
        hand d2d3
        see GAME ~ ^\x03M 1 d2-d3$ in 5
        write GAME 03 "2"
        see STATE ~ ^Managing Mismatch$ in 3
        ?see STATE ~ ^P d3-d2$ in 3
        then STATE ~ ^Board Playing$ in 20
        see GAME ~ ^\x08CLEAN: Match in 3
        piece d2 P
        piece d3 -
        hand d2d4
        see GAME ~ ^\x03M 1 d2-d4$ in 5
        write GAME 03 "1"
        see STATE ~ ^BLE Playing$ in 5"""),
    ("app_capture", "the captured piece is taken off first; one message for the whole", r"""
        game CENTRE B 2
        write GAME 02 "M d4xe5 E"
        see GAME ~ ^\x0c$ in 40
        see STATE ~ ^Board Playing$ in 3
        piece e5 P
        piece d4 -"""),
    ("hand_wrong_colour", "a piece of the app's colour is put back and not reported", r"""
        game START W 1
        hand h7h6
        not GAME ~ ^\x03 in 1.5
        see STATE ~ ^Managing Mismatch$ in 3
        then STATE ~ ^Board Playing$ in 20
        piece h7 p"""),
    ("hand_against_the_rules", "the board does not judge: a rook jumps", r"""
        game START W 1
        hand a1a5
        see GAME ~ ^\x03M 1 a1-a5$ in 5
        write GAME 03 "2"
        see STATE ~ ^Board Playing$ in 25
        piece a1 R"""),
    ("lifted_and_put_back", "no message for a piece that goes back to its square", r"""
        game START W 1
        hand b1
        sleep 1.5
        hand b1=N
        not GAME ~ ^\x03 in 3
        read STATE ~ ^Board Playing$"""),
    # the captured piece is in the player's hand, so no position can be set up afterwards: keep it last
    ("hand_capture", "x in the text when the hand takes a piece", r"""
        game CENTRE W 1
        hand d4e5
        see GAME ~ ^\x03M 1 d4xe5$ in 6
        write GAME 03 "1"
        see STATE ~ ^BLE Playing$ in 5"""),
]

CASES["mismatch"] = [
    ("early_verdict", "an accept that comes too early is used for the next hand move", r"""
        connect
        see STATE ~ ^(Snapping Pieces|HOME)$ in 60
        game START W 1
        write GAME 03 "1"
        sleep 0.5
        read STATE ~ ^Board Playing$
        hand e2e4
        see GAME ~ ^\x03M 1 e2-e4$ in 5
        see STATE ~ ^BLE Playing$ in 5
        read STATE ~ ^BLE Playing$"""),
    ("hand_castles", "one message for castling; the board brings the rook", r"""
        game CASTLE W 1
        hand e1g1
        see GAME ~ ^\x03M 1 e1-g1$ in 5
        write GAME 03 "1"
        see STATE ~ ^BLE Playing$ in 15
        piece g1 K
        ?piece f1 R"""),
    ("app_castles", "castling as the king's move, one message at the end", r"""
        game CASTLE B 2
        write GAME 02 "M e1-g1 E"
        see GAME ~ ^\x0c$ in 40
        see STATE ~ ^Board Playing$ in 3
        piece g1 K
        piece f1 R
        ?not GAME ~ ^\x0c$ in 1"""),
    ("mismatch_report", "auto-correct off: a rejected move waits for the hand and is reported", r"""
        game START W 1
        write GAME 0b "1,1,1,0,0,0,1,0"
        hand e2e4
        see GAME ~ ^\x03M 1 e2-e4$ in 5
        write GAME 03 "2"
        see STATE ~ ^Managing Mismatch$ in 3
        see GAME ~ ^\x08ERROR in 12
        ?see GAME ~ ^\x08ERROR: Chessboard and sensor matrix do not match\.,[.KQRBNPkqrbnp]{100},1{11}0011110011[01]{78}1$ in 1
        ?piece e4 P
        hand e4e2
        see GAME ~ ^\x08CLEAN: Match in 5
        see STATE ~ ^Board Playing$ in 5
        write GAME 0b "1,1,1,1,0,0,1,0" """),
    ("move_queue", "a move sent too early waits for the app's turn", r"""
        game START W 1
        write GAME 02 "M e7-e5 E"
        sleep 1.5
        piece e7 p
        hand e2e4
        see GAME ~ ^\x03M 1 e2-e4$ in 5
        write GAME 03 "1"
        ?see GAME ~ ^\x0c$ in 15
        ?piece e5 p"""),
    ("mode_play_in_game", "SELECT_MODE 2 does not disturb a game", r"""
        game START W 1
        write SELECT_MODE "2"
        sleep 1
        read STATE ~ ^Board Playing$"""),
]

CASES["app"] = [
    ("app_first", "the app plays white: colour B, side 2", r"""
        connect
        see STATE ~ ^(Snapping Pieces|HOME)$ in 60
        game START B 2
        read STATE ~ ^BLE Playing$
        write GAME 02 "M g1-f3 E"
        see GAME ~ ^\x0c$ in 30
        see STATE ~ ^Board Playing$ in 3
        hand e7e5
        see GAME ~ ^\x03M 1 e7-e5$ in 5
        write GAME 03 "1"
        see STATE ~ ^BLE Playing$ in 5"""),
    ("app_empty_square", "nothing to move: no motion, but done at once", r"""
        game START B 2
        write GAME 02 "M d5-d6 E"
        see GAME ~ ^\x0c$ in 3
        see STATE ~ ^Board Playing$ in 3
        ?not GAME ~ ^\x08 in 0.5"""),
    ("app_nonsense", "text that is no move is treated the same", r"""
        game START B 2
        write GAME 02 "hello"
        see GAME ~ ^\x0c$ in 3
        see STATE ~ ^Board Playing$ in 3"""),
    ("app_without_e", "the E at the end is needed", r"""
        game START B 2
        write GAME 02 "M e2-e4"
        ?see STATE ~ ^Board Playing$ in 5
        sleep 3
        ?piece e2 P"""),
    ("app_empty_move", "an opcode without a move does nothing", r"""
        game START B 2
        write GAME 02
        not GAME ~ ^\x0c in 2
        read STATE ~ ^BLE Playing$"""),
    ("app_early", "a move sent before the side is chosen is kept", r"""
        game START B -
        write GAME 02 "M e2-e4 E"
        sleep 1
        piece e2 P
        write GAME 0a "2"
        ?see GAME ~ ^\x0c$ in 20
        ?see STATE ~ ^Board Playing$ in 3
        ?piece e4 P"""),
    ("app_write_command", "a write without response", r"""
        game START B 2
        command GAME 02 "M d2-d4 E"
        ?see GAME ~ ^\x0c$ in 15
        sleep 1"""),
    ("last_word", "the third word of a move may be anything, not only E", r"""
        game START W 2
        write GAME 02 "M e2-e4 S"
        see GAME ~ ^\x0c in 12
        sleep 1
        piece e4 P
    """),
]

CASES["screen"] = [
    ("screen_move", "the player moves on the phone's screen, the app answers: exactly what the app sends", r"""
        connect
        sleep 1
        game START W 1
        write GAME 03 "1"
        write GAME 04 "M f2-f4 E"
        write GAME 0a "2"
        see GAME ~ ^\x06\x04
        write GAME 02 "M e7-e6 E"
        see GAME ~ ^\x08CLEAN in 12
        then STATE ~ ^BLE Playing$
        then GAME ~ ^\x0c in 12
        then STATE ~ ^Board Playing$
        sleep 0.5
        piece f4 P
        piece e6 p
    """),
    ("screen_then_hand", "after that a move by hand is reported and waits for its yes", r"""
        hand g1f3
        see GAME ~ ^\x03M 1 g1-f3$
        ?not STATE ~ ^BLE Playing$ in 1
        write GAME 03 "1"
        see STATE ~ ^BLE Playing$
        write GAME 02 "M d8-h4 E"
        see STATE ~ ^Board Playing$ in 12
    """),
    ("screen_takes", "a capture on the screen", r"""
        write GAME 03 "1"
        write GAME 04 "M f3xh4 E"
        write GAME 0a "2"
        see STATE ~ ^BLE Playing$ in 14
        sleep 0.5
        piece h4 N
    """),
    ("screen_waits", "sent while it is the app's turn it waits for the hand's turn", r"""
        write GAME 04 "M a2-a3 E"
        sleep 2
        piece a2 P
        write GAME 02 "M a7-a6 E"
        see STATE ~ ^Board Playing$ in 12
        then STATE ~ ^BLE Playing$ in 12
        sleep 0.5
        piece a3 P
    """),
    ("screen_nonsense", "a move from an empty square counts as played", r"""
        write GAME 02 "M b7-b6 E"
        see STATE ~ ^Board Playing$ in 12
        write GAME 04 "M e5-e6 E"
        see STATE ~ ^BLE Playing$ in 5
    """),
    ("screen_castles", "castling on the screen: the rook follows", r"""
        game CASTLE W 1
        write GAME 03 "1"
        write GAME 04 "M e1-g1 E"
        write GAME 0a "2"
        see STATE ~ ^BLE Playing$ in 20
        sleep 0.5
        piece g1 K
        piece f1 R
    """),
]

CASES["promote"] = [
    ("promote_hand", "a pawn moved to the last rank by hand: the app answers with the letter of the piece", r"""
        connect
        sleep 1
        game PROMOTE W 1
        hand a7a8
        see GAME ~ ^\x03M 1 a7-a8$
        write GAME 03 "Q"
        see STATE ~ ^BLE Playing$ in 20
        sleep 0.5
        piece a8 Q
    """),
    ("promote_app", "the app's pawn: the letter stands at the end of the move", r"""
        write GAME 02 "M h7-h6 E"
        see STATE ~ ^Board Playing$ in 12
        game START W 2
        game PROMOTE W 2
        write GAME 02 "M a7-a8 Q"
        see GAME ~ ^\x08CLEAN in 25
        then GAME ~ ^\x0c
        then STATE ~ ^Board Playing$
        sleep 0.5
        piece a8 Q
    """),
    ("sensors_asked", "opcode 08 without anything: 100 characters, 0 is a piece", r"""
        write GAME 08
        see GAME ~ ^\x08[01]{100}$
    """),
]

CASES["menu"] = [
    ("menu_centre", "SELECT_MODE 7 centres the pieces, then HOME", r"""
        connect
        see STATE ~ ^HOME$ in 100
        write SELECT_MODE "7"
        see STATE ~ ^Snap to Center$
        then STATE ~ ^Snapping Pieces$
        see SELECT_MODE ~ ^3$ in 80
        see STATE ~ ^HOME$ in 5
    """),
    ("menu_recalibrate", "SELECT_MODE 8 looks for the zero point again, then HOME", r"""
        write SELECT_MODE "8"
        see STATE ~ ^Recalibration$
        then STATE ~ ^Homing$
        see SELECT_MODE ~ ^3$ in 40
        see STATE ~ ^HOME$ in 5
    """),
]

CASES["show"] = [
    ("show_app", "the show of famous games, started as the app does", r"""
        connect
        see STATE ~ ^HOME$ in 100
        write SCULPTURE 09 02 "11,1-2-3-4-5-6-7-8-9-10-11"
        write SCULPTURE 01
        write SELECT_MODE "1"
        see STATE ~ ^Snapping Pieces$
        write SCULPTURE 05 "0"
        see STATE ~ ^Running$ in 100
        see MATRIX ~ ^CLEAN: Match\.,[.a-zA-Z]{100},
        sleep 12
        piece e4 P
        piece c6 p
        piece d4 P
    """),
    ("show_pause", "pause, one move on, one back, go on; the texts are the original's, swapped", r"""
        write SCULPTURE 02
        see STATE ~ ^Running$ in 5
        sleep 6
        write SCULPTURE 0a "1"
        see GAME ~ ^\x08CLEAN in 12
        sleep 2
        write SCULPTURE 0a "0"
        see GAME ~ ^\x08CLEAN in 15
        sleep 2
        write SCULPTURE 01
        see STATE ~ ^Paused$ in 5
        see GAME ~ ^\x08CLEAN in 15
    """),
    ("show_next", "another game: the pieces go back first", r"""
        write SCULPTURE 05 "6"
        see STATE ~ ^Setting Up$ in 15
        see SCULPTURE ~ ^\x011,6$ in 100
        then STATE ~ ^Running$
        sleep 8
        piece e4 P
    """),
    ("show_leave", "SELECT_MODE 3 puts the pieces back and ends at HOME", r"""
        write SELECT_MODE "3"
        see STATE ~ ^Setting Up$ in 15
        see SCULPTURE ~ ^\x010,7$ in 100
        see STATE ~ ^HOME$ in 5
        piece e2 P
        write SCULPTURE 00
        see SCULPTURE ~ ^\x001,0,1,1$
        write SCULPTURE 09
        see SCULPTURE ~ ^\x09\x02
    """),
]

CASES["errors"] = [
    ("unknown_opcode", "no write is refused, unknown ones are ignored", r"""
        connect
        see STATE ~ ^(Snapping Pieces|HOME)$ in 60
        game START W 1
        write GAME 63 "1"
        write GAME ff
        write GAME
        not STATE ~ . in 1
        read STATE ~ ^Board Playing$"""),
    ("side_in_game", "during a game the side is acknowledged but changes nothing", r"""
        game START W 1
        write GAME 0a "2"
        ?see GAME ~ ^\x06\x04$ in 2
        sleep 1
        ?read STATE ~ ^Board Playing$"""),
    ("flags", "assistance flags show in the value of GAME", r"""
        write GAME 0b "1,1,1,0,0,0,1,0"
        ?read GAME ~ ^4,1,1,1,0,0,0,1,0$
        write GAME 0b "1,1,1,1,0,0,1,0"
        ?read GAME ~ ^4,1,1,1,1,0,0,1,0$"""),
    ("sounds", "sounds change nothing", r"""
        write GAME 09 "1"
        write GAME 09 "2"
        write GAME 09
        read STATE ~ ^Board Playing$"""),
    ("resync", "0E moves the pieces to a position", r"""
        game START W 1
        write GAME 0e "rnbqkbnr/pppppppp/8/8/8/5N2/PPPPPPPP/RNBQKB1R"
        see STATE ~ ^Board Playing$ in 30
        ?see GAME ~ ^\x0c$ in 1
        ?piece f3 N
        read STATE ~ ^Board Playing$"""),
    ("take_back", "05 arranges a position and says who is next", r"""
        game START W 1
        write GAME 05 "1,rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR,0"
        see STATE ~ ^BLE Playing$ in 30
        see GAME ~ ^\x08CLEAN: Match in 1
        ?see GAME ~ ^\x0c$ in 1
        ?see GAME ~ ^\x06\x04$ in 1
        piece e4 P
        write GAME 05 "1,rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR,1"
        see STATE ~ ^Board Playing$ in 30
        piece e2 P"""),
    ("start_in_game", "a new start replaces the game", r"""
        game START W 1
        write GAME 00 $START ",W"
        see STATE ~ ^Waiting Side$ in 30
        write GAME 0a "2"
        see STATE ~ ^BLE Playing$ in 3"""),
    ("start_two_players", "side 0: the hand plays both colours in turn", r"""
        game START W 0
        hand e2e4
        see GAME ~ ^\x03M 1 e2-e4$ in 5
        write GAME 03 "1"
        sleep 1
        read STATE ~ ^Board Playing$
        hand e7e5
        see GAME ~ ^\x03M 1 e7-e5$ in 5
        write GAME 03 "1"
        sleep 1
        read STATE ~ ^Board Playing$"""),
    ("recalibrate", "07 homes and returns to the game", r"""
        game START W 1
        write GAME 07
        see STATE ~ ^Calibrating$ in 3
        ?see STATE ~ ^Homing$ in 3
        see STATE ~ ^Board Playing$ in 40"""),
]

CASES["link"] = [
    ("disconnect_mid_move", "the move is finished, the game waits for the client", r"""
        connect
        see STATE ~ ^(Snapping Pieces|HOME)$ in 60
        game START B 2
        write GAME 02 "M e2-e4 E"
        sleep 0.7
        disconnect
        sleep 6
        piece e4 P
        connect
        read STATE ~ ^Board Playing$
        ?read GAME ~ ^4,"""),
    ("game_after_reconnect", "it goes on", r"""
        hand e7e5
        see GAME ~ ^\x03M 1 e7-e5$ in 5
        write GAME 03 "1"
        see STATE ~ ^BLE Playing$ in 5"""),
    ("disconnect_mid_game", "and again while the app thinks", r"""
        disconnect
        sleep 2
        connect
        read STATE ~ ^BLE Playing$
        write GAME 02 "M g1-f3 E"
        see GAME ~ ^\x0c$ in 30
        see STATE ~ ^Board Playing$ in 3
        piece f3 N"""),
    ("speed_values", "any speed text is accepted and read back", r"""
        write SPEED "2"
        read SPEED ~ ^2$
        write SPEED "9"
        write SPEED "x"
        write SPEED
        write SPEED "4"
        read SPEED ~ ^4$
        read STATE ~ ^Board Playing$"""),
    ("sound_values", "the same for the volume", r"""
        write SOUND "16"
        read SOUND ~ ^16
        write SOUND "33"
        write SOUND "x"
        write SOUND
        write SOUND "0"
        read SOUND ~ ^0"""),
    ("slide_delay_values", "the slide delay is limited to 0 to 1500", r"""
        write SLIDE_DELAY "1501"
        ?read SLIDE_DELAY ~ ^1500$
        write SLIDE_DELAY "-1"
        ?read SLIDE_DELAY ~ ^0$
        write SLIDE_DELAY "250"
        read SLIDE_DELAY ~ ^250$"""),
    ("mode_pause", "SELECT_MODE 3 ends the game", r"""
        write SELECT_MODE "3"
        see STATE ~ ^HOME$ in 60
        read SELECT_MODE ~ ^3$"""),
]


# ---------------------------------------------------------------- the emulator as phone and hand
class Broken(Exception):
    pass


def image(firmware, folder):
    """Flash image, symbols and start-up script of one of the two firmwares."""
    flash, elf, script = folder / "flash.bin", folder / "names.elf", folder / "script.txt"
    if firmware == "stock":
        backup = os.environ.get("BACKUP") or next(iter(sorted((ROOT / "firmware/stock-backup").glob("*4MB*.bin"))), None)
        if not backup: raise Broken("no backup in firmware/stock-backup")
        shutil.copy(backup, flash)
        subprocess.run([sys.executable, HERE / "stock_symbols.py", elf], check=True)
        # GPIO 36 carries the board's version first, then the battery
        script.write_text("0 adc 36 1.68\n0.22 adc 36 2.45\n")
        return flash, elf, script
    build, tools = Path(firmware), Path.home() / ".platformio/packages"
    data = bytearray(b"\xff" * 0x400000)
    boot = os.environ.get("BOOT_APP0") or tools / "framework-arduinoespressif32/tools/partitions/boot_app0.bin"
    for at, path in ((0x1000, build / "bootloader.bin"), (0x8000, build / "partitions.bin"), (0xE000, boot), (0x10000, build / "firmware.bin")):
        part = Path(path).read_bytes()
        data[at:at + len(part)] = part
    flash.write_bytes(data)
    objcopy = os.environ.get("OBJCOPY") or tools / "toolchain-xtensa-esp32/bin/xtensa-esp32-elf-objcopy"
    # memory of the real controller, free because the emulator replaces it
    subprocess.run([objcopy, "--add-symbol", "_bt_controller_bss_start=0x3FFB2000,global",
                    "--add-symbol", "_bt_controller_bss_end=0x3FFB4000,global", build / "firmware.elf", elf], check=True)
    script.write_text("0 adc 36 1.68\n1.0 uart0 set radio_log 1\n1.1 uart0 radio bluetooth\n1.9 adc 36 1.68\n3.2 adc 36 2.45\n")
    return flash, elf, script


class Phone:
    def __init__(self, firmware, seconds=400):
        self.folder = Path(tempfile.mkdtemp(prefix="ble-cases-"))
        self.events, self.now, self.alive, self.handle, self.can = [], 0.0, True, {}, {}
        self.mark = self.cursor = 0
        self.change = threading.Condition()
        self.emulator = self.socket = None
        try:
            flash, elf, script = image(firmware, self.folder)
            self.hands, self.timeline = self.folder / "hands.txt", self.folder / "timeline"
            self.hands.touch()
            with socket.socket() as s:
                s.bind(("127.0.0.1", 0))
                port = s.getsockname()[1]
            rom = next(iter(sorted((SIM / "roms").glob("esp32_rev*_rom.elf"))), None)
            if not rom: raise Broken(f"no ROM in {SIM / 'roms'}")
            self.log = open(self.folder / "log.txt", "w")
            # --flash-file: only then does a signal end the run in order and the timeline is complete
            self.emulator = subprocess.Popen([SIM / "target/release/esp32sim", "--chip", "esp32", "--boot", "rom", "--rom", rom,
                "--flash-image", flash, "--flash-file", self.folder / "after.bin", "--elf", elf, "--ble", "--no-dump",
                "--board", f"phantom,hands={self.hands},log={self.timeline}", "--script", script,
                "--max-seconds", str(seconds), "--web", str(port)], stdout=self.log, stderr=subprocess.STDOUT)
            for _ in range(200):
                try:
                    self.socket = socket.create_connection(("127.0.0.1", port))
                    break
                except OSError:
                    if self.emulator.poll() is not None: break
                    time.sleep(0.05)
            if not self.socket: raise Broken("the emulator did not start: " + (self.folder / "log.txt").read_text()[-200:])
            self.socket.sendall(b"GET /ws HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                b"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n")
            self.stream = self.socket.makefile("rb")
            while self.stream.readline().strip(): pass
            threading.Thread(target=self.listen, daemon=True).start()
        except BaseException:
            self.close()
            raise

    def close(self):
        if self.emulator:
            self.emulator.send_signal(signal.SIGTERM)
            try: self.emulator.wait(20)
            except subprocess.TimeoutExpired: self.emulator.kill(); self.emulator.wait()
            self.log.close()
        if self.socket: self.socket.close()
        lines = self.timeline.read_text(errors="replace").splitlines() if self.emulator and self.timeline.exists() else []
        shutil.rmtree(self.folder, ignore_errors=True)
        return lines

    def listen(self):
        try:
            while True:
                first, n = self.stream.read(2)
                n &= 127
                if n == 126: n = struct.unpack(">H", self.stream.read(2))[0]
                elif n == 127: n = struct.unpack(">Q", self.stream.read(8))[0]
                data = self.stream.read(n)
                if first & 15 == 8: break
                if first & 15 != 1: continue
                m = json.loads(data)
                with self.change:
                    if m["t"] == "stat": self.now = m["time"]
                    elif m["t"] == "ble-att": self.received(m)
                    elif m["t"] == "ble-command" and not m["ok"]: self.events.append((self.now, "refused", m["error"]))
                    self.change.notify_all()
        except (OSError, ValueError):
            pass
        with self.change:
            self.alive = False
            self.change.notify_all()

    def received(self, m):
        if "pdu" not in m:
            self.events.append((self.now, "link", m["event"]))
            return
        pdu = bytes.fromhex(m["pdu"])
        if pdu[0] == 0x1B:
            handle = struct.unpack("<H", pdu[1:3])[0]
            name = next((n for n, h in self.handle.items() if h == handle), f"handle {handle:#x}")
            self.events.append((self.now, name, pdu[3:].decode("latin1")))
        else:
            self.events.append((self.now, "answer", pdu))

    def send(self, message):
        data = json.dumps(message).encode()
        n = len(data)
        head = bytes([0x81, 0x80 | n]) if n < 126 else bytes([0x81, 0xFE]) + struct.pack(">H", n)
        try: self.socket.sendall(head + b"\0\0\0\0" + data)      # masked with zeros
        except OSError: raise Broken("the emulator has stopped")

    def ble(self, command): self.send({"t": "ble", "command": command})

    def wait(self, wanted, seconds, start):
        """Index of the first event from `start` on that is wanted, or None."""
        with self.change:
            end, i = self.now + seconds, start
            while True:
                while i < len(self.events):
                    if wanted(self.events[i]): return i
                    i += 1
                if not self.alive: raise Broken("the emulator has stopped")
                if self.now >= end: return None
                self.change.wait(5)

    def sleep(self, seconds): self.wait(lambda e: False, seconds, len(self.events))

    def request(self, pdu, seconds=5):
        start = len(self.events)
        self.ble("att " + pdu.hex())
        i = self.wait(lambda e: e[1] in ("answer", "link", "refused"), seconds, start)
        if i is None: return b""
        return self.events[i][2] if self.events[i][1] == "answer" else b""

    def connect(self):
        # our build restarts into Bluetooth first, and a restart forgets a waiting connect
        while b"[ble] t=" not in (self.folder / "log.txt").read_bytes():
            if self.now > 30: raise Broken("no advertising")
            self.sleep(0.2)
        self.ble("connect")
        if not self.request(b"\2" + struct.pack("<H", 517), 30): raise Broken("no connection")
        first = 1
        self.handle, self.can = {}, {}
        while True:                                              # characteristic declarations
            r = self.request(b"\x08" + struct.pack("<HH", first, 0xFFFF) + b"\x03\x28")
            if not r or r[0] != 9: break
            for i in range(2, len(r), r[1]):
                x = r[i:i + r[1]]
                first = struct.unpack("<H", x[:2])[0] + 1
                u = x[5:][::-1].hex()
                u = "-".join((u[:8], u[8:12], u[12:16], u[16:20], u[20:]))
                name = next((n for n, v in UUID.items() if v == u), None)
                if name: self.handle[name], self.can[name] = struct.unpack("<H", x[3:5])[0], x[2]
        for name in SUBSCRIBE:
            if self.can.get(name, 0) & 0x10:                     # the 2902 descriptor follows the value or is close
                r = self.request(b"\x04" + struct.pack("<HH", self.handle[name] + 1, self.handle[name] + 3))
                for i in range(2, len(r), 4):
                    if r[1] == 1 and r[i + 2:i + 4] == b"\x02\x29":
                        self.request(b"\x12" + r[i:i + 2] + b"\1\0")
                        break


# ------------------------------------------------------------------------------- running the cases
def text(value):
    return "".join(c if " " <= c <= "~" else f"\\x{ord(c):02x}" for c in value)


def payload(words):
    out = b""
    for quoted, name, digits in re.findall(r'"([^"]*)"|\$(\w+)|(\b[0-9a-f]{2}\b)', words):
        out += bytes.fromhex(digits) if digits else (POSITIONS[name] if name else quoted).encode()
    return out


def step(phone, line, later):
    """Carry out one line; None if as expected, else what was different."""
    word, _, rest = line.partition(" ")
    if word in ("see", "then", "not", "read"):
        name, _, pattern = rest.partition(" ~ ")
        found = re.fullmatch(r"(.*?)(?: in ([\d.]+))?", pattern)
        pattern, seconds = found[1], float(found[2] or 5)
        if name not in phone.handle: return f"no {name}"
        if word == "read":
            r = phone.request(b"\x0a" + struct.pack("<H", phone.handle[name]))
            if r[:1] != b"\x0b": return f"{name}: " + (f"error {r[4]:#04x}" if len(r) == 5 else "no answer")
            value = r[1:].decode("latin1")
            return None if re.search(pattern, value) else f"{name} is '{text(value)}'"
        start = {"see": phone.mark, "then": phone.cursor, "not": len(phone.events)}[word]
        i = phone.wait(lambda e: e[1] == name and re.search(pattern, e[2]), seconds, start)
        if word == "not": return None if i is None else f"{name} sent '{text(phone.events[i][2])}'"
        if i is not None:
            phone.cursor = i + 1
            return None
        seen = [text(e[2])[:40] for e in phone.events[start:] if e[1] == name][-4:]
        return f"no {name} {pattern} in {seconds:g} s" + (f", only {seen}" if seen else ", nothing at all")
    if word == "piece":
        phone.sleep(0.15)
        later.append((phone.now, *rest.split()))
        return None
    if word == "can":
        name, *wanted = rest.split()
        bits = {"read": 2, "command": 4, "write": 8, "notify": 0x10}
        missing = [w for w in wanted if not phone.can.get(name, 0) & bits[w]]
        return f"{name} cannot {', '.join(missing)}" if missing else None
    if word == "sleep":
        phone.sleep(float(rest))
        return None
    if word == "game":
        position, colour, side = rest.split()
        r = phone.request(b"\x0a" + struct.pack("<H", phone.handle["STATE"]))
        lines = [] if r.endswith((b"Playing", b"Waiting Side")) else ['write SELECT_MODE "2"', "sleep 0.5"]
        lines += [f'write GAME 00 ${position} ",{colour}"', "see STATE ~ ^Waiting Side$ in 90"]
        if side != "-": lines += [f'write GAME 0a "{side}"', "see STATE ~ Playing$ in 5"]
        for x in lines:
            wrong = step(phone, x, later)
            if wrong: return "game start: " + wrong
        return None
    # what follows are actions: later steps look from here on
    phone.mark = phone.cursor = len(phone.events)
    if word in ("write", "write!", "command"):
        name, _, words = rest.partition(" ")
        if name not in phone.handle: return f"no {name}"
        pdu = struct.pack("<H", phone.handle[name]) + payload(words)
        if word == "command":
            phone.ble("att " + (b"\x52" + pdu).hex())
            return None
        r = phone.request(b"\x12" + pdu)
        if word == "write!": return None if r[:1] == b"\1" else "the write was accepted"
        return None if r == b"\x13" else "write: " + (f"error {r[4]:#04x}" if len(r) == 5 else "no answer")
    if word == "hand":
        with open(phone.hands, "a") as f: f.write(rest + "\n")
        return None
    if word == "connect":
        phone.connect()
        return None if "GAME" in phone.handle else "no GAME characteristic"
    if word == "disconnect":
        phone.ble("disconnect")
        return None if phone.wait(lambda e: e[1] == "link", 5, phone.mark) is not None else "still connected"
    raise ValueError(f"unknown step: {line}")


def standing(timeline, when, square):
    """The piece on a square at a time, from the emulator's timeline."""
    pieces = [[p, (f - 4.5) * 50, (r - 4.5) * 50] for r, row in ((8, "rnbqkbnr"), (7, "p" * 8), (2, "P" * 8), (1, "RNBQKBNR")) for f, p in enumerate(row, 1)]
    for line in timeline:
        m = re.match(r"([\d.]+) (drop|hand lift|hand put) piece=(.) x=([-\d.]+)(?:>([-\d.]+))? y=([-\d.]+)(?:>([-\d.]+))?", line)
        if not m or float(m[1]) > when: continue
        x, y = float(m[4]), float(m[6])
        if m[2] == "hand put":
            pieces.append([m[3], x, y])
            continue
        p = min((p for p in pieces if p[0] == m[3]), key=lambda p: (p[1] - x) ** 2 + (p[2] - y) ** 2, default=None)
        if not p: continue
        if m[2] == "hand lift": pieces.remove(p)
        else: p[1], p[2] = float(m[5]), float(m[7])
    x, y = (ord(square[0]) - 96 - 4.5) * 50, (int(square[1]) - 4.5) * 50
    return next((p[0] for p in pieces if abs(p[1] - x) < 25 and abs(p[2] - y) < 25), "-")


def session(firmware, name, wanted):
    """{case: (problem or None, [notes], seconds)} for one emulator."""
    out, checks, phone, timeline = {}, [], None, []
    cases = CASES[name]
    last = max(i for i, c in enumerate(cases) if c[0] in wanted)
    try:
        phone = Phone(firmware)
        for case, _, steps in cases[:last + 1]:
            began, problem, notes = phone.now, None, []
            begin_event = len(phone.events)
            for line in filter(None, map(str.strip, steps.splitlines())):
                optional, line = line.startswith("?"), line.lstrip("?")
                later = []
                wrong = step(phone, line, later)
                checks += [(case, optional, *c) for c in later]
                if wrong and optional: notes.append(wrong)
                elif wrong:
                    problem = f"{line}: {wrong}"
                    break
            out[case] = [problem, notes, phone.now - began, phone.events[begin_event:]]
    except (Broken, OSError, subprocess.CalledProcessError) as e:
        for case, _, _ in cases[:last + 1]: out.setdefault(case, [f"stopped: {e}", [], 0, []])
    finally:
        if phone: timeline = phone.close()
    for case, optional, when, square, piece in checks:
        found = standing(timeline, when, square)
        if found == piece or case not in out: continue
        wrong = f"piece {square} {piece}: there is {'nothing' if found == '-' else found}"
        if optional: out[case][1].append(wrong)
        elif not out[case][0]: out[case][0] = wrong
    return {c: r for c, r in out.items() if c in wanted}


def transcript(events):
    for when, name, value in events:
        if name not in ("answer", "BATTERY"): print(f"      {when:7.2f}  {name:<12}{text(value)[:110]}")


def main():
    a = argparse.ArgumentParser(description="Bluetooth test cases on the emulated board", epilog="The step language is described at the top of this file.")
    a.add_argument("cases", nargs="*", metavar="CASE")
    a.add_argument("--firmware", default="stock", help="stock, or the folder of a PlatformIO build")
    a.add_argument("--compare", metavar="BUILD_DIR", help="run the original and this build")
    a.add_argument("--jobs", type=int, default=5, help="emulators at once (5)")
    a.add_argument("--list", action="store_true")
    a.add_argument("-v", "--verbose", action="store_true", help="show what was notified")
    a = a.parse_args()
    every = [c for s in CASES.values() for c in s]
    if a.list:
        for name, cases in CASES.items(): print(name, *(f"  {c[0]:<24}{c[1]}" for c in cases), sep="\n")
        return 0
    wanted = [c[0] for c in every if not a.cases or any(c[0].startswith(x) for x in a.cases) or any(c in CASES.get(x, ()) for x in a.cases)]
    if not wanted: sys.exit("no such case; --list shows them")
    firmwares = ["stock", a.compare] if a.compare else [a.firmware]
    began, failed, results = time.time(), 0, {f: {} for f in firmwares}
    pool = ThreadPoolExecutor(max(1, min(a.jobs, 5)))
    running = {}
    for name, cases in CASES.items():
        for f in firmwares if any(c[0] in wanted for c in cases) else ():
            job = pool.submit(session, f, name, wanted)
            running.update({(f, c[0]): job for c in cases})
    for case in wanted:
        r = [running[f, case].result()[case] for f in firmwares]      # printed as soon as a session is done
        for f, x in zip(firmwares, r): results[f][case] = x
        failed += any(x[0] for x in r)
        marks = ["FAIL" if x[0] else "note" if x[1] else "ok" for x in r]
        if a.compare:
            same = marks[0] == marks[1] and r[0][:2] == r[1][:2]
            print(f"{case:<24}original {marks[0]:<6}ours {marks[1]:<6}{'' if same else '<-- differs'}")
        else: print(f"{case:<24}{marks[0]:<6}{r[0][2]:6.1f} s  {r[0][0] or ''}".rstrip())
        for f, x in zip(("original", "ours") if a.compare else ("",), r):
            if a.compare and x[0]: print(f"    {f}: {x[0]}")
            for n in x[1]: print(f"    {f + ': ' if f else ''}note: {n}")
            if a.verbose: transcript(x[3])
        sys.stdout.flush()
    for i, f in enumerate(firmwares):
        bad = sum(bool(results[f][c][0]) for c in wanted)
        noted = sum(bool(results[f][c][1]) and not results[f][c][0] for c in wanted)
        print(f"{('original' if f == 'stock' else 'ours')}: {len(wanted) - bad} of {len(wanted)} passed, {noted} of them with notes")
    print(f"{time.time() - began:.0f} s", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
