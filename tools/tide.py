#!/usr/bin/env python3
"""Hardware check of the keyboard side of bada-tide v2 (docs/tide.md). Talks only tide (0xF1) on the vendor channel.
    uv run --no-project --with 'hidapi==0.14.0.post4' python tools/tide.py --pair     pair (hold A S D F 2 s)
    uv run --no-project --with 'hidapi==0.14.0.post4' python tools/tide.py            session + lease check
    ... tools/tide.py --events            hold a lease, print decrypted key events (Ctrl+C to stop)
    ... tools/tide.py --events --take     the same, taking all language keys (they don't reach the OS meanwhile)
    ... tools/tide.py --forget            erase only this test key's slot (v2.1, no chord) and the key file
    ... tools/tide.py --unpair            erase every pairing on the keyboard (hold A S D F 2 s)
The pairing key is kept in local/tide-test-key.bin (gitignored). It is a test key: bada pairs with its own."""
import hashlib
import hmac
import os
import pathlib
import struct
import sys
import time

import hid

KEYFILE = pathlib.Path(__file__).resolve().parents[1] / "local/tide-test-key.bin"
NAMES = {0x35: "半角/全角", 0x8B: "無変換", 0x8A: "変換", 0x88: "カタカナ", 0x91: "英数", 0x90: "かな", 0x39: "Caps Lock"}
STATUS = {0: "ok", 1: "unsupported", 2: "no session", 3: "bad value", 4: "blocked", 5: "presence chord needed",
          6: "authentication failed"}


