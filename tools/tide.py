#!/usr/bin/env python3
"""Hardware check of the keyboard side of bada-tide (docs/tide.md). Talks only tide (0xF1) on the vendor channel.
    uv run --no-project --with 'hidapi==0.14.0.post4' python tools/tide.py            lease check
    uv run --no-project --with 'hidapi==0.14.0.post4' python tools/tide.py --events   hold a lease, print key events
    ... tools/tide.py --events --take   the same, taking all language keys (they don't reach the OS meanwhile)
The lease check: hello, a few state renewals, then lets the lease expire and checks the keyboard forgot it."""
import sys
import time

import hid

d = [x for x in hid.enumerate(0x04FE, 0x0022) if x["usage_page"] == 0xFF00]
if len(d) != 1:
    sys.exit(f"expected one HHKB vendor interface, found {len(d)}")
h = hid.device()
h.open_path(d[0]["path"])


EVENTS = []
NAMES = {0x35: "半角/全角", 0x8B: "無変換", 0x8A: "変換", 0x88: "カタカナ", 0x91: "英数", 0x90: "かな", 0x39: "Caps Lock"}
MODS = ["LCtrl", "LShift", "LOpt", "LCmd", "RCtrl", "RShift", "ROpt", "RCmd"]


def show(e):
    mods = "+".join(m for i, m in enumerate(MODS) if e[8] >> i & 1)
    t = int.from_bytes(e[10:14], "little")
    print(f"  {'down' if e[7] else 'up  '} {NAMES.get(e[6], hex(e[6])):10} mods {mods or '-':14} seq {e[9]:3} "
          f"t {t} ms{'  (events were dropped before this one)' if e[14] & 1 else ''}", flush=True)


def q(sub, *data):
    req = bytes([0xAA, 0xAA, 0xF1, sub, len(data), *data])
    h.write(b"\0" + req + bytes(64 - len(req)))
    while True:
        r = bytes(h.read(64, 1000))
        assert r[:3] == bytes.fromhex("5555f1"), r[:8].hex()
        if r[4] == 0x10:  # a key event that arrived first
            EVENTS.append(r)
            show(r)
            continue
        assert r[4] == sub, r[:8].hex()
        return r[3], r[6:6 + r[5]]


if "--events" in sys.argv:
    secs = 60
    st, r = q(0x01, 1, 0)
    if st == 4:
        sys.exit("blocked: another program used the vendor channel in the last 10 s; try again")
    take = 0x7F if "--take" in sys.argv else 0
    print(f"lease held (v{r[0]}.{r[1]}, features {r[2]:#04x}), taking {'all language keys' if take else 'nothing'}; "
          f"press language keys for {secs} s, Ctrl-C to stop")
    end = time.time() + secs
    try:
        while time.time() < end:
            q(0x02, 0, 0xFF, 0, take)  # renew; events print as they arrive
            t = time.time() + 0.5
            while time.time() < t:
                e = bytes(h.read(64, 50))
                if e[:3] == bytes.fromhex("5555f1") and e[4] == 0x10:
                    EVENTS.append(e)
                    show(e)
    except KeyboardInterrupt:
        pass
    print(f"{len(EVENTS)} events; stopping (the lease runs out by itself within 3 s)")
    sys.exit(0)


def status():
    st, r = q(0x03)
    return {"active": r[0], "remaining_ms": r[1] | r[2] << 8, "mode": r[3], "profile": r[4], "caps": r[5], "take": r[6]}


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
