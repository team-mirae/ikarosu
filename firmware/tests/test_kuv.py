#!/usr/bin/env python3
"""Host tests for firmware/keys, firmware/usb and firmware/vial (no hardware).

  [A] C harness (tests/host_kuv_test.c), main and recovery, with ASan/UBSan:
      keys.md 13 K-vectors, tasks.md row events, usb.md 15 report formatting / consumer / pipeline,
      vial.md 11 request/response vectors with the unlock and conflict sequences, indicators.md 9,
      eeprom.md keymap-slot vectors (checksums, slot choice, save, power loss, retry) and tide slots,
      the PFU channel and the E0 handoff (EEPROM words, order, interrupts, timing, refusals)
  [B] descriptors (usb.md 4 bytes and 15 hashes), strings, manifest; recovery = the stock A2.49 capture
  [C] Vial translation tables against vial.md 5.4's SHA-256 hashes; Vial definition (vial.md 8)
  [D] default keymaps (keys.md 11.1 hash, 11.2 changes), key index table against main-keymap.json
  [E] ported from recovery/tests (ours): PFU protocol replay/real/update/keymap-tool [1]-[4], crypto [10],
      presence chord [11], bada-tide v2 [12], against firmware/usb and firmware/keys copies
  [F] built images, if present (firmware/build or a given directory): USB handler, E0 constants, manifest

Usage: python3 firmware/tests/test_kuv.py [build-dir-with-ikarosu-fw.elf]
"""
import hashlib
import hmac
import json
import lzma
import os
import pathlib
import struct
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
FW = HERE.parent
ROOT = FW.parent
REC = ROOT / "recovery/tests"
fails = []


def check(cond, msg):
    print(("  ok    " if cond else "  FAIL  ") + msg)
    if not cond:
        fails.append(msg)


