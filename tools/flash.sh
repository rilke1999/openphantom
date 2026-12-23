#!/bin/sh
# SPDX-License-Identifier: MIT
# Write our firmware into app slot 0 and start it from there. The app in slot 1
# (the stock one on a fresh board) and the settings are left alone.
#
#   tools/flash.sh [BUILD_DIR]      default openphantom/.pio/build/phantom
#   WITH_WEB=1 tools/flash.sh       also write the web page (pio run -t buildfs)
#
# Make a full backup of the board first, see docs/BRINGUP-AND-TESTING.md.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
b=${1:-$root/openphantom/.pio/build/phantom}
port=${PORT:-$(ls /dev/cu.usbserial* /dev/ttyUSB* 2>/dev/null | head -1)}
et=$HOME/.platformio/packages/tool-esptoolpy
py=${PYTHON:-python3}
[ -s "$b/firmware.bin" ] || { echo "no $b/firmware.bin, run pio run"; exit 1; }
set -- 0x10000 "$b/firmware.bin"
[ -z "$WITH_WEB" ] || set -- "$@" 0x290000 "$b/spiffs.bin"
ota=$(mktemp); trap 'rm -f "$ota"' EXIT
python3 - "$ota" <<'PY'
import struct, sys, zlib     # boot record: sequence 3 selects slot 0
s = struct.pack("<I", 3)
open(sys.argv[1], "wb").write((s + b"\xff" * 24 + struct.pack("<I", zlib.crc32(s, 0xffffffff))).ljust(0x2000, b"\xff"))
PY
PYTHONPATH="$et/_contrib" "$py" "$et/esptool.py" --chip esp32 --port "$port" --baud 460800 write_flash \
    --flash_mode keep --flash_freq keep --flash_size keep "$@" 0xE000 "$ota" | grep -E 'Wrote|verified|rror'
