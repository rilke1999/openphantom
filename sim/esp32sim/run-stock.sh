#!/bin/sh
# SPDX-License-Identifier: MIT
# Run the stock firmware from your own backup on the emulated board:
#   sim/esp32sim/run-stock.sh OUT [seconds] [ble_script.py options]
# writes OUT.log (console), OUT.tl (timeline) and prints the readable timeline.
#   sim/esp32sim/run-stock.sh /tmp/knight 29 b1-c3
#   sim/esp32sim/run-stock.sh /tmp/slow 22 --speed 1
# Needs esp32sim with phantom-board.patch in $ESP32SIM (README.md) and the
# backup, which stays on your computer. It works on a copy.
set -e
here="$(cd "$(dirname "$0")" && pwd)"; root="$(cd "$here/../.." && pwd)"
sim="${ESP32SIM:-$root/../esp32sim}"
out="${1:?usage: run-stock.sh OUT [seconds] [options]}"; seconds="${2:-22}"
[ $# -lt 2 ] || shift; shift
backup="${BACKUP:-$(ls "$root"/firmware/stock-backup/*4MB*.bin | head -1)}"
fen=; prev=; for a in "$@"; do [ "$prev" != --fen ] || fen=",fen=$a"; prev="$a"; done
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
cp "$backup" "$tmp/flash.bin"
python3 "$here/stock_symbols.py" "$tmp/names.elf"
python3 "$here/ble_script.py" "$@" > "$tmp/script.txt"
"$sim/target/release/esp32sim" --chip esp32 --flash-image "$tmp/flash.bin" --boot rom \
    --rom "$(ls "$sim"/roms/esp32_rev*_rom.elf | head -1)" --elf "$tmp/names.elf" --ble \
    --board "phantom$fen,log=$out.tl" --script "$tmp/script.txt" --no-dump --max-seconds "$seconds" > "$out.log" 2>&1
python3 "$here/timeline.py" "$out.tl"
