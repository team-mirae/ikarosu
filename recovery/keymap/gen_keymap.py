#!/usr/bin/env python3
"""Generate the recovery image's fixed keymap from one source of truth (archived-docs/20261202/keymap.md).

Inputs:  factory-profile0.json (openhhkb, CC0): the factory JIS keymap in PFU encoding.
Outputs: ../keyboard/keymap_generated.h with
  - ikarosu_pfu_standard[128] / ikarosu_pfu_fn[128]: what GetKeymap (0x87) reports, in PFU encoding
  - keymap[2][NUM_KEYS]: the same keymap in dmk encoding, in dmk's JIS LAYOUT order

PFU positions: 69 = Esc (top-left), decreasing left-to-right, row by row, 1 = Right arrow.
dmk physical index p = 69 - pos (p = 0 is Esc), matching keyboards/hhkb/config.h LAYOUT.
"""
import json
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parent
OUT = HERE.parent / "keyboard" / "keymap_generated.h"
NUM_KEYS = 69

factory = json.loads((HERE / "factory-profile0.json").read_text())
std = bytearray(bytes.fromhex(factory["standard"]))
fn = bytearray(bytes.fromhex(factory["fn"]))
factory_std = bytes(std)
assert len(std) == len(fn) == 128

# --- Standard layer: factory, bottom row replaced (archived-docs/20261202/keymap.md) -------------------
BOTTOM = {  # pos: value
    13: 0x02,  # Fn (fixed)
    12: 0x35,  # 半角/全角
    11: 0xE2,  # LOpt
    10: 0xE3,  # LCmd
    9: 0x91,   # 英数 (LANG2)
    8: 0x2C,   # Space
    7: 0x90,   # かな (LANG1)
    6: 0xE7,   # RCmd
    5: 0xE6,   # ROpt
    4: 0x01,   # Fn
    3: 0x50,   # Left
    2: 0x51,   # Down
    1: 0x4F,   # Right
}
for pos, v in BOTTOM.items():
    std[pos] = v

# --- Fn layer: stock Mac mode -------------------------------------------------------
# Start from the factory Fn layer. Keys whose Fn value equals their factory standard value
# are passthrough: they follow the new standard layer.
for pos in range(1, 70):
    if fn[pos] == factory_std[pos]:
        fn[pos] = std[pos]
MAC_FN = {
    69: 0x66,  # Esc -> Power
    39: 0xE8,  # A -> Volume down
    38: 0xE9,  # S -> Volume up
    37: 0xEA,  # D -> Mute
    36: 0xEB,  # F -> Eject
}
for pos, v in MAC_FN.items():
    fn[pos] = v
assert fn[53] == 0x00  # Fn+Q: Bluetooth connect on stock; a no-op here

# --- PFU byte -> dmk keycode ---------------------------------------------------------
SPECIAL = {
    0x01: "MO(1)",
    0x02: "MO(1)",
    0xE8: "K_VOLD",
    0xE9: "K_VOLU",
    0xEA: "K_MUTE",
    0xEB: "K_EJCT",
}


def dmk_code(v: int, layer: str, pos: int) -> str:
    if layer == "fn" and v == std[pos] and v not in (0x01, 0x02):
        return "K_TRNS"
    if v == 0x00:
        # In the stock Fn layer 0x00 falls through to the standard layer (Fn+LCtrl and Fn+RShift
        # are 0x00 on the keyboard yet type LCtrl/RShift). Fn+Q is the exception: Bluetooth
        # connect on stock, which the recovery image doesn't offer, so it does nothing.
        return "IKAROSU_K_NOP" if (layer == "fn" and pos == 53) else "K_TRNS"
    if v in SPECIAL:
        return SPECIAL[v]
    if 0xE8 <= v <= 0xEF or v in (0xAA, 0xC7, 0xD0):
        sys.exit(f"pos {pos}: internal PFU code 0x{v:02X} has no dmk mapping")
    return f"0x{v:02X}"


def c_bytes(name: str, data: bytes) -> str:
    rows = [", ".join(f"0x{b:02X}" for b in data[i:i + 16]) for i in range(0, 128, 16)]
    return f"static const uint8_t {name}[128] = {{\n    " + ",\n    ".join(rows) + "\n};\n"


def dmk_layer(layer: str, data: bytes) -> str:
    return _rows([dmk_code(data[69 - p], layer, 69 - p) for p in range(NUM_KEYS)])


