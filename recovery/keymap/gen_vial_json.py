#!/usr/bin/env python3
"""Generate the main build's Vial definition: the real HHKB Professional HYBRID Type-S JIS shape.

Geometry: keyboard-troubleshooting hhkb/key-legends/hhkb-jis.html (x, y, w, h per key, 69 keys).
Matrix:   dmk keyboards/hhkb/config.h JIS LAYOUT ({row, col} per physical key, verified against stock A2.49).
Output:   ../keyboard/vial.json (JIS only, no ANSI option), embedded into the firmware by dmk's build.

Departs from upstream dmk: ikarosu does not use dmk's via.json or its generate_vial.py (upstream b209eb96, which
also makes dmk's CMake require a via.json). This file is the source of truth. See docs/upstream-sync.md.
"""
import json
import pathlib
import re

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / "recovery/keyboard/vial.json"

# (x, w) per key, row by row, from hhkb-jis.html; the Enter (row 1, last) is 1.5u wide on top and 2 rows tall.
GEOMETRY = [
    [(x, 1) for x in range(15)],
    [(0, 1.5)] + [(1.5 + i, 1) for i in range(12)] + [(13.5, "enter")],
    [(0, 1.75)] + [(1.75 + i, 1) for i in range(12)],
    [(0, 2)] + [(2 + i, 1) for i in range(13)],
    [(0, 1), (1.25, 1), (2.25, 1), (3.25, 1), (4.25, 1), (5.25, 2.5), (7.75, 1), (8.75, 1), (9.75, 1), (10.75, 1),
     (12, 1), (13, 1), (14, 1)],
]


def dmk_layout():
    cfg = (ROOT / "third_party/dmk/keyboards/hhkb/config.h").read_text()
    jis = cfg[cfg.index("#ifdef HHKB_JIS\n#define MATRIX_ROWS 5"):]
    block = jis[jis.index("#define LAYOUT {"):jis.index("#else")]
    return [(int(r), int(c)) for r, c in re.findall(r"\{(\d+), (\d+)\}", block)]


def dmk_custom_keycodes():
    via = json.loads((ROOT / "third_party/dmk/keyboards/hhkb/via.json").read_text())
    keys = [{k: c[k] for k in ("name", "title", "shortName") if k in c} for c in via["customKeycodes"]]
    assert len(keys) == 0x11 and keys[0x0D]["name"] == "BT Pair Last", keys  # IKAROSU_K_USB is 0x7E11
    return keys


def main():
    layout = dmk_layout()
    assert len(layout) == 69 == sum(len(r) for r in GEOMETRY)
    keymap, p = [], 0
    for y, row in enumerate(GEOMETRY):
        out, cursor = [], 0.0
        for x, w in row:
            r, c = layout[p]
            p += 1
            props = {}
            if w == "enter":
                # Two-row Enter: the 1.25u lower part sits at x + 0.25; the 1.5u top is the secondary rect.
                props = {"x": x + 0.25 - cursor, "w": 1.25, "h": 2, "w2": 1.5, "h2": 1, "x2": -0.25} if x + 0.25 != cursor else {}
                x, w = x + 0.25, 1.25
            else:
                if x != cursor:
                    props["x"] = round(x - cursor, 2)
                if w != 1:
                    props["w"] = w
            if props:
                out.append(props)
            out.append(f"{r},{c}")
            cursor = x + w
        keymap.append(out)
    definition = {
        "name": "HHKB Professional HYBRID Type-S (JIS)",
        "vendorId": "0x04FE",
        "productId": "0x0022",
        "matrix": {"rows": 5, "cols": 15},
        # dmk's HHKB keycodes from 0x7E00 (third_party/dmk/keyboards/hhkb/via.json order) + ikarosu's keys
        # (IKAROSU_K_USB 0x7E11, IKAROSU_K_ANSI 0x7E12).
        "customKeycodes": dmk_custom_keycodes() + [
            {"name": "Output USB", "title": "Select USB output", "shortName": "USB"},
            {"name": "ANSI mode", "title": "ANSI compatibility mode (Esc, Fn, RShift or a language key returns)",
             "shortName": "ANSI"},
        ],
        "layouts": {"keymap": keymap},
    }
    text = json.dumps(definition, ensure_ascii=False, indent=1) + "\n"
    OUT.write_text(text)
    (ROOT / "remap-app/layout.json").write_text(text)  # the remap app draws the board from the same definition
    print(f"wrote {OUT.relative_to(ROOT)} and remap-app/layout.json")


if __name__ == "__main__":
    main()
