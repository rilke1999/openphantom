#!/usr/bin/env bash
# Slice the bootloader, partition table and app out of the full 4 MB stock flash
# backup into the three images esp32sim wants (--bootloader / --ptable / --app).
#
# Offsets are the stock Phantom dual-OTA layout (see firmware/stock-backup and
# openphantom/partitions.csv):
#     bootloader  0x001000  (region up to the partition table)
#     ptable      0x008000  (4 KiB)
#     app (ota_0) 0x010000  (1280 KiB)
#
# Output goes to sim/esp32sim/stock/, which is gitignored: these are the vendor's
# binaries, sliced for local emulation only — never committed or redistributed.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
backup="$(ls "$repo"/firmware/stock-backup/*.bin 2>/dev/null | head -1 || true)"

if [[ -z "$backup" ]]; then
  echo "No stock backup found in firmware/stock-backup/. Nothing to extract." >&2
  exit 1
fi

out="$here/stock"
mkdir -p "$out"

# bs=4096: 0x1000=block 1, 0x8000=block 8, 0x10000=block 16.
dd if="$backup" of="$out/bootloader.bin" bs=4096 skip=1  count=7   status=none
dd if="$backup" of="$out/ptable.bin"     bs=4096 skip=8  count=1   status=none
dd if="$backup" of="$out/app.bin"        bs=4096 skip=16 count=320 status=none

echo "Extracted from: $backup"
for f in bootloader ptable app; do
  printf '  %-11s %8d bytes  (first byte 0x%02x)\n' \
    "$f.bin" "$(wc -c < "$out/$f.bin")" \
    "$(od -An -tx1 -N1 "$out/$f.bin" | tr -d ' ')"
done
echo "Written to: $out/ (gitignored)"
echo "bootloader/app should start with 0xe9 (ESP image magic)."
