#!/usr/bin/env python3
"""Hardware check of the keyboard side of bada-tide (docs/tide.md). Talks only tide (0xF1) on the vendor channel.
    uv run --no-project --with 'hidapi==0.14.0.post4' python tools/tide.py
hello, a few state renewals, then lets the lease expire and checks the keyboard forgot it."""
import sys
import time

import hid

d = [x for x in hid.enumerate(0x04FE, 0x0022) if x["usage_page"] == 0xFF00]
if len(d) != 1:
    sys.exit(f"expected one HHKB vendor interface, found {len(d)}")
h = hid.device()
h.open_path(d[0]["path"])


def q(sub, *data):
    req = bytes([0xAA, 0xAA, 0xF1, sub, len(data), *data])
    h.write(b"\0" + req + bytes(64 - len(req)))
    r = bytes(h.read(64, 1000))
    assert r[:3] == bytes.fromhex("5555f1") and r[4] == sub, r[:8].hex()
    return r[3], r[6:6 + r[5]]


def status():
    st, r = q(0x03)
    return {"active": r[0], "remaining_ms": r[1] | r[2] << 8, "mode": r[3], "profile": r[4], "caps": r[5]}


ok = True
def check(c, msg):
    global ok
    ok &= bool(c)
    print(("ok    " if c else "FAIL  ") + msg)

check(status()["active"] in (0, 1), f"status answers: {status()}")
st, r = q(0x01, 1, 0)
check(st == 0 and r[0] == 1, f"hello: v{r[0]}.{r[1]}, features {r[2]:#04x}, lease {r[3] | r[4] << 8} ms")
for i in range(4):
    st, r = q(0x02, 1, 2, 1)
    check(st == 0, f"state henkan/profile 2/caps on, renewal {i + 1}: remaining {r[3] | r[4] << 8} ms")
    time.sleep(1)
s = status()
check(s["active"] and (s["mode"], s["profile"], s["caps"]) == (1, 2, 1), f"held after 4 s of renewals: {s}")
time.sleep(3.3)
s = status()
check(not s["active"] and (s["mode"], s["profile"], s["caps"]) == (0, 255, 0), f"3.3 s without renewal: expired and forgotten: {s}")
st, _ = q(0x02, 1, 0, 0)
check(st == 2, "state after expiry needs a new hello (status 2)")
print("all ok" if ok else "FAILED")
sys.exit(0 if ok else 1)
