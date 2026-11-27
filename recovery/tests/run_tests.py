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
    for first, text in ((68, "a2.00"), (53, "ikarosu"), (39, "please_use"), (25, "vial.rocks")):
        for i, v in enumerate(u(text)):
            want[first - i] = v
    for mode, fn in ((1, 0), (1, 1), (2, 0), (0x11, 0)):
        _, reps = core.req(f"aaaa870002{mode:02x}{fn:02x}")
        got = b"".join(r[6:6 + r[5]] for r in reps)
        check(got == bytes(want), f"GetKeymap mode {mode:#x} fn {fn}: the banner (1: a2.00 on keypad keys, Q: ikarosu, A: please use, ...ろ: vial.rocks)")


def test_keymap(std, fn):
    print("[5] keymap against the keyboard and docs/keymap.md")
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


def test_tide():
    print("[10] bada-tide (keyboard side, fake clock)")
    cli = BUILD / "tide_cli"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-o", str(cli), str(HERE / "tide_cli.c"),
                    str(ROOT / "recovery/keyboard/modules/pfu/ikarosu_tide.c")], check=True)
    p = subprocess.Popen([str(cli)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)

    def cmd(line):
        p.stdin.write(line + "\n")
        p.stdin.flush()
        return p.stdout.readline().split()

    def t(now, hexstr):
        k, *rest = cmd(f"r {now} {hexstr}")
        return int(k), bytes.fromhex(rest[0]) if rest else b""

    def ev(now):
        k, *rest = cmd(f"e {now}")
        return bytes.fromhex(rest[0]) if int(k) else None

    key = lambda now, u, e, m=0: cmd(f"k {now} {u:x} {e:x} {m:x}")
    hello, status = "aaaaf101020100", "aaaaf10300"
    state = lambda m, pr, c: f"aaaaf10203{m:02x}{pr:02x}{c:02x}"

    # step 1: the lease
    k, r = t(0, "aaaa020000")
    check(k == 0, "other commands are not tide's")
    _, r = t(1000, status)
    check(r[3] == 0 and r[6] == 0, "no lease at boot")
    _, r = t(1000, state(1, 0, 0))
    check(r[3] == 2, "state before hello: refused, no lease (status 2)")
    _, r = t(1000, hello)
    check(r[:6] == bytes.fromhex("5555f1000106") and r[6:11] == bytes([1, 0, 0x11, 0xB8, 0x0B]),
          "hello: v1.0, features: key events + take, lease 3000 ms")
    _, r = t(1000, "aaaaf101020200")
    check(r[3] == 1 and r[6] == 1, "hello with another major: refused, reply carries ours")
    _, r = t(1500, state(1, 2, 1))
    check(r[3] == 0 and r[6:10] == bytes([1, 2, 1, 0]) and r[10] | r[11] << 8 == 3000,
          "state (len 3, takes nothing): stored, lease renewed")
    _, r = t(1500, state(2, 0, 0))
    check(r[3] == 3, "state with a bad mode: refused (status 3)")
    _, r = t(1500, hello)
    _, r2 = t(1500, hello)
    check(r == r2, "hello twice: same reply (idempotent)")
    _, r = t(4499, status)
    check(r[6] == 1 and r[7] | r[8] << 8 == 1 and r[9:12] == bytes([1, 2, 1]), "1 ms before expiry: still held, state kept")
    _, r = t(4500, status)
    check(r[6] == 0 and r[9:12] == bytes([0, 0xFF, 0]), "lease expired: inactive, state back to muhenkan / none / off")
    _, r = t(4600, state(1, 0, 0))
    check(r[3] == 2, "after expiry a state message needs a new hello")
    _, r = t(0xFFFFFC00, hello)  # 1024 ms before the wrap; status 2048 ms later
    _, r = t(0x00000400, status)
    check(r[6] == 1, "lease survives the 32-bit millisecond clock wrapping")
    _, r = t(0x400, "aaaaf10900")
    check(r[3] == 1, "unknown sub-command: status 1")

    # step 2: key events
    t(10000, hello)
    key(10010, 0x88, 1, 0x02)
    key(10011, 0x04, 1)            # a letter: not a language key
    key(10050, 0x88, 0, 0x02)
    e1, e2, e3 = ev(10060), ev(10060), ev(10060)
    check(e1 is not None and e1[:6] == bytes.fromhex("5555f1001009") and e1[6:10] == bytes([0x88, 1, 0x02, 0])
          and int.from_bytes(e1[10:14], "little") == 10010 and e1[14] == 0, "カタカナ down with ⇧: usage, edge, mods, seq 0, time")
    check(e2 is not None and e2[6:10] == bytes([0x88, 0, 0x02, 1]), "カタカナ up: seq 1")
    check(e3 is None, "letters are not reported")
    for u in (0x35, 0x8B, 0x8A, 0x91, 0x90, 0x39):
        key(10100, u, 1)
    got = [ev(10100) for _ in range(7)]
    check([g[6] for g in got[:6]] == [0x35, 0x8B, 0x8A, 0x91, 0x90, 0x39] and got[6] is None,
          "半角/全角, 無変換, 変換, 英数, かな, Caps Lock reported, in order")
    for i in range(8):
        key(10200 + i, 0x90, i & 1)
    got = [ev(10300) for _ in range(7)]
    check(got[6] is None and got[0][14] == 1 and all(g[14] == 0 for g in got[1:6])
          and int.from_bytes(got[0][10:14], "little") == 10202, "queue of 6: oldest two dropped, the next event says so")
    key(10400, 0x90, 1)
    t(10400, hello)
    check(ev(10400) is None, "hello empties the queue")
    key(10401, 0x90, 1)
    check(ev(10401)[9] == 0, "hello resets seq to 0")
    key(10500, 0x90, 1)
    check(ev(13500) is None, "lease expired: queued events are dropped, nothing sent")
    key(13600, 0x90, 1)
    check(ev(13600) is None, "no lease: keys are not queued")

    # backstop: another program on the channel
    t(20000, hello)
    key(20001, 0x90, 1)
    cmd("o 20010")
    _, r = t(20010, status)
    check(r[6] == 0 and ev(20010) is None, "another vendor command ends the lease and drops queued events")
    _, r = t(20020, hello)
    check(r[3] == 4 and r[6] == 1, "hello within 10 s of it: blocked (status 4), reply carries our version")
    _, r = t(30009, hello)
    check(r[3] == 4, "still blocked 1 ms before the 10 s are up")
    _, r = t(30010, hello)
    check(r[3] == 0, "hello accepted again after 10 s")
    # step 3: take
    taken = lambda now, u: cmd(f"t {now} {u:x}")[0] == "1"
    take = lambda now, bits: t(now, f"aaaaf10204000000{bits:02x}")
    t(40000, hello)
    check(not any(taken(40000, u) for u in (0x35, 0x8B, 0x8A, 0x88, 0x91, 0x90, 0x39)), "after hello nothing is taken")
    _, r = take(40001, 0x7F)
    check(r[3] == 0 and r[9] == 0x7F, "state with take = all seven: accepted, echoed")
    check(all(taken(40002, u) for u in (0x35, 0x8B, 0x8A, 0x88, 0x91, 0x90, 0x39)) and not taken(40002, 0x04),
          "all language keys and Caps Lock taken; letters never")
    take(40003, 0b0001000)  # カタカナ only
    check(taken(40004, 0x88) and not taken(40004, 0x90), "take = カタカナ only")
    key(40005, 0x88, 1)
    check(ev(40005) is not None, "a taken key still produces its event")
    _, r = take(40006, 0x80)
    check(r[3] == 3 and taken(40006, 0x88), "take with bit 7 set: refused (status 3), previous take kept")
    _, r = t(40007, status)
    check(r[5] == 7 and r[12] == 0x08, "status reports take")
    check(not taken(43004, 0x88), "lease expired: nothing taken (keys go back to the OS)")
    t(43010, hello)
    check(not taken(43010, 0x88), "a new hello starts with nothing taken")
    take(43011, 0x7F)
    cmd("o 43012")
    check(not taken(43012, 0x88), "backstop: another vendor command releases every taken key at once")
    t(33100, status)  # the keyboard polls tide constantly (event flush); this is one such call after expiry
    _, r = t(33010 + 0x80000100, status)
    check(r[6] == 0, "an old lease doesn't come back when the clock's signed difference wraps (24.8 days)")
    # refusal (main build: ANSI compatibility mode)
    t(90000, hello)
    take(90001, 0x7F)
    check(taken(90001, 0x88), "refusal test: a lease taking every key")
    cmd("f 90002 1")
    check(not taken(90002, 0x88), "refusal ends the lease: nothing taken")
    _, r = t(90003, hello)
    check(r[3] == 4, "hello refused (status 4) while refused")
    _, r = t(110000, hello)
    check(r[3] == 4, "still refused long after (no timeout)")
    cmd("f 110001 0")
    _, r = t(110002, hello)
    check(r[3] == 0, "hello accepted again after refusal ends")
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
    test_tide()
    print()
    if fails:
        print(f"{len(fails)} FAILURE(S)")
        sys.exit(1)
    print("all tests passed")


if __name__ == "__main__":
    main()
