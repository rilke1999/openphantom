# The stock firmware in emulation: findings

The stock 3.x firmware (our backup of 2026-12-23) runs in esp32sim from power on
through homing, centring the pieces and games over Bluetooth.

## Why it crashed at first

It stopped 0.7 s after the start with a write to address 0x19C. The cause had
nothing to do with motors or sensors: the **Bluetooth controller** was starting,
and esp32sim does not model that hardware. The register at 0x3FF7120C, accessed
just before, belongs to it.

esp32sim has a virtual controller instead (`--ble`), which replaces the
controller's functions by name. The stock image has no names, so
`stock_symbols.py` supplies the few that are needed.

## What it then needed

| Step | Without it |
|---|---|
| TMC2209 drivers on UART 26/27 | currents read as 939 mA, 256 microsteps, nothing stalls |
| Carriage with end stops, StallGuard | homing never ends |
| Magnets that trigger the square sensors | the homing check does not happen, it falls back to counting steps |
| 1.68 V on GPIO 36 at the start | wrong board version, other pins ([HARDWARE-FINDINGS.md](../../docs/HARDWARE-FINDINGS.md)) |
| Battery voltage on GPIO 36 from 0.22 s | battery reads 0 |

The magnets run through the PWM unit, at full strength.

Results: [docs/MOTION-COMPARISON.md](../../docs/MOTION-COMPARISON.md).
