# esp32sim boot of the stock 0.3.4 firmware — findings

First attempt booting the **actual stock firmware** in esp32sim, classic ESP32
(Xtensa LX6), straight from the 4 MB flash backup:

```sh
esp32sim --chip esp32 --flash-image <stock 4MB backup> --boot rom \
    --rom roms/esp32_rev0_rom.elf --console both --buslog stock-bus.txt \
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

Then it repeats (~8 boots in 6 emulated seconds). `[emu] last bus fault: write
0x0000019c`, and the crash dump shows `exccause=4` (StoreProhibited) with
`excvaddr=0x0000019c` on core 0 — a write through a near-null pointer. The
backtrace is identical every cycle, so it's deterministic.

### What this tells us

- **esp32sim runs our chip + binary and produces real console + GPIO traces.** The
  approach works: we get stock's actual output, not a model of it.
- **Two findings already corroborate the reverse-engineering:** `Max Battery:
  3200` (our `BATTERY_FULL_RAW`) and the NVS key `lastBatterySim`. The GPIO buslog
  captured 304 edges of the **sensor-matrix mux scan** (pins g2/g15/g16 — our
  `MUX16_SEL`), so the firmware is scanning the hall grid before it dies.
- **The first blocker is NOT the missing TMC2209.** The panic happens right after
  battery init, before any driver/homing log. It is almost certainly an
  **unmodeled peripheral** on esp32sim's "early" classic-ESP32 path: the firmware
  reads something the emulator returns 0 for, then writes through the resulting
  bad pointer (offset ~0x19c of a null object).

## Pinpointed: an unmodeled peripheral at `0x3FF7120C`

Re-running with `--log-periph` isolated the exact trigger. The last thing before
the panic is a read + write of a peripheral register esp32sim does not model:

```
RAW VBAT: 0
cambios: 0 vsAnalog: 0 wallConnected: 0          <- analog / charger detection
...
Max Battery: 3200
Initial Battery: 0
[periph] R ?+0x20c (0x3ff7120c)  pc=0x401184db   <- esp32sim returns 0 (unmodeled)
[periph] W ?+0x20c (0x3ff7120c) = 0x0 pc=0x401184e3
PC : 0x40118597  ... A10: 0x00000000 ...         <- StoreProhibited, excvaddr 0x19c
```

`0x3FF7120C` sits in the ESP32 peripheral window (0x3FF40000–0x3FF7FFFF) but is
**not in esp32sim's classic-ESP32 register map** (confirmed by grepping the
`esp32`/`esp-soc` crates — no match for `0x3ff71`). esp32sim returns `0` for the
read; a few instructions later the firmware stores through a null base
(`A10 = 0`) at offset `0x19c` → `StoreProhibited`. The preceding `vsAnalog` /
`wallConnected` log lines suggest this is part of the **charger / analog
front-end** init.

So the Level-2 blocker is a single missing peripheral page, ahead of the TMC
drivers. Two ways forward, cheapest first:

- **Stub it:** add `0x3FF71000` to esp32sim's peripheral map returning a benign
  value (a tiny upstreamable patch). Re-boot and see how much further init runs.
- **Identify it first:** map `0x3FF71000` via the ESP32 TRM and the stock app
  (radare2 on `firmware/0.3.4.bin`, around `pc=0x401184db`) so the stub returns a
  *plausible* value rather than one that just moves the crash.

## Next steps (in order)

1. **Stub / model the `0x3FF71000` peripheral** in esp32sim so early init gets
   past the StoreProhibited, then re-boot and capture how far it reaches.
2. **Then** the TMC2209 UART model ([TMC2209-MODEL.md](TMC2209-MODEL.md)) to get
   past driver probing and into homing/calibration — the point of this exercise.
3. Capture stock's motor bus (`--buslog`/`--vcd`), run OpenPhantom the same way,
   and diff.

## Reproduce

Build esp32sim and fetch ROMs (see [README.md](README.md)), run
`sim/esp32sim/extract-stock-images.sh` (or use `--flash-image` with the backup
directly, as above). Logs here were captured to the scratchpad, not committed.
