#!/usr/bin/env python3
"""Host tests for the ikarosu recovery image (no hardware involved).

  [1] replay: every captured tool request gets a reply with the header the tool accepted
  [2] real keyboard: replies match the real keyboard's (passthrough capture), field by field
  [3] update: reported version is older than A2.49; E0 hands off; E1-E3 are refused
  [4] fixed keymap: SetKeymap is acknowledged but GetKeymap keeps returning the built-in keymap
  [5] keymap: standard layer equals the keyboard's current Mac profile; Fn layer = spec
  [6] keymap: PFU bytes and the dmk keymap agree key by key
  [7] USB descriptors are byte-identical to the test keyboard's (reference/pd-kb820ws-a249-descriptors.json)
  [8] packed .hfb: CRCs valid, nRF section byte-identical to the official A2.49 (if built)
  [9] test keyboard: the image's 0x02 reply equals the unit's own (local/test-keyboard.json), version aside
"""
import json
import os
import pathlib
import re
import struct
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BUILD = ROOT / "build"
CLI = BUILD / "proto_cli"
KEYMAP_H = ROOT / "recovery/keyboard/keymap_generated.h"
USB_C = ROOT / "recovery/keyboard/modules/pfu/pfu_usb.c"
VENDOR = ROOT / "vendor/HHKB820_FW_JP_A249.hfb"
HFB = BUILD / "ikarosu-recovery-jis.hfb"
BANK2 = BUILD / "ikarosu-recovery-bank2.bin"
fails = []


def check(cond, msg):
    print(("  ok    " if cond else "  FAIL  ") + msg)
    if not cond:
        fails.append(msg)


class Proto:
    def __init__(self, env=None):
        BUILD.mkdir(exist_ok=True)
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-o", str(CLI), str(HERE / "proto_cli.c"),
                        str(ROOT / "recovery/keyboard/modules/pfu/pfu_proto.c")], check=True)
        self.p = subprocess.Popen([str(CLI)], env={**os.environ, **(env or {})}, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)

    def req(self, hexstr, dip=0x11):
        self.p.stdin.write(f"{dip:x} {hexstr}\n")
        self.p.stdin.flush()
        parts = self.p.stdout.readline().split()
        return int(parts[0]), [bytes.fromhex(x) for x in parts[1:]]


def captures():
    for f in sorted((HERE / "captures").glob("*.jsonl")):
        events = [json.loads(line) for line in f.read_text().splitlines() if line.strip()]
        yield f.name, events


def pairs(events):
    """(request, [replies]) for the vendor channel, both capture formats."""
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


def arr(text, name):
    m = re.search(name + r"\[\d*\] = \{(.*?)\};", text, re.S)
    body = re.sub(r"/\*.*?\*/", "", m.group(1), flags=re.S)
    return bytes(int(x, 0) for x in re.findall(r"0x[0-9A-Fa-f]+|\b\d+\b", body))


WRITES = (0x04, 0x07, 0x08, 0x86)


def test_replay(core):
    print("[1] replay of captured keymap-tool traffic")
    n = bad = 0
    for name, ev in captures():
        for req, reps in pairs(ev):
            if not reps or req[2] in (0xE1, 0xE2, 0xE3):  # update data goes to Bank 1, not the app
                continue
            _, ours = core.req(req.hex())
            n += 1
            exp = [r[:6] for r in reps]
            got = [r[:6] for r in ours]
            if req[2] in WRITES:  # ikarosu refuses settings writes: same header, status 1
                exp = [e[:3] + b"\x01" + bytes(2) for e in exp]
            if req[2] == 0x02:  # info length: virtual device sent 0x38, real one 0x39
                exp = [e[:5] for e in exp]
                got = [g[:5] for g in got]
            if exp != got:
                bad += 1
                if bad <= 5:
                    print(f"        {name}: req {req[:7].hex()} expected {[e.hex() for e in exp]} got {[g.hex() for g in got]}")
    check(n > 50 and bad == 0, f"{n} captured requests answered with the accepted reply header ({bad} mismatches)")


