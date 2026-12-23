#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Write a small ELF file that only names a few places in the stock 3.x firmware.

    stock_symbols.py stock-symbols.elf

The emulator has a virtual Bluetooth controller, but finds the functions it
replaces by name, and the stock image has no names. The file holds names and
addresses, no code. The addresses fit the one image we tested (backup of
2026-12-23) and no other version.
"""
import struct, sys

SYMBOLS = {
    "esp_vhci_host_check_send_available": (0x40111AB8, 12),
    "esp_vhci_host_send_packet":          (0x40111AC4, 36),
    "esp_vhci_host_register_callback":    (0x40111AE8, 20),
    "esp_bt_controller_mem_release":      (0x40111AFC, 216),
    "esp_bt_controller_init":             (0x40111BD4, 384),
    "esp_bt_controller_deinit":           (0x40111D54, 28),
    "esp_bt_controller_enable":           (0x40111D70, 88),
    "esp_bt_controller_disable":          (0x40111DC8, 80),
    "esp_bt_controller_get_status":       (0x40111E18, 12),
    "xTaskCreatePinnedToCore":            (0x40095064, 0),
    "vTaskDelay":                         (0x40095B18, 0),
    # memory the real controller would use, free because the emulator replaces it
    "_bt_controller_bss_start":           (0x3FFB2000, 0),
    "_bt_controller_bss_end":             (0x3FFB4000, 0),
}

names, table = b"\0", bytes(16)
for name, (address, size) in SYMBOLS.items():
    kind = 0x12 if address >= 0x40000000 else 0x11                     # global function or object
    table += struct.pack("<IIIBBH", len(names), address, size, kind, 0, 1)
    names += name.encode() + b"\0"
sections = b"\0.text\0.symtab\0.strtab\0.shstrtab\0"
at_table = 52
at_names = at_table + len(table)
at_sections = at_names + len(names)
at_headers = (at_sections + len(sections) + 3) & ~3
elf = b"\x7fELF\x01\x01\x01" + bytes(9) + struct.pack("<HHIIIIIHHHHHH", 2, 94, 1, 0x400D0020, 0, at_headers, 0x300, 52, 0, 0, 40, 5, 4)
elf += table + names + sections
elf = elf.ljust(at_headers, b"\0") + bytes(40)
for h in ((1, 8, 6, 0x400D0020, 0, 0x86D50, 0, 0, 4, 0), (7, 2, 0, 0, at_table, len(table), 3, 1, 4, 16),
          (15, 3, 0, 0, at_names, len(names), 0, 0, 1, 0), (23, 3, 0, 0, at_sections, len(sections), 0, 0, 1, 0)):
    elf += struct.pack("<10I", *h)
open(sys.argv[1], "wb").write(elf)
