#!/bin/sh
# SPDX-License-Identifier: MIT
# Write our firmware into program slot 0 with our partition table and start it from
# there. The settings are left alone. The stock program in slot 1 can no longer be
# started afterwards: only a full backup brings the stock firmware back.
#
#   tools/flash.sh [BUILD_DIR]      default openphantom/.pio/build/phantom
#
# Make a full backup of the board first, see docs/BRINGUP-AND-TESTING.md.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
b=${1:-$root/openphantom/.pio/build/phantom}
port=${PORT:-$(ls /dev/cu.usbserial* /dev/ttyUSB* 2>/dev/null | head -1)}
et=$HOME/.platformio/packages/tool-esptoolpy
py=${PYTHON:-python3}
for f in firmware partitions; do [ -s "$b/$f.bin" ] || { echo "no $b/$f.bin, run pio run"; exit 1; }; done
set -- 0x8000 "$b/partitions.bin" 0x10000 "$b/firmware.bin"
ota=$(mktemp); trap 'rm -f "$ota"' EXIT
python3 - "$ota" <<'PY'
import struct, sys, zlib     # boot record: sequence 3 selects slot 0
s = struct.pack("<I", 3)
open(sys.argv[1], "wb").write((s + b"\xff" * 24 + struct.pack("<I", zlib.crc32(s, 0xffffffff))).ljust(0x2000, b"\xff"))
PY
PYTHONPATH="$et/_contrib" "$py" "$et/esptool.py" --chip esp32 --port "$port" --baud 460800 write_flash \
    --flash_mode keep --flash_freq keep --flash_size keep "$@" 0xE000 "$ota" | grep -E 'Wrote|verified|rror'
