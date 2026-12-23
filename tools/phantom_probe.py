# /// script
# requires-python = ">=3.10"
# dependencies = ["bleak>=0.22"]
# ///
"""Read-only probe for a Phantom chessboard.

Finds the board over Bluetooth LE, lists its services and reads the
characteristics known to be harmless. It never writes a characteristic value,
so it cannot move pieces, change settings or start an update.

    uv run phantom_probe.py               # identify the board, save a report
    uv run phantom_probe.py --listen 60   # also log events for 60 seconds

--listen subscribes to notifications, which is a normal BLE client action and
does not command the board. Move a piece by hand to see what it reports.

Run it from Terminal.app and close the Phantom app first: the board stops
advertising while another client is connected.
"""

from __future__ import annotations

import argparse
import asyncio
import json
import sys
from datetime import datetime
from pathlib import Path

SERVICE = "fd31a840-22e7-11eb-adc1-0242ac120002"
GAME = "cc68a66e-3bfa-4614-a77f-f46954a4c103"
OTA = "93601602-bbc2-4e53-95bd-a3ba326bc04b"
VERSION = "392d9e66-937a-11ee-b9d1-0242ac120002"

NAMES = {
    VERSION: "version",
    "c08d3691-e60f-4467-b2d0-4a4b7c72777e": "select_mode",
    "acb6543c-92ca-11ee-b9d1-0242ac120002": "state",
    GAME: "game (0.3.x)",
    "7eeaef37-1078-4462-9fcc-1a2a1152da45": "sculpture (0.3.x)",
    "b5a650ea-92ca-11ee-b9d1-0242ac120004": "slide_delay (0.3.2+)",
    "acb646cc-92ca-11ee-b9d1-0242ac120002": "mechanism_speed",
    "acb64a32-92ca-11ee-b9d1-0242ac120002": "sound_level",
    "7b204548-40c4-11eb-adc1-0242ac120002": "battery",
    "1b034927-77e8-433e-ac4c-27302e5e853f": "matrix",
    "1b034928-77e8-433e-ac4c-27302e5e853f": "diagnostic_error",
    "7b204d4a-30c3-11eb-adc1-0242ac120002": "error_msg (0.1.x)",
    "06034924-77e8-433e-ac4c-27302e5e853f": "status_board (0.1.x)",
    "c60c786b-bf3f-49d8-bd9e-c268e0519a7b": "receive_movement (0.1.x)",
    "9cc3b57e-eee5-4d3e-8c1d-3fbd636d6780": "check_move (0.1.x)",
    "d7f0b4ea-9b52-11ee-b9d1-0242ac120002": "play_info (0.1.x)",
    "e00b41ea-e840-4793-90d9-6c682cac695d": "matrix_init_game (0.1.x)",
    "89185e7a-78ef-4bb0-b48f-c0f53f21fc1b": "takeback (0.1.x)",
    "3e42feb6-7c91-4e17-a1ed-31b51840613f": "voice (0.1.x)",
    "59933695-1cf2-4df8-bd2f-529d6d444250": "make_sound",
    "5e316147-4550-4cf3-8e2b-edc098312a43": "jump_to_center",
    "acb64fb4-92ca-11ee-b9d1-0242ac120002": "sculpture_to_home",
    "b5a650ea-92ca-11ee-b9d1-0242ac120002": "board_rotation",
    "acb650ea-92ca-11ee-b9d1-0242ac120002": "offset_pieces",
    "c43f07d7-a64a-4776-a35f-6190a53c1c86": "calib_type",
    "b583ff00-b77a-42f5-a53f-a9bf4c291d80": "factory_reset",
    "cc4cbbe0-9b5a-11ee-b9d1-0242ac120002": "pause",
    "d9a6b488-1d61-423f-8713-f3b0eedc9904": "single_move",
    "acb6532e-92ca-11ee-b9d1-0242ac120002": "current_index",
    "aa4cbbe0-9b5a-11ee-b9d1-0242ac120002": "sculpture_repeat",
    "bb4cbbe0-9b5a-11ee-b9d1-0242ac120002": "time_to_move",
    "dd4cbbe0-9b5a-11ee-b9d1-0242ac120002": "automatic_playback",
    "4f1c9720-939a-11ee-b9d1-0242ac120002": "playlist",
    "a00125d2-cf9e-494a-b834-6dad6360729c": "playlist_db",
    "ea41f202-d149-4a1d-80a7-09b4a613be7f": "playlist_sync",
    "855fce26-94df-4b3f-b5a8-735a85d220fe": "playlist_del",
    OTA: "ota",
}
# Never touched, not even by a read.
SKIP_READ = {OTA, "b583ff00-b77a-42f5-a53f-a9bf4c291d80"}