# --- Main build: the keymap read from the test keyboard over VIA (main-keymap.json) ----------------------
# VIA keycode -> dmk keycode, as dmk's from_via_keycode() (third_party/dmk/dmk_core/features/vial.c) does
# for the codes used here; anything else is refused rather than guessed.
VIA_CONSUMER = {0xA5: "K_PWR", 0xA8: "K_MUTE", 0xA9: "K_VOLU", 0xAA: "K_VOLD", 0xAB: "K_MNXT", 0xAC: "K_MPRV",
                0xAD: "K_MSTP", 0xAE: "K_MPLY", 0xB0: "K_EJCT", 0xBD: "K_BRIU", 0xBE: "K_BRID"}


def via_to_dmk(v: int) -> str:
    if v in (0x0000, 0x0001):
        return "K_TRNS"  # dmk stores KC_NO and KC_TRNS alike (K_NULL == K_TRNS == 0)
    if v in VIA_CONSUMER:
        return VIA_CONSUMER[v]
    if 0x00A5 <= v <= 0x00DF:
        sys.exit(f"VIA keycode 0x{v:04X}: no mapping here")
    if 0x0002 <= v <= 0x00FF:
        return f"0x{v:02X}"
    if 0x0200 <= v <= 0x02FF and 0x04 <= (v & 0xFF) <= 0x38:
        return f"MK(MOD_LSHIFT, 0x{v & 0xFF:02X})"  # LSFT(kc): Vial shows these as bare symbols (~ ! @ ...)
    if 0x5220 <= v <= 0x523F:
        return f"MO({v & 0x0F})"
    if v == 0x7E11:
        return "IKAROSU_K_USB"
    if v == 0x7E12:
        return "IKAROSU_K_ANSI"
    if 0x7E00 <= v <= 0x7E10:
        return f"0x{v:04X}"
    sys.exit(f"VIA keycode 0x{v:04X}: no mapping here")


def main_layers() -> list:
    m = json.loads((HERE / "main-keymap.json").read_text())
    assert len(m["positions"]) == NUM_KEYS and all(len(l) == NUM_KEYS for l in m["keymap"])
    return [_rows([via_to_dmk(int(c, 16)) for c in layer]) for layer in m["keymap"]]


def _rows(codes) -> str:
    rows = [", ".join(codes[i:i + 8]) for i in range(0, NUM_KEYS, 8)]
    return "{\n        " + ",\n        ".join(rows) + "\n    }"


header = f"""/* Generated by recovery/keymap/gen_keymap.py from archived-docs/20261202/keymap.md. Do not edit. */
#ifndef IKAROSU_KEYMAP_GENERATED_H
#define IKAROSU_KEYMAP_GENERATED_H
#include <stdint.h>

/* A keycode that does nothing; swallowed by the ikarosu process_key hook. */
#define IKAROSU_K_NOP 0x40000000UL
/* Main build: switch output to USB (stock Fn+Ctrl+0). In dmk's custom range right after its BT keys, so
 * VIA/Vial can write it; handled by the ikarosu process_key hook. */
#define IKAROSU_K_USB 0x7E11UL
/* Main build: enter ANSI compatibility mode (Fn+RShift; docs/ansi-mode.md). Next in the same range. */
#define IKAROSU_K_ANSI 0x7E12UL

{c_bytes("ikarosu_pfu_standard", bytes(std))}
{c_bytes("ikarosu_pfu_fn", bytes(fn))}
#ifdef DEFINE_KEYMAP
#include "keys.h"
#ifdef IKAROSU_BT_KEYS
/* Main build: the keymap read from the test keyboard (recovery/keymap/main-keymap.json), including stock's
 * Bluetooth keys: Fn+Q pairs the selected profile; Fn+Ctrl turns on layer 2, where 1-4 select Bluetooth
 * profiles 1-4 and 0 selects USB. Layer 3: ANSI compatibility mode (Fn+RShift; docs/ansi-mode.md). */
const uint32_t keymap[][NUM_KEYS] = {{
    {(","+chr(10)+"    ").join(main_layers())},
}};
#else
const uint32_t keymap[][NUM_KEYS] = {{
    {dmk_layer("std", bytes(std))},
    {dmk_layer("fn", bytes(fn))},
}};
#endif
const size_t keymap_layers = sizeof(keymap) / sizeof(keymap[0]);
#endif

#endif
"""
OUT.write_text(header)
print(f"wrote {OUT.relative_to(HERE.parents[1])}")
