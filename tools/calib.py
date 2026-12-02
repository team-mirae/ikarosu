#!/usr/bin/env python3
"""Read calibration data from a keyboard running an ikarosu build with diagnostics (command 0xF0). Read-only.

Needs DIP SW5 ON: with SW5 OFF the clean-room firmware (firmware/) answers 0xF0 like stock (unknown command), and
this tool reports "no reply" (archived-docs/20261202/spec/usb.md 7.5, dip.md). It never prints a keyboard's serial: name the keyboard
with --unit <unit file> (the serial is read from the file, e.g. local/test-keyboard.json) or --target <serial>.

    uv run --no-project --with 'hidapi==0.14.0.post4' python tools/calib.py --unit local/test-keyboard.json eeprom
    uv run --no-project --with 'hidapi==0.14.0.post4' python tools/calib.py --unit local/test-keyboard.json readings [--reset]

`eeprom` prints the factory tables at 0x08081000 / 0x08081100 / 0x08081200 (128 s16 each, index col*8+row)
and the words at 0x08081300-0x0808133F. `thresholds` prints each key's power-up rest level and factory actuation point in use.
`readings` prints dmk's last/min/max reading per key since boot
(or since --reset). Keys are labelled with the JIS legend (archived-docs/20261202/dmk-jis-report.md).
Newer firmware (firmware/, 2026-12-01) also answers: `learned` (kinds 5, 6, 3, 7: learned rest, rest samples
counted, threshold, logical-state changes) and `timing` (sub 0x04: op-amp warm-up, pass duration, op-amp off time
in 4 MHz ticks, error counts, passes).
`radio` (2026-12-01) prints the radio record (sub 0x05, usb.md 7.5): the Bluetooth radio link's counters, its state
at the latest event and the last 8 events. It survives a reset (not a power loss: never remove the batteries before
reading it). `readings --reset` (sub 0x03) clears it too.
`chatter` (2026-12-01) lists every key with kinds 7-11 (usb.md 7.5): logical-state changes, short presses (released
< 20 ms after they began), quick re-presses (< 30 ms after the key's release), the highest reading while up and the
lowest while down, sorted by short presses plus quick re-presses (most first). With each key's threshold T (kind 3)
and its margins: T - (highest while up) and (lowest while down) - (T - 50). A small or negative margin shows a key
whose readings come close to, or cross, its press or release point. Counted since boot or `readings --reset`.
`requests` (2026-12-01) prints the request log (sub 0x06, usb.md 7.5), kept and cleared with the radio record: the
last 18 Bluetooth/power key presses, control requests (queued, refused and why, polled, completed, replaced,
dropped or pending over 10 s), notifications, pairing, output and power-source changes, oldest first.
`stacks` (2026-12-02) prints each stack's high-water mark (sub 0x07): bytes never used since boot by the usb, key,
scan and idle tasks and the main stack (interrupts). Plugging USB in while OFF resets the keyboard and loses them.
"""
import argparse
import struct
import sys
import time

import hid

LEGEND = {  # stock index col*8+row -> key (from the verified JIS matrix table)
    4: "Esc", 28: "1", 20: "2", 36: "3", 44: "4", 52: "5", 60: "6", 92: "7", 68: "8", 76: "9", 84: "0",
    100: "-", 116: "^", 108: "¥", 106: "BS", 2: "Tab", 26: "Q", 18: "W", 34: "E", 42: "R", 50: "T", 58: "Y",
    90: "U", 66: "I", 74: "O", 82: "P", 98: "@", 114: "[", 104: "Enter", 0: "Ctrl", 24: "A", 16: "S", 32: "D",
    40: "F", 48: "G", 56: "H", 88: "J", 64: "K", 72: "L", 80: ";", 96: ":", 112: "]", 3: "LShift", 27: "Z",
    19: "X", 35: "C", 43: "V", 51: "B", 59: "N", 91: "M", 67: ",", 75: ".", 83: "/", 99: "_", 115: "↑",
    107: "RShift", 12: "LFn", 9: "半角", 25: "◇", 8: "LAlt", 11: "無変換", 49: "Space", 89: "変換", 65: "かな",
    73: "RAlt", 81: "RFn", 97: "←", 113: "↓", 105: "→",
}