def test_real(core):
    print("[2] replies match the real keyboard (passthrough capture)")
    ev = dict(captures())["20261117-015018-passthrough.jsonl"]
    for req, reps in pairs(ev):
        cmd = req[2]
        if cmd not in (0x01, 0x02, 0x05, 0x06, 0x09):
            continue
        _, ours = core.req(req.hex(), dip=0x11)  # SW1 + SW5 ON, as on the captured keyboard
        real, mine = reps[0], ours[0]
        if cmd == 0x02:
            same = real[:30] == mine[:30] and real[54:] == mine[54:]
            check(same, f"0x02 identity/boot fields equal real (type {mine[6:16].decode()}, rev {mine[26:28].decode()})")
            check(mine[46:50] != real[46:50], f"0x02 app version differs on purpose: ours {mine[46:50].hex()} real {real[46:50].hex()}")
        else:
            check(real == mine, f"0x{cmd:02x} reply identical to real keyboard")


def test_update(core):
    print("[3] reported version and E0 handoff")
    _, (info,) = core.req("aaaa020000")
    ver = tuple(info[46:50])
    check(ver < (0x0A, 0x02, 0x04, 0x09), f"reported app version {info[46]:X}{info[47]:x}.{info[48]:x}{info[49]:x} < A2.49")
    act, (r,) = core.req("aaaae00000")
    check(act == 1 and r[:6] == bytes.fromhex("5555e0000000"), "E0 acked and requests the Bank 1 handoff")
    act, (r,) = core.req("aaaae00001ff")
    check(act == 0 and r[3] == 1, "E0 with a payload is refused (stock behaviour)")
    denied = Proto(env={"PROTO_E0_DENY": "1"})
    act, (r,) = denied.req("aaaae00000")
    check(act == 0 and r[:6] == bytes.fromhex("5555e0020000"), "E0 without the presence chord: status 2, no handoff")
    for c in ("e1", "e2", "e3", "e4", "e7", "d0"):
        act, (r,) = core.req(f"aaaa{c}0000")
        check(act == 0 and r[2] == int(c, 16) and r[3] == 1, f"{c.upper()} refused in the application")
    act, (r,) = core.req("aaaa5500")
    check(r[:4] == bytes.fromhex("55559901"), "unknown command answered 55 55 99 01 like stock")


def test_fixed_keymap(core, std):
    print("[4] keymap tool: writes refused, GetKeymap reports the banner")
    for req in ("aaaa86413b0100" + "04" * 57, "aaaa0400", "aaaa070001" + "01", "aaaa080001" + "3c"):
        _, (r,) = core.req(req)
        check(r[:4] == bytes.fromhex("5555") + bytes([int(req[4:6], 16), 1]), f"0x{req[4:6]} refused (status 1)")
    _, (r,) = core.req("aaaa01000101")
    check(r[:4] == bytes.fromhex("55550100"), "0x01 NotifyApplicationState still acknowledged")
    u = lambda t: [0x00 if c == "_" else 0x63 if c == "." else 0x62 if c == "0" else
                   0x59 + int(c) - 1 if c.isdigit() else 0x04 + ord(c) - 97 for c in t]
    want = bytearray(128)
    for first, text in ((68, "a2.00"), (53, "ikarosu"), (39, ".teammirae"), (19, ".com")):
        for i, v in enumerate(u(text)):
            want[first - i] = v
    for mode, fn in ((1, 0), (1, 1), (2, 0), (0x11, 0)):
        _, reps = core.req(f"aaaa870002{mode:02x}{fn:02x}")
        got = b"".join(r[6:6 + r[5]] for r in reps)
        check(got == bytes(want), f"GetKeymap mode {mode:#x} fn {fn}: the banner (1: a2.00 on keypad keys, Q: ikarosu, A: .teammirae, , . / ろ: .com)")


def test_keymap(std, fn):
    print("[5] keymap against the keyboard and archived-docs/20261202/keymap.md")
    ev = dict(captures())["20261117-015018-passthrough.jsonl"]
    real = {}
    for req, reps in pairs(ev):
        if req[2] == 0x87:
            real[(req[5], req[6])] = b"".join(r[6:6 + r[5]] for r in reps[:3])
    check(std == real[(1, 0)], "standard layer == the keyboard's current Mac profile (byte-exact)")
    diffs = {p: (fn[p], real[(1, 1)][p]) for p in range(128) if fn[p] != real[(1, 1)][p]}
    expected = {7, 9, 12, 46}  # user edits on the keyboard; the spec asks for stock Mac Fn here
    check(set(diffs) == expected, f"Fn layer differs from the keyboard only at {sorted(diffs)} (spec: stock Mac)")
    check((fn[69], fn[39], fn[38], fn[37], fn[36]) == (0x66, 0xE8, 0xE9, 0xEA, 0xEB), "Fn+Esc Power, Fn+A/S/D/F Vol-/Vol+/Mute/Eject")
    bottom = [std[p] for p in range(13, 0, -1)]
    check(bottom == [0x02, 0x35, 0xE2, 0xE3, 0x91, 0x2C, 0x90, 0xE7, 0xE6, 0x01, 0x50, 0x51, 0x4F],
          "bottom row: Fn 半角 LOpt LCmd 英数 Space かな RCmd ROpt Fn ← ↓ →")


