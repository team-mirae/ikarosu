#!/usr/bin/env python3
"""Host tests for the clean-room firmware (firmware/).

1. C tests on the host compiler with a register model (tests/host_platform_test.c): SW6 debounce timing and
   vectors, HCLK from RCC, the clock-tree register sequence, the SW6 recovery path and page erase.
2. Checks on the built image (run firmware/build.sh first): vector table layout, the packer's acceptance
   rule, the identity string, section placement against archived-docs/20261202/spec/platform.md's memory map, the RAM-code rule.
3. Hybrid host tests (tests/host_hybrid_test.c, both variants) and hybrid image checks.
   The RTOS tick across core-clock changes (tests/host_tick_test.c): the real FreeRTOSConfig.h and the FreeRTOS
   port's tick code against a SysTick/RCC model, through hyb_clock_switch and hyb_stop.
4. The keys/usb/vial suite (tests/test_kuv.py) and the unit identity / .hfb packer suite
   (tests/test_pack_identity.py, which runs `ikarosu check` on a packed container when vendor/ has the official
   file).

Usage: python3 firmware/tests/run_tests.py [path/to/ikarosu-fw.elf]
"""
import os
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(FW, "tools"))
from elf32 import Elf32, STB_WEAK  # noqa: E402
import check_ramcode  # noqa: E402

BANK2, BANK2_END = 0x08010000, 0x08020000
RAM, RAM_END = 0x20000000, 0x20005000
EEPROM, EEPROM_END = 0x08080000, 0x08081800
SHF_ALLOC = 2
SHT_NOBITS = 8

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)
        print("FAIL", msg)


def host_c_tests():
    cc = os.environ.get("CC", "cc")
    with tempfile.TemporaryDirectory() as tmp:
        exe = os.path.join(tmp, "host_platform_test")
        srcs = ["tests/host_platform_test.c"] + [f"platform/{n}.c" for n in
                                                 ("timing", "clock", "nvm", "ramfunc", "sw6", "platform")]
        cmd = [cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-DPLATFORM_HOST_MODEL",
               "-Iplatform", *srcs, "-o", exe]
        r = subprocess.run(cmd, cwd=FW, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout + r.stderr)
            check(False, "host C tests: compile failed")
            return
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout.rstrip())
        check(r.returncode == 0, "host C tests failed")


def host_scan_tests():
    """EC scan module (scan/): decision rules, settings record, the pass on a register model."""
    cc = os.environ.get("CC", "cc")
    with tempfile.TemporaryDirectory() as tmp:
        exe = os.path.join(tmp, "host_scan_test")
        srcs = ["tests/host_scan_test.c", "usb/pfu_diag.c", "hybrid/radio_record.c"] + [f"scan/{n}.c" for n in
                                             ("scan_ram", "scan_logic", "scan_hw", "settings_record", "scan_diag")]
        cmd = [cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-DPLATFORM_HOST_MODEL",
               "-Iplatform", "-Iscan", "-Iusb", "-Ihybrid", *srcs, "-o", exe]
        r = subprocess.run(cmd, cwd=FW, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout + r.stderr)
            check(False, "host scan tests: compile failed")
            return
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout.rstrip())
        check(r.returncode == 0, "host scan tests failed")
        calib_compat_tests(exe)


class _FakeHidDevice:
    """hidapi's device, wired to `host_scan_test serve` (one request line in, one reply line out)."""

    def __init__(self, proc, log):
        self.p, self.log, self.pending = proc, log, []

    def open_path(self, path):
        pass

    def write(self, data):
        data = bytes(data)
        assert data[0] == 0 and len(data) == 65, "report ID 0 + 64 bytes"
        self.log.append(data[1:])
        self.p.stdin.write(data[1:].hex() + "\n")
        self.p.stdin.flush()
        self.pending.append(bytes.fromhex(self.p.stdout.readline().strip()))
        return len(data)

    def read(self, n, timeout=0):
        return list(self.pending.pop(0)) if self.pending else []

    def close(self):
        pass