def chacha20(key, nonce, data):
    out = bytearray()
    for blk in range((len(data) + 63) // 64):
        s = [0x61707865, 0x3320646E, 0x79622D32, 0x6B206574, *struct.unpack("<8I", key), blk,
             *struct.unpack("<3I", nonce)]
        x = s[:]

        def r(v, n):
            return ((v << n) | (v >> (32 - n))) & 0xFFFFFFFF

        def q(a, b, c, d):
            x[a] = (x[a] + x[b]) & 0xFFFFFFFF; x[d] = r(x[d] ^ x[a], 16)
            x[c] = (x[c] + x[d]) & 0xFFFFFFFF; x[b] = r(x[b] ^ x[c], 12)
            x[a] = (x[a] + x[b]) & 0xFFFFFFFF; x[d] = r(x[d] ^ x[a], 8)
            x[c] = (x[c] + x[d]) & 0xFFFFFFFF; x[b] = r(x[b] ^ x[c], 7)
        for _ in range(10):
            q(0, 4, 8, 12); q(1, 5, 9, 13); q(2, 6, 10, 14); q(3, 7, 11, 15)
            q(0, 5, 10, 15); q(1, 6, 11, 12); q(2, 7, 8, 13); q(3, 4, 9, 14)
        out += struct.pack("<16I", *[(x[i] + s[i]) & 0xFFFFFFFF for i in range(16)])
    return bytes(a ^ b for a, b in zip(data, out))


def H(key, *parts):
    return hmac.new(key, b"".join(parts), hashlib.sha256).digest()


d = [x for x in hid.enumerate(0x04FE, 0x0022) if x["usage_page"] == 0xFF00]
if len(d) != 1:
    sys.exit(f"expected one HHKB vendor interface, found {len(d)}")
h = hid.device()
h.open_path(d[0]["path"])
EVENTS = []
S = {}


def handle_event(r):
    r = bytes(r)
    seq = struct.unpack("<I", r[6:10])[0]
    p = chacha20(S["kenc"], b"E\0\0\0" + r[6:10] + bytes(4), bytes(r[10:18]))
    t = struct.unpack("<I", p[3:7])[0]
    print(f"  event seq {seq}: {NAMES.get(p[0], hex(p[0]))} {'down' if p[1] else 'up'} mods {p[2]:02x} t {t} "
          f"{'(dropped before)' if p[7] else ''}")


def tide(sub, payload=b"", timeout=1.0):
    h.write(bytes([0, 0xAA, 0xAA, 0xF1, sub, len(payload)]) + payload + bytes(59 - len(payload)))
    end = time.time() + timeout
    while time.time() < end:
        r = h.read(64, 100)
        if not r or r[0] != 0x55 or r[2] != 0xF1:
            continue
        if r[4] == 0x10 and r[3] == 0:
            if "kenc" in S:
                handle_event(r)
            continue
        if r[4] == sub:
            return r
    sys.exit(f"no reply to tide 0x{sub:02x}")


def presence(sub, payload, what):
    print(f"{what}: hold A S D F (and nothing else) on the keyboard for 2 seconds")
    end = time.time() + 60
    while time.time() < end:
        r = tide(sub, payload)
        if r[3] != 5:
            return r
        time.sleep(0.5)
    sys.exit("not confirmed within 60 s")


if "--pair" in sys.argv:
    key = os.urandom(32)
    r = presence(0x20, key, "pairing")
    if r[3]:
        sys.exit(f"pairing refused: {STATUS.get(r[3], r[3])}")
    KEYFILE.parent.mkdir(exist_ok=True)
    KEYFILE.write_bytes(bytes([r[6]]) + key)
    os.chmod(KEYFILE, 0o600)
    sys.exit(f"paired: slot {r[6]}, key saved in {KEYFILE}")
if "--unpair" in sys.argv:
    r = presence(0x21, b"", "unpair all")
    sys.exit("all pairings erased" if r[3] == 0 else f"refused: {STATUS.get(r[3], r[3])}")

if not KEYFILE.exists():
    sys.exit("not paired: run with --pair first")
blob = KEYFILE.read_bytes()
slot, key = blob[0], blob[1:33]
nh = os.urandom(16)
r = tide(0x01, bytes([2, 0]) + nh)
print(f"hello: {STATUS.get(r[3], r[3])}, v{r[6]}.{r[7]}, features {r[8]:#04x}")
if r[3]:
    sys.exit(1)
nk = bytes(r[11:27])
if bytes(r[27:31]) != nh[:4]:
    sys.exit("hello reply is for someone else's challenge: retry")
if "--forget" in sys.argv:
    if not r[8] & 0x40:
        sys.exit("this firmware has no unpair one (features bit 6)")
    r = tide(0x22, bytes([slot]) + H(key, b"tide-unpair", nk, nh)[:16])
    if r[3]:
        sys.exit(f"unpair one refused: {STATUS.get(r[3], r[3])}")
    KEYFILE.unlink()
    sys.exit(f"slot {slot} erased; {KEYFILE} removed")
r = tide(0x02, bytes([slot]) + H(key, b"tide-auth", nk, nh)[:16])
print(f"auth: {STATUS.get(r[3], r[3])}")
if r[3]:
    sys.exit(1)
S["kmac"], S["kenc"] = H(key, b"tide-mac", nk, nh), H(key, b"tide-enc", nk, nh)
ctr = 0
take = 0x7F if "--take" in sys.argv else 0


def state():
    global ctr
    ctr += 1
    body = struct.pack("<I", ctr) + bytes([0, 0xFF, 0, take])
    r = tide(0x03, body + H(S["kmac"], b"\x03" + body)[:12])
    if r[3]:
        sys.exit(f"state: {STATUS.get(r[3], r[3])}")
    p = chacha20(S["kenc"], b"R\0\0\0" + struct.pack("<I", ctr) + bytes(4), bytes(r[6:12]))
    return p


p = state()
print(f"state: mode {p[0]} profile {p[1]:#04x} caps {p[2]} take {p[3]:#04x}, lease {struct.unpack('<H', p[4:6])[0]} ms")
if "--events" in sys.argv:
    print("press language keys; Ctrl+C to stop")
    try:
        while True:
            state()
            end = time.time() + 1
            while time.time() < end:
                r = h.read(64, 100)
                if r and r[0] == 0x55 and r[2] == 0xF1 and r[4] == 0x10:
                    handle_event(r)
    except KeyboardInterrupt:
        pass
else:
    for _ in range(3):
        time.sleep(1)
        state()
    print("renewed 3 times; letting the lease expire")
    time.sleep(3.5)
    body = struct.pack("<I", ctr + 1) + bytes([0, 0xFF, 0, 0])
    r = tide(0x03, body + H(S["kmac"], b"\x03" + body)[:12])
    print(f"after expiry: {STATUS.get(r[3], r[3])} (expected: no session)")
