#!/usr/bin/env python3
"""Read calibration data from a keyboard running an ikarosu build with diagnostics (command 0xF0). Read-only.

    uv run --no-project --with 'hidapi==0.14.0.post4' python tools/calib.py --target <serial> eeprom
    uv run --no-project --with 'hidapi==0.14.0.post4' python tools/calib.py --target <serial> readings [--reset]

`eeprom` prints the factory tables at 0x08081000 / 0x08081100 / 0x08081200 (128 s16 each, index col*8+row)
and the words at 0x08081300-0x0808133F. `thresholds` prints each key's power-up rest level and factory actuation point in use.
`readings` prints dmk's last/min/max reading per key since boot
(or since --reset). Keys are labelled with the JIS legend (docs/dmk-jis-report.md).
"""
import argparse
import struct
import sys
import time

import hid

LEGEND = {  # stock index col*8+row -> key (from the verified JIS matrix table)
    4: "Esc", 28: "1", 20: "2", 36: "3", 44: "4", 52: "5", 60: "6", 92: "7", 68: "8", 76: "9", 84: "0",
    100: "-", 116: "^", 108: "¥", 106: "BS", 2: "Tab", 26: "Q", 18: "W", 34: "E", 42: "R", 50: "T", 58: "Y",
    90: "U", 66: "I", 74: "O", 82: "P", 98: "@", 114: "[", 104: "Enter", 0: "Ctrl", 24: "A", 16: "S", 32: "D",
    40: "F", 48: "G", 56: "H", 88: "J", 64: "K", 72: "L", 80: ";", 96: ":", 112: "]", 3: "LShift", 27: "Z",
    19: "X", 35: "C", 43: "V", 51: "B", 59: "N", 91: "M", 67: ",", 75: ".", 83: "/", 99: "_", 115: "↑",
    107: "RShift", 12: "LFn", 9: "半角", 25: "◇", 8: "LAlt", 11: "無変換", 49: "Space", 89: "変換", 65: "かな",
    73: "RAlt", 81: "RFn", 97: "←", 113: "↓", 105: "→",
}


def open_target(serial):
    for d in hid.enumerate(0x04FE, 0x0022):
        if d["usage_page"] != 0xFF00 or d["usage"] != 0x01:
            continue
        h = hid.device()
        h.open_path(d["path"])
        r = xfer(h, 0x02, 0, b"")
        if r[30:46].split(b"\0")[0].decode() == serial:
            return h
        h.close()
    sys.exit(f"no keyboard with serial {serial!r}")


def xfer(h, cmd, sub, data):
    h.write(b"\0" + bytes([0xAA, 0xAA, cmd, sub, len(data)]) + data + bytes(59 - len(data)))
    t = time.time()
    while time.time() - t < 2:
        r = bytes(h.read(64, 200))
        if r[:3] == bytes([0x55, 0x55, cmd]):
            if r[3] != 0:
                sys.exit(f"keyboard refused 0x{cmd:02X} (reply {r[:6].hex(' ')}): is diagnostics in this build?")
            return r
    sys.exit(f"no reply to 0x{cmd:02X}")


def eeprom(h, off, n):
    out = b""
    while n:
        k = min(n, 58)
        r = xfer(h, 0xF0, 1, struct.pack("<HB", off, k))
        out += r[6:6 + r[5]]
        off += k
        n -= k
    return out


def table(rows, title):
    print(title)
    for i in sorted(LEGEND, key=lambda i: list(LEGEND).index(i)):
        print(f"  {LEGEND[i]:>7} [{i:3}] " + "  ".join(f"{r[i]:6}" for r in rows))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--target", required=True)
    ap.add_argument("what", choices=["eeprom", "readings", "thresholds"])
    ap.add_argument("--reset", action="store_true")
    a = ap.parse_args()
    h = open_target(a.target)
    if a.what == "eeprom":
        t = [struct.unpack("<128h", eeprom(h, 0x1000 + 0x100 * k, 256)) for k in range(3)]
        table(t, "key       idx   0x1000  0x1100  0x1200   (signed 16-bit)")
        tail = eeprom(h, 0x1300, 0x40)
        print("0x08081300:", tail.hex(" "))
    elif a.what == "thresholds":
        rows = []
        for kind in (4, 3):
            v = []
            for s in range(0, 128, 29):
                r = xfer(h, 0xF0, 2, bytes([kind, s, min(29, 128 - s)]))
                v += struct.unpack(f"<{r[5] // 2}H", r[6:6 + r[5]])
            rows.append(v)
        table(rows, "key       idx     rest  thresh   (thresh 0 = dmk's default)")
    else:
        if a.reset:
            xfer(h, 0xF0, 3, b"")
            print("min/max reset")
            return
        rows = []
        for kind in range(3):
            v = []
            for s in range(0, 128, 29):
                r = xfer(h, 0xF0, 2, bytes([kind, s, min(29, 128 - s)]))
                v += struct.unpack(f"<{r[5] // 2}H", r[6:6 + r[5]])
            rows.append(v)
        table(rows, "key       idx     last     min     max")


if __name__ == "__main__":
    main()
