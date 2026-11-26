#!/usr/bin/env python3
"""Serve the recovery image's protocol core to the official HHKB Keymap Tool in the throwaway VM.

Uses openhhkb's vhhkb (virtual HID device inside the tart VM, see openhhkb tools/vhhkb). The virtual
keyboard is declared with the recovery image's own descriptors (parsed from pfu_usb.c), and every
vendor-channel report the tool sends is answered by pfu_proto via build/proto_cli. No real keyboard
is involved.

    python3 recovery/tests/vm/vm_tool_test.py [--vm admin@<ip>] [--handoff disconnect|stay]

On E0 the real firmware resets into Bank 1; with --handoff disconnect (default) the virtual device is
removed after the ack, like the real one.
"""
import argparse
import datetime as dt
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[3]
USB_C = ROOT / "recovery/keyboard/modules/pfu/pfu_usb.c"
CLI = ROOT / "build/proto_cli"
VM_BIN = "~/vhhkb/vhhkb"


def arr(text, name):
    body = re.search(name + r"\[\d*\] = \{(.*?)\};", text, re.S).group(1)
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    return bytes(int(x, 0) for x in re.findall(r"0x[0-9A-Fa-f]+|\b\d+\b", body))


def ssh(vm, password):
    askpass = pathlib.Path(tempfile.gettempdir()) / "ikarosu-vm-askpass.sh"
    askpass.write_text(f"#!/bin/sh\necho '{password}'\n")
    askpass.chmod(0o700)
    env = dict(os.environ, SSH_ASKPASS=str(askpass), SSH_ASKPASS_REQUIRE="force", DISPLAY="x")
    opts = ["-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null", "-o", "LogLevel=ERROR"]
    return ["ssh", *opts, vm], env


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--vm", default="admin@192.168.64.3")
    ap.add_argument("--password", default=os.environ.get("VHHKB_PASSWORD", "admin"))
    ap.add_argument("--handoff", choices=("disconnect", "stay", "bank1"), default="bank1",
                    help="after E0: drop the device, keep answering as the app, or emulate the Bank 1 updater")
    ap.add_argument("--dip", type=lambda s: int(s, 0), default=0x11, help="DIP bits reported by 0x05 (SW1+SW5)")
    args = ap.parse_args()
    if not CLI.exists():
        sys.exit("build/proto_cli missing: run recovery/tests/run_tests.py first")

    src = USB_C.read_text()
    dev = arr(src, "desc_device")
    vid, pid, bcd = dev[8] | dev[9] << 8, dev[10] | dev[11] << 8, dev[12] | dev[13] << 8
    reports = [arr(src, f"hid_report{i}") for i in range(3)]

    core = subprocess.Popen([str(CLI)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
    cmd, env = ssh(args.vm, args.password)
    vm = subprocess.Popen(cmd + [VM_BIN], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=env, bufsize=1)

    logdir = ROOT / "build/vm"
    logdir.mkdir(parents=True, exist_ok=True)
    logpath = logdir / f"{dt.datetime.now():%Y%m%d-%H%M%S}.jsonl"
    log = logpath.open("w")
    t0 = time.monotonic()

    def record(d, iface, data, **extra):
        rec = {"t": round(time.monotonic() - t0, 4), "dir": d, "if": iface, "hex": data.hex(), **extra}
        log.write(json.dumps(rec) + "\n")
        log.flush()
        print(f"{rec['t']:9.3f} {d:3} if{iface} {data[:16].hex(' ')}{' ...' if len(data) > 16 else ''}", flush=True)

    def send(line):
        vm.stdin.write(line + "\n")
        vm.stdin.flush()

    for n, desc in enumerate(reports):
        send("\t".join(str(x) for x in ["DEV", n, f"0x{vid:04x}", f"0x{pid:04x}", f"0x{bcd:04x}", "0x0bad3000",
                                          "HHKB-Hybrid", "PFU Limited", desc.hex()]))
    send("GO")
    print(f"[vm] declared {vid:04x}:{pid:04x}; logging to {logpath.relative_to(ROOT)}", file=sys.stderr)

    bank1 = False
    fw = bytearray()
    fw_size = 0

    def bank1_reply(data):
        """Minimal Bank 1 updater stand-in: ack E1/E2/E3 and reassemble the image (as openhhkb's responder)."""
        nonlocal fw_size
        cmd, ln = data[2], data[4]
        r = bytearray(64)
        r[0:6] = bytes([0x55, 0x55, cmd, 0, 0, 0])
        if cmd == 0xE1:
            fw_size = int.from_bytes(data[5:9], "little")
            fw[:] = data[9:11]
        elif cmd == 0xE2:
            fw.extend(data[7:5 + ln])
            r[5], r[6], r[7] = 2, data[5], data[6]
        elif cmd == 0xE3:
            record("event", 2, b"", note=f"Bank 1 stand-in received {len(fw)} of {fw_size + 2} bytes")
            (logdir / "received.hfb").write_bytes(bytes(fw))
        elif cmd in (0x01, 0x02, 0x05, 0x06):
            return None  # let the app core answer identity queries
        return bytes(r)

    try:
        for line in vm.stdout:
            f = line.rstrip("\n").split("\t")
            if f[0] != "OUT":
                print(f"[vhhkb] {' '.join(f)}", file=sys.stderr)
                continue
            iface, data = int(f[1]), bytes.fromhex(f[4] if len(f) > 4 else "")
            logged = data[:7] if data[:3] == b"\xaa\xaa\xe2" else data  # never log firmware blocks
            record("out", iface, logged)
            if iface != 2:
                continue
            if bank1:
                rb = bank1_reply(data)
                if rb is not None:
                    record("in", 2, rb)
                    send(f"IN\t2\t{rb.hex()}")
                    continue
            core.stdin.write(f"{args.dip:x} {data.hex()}\n")
            core.stdin.flush()
            parts = core.stdout.readline().split()
            for r in parts[1:]:
                rb = bytes.fromhex(r)
                record("in", 2, rb)
                send(f"IN\t2\t{r}")
            if parts and parts[0] == "1":
                record("event", 2, b"", note="E0 acked: real firmware writes the stock EEPROM flags and resets into Bank 1")
                if args.handoff == "disconnect":
                    time.sleep(0.1)
                    break
                bank1 = args.handoff == "bank1"
    except KeyboardInterrupt:
        pass
    finally:
        try:
            send("QUIT")
        except Exception:
            pass
        vm.terminate()
        core.terminate()
        log.close()


if __name__ == "__main__":
    main()
