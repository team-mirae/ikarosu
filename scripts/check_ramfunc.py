#!/usr/bin/env python3
"""RAM-resident code (.RamFunc, copied into .data) must not start calling into flash: flash stalls while the data
EEPROM is programmed, and the scanner runs from RAM so it keeps going. Lists the flash functions that RAM code
reaches (direct calls through veneers, and long calls through literal-pool addresses) and fails on any not in
ALLOWED, the set the build had before LTO (docs/optimization.md, size audit 2026-12-01).
Usage: check_ramfunc.py <objdump -D -j .data output> <readelf -sW output>"""
import bisect
import re
import sys

ALLOWED = {
    "delay_us_nop", "scan_adc_prepare", "scan_adc_idle", "rt_update_curve", "rt_normalize_curve", "rt_key_reset",
    "ikarosu_threshold", "ikarosu_calib_sample", "hhkb_record_matrix_scan", "hhkb_is_calibrating",
    "hhkb_get_scan_cfg", "hhkb_get_rt_key", "hhkb_get_debug_flag", "hhkb_debug_feed_sample",
    "hhkb_calibration_start", "hhkb_cal_record_peak", "hhkb_cal_is_capturing_baseline",
    "hhkb_cal_decrement_samples", "hhkb_cal_accumulate_baseline",
}

dis, syms = open(sys.argv[1]).read().splitlines(), open(sys.argv[2]).read().splitlines()
# readelf -sW: Num: Value Size Type Bind Vis Ndx Name
funcs = sorted({(int(p[1], 16) & ~1, p[7]) for p in (l.split() for l in syms) if len(p) >= 8 and p[3] == "FUNC"})
starts = [a for a, _ in funcs]
code_in_ram = {n for a, n in funcs if a >> 28 == 2}


def owner(addr):
    i = bisect.bisect_right(starts, addr) - 1
    return funcs[i][1] if i >= 0 else None


reached, fn = {}, None
for line in dis:
    m = re.match(r"^([0-9a-f]+) <(.+)>:", line)
    if m:
        fn = m.group(2)
        continue
    if fn not in code_in_ram:
        continue  # data in .data (e.g. TinyUSB's queue definitions holding function pointers)
    for target in re.findall(r"\bbl\s+[0-9a-f]+ <(\w+)>", line):
        target = re.sub(r"^__(.+)_veneer$", r"\1", target)
        if target not in code_in_ram:
            reached.setdefault(target, fn)
    m = re.match(r"^\s*[0-9a-f]+:\s+(080[0-9a-f]{5})\s", line)
    if m:
        a = int(m.group(1), 16)
        name = owner(a & ~1)
        if a & 1 and name:  # a Thumb code address: a long call (data addresses like Bank 2's pages are even)
            reached.setdefault(name, fn)
    for target in re.findall(r"\bbl\s+[0-9a-f]+ <__(\w+)_veneer>", line):
        reached.setdefault(target, fn)
bad = {t: f for t, f in reached.items() if t not in ALLOWED and not t.endswith("_veneer")}
if bad:
    for t, f in sorted(bad.items()):
        print(f"RAM code calls into flash: {f} -> {t}", file=sys.stderr)
    sys.exit(1)
print(f"RAM code reaches {len(reached)} flash functions, all known")
