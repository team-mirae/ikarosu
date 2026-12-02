#!/usr/bin/env python3
"""RAM-code rule (archived-docs/20261202/spec/platform.md, "RAM-resident code"): code copied to SRAM may call flash code only
through an allow-list (tools/ramcode_allow.txt; empty today).

Checks every function placed in SRAM (FUNC symbols inside .data): each Thumb BL must land in RAM code, and
no literal word may hold the address of a flash function (an indirect call through a register) unless that
function is on the allow-list. Works from the ELF alone.
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from elf32 import Elf32  # noqa: E402

RAM = (0x20000000, 0x20005000)
FLASH = (0x08010000, 0x08020000)


def load_allow():
    path = os.path.join(HERE, "ramcode_allow.txt")
    names = set()
    for line in open(path):
        line = line.split("#", 1)[0].strip()
        if line:
            names.add(line)
    return names


def bl_target(pc, hw1, hw2):
    """Target of a Thumb-2 BL at pc (ARMv6-M ARM, A6.7.13), or None if not a BL."""
    if (hw1 & 0xF800) != 0xF000 or (hw2 & 0xD000) != 0xD000:
        return None
    s = (hw1 >> 10) & 1
    imm10, imm11 = hw1 & 0x3FF, hw2 & 0x7FF
    j1, j2 = (hw2 >> 13) & 1, (hw2 >> 11) & 1
    i1, i2 = 1 - (j1 ^ s), 1 - (j2 ^ s)
    off = (s << 24) | (i1 << 23) | (i2 << 22) | (imm10 << 12) | (imm11 << 1)
    if s:
        off -= 1 << 25
    return (pc + 4 + off) & 0xFFFFFFFF


def main(elf_path, _dis=None):
    elf = Elf32(elf_path)
    allow = load_allow()
    data = elf.section(".data")
    blob = elf.section_bytes(".data")
    funcs = elf.functions()
    ram_funcs = [f for f in funcs if RAM[0] <= f["value"] < RAM[1] and f["size"]]
    flash_funcs = {f["value"] & ~1: f["name"] for f in funcs if FLASH[0] <= f["value"] < FLASH[1]}
    ram_ranges = [((f["value"] & ~1), (f["value"] & ~1) + f["size"]) for f in ram_funcs]
    errors = []
    for f in ram_funcs:
        start = f["value"] & ~1
        code = blob[start - data["addr"]:start - data["addr"] + f["size"]]
        for i in range(0, len(code) - 3, 2):
            hw1, hw2 = struct.unpack_from("<HH", code, i)
            t = bl_target(start + i, hw1, hw2)
            if t is not None and not any(a <= t < b for a, b in ram_ranges):
                name = flash_funcs.get(t, hex(t))
                if name not in allow:
                    errors.append(f"{f['name']}+{i:#x}: BL to {name}")
        for i in range((4 - start) & 3, len(code) - 3, 4):
            (w,) = struct.unpack_from("<I", code, i)
            name = flash_funcs.get(w & ~1)
            if name and FLASH[0] <= w < FLASH[1] and (w & 1) and name not in allow:
                errors.append(f"{f['name']}+{i:#x}: address of flash function {name}")
    names = ", ".join(f["name"] for f in ram_funcs) or "none"
    if errors:
        for e in errors:
            print("RAM code calls flash:", e, file=sys.stderr)
        return 1
    print(f"RAM code: {len(ram_funcs)} functions ({names}), no calls into flash outside the allow-list")
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