CC = os.environ.get("CC", "cc")
CFLAGS = ["-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-deprecated-declarations",
          "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
KEYS = ["keys/keys.c", "keys/keymap.c", "keys/indicators.c", "keys/presence.c", "keys/output_weak.c",
        "keys/settings_weak.c"]
USB = ["usb/usb_descriptors.c", "usb/report_pipeline.c", "usb/pfu_channel.c", "usb/pfu_proto.c", "usb/pfu_diag.c",
       "usb/eeprom_word.c"]
MAIN_ONLY = ["keys/ansi.c", "keys/keymap_store.c", "vial/vial.c", "vial/vial_gate.c", "vial/vial_translate.c",
             "usb/ikarosu_tide.c", "usb/ikarosu_crypto.c"]


def build_harness(tmp, variant, unbound=False):
    gen = pathlib.Path(tmp) / ("gen-unbound" if unbound else "gen")
    gen.mkdir(exist_ok=True)
    if unbound:  # 1.1.0 on: no unit, the 0x02 identity comes from the EEPROM
        (gen / "ikarosu_unit.h").write_text('#define IKAROSU_UNIT_TYPE ""\n#define IKAROSU_UNIT_REVISION ""\n'
                                            '#define IKAROSU_UNIT_SERIAL ""\n')
    else:
        (gen / "ikarosu_unit.h").write_text('#define IKAROSU_UNIT_TYPE "PD-KB820BS"\n#define IKAROSU_UNIT_REVISION "A7"\n'
                                            '#define IKAROSU_UNIT_SERIAL ""\n')
    exe = pathlib.Path(tmp) / f"kuv_{variant}{'_unbound' if unbound else ''}"
    srcs = ["tests/host_kuv_test.c", *KEYS, *USB] + (MAIN_ONLY if variant == "main" else [])
    define = "-DIKAROSU_VARIANT_MAIN=1" if variant == "main" else "-DIKAROSU_VARIANT_RECOVERY=1"
    cmd = [CC, *CFLAGS, "-DKUV_HOST", "-DPLATFORM_HOST_MODEL", define, "-Ikeys", "-Iusb", "-Ivial", "-Iplatform",
           "-Itests", f"-I{gen}", *srcs, "-o", str(exe)]
    r = subprocess.run(cmd, cwd=FW, capture_output=True, text=True)
    if r.returncode:
        print(r.stdout + r.stderr)
        check(False, f"[A] {variant}: harness compiles")
        return None
    return exe


def test_harness(exe, variant):
    print(f"[A] C harness, {variant}")
    r = subprocess.run([str(exe)], capture_output=True, text=True)
    print(r.stdout.rstrip())
    check(r.returncode == 0, f"[A] {variant}: all harness tests pass")


# ---- [B] descriptors ----------------------------------------------------------------------------------

DEV_REC = "12 01 10 01 00 00 00 40 FE 04 22 00 01 00 01 02 00 01"
DEV_MAIN = "12 01 10 01 00 00 00 40 FE 04 22 00 01 00 01 02 03 01"
CFG_REC = """09 02 5B 00 03 01 00 A0 32 09 04 00 00 01 03 01 01 05 09 21 11 01 0F 01 22 41 00 07 05 81 03 08 00 01
09 04 01 00 01 03 00 00 06 09 21 11 01 00 01 22 8E 00 07 05 82 03 20 00 01 09 04 02 00 02 03 00 00 00
09 21 11 01 00 01 22 22 00 07 05 83 03 40 00 01 07 05 04 03 40 00 01"""
CFG_MAIN_TAIL = """09 04 03 00 02 03 00 00 00 09 21 11 01 00 01 22 22 00 07 05 85 03 20 00 01 07 05 06 03 40 00 01"""
REP0 = """05 01 09 06 A1 01 05 07 19 E0 29 E7 15 00 25 01 75 01 95 08 81 02 95 01 75 08 81 01
95 05 75 01 05 08 19 01 29 05 91 02 95 01 75 03 91 03 95 06 75 08 15 00 26 FF 00 05
07 19 00 2A FF 00 81 00 C0"""
REP1 = """05 01 05 0C 09 01 A1 01 85 01 15 00 25 01 75 01 95 08 09 6F 09 70 09 30 09 B7 09 E2
09 E9 09 EA 09 B8 81 02 C0 05 01 09 06 A1 01 85 02 05 07 95 01 75 08 81 03 95 E8 75
01 15 00 25 01 05 07 19 00 29 E7 81 00 C0 05 01 05 0C 09 01 A1 01 85 03 15 00 25 01
95 08 75 01 0A 23 02 0A 8A 01 0A 92 01 0A 83 01 0A 94 01 0A 2A 02 09 CD 09 B6 81 02
C0 05 01 05 0C 09 01 A1 01 85 04 15 00 25 01 95 01 75 01 09 B5 81 02 95 07 75 01 81
01 C0"""
REP2 = """06 00 FF 09 01 A1 01 09 02 15 00 26 FF 00 75 08 95 40 81 02 09 03 15 00 26 FF 00 75 08
95 40 91 02 C0"""
REP3 = """06 60 FF 09 61 A1 01 09 62 15 00 26 FF 00 75 08 95 20 81 02 09 63 15 00 26 FF 00 75 08
95 20 91 02 C0"""
HASHES = {
    ("device", "recovery"): "844a39c9454dc5c733f9fda7ef2d87dd3eb62cbfcf0424ab1e16fa4db9ef4788",
    ("device", "main"): "6ab932cc742f57eee467184e8cc61b987a15082ee9b0d1f44a865a94e01bebe3",
    ("configuration", "recovery"): "848c3d5c73d36ada49d03976654410fad7651bf25a38d058bc14c4b98122a672",
    ("configuration", "main"): "281c9ff732097177aac7dbbefb1f47aa5329868576934589d2e574965be4e88e",
    ("report0", "recovery"): "84ea955d461489fa81142a00293f4c4897c74e39e157282d4eaae8dd8297e24a",
    ("report0", "main"): "84ea955d461489fa81142a00293f4c4897c74e39e157282d4eaae8dd8297e24a",
    ("report1", "recovery"): "9fabf07ab1654c46eb4387b0c933de1f3a92ab1744a1737f77ef213b8eb1e0cd",
    ("report1", "main"): "ea10d99e038592fb8b0da385d3e05a92c8fac90d716f771b300256a3130f58a6",
    ("report2", "recovery"): "23e33901919ad6b26a0321a9637b177734d7d7a40d6167fb37811fa2c7a017e7",
    ("report2", "main"): "23e33901919ad6b26a0321a9637b177734d7d7a40d6167fb37811fa2c7a017e7",
    ("report3", "main"): "976250e67f15ecdefe897bd45cff3f90a20dbd6af8ea47c0d124ea774000deb2",
}
STRINGS = {
    0: "04 03 09 04",
    1: "18 03 50 00 46 00 55 00 20 00 4C 00 69 00 6D 00 69 00 74 00 65 00 64 00",
    2: "18 03 48 00 48 00 4B 00 42 00 2D 00 48 00 79 00 62 00 72 00 69 00 64 00",
    3: "1C 03 76 00 69 00 61 00 6C 00 3A 00 66 00 36 00 34 00 63 00 32 00 62 00 33 00 63 00",
    5: "12 03 6B 00 65 00 79 00 62 00 6F 00 61 00 72 00 64 00",
    6: "18 03 4D 00 75 00 6C 00 74 00 69 00 2D 00 4D 00 65 00 64 00 69 00 61 00",
}


def hx(s):
    return bytes.fromhex(" ".join(s.split()))


def sha(b):
    return hashlib.sha256(b).hexdigest()


def test_descriptors(d, variant):
    print(f"[B] descriptors, {variant}")
    main = variant == "main"
    read = lambda n: (d / n).read_bytes()
    dev, cfg = read("device.bin"), read("configuration.bin")
    check(dev == hx(DEV_MAIN if main else DEV_REC), "device descriptor bytes (usb.md 4.1)")
    want_cfg = hx(CFG_REC)
    if main:
        want_cfg = want_cfg[:2] + bytes([0x7B, 0x00, 0x04]) + want_cfg[5:] + hx(CFG_MAIN_TAIL)
    check(cfg == want_cfg, f"configuration descriptor bytes, {len(cfg)} (usb.md 4.2)")
    rep1 = bytearray(hx(REP1))
    if main:
        rep1[68] = 0x02
    for i, want in enumerate([hx(REP0), bytes(rep1), hx(REP2), hx(REP3) if main else b"", b""]):
        check(read(f"report{i}.bin") == want, f"report descriptor interface {i} bytes (usb.md 4.3)")
    for (what, var), h in HASHES.items():
        if var == variant:
            check(sha(read(what + ".bin")) == h, f"SHA-256 {what} = usb.md 15")
    strings = {}
    for line in (d / "strings.txt").read_text().splitlines():
        i, _, data = line.partition(" ")
        strings[int(i)] = bytes.fromhex(data)
    for i in range(9):
        want = hx(STRINGS[i]) if i in STRINGS and (i != 3 or main) else b""
        check(strings[i] == want, f"string {i}: {'STALL' if not want else want[2:].decode('utf-16le')}")
    mf = read("manifest.bin")
    check(mf[:16] == b"IKAROSU-MANIFEST" and mf[16] == 1 and mf[17] == (0x02 if main else 0x00) and
          struct.unpack_from("<HHB", mf, 18) == (0x04FE, 0x0022, 0x0F), "manifest: magic, format 1, flags, IDs")
    eps = [cfg[i + 2] for i in range(len(cfg) - 6) if cfg[i] == 7 and cfg[i + 1] == 5]
    check(max(e & 0x0F for e in eps) == 6 if main else max(e & 0x0F for e in eps) == 4,
          f"endpoint numbers up to {'6' if main else '4'} (endpoint table 7, usb.md 5)")
    if not main:
        ref = json.loads((REC / "reference/pd-kb820ws-a249-descriptors.json").read_text())
        for ours, theirs in [("device.bin", "device"), ("configuration.bin", "configuration"),
                             ("report0.bin", "hid_report0"), ("report1.bin", "hid_report1"),
                             ("report2.bin", "hid_report2")]:
            check(read(ours) == bytes.fromhex(ref[theirs]), f"recovery {ours} == stock A2.49 capture {theirs}")


# ---- [C] Vial translation and definition ------------------------------------------------------------------

def test_vial_tables(d):
    print("[C] Vial translation and definition")
    st, rt = (d / "via_to_stored.bin").read_bytes(), (d / "round_trip.bin").read_bytes()
    check(len(st) == 262144 and sha(st) == "6f90838069b430ebc56235c4a1ede30657b5bc9298ec05eacf6ac32867026590",
          "VIA -> stored, 65,536 words: vial.md 5.4 hash")
    check(len(rt) == 131072 and sha(rt) == "caf48578359a08158cee1defd2017ff7a6680c87439be9e68931aab7cf72b902",
          "round trip, 65,536 words: vial.md 5.4 hash")
    hdr = (FW / "vial/vial_definition.h").read_text()
    body = hdr[hdr.index("VIAL_DEFINITION[VIAL_DEFINITION_SIZE] = {"):]
    body = body[body.index("{") + 1:body.index("}")]
    blob = bytes(int(x, 16) for x in body.replace(",", " ").split())
    check(len(blob) == 708 and sha(blob) == "fcdcef154221f3d18af32f825f932cf7f6cf6aeaea8ef6c9f07f009d1d809097",
          "definition: 708 bytes (LZMA 9e lc0 lp0 pb0, 2026-12-02; vial.md 8 had 738 with the defaults)")
    check(lzma.decompress(blob) == json.dumps(json.loads((ROOT / "recovery/keyboard/vial.json").read_text()),
                                              separators=(",", ":"), ensure_ascii=False).encode(),
          "definition decompresses to the compact JSON")
    compact = json.dumps(json.loads((ROOT / "recovery/keyboard/vial.json").read_text()), separators=(",", ":"),
                         ensure_ascii=False).encode()
    check(sha(compact) == "fd3da1485057b59ed4cbe11c048f1b0e170121ab3110a83da6b9e8e1d98b6b60",
          "vial.json's compact JSON is the one the definition was made from (regenerate if it changed)")
    check("0xF6, 0x8A, 0x27, 0x05, 0x97, 0xA8, 0xE1, 0x05" in hdr, "keyboard id F6 8A 27 05 97 A8 E1 05")


# ---- [D] default keymaps -------------------------------------------------------------------------------

def test_keymaps(dmain, drec):
    print("[D] default keymaps")
    km = (dmain / "keymap.bin").read_bytes()
    check(len(km) == 1104 and sha(km) == "2198d56fef838b774ba4b42370f403ebc37679ad96dcf4d6abaeb9c3d9d4ab1b",
          "main: 4 x 69 stored words, keys.md 11.1 hash")
    rec = (drec / "keymap.bin").read_bytes()
    w = lambda b, l, k: struct.unpack_from("<I", b, 4 * (l * 69 + k))[0]
    diffs = {(l, k) for l in range(2) for k in range(69) if w(rec, l, k) != w(km, l, k)}
    check(diffs == {(0, 63), (1, 16), (1, 25), (1, 29), (1, 55)}, "recovery = main layers 0-1 except keys.md 11.2")
    check(w(rec, 0, 63) == 0xE7 and w(rec, 1, 16) == 0x40000000 and w(rec, 1, 25) == 0x48 and w(rec, 1, 29) == 0
          and w(rec, 1, 55) == 0, "recovery: RGUI, no-op Fn+Q, Pause, transparent Ctrl/RShift")
    pos = json.loads((ROOT / "recovery/keymap/main-keymap.json").read_text())["positions"]
    mine = (dmain / "key_index.txt").read_text().split()
    check(mine == pos, "key index table = main-keymap.json positions (eeprom.md table)")


# ---- [E] ported from recovery/tests ------------------------------------------------------------------------

class Proto:
    def __init__(self, exe, env=None):
        self.p = subprocess.Popen([str(exe)], env={**os.environ, **(env or {})}, stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True, bufsize=1)

    def req(self, hexstr, dip=0x11):
        self.p.stdin.write(f"{dip:x} {hexstr}\n")
        self.p.stdin.flush()
        parts = self.p.stdout.readline().split()
        return int(parts[0]), [bytes.fromhex(x) for x in parts[1:]]


def cc(tmp, name, srcs, incs):
    exe = pathlib.Path(tmp) / name
    subprocess.run([CC, "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    *[f"-I{i}" for i in incs], "-o", str(exe), *[str(s) for s in srcs]], check=True)
    return exe


def captures():
    for f in sorted((REC / "captures").glob("*.jsonl")):
        yield f.name, [json.loads(line) for line in f.read_text().splitlines() if line.strip()]


def pairs(events):
    out, cur = [], None
    for e in events:
        if "hex" not in e:
            continue
        d = e["dir"]
        if (d == "out" and e.get("if") == 2) or d == "out->real":
            cur = (bytes.fromhex(e["hex"]), [])
            out.append(cur)
        elif cur and ((d == "in" and e.get("if") == 2) or d == "real->in"):
            cur[1].append(bytes.fromhex(e["hex"]))
    return out


def test_pfu(tmp):
    print("[E] PFU protocol (recovery/tests [1]-[4] on firmware/usb/pfu_proto.c)")
    exe = cc(tmp, "proto_cli", [HERE / "cli/proto_cli.c", FW / "usb/pfu_proto.c"], [FW / "usb"])
    core = Proto(exe)
    n = bad = 0
    for name, ev in captures():
        for req, reps in pairs(ev):
            if not reps or req[2] in (0xE1, 0xE2, 0xE3):
                continue
            _, ours = core.req(req.hex())
            n += 1
            exp, got = [r[:6] for r in reps], [r[:6] for r in ours]
            if req[2] in (0x04, 0x07, 0x08, 0x86):
                exp = [e[:3] + b"\x01" + bytes(2) for e in exp]
            if req[2] == 0x02:
                exp, got = [e[:5] for e in exp], [g[:5] for g in got]
            bad += exp != got
    check(n > 50 and bad == 0, f"[1] {n} captured requests answered with the accepted header ({bad} mismatches)")
    ev = dict(captures())["20261117-015018-passthrough.jsonl"]
    for req, reps in pairs(ev):
        cmd = req[2]
        if cmd not in (0x01, 0x02, 0x05, 0x06, 0x09):
            continue
        _, ours = core.req(req.hex(), dip=0x11)
        real, mine = reps[0], ours[0]
        if cmd == 0x02:
            check(real[:30] == mine[:30] and real[54:] == mine[54:], "[2] 0x02 identity/boot fields equal real")
        else:
            check(real == mine, f"[2] 0x{cmd:02x} reply identical to the real keyboard")
    for dip in (0x00, 0x02, 0x03, 0x3C):
        _, (r,) = core.req("aaaa050000", dip=dip)
        want = bytes([1, 0]) + bytes((dip >> i) & 1 for i in range(2, 6))
        check(r[6:12] == want, f"[2] 0x05 with switches 0x{dip:02x}: SW1/SW2 reported as Mac mode, SW3-SW6 as set")
    _, (info,) = core.req("aaaa020000")
    check(tuple(info[46:50]) < (0x0A, 0x02, 0x04, 0x09), "[3] reported version older than A2.49")
    act, (r,) = core.req("aaaae00000")
    check(act == 1 and r[:6] == bytes.fromhex("5555e0000000"), "[3] E0 acked and requests the Bank 1 handoff")
    act, (r,) = core.req("aaaae00001ff")
    check(act == 0 and r[3] == 1, "[3] E0 with a payload is refused")
    act, (r,) = Proto(exe, {"PROTO_E0_DENY": "1"}).req("aaaae00000")
    check(act == 0 and r[:6] == bytes.fromhex("5555e0020000"), "[3] E0 without the presence chord: status 2")
    for c in ("e1", "e2", "e3", "e4", "e7", "d0"):
        act, (r,) = core.req(f"aaaa{c}0000")
        check(act == 0 and r[2] == int(c, 16) and r[3] == 1, f"[3] {c.upper()} refused in the application")
    _, (r,) = core.req("aaaa5500")
    check(r[:4] == bytes.fromhex("55559901"), "[3] unknown command: 55 55 99 01")
    for req in ("aaaa86413b0100" + "04" * 57, "aaaa0400", "aaaa07000101", "aaaa0800013c"):
        _, (r,) = core.req(req)
        check(r[:4] == bytes.fromhex("5555") + bytes([int(req[4:6], 16), 1]), f"[4] 0x{req[4:6]} refused")
    u = lambda t: [0x00 if c == "_" else 0x63 if c == "." else 0x62 if c == "0" else
                   0x59 + int(c) - 1 if c.isdigit() else 0x04 + ord(c) - 97 for c in t]
    want = bytearray(128)
    for first, text in ((68, "1.0.0"), (53, "ikarosu"), (39, ".teammirae"), (19, ".com")):
        for i, v in enumerate(u(text)):
            want[first - i] = v
    _, reps = core.req("aaaa8700020100")
    check(b"".join(r[6:6 + r[5]] for r in reps) == bytes(want), "[4] GetKeymap reports the banner")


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


def test_crypto(tmp):
    print("[E] crypto (recovery/tests [10] on firmware/usb/ikarosu_crypto.c)")
    src = pathlib.Path(tmp) / "crypto_cli.c"
    src.write_text("""#include <stdio.h>
#include <string.h>
#include "ikarosu_crypto.h"
int main(void) { uint8_t k[32], o[32], n[12] = {0,0,0,9,0,0,0,0x4a,0,0,0,0}, b[100] = {0};
  for (int i = 0; i < 32; i++) k[i] = (uint8_t)i;
  ik_sha256_t s; ik_sha256_init(&s); ik_sha256_update(&s, (const uint8_t *)"abc", 3); ik_sha256_final(&s, o);
  for (int i = 0; i < 32; i++) printf("%02x", o[i]); printf(" ");
  ik_hmac(k, (const uint8_t *)"tide-", 5, (const uint8_t *)"auth", 4, b, 7, o);
  for (int i = 0; i < 32; i++) printf("%02x", o[i]); printf(" ");
  ik_chacha20_xor(k, n, b, 100); for (int i = 0; i < 100; i++) printf("%02x", b[i]); printf("\\n"); return 0; }
""")
    exe = cc(tmp, "crypto_cli", [src, FW / "usb/ikarosu_crypto.c"], [FW / "usb"])
    s, mac, c = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.split()
    check(s == hashlib.sha256(b"abc").hexdigest(), "SHA-256('abc')")
    check(mac == hmac.new(bytes(range(32)), b"tide-auth" + bytes(7), hashlib.sha256).hexdigest(), "HMAC-SHA-256")
    check(c == chacha20(bytes(range(32)), bytes.fromhex("000000090000004a00000000"), bytes(100)).hex(), "ChaCha20")


def test_presence(tmp):
    print("[E] presence chord (recovery/tests [11] on firmware/keys/presence.c)")
    exe = cc(tmp, "presence_cli", [HERE / "cli/presence_cli.c", FW / "keys/presence.c"], [FW / "keys"])
    p = subprocess.Popen([str(exe)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)

    def c(line):
        p.stdin.write(line + "\n")
        p.stdin.flush()
        return p.stdout.readline().strip()

    chord = lambda t, on: [c(f"k {t} {pos} {int(on)}") for pos in (30, 31, 32, 33)]
    check(c("q 1000 1 0") == "0" and c("l 1000") == "4", "E0 without the chord: refused, waits")
    chord(1100, True)
    check(c("l 2000") == "1" and c("q 2000 1 0") == "0", "chord held 0.9 s: not yet")
    check(c("l 3200") == "2", "held 2 s: the pending E0 is granted")
    check(c("q 3300 1 0") == "1" and c("q 3301 1 0") == "0", "E0 sent again: allowed once, then refused")
    chord(3400, False)
    c("q 20000 2 7")
    chord(20100, True)
    c("k 20200 50 1")
    check(c("l 23000") == "4", "a fifth key held: no chord")
    c("k 23100 50 0")
    check(c("l 25200") == "2" and c("q 25300 2 7") == "1", "back to exactly A S D F for 2 s: pairing granted")
    chord(25400, False)
    c("q 40000 2 7")
    check(c("q 40100 1 0") == "0" and c("l 40100") == "3", "a different request while one waits: conflict")
    chord(40200, True)
    check(c("l 42500") == "3" and c("q 42600 2 7") == "0", "the chord during a conflict grants nothing")
    chord(42700, False)
    c("q 60000 2 7")
    check(c("q 60100 2 8") == "0" and c("l 60100") == "3", "pairing with a different key meanwhile: conflict")
    c("q 80000 3 0")
    chord(80100, True)
    check(c("h 81100") == "1000", "unlock progress: ms held")
    c("l 82200")
    chord(82300, False)
    check(c("q 99999 3 0") == "0", "grant expires after 10 s")
    c("q 120000 1 0")
    chord(140000, True)
    check(c("l 142100") == "0", "a request older than 15 s is gone")
    p.stdin.close()
    p.wait()


def test_tide(tmp):
    print("[E] bada-tide v2 (recovery/tests [12] on firmware/usb/ikarosu_tide.c)")
    exe = cc(tmp, "tide_cli", [HERE / "cli/tide_cli.c", FW / "usb/ikarosu_tide.c", FW / "usb/ikarosu_crypto.c"],
             [FW / "usb"])
    p = subprocess.Popen([str(exe)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)

    def cmd(line):
        p.stdin.write(line + "\n")
        p.stdin.flush()
        return p.stdout.readline().split()

    def t(now, h):
        k, *rest = cmd(f"r {now} {h}")
        return int(k), bytes.fromhex(rest[0]) if rest else b""

    H = lambda key, *parts: hmac.new(key, b"".join(parts), hashlib.sha256).digest()
    K = bytes(range(100, 132))
    pair = lambda key: "aaaaf12020" + key.hex()
    k, _ = t(0, "aaaa020000")
    check(k == 0, "other commands are not tide's")
    _, r = t(10, pair(K))
    check(r[3] == 5, "pair without the chord: 5")
    cmd("p 20 1")
    _, r = t(20, pair(K))
    check(r[3] == 0 and r[6] == 0 and cmd("n 20")[0] == "1", "pair after the chord: slot 0")

    def hello(now, nh):
        return t(now, "aaaaf10112" + "0200" + nh.hex())[1]

    def auth(now, key, slot=0):
        nh = bytes([0xA0 + (now % 50)]) * 16
        r = hello(now, nh)
        nk = r[11:27]
        _, a = t(now + 1, "aaaaf10211" + f"{slot:02x}" + H(key, b"tide-auth", nk, nh)[:16].hex())
        return a, H(key, b"tide-mac", nk, nh), H(key, b"tide-enc", nk, nh)

    r = hello(30, bytes(16))
    check(r[3] == 0 and r[5] == 25 and r[6:9] == bytes([2, 1, 0x71]), "hello: v2.1, features 0x71")
    a, _, _ = auth(40, bytes(32))
    check(a[3] == 6, "auth with the wrong key: 6")
    a, kmac, kenc = auth(50, K)
    check(a[3] == 0, "auth with the paired key: lease")

    def state(now, ctr, m, pr, c, take, key=None):
        body = struct.pack("<I", ctr) + bytes([m, pr, c, take])
        return t(now, "aaaaf10314" + body.hex() + H(key or kmac, b"\x03" + body)[:12].hex())[1]

    r = state(60, 1, 1, 0, 0, 0x08)
    plain = chacha20(kenc, b"R\0\0\0" + struct.pack("<I", 1) + bytes(4), r[6:12])
    check(r[3] == 0 and plain[:4] == bytes([1, 0, 0, 8]), "state: ok, reply decrypts")
    check(cmd("t 61 88")[0] == "1" and cmd("t 61 90")[0] == "0", "take カタカナ")
    check(state(70, 1, 1, 0, 0, 8)[3] == 6, "replayed counter refused")
    cmd("k 80 88 1 2")
    _, ev = cmd("e 80")
    ev = bytes.fromhex(ev)
    dec = chacha20(kenc, b"E\0\0\0" + ev[6:10] + bytes(4), ev[10:18])
    check(ev[:6] == bytes.fromhex("5555f100100c") and dec[:3] == bytes([0x88, 1, 2]), "key event decrypts")
    # unpair one (bada's Forget): a fresh hello, then the tag for slot 0; no chord. The slot must be free after.
    nh = bytes([0x77]) * 16
    r = hello(90, nh)
    _, u = t(91, "aaaaf12211" + "00" + H(K, b"tide-unpair", r[11:27], nh)[:16].hex())
    check(u[3] == 0 and cmd("n 91")[0] == "0", f"unpair one: ok and slot 0 freed (status {u[3]}, slots {cmd('n 91')[0]})")
    cmd("p 92 1")
    _, r = t(92, pair(K))
    check(r[3] == 0 and r[6] == 0 and cmd("n 92")[0] == "1", "pair again after unpair one: slot 0")
    a, kmac, kenc = auth(95, K)
    cmd("o 100")
    check(state(101, 5, 0, 0, 0, 8)[3] == 2, "backstop: another vendor command ends the session")
    check(hello(102, bytes(16))[3] == 4, "and blocks hello for 10 s")
    cmd("f 13400 1")
    check(hello(13401, bytes(16))[3] == 4, "refused (ANSI / Bluetooth): hello 4")
    cmd("f 13402 0")
    cmd("p 20002 1")
    _, r = t(20002, "aaaaf12100")
    check(r[3] == 0 and cmd("n 20002")[0] == "0", "unpair all after the chord")
    p.stdin.close()
    p.wait()


# ---- [F] built images ---------------------------------------------------------------------------------------

def test_image(build):
    elf, bin_ = build / "ikarosu-fw.elf", build / "ikarosu-fw.bin"
    if not (elf.exists() and bin_.exists()):
        print(f"[F] skip: no image in {build}")
        return
    print(f"[F] image {bin_}")
    sys.path.insert(0, str(FW / "tools"))
    from elf32 import Elf32  # noqa: E402
    e = Elf32(str(elf))
    img = bin_.read_bytes()
    vec = struct.unpack_from("<48I", img, 0)
    default = e.symbol("Default_Handler")["value"]
    usb = e.symbol("USB_IRQHandler")
    check(usb and vec[47] == usb["value"] and vec[47] != default, "vector 47 (USB) is our USB_IRQHandler")
    words = set(struct.unpack_from(f"<{len(img) // 4}I", img[:len(img) // 4 * 4]))
    check({0x08080360, 0x08080370, 0x08081350, 0x89ABCDEF, 0x02030405} <= words,
          "E0 handoff: the three EEPROM addresses and the PEKEY pair are in the image")
    check(img.count(b"IKAROSU-MANIFEST") == 1, "manifest kept (exactly once)")
    main = b"vial:f64c2b3c" in img or bytes.fromhex("5D0000800000FFFFFFFF") in img
    check(img.count(bytes.fromhex(" ".join(DEV_MAIN.split() if main else DEV_REC.split()))) == 1,
          f"{'main' if main else 'recovery'} device descriptor in the image")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        dumps = {}
        for variant in ("main", "recovery"):
            exe = build_harness(tmp, variant)
            if not exe:
                continue
            test_harness(exe, variant)
            d = tmp / f"dump_{variant}"
            d.mkdir()
            subprocess.run([str(exe), "dump", str(d)], check=True)
            dumps[variant] = d
            test_descriptors(d, variant)
        exe = build_harness(tmp, "main", unbound=True)
        if exe:
            test_harness(exe, "main, unbound")
        if "main" in dumps:
            test_vial_tables(dumps["main"])
        if len(dumps) == 2:
            test_keymaps(dumps["main"], dumps["recovery"])
        test_pfu(tmp)
        test_crypto(tmp)
        test_presence(tmp)
        test_tide(tmp)
    test_image(pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else FW / "build")
    print()
    if fails:
        print(f"{len(fails)} FAILURE(S)")
        return 1
    print("all keys/usb/vial host tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
