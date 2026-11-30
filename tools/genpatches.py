#!/usr/bin/env python3
"""Regenerate ikarosu patches/ from the dmk work tree's commits (subject prefix = patch number)."""
import subprocess, pathlib
import sys
# usage: tools/genpatches.py <dmk work tree with one commit per patch on top of BASE>
W = sys.argv[1]
P = pathlib.Path(__file__).resolve().parents[1] / "patches"
BASE = "226c3fc8"
HDR = {
 "0001-ikarosu-external-usb": "ikarosu: our USB identity and HID callbacks (modules/pfu) instead of dmk's descriptors; reports go out through\nikarosu_usb_send_*; CFG_TUD_HID for our interfaces.",
 "0002-ikarosu-scan-hooks": "ikarosu: factory calibration hooks in the scanner: rest sampling and stock A2.49's actuation rule (ikarosu_calib.c).",
 "0003-ikarosu-report-builder": "ikarosu: NKRO bitmap beside the 6 boot slots; slots in press order, a 7th key evicts the oldest (stock A2.49).",
 "0005-ikarosu-usb-wake": "ikarosu: no power saving on USB power (IKAROSU_USB_WAKE), so a keypress wakes a suspended host.",
 "0007-ikarosu-no-sleep": "ikarosu: no automatic sleep (IKAROSU_NO_SLEEP).",
 "0009-ikarosu-led-override": "ikarosu: presence chord and ANSI mode drive the LEDs (IKAROSU_PRESENCE).",
 "0010-ikarosu-mk-mods-first": "ikarosu: LSFT(kc) sends the modifier in a report of its own first (IKAROSU_MK_MODS_FIRST).",
 "0011-ikarosu-trim": "ikarosu: IKAROSU_TRIM (docs/optimization.md): no debug-print strings, no encoder keymap or page padding in Vial\nstorage, keymap saves without a RAM snapshot.",
 "0012-ikarosu-vial-unlock": "ikarosu: Vial unlock is the presence chord (ikarosu_vial.c).",
 "0014-ikarosu-upstream-savings": "ikarosu: what is left of the upstream savings port (the rest is upstream now): the JIS populated[] table in SRAM,\nTinyUSB endpoint table 7 (Vial OUT 0x06).",
 "0015-ikarosu-size-audit": "ikarosu: size audit (docs/optimization.md): no actuation curve and no scan-loop debug feed under IKAROSU_TRIM; the\n.RamFunc files (scan, rapid trigger, DIP switch, gpio) stay out of LTO, and the scan files use long calls.",
 "0016-ikarosu-dip-switches": "ikarosu: no SW1 paranoid mode (ikarosu units run with SW1 ON; it would turn off the PFU channel and Vial), and the\nSW5+SW6 erase only with compact storage, which ikarosu doesn't use (docs/upstream-sync.md).",
 "0017-ikarosu-no-st-ll": "ikarosu: no ST LL drivers (BSD-3-Clause): our own GPIO register helpers in gpio.c, CMSIS bit names for the ADC\nconstants, and the LL sources, include path and USE_FULL_LL_DRIVER out of the build.",
}
def git(*a): return subprocess.run(["git", "-C", W, *a], check=True, capture_output=True, text=True).stdout
for f in P.glob("*.patch"): f.unlink()
for name, hdr in sorted(HDR.items()):
    key = name[:4]
    commits = [c for c in git("log", "--reverse", "--format=%H %s", f"{BASE}..HEAD").splitlines() if c.split()[1] == key]
    if not commits: continue
    first, last = commits[0].split()[0], commits[-1].split()[0]
    diff = git("diff", "--no-color", f"{first}^", last)
    (P / f"{name}.patch").write_text(hdr + "\n\n" + diff)
print("\n".join(sorted(p.name for p in P.glob("*.patch"))))
