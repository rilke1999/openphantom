# SPDX-License-Identifier: MIT
# /// script
# requires-python = ">=3.10"
# dependencies = ["chess"]
# ///
"""Runs examples/bluetooth_game.py unchanged against the emulated board.

    uv run sim/esp32sim/try_example.py [stock|BUILD_DIR]

The library bleak is replaced by the emulator's radio (ble_cases.py), and a hand makes the person's moves: one that is
not allowed, then three good ones. Then the program is ended as with Ctrl-C.
"""
import asyncio, sys, types
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parents[1] / "examples")]
import ble_cases

ble_cases.SUBSCRIBE = ()
phone = ble_cases.Phone(sys.argv[1] if len(sys.argv) > 1 else "stock")
UUID = {u: n for n, u in ble_cases.UUID.items()}
written, heard = [], []


class Scanner:
    @staticmethod
    async def find_device_by_filter(fits, timeout=10):
        advert = types.SimpleNamespace(service_uuids=["fd31a840-22e7-11eb-adc1-0242ac120002"])
        return "board" if fits(None, advert) else None


class Client:
    def __init__(self, device): self.listeners = {}
    async def __aenter__(self):
        await asyncio.to_thread(phone.connect)
        self.task = asyncio.create_task(self.pump())
        return self
    async def __aexit__(self, *_): self.task.cancel()
    async def pump(self):
        i = 0
        while True:
            await asyncio.sleep(0.01)
            while i < len(phone.events):
                _, name, value = phone.events[i]; i += 1
                if name in self.listeners: heard.append((name, value)); self.listeners[name](None, bytearray(value.encode("latin1")))
    async def start_notify(self, uuid, fn):
        name = UUID[uuid]
        self.listeners[name] = fn
        r = await asyncio.to_thread(phone.request, b"\x12" + (phone.handle[name] + 1).to_bytes(2, "little") + b"\1\0")
        assert r == b"\x13", f"subscribing to {name}: {r}"
    async def write_gatt_char(self, uuid, data, response=False):
        written.append((UUID[uuid], bytes(data)))
        r = await asyncio.to_thread(phone.request, b"\x12" + phone.handle[UUID[uuid]].to_bytes(2, "little") + bytes(data))
        assert r == b"\x13", f"writing {data}: {r}"


sys.modules["bleak"] = types.SimpleNamespace(BleakClient=Client, BleakScanner=Scanner)
import bluetooth_game


def hand(text):
    with open(phone.hands, "a") as f: f.write(text + "\n")


async def person(program):
    async def turn():
        n = len(heard)
        while ("STATE", "Board Playing") not in heard[n:]:
            if program.done(): program.result()
            await asyncio.sleep(0.05)
    await turn(); await asyncio.to_thread(phone.sleep, 1)
    for move in "e2e5", "e2e4", "d2d4", "g1f3":
        hand(move); await turn(); await asyncio.to_thread(phone.sleep, 1.5)
    program.cancel()
    try: await program
    except asyncio.CancelledError: pass
    await asyncio.to_thread(phone.wait, lambda e: e[1:] == ("STATE", "HOME"), 60, len(phone.events))


async def main():
    program = asyncio.create_task(bluetooth_game.main())
    await asyncio.wait_for(person(program), 240)

try: asyncio.run(main())
finally: phone.close()
verdicts = [d[1:].decode() for n, d in written if n == "GAME" and d[:1] == b"\3"]
answers = [d[1:].decode() for n, d in written if n == "GAME" and d[:1] == b"\2"]
carried = [v for n, v in heard if n == "STATE" and "-" in v]
ok = verdicts == ["2", "1", "1", "1"] and len(answers) == 3 and written[-1] == ("GAME", b"\1") and any(v.startswith("P e5-e2") for v in carried)
print("verdicts", verdicts, "answers", answers, "carried", len(carried))
print("ok" if ok else "FAILED")
sys.exit(not ok)
