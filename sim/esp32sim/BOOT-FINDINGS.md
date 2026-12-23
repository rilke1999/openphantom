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

## Next steps (in order)

1. **Decode the panic site.** Map the crash PC / backtrace
   (`0x40118594`, `0x401186ac`, `0x40118cec`, `epc 0x4010b435`) to the stock app
   using our radare2 setup on `firmware/0.3.4.bin`, to see which init step and
   which peripheral access leads to the 0x19c write.
2. **Model/patch that peripheral** (or feed it via `--inject` / a device model) so
   init proceeds. Candidates to check first: BLE/NimBLE init, WiFi, or a
   driver-manager object that failed to construct.
3. **Then** the TMC2209 UART model ([TMC2209-MODEL.md](TMC2209-MODEL.md)) to get
   past driver probing and into homing/calibration — the point of this exercise.
4. Capture stock's motor bus (`--buslog`/`--vcd`), run OpenPhantom the same way,
   and diff.

## Reproduce

Build esp32sim and fetch ROMs (see [README.md](README.md)), run
`sim/esp32sim/extract-stock-images.sh` (or use `--flash-image` with the backup
directly, as above). Logs here were captured to the scratchpad, not committed.
