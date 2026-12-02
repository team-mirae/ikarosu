#!/usr/bin/env python3
"""Host tests for binding a build to a unit and packing it (no hardware, nothing sent to a keyboard).

[I] tools/unit_identity.py: unit-file validation (fields, other fields such as stable_only ignored, override fields), the CMake
    initial cache, output names (never the serial), and that usb/module.cmake turns the cache into exactly the
    expected build/generated/ikarosu_unit.h (host cmake, a throwaway project that includes only that file).
[P] tools/pack_hfb.py: CRC-16/MCRF4XX, packer acceptance rule, and, when vendor/HHKB820_FW_JP_A249.hfb is present,
    that a packed firmware/build image passes the ikarosu CLI's own container checks (`ikarosu check`, file only)
    and that damaged containers fail them.

Usage: python3 firmware/tests/test_pack_identity.py [path/to/bank2.bin]
"""
import io
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
from contextlib import redirect_stdout

HERE = pathlib.Path(__file__).resolve().parent
FW = HERE.parent
ROOT = FW.parent
sys.path.insert(0, str(FW / "tools"))
import pack_hfb  # noqa: E402
import unit_identity  # noqa: E402

OFFICIAL = ROOT / "vendor" / "HHKB820_FW_JP_A249.hfb"
FAKE_SERIAL = "TESTSERIAL0001"  # a made-up serial: no real unit's
fails = []


def check(cond, msg):
    print(("  ok    " if cond else "  FAIL  ") + msg)
    if not cond:
        fails.append(msg)


def write_unit(tmp, **fields):
    d = {"type_number": "PD-KB820WS", "revision": "A8", "serial": FAKE_SERIAL, "usb": {"vid_pid": "04fe:0022"}}
    d.update(fields)
    for k in [k for k, v in d.items() if v is None]:
        del d[k]
    p = pathlib.Path(tmp) / "unit.json"
    p.write_text(json.dumps(d))
    return p


def raises(fn):
    try:
        fn()
    except unit_identity.UnitError:
        return True
    return False


def test_identity():
    print("[I] unit identity")
    with tempfile.TemporaryDirectory() as tmp:
        u = unit_identity.load_unit(write_unit(tmp))
        check(u == {"type_number": "PD-KB820WS", "revision": "A8", "serial": FAKE_SERIAL, "override": None},
              "unit file read; the scan's 'usb' block is not an override")
        cache = unit_identity.cmake_cache(u)
        check('set(IKAROSU_UNIT_SERIAL "TESTSERIAL0001" CACHE STRING "" FORCE)' in cache and "IKAROSU_HID" not in cache,
              "cache sets type, revision, serial; no override")
        check(unit_identity.output_name("main", u) == "ikarosu-fw-main-PD-KB820WS-bound", "bound name")
        check(unit_identity.output_name("recovery", None) == "ikarosu-fw-recovery-unbound", "unbound name")
        check(FAKE_SERIAL not in unit_identity.output_name("main", u), "no serial in file names")

        for bad, what in [({"serial": "ab12"}, "lower case"), ({"serial": "X" * 17}, "serial > 16"),
                          ({"revision": "A8888"}, "revision > 4"), ({"type_number": "PD-KB800B"}, "not a Hybrid JIS"),
                          ({"serial": None}, "missing serial"), ({"type_number": 5}, "not a string"),
                          ({"serial": 'A"B'}, "quote")]:
            check(raises(lambda: unit_identity.load_unit(write_unit(tmp, **bad))), f"refused: {what}")
        check(raises(lambda: unit_identity.load_unit(pathlib.Path(tmp) / "missing.json")), "refused: missing file")
        check(unit_identity.load_unit(write_unit(tmp, stable_only=True)) == u,
              "a unit file with \"stable_only\": true reads like any other (field ignored)")

        ov = {"vid": "0x1209", "pid": 1, "bcd": "0x0001", "country": 33, "manufacturer": "Test", "product": "Kbd"}
        u2 = unit_identity.load_unit(write_unit(tmp, usb_identity_override=ov))
        check(u2["override"]["vid"] == 0x1209 and u2["override"]["country"] == 33, "override read")
        check(unit_identity.output_name("main", u2) == "ikarosu-fw-main-PD-KB820WS-override-bound", "override name")
        check(raises(lambda: unit_identity.load_unit(write_unit(tmp, usb_identity_override={"vid": 1}))),
              "refused: partial override")
        check(raises(lambda: unit_identity.load_unit(write_unit(tmp, usb_identity_override=dict(ov, vid="0x10000")))),
              "refused: VID out of range")
        check(raises(lambda: unit_identity.load_unit(write_unit(tmp, usb_identity_override=dict(ov, product="")))),
              "refused: empty product")

        # main(): writes the cache, never prints the serial; exit 2 on errors
        out = pathlib.Path(tmp) / "unit.cmake"
        name = pathlib.Path(tmp) / "unit.name"
        buf = io.StringIO()
        with redirect_stdout(buf):
            rc = unit_identity.main(["x", str(write_unit(tmp)), "--cmake", str(out), "--name-file", str(name)])
        check(rc == 0 and out.exists() and FAKE_SERIAL not in buf.getvalue(), "main(): ok, serial not printed")
        check(name.read_text().strip() == "ikarosu-fw-main-PD-KB820WS-bound", "main(): name file")
        out2 = pathlib.Path(tmp) / "unit2.cmake"
        name2 = pathlib.Path(tmp) / "unit2.name"
        buf = io.StringIO()
        with redirect_stdout(buf):
            rc = unit_identity.main(["x", str(write_unit(tmp, stable_only=True)), "--cmake", str(out2),
                                     "--name-file", str(name2)])
        check(rc == 0 and out2.read_text() == out.read_text() and name2.read_text() == name.read_text() and
              FAKE_SERIAL not in buf.getvalue(), "main(): a stable_only unit builds like any other (same cache, name)")

        # usb/module.cmake turns the cache into the header
        cmake = shutil.which("cmake")
        if not cmake:
            print("  skip  host cmake not found: header generation not exercised")
            return
        for unit in (u, u2):
            proj = pathlib.Path(tmp) / "proj"
            shutil.rmtree(proj, ignore_errors=True)
            proj.mkdir()
            (proj / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\nproject(t NONE)\n"
                "set(GEN_DIR ${CMAKE_BINARY_DIR}/generated)\n"
                f'include("{FW / "usb" / "module.cmake"}")\n')
            (proj / "unit.cmake").write_text(unit_identity.cmake_cache(unit))
            r = subprocess.run([cmake, "-S", str(proj), "-B", str(proj / "b"), "-C", str(proj / "unit.cmake")],
                               capture_output=True, text=True)
            hdr = proj / "b" / "generated" / "ikarosu_unit.h"
            ok = r.returncode == 0 and hdr.exists() and hdr.read_text() == unit_identity.header_text(unit)
            if not ok:
                print(r.stdout[-2000:] + r.stderr[-2000:])
            check(ok, "usb/module.cmake generates the expected header" + (" (override)" if unit["override"] else ""))
            check(FAKE_SERIAL not in (r.stdout + r.stderr), "cmake output does not show the serial")