def _run_calib(src, name, exe, argv):
    """Run a calib.py source against the model keyboard; returns (exit code, stdout, request log)."""
    import contextlib
    import io
    import types
    proc = subprocess.Popen([exe, "serve"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    log = []
    hid = types.ModuleType("hid")
    hid.enumerate = lambda vid, pid: ([{"usage_page": 0xFF00, "usage": 0x01, "path": b"model"}]
                                      if (vid, pid) == (0x04FE, 0x0022) else [])
    hid.device = lambda: _FakeHidDevice(proc, log)
    saved_hid, saved_argv = sys.modules.get("hid"), sys.argv
    sys.modules["hid"] = hid
    sys.argv = [name] + argv
    out, rc = io.StringIO(), 0
    try:
        ns = {"__name__": name}
        with contextlib.redirect_stdout(out):
            exec(compile(src, name, "exec"), ns)
            ns["main"]()
    except SystemExit as e:
        rc = e.code if isinstance(e.code, int) else 1
        if e.code and not isinstance(e.code, int):
            out.write(str(e.code))
    finally:
        sys.argv = saved_argv
        if saved_hid is None:
            del sys.modules["hid"]
        else:
            sys.modules["hid"] = saved_hid
        proc.stdin.close()
        proc.wait()
    return rc, out.getvalue(), log


def calib_compat_tests(exe):
    """usb.md 7.5: the tools/calib.py of 8082dae^ works unchanged against our 0xF0 replies (its own request bytes
    and parsing, driven through a fake hidapi into the scan model), and the restored tools/calib.py too."""
    serial = "HOSTMODEL0000001"  # the model's fake serial (no real keyboard)
    r = subprocess.run(["git", "-C", FW, "show", "8082dae^:tools/calib.py"], capture_output=True, text=True)
    if r.returncode:
        check(False, "calib.py compatibility: git show 8082dae^:tools/calib.py failed")
        return
    old = r.stdout
    T = ["--target", serial]
    sub2_starts = [(0, 29), (29, 29), (58, 29), (87, 29), (116, 12)]

    rc, out, log = _run_calib(old, "calib_old", exe, T + ["eeprom"])
    check(rc == 0, f"old calib.py eeprom: exit {rc} {out[-200:]!r}")
    check("    Esc [  4]   1004    1604      -4" in out, "old calib.py eeprom: T0/F1/T2 of Esc (1004, 1604, -4)")
    tail = bytearray(range(0x40))
    tail[0x10:0x12] = b"\xaa\xaa"  # the factory validity word at 0x08081310
    check("0x08081300: " + tail.hex(" ") in out, "old calib.py eeprom: words at 0x1300")
    f0 = [q for q in log if q[2] == 0xF0]
    check(all(q[3] == 1 and q[4] == 3 and q[7] <= 58 and 0x1000 <= q[5] | q[6] << 8 for q in f0) and
          sum(q[7] for q in f0) == 3 * 256 + 0x40, "old calib.py eeprom: its sub 0x01 requests, 58 bytes at most")

    rc, out, log = _run_calib(old, "calib_old", exe, T + ["thresholds"])
    check(rc == 0 and "    Esc [  4]    104    1708" in out and "   Ctrl [  0]    100    1700" in out,
          "old calib.py thresholds: rest (kind 4) and threshold (kind 3)")
    f0 = [(q[5], q[6], q[7]) for q in log if q[2] == 0xF0]
    check(f0 == [(k, s, c) for k in (4, 3) for s, c in sub2_starts], "old calib.py thresholds: its exact sub 0x02 requests")
    check(all(q[8:] == bytes(56) for q in log), "old calib.py: zero padding after the payload")

    rc, out, log = _run_calib(old, "calib_old", exe, T + ["readings"])
    check(rc == 0 and "   Ctrl [  0]    100     100    3000" in out and "    Esc [  4]    104     104     104" in out,
          "old calib.py readings: last/min/max (kinds 0-2)")
    rc, out, log = _run_calib(old, "calib_old", exe, T + ["readings", "--reset"])
    check(rc == 0 and "min/max reset" in out and log[-1][:5] == bytes([0xAA, 0xAA, 0xF0, 3, 0]),
          "old calib.py readings --reset: AA AA F0 03 00 accepted")
    check(serial not in out, "old calib.py prints no serial")

    new_src = open(os.path.join(os.path.dirname(FW), "tools", "calib.py"), encoding="utf-8").read()
    with tempfile.TemporaryDirectory() as tmp:
        unit = os.path.join(tmp, "unit.json")
        with open(unit, "w") as f:
            f.write('{"type_number": "PD-KB820WS", "revision": "A8", "serial": "%s"}' % serial)
        U = ["--unit", unit]
        rc, out, _ = _run_calib(new_src, "calib_new", exe, U + ["readings"])
        check(rc == 0 and "   Ctrl [  0]    100     100    3000" in out, "tools/calib.py readings (old behaviour kept)")
        rc, out, _ = _run_calib(new_src, "calib_new", exe, U + ["learned"])
        check(rc == 0 and "   Ctrl [  0]    100      16    1700       2" in out,
              "tools/calib.py learned: Ctrl rest 100, 16 samples, T 1700, 2 changes")
        # chatter (kinds 7-11 and 3, usb.md 7.5): the serve model's A chattered (a 5 ms press, a re-press 15 ms
        # after its release), Ctrl was pressed once for 100 ms
        rc, out, log = _run_calib(new_src, "calib_new", exe, U + ["chatter"])
        rows = [ln.split() for ln in out.splitlines() if re.match(r"^\s+\S+ \[\s*\d+\]", ln)]
        rows = [[r[0]] + [x.strip("[]") for x in r[1:] if x not in ("[",)] for r in rows]
        kinds_sent = sorted({q[5] for q in log if q[2:5] == bytes([0xF0, 2, 3])})
        check(rc == 0 and kinds_sent == [3, 7, 8, 9, 10, 11], f"tools/calib.py chatter: reads kinds 3 and 7-11 ({kinds_sent})")
        check(len(rows) == 69 and rows[0][:10] == ["A", "24", "4", "1", "1", "1745", "1750", "1748", "3", "52"],
              f"tools/calib.py chatter: A first (changes 4, short 1, quick 1, max-up 1745, min-down 1750, T 1748, "
              f"margins 3 and 52): {rows[:1]}")
        check(rows[1][:10] == ["Ctrl", "0", "2", "0", "0", "100", "3000", "1700", "1600", "1350"],
              f"tools/calib.py chatter: then Ctrl (more changes), margins 1600 and 1350: {rows[1:2]}")
        check(rows[2][2:4] == ["0", "0"] and rows[2][6] == "-" and rows[2][9] == "-",
              f"tools/calib.py chatter: keys never down show - for min-down and its margin: {rows[2:3]}")
        check(serial not in out, "tools/calib.py chatter prints no serial")
        rc, out, _ = _run_calib(new_src, "calib_new", exe, U + ["timing"])
        m = re.search(r"warm-up, minimum\s+(\d+)", out)
        check(rc == 0 and m and int(m.group(1)) >= 400 and "USB" in out, "tools/calib.py timing: minimum warm-up >= 400")
        check(serial not in out, "tools/calib.py prints no serial")
        # radio (sub 0x05): the serve model's record survived one reset the firmware made for an unresponsive radio
        rc, out, log = _run_calib(new_src, "calib_new", exe, U + ["radio"])
        lines = out.splitlines()
        ev = [ln.split(None, 2) for ln in lines if re.match(r"^\s{4}\s*\d+\s+\d+ ", ln)]
        check(rc == 0 and any(q[2:6] == bytes([0xF0, 5, 0, 0]) for q in log), "tools/calib.py radio: sends AA AA F0 05 00")
        check(re.search(r"resets survived\s+1$", out, re.M) and
              "reset cause, latest boot           0x34 software reset; firmware: radio unresponsive at wake" in out,
              "tools/calib.py radio: resets survived 1, cause 0x34 decoded")
        check(re.search(r"bytes from the radio\s+1$", out, re.M) and re.search(r"attention pulses sent\s+40$", out, re.M)
              and re.search(r"exchanges completed\s+100$", out, re.M) and re.search(r"key packets fetched\s+45$", out, re.M)
              and re.search(r"link timeouts\s+2$", out, re.M) and re.search(r"input-queue overflows \(resyncs\)\s+3$", out, re.M),
              "tools/calib.py radio: counters")
        check("0x13 connected to profile 2 (slot 1)" in out and "3 request polled" in out and
              "0x02 poll" in out and "connected, STOP entered, hello" in out and
              re.search(r"output\s+Bluetooth$", out, re.M) and re.search(r"power at the latest event\s+battery$", out, re.M),
              "tools/calib.py radio: state bytes decoded")
        check(re.search(r"ms since the last radio byte\s+3000$", out, re.M), "tools/calib.py radio: 3000 ms since the last byte at the reset")
        want = [(str((140000 + 1000 * i) & 0xFFFF), c) for i, c in ((2, "3"), (3, "4"), (4, "5"), (5, "8"), (6, "5"), (7, "5"), (8, "6"))]
        check([(e[0], e[1]) for e in ev] == want + [("0", "14")] and "TIMEOUT" in ev[-2][2] and "reset seen" in ev[-1][2],
              f"tools/calib.py radio: 8 events oldest first, wrapped times, reset last ({ev})")
        check(serial not in out, "tools/calib.py radio prints no serial")
        # requests (sub 0x06): the serve model's log of 20 entries (the ring wrapped: the last 18 shown)
        rc, out, log = _run_calib(new_src, "calib_new", exe, U + ["requests"])
        check(rc == 0 and any(q[2:6] == bytes([0xF0, 6, 0, 0]) for q in log), "tools/calib.py requests: sends AA AA F0 06 00")
        ent = re.findall(r"^\s+(\d+)  ([0-9A-F]{2}) ([0-9A-F]{2})  (.*)$", out, re.M)
        check("18 of 18 entries (oldest in ring slot 2), 4 requests refused since cleared" in out and len(ent) == 18,
              f"tools/calib.py requests: header and 18 entries ({len(ent)})")
        check([(e[1], e[2]) for e in ent[:2]] == [("41", "01"), ("40", "01")] and ent[0][0] == str(256 * 12) and
              ent[-1][0] == str(256 * 29), "tools/calib.py requests: oldest first, times in 256 ms steps")
        text = {(e[1], e[2]): e[3] for e in ent}
        want = {("41", "01"): "power source -> battery", ("40", "01"): "output -> Bluetooth",
                ("20", "01"): "request queued: select profile 1 (slot 0)", ("22", "01"): "request polled by the radio: select",
                ("23", "01"): "request completed by the follow-up: select",
                ("30", "13"): "notification 0x13 connected to profile 2 (slot 1)",
                ("20", "03"): "request queued: idle",
                ("10", "02"): "profile key pressed: 0x7E02 select profile 1",
                ("21", "23"): "request REFUSED: another request pending (idle)",
                ("10", "0D"): "profile key pressed: 0x7E0D pair (connected or last-used)",
                ("25", "03"): "request DROPPED (timeout or link reset) or pending over 10 s (kept): idle",
                ("11", "0B"): "power/display/output key pressed: 0x7E0B power OFF",
                ("24", "03"): "request replaced: idle", ("31", "01"): "pairing on",
                ("21", "10"): "request REFUSED: radio has not said hello", ("21", "30"): "request REFUSED: bad slot"}
        bad = [(k, text.get(k), v) for k, v in want.items() if text.get(k) != v]
        check(not bad, f"tools/calib.py requests: events and reasons named ({bad})")
        check(serial not in out, "tools/calib.py requests prints no serial")
        rc, out, _ = _run_calib(new_src, "calib_new", exe, ["--unit", unit.replace("unit.json", "x.json"), "timing"])
        check(rc != 0, "tools/calib.py: missing unit file fails")
    print("calib.py compatibility (8082dae^ and tools/calib.py against the 0xF0 model): done")


def host_hybrid_tests():
    """Hybrid module (hybrid/): radio link vectors, state machines, settings writer, hybrid_task.c with a
    simulated radio; main and recovery."""
    cc = os.environ.get("CC", "cc")
    for variant in ("main", "recovery"):
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, f"host_hybrid_test_{variant}")
            srcs = ["tests/host_hybrid_test.c", "hybrid/hybrid_link.c", "hybrid/hybrid_logic.c",
                    "hybrid/hybrid_task.c", "hybrid/radio_record.c", "scan/settings_record.c"]
            if variant == "main":
                srcs.append("hybrid/settings_writer.c")
            define = "-DIKAROSU_VARIANT_MAIN=1" if variant == "main" else "-DIKAROSU_VARIANT_RECOVERY=1"
            cmd = [cc, "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                   "-fno-sanitize-recover=undefined", "-DHYBRID_HOST", "-DPLATFORM_HOST_MODEL", define,
                   "-Itests/hybrid_host", "-Ihybrid", "-Ikeys", "-Iscan", "-Iusb", "-Iplatform", *srcs, "-o", exe]
            r = subprocess.run(cmd, cwd=FW, capture_output=True, text=True)
            if r.returncode:
                print(r.stdout + r.stderr)
                check(False, f"host hybrid tests ({variant}): compile failed")
                continue
            r = subprocess.run([exe], capture_output=True, text=True)
            print(r.stdout.rstrip())
            check(r.returncode == 0, f"host hybrid tests ({variant}) failed")


PORT_C = os.path.join(FW, "third_party", "FreeRTOS-Kernel", "portable", "GCC", "ARM_CM0", "port.c")


def extract_tick_port(src, macro_h):
    """The ARM_CM0 port's tick code, verbatim, for the host: its SysTick constants, the CLKSOURCE selection
    (configSYSTICK_CLOCK_HZ), the tickless state and vPortSuppressTicksAndSleep, and vPortSetupTimerInterrupt.
    Register addresses go through host_mem(); asm statements become host_asm("insn")."""
    lines = src.splitlines()
    want = r"#define (portNVIC_SYSTICK_\w+|portNVIC_PEND_SYSTICK_\w+|portNVIC_INT_CTRL_REG|portMAX_24_BIT_NUMBER|portMISSED_COUNTS_FACTOR)\b"
    out = [l for l in macro_h.splitlines() + lines if re.match(want, l)]
    i = lines.index("#ifndef configSYSTICK_CLOCK_HZ")
    j = next(k for k in range(i, len(lines)) if lines[k].startswith("#endif"))
    out += lines[i:j + 1]
    i = lines.index("#if ( configUSE_TICKLESS_IDLE == 1 )")
    j = next(k for k in range(i, len(lines)) if "void vPortSetupTimerInterrupt( void )" in lines[k] and "weak" in lines[k])
    k = next(n for n in range(j, len(lines)) if lines[n] == "}")
    out += lines[i:k + 1]
    text = "\n".join(out) + "\n"
    text = re.sub(r"\(\s*\(\s*volatile uint32_t \*\s*\)\s*(0x[0-9a-fA-F]+)\s*\)",
                  r"( ( volatile uint32_t * ) host_mem( \1 ) )", text)
    text = re.sub(r'__asm volatile\s*\(\s*"([^"]*)"[^;]*;', r'host_asm( "\1" );', text)
    if re.search(r"(?<!host_mem\( )0xe000e", text) or "__asm" in text:
        raise ValueError("port.c tick code: unexpected register access or asm left")
    return text


def host_tick_tests():
    """RTOS tick across core-clock switches and STOP (platform.md "SysTick", hybrid.md 3, 9.4)."""
    cc = os.environ.get("CC", "cc")
    with tempfile.TemporaryDirectory() as tmp:
        try:
            inc = extract_tick_port(open(PORT_C).read(), open(os.path.join(os.path.dirname(PORT_C), "portmacro.h")).read())
        except (OSError, ValueError, StopIteration) as e:
            check(False, f"host tick tests: extracting the port's tick code failed: {e}")
            return
        open(os.path.join(tmp, "tick_port.inc"), "w").write(inc)
        exe = os.path.join(tmp, "host_tick_test")
        srcs = ["tests/host_tick_test.c", "hybrid/hybrid_hw.c", "hybrid/hybrid_link.c", "hybrid/hybrid_logic.c",
                "hybrid/radio_record.c", "platform/clock.c", "platform/timing.c"]
        cmd = [cc, "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
               "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-DPLATFORM_HOST_MODEL",
               "-Itests/tick_host", "-Ihybrid", "-Iscan", "-Iplatform", "-Icore", f"-I{tmp}", *srcs, "-o", exe]
        r = subprocess.run(cmd, cwd=FW, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout + r.stderr)
            check(False, "host tick tests: compile failed")
            return
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout.rstrip() + r.stderr.rstrip())
        check(r.returncode == 0, "host tick tests failed")


