#!/usr/bin/env python3
"""Pack a firmware/ Bank 2 image into a PFU .hfb container for the HHKB Professional HYBRID Type-S JIS.

The container, as cli/src/hfb.rs reads and checks it (docs/cli.md "What flash checks"):

    [outer CRC-16 LE] [inner CRC-16 LE] [64 KiB STM32 Bank 2] [nRF section] ["AHJX01" + version (4)] [FF padding]

282,672 bytes. Both CRCs are CRC-16/MCRF4XX (reflected 0x8408, init 0xFFFF, no final XOR): the inner one over
[4 .. 0x10004] (Bank 2), the outer one over [2 ..] (everything after it, inner CRC included).

Everything after Bank 2 (nRF section, model ID, version, padding) comes from PFU's official
HHKB820_FW_JP_A249.hfb (vendor/, gitignored, never committed), checked by SHA-256 before use. Only Bank 2, the
version bytes and the two CRCs differ. The version is stamped A2.50 ("0A 02 05 00"), as the hardware-proven
dmk-based packer did (docs/hardware-log.md 2026-11-27): a version above A2.49 lets PFU's own tool install the file
on a stock keyboard. `ikarosu flash` doesn't look at it.

Bank 2 is padded to 64 KiB with 0xFF. The image must pass the packer acceptance rule (archived-docs/20261202/spec/platform.md "The
boot chain"): initial SP in (0x20000000, 0x20005000] and 8-aligned; reset vector Thumb, inside the image, at or
above 0x08010008.

After packing, the result is checked again with the same rules as `ikarosu flash` (verify()); any failure deletes
the output. Usage:

    pack_hfb.py --bank2 build/ikarosu-fw.bin --official vendor/HHKB820_FW_JP_A249.hfb --out build/x.hfb
                [--require-bound]
"""
import hashlib
import os
import struct
import sys

HFB_SIZE = 282_672
STM32_START = 4
STM32_END = 4 + 0x10000
BANK2_BASE = 0x08010000
MODEL_ID = b"AHJX01"
OFFICIAL_A249_SHA256 = "4978c4595f8588b682b2815bf088e99493cd1fe42fbf19909bfb387d3af9634e"
VERSION_A250 = bytes([0x0A, 0x02, 0x05, 0x00])
MANIFEST_MAGIC = b"IKAROSU-MANIFEST"
MANIFEST_LEN = 63


class PackError(Exception):
    pass


def crc16_mcrf4xx(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0x8408 if crc & 1 else crc >> 1
    return crc


def check_official(official):
    if hashlib.sha256(official).hexdigest() != OFFICIAL_A249_SHA256:
        raise PackError("the official file is not PFU's HHKB820_FW_JP_A249.hfb (SHA-256 mismatch)")
    if len(official) != HFB_SIZE:
        raise PackError("the official file has the wrong size")
    fi = official.rfind(MODEL_ID)
    if fi < STM32_END:
        raise PackError("no AHJX01 footer after Bank 2 in the official file")
    return fi


def check_bank2(bank2):
    if not 8 <= len(bank2) <= 0x10000:
        raise PackError(f"Bank 2 image is {len(bank2)} bytes (8 to 65536 allowed)")
    sp, reset = struct.unpack_from("<II", bank2, 0)
    if not (0x20000000 < sp <= 0x20005000 and sp % 8 == 0):
        raise PackError(f"initial SP {sp:#010x} fails the packer rule")
    if not (reset & 1 and 0x08010008 <= (reset & ~1) < BANK2_BASE + len(bank2)):
        raise PackError(f"reset vector {reset:#010x} is not Thumb inside the image")


def manifest(bank2):
    """(type, revision, serial, flags) from the IKAROSU-MANIFEST record, or None."""
    i = bank2.find(MANIFEST_MAGIC)
    if i < 0 or len(bank2) < i + MANIFEST_LEN or bank2[i + 16] != 1:
        return None

    def s(a, b):
        return bank2[i + a:i + b].split(b"\0")[0].decode("ascii", "replace").strip()

    return s(23, 43), s(43, 47), s(47, 63), bank2[i + 17]


def pack(bank2, official, version=VERSION_A250):
    fi = check_official(official)
    check_bank2(bank2)
    h = bytearray(official)
    h[STM32_START:STM32_END] = bank2 + b"\xFF" * (0x10000 - len(bank2))
    h[fi + 6:fi + 10] = version
    struct.pack_into("<H", h, 2, crc16_mcrf4xx(h[STM32_START:STM32_END]))
    struct.pack_into("<H", h, 0, crc16_mcrf4xx(h[2:]))
    return bytes(h)


def verify(h, official, require_bound=False):
    """The container checks of cli/src/hfb.rs check() and docs/cli.md (errors only). Returns a list of errors."""
    errors = []
    if len(h) != HFB_SIZE:
        return [f"size {len(h)}, expected {HFB_SIZE}"]
    fi = h.rfind(MODEL_ID)
    if fi < 0:
        return ["no AHJX01 model ID"]
    if struct.unpack_from("<H", h, 0)[0] != crc16_mcrf4xx(h[2:]):
        errors.append("outer CRC")
    if struct.unpack_from("<H", h, 2)[0] != crc16_mcrf4xx(h[STM32_START:STM32_END]):
        errors.append("inner CRC")
    reset = struct.unpack_from("<I", h, 8)[0]
    if not (0x08010000 <= (reset & ~1) < 0x08020000 and reset & 1):
        errors.append("reset vector outside Bank 2")
    if h[STM32_END:fi] != official[STM32_END:fi]:
        errors.append("nRF section differs from the official A2.49")
    m = manifest(h[STM32_START:STM32_END])
    if m is None:
        errors.append("no IKAROSU-MANIFEST in Bank 2 (cli would treat it as unknown firmware)")
    elif require_bound and not (m[0] and m[1] and m[2]):
        errors.append("the image is not bound to a unit (blank type, revision or serial)")
    return errors


def main(argv):
    opts = {"--bank2": None, "--official": None, "--out": None}
    require_bound = False
    args = list(argv[1:])
    while args:
        a = args.pop(0)
        if a == "--require-bound":
            require_bound = True
        elif a in opts and args:
            opts[a] = args.pop(0)
        else:
            print(__doc__.strip().splitlines()[-2].strip(), file=sys.stderr)
            return 2
    if None in opts.values():
        print("pack_hfb: --bank2, --official and --out are required", file=sys.stderr)
        return 2
    try:
        with open(opts["--bank2"], "rb") as f:
            bank2 = f.read()
        with open(opts["--official"], "rb") as f:
            official = f.read()
        h = pack(bank2, official)
        errors = verify(h, official, require_bound)
        if errors:
            raise PackError("packed container fails its checks: " + "; ".join(errors))
    except (OSError, PackError) as e:
        print(f"pack_hfb: {e}", file=sys.stderr)
        if opts["--out"] and os.path.exists(opts["--out"]):
            os.remove(opts["--out"])
        return 1
    tmp = opts["--out"] + ".tmp"
    with open(tmp, "wb") as f:
        f.write(h)
    os.replace(tmp, opts["--out"])
    m = manifest(bank2)
    print(f"packed {opts['--out']}: {HFB_SIZE} bytes, Bank 2 {len(bank2)} of 65536 bytes, container version A2.50, "
          + (f"bound to {m[0]} rev {m[1]}" + (" (serial set)" if m[2] else " (no serial)") if m[0] or m[2]
             else "not bound (reports the keyboard's own identity)"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