def bank2_image():
    """A plausible Bank 2 image: the built one if present, else a minimal synthetic one with a manifest."""
    built = FW / "build" / "ikarosu-fw.bin"
    if len(sys.argv) > 1:
        built = pathlib.Path(sys.argv[1])
    if built.exists():
        return built.read_bytes(), str(built.relative_to(ROOT) if built.is_relative_to(ROOT) else built)
    img = bytearray(struct.pack("<II", 0x20005000, 0x08010101)) + bytes(0x100)
    m = bytearray(pack_hfb.MANIFEST_MAGIC) + bytes([1, 2, 0xFE, 0x04, 0x22, 0x00, 15])
    for s, n in (("PD-KB820WS", 20), ("A8", 4), (FAKE_SERIAL, 16)):
        m += s.encode().ljust(n, b"\0")
    return bytes(img + m), "synthetic"


def cli_binary():
    exe = ROOT / "cli" / "target" / "release" / "ikarosu"
    cargo = shutil.which("cargo")
    if cargo:
        r = subprocess.run([cargo, "build", "--release", "--offline", "--manifest-path", str(ROOT / "cli" / "Cargo.toml")],
                           capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-2000:])
            return None
    return exe if exe.exists() else None


def test_pack():
    print("[P] packer")
    check(pack_hfb.crc16_mcrf4xx(b"123456789") == 0x6F91, "CRC-16/MCRF4XX check value (as cli/src/hfb.rs)")
    for sp, reset, what in [(0x20005004, 0x08010101, "SP not 8-aligned"), (0x20006000, 0x08010101, "SP above RAM"),
                            (0x20005000, 0x08010100, "reset vector not Thumb"), (0x20005000, 0x08000101, "Bank 1")]:
        try:
            pack_hfb.check_bank2(struct.pack("<II", sp, reset) + bytes(0x200))
            check(False, f"packer rule refuses: {what}")
        except pack_hfb.PackError:
            check(True, f"packer rule refuses: {what}")
    if not OFFICIAL.exists():
        print("  skip  vendor/HHKB820_FW_JP_A249.hfb not present: packing against the CLI not exercised")
        return
    official = OFFICIAL.read_bytes()
    bank2, src = bank2_image()
    h = pack_hfb.pack(bank2, official)
    check(len(h) == pack_hfb.HFB_SIZE and h[4:4 + len(bank2)] == bank2 and set(h[4 + len(bank2):0x10004]) <= {0xFF},
          f"Bank 2 from {src}, padded with FF")
    fi = official.rfind(b"AHJX01")
    check(h[0x10004:fi] == official[0x10004:fi] and h[fi + 10:] == official[fi + 10:], "nRF section and tail kept")
    check(h[fi:fi + 10] == b"AHJX01\x0a\x02\x05\x00", "footer AHJX01, version A2.50")
    check(pack_hfb.verify(h, official) == [], "packer's own verification")
    exe = cli_binary()
    if not exe:
        check(False, "ikarosu CLI builds (cargo --offline)")
        return
    with tempfile.TemporaryDirectory() as tmp:
        good = pathlib.Path(tmp) / "good.hfb"
        good.write_bytes(h)
        r = subprocess.run([str(exe), "check", str(good), "--official", str(OFFICIAL)], capture_output=True, text=True)
        check(r.returncode == 0 and "ikarosu build" in r.stdout and "container version A2.50" in r.stdout,
              "ikarosu check accepts the packed container")

        # Unbound images (1.1.0 on): blank manifest fields; accepted from 1.1.0, refused before (blank 0x02 reply).
        def unbound_variant(name, version):
            b2 = bytearray(bank2)
            mi = b2.find(b"IKAROSU-MANIFEST")
            b2[mi + 23:mi + 63] = bytes(40)
            si = b2.find(b"IKAROSU|AHJX01|")
            end = b2.find(b"|END", si)
            if mi < 0 or si < 0 or end < 0:
                return None  # the synthetic image has no version stamp
            stamp = b"IKAROSU|AHJX01|" + version.encode()
            if len(stamp) > end - si:
                return None
            b2[si:end] = stamp + b"-" * (end - si - len(stamp))  # same length; the hash part doesn't matter here
            p = pathlib.Path(tmp) / name
            p.write_bytes(pack_hfb.pack(bytes(b2), official))
            return p
        p = unbound_variant("unbound-110.hfb", "1.1.0")
        if p:
            r = subprocess.run([str(exe), "check", str(p), "--official", str(OFFICIAL)], capture_output=True, text=True)
            check(r.returncode == 0 and "not bound to a keyboard" in r.stdout, "ikarosu check accepts an unbound 1.1.0 build")
            r = subprocess.run([str(exe), "check", str(p), "--official", str(OFFICIAL), "--require-bound"],
                               capture_output=True, text=True)
            check(r.returncode != 0, "ikarosu check --require-bound refuses an unbound build")
        p = unbound_variant("unbound-100.hfb", "1.0.0")
        if p:
            r = subprocess.run([str(exe), "check", str(p), "--official", str(OFFICIAL)], capture_output=True, text=True)
            check(r.returncode != 0 and "before 1.1.0" in r.stderr, "ikarosu check refuses an unbound build from before 1.1.0")
        bound = pack_hfb.manifest(bank2)
        if bound and bound[2]:
            r = subprocess.run([str(exe), "check", str(good), "--official", str(OFFICIAL), "--require-bound"],
                               capture_output=True, text=True)
            check(r.returncode == 0, "ikarosu check --require-bound accepts a bound build")
            check(bound[2] not in (r.stdout + r.stderr), "ikarosu check doesn't print the serial")
        else:
            r = subprocess.run([str(exe), "check", str(good), "--official", str(OFFICIAL), "--require-bound"],
                               capture_output=True, text=True)
            check(r.returncode != 0, "ikarosu check --require-bound refuses an unbound build")

        def damaged(name, mutate, expect):
            b = bytearray(h)
            mutate(b)
            p = pathlib.Path(tmp) / name
            p.write_bytes(bytes(b))
            r = subprocess.run([str(exe), "check", str(p), "--official", str(OFFICIAL)], capture_output=True, text=True)
            check(r.returncode != 0 and expect in r.stderr, f"ikarosu check refuses: {name}")

        def bank_byte(b):
            b[0x8000] ^= 0xFF

        def nrf_byte(b):
            b[0x10004 + 100] ^= 0xFF
            struct.pack_into("<H", b, 0, pack_hfb.crc16_mcrf4xx(b[2:]))

        def truncate(b):
            del b[-1]

        damaged("bank2-byte", bank_byte, "CRC")
        damaged("nrf-byte", nrf_byte, "nRF")
        damaged("truncated", truncate, "size")


def main():
    test_identity()
    test_pack()
    if fails:
        print(f"{len(fails)} failure(s)")
        return 1
    print("all pack/identity tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