def hybrid_image_tests(elf):
    """hybrid.md: the module's handlers are in the image; the settings-record writer only in main."""
    spi = elf.symbol("SPI1_IRQHandler")
    if not spi or spi["bind"] == STB_WEAK:
        return
    for name in ("EXTI4_15_IRQHandler", "LPTIM1_IRQHandler"):
        s = elf.symbol(name)
        check(s and s["bind"] != STB_WEAK, f"{name} defined by the hybrid module")
    main_variant = elf.symbol("VIAL_DEFINITION") is not None
    writer = elf.symbol("s_writer") is not None
    check(writer == main_variant, f"settings-record writer present only in main (main={main_variant}, writer={writer})")
    print(f"hybrid image checks ({'main' if main_variant else 'recovery'}): handlers, writer {'in' if writer else 'absent'}")


def scan_image_tests(elf, data):
    """ec-scan.md "State and lifetime": the pass, its decision code and its two tables run from SRAM."""
    if not elf.symbol("scan_pass_cells"):
        return
    for name in ("scan_pass_cells", "scan_decide", "scan_row_mask", "scan_populated"):
        s = elf.symbol(name)
        check(s and data["addr"] <= s["value"] < data["addr"] + data["size"], f"{name} is RAM-resident")
    s = elf.symbol("TIM2_IRQHandler")
    check(s and s["bind"] != STB_WEAK, "TIM2_IRQHandler defined by the scan module")