def open_target(serial):
    for d in hid.enumerate(0x04FE, 0x0022):
        if d["usage_page"] != 0xFF00 or d["usage"] != 0x01:
            continue
        h = hid.device()
        h.open_path(d["path"])
        r = xfer(h, 0x02, 0, b"")
        if r[30:46].split(b"\0")[0].decode() == serial:
            return h
        h.close()
    sys.exit("no keyboard with the given serial (is it plugged in, with the stock USB identity?)")


def xfer(h, cmd, sub, data):
    h.write(b"\0" + bytes([0xAA, 0xAA, cmd, sub, len(data)]) + data + bytes(59 - len(data)))
    t = time.time()
    while time.time() - t < 2:
        r = bytes(h.read(64, 200))
        if r[:3] == bytes([0x55, 0x55, cmd]):
            if r[3] != 0:
                sys.exit(f"keyboard refused 0x{cmd:02X} (reply {r[:6].hex(' ')}): is diagnostics in this build?")
            return r
    sys.exit(f"no reply to 0x{cmd:02X} (firmware/: is DIP SW5 ON?)")


def eeprom(h, off, n):
    out = b""
    while n:
        k = min(n, 58)
        r = xfer(h, 0xF0, 1, struct.pack("<HB", off, k))
        out += r[6:6 + r[5]]
        off += k
        n -= k
    return out


RADIO_EVENTS = {1: "hello", 2: "command from the radio", 3: "reply complete", 4: "notification",
                5: "attention pulse", 6: "TIMEOUT", 7: "SPI overrun/framing error", 8: "input-queue overflow",
                9: "output change", 10: "power-source change", 11: "OFF entered", 12: "STOP entered", 13: "wake",
                14: "reset seen"}
RADIO_COMMANDS = {0x01: "hello", 0x02: "poll", 0x03: "pair/idle follow-up", 0x05: "battery", 0x06: "select follow-up"}
RADIO_LINK = {0: "no hello yet", 1: "idle", 2: "request pending", 3: "request polled", 4: "reply in progress"}
RESET_HW = {0: "no reset flag", 1: "low-power reset", 2: "window watchdog", 3: "independent watchdog",
            4: "software reset", 5: "power-on/brown-out", 6: "NRST pin", 7: "option-byte load", 8: "firewall"}
RESET_FW = {0: "", 1: "fault or unexpected interrupt", 2: "other (before 2026-12-02 also RTOS assert/stack overflow)",
            3: "radio unresponsive at wake", 4: "USB power while OFF from battery", 5: "ADC timeouts",
            6: "reboot (reset key or VIA)", 7: "RTOS stack overflow", 8: "RTOS assert"}
STACKS = [("usb task", 2048), ("key task", 1536), ("scan task", 1024), ("idle task", 320), ("main stack", None)]


def stack_lines(data):
    """The 10 bytes of sub 0x07 -> printable lines (unused bytes since boot per stack)."""
    out = []
    for (name, size), free in zip(STACKS, struct.unpack("<5H", data)):
        used = f", {size - free} of {size} B used" if size else ""
        out.append(f"{name:<11} {free:5} B never used{used}")
    return out


def notification_name(v):
    if v == 0:
        return "none"
    if v == 0x01:
        return "disconnected"
    if v == 0x02:
        return "pairing started (advertising)"
    if v & 0x0F == 0x03 and v >> 4 <= 3:
        return f"connected to profile {(v >> 4) + 1} (slot {v >> 4})"
    return "other"