def test_dmk_keymap(text, std, fn):
    print("[6] dmk keymap agrees with the PFU bytes")
    blocks = re.findall(r"const uint32_t keymap\[\]\[NUM_KEYS\] = \{\n(.*?)\n\};", text, re.S)
    check(len(blocks) == 2, "two keymaps: main (IKAROSU_BT_KEYS) and recovery (#else)")
    lay = lambda b: [[c.strip() for c in l.replace("\n", "").split(",") if c.strip()]
                     for l in re.findall(r"    \{\n(.*?)\n    \}", b, re.S)]
    main, rec = lay(blocks[0]), lay(blocks[-1])
    check(len(rec) == 2, "recovery: two dmk layers")
    m = json.loads((ROOT / "recovery/keymap/main-keymap.json").read_text())
    check(len(main) == len(m["keymap"]) == 4, "main: four layers, as recovery/keymap/main-keymap.json")
    ansi = {p: c for p, c in enumerate(m["keymap"][3]) if c != "0x0001"}
    check(m["keymap"][1][55] == "0x7E12" and ansi == {12: "0x0223", 13: "0x0031", 26: "0x021F", 27: "0x002F",
                                                      40: "0x0233", 41: "0x0030", 53: "0x0031"},
          "main: Fn+RShift = ANSI mode; layer 3 = ^ ¥ @ [ : ] ろ as US keys (docs/ansi-mode.md)")
    if len(main) == 3:
        kc = lambda v: ("K_TRNS" if v in (0, 1) else f"MO({v & 15})" if 0x5220 <= v <= 0x523F else
                        "IKAROSU_K_USB" if v == 0x7E11 else f"0x{v:04X}" if v >= 0x7E00 else None)
        bad = [(l, p, main[l][p], c) for l in range(3) for p, c in enumerate(m["keymap"][l])
               if kc(int(c, 16)) is not None and main[l][p] != kc(int(c, 16))]
        check(not bad, f"main keymap matches main-keymap.json (layers, transparency, BT keys) {bad[:3]}")
        bt = {(l, p): main[l][p] for l, p in [(1, 16), (1, 29), (2, 1), (2, 2), (2, 3), (2, 4), (2, 10)]}
        check(list(bt.values()) == ["0x7E0D", "MO(2)", "0x7E02", "0x7E03", "0x7E04", "0x7E05", "IKAROSU_K_USB"],
              f"main: Fn+Q BT Pair Last, Fn+LCtrl MO(2), Fn+Ctrl+1-4 BT Select 1-4, Fn+Ctrl+0 USB")
    layers = [",".join(l) for l in rec]
    ok = True
    special = {0x01: "MO(1)", 0x02: "MO(1)", 0xE8: "K_VOLD", 0xE9: "K_VOLU", 0xEA: "K_MUTE", 0xEB: "K_EJCT"}
    for li, (layer, pfu) in enumerate(zip(layers, (std, fn))):
        codes = [c.strip() for c in layer.split(",") if c.strip()]
        if len(codes) != 69:
            ok = False
            continue
        for p, code in enumerate(codes):
            v = pfu[69 - p]
            if li == 1 and (v == std[69 - p] and v not in (1, 2) or (v == 0 and 69 - p != 53)):
                want = "K_TRNS"
            elif v == 0:
                want = "IKAROSU_K_NOP"
            else:
                want = special.get(v, f"0x{v:02X}")
            if code != want:
                ok = False
                print(f"        layer {li} p {p} pos {69 - p}: {code} != {want}")
    check(ok, "all 2 x 69 keys consistent (physical index p = 69 - PFU position)")