def handler(elf, name):
    s = elf.symbol(name)
    return s


def image_tests(elf_path):
    bin_path = os.path.splitext(elf_path)[0] + ".bin"
    if not (os.path.exists(elf_path) and os.path.exists(bin_path)):
        check(False, f"{elf_path} / .bin missing: run firmware/build.sh first")
        return
    elf = Elf32(elf_path)
    image = open(bin_path, "rb").read()
    vec = struct.unpack_from("<48I", image, 0)

    # --- Vector table (platform.md "Vector table", test vectors 1-2) ---
    check(vec[0] == 0x20005000, f"vector word 0 = {vec[0]:#x}, want 0x20005000")
    image_end = BANK2 + len(image)
    check(vec[1] & 1 and 0x08010008 <= (vec[1] & ~1) < image_end, f"reset vector {vec[1]:#x} not Thumb inside image")
    # Packer acceptance rule (platform.md, The boot chain).
    check(0x20000000 < vec[0] <= 0x20005000 and vec[0] % 8 == 0, "packer: initial SP rule")
    check(elf.symbol("Reset_Handler")["value"] == vec[1], "vector 1 is Reset_Handler")
    default = elf.symbol("Default_Handler")["value"]
    reserved = {4, 5, 6, 7, 8, 9, 10, 12, 13, 16 + 19, 16 + 30}
    rtos = {11: "SVC_Handler", 14: "PendSV_Handler", 15: "SysTick_Handler"}
    modules = {23: "EXTI4_15_IRQHandler", 29: "LPTIM1_IRQHandler", 31: "TIM2_IRQHandler",
               41: "SPI1_IRQHandler", 47: "USB_IRQHandler"}
    seen = {}
    stubs = []
    for i in range(48):
        if i in (0, 1):
            continue
        if i in reserved:
            check(vec[i] == 0, f"reserved vector {i} = {vec[i]:#x}, want 0")
            continue
        check(vec[i] & 1, f"vector {i} = {vec[i]:#x} is not a Thumb address")
        if i in rtos:
            s = elf.symbol(rtos[i])
            check(s and s["value"] == vec[i] and vec[i] != default, f"vector {i} is {rtos[i]}")
            seen.setdefault(vec[i], []).append(i)
        elif i in modules:
            s = elf.symbol(modules[i])
            check(s and s["value"] == vec[i], f"vector {i} is {modules[i]}")
            if s and s["bind"] == STB_WEAK:
                check(vec[i] == default, f"{modules[i]} weak but not Default_Handler")
                stubs.append(modules[i])
            else:
                check(vec[i] != default, f"{modules[i]} defined but equal to Default_Handler")
                seen.setdefault(vec[i], []).append(i)
        else:
            check(vec[i] == default, f"vector {i} = {vec[i]:#x}, want Default_Handler {default:#x}")
    for addr, idx in seen.items():
        check(len(idx) == 1, f"vectors {idx} share handler {addr:#x}")
    if stubs:
        print(f"vector table: module handlers not implemented yet (reset on entry): {', '.join(stubs)}")

    # --- Identity string (platform.md "Image identity", test vector 3) ---
    check(image.count(b"IKAROSU|AHJX01|") == 1, "identity prefix must occur exactly once")
    check(b"DMKHHKB1|" not in image, "no DMKHHKB1| in the image")
    m = re.search(rb"IKAROSU\|AHJX01\|([^|\0]*)\|END\0", image)
    check(m is not None and len(m.group(0)) <= 64, "identity ends with |END + NUL within 64 bytes")
    if m:
        ver = m.group(1).decode()
        ok = re.fullmatch(r"\d\d\.\d\d\.\d\d-([0-9a-f]{7,}|dev)", ver) or re.fullmatch(r"[A-Za-z0-9._-]+", ver)
        check(ok, f"identity version {ver!r}")
        print(f"identity: {m.group(0)[:-1].decode()}")
    ident = elf.symbol("ikarosu_identity")
    ro = elf.section(".rodata")
    check(ident and ro["addr"] <= ident["value"] < ro["addr"] + ro["size"], "identity in read-only data")

    # --- Section placement (platform.md "Memory map and section placement", test vector 4) ---
    isr, text, data, bss = (elf.section(n) for n in (".isr_vector", ".text", ".data", ".bss"))
    check(isr["addr"] == BANK2 and isr["size"] == 192, ".isr_vector: 48 words at 0x08010000")
    check(text["addr"] == 0x080100C0, f".text starts at {text['addr']:#x}, want 0x080100C0")
    check(data["addr"] == RAM, ".data (incl. RAM code) starts at 0x20000000")
    check(data["addr"] % 4 == 0 and data["size"] % 4 == 0, ".data 4-byte aligned at both ends")
    sidata = elf.symbol("_sidata")["value"]
    check(sidata == image_end - data["size"], ".data image is the last thing in the .bin")
    check(sidata >= ro["addr"] + ro["size"], ".data image follows read-only data")
    check(bss["addr"] == data["addr"] + data["size"], ".bss follows .data")
    ebss = elf.symbol("_ebss")["value"]
    # .noinit (usb.md 7.5 sub 0x05, the radio record): right after .bss, not loaded, not cleared by the reset handler
    noinit = elf.section(".noinit")
    check(noinit is not None and noinit["addr"] == ebss and noinit["type"] == SHT_NOBITS,
          ".noinit follows .bss and is not loaded")
    rrec = elf.symbol("rrec")
    check(rrec and noinit and noinit["addr"] <= rrec["value"] < noinit["addr"] + noinit["size"] and rrec["size"] == 128,
          "the radio record with its request log (128 B) is in .noinit")
    enoinit = elf.symbol("_enoinit")["value"] if elf.symbol("_enoinit") else ebss
    check(enoinit <= RAM_END - 2048, f"end of static RAM {enoinit:#x} leaves < 2048 B for the main stack")
    check(ebss <= RAM_END - 2048, f"end of zeroed data {ebss:#x} leaves < 2048 B for the main stack")
    check(len(image) <= 65536, "image fits Bank 2")
    for s in elf.sections:
        if not (s["flags"] & SHF_ALLOC) or s["size"] == 0:
            continue
        a, e = s["addr"], s["addr"] + s["size"]
        in_flash = BANK2 <= a and e <= BANK2_END
        in_ram = RAM <= a and e <= RAM_END
        check(in_flash or in_ram, f"section {s['name']} at {a:#x} outside Bank 2 and SRAM")
        check(not (EEPROM <= a < EEPROM_END), f"section {s['name']} in the data EEPROM")
        check(not (a < BANK2 and a >= 0x08000000), f"section {s['name']} in Bank 1")
    for name in ("platform_reboot", "platform_erase_bank2_vector_page"):
        s = elf.symbol(name)
        check(s and data["addr"] <= s["value"] < data["addr"] + data["size"], f"{name} is RAM-resident")
    check(not any(s["name"] in ("malloc", "_sbrk", "pvPortMalloc") for s in elf.symbols), "no heap linked")

    scan_image_tests(elf, data)
    hybrid_image_tests(elf)

    # --- RAM-code rule (test vector 5) ---
    check(check_ramcode.main(elf_path) == 0, "RAM code calls flash code outside the allow-list")


def main():
    elf_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(FW, "build", "ikarosu-fw.elf")
    host_c_tests()
    host_scan_tests()
    host_hybrid_tests()
    host_tick_tests()
    image_tests(elf_path)
    # keys/usb/vial suite (its own runner: per-variant C harness, ported recovery tests, image checks)
    import subprocess
    if subprocess.run([sys.executable, os.path.join(FW, "tests", "test_kuv.py"), os.path.dirname(elf_path)]).returncode:
        failures.append("keys/usb/vial suite")
    # unit identity (K3) and the .hfb packer against the CLI's container checks
    bin_path = os.path.splitext(elf_path)[0] + ".bin"
    if subprocess.run([sys.executable, os.path.join(FW, "tests", "test_pack_identity.py"), bin_path]).returncode:
        failures.append("pack/identity suite")
    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("all firmware host tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