def show(data: bytes) -> str:
    """Printable text, with a leading opcode byte shown as <0xNN>."""
    head, body = "", bytes(data)
    if body and body[0] < 0x20:
        head, body = f"<0x{body[0]:02x}>", body[1:]
    try:
        text = body.decode("ascii")
    except UnicodeDecodeError:
        return "hex:" + bytes(data).hex(" ")
    return head + text if text.isprintable() else "hex:" + bytes(data).hex(" ")


def generation(uuids: set[str]) -> str:
    if GAME in uuids:
        return "0.3.x protocol (GAME characteristic present): use docs/API.md part A"
    if "c60c786b-bf3f-49d8-bd9e-c268e0519a7b" in uuids:
        return "0.1.x protocol (RECEIVE_MOVEMENT present): use docs/API.md part B"
    return "unknown layout: neither known game interface was found"


async def probe(client, listen: float = 0, log=print) -> dict:
    """Read a connected client. Kept separate from scanning so it can be tested."""
    report: dict = {"mtu": getattr(client, "mtu_size", None), "characteristics": []}
    uuids: set[str] = set()
    notifiable = []
    for service in client.services:
        for ch in service.characteristics:
            uuid = ch.uuid.lower()
            uuids.add(uuid)
            entry = {
                "service": service.uuid.lower(),
                "uuid": uuid,
                "name": NAMES.get(uuid, "UNKNOWN"),
                "properties": list(ch.properties),
            }
            if "read" in ch.properties and uuid not in SKIP_READ:
                try:
                    entry["value"] = show(await client.read_gatt_char(ch))
                except Exception as err:  # keep going: one refusal is itself a finding
                    entry["read_error"] = f"{type(err).__name__}: {err}"
            if uuid not in SKIP_READ and {"notify", "indicate"} & set(ch.properties):
                notifiable.append((ch, entry["name"]))
            report["characteristics"].append(entry)
            result = entry.get("value", entry.get("read_error", "(not read)"))
            log(f"{entry['name']:26} {uuid}  {','.join(ch.properties):28} {result}")
            if uuid == VERSION:
                report["firmware"] = entry.get("value")
    report["protocol"] = generation(uuids)

    if listen:
        report["events"] = []
        subscribed = []
        for ch, name in notifiable:
            def on_event(_sender, data, name=name):
                line = {"t": datetime.now().isoformat(timespec="milliseconds"),
                        "from": name, "hex": bytes(data).hex(), "text": show(data)}
                report["events"].append(line)
                log(f"{line['t'][11:]}  {name:22} {line['text']}")
            try:
                await client.start_notify(ch, on_event)
                subscribed.append(ch)
            except Exception as err:
                log(f"cannot subscribe to {name}: {err}")
        log(f"Listening for {listen:g} s. Move a piece by hand now.")
        await asyncio.sleep(listen)
        for ch in subscribed:
            try:
                await client.stop_notify(ch)
            except Exception:
                pass
    return report


async def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--listen", type=float, default=0, metavar="SECONDS")
    ap.add_argument("--scan", type=float, default=12, metavar="SECONDS")
    args = ap.parse_args()
    from bleak import BleakClient, BleakScanner

    print(f"Scanning up to {args.scan:g} s ...")
    device = await BleakScanner.find_device_by_filter(
        lambda d, a: SERVICE in [u.lower() for u in a.service_uuids]
        or (a.local_name or d.name or "").lower().startswith("phantom"),
        timeout=args.scan,
    )
    if device is None:
        print("No Phantom found. Is it on, nearby, and is the Phantom app closed?")
        return 1
    print(f"Found {device.name} ({device.address}), connecting ...")
    async with BleakClient(device) as client:
        report = await probe(client, args.listen)
    report["name"] = device.name
    out = Path(f"phantom-report-{datetime.now():%Y%m%d-%H%M%S}.json")
    out.write_text(json.dumps(report, indent=2))
    print(f"\nFirmware: {report.get('firmware', 'not reported')}\n{report['protocol']}\nSaved {out.resolve()}")
    return 0


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
