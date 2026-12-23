#!/bin/sh
# SPDX-License-Identifier: MIT
# Boot our own firmware in esp32sim and publish its web server on this computer:
#   sim/esp32sim/run-openphantom.sh [port] [seconds]     -> http://127.0.0.1:8080/
# Needs a built esp32sim with ROMs (README.md) in $ESP32SIM, and `pio run` plus
# `pio run -t buildfs` in openphantom/. With the board model (README.md) set
# BOARD=phantom, or BOARD=phantom,fen=PLACEMENT,log=FILE for other pieces and a
# timeline. Without it no piece is ever seen and the drivers do not answer.
# SIM_ARGS adds emulator options.
set -e
root="$(cd "$(dirname "$0")/../.." && pwd)"
sim="${ESP32SIM:-$root/../esp32sim}"
b="${BUILD:-$root/openphantom/.pio/build/phantom}"
app0="${BOOT_APP0:-$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin}"
img="$(mktemp)"; trap 'rm -f "$img"' EXIT
python3 - "$img" "$b" "$app0" <<'PY'
import sys
img, b, app0 = sys.argv[1:]
flash = bytearray(b'\xff' * 0x400000)
for off, f in ((0x1000, b+'/bootloader.bin'), (0x8000, b+'/partitions.bin'), (0xE000, app0),
               (0x10000, b+'/firmware.bin'), (0x290000, b+'/spiffs.bin')):
    d = open(f, 'rb').read(); flash[off:off+len(d)] = d
open(img, 'wb').write(flash)
PY
"$sim/target/release/esp32sim" --chip esp32 --flash-image "$img" --boot rom \
    --rom "$(ls "$sim"/roms/esp32_rev*_rom.elf | head -1)" --console uart0 --realtime \
    --wifi-sta ssid=OpenPhantom-setup --hostfwd "tcp:127.0.0.1:${1:-8080}-192.168.4.1:80" \
    --max-seconds "${2:-300}" --board "${BOARD:-none}" $SIM_ARGS