KEYS = {0x02: "select profile 1", 0x03: "select profile 2", 0x04: "select profile 3", 0x05: "select profile 4",
        0x06: "pair profile 1", 0x07: "pair profile 2", 0x08: "pair profile 3", 0x09: "pair profile 4",
        0x0A: "show battery", 0x0B: "power OFF", 0x0C: "sleep", 0x0D: "pair (connected or last-used)",
        0x0E: "show profile", 0x0F: "next profile", 0x10: "toggle output", 0x11: "output to USB"}
REQ_KINDS = {1: "select", 2: "pair", 3: "idle"}
REFUSALS = {1: "radio has not said hello", 2: "another request pending", 3: "bad slot", 4: "powered off", 5: "other"}


def request_kind(k):
    return REQ_KINDS.get(k, f"kind {k}")


def request_event(ev, arg):
    """One request-log entry (usb.md 7.5 sub 0x06) -> text."""
    if ev in (0x10, 0x11):
        what = "profile key" if ev == 0x10 else "power/display/output key"
        return f"{what} pressed: 0x{0x7E00 + arg:04X} {KEYS.get(arg, 'unknown')}"
    if ev == 0x20:
        kind, slot = arg & 0x0F, arg >> 4
        where = "" if kind == 3 else f" profile {slot + 1} (slot {slot})"
        return f"request queued: {request_kind(kind)}{where}"
    if ev == 0x21:
        reason, low = arg >> 4, arg & 0x0F
        why = REFUSALS.get(reason, f"reason {reason}")
        if reason == 2:
            why += f" ({request_kind(low)})"
        return f"request REFUSED: {why}"
    if ev == 0x22:
        return f"request polled by the radio: {request_kind(arg)}"
    if ev == 0x23:
        return f"request completed by the follow-up: {request_kind(arg)}"
    if ev == 0x24:
        return f"request replaced: {request_kind(arg)}"
    if ev == 0x25:
        return f"request DROPPED (timeout or link reset) or pending over 10 s (kept): {request_kind(arg)}"
    if ev == 0x30:
        return f"notification 0x{arg:02X} {notification_name(arg)}"
    if ev == 0x31:
        return "pairing " + ("on" if arg else "off")
    if ev == 0x40:
        return "output -> " + ("Bluetooth" if arg else "USB")
    if ev == 0x41:
        return "power source -> " + ("battery" if arg else "USB")
    return f"unknown event 0x{ev:02X} (argument 0x{arg:02X})"


def request_log(d):
    """The 58 bytes of sub 0x06 -> printable lines."""
    used, oldest, refused = d[0], d[1], d[2] | d[3] << 8
    lines = [f"  {used} of 18 entries (oldest in ring slot {oldest}), {refused} requests refused since cleared",
             "  oldest first; time = ms since the boot it happened in, in steps of 256 ms, wrapping every 65.5 s:"]
    for i in range(min(used, 18)):
        ev, arg, t = d[4 + 3 * i], d[5 + 3 * i], d[6 + 3 * i]
        lines.append(f"    {t * 256:6}  {ev:02X} {arg:02X}  {request_event(ev, arg)}")
    return lines


