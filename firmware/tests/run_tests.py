#!/usr/bin/env python3
"""Host tests for the clean-room firmware (firmware/).

1. C tests on the host compiler with a register model (tests/host_platform_test.c): SW6 debounce timing and
   vectors, HCLK from RCC, the clock-tree register sequence, the SW6 recovery path and page erase.
2. Checks on the built image (run firmware/build.sh first): vector table layout, the packer's acceptance
   rule, the identity string, section placement against docs/spec/platform.md's memory map, the RAM-code rule.
3. Hybrid host tests (tests/host_hybrid_test.c, both variants) and hybrid image checks.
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
        srcs = ["tests/host_scan_test.c"] + [f"scan/{n}.c" for n in
                                             ("scan_ram", "scan_logic", "scan_hw", "settings_record")]
        cmd = [cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-DPLATFORM_HOST_MODEL",
               "-Iplatform", "-Iscan", *srcs, "-o", exe]
        r = subprocess.run(cmd, cwd=FW, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout + r.stderr)
            check(False, "host scan tests: compile failed")
            return
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout.rstrip())
        check(r.returncode == 0, "host scan tests failed")


def host_hybrid_tests():
    """Hybrid module (hybrid/): radio link vectors, state machines, settings writer, hybrid_task.c with a
    simulated radio; main and recovery."""
    cc = os.environ.get("CC", "cc")
    for variant in ("main", "recovery"):
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, f"host_hybrid_test_{variant}")
            srcs = ["tests/host_hybrid_test.c", "hybrid/hybrid_link.c", "hybrid/hybrid_logic.c",
                    "hybrid/hybrid_task.c", "scan/settings_record.c"]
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
