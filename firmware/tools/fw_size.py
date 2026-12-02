#!/usr/bin/env python3
"""Print the Bank 2 and RAM budget lines for a firmware build and fail if a limit is broken.

Limits (archived-docs/20261202/spec/platform.md): the image must fit Bank 2 (65,536 B; warning under 2,048 B free); RAM is
20 KiB and at least 2,048 B must remain above the end of .bss and .noinit for the main stack.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from elf32 import Elf32  # noqa: E402

BANK2 = 65536
RAM_BASE, RAM_SIZE, MSP_RESERVE = 0x20000000, 20 * 1024, 2048


def main(elf_path, bin_path):
    elf = Elf32(elf_path)
    used = os.path.getsize(bin_path)
    data, bss = elf.section(".data"), elf.section(".bss")
    noinit = elf.section(".noinit")
    noinit_size = noinit["size"] if noinit else 0
    ebss = elf.symbol("_ebss")["value"] + noinit_size  # .noinit follows .bss (linker script)
    ram_used = ebss - RAM_BASE
    msp = RAM_BASE + RAM_SIZE - ebss
    print(f"Bank 2: {used} of {BANK2} bytes used, {BANK2 - used} free")
    print(f"RAM: {ram_used} of {RAM_SIZE} bytes static (.data+RAM code {data['size']}, .bss {bss['size']}, "
          f".noinit {noinit_size}), "
          f"main stack {msp} bytes (reserve {MSP_RESERVE})")
    ok = True
    if used > BANK2:
        print(f"error: Bank 2 overflow by {used - BANK2} bytes", file=sys.stderr)
        ok = False
    elif BANK2 - used < 2048:
        print("warning: less than 2048 bytes of Bank 2 left", file=sys.stderr)
    if msp < MSP_RESERVE:
        print(f"error: main stack {msp} bytes < {MSP_RESERVE}", file=sys.stderr)
        ok = False
    image = open(bin_path, "rb").read()
    if image.count(b"IKAROSU|AHJX01|") != 1 or b"DMKHHKB1|" in image:
        print("error: the identity string must occur exactly once (and no DMKHHKB1|)", file=sys.stderr)
        ok = False
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2]))