def radio_record(d):
    """The 56 bytes of sub 0x05 -> printable lines (usb.md 7.5)."""
    (ver, resets, cause, power, rx, exch, pulses, supp, tmo, spi, ovf, queued, fetched, cmd, notif, link, out, prof,
     flags, ms) = struct.unpack("<4BI8H6BH", d[:32])
    hw, fw = cause & 0x0F, cause >> 4
    why = RESET_HW.get(hw, f"code {hw}") + (f"; firmware: {RESET_FW.get(fw, f'code {fw}')}" if fw else "")
    fl = [n for b, n in ((0, "pairing"), (1, "connected"), (2, "OFF"), (3, "STOP entered"), (4, "hello")) if flags >> b & 1]
    rows = [
        ("record version", ver),
        ("resets survived", resets),
        ("reset cause, latest boot", f"0x{cause:02X} {why}"),
        ("power at the latest event", "battery" if power else "USB"),
        ("bytes from the radio", rx),
        ("exchanges completed", exch),
        ("attention pulses sent", pulses),
        ("attention suppressed (rate limit)", supp),
        ("link timeouts", tmo),
        ("SPI overruns/framing errors", spi),
        ("input-queue overflows (resyncs)", ovf),
        ("key packets queued", queued),
        ("key packets fetched", fetched),
        ("last command from the radio", f"0x{cmd:02X} {RADIO_COMMANDS.get(cmd, 'none' if cmd == 0 else 'unknown')}"),
        ("last notification", f"0x{notif:02X} {notification_name(notif)}"),
        ("link state", f"{link} {RADIO_LINK.get(link, 'unknown')}"),
        ("output", "Bluetooth" if out else "USB"),
        ("active profile", "none" if prof == 0xFF else f"{prof + 1} (slot {prof})"),
        ("flags", f"0x{flags:02X} " + (", ".join(fl) or "none")),
        ("ms since the last radio byte", "never / over 65 s" if ms == 0xFFFF else ms),
    ]
    lines = [f"  {k:34} {v}" for k, v in rows]
    lines.append("  events, oldest first (ms since the boot they happened in, 16-bit, wrapping; STOP time not counted):")
    for i in range(8):
        code, t = d[32 + 3 * i], d[33 + 3 * i] | d[34 + 3 * i] << 8
        if code:
            lines.append(f"    {t:6}  {code:2} {RADIO_EVENTS.get(code, 'unknown')}")
    return lines


def kinds(h, ks):
    """Per-key values (sub 0x02) for each kind in `ks`: a list of 128 values per kind."""
    rows = []
    for kind in ks:
        v = []
        for s in range(0, 128, 29):
            r = xfer(h, 0xF0, 2, bytes([kind, s, min(29, 128 - s)]))
            v += struct.unpack(f"<{r[5] // 2}H", r[6:6 + r[5]])
        rows.append(v)
    return rows


def chatter_lines(changes, short, quick, up_max, down_min, thresh):
    """Kinds 7-11 and 3 (128 values each) -> printable lines, keys sorted by short + quick (most first)."""
    order = list(LEGEND)
    keys = sorted(LEGEND, key=lambda i: (-(short[i] + quick[i]), -changes[i], order.index(i)))
    lines = ["key       idx  changes   short   quick  max-up  min-down  thresh  up-margin  down-margin",
             "  (short: released < 20 ms after the press; quick: pressed < 30 ms after the release; margins:",
             "   thresh - max-up and min-down - (thresh - 50); - = no threshold (fallback) or nothing seen)"]
    for i in keys:
        t = thresh[i]
        up = "-" if t == 0 or up_max[i] == 0 else str(t - up_max[i])
        down = "-" if t == 0 or down_min[i] == 0xFFFF else str(down_min[i] - (t - 50))
        dm = "-" if down_min[i] == 0xFFFF else str(down_min[i])
        lines.append(f"  {LEGEND[i]:>7} [{i:3}] {changes[i]:7} {short[i]:7} {quick[i]:7} {up_max[i]:7} {dm:>9} {t:7}"
                     f" {up:>10} {down:>12}")
    return lines


def table(rows, title):
    print(title)
    for i in sorted(LEGEND, key=lambda i: list(LEGEND).index(i)):
        print(f"  {LEGEND[i]:>7} [{i:3}] " + "  ".join(f"{r[i]:6}" for r in rows))