def test_descriptors():
    print("[7] USB descriptors identical to the test keyboard's (A2.49, read 2026-11-27)")
    ref = json.loads((HERE / "reference/pd-kb820ws-a249-descriptors.json").read_text())
    src = USB_C.read_text()
    for ours, theirs in [("desc_device", "device"), ("desc_configuration", "configuration"),
                         ("hid_report0", "hid_report0"), ("hid_report1", "hid_report1"), ("hid_report2", "hid_report2")]:
        check(arr(src, ours) == bytes.fromhex(ref[theirs]), f"{ours} == test keyboard {theirs}")
    cfg = bytes.fromhex(ref["configuration"])
    eps = [cfg[i + 2] for i in range(len(cfg) - 6) if cfg[i] == 7 and cfg[i + 1] == 5]
    check(eps == [0x81, 0x82, 0x83, 0x04], f"endpoints {[hex(e) for e in eps]}")


def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0x8408 if crc & 1 else crc >> 1
    return crc


def test_hfb():
    print("[8] packed .hfb")
    if not (HFB.exists() and VENDOR.exists()):
        print("  skip  build/ikarosu-recovery-jis.hfb or vendor/HHKB820_FW_JP_A249.hfb missing")
        return
    h, v, app = HFB.read_bytes(), VENDOR.read_bytes(), BANK2.read_bytes()
    check(len(h) == len(v) == 282672, "container size 282,672")
    check(struct.unpack_from("<H", h, 0)[0] == crc16(h[2:]), "outer CRC valid")
    check(struct.unpack_from("<H", h, 2)[0] == crc16(h[4:0x10004]), "inner STM32 CRC valid")
    check(h[4:4 + len(app)] == app and set(h[4 + len(app):0x10004]) <= {0xFF}, "Bank 2 = our image, 0xFF padded")
    check(h[0x10004:-10] == v[0x10004:-10], "nRF section and model ID byte-identical to official A2.49")
    check(h[-16:-10] == b"AHJX01", "model ID AHJX01")


def test_unit():
    print("[9] identity of the test keyboard")
    unit_f = ROOT / "local/test-keyboard.json"
    if not unit_f.exists():
        print("  skip  local/test-keyboard.json missing")
        return
    u = json.loads(unit_f.read_text())
    real = bytes.fromhex(u["raw_0x02_at_scan"])
    core = Proto({"IKAROSU_TYPE": u["type_number"], "IKAROSU_REV": u["revision"], "IKAROSU_SERIAL": u["serial"]})
    _, (mine,) = core.req("aaaa020000")
    check(mine[:46] == real[:46] and mine[50:] == real[50:],
          f"0x02 equals the unit's ({u['type_number']} rev {u['revision']} serial {u['serial']}) except app version")
    if BANK2.exists():
        check(u["serial"].encode() in BANK2.read_bytes(), "built image carries the test keyboard's serial")
        hdr = (BUILD / "keyboard/ikarosu_unit.h").read_text()
        check("IKAROSU_HID_OVERRIDE" not in hdr and b"HHKB-Hybrid" in BANK2.read_bytes(),
              "default build keeps the stock PFU identity (no USB identity override)")


PFU = ROOT / "recovery/keyboard/modules/pfu"


def chacha20(key, nonce, data):
    """Reference ChaCha20 (RFC 8439), block counter from 0."""
    import struct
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


def test_remap_app():
    print("[13] remap app")
    check((ROOT / "remap-app/layout.json").read_bytes() == (ROOT / "recovery/keyboard/vial.json").read_bytes(),
          "remap-app/layout.json is the firmware's Vial definition (recovery/keymap/gen_vial_json.py writes both)")
    before = (ROOT / "remap-app/presets.json").read_text()
    subprocess.run([sys.executable, str(ROOT / "recovery/keymap/gen_presets.py")], check=True, capture_output=True)
    check((ROOT / "remap-app/presets.json").read_text() == before, "remap-app/presets.json is up to date (gen_presets.py)")
    check((ROOT / "remap-app/logo.svg").read_bytes() == (ROOT / "docs/logo/ikarosu-icon.svg").read_bytes(),
          "remap-app/logo.svg is docs/logo/ikarosu-icon.svg")
    studio = json.loads((ROOT / "remap-app/studio-layout.json").read_text())
    check(studio["vendorId"] == "0x1209" and studio["productId"] == "0x494C" and studio["matrix"] == {"rows": 8, "cols": 15}
          and len(studio["customKeycodes"]) == 52,
          "remap-app/studio-layout.json is ikarosu-studio's Vial definition (docs/spec/vial.json there)")
    devices = (ROOT / "remap-app/devices.js").read_text()
    rcs = [k for row in studio["layouts"]["keymap"] for k in row if isinstance(k, str) and k]
    check(all(f'"{rc}":' in devices for rc in rcs), "remap-app/devices.js names every Studio key")
    rc1 = json.loads((ROOT / "remap-app/rc1-layout.json").read_text())
    check(rc1["vendorId"] == "0x0853" and rc1["productId"] == "0x031A" and rc1["matrix"] == {"rows": 8, "cols": 16},
          "remap-app/rc1-layout.json is ikarosu-rc1's Vial definition (firmware/vial/vial.json there)")
    rcs = [k for row in rc1["layouts"]["keymap"] for k in row if isinstance(k, str) and k]
    check(len(rcs) == 82 and all(f'"{rc}":' in devices for rc in rcs), "remap-app/devices.js names every RC1 key")


