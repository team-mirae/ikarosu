#!/usr/bin/env python3
"""Identify every HHKB Hybrid on USB. READ-ONLY: sends only 0x02 GetKeyboardInformation.

    uv run --no-project --with 'hidapi==0.14.0.post4' python tools/kbid.py [--json | --check]

--check exits 0 only if exactly one HHKB Hybrid is on USB and it is the designated test keyboard.
Run it right before anything is installed, and keep every other HHKB unplugged and Bluetooth-only.

The USB descriptors carry no serial (iSerialNumber = 0), so units of the same SKU look identical on USB.
The PFU serial in the 0x02 reply is the only per-unit ID available over USB. The ID of the designated
test keyboard lives in local/test-keyboard.json (gitignored); anything that writes to a keyboard must
match against it first (see archived-docs/20261202/test-keyboard.md).
"""
import json
import pathlib
import sys
import time

import hid

VID, PID, IFACE = 0x04FE, 0x0022, 2
ALLOWED = {0x02}  # this tool must never send anything else


def xfer(dev, cmd, payload=b""):
    assert cmd in ALLOWED
    req = bytes([0xAA, 0xAA, cmd, 0x00, len(payload)]) + payload
    dev.write(b"\x00" + req.ljust(64, b"\x00"))
    deadline = time.time() + 1.0
    while time.time() < deadline:
        r = bytes(dev.read(64, 200))
        if r[:3] == bytes([0x55, 0x55, cmd]):
            return r
    raise TimeoutError(f"no reply to 0x{cmd:02x}")


def s(b):
    return b.split(b"\x00")[0].decode("ascii", "replace").strip()


def ver(b):
    return f"{b[0]:X}{b[1]:x}.{b[2]:x}{b[3]:x}"


def identify(path):
    dev = hid.device()
    dev.open_path(path)
    try:
        r = xfer(dev, 0x02)
    finally:
        dev.close()
    return {
        "type_number": s(r[6:26]),
        "revision": s(r[26:30]),
        "serial": s(r[30:46]),
        "app_version": ver(r[46:50]),
        "boot_version": ver(r[54:58]),
        "running_state": r[62],
        "raw_0x02": r.hex(),
    }


def main():
    out = []
    for d in hid.enumerate(VID, PID):
        if d["interface_number"] != IFACE:
            continue
        info = identify(d["path"])
        info["usb"] = {"vid_pid": f"{VID:04x}:{PID:04x}", "product": d["product_string"],
                       "manufacturer": d["manufacturer_string"], "usb_serial": d["serial_number"],
                       "bcdDevice": d["release_number"], "hid_path": d["path"].decode() if isinstance(d["path"], bytes) else d["path"]}
        out.append(info)
    if "--check" in sys.argv:
        want = json.loads((pathlib.Path(__file__).resolve().parents[1] / "local/test-keyboard.json").read_text())
        key = ("type_number", "revision", "serial")
        if len(out) != 1:
            sys.exit(f"REFUSE: {len(out)} HHKB Hybrids on USB; connect only the test keyboard")
        got = out[0]
        # Our recovery image reports the same type/revision/serial as the unit it was built for.
        if tuple(got[k] for k in key) != tuple(want[k] for k in key):
            sys.exit(f"REFUSE: connected keyboard is {[got[k] for k in key]}, test keyboard is {[want[k] for k in key]}")
        print(f"OK: test keyboard {want['type_number']} rev {want['revision']} serial {want['serial']} "
              f"(app {got['app_version']}, boot {got['boot_version']})")
        return
    if "--json" in sys.argv:
        print(json.dumps(out, indent=2))
    else:
        for i in out:
            print(f"{i['type_number']} rev {i['revision']}  serial {i['serial']!r}  app {i['app_version']}  "
                  f"boot {i['boot_version']}  state {i['running_state']}  ({i['usb']['hid_path']})")
    if not out:
        print("no HHKB Hybrid on USB", file=sys.stderr)


if __name__ == "__main__":
    main()