def main():
    ap = argparse.ArgumentParser()
    who = ap.add_mutually_exclusive_group(required=True)
    who.add_argument("--target", help="the keyboard's PFU serial")
    who.add_argument("--unit", help="a unit file (JSON with 'serial'); the serial is not printed")
    ap.add_argument("what", choices=["eeprom", "readings", "thresholds", "learned", "timing", "radio", "requests",
                                    "chatter", "stacks"])
    ap.add_argument("--reset", action="store_true")
    a = ap.parse_args()
    if a.unit:
        import json
        try:
            with open(a.unit, encoding="utf-8") as f:
                a.target = json.load(f)["serial"]
        except (OSError, ValueError, KeyError, TypeError):
            sys.exit("unit file missing, unreadable or without a serial")
    h = open_target(a.target)
    if a.what == "eeprom":
        t = [struct.unpack("<128h", eeprom(h, 0x1000 + 0x100 * k, 256)) for k in range(3)]
        table(t, "key       idx   0x1000  0x1100  0x1200   (signed 16-bit)")
        tail = eeprom(h, 0x1300, 0x40)
        print("0x08081300:", tail.hex(" "))
    elif a.what == "thresholds":
        rows = []
        for kind in (4, 3):
            v = []
            for s in range(0, 128, 29):
                r = xfer(h, 0xF0, 2, bytes([kind, s, min(29, 128 - s)]))
                v += struct.unpack(f"<{r[5] // 2}H", r[6:6 + r[5]])
            rows.append(v)
        table(rows, "key       idx     rest  thresh   (thresh 0 = dmk's default)")
    elif a.what == "learned":
        rows = []
        for kind in (5, 6, 3, 7):
            v = []
            for s in range(0, 128, 29):
                r = xfer(h, 0xF0, 2, bytes([kind, s, min(29, 128 - s)]))
                v += struct.unpack(f"<{r[5] // 2}H", r[6:6 + r[5]])
            rows.append(v)
        table(rows, "key       idx     rest  samples thresh changes   (thresh 0 = fallback decides)")
    elif a.what == "chatter":
        changes, short, quick, up_max, down_min, thresh = kinds(h, (7, 8, 9, 10, 11, 3))
        print("\n".join(chatter_lines(changes, short, quick, up_max, down_min, thresh)))
    elif a.what == "radio":
        r = xfer(h, 0xF0, 5, b"")
        if r[5] != 56:
            sys.exit(f"radio record: {r[5]} bytes, expected 56")
        print("radio record (sub 0x05)")
        print("\n".join(radio_record(r[6:6 + 56])))
    elif a.what == "requests":
        r = xfer(h, 0xF0, 6, b"")
        if r[5] != 58:
            sys.exit(f"request log: {r[5]} bytes, expected 58")
        print("request log (sub 0x06)")
        print("\n".join(request_log(r[6:6 + 58])))
    elif a.what == "stacks":
        r = xfer(h, 0xF0, 7, b"")
        if r[3] != 0 or r[5] != 10:
            sys.exit("stacks: no reply (firmware before 2026-12-02, or SW5 OFF)")
        print("stack high-water marks (sub 0x07)")
        print("\n".join(stack_lines(r[6:16])))
    elif a.what == "timing":
        r = xfer(h, 0xF0, 4, b"")
        v = struct.unpack("<8HIBB", r[6:6 + 22])
        names = ["warm-up, latest pass", "warm-up, minimum", "warm-up, maximum", "pass duration, latest",
                 "pass duration, maximum", "op-amp off before latest pass", "passes ended by ADC timeout",
                 "invalid samples"]
        for name, x in zip(names, v[:8]):
            us = "" if name.startswith(("passes", "invalid")) or x == 0xFFFF else f"  ({x / 4:.2f} us)"
            print(f"  {name:32} {x:6}{us}")
        print(f"  {'completed passes':32} {v[8]:6}")
        print(f"  {'power':32} {'battery' if v[9] else 'USB'}")
        print(f"  {'scan-rate index':32} {v[10]:6}")
    else:
        if a.reset:
            xfer(h, 0xF0, 3, b"")
            print("min/max reset (and the radio record and request log cleared)")
            return
        rows = []
        for kind in range(3):
            v = []
            for s in range(0, 128, 29):
                r = xfer(h, 0xF0, 2, bytes([kind, s, min(29, 128 - s)]))
                v += struct.unpack(f"<{r[5] // 2}H", r[6:6 + r[5]])
            rows.append(v)
        table(rows, "key       idx     last     min     max")


if __name__ == "__main__":
    main()
