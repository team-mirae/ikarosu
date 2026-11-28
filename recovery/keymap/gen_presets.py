#!/usr/bin/env python3
"""Generate remap-app/presets.json: the keymaps the remap app offers to apply, as VIA keycodes per matrix position.

  stock    - PFU's factory keymap (factory-profile0.json, Windows mode: ◇ = Win), standard and Fn layer, plus what
             ikarosu needs on top: Fn+Q pairs, Fn+Control opens the Bluetooth layer, Fn+right Shift enters ANSI mode;
             layers 2 (Bluetooth) and 3 (ANSI) as in ikarosu's default.
  ikarosu  - ikarosu's default (main-keymap.json), meant for macOS: Opt/Cmd in Mac order, 英数/かな beside Space.

Positions: PFU position p (69 = Esc ... 1 = →) is dmk flat index 69 - p, the order of the keys in vial.json.
"""
import json
import pathlib

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / "remap-app/presets.json"


def positions():
    v = json.loads((ROOT / "recovery/keyboard/vial.json").read_text())
    return [k for row in v["layouts"]["keymap"] for k in row if isinstance(k, str)]


# PFU's internal codes -> VIA keycodes (openhhkb analysis/firmware/hybrid-keycodes.md).
INTERNAL = {0x01: 0x5221, 0x02: 0x5221, 0xE8: 0x00AA, 0xE9: 0x00A9, 0xEA: 0x00A8, 0xEB: 0x00B0, 0xEC: 0x00BE,
            0xED: 0x00BD}


def stock(rcs):
    f = json.loads((HERE / "factory-profile0.json").read_text())
    std, fn = bytes.fromhex(f["standard"]), bytes.fromhex(f["fn"])
    base, fnl = {}, {}
    for i, rc in enumerate(rcs):
        p = 69 - i
        s = std[p]
        base[rc] = INTERNAL.get(s, s) if s not in (0xAA, 0xC7, 0xD0) else 0x0001
        v = fn[p]
        if v == s or v == 0x00 or v in (0xAA, 0xC7, 0xD0):
            fnl[rc] = 0x0001                       # passthrough to the standard layer
        else:
            fnl[rc] = INTERNAL.get(v, v)
    for rc, code in ((rcs[16], 0x7E0D), (rcs[29], 0x5222), (rcs[55], 0x7E12)):  # Fn+Q, Fn+Control, Fn+RShift
        fnl[rc] = code
    return base, fnl


def main():
    rcs = positions()
    m = json.loads((HERE / "main-keymap.json").read_text())
    ik = [{rc: int(layer[i], 16) for i, rc in enumerate(rcs)} for layer in m["keymap"]]
    base, fnl = stock(rcs)
    hexd = lambda layer: {rc: f"0x{c:04X}" for rc, c in layer.items()}
    out = {
        "stock": {"name": "Stock (Windows)", "layers": [hexd(base), hexd(fnl), hexd(ik[2]), hexd(ik[3])]},
        "ikarosu": {"name": "ikarosu default (for macOS)", "layers": [hexd(l) for l in ik]},
    }
    OUT.write_text(json.dumps(out, ensure_ascii=False, indent=1) + "\n")
    print(f"wrote {OUT.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
