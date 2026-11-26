#!/usr/bin/env python3
"""Set the JIS Hybrid bottom row through VIA (dmk firmware, VID:PID cafe:4014) on base layers 0 and 2.

Fn  半角/全角  LOpt  LCmd  英数  Space  かな  カタカナ  ROpt  Fn  ←  ↓  →   (both Fn keys stay dmk's own)
VIA addresses keys by matrix {row, col} (dmk keyboards/hhkb/config.h, JIS LAYOUT); keycodes are QMK's.
"""
import time
import hid

VID, PID = 0xCAFE, 0x4014
ROW = [  # (name, (row, col), QMK keycode or None to keep)
    ("LFn", (4, 1), None), ("半角/全角", (1, 1), 0x35), ("LOpt", (1, 3), 0xE2), ("LCmd", (0, 1), 0xE3),
    ("英数", (3, 1), 0x91), ("Space", (1, 6), 0x2C), ("かな", (1, 11), 0x90), ("カタカナ", (1, 8), 0x88),
    ("ROpt", (1, 9), 0xE6), ("RFn", (1, 10), None), ("←", (1, 12), 0x50), ("↓", (1, 14), 0x51), ("→", (1, 13), 0x4F),
]

devs = [d for d in hid.enumerate(VID, PID) if d["usage_page"] == 0xFF60 and d["usage"] == 0x61]
assert len(devs) == 1, f"expected one dmk VIA interface, found {len(devs)}"
h = hid.device()
h.open_path(devs[0]["path"])


def via(*b):
    h.write(b"\0" + bytes(b) + bytes(32 - len(b)))
    t = time.time()
    while time.time() - t < 1:
        r = bytes(h.read(32, 200))
        if r and r[0] == b[0]:
            return r
    raise TimeoutError(hex(b[0]))


print("VIA protocol", via(0x01)[1:3].hex(), "layers", via(0x11)[1])
for layer in (0, 2):
    before, after = [], []
    for name, (r, c), kc in ROW:
        cur = via(0x04, layer, r, c)
        before.append(f"{name}={int.from_bytes(cur[4:6], 'big'):#06x}")
        if kc is not None:
            via(0x05, layer, r, c, kc >> 8, kc & 0xFF)
        got = int.from_bytes(via(0x04, layer, r, c)[4:6], "big")
        assert kc is None or got == kc, (layer, name, hex(got))
        after.append(f"{name}={got:#06x}")
    print(f"layer {layer} before:", " ".join(before))
    print(f"layer {layer} after: ", " ".join(after))
