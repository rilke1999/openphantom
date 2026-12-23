# USB-C serial capture — live hardware notes

Captured from the owner's board over USB-C, 2026-12-23. Read-only console at 115200 8N1.

## Connection
- Bridge chip: **CH340** — USB `idVendor 0x1A86` (QinHeng/WCH), `idProduct 0x7523`, macOS driver `AppleUSBCHCOM`.
- Device node (macOS): `/dev/cu.usbserial-110`.
- Board runs on **USB power alone** (logic/ESP32 + sensors). Motors need the barrel-jack rail, so homing goes through the motions without real movement when only USB is attached.

## Reading the console
```bash
# list the port
ls /dev/cu.usbserial-*
# simple view (Ctrl-A K to quit screen)
screen /dev/cu.usbserial-110 115200
```
A reset (to see the boot + calibration banner) is a CH340 RTS→EN pulse with DTR (GPIO0) left inactive, i.e. assert RTS ~120 ms then release. `esptool.py --before default_reset` does the same before flashing.

## What the live log confirmed
- **Boot:** classic ESP32, `POWERON_RESET`, `mode:DIO`. `LogManager: logging disabled` (the debug-log subsystem is present, off by default).
- **Battery:** `RAW VBAT` read against `Max Battery: 3200` (12-bit ADC; `maxBattery≈3200` = full) — matches the stock 3.x firmware findings exactly. `wallConnected: 1` on USB.
- **Kinematics = CoreXY**: motors commanded `+1000 / −1000` (one axis) vs `+1000 / +1000` (other axis).
- **Live TMC2209 drive config** (printed per phase): homing `Micro 8 / 428 mA / StealthChop / Intpol`; tolerance phase `Micro 32 / 673 mA / SpreadCycle`; init `Micro 64 / 520 mA`; `TOFF 5`. Real run currents ~430–670 mA.
- **Homing** is multi-stage: coarse StallGuard (`Stall counter`), `HOMING WITH TOLERANCE` (`toleranciaM: 384`), `HOMING WITH SENSOR`, `HOMING FINISHED`.
- **Auto-setup/centering** runs `SNAPPING PIECES` and prints the 10×10 matrix with the outer ring empty and the start position populated (black rows 1–2, white rows 7–8).
- **IR subsystem** present but `previously marked as non-functional, skipping IR capture` on this unit — treat colour detection as optional.

## Not yet captured
- An explicit firmware version number was not printed in the boot banner (defaults log as "0.3.3 behaviour"). Get it over BLE with `tools/phantom_probe.py`, or from a later status line.
- esptool auto-reset into **download** mode (DTR→GPIO0 timing) not yet tested — needed to confirm USB-C flashing vs console-only.