def test_crypto():
    print("[10] crypto (SHA-256, HMAC-SHA-256, ChaCha20) against the references")
    import hashlib
    import hmac
    src = BUILD / "crypto_cli.c"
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
    exe = BUILD / "crypto_cli"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", f"-I{PFU}",
                    "-o", str(exe), str(src), str(PFU / "ikarosu_crypto.c")], check=True)
    sha, mac, cc = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.split()
    check(sha == hashlib.sha256(b"abc").hexdigest(), "SHA-256('abc') matches")
    check(mac == hmac.new(bytes(range(32)), b"tide-auth" + bytes(7), hashlib.sha256).hexdigest(),
          "HMAC-SHA-256 over three parts matches")
    check(cc == chacha20(bytes(range(32)), bytes.fromhex("000000090000004a00000000"), bytes(100)).hex(),
          "ChaCha20 (two blocks) matches the reference")
    rfc = chacha20(bytes(range(32)), bytes.fromhex("000000090000004a00000000"), bytes(128))[64:80].hex()
    check(rfc == "10f1e7e4d13b5915500fdd1fa32071c4", "reference ChaCha20 matches RFC 8439 2.3.2 (block 1)")


def test_presence():
    print("[11] presence chord (A S D F held 2 s, nothing else)")
    exe = BUILD / "presence_cli"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-o", str(exe),
                    str(HERE / "presence_cli.c"), str(PFU / "ikarosu_presence.c")], check=True)
    p = subprocess.Popen([str(exe)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)

    def c(line):
        p.stdin.write(line + "\n")
        p.stdin.flush()
        return p.stdout.readline().strip()

    E0, PAIR, VIAL = 1, 2, 3
    chord = lambda t, on: [c(f"k {t} {pos} {int(on)}") for pos in (30, 31, 32, 33)]
    check(c("q 1000 1 0") == "0" and c("l 1000") == "4", "E0 without the chord: refused, waits (LED: slow blink)")
    chord(1100, True)
    check(c("l 2000") == "1" and c("q 2000 1 0") == "0", "chord held 0.9 s: not yet")
    check(c("l 3200") == "2", "held 2 s: the pending E0 is granted (LED: fast blink)")
    check(c("q 3300 1 0") == "1" and c("q 3301 1 0") == "0", "E0 sent again: allowed once, then refused again")
    chord(3400, False)
    c("q 20000 2 7")
    chord(20100, True)
    c("k 20200 50 1")  # another key joins the chord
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
    check(c("l 142100") == "0", "a request older than 15 s is gone: chord grants nothing")
    p.stdin.close()
    p.wait()


def test_tide():
    print("[12] bada-tide v2 (paired sessions, fake clock)")
    import hashlib
    import hmac
    import struct
    cli = BUILD / "tide_cli"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-o", str(cli),
                    str(HERE / "tide_cli.c"), str(PFU / "ikarosu_tide.c"), str(PFU / "ikarosu_crypto.c")], check=True)
    p = subprocess.Popen([str(cli)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)

    def cmd(line):
        p.stdin.write(line + "\n")
        p.stdin.flush()
        return p.stdout.readline().split()

    def t(now, hexstr):
        k, *rest = cmd(f"r {now} {hexstr}")
        return int(k), bytes.fromhex(rest[0]) if rest else b""

    H = lambda key, *parts: hmac.new(key, b"".join(parts), hashlib.sha256).digest()
    K = bytes(range(100, 132))
    pair = lambda key: "aaaaf12020" + key.hex()

    k, r = t(0, "aaaa020000")
    check(k == 0, "other commands are not tide's")
    _, r = t(10, pair(K))
    check(r[3] == 5, "pair without the presence chord: status 5")
    cmd("p 20 1")
    _, r = t(20, pair(K))
    check(r[3] == 0 and r[6] == 0 and cmd("n 20")[0] == "1", "pair after the chord: stored in slot 0")
    _, r = t(21, pair(bytes(32)))
    check(r[3] == 3, "an all-zero key is refused")

    def hello(now, nh):
        _, r = t(now, "aaaaf10112" + "0200" + nh.hex())
        return r

    def auth(now, key, slot=0):
        nh = bytes([0xA0 + (now % 50)]) * 16
        r = hello(now, nh)
        nk = r[11:27]
        tag = H(key, b"tide-auth", nk, nh)[:16]
        _, a = t(now + 1, "aaaaf10211" + f"{slot:02x}" + tag.hex())
        return a, H(key, b"tide-mac", nk, nh), H(key, b"tide-enc", nk, nh), r

    r = hello(30, bytes(16))
    check(r[3] == 0 and r[5] == 25 and r[6:9] == bytes([2, 1, 0x71]), "hello: v2.1, features 0x71, 25 bytes")
    _, r = t(31, "aaaaf10112" + "0100" + "00" * 16)
    check(r[3] == 1, "hello for major 1: unsupported (v1 is gone)")
    _, r = t(32, "aaaaf10204" + "00010000")
    check(r[3] == 3 or r[3] == 1, "v1-style state is refused")
    a, kmac, kenc, _ = auth(40, bytes(32))
    check(a[3] == 6, "auth with the wrong key: status 6")
    _, a2 = t(42, "aaaaf10211" + "00" + "00" * 16)
    check(a2[3] == 2, "a second try on the same challenge: no challenge (one try per hello)")
    check(cmd("t 43 88")[0] == "0", "nothing taken without a session")
    a, kmac, kenc, _ = auth(50, K)
    check(a[3] == 0, "auth with the paired key: lease")

    def state(now, ctr, m, pr, c, take, key=None):
        body = struct.pack("<I", ctr) + bytes([m, pr, c, take])
        tag = H(key or kmac, b"\x03" + body)[:12]
        _, r = t(now, "aaaaf10314" + body.hex() + tag.hex())
        return r

    r = state(60, 1, 1, 0, 0, 0x08)
    plain = chacha20(kenc, b"R\0\0\0" + struct.pack("<I", 1) + bytes(4), r[6:12])
    check(r[3] == 0 and plain[:4] == bytes([1, 0, 0, 8]), "state with a valid tag: ok, reply decrypts")
    check(r[6:10] != bytes([1, 0, 0, 8]), "the state reply is not plaintext")
    check(cmd("t 61 88")[0] == "1" and cmd("t 61 90")[0] == "0", "take = カタカナ: taken, 英数 not")
    check(state(70, 1, 1, 0, 0, 8)[3] == 6, "replayed counter: refused")
    check(state(71, 2, 1, 0, 0, 8, key=bytes(32))[3] == 6, "forged tag: refused")
    check(state(72, 3, 2, 0, 0, 8)[3] == 3, "bad value with a valid tag: status 3")

    cmd("k 80 88 1 2")
    _, ev = cmd("e 80")
    ev = bytes.fromhex(ev)
    seq = struct.unpack("<I", ev[6:10])[0]
    dec = chacha20(kenc, b"E\0\0\0" + ev[6:10] + bytes(4), ev[10:18])
    check(ev[:6] == bytes.fromhex("5555f100100c") and seq == 0 and dec[:3] == bytes([0x88, 1, 2]),
          "key event: seq 0, decrypts to カタカナ down with mods 02")
    check(ev[10:13] != bytes([0x88, 1, 2]), "the key event is not plaintext")
    cmd("k 81 4 1 0")
    check(cmd("e 81")[0] == "0", "non-language keys never produce events")

    r = hello(90, bytes([0x55]) * 16)
    check(state(91, 4, 0, 0, 0, 8)[3] == 0, "someone else's hello doesn't end the running session")
    cmd("o 100")
    check(state(101, 5, 0, 0, 0, 8)[3] == 2, "backstop: another vendor command ends the session")
    check(hello(102, bytes(16))[3] == 4, "and blocks hello for 10 s")
    a, kmac, kenc, _ = auth(10200, K)
    check(a[3] == 0, "after the block: a new session")
    check(cmd("t 13300 88")[0] == "0", "lease expired after 3 s without state: nothing taken")
    cmd("f 13400 1")
    check(hello(13401, bytes(16))[3] == 4, "refused (ANSI mode / Bluetooth output): hello answers 4")
    cmd("f 13402 0")
    a, kmac, kenc, _ = auth(13500, K)
    check(a[3] == 0 and state(13502, 1, 0, 0, 0, 0x7F)[3] == 0, "after refusal: session again, take all")
    check(cmd("t 13502 39")[0] == "1", "Caps Lock taken")
    check(cmd(f"t {13502 + 0x80000100} 39")[0] == "0", "an old lease doesn't come back when the clock wraps")
    _, r = t(20000, "aaaaf121ff")
    check(r[3] == 3, "a length beyond the report: status 3")
    _, r = t(20001, "aaaaf12100")
    check(r[3] == 5, "unpair all without the chord: status 5")
    cmd("p 20002 1")
    _, r = t(20002, "aaaaf12100")
    check(r[3] == 0 and cmd("n 20002")[0] == "0", "unpair all after the chord: slots erased")
    a, _, _, _ = auth(20100, K)
    check(a[3] == 6, "the old key no longer authenticates")

    # unpair one (0x22): the slot's key proves the right to erase it; no chord
    K2, K3 = bytes(range(140, 172)), bytes(range(180, 212))
    cmd("p 30000 1")
    _, r = t(30000, pair(K))
    cmd("p 30001 1")
    _, r2 = t(30001, pair(K2))
    check(r[6] == 0 and r2[6] == 1 and cmd("n 30001")[0] == "2", "two computers paired: slots 0 and 1")

    def unpair(now, key, slot):
        nh = bytes([0xC0 + (now % 50)]) * 16
        nk = hello(now, nh)[11:27]
        _, u = t(now + 1, "aaaaf12211" + f"{slot:02x}" + H(key, b"tide-unpair", nk, nh)[:16].hex())
        return u

    _, u = t(30010, "aaaaf12211" + "00" * 17)
    check(u[3] == 2 and u[4] == 0x22, "unpair one without a challenge: status 2")
    check(unpair(30020, K2, 0)[3] == 6, "unpair one with another slot's key: refused")
    check(unpair(30030, bytes(32), 0)[3] == 6 and cmd("n 30031")[0] == "2", "a wrong tag erases nothing")
    nh = bytes([0xD0]) * 16
    nk = hello(30040, nh)[11:27]
    _, u = t(30041, "aaaaf10211" + "00" + H(K, b"tide-unpair", nk, nh)[:16].hex())
    check(u[3] == 6, "an unpair tag doesn't authenticate a session")
    a, kmac, kenc, _ = auth(30050, K2, slot=1)
    check(a[3] == 0 and state(30052, 1, 0, 0, 0, 8)[3] == 0, "slot 1 holds a lease")
    u = unpair(30060, K2, 1)
    check(u[3] == 0 and u[4] == 0x22 and cmd("n 30061")[0] == "1", "unpair one: slot 1 erased, slot 0 kept")
    check(state(30062, 2, 0, 0, 0, 8)[3] == 2, "and its lease ended")
    check(unpair(30070, K2, 1)[3] == 6, "unpair one again: nothing left to erase (6)")
    check(auth(30080, K)[0][3] == 0, "the other computer still authenticates")
    cmd("p 30090 1")
    _, r = t(30090, pair(K3))
    check(r[3] == 0 and r[6] == 1, "pairing again reuses the freed slot 1")
    p.stdin.close()
    p.wait()


def main():
    core = Proto()
    text = KEYMAP_H.read_text()
    std, fn = arr(text, "ikarosu_pfu_standard"), arr(text, "ikarosu_pfu_fn")
    test_replay(core)
    test_real(core)
    test_update(core)
    test_fixed_keymap(core, std)
    test_keymap(std, fn)
    test_dmk_keymap(text, std, fn)
    test_descriptors()
    test_hfb()
    test_unit()
    test_remap_app()
    test_crypto()
    test_presence()
    test_tide()
    print()
    if fails:
        print(f"{len(fails)} FAILURE(S)")
        sys.exit(1)
    print("all tests passed")


if __name__ == "__main__":
    main()
