#!/usr/bin/env python3
"""Capture raw input reports from the HHKB's keyboard (0) and Multi-Media (1) interfaces. Read-only.
    uv run --no-project --with 'hidapi==0.14.0.post4' python tools/capture_reports.py [seconds] > out.txt"""
import sys
import time

import hid

secs = float(sys.argv[1]) if len(sys.argv) > 1 else 30
hs = []
for d in hid.enumerate(0x04FE, 0x0022):
    if d["interface_number"] in (0, 1) and (d["interface_number"], d["path"]) not in [(i, p) for i, p, _ in hs]:
        h = hid.device()
        try:
            h.open_path(d["path"])
            h.set_nonblocking(True)
            hs.append((d["interface_number"], d["path"], h))
        except OSError as e:
            print(f"# interface {d['interface_number']}: {e}", flush=True)
print(f"# capturing {secs:.0f} s on interfaces {[i for i, _, _ in hs]}", flush=True)
t0 = time.time()
while time.time() - t0 < secs:
    got = False
    for i, _, h in hs:
        r = h.read(64)
        if r:
            got = True
            print(f"{time.time() - t0:7.3f} if{i} {bytes(r).hex(' ')}", flush=True)
    if not got:
        time.sleep(0.001)
