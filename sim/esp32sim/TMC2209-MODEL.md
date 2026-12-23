# TMC2209 UART peripheral model for esp32sim (design)

A device model that makes esp32sim answer the TMC2209 driver's UART traffic, so
the stock firmware (and OpenPhantom) get past driver probing and run their real
homing/calibration logic in the emulator. Intended to be **upstreamed to
esp32sim** (MIT, accepts peripherals) as `esp-periph/src/tmc2209.rs`, attached to
a UART instance.

> **Verified against the TMC2209 datasheet rev 1.09 (2023-FEB-16).** The datagram
> structure, the CRC8-ATM routine, and every register address below were checked
> against §4 (UART Single Wire Interface) and §5 (Register Map). Key confirmations:
> sync byte `0x05`; read reply uses master address `0xFF`; `IFCNT` (0x02)
> increments only on accepted *writes*; `IOIN` (0x06) reports **VERSION = 0x21** in
> bits [31:24]; a stall is `SG_RESULT ≤ 2·SGTHRS`.

## Why it's needed

TMCStepper's `begin()` / `test_connection()` and the sensorless-homing loop *read*
driver registers over the single-wire UART. With no device on the bus the reads
time out, so `test_connection()` fails and init can stall. Answering a handful of
registers correctly fixes that.

## TMC2209 single-wire UART datagram (what we parse/emit)

8N1, LSB-first bytes. Sync byte is `0x05`.

**Write (8 bytes):** `05 | ADDR | REG|0x80 | D3 D2 D1 D0 (MSB first) | CRC`
→ store the 32-bit value, **increment `IFCNT`** (firmware verifies writes this way).

**Read request (4 bytes):** `05 | ADDR | REG(&0x7F) | CRC`
**Read reply (8 bytes):** `05 | 0xFF | REG | D3 D2 D1 D0 | CRC`

**CRC** is the TMC 8-bit CRC (poly `x^8+x^2+x^1+1`, i.e. 0x07) over all prior
bytes — the datasheet's `swuart_calcCRC` (C-code example on p.20). Replies must
carry a valid CRC or the driver discards them. The reply is sent after a
`SENDDELAY` (field in `NODECONF` 0x03, default 8 bit times); the model can answer
immediately, but honouring a small delay matches real timing.

## Registers to implement

| Reg | Addr | R/W | Model behaviour |
|---|---|---|---|
| GCONF | 0x00 | RW | store/return |
| GSTAT | 0x01 | RW | return 0 (no reset/uv/short); clear on write |
| IFCNT | 0x02 | R | **increment on every successful write** — the write-verify counter |
| IOIN | 0x06 | R | return with **VERSION = 0x21** in bits [31:24] (TMC2209 id that `test_connection` checks); input-pin bits from model state |
| TSTEP | 0x12 | R | step period (from the step stream; large/0xFFFFF when stopped) |
| SGTHRS | 0x40 | W | stall threshold; store. Stall is declared when `SG_RESULT ≤ 2·SGTHRS` |
| SG_RESULT | 0x41 | R | StallGuard load 0–510 (bits 9 and 0 always read 0): high when free-running, **drops toward 0 under load** (see homing below) |
| MSCNT | 0x6A | R | microstep position counter |
| CHOPCONF | 0x6C | RW | store/return (TOFF, microsteps, etc.) |
| DRV_STATUS | 0x6F | R | `stst` (bit 31) when no steps for 2^20 clocks, `stealth` (bit 30), `CS_ACTUAL` (20:16); no OT/short flags. There is **no** StallGuard bit here: a stall shows on the DIAG pin and in `SG_RESULT` |
| PWMCONF | 0x70 | RW | store/return |

Unlisted registers: a plain 128-entry register file (store on write, return last
value on read) is enough; the above are the ones with behaviour.

## Two phases

1. **Static answers (unblocks init).** Register file + `IFCNT` increment +
   `IOIN.VERSION=0x21` + benign `GSTAT`/`DRV_STATUS` + a high default `SG_RESULT`.
   This alone gets `test_connection()` passing and the firmware running.
2. **Motion-aware (unblocks sensorless homing).** Watch the STEP/DIR GPIOs, keep a
   virtual position, derive `TSTEP`, and drop `SG_RESULT` (raise the SG flag in
   `DRV_STATUS`) when the virtual carriage reaches a frame limit — so StallGuard
   corner-seek terminates exactly as on hardware. This is the half that turns the
   model into a board model for the Virtual Phantom too.

## Wiring in esp32sim

Attach to the UART the firmware uses for the drivers (OpenPhantom: `Serial1`;
confirm which UART the stock binary drives). Two driver instances answer on their
strap addresses (0b00 and 0b11, per `openphantom/include/config.h`). A `--tmc`
CLI flag (or board definition) enables the model and selects the UART.
