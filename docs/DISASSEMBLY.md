# Firmware disassembly findings

Static analysis of the official 0.3.4 image (`firmware/0.3.4.bin`), with 0.1.6 (full source available) as a reference. ESP32 (Xtensa LX6), ESP-IDF 4.4.7 + Arduino, built with PlatformIO. Disassembled with radare2 6.2.6. Addresses are from 0.3.4.

This covers Phantom's own code. The images also bundle Espressif's ESP-IDF and Arduino libraries, which are third-party.

## How the firmware is laid out

Five segments; code lives in IROM `0x400d0020` and two IRAM blocks. Phantom's strings are plain ASCII in DROM `0x3f400020` and are reached through pointer words in a literal pool at the start of IROM — so most code reads cleanly once you follow `l32r` loads.

## 1. One command dispatcher (confirms the opcode model)

The GAME characteristic's write handler is a single function at `0x400d6344`. It prints `Game operation received: %d`, then switches on the first byte with direct integer compares (`bnei a2, 7`; `bgeui a2, 8`; `bnei a2, 2` …). Recognised opcodes: **1, 2, 3, 4, 5, 7, 8, 9, 10, 11, 13, 14** plus the start path; anything else hits `Unknown game operation: %d`. Each case prints a labelled string before acting:

| Opcode | Handler string | Meaning |
|---|---|---|
| 0 / start | `Game info received: matrix: %s` → `Starting Game`, else `Error: Invalid game start format` | Set position and start |
| 2 | `Move received: %s` | Robot move |
| 3 | `Move verify received` | Accept/reject a human move |
| 5 | `Take back received` | Takeback |
| 9 | `Sound check command received` / `checkmate` | Play sound |
| 10 | `Current side changed: %d` | Who moves next |
| 11 | `Game assistance command received: %s` | Assistance flags |
| 14 | `Reset detection command received` | Resync to a position |

This matches the opcode table in [API.md](API.md) part A — the disassembly confirms the dispatch exists and the numbers are small integer cases, rather than adding a new mapping. There is **no chess engine** in these paths: the handler parses coordinates and drives the magnet; legality is the client's job, exactly as the 0.1.6 source shows.

## 2. The two undocumented 0.3.2+ characteristics are a debug log

In the characteristic-setup function (`~0x400d6eb0`) each `createCharacteristic` call passes a property bitmask and a 512-byte max length. The NimBLE flags decode as:

| UUID | Property byte | Flags | Role (from nearby strings) |
|---|---|---|---|
| `cc68a66e-…` GAME | `0x1A` | READ WRITE NOTIFY | gameplay channel |
| `7eeaef37-…` SCULPTURE | `0x1A` | READ WRITE NOTIFY | display-mode playlists |
| **`250e79ac-f0d7-43cc-ad6a-63544b5c6663`** | `0x1A` | READ WRITE NOTIFY | **on-board debug log stream** |
| **`8214eea7-9748-4b70-809b-5a45b6096ccc`** | `0x0A` | READ WRITE | **log control / export trigger** |
| `b5a650ea-…0004` SLIDE_DELAY | `0x0A` | READ WRITE | slide delay (ms) |

The surrounding code references `Logging enabled via BLE command`, `LogManager`, a LittleFS file `/packaged_logs.txt`, and `/game_<id>` logs. So on 0.3.2+ the board keeps game logs in flash; you can turn logging on and stream or export them over these two characteristics. They are **not** needed to play — useful only for diagnostics. Writing them cannot move pieces.

## 3. Firmware updates are NOT signature-checked

The OTA write handler (`0x400d5a6b`) calls only `esp_ota_begin` / `esp_ota_write` / `esp_ota_end` / `esp_ota_set_boot_partition`, the same sequence as the 0.1.6 source, with no verification call in between. The whole image contains **no secure-boot, app-signature, ECDSA/RSA-verify or anti-rollback strings** (only mbedtls/SHA used elsewhere by the bundled libraries, and ESP-IDF's ordinary image-integrity SHA). The images on the vendor's server are plain app images with no appended signature block (trailing bytes are zero).

**Meaning:** the board accepts **any** well-formed ESP32 image over the BLE OTA characteristic. The only integrity gate is app-side — the Phantom app checks the manifest's SHA-256 before sending. So you can flash your own firmware over Bluetooth without opening the case, and there is no vendor lock preventing it. The flip side is a security caveat: anyone in Bluetooth range who speaks the OTA protocol could reflash the board, because the link is unauthenticated (see [API.md](API.md)).

## 4. Why Linux/BlueZ writes fail with ATT 0x0D

Not a firmware restriction. GAME is created with **max length 512**, READ|WRITE|NOTIFY — a 103-byte game-start write fits and is permitted. The `INVALID_ATTRIBUTE_VALUE_LENGTH` (0x0D) that the Home-Assistant project saw on BlueZ is the MTU-23 adapter race it documents: when BlueZ negotiates the default 23-byte MTU, any write above ~20 bytes can't fit in one packet and the stack reports 0x0D. Apple's stack negotiates a larger MTU and the same bytes succeed. The disassembly rules out a firmware-side length cap or a bonding gate as the cause.

## Reproducing

```bash
# wrap the raw image into an ELF the disassembler can load at real addresses
uv run work/bin2elf.py firmware/0.3.4.bin /tmp/fw034.elf
r2 -e asm.arch=xtensa -e asm.bits=32 /tmp/fw034.elf
#  pd 40 @ 0x400d6344    # GAME opcode dispatch
#  pd 40 @ 0x400d6eb0    # characteristic registration
#  pd 60 @ 0x400d5a6b    # OTA handler
```

Xtensa `l32r` loads a pointer word from a literal pool; strings are a second hop. `work/bin2elf.py` and the pointer-following approach are how the code was located.
