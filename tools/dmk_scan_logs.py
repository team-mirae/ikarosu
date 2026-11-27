#!/usr/bin/env python3
"""Record dmk's [SCAN]/[RATE] console logs for the maintainer's four configurations (aroum/dmk#21).

Sets values over VIA (dmk cafe:4014, channel 0): Polling Rate Diagnostics (24) on, scan rate (13) = 1000 Hz,
then for each SOF phase lock (61) x Rapid Trigger (3) combination waits SETTLE s and records RECORD s of the
debug console (usage page 0xFF31) to dumps/dmk-scan/<sof>-<rt>.log. Restores RT and SOF to off at the end.
"""
import os
import sys
import time

import hid

VID, PID = 0xCAFE, 0x4014
SETTLE, RECORD = float(os.environ.get("SETTLE", 10)), float(os.environ.get("RECORD", 60))
OUT = os.environ.get("OUT") or os.path.join(os.path.dirname(__file__), "..", "dumps", "dmk-scan")


def open_iface(page, usage):
    d = [x for x in hid.enumerate(VID, PID) if x["usage_page"] == page and x["usage"] == usage]
    if len(d) != 1:
        sys.exit(f"expected one {page:#06x}/{usage:#x} interface on {VID:04x}:{PID:04x}, found {len(d)}")
    h = hid.device()
    h.open_path(d[0]["path"])
    return h


via, con = open_iface(0xFF60, 0x61), open_iface(0xFF31, 0x74)
con.set_nonblocking(True)


def cmd(*b):
    via.write(b"\0" + bytes(b) + bytes(32 - len(b)))
    t = time.time()
    while time.time() - t < 1:
        r = bytes(via.read(32, 200))
        if r and r[0] == b[0]:
            return r
    raise TimeoutError(hex(b[0]))


def setv(vid, val):
    cmd(0x07, 0, vid, val)
    got = cmd(0x08, 0, vid)[3]
    if got != val:
        print(f"  warning: value {vid} reads {got}, wanted {val}")


def drain():
    while con.read(64):
        pass


def record(path, seconds):
    buf, t = b"", time.time()
    while time.time() - t < seconds:
        r = bytes(con.read(64))
        if r:
            buf += r.rstrip(b"\0")
        else:
            time.sleep(0.005)
    text = buf.decode("utf-8", "replace")
    open(path, "w").write(text)
    return text


os.makedirs(OUT, exist_ok=True)
setv(24, 1)  # Polling Rate Diagnostics
setv(13, 4)  # 1000 Hz
for sof in (1, 0):
    for rt in (0, 1):
        setv(61, sof)
        setv(3, rt)
        name = f"sof-{'on' if sof else 'off'}_rt-{'on' if rt else 'off'}"
        print(f"{name}: settle {SETTLE:.0f} s, record {RECORD:.0f} s", flush=True)
        time.sleep(SETTLE)
        drain()
        text = record(os.path.join(OUT, name + ".log"), RECORD)
        scan = [l for l in text.splitlines() if "[SCAN]" in l]
        print(f"  {len(text.splitlines())} lines, {len(scan)} [SCAN]; last: {scan[-1] if scan else '-'}", flush=True)
setv(3, 0)
setv(61, 0)
print("done; RT off, SOF lock off")
