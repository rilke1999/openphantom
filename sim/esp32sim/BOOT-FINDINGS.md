# esp32sim boot of the stock 0.3.4 firmware — findings

First attempt booting the **actual stock firmware** in esp32sim, classic ESP32
(Xtensa LX6), straight from the 4 MB flash backup:

```sh
esp32sim --chip esp32 --flash-image <stock 4MB backup> --boot rom \
    --rom roms/esp32_rev300_rom.elf --console both --buslog stock-bus.txt \
    --max-seconds 6
```

## Result: boots, runs real init, then panics and reboot-loops

The emulator ran the real mask ROM → 2nd-stage bootloader → the stock app, and we
got genuine console output. Abridged, one cycle:

```
rst:0x1 (POWERON_RESET),boot:0x13 (SPI_FAST_FLASH_BOOT)
...
entry 0x400805e4
LogManager: logging disabled
RAW VBAT: 0
cambios: 0 vsAnalog: 0 wallConnected: 0
[E][Preferences.cpp:503] getBytesLength(): nvs_get_blob len fail: lastBatterySim NOT_FOUND
Max Battery: 3200
Initial Battery: 0
Guru Meditation Error: Core  0 panic'ed (StoreProhibited). Exception was unhandled.
Backtrace: 0x40118594:... 0x401186ac:... 0x40118cec:...
Rebooting...
```

Then it repeats (~8 boots in 6 emulated seconds). The panic dump reads
`EXCCAUSE 0x1d` (29, StoreProhibited), `EXCVADDR 0x0000019c`, `PC 0x40118597`: a
store to a near-null address. The backtrace PCs are the same every cycle.

### What this shows

- **esp32sim runs this chip and binary** through ROM, bootloader and into the app,
  with real console output and GPIO traces.
- `Max Battery: 3200` and the NVS key `lastBatterySim` match what we recovered from
  the stock firmware.
- **The panic comes before any driver or homing log line**, so a missing TMC2209
  is not the first thing to solve.

### What this does not show

- **No hall-matrix scan was captured.** Most edges are on g2/g15/g16, which are
  shared between `MUX16_SEL`/`MUX8_SEL` and `BATTERY_SEL`. The pins used only by
  the matrix (g12/g13/g14) changed once per boot, i.e. pin setup. The activity is
  consistent with the battery read.

## Lead: an unmodeled register at `0x3FF7120C`

With `--log-periph`, the last logged access before the panic is:

```
[periph] R ?+0x20c (0x3ff7120c)  pc=0x401184db
[periph] W ?+0x20c (0x3ff7120c) = 0x0 pc=0x401184e3
PC : 0x40118597   EXCVADDR: 0x0000019c
```

esp32sim has no name for this page. The access is close to the faulting PC, which
makes it a good lead, but **cause is not established**: the null pointer may come
from somewhere else, such as a failed allocation or an earlier init step.

## Next steps (in order)

1. **Find where the null pointer comes from.** Disassemble the stock app around
   `0x401184db`-`0x40118597` and its callers `0x401186ac` / `0x40118cec`, and
   identify the `0x3FF71000` page. Only then decide what to model.
2. **Then** the TMC2209 UART model ([TMC2209-MODEL.md](TMC2209-MODEL.md)) to get
   past driver probing and into homing/calibration — the point of this exercise.
3. Capture stock's motor bus (`--buslog`/`--vcd`), run OpenPhantom the same way,
   and diff.

## Reproduce

Build esp32sim and fetch ROMs (see [README.md](README.md)), run
`sim/esp32sim/extract-stock-images.sh` (or use `--flash-image` with the backup
directly, as above). Logs here were captured to the scratchpad, not committed.
