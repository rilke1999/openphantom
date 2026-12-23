# SPDX-License-Identifier: MIT
# /// script
# requires-python = ">=3.10"
# dependencies = ["bleak>=0.22", "chess"]
# ///
"""You play White on a Phantom chessboard, this program answers. Ctrl-C ends the game. THE MOTORS MOVE PIECES."""
import asyncio
import chess
from bleak import BleakClient, BleakScanner

SERVICE = "fd31a840-22e7-11eb-adc1-0242ac120002"
GAME = "cc68a66e-3bfa-4614-a77f-f46954a4c103"
STATE = "acb6543c-92ca-11ee-b9d1-0242ac120002"
SELECT_MODE = "c08d3691-e60f-4467-b2d0-4a4b7c72777e"


def matrix(board):
    rows = ["".join("." * int(c) if c.isdigit() else c for c in r) for r in board.board_fen().split("/")]
    return "." * 10 + "".join("." + "".join(r[f] for r in rows) + "." for f in range(8)) + "." * 10


def move_text(board, m):
    sign = "x" if board.is_capture(m) else "-"
    last = chess.piece_symbol(m.promotion).upper() if m.promotion else "E"
    return f"M {chess.square_name(m.from_square)}{sign}{chess.square_name(m.to_square)} {last}"


async def main():
    device = await BleakScanner.find_device_by_filter(lambda d, a: SERVICE in a.service_uuids, timeout=20)
    if not device:
        raise SystemExit("No Phantom found. Is it on, and the Phantom app closed?")
    async with BleakClient(device) as board:
        states, moves = asyncio.Queue(), asyncio.Queue()

        def on_game(_, data):
            if data[0] == 0x03:                                    # the person has moved: "M 1 e2-e4"
                moves.put_nowait(data[1:].decode())

        async def send(opcode, text=""):
            await board.write_gatt_char(GAME, bytes([opcode]) + text.encode(), response=True)

        async def wait_for(state):
            while (await states.get()) != state:
                pass

        await board.start_notify(STATE, lambda _, data: states.put_nowait(data.decode()))
        await board.start_notify(GAME, on_game)
        game = chess.Board()
        await board.write_gatt_char(SELECT_MODE, b"2", response=True)
        await send(0x00, matrix(game) + ",W")                      # the person has White
        await wait_for("Waiting Side")
        await send(0x0A, "1")                                      # and begins
        print("Your move, on the board")
        try:
            while not game.is_game_over():
                text = (await moves.get())[4:]
                m = chess.Move.from_uci(text[:2] + text[3:5])
                if game.piece_type_at(m.from_square) == chess.PAWN and text[4] == "8":
                    m.promotion = chess.QUEEN
                if m not in game.legal_moves:
                    print(text, "is not allowed")
                    await send(0x03, "2")                          # the magnet takes it back
                    continue
                await send(0x03, "Q" if m.promotion else "1")
                print("You:", game.san(m))
                game.push(m)
                if game.is_game_over():
                    break
                answer = next(iter(game.legal_moves))              # put your engine here
                print("Board:", game.san(answer))
                while not states.empty():
                    states.get_nowait()
                await send(0x02, move_text(game, answer))
                game.push(answer)
                await wait_for("Board Playing")
            print("Result:", game.result())
        finally:
            await send(0x01)                                       # the pieces go back


if __name__ == "__main__":
    asyncio.run(main())
