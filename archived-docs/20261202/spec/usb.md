> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Spec: USB device (descriptors, HID reports, report pipeline, suspend and wake)

Status: written 2026-12-01 from the reference build `ref-dmk-6cdd1ce` (main image byte-identical to
`local/reference/ref-dmk-6cdd1ce/ikarosu-main-<serial>-bank2.bin`; recovery image rebuilt from the same tree).
Board: HHKB Professional HYBRID Type-S JIS (STM32L072, USB full-speed device, no external crystal).

Related specs: [hybrid.md](hybrid.md) (Bluetooth output, battery, STOP), [keys.md](keys.md) (how key events become
the keyboard state this spec sends), [vial.md](vial.md) (what Vial requests mean), [eeprom.md](eeprom.md),
[indicators.md](indicators.md), [tasks.md](tasks.md), [platform.md](platform.md) (clock tree).

## 1. Purpose

Present the keyboard to a USB host exactly as the stock PFU HHKB-Hybrid does (same IDs, same descriptors, so the
official HHKB Keymap Tool and the ikarosu CLI find it), plus, in the main build, a Vial interface and a working
NKRO report. Carry keyboard and consumer-key state to the host in order, without losing the final state; carry
the PFU vendor channel and the Vial channel; follow USB suspend/resume and wake the host from a keypress.

## 2. Variants and build options

| | recovery (default build) | main (`IKAROSU_VARIANT=main`) |
|---|---|---|
| HID interfaces | 3: keyboard, Multi-Media, PFU vendor | 4: the same three plus Vial (interface 3) |
| `iSerialNumber` | 0 (none) | 3, string `vial:f64c2b3c` |
| Keyboard input path | always the 8-byte boot report on interface 0 | boot report on interface 0 only while the host selected boot protocol on interface 0; otherwise NKRO report 2 on interface 1 |
| Multi-Media report 2 item | stock (Input Data,Array) | patched to Input Data,Var (one byte changed) |
| USB power saving | follows the settings flag (default on, see 10) | never on USB power |
| Keyboard report queue depth | 16 | 12 |
| bada-tide on the vendor channel | absent | present (docs/tide.md) |
| Diagnostic command 0xF0 (7.5; revised 2026-12-01) | answered while DIP SW5 is ON | answered while DIP SW5 is ON |

Build option, either variant: USB identity override (docs/usb-identity.md). When set at build time, the
served device descriptor carries other `idVendor`, `idProduct`, `bcdDevice` (bytes 8-13), interface 0's HID
descriptor carries another `bCountryCode` (configuration byte 22), and strings 1 and 2 are the given manufacturer
and product (printable ASCII, 1-31 characters). Everything else is unchanged. Default: stock identity.

Absent in all ikarosu builds (compiled out; an implementation must not add them): mouse, gamepad, MIDI, CDC,
debug console interface, dmk's own descriptors, the SW1 "paranoid mode" that would hide interfaces, the
SOF-locked scan timer (no SOF callback is used), report diagnostics.

## 3. Device-level behaviour

- Full speed, bus powered, crystal-less: USB runs from HSI48 trimmed by the CRS to the host's SOF (RM0376 CRS:
  `SYNCSRC` = USB SOF, `RELOAD` = 47999, `FELIM` = 34, `TRIM` start 32, `AUTOTRIMEN` and `CEN` set; HSI48 selected
  as the 48 MHz clock, `SYSCFG_CFGR3.ENREF_HSI48` set). The system clock must be 32 MHz whenever the USB
  peripheral is running (platform.md).
- USB interrupt priority: NVIC level 2 of 0-3 (0 highest). The interrupt only records events and wakes the USB
  task; all class handling runs in the USB task.
- The device stack is torn down whenever the board runs on battery and brought back when USB power returns
  (section 9.3). It is never torn down on USB power, not even in soft-OFF (hybrid.md): the keyboard stays
  enumerated.
- Endpoint 0 max packet size 64.

## 4. Descriptors (byte-exact)

Values below were dumped from the images' read-only data and the run-time edits applied; they equal the stock
A2.49 capture in `recovery/tests/reference/pd-kb820ws-a249-descriptors.json` wherever the variant is stock.

### 4.1 Device descriptor

Recovery (stock, 18 bytes):

```
12 01 10 01 00 00 00 40 FE 04 22 00 01 00 01 02 00 01
```

USB 1.10, class/subclass/protocol 0 (per interface), EP0 64, VID 0x04FE (PFU), PID 0x0022, bcdDevice 0x0001,
iManufacturer 1, iProduct 2, iSerialNumber 0, one configuration.

Main: identical except byte 16 (`iSerialNumber`) = 03:

```
12 01 10 01 00 00 00 40 FE 04 22 00 01 00 01 02 03 01
```

### 4.2 Configuration descriptor

Recovery (stock, wTotalLength 91 = 0x5B, 3 interfaces):

```
09 02 5B 00 03 01 00 A0 32
09 04 00 00 01 03 01 01 05      interface 0: HID, boot subclass, keyboard protocol, iInterface 5
09 21 11 01 0F 01 22 41 00      HID 1.11, bCountryCode 0x0F (Japan), report descriptor 65 bytes
07 05 81 03 08 00 01            EP 0x81 IN, interrupt, 8 bytes, bInterval 1
09 04 01 00 01 03 00 00 06      interface 1: HID, no subclass, iInterface 6
09 21 11 01 00 01 22 8E 00      HID 1.11, country 0, report descriptor 142 bytes
07 05 82 03 20 00 01            EP 0x82 IN, interrupt, 32 bytes, bInterval 1
09 04 02 00 02 03 00 00 00      interface 2: HID, 2 endpoints, no string
09 21 11 01 00 01 22 22 00      HID 1.11, country 0, report descriptor 34 bytes
07 05 83 03 40 00 01            EP 0x83 IN, interrupt, 64 bytes, bInterval 1
07 05 04 03 40 00 01            EP 0x04 OUT, interrupt, 64 bytes, bInterval 1
```

Configuration attributes: `bConfigurationValue` 1, `iConfiguration` 0, `bmAttributes` 0xA0 (bus powered, remote
wakeup supported), `bMaxPower` 0x32 (100 mA).

Main (wTotalLength 123 = 0x7B, `bNumInterfaces` 4): the 91 bytes above with bytes 2-4 changed to `7B 00 04`,
followed by:

```
09 04 03 00 02 03 00 00 00      interface 3: HID, 2 endpoints, no subclass, no string
09 21 11 01 00 01 22 22 00      HID 1.11, country 0, report descriptor 34 bytes
07 05 85 03 20 00 01            EP 0x85 IN, interrupt, 32 bytes, bInterval 1
07 05 06 03 40 00 01            EP 0x06 OUT, interrupt, 64 bytes, bInterval 1
```

The Vial OUT endpoint is deliberately 64 bytes although Vial sends 32-byte reports: a 32-byte packet is then a
short packet, which ends the receive transfer at once. With a 32-byte endpoint the device would answer only every
second request (the receive buffer is 64 bytes and a full-size packet would not end the transfer).

### 4.3 HID report descriptors

Interface 0 (65 bytes, stock, both variants): boot-compatible keyboard, 8-byte input
(modifiers, reserved, 6 keys 0x00-0xFF), 1-byte LED output (5 LEDs + 3 padding).

```
05 01 09 06 A1 01 05 07 19 E0 29 E7 15 00 25 01 75 01 95 08 81 02 95 01 75 08 81 01
95 05 75 01 05 08 19 01 29 05 91 02 95 01 75 03 91 03 95 06 75 08 15 00 26 FF 00 05
07 19 00 2A FF 00 81 00 C0
```

Interface 1 (142 bytes). Recovery, stock:

```
05 01 05 0C 09 01 A1 01 85 01 15 00 25 01 75 01 95 08 09 6F 09 70 09 30 09 B7 09 E2
09 E9 09 EA 09 B8 81 02 C0 05 01 09 06 A1 01 85 02 05 07 95 01 75 08 81 03 95 E8 75
01 15 00 25 01 05 07 19 00 29 E7 81 00 C0 05 01 05 0C 09 01 A1 01 85 03 15 00 25 01
95 08 75 01 0A 23 02 0A 8A 01 0A 92 01 0A 83 01 0A 94 01 0A 2A 02 09 CD 09 B6 81 02
C0 05 01 05 0C 09 01 A1 01 85 04 15 00 25 01 95 01 75 01 09 B5 81 02 95 07 75 01 81
01 C0
```

Main: identical except byte offset 68 (0-based) is `02` instead of `00`, the Input item after `29 E7`
("Usage Maximum 0xE7"): report 2 becomes Input (Data,Var), a 232-bit bitmap. Stock's Array form makes every
set bit read as usage 0x01 (ErrorRollOver) on the host, so stock's report 2 is unusable; the main build makes it
the NKRO report.

Reports on interface 1:

| ID | Content (after the ID byte) | Size on the wire |
|---|---|---|
| 1 | 8 bits: 0x06F Brightness+, 0x070 Brightness-, 0x030 Power, 0x0B7 Stop, 0x0E2 Mute, 0x0E9 Vol+, 0x0EA Vol-, 0x0B8 Eject (bit 0..7) | 2 |
| 2 | 1 constant byte, then 232 bits for keyboard usages 0x00-0xE7 (bit n of the bitmap = usage n, LSB first) | 31 |
| 3 | 8 bits: 0x223 AC Home, 0x18A AL Email, 0x192 AL Calculator, 0x183 AL Consumer Control Config, 0x194 AL Local Browser, 0x22A AC Bookmarks, 0x0CD Play/Pause, 0x0B6 Previous (bit 0..7) | 2 |
| 4 | bit 0: 0x0B5 Next; 7 padding bits | 2 |

Interface 2, PFU vendor (34 bytes, stock, both variants): usage page 0xFF00 usage 0x01; 64-byte input
(usage 0x02) and 64-byte output (usage 0x03), no report IDs.

```
06 00 FF 09 01 A1 01 09 02 15 00 26 FF 00 75 08 95 40 81 02 09 03 15 00 26 FF 00 75 08
95 40 91 02 C0
```

Interface 3, Vial (main only, 34 bytes): usage page 0xFF60 usage 0x61; 32-byte input (usage 0x62) and 32-byte
output (usage 0x63), no report IDs.

```
06 60 FF 09 61 A1 01 09 62 15 00 26 FF 00 75 08 95 20 81 02 09 63 15 00 26 FF 00 75 08
95 20 91 02 C0
```

### 4.4 String descriptors

- Index 0: `04 03 09 04` (English US). The language ID in requests is ignored for all indexes.
- 1 `PFU Limited`: `18 03 50 00 46 00 55 00 20 00 4C 00 69 00 6D 00 69 00 74 00 65 00 64 00`
- 2 `HHKB-Hybrid`: `18 03 48 00 48 00 4B 00 42 00 2D 00 48 00 79 00 62 00 72 00 69 00 64 00`
- 3 (main only) `vial:f64c2b3c`: `1C 03 76 00 69 00 61 00 6C 00 3A 00 66 00 36 00 34 00 63 00 32 00 62 00 33 00 63 00`
- 5 `keyboard`: `12 03 6B 00 65 00 79 00 62 00 6F 00 61 00 72 00 64 00`
- 6 `Multi-Media`: `18 03 4D 00 75 00 6C 00 74 00 69 00 2D 00 4D 00 65 00 64 00 69 00 61 00`
- Index 4, index 3 in recovery, and every index of 7 or more: no descriptor (the request is STALLed).
- Strings are 8-bit ASCII widened to UTF-16LE, at most 31 characters (longer would be truncated; none are).

### 4.5 Build manifest (not a descriptor, but part of the USB identity)

The image carries a 63-byte packed record that the ikarosu CLI reads from the `.hfb` file before installing. It is
already ours (`recovery/keyboard/modules/pfu/pfu_usb.c`); layout: magic `IKAROSU-MANIFEST` (16), format 1,
flags (bit 0 identity override, bit 1 NKRO report descriptor), VID, PID (LE16 each), country code, type number
(20, NUL-padded), revision (4), serial (16). Main build flags byte = 0x02, recovery = 0x00. It must survive
linking (it is referenced only by the CLI).

## 5. Interfaces and endpoints

| Itf | Purpose | IN | OUT | Report protocol |
|---|---|---|---|---|
| 0 | keyboard (boot) | 0x81, 8 B | none (LED output via control SET_REPORT) | boot keyboard, no IDs |
| 1 | Multi-Media + NKRO | 0x82, 32 B | none | IDs 1-4 |
| 2 | PFU vendor channel | 0x83, 64 B | 0x04, 64 B | no IDs, 64 B each way |
| 3 | Vial (main) | 0x85, 32 B | 0x06, 64 B (32 B reports) | no IDs, 32 B each way |

Endpoint numbers go up to 6, so the device stack needs endpoint tables for 7 endpoint numbers (0-6).

## 6. Class requests

The behaviour a host sees (the reference uses TinyUSB 0.18's HID class driver; a re-implementation must answer
the same way):

- SET_PROTOCOL / GET_PROTOCOL: accepted on every HID interface; the value is remembered per interface. Protocol
  after every bus reset / configuration is Report (1). Only interface 0's value has an effect (7.1).
- SET_IDLE: accepted, value stored, otherwise ignored (no idle-rate repeats are ever sent). GET_IDLE returns the
  stored byte.
- GET_REPORT, report type Input: answer with the report's current content, at most wLength bytes. Interface 0:
  the 8-byte boot report of the latest keyboard state (7.1). Interface 1, ID 1, 3 or 4: the ID byte, then the bit
  mask of the consumer usage currently held on that ID (0 if none). Interface 1, ID 2: the NKRO report as in 7.1.
  Any other interface, report type or ID: STALL.
  Deliberate difference from the reference: the reference supplies no report contents. With report ID 0 or
  wLength of 0 or 1 it STALLs; otherwise it answers 1 byte, the report ID alone. This is the device stack's
  default, not a decision.
- SET_REPORT (control) with wLength up to 64: accepted; the data goes to the same handler as the interrupt OUT
  endpoint of that interface. If the report ID in wValue is non-zero, the data is at least 2 bytes long and its
  first byte equals the report ID, that byte is stripped before the handler sees it (length checks below apply
  to what is left). Longer than 64 bytes: STALL. Data on an interrupt OUT endpoint always counts as report ID 0,
  type Output.
  - Interface 0, report type Output, at least 1 byte: byte 0 is the host LED state (bit 0 Num, 1 Caps,
    2 Scroll, 3 Compose, 4 Kana); handed to indicators.md. Other report types on interface 0: ignored.
  - Interface 1: ignored.
  - Interface 2: a PFU vendor request (section 7), whatever the report type.
  - Interface 3: a Vial request if at least 32 bytes (section 7.3); shorter is ignored.
- GET_DESCRIPTOR (HID 0x21 / Report 0x22) per interface: section 4.
- Standard requests (SET_FEATURE / CLEAR_FEATURE DEVICE_REMOTE_WAKEUP, SET_ADDRESS, SET_CONFIGURATION, ...):
  standard device behaviour. Whether the host armed remote wakeup is tracked for the suspend logic (8.2).

## 7. Report formats and channels

### 7.1 Keyboard state to the host

The key layer (keys.md) owns a single keyboard state: a modifier byte (bit 0 LCtrl ... bit 7 RGUI), six key slots
in press order, and a 232-bit bitmap of every pressed usage 0x00-0xE7 except modifiers. Every change produces one
"keyboard state" entry for the pipeline (section 8); the USB side formats it when it is sent:

- Boot report (interface 0, 8 bytes): `mods 00 k1 k2 k3 k4 k5 k6` from the six slots.
  Recovery: always this report. Main: only while interface 0's protocol is Boot.
- NKRO report (main, report protocol; interface 1 report ID 2, 31 bytes on the wire):
  `02 00 b0 b1 ... b28`, where `b0..b28` is the bitmap (usage n in byte n/8, bit n%8) and the modifier byte is
  OR-ed into `b28` (usages 0xE0-0xE7 = bits 0-7 of byte 28).
- bada-tide (main, docs/tide.md): before formatting, language keys a tide lease has taken are removed: in the boot
  report, any of the six slots whose usage is taken becomes 0; in the NKRO report, the bits for usages
  0x35, 0x8B, 0x8A, 0x88, 0x91, 0x90, 0x39 are cleared if taken. The decision is made at send time with the
  current time.
- Interface 0 is never used for input in main while the protocol is Report; interface 1's report 2 is never used
  in recovery.

### 7.2 Consumer keys to the host

The key layer sends one consumer usage at a time (usage, or 0 = release). Mapping to interface 1:

- The usage is looked up in report 1's table, then report 3's, then report 4 (0x0B5 only). Found: report ID and
  single-bit mask. Not found and not 0: the event is dropped (counts as sent).
- The sender remembers which report ID currently holds a pressed bit ("active ID", initially none). It is kept
  across unmount, bus reset and re-enumeration; only power-on clears it.
- If an active ID exists and differs from the new event's ID (including release, whose ID is "none"), first send
  `active-ID 00` on that report. If that send cannot be queued on the endpoint, the whole event stays pending
  (retried later, active ID unchanged).
- Then the active ID becomes the new ID; for a press, send `ID mask`. If that send cannot be queued, the event
  stays pending and is retried (without repeating the release).
- A release with no active ID sends nothing.

Consequence: a press of Play/Pause while Vol+ is held sends `01 00` then `03 40`; the host sees at most one
consumer usage pressed at a time.

### 7.3 Vial channel (main)

- Requests: 32-byte output reports on EP 0x06 (or control SET_REPORT). Each request is processed immediately in
  the USB task's context (vial.md defines the meaning) and produces one 32-byte reply.
- One reply slot: the reply is stored and sent on EP 0x85 as soon as the endpoint is free (immediately, on the
  endpoint's completion, and on every USB task pass).
- While a reply is still waiting in the slot, no new request is taken: EP 0x06 is not re-armed (the host's next
  packet is NAKed) until the reply has been handed to EP 0x85. A control SET_REPORT on interface 3 in that state
  is STALLed. No request and no reply is lost.
  Deliberate difference from the reference: the reference re-arms EP 0x06 at once, processes the new request and
  overwrites the stored reply, so the earlier reply is silently lost (Vial waits for each reply, so a
  well-behaved host never sees this).
- Vial requests are always processed (there is no interface lockout in ikarosu); write protection is the Vial
  gate's business (vial.md, docs/presence.md).

### 7.4 PFU vendor channel (both variants)

Framing and command semantics belong to our module (`recovery/keyboard/modules/pfu/pfu_proto.*`, already ours;
not re-specified here): requests `AA AA cmd chunk len payload...`, replies `55 55 cmd status chunk len payload...`,
64 bytes each way, no report IDs. What the USB layer must provide:

- Each output report on EP 0x04 (or control SET_REPORT on interface 2) is one request.
- While replies from the previous request are still queued, or an updater handoff is pending, new requests are
  dropped without reply (the PFU tool waits for each reply).
- main only: a request of at least 5 bytes is first offered to bada-tide (docs/tide.md), with the keyboard task
  kept out (scheduler suspended, interrupts on) because its HMACs take a few ms. If tide takes it, its single reply
  is queued and nothing else happens. Otherwise any tide lease is ended (another program uses the channel) and the
  request goes to the PFU handler.
- The PFU handler gets the request, the DIP switch state read from the pins at that moment (bit i = SW(i+1) ON)
  and the unit identity (type number,
  revision, serial from the unit file; app version A2.00 `0A 02 00 00`; boot version B2.26 `0B 02 02 06`;
  keyboard mode 0x01; sleep setting 0x3C). It returns 0-3 replies of 64 bytes, all queued in order.
- Queued replies are sent on EP 0x83 one per free endpoint: on each completion and on each USB task pass.
- Updater handoff: if the handler reports "enter updater" (E0 accepted after the presence chord, docs/presence.md),
  the device waits until all queued replies have been sent and at least 50 ms have passed since the request,
  then, with interrupts disabled, writes the data-EEPROM words 0x08080360 = 0, 0x08080370 = 0,
  0x08081350 = 1 (word writes, PELOCK unlocked with the standard key pair and locked again after) and resets the
  MCU. Bank 2 is not erased.
- main, bada-tide events: when the vendor channel has no queued replies and no handoff pending, the device is
  mounted and EP 0x83 is free, one tide event report is produced and sent (built with the scheduler suspended).
  This is tried on every USB task pass and also whenever the Vial reply flush runs (after a Vial request and on
  Vial IN completion). Tide is refused while ANSI mode is on or output goes to Bluetooth; the refusal flag is
  re-evaluated before each event pass.

### 7.5 Diagnostic command 0xF0 (both variants, gated by DIP SW5)

> **Revised 2026-12-01 after the hardware failure.** The first `firmware/` install chattered on one key, and
> nothing on the keyboard could show why (ec-scan.md, "Start of pass"). This command makes the scan's raw readings,
> the learned rest and the threshold of every key readable, so the next problem of this kind is measured, not
> guessed. It is the reference's earlier 0xF0 (ikarosu commit ccc63b3, removed in 8082dae on 2026-11-28),
> byte-compatible with the `tools/calib.py` of that time (`git show 8082dae^:tools/calib.py`), which works against
> it unchanged, plus new kinds and a timing read-out. Two deliberate differences from that version: the EEPROM read
> is limited to the factory tables (the old one could read the whole data EEPROM, tide pairing keys included), and
> the command is answered only while DIP SW5 is ON.

**When it is answered** (decided by the user 2026-12-01). Every build, both variants, has the command. It is
answered only while DIP SW5 (PA7, dip.md) reads ON. The switch is read for each 0xF0 request (no replug needed);
with SW5 OFF, 0xF0 is an unknown command and gets stock's answer `55 55 99 01` (all other bytes 0), exactly as if
the command did not exist, and its readings are not collected. Reason: kinds 0–2 and 7 show which keys are being
pressed to any program that can open the vendor interface, the state reporting docs/presence.md removed; a
physical switch keeps that off unless the owner turns it on.

**Routing.** 0xF0 goes through the PFU handler like every vendor request (7.4): one request, exactly one reply
queued; dropped like any request while replies are queued. In main, the request is first offered to bada-tide,
which never takes 0xF0, so as with any other non-tide request any tide lease ends. Not gated by the presence chord.
Read-only: nothing here writes flash or EEPROM or changes how any key is decided; sub 0x03 only clears diagnostic
counters.

**Framing** (64 bytes each way, no report ID, multi-byte values little-endian):

- Request: `AA AA F0 <sub> <len> <payload: len bytes>`, the rest of the 64 bytes ignored.
- Reply: `55 55 F0 <status> <sub> <n> <data: n bytes>`, the rest 0. `<sub>` echoes the request's. Status 0 = done;
  status 1 = bad request, then `n` = 0 and no data. Any `<sub>`/`<len>` pair not listed below is a bad request.

| Request | Meaning | Reply data (`n` bytes) |
|---|---|---|
| `AA AA F0 01 03 <off 16> <cnt>` | read `cnt` bytes of data EEPROM at 0x08080000 + `off`. Accepted only if `cnt` ≤ 58, `off` ≥ 0x1000 and `off` + `cnt` ≤ 0x1340 (factory tables T0, F1, T2 and their words up to 0x0808133F, calibration.md). Otherwise status 1 | the `cnt` bytes as stored; `n` = `cnt` |
| `AA AA F0 02 03 <kind> <start> <cnt>` | per-key values for indices `start` … `start` + `cnt` − 1, index i = col × 8 + row (stock's order, calibration.md). Accepted only if `kind` ≤ 11, `cnt` ≤ 29 and `start` + `cnt` ≤ 128 | `cnt` × u16; `n` = 2 × `cnt` |
| `AA AA F0 03 00` | diagnostic reset: per key minimum → 0xFFFF, maximum → 0, change count → 0; scan timing minimum → 0xFFFF, maxima and the two error counts → 0. Applied by the scan task at the start of its next pass | none; `n` = 0 |
| `AA AA F0 04 00` | scan timing (new) | 22 bytes, below |

Kinds for sub 0x02 (values per key position, calibration.md "Rest learner", "State and lifetime"):

| Kind | Value | Before any valid sample |
|---|---|---|
| 0 | latest valid reading, 0–4095 | 0 |
| 1 | minimum valid reading since boot or the last reset | 0xFFFF |
| 2 | maximum valid reading since boot or the last reset | 0 |
| 3 | factory threshold *T* in use; 0 = none (the fallback decides) | 0 |
| 4 | rest as *T* − F1[i] if *T* ≠ 0, else 0 (the old tool's "rest"; equals kind 5 whenever *T* ≠ 0) | 0 |
| 5 | learned rest: rest sum ÷ 16 once 16 valid samples were counted, whether or not *T* was set; 0 before that (new) | 0 |
| 6 | rest samples counted, 0–16 (new) | 0 |
| 7 | logical state changes since boot or the last reset, saturating at 0xFFFF (new) | 0 |
| 8 | short presses: presses released less than 20 ms after they began, since boot or the last reset, saturating (added 2026-12-01) | 0 |
| 9 | quick re-presses: presses that began less than 30 ms after the same key's previous release, since boot or the last reset, saturating (added 2026-12-01) | 0 |
| 10 | highest reading seen while the key was up (released state), since boot or the last reset (how close an unpressed key came to *T*) (added 2026-12-01) | 0 |
| 11 | lowest reading seen while the key was down, since boot or the last reset, 0xFFFF before any (how close a held key came to *T* − 50) (added 2026-12-01) | 0xFFFF |

An index whose col ≥ 15 or row ≥ 5 answers 0 for every kind. The six unpopulated cells (ec-scan.md) are never
sampled, so they answer the "before any valid sample" column. A reply can combine values from different passes;
each 16-bit value is itself consistent.

Scan timing (sub 0x04), 4 MHz ticks (4 per µs) unless stated, from ec-scan.md "Scan timing record":

| Bytes | Value |
|---|---|
| 0–1 | warm-up of the latest pass (op-amp enable → first ADSTART) |
| 2–3 | minimum warm-up since boot or reset (0xFFFF before the first pass) |
| 4–5 | maximum warm-up since boot or reset |
| 6–7 | duration of the latest pass (op-amp on → op-amp off) |
| 8–9 | maximum pass duration since boot or reset |
| 10–11 | op-amp off time before the latest pass (0xFFFF: longer than the timer can show, or the first pass) |
| 12–13 | passes ended by an ADC timeout since boot or reset |
| 14–15 | invalid samples since boot or reset |
| 16–19 | completed passes since boot, u32 |
| 20 | 1 = on battery power, 0 = USB |
| 21 | effective scan-rate index (ec-scan.md) |

Radio record (sub 0x05, added 2026-12-01 after the first battery test, where the radio link stalled and nothing
on the keyboard could show why). The radio link keeps a record that **survives a reset** (watchdog, fault, the MCU
reset when USB power returns after OFF on battery; not a power loss): it lives in a RAM area the startup code does
not clear, with a magic word and a CRC-16/CCITT-FALSE over the record; a bad magic or CRC at boot clears it and
counts nothing else. Sub 0x03 (reset) also clears it. Counters saturate at their maximum. Reply data, after the
status byte, 56 bytes:

| Bytes | Value |
|---|---|
| 0 | record version, 1 |
| 1 | resets survived since the record was cleared (saturating u8) |
| 2 | reset cause of the latest boot (platform.md reset-cause codes) |
| 3 | power at the latest event: 1 battery, 0 USB |
| 4–7 | bytes received from the radio, u32 |
| 8–9 | complete exchanges (a request polled and answered), u16 |
| 10–11 | attention pulses sent, u16 |
| 12–13 | attention requests suppressed by the rate limit, u16 |
| 14–15 | exchanges abandoned by a timeout (any link timeout in hybrid.md), u16 |
| 16–17 | SPI overruns and framing errors, u16 |
| 18–19 | input-queue overflows (resyncs), u16 |
| 20–21 | key packets queued for the radio, u16 |
| 22–23 | key packets fetched by the radio, u16 |
| 24 | last command sent (hybrid.md command byte), 0 if none |
| 25 | last notification received (hybrid.md 0x83 subcode), 0 if none |
| 26 | link state: 0 no hello yet, 1 idle, 2 request pending, 3 request polled, 4 reply in progress |
| 27 | output: 0 USB, 1 Bluetooth |
| 28 | active profile slot 0-3, 0xFF none |
| 29 | flags: bit 0 pairing, bit 1 connected, bit 2 OFF, bit 3 STOP entered at least once, bit 4 radio said hello |
| 30–31 | milliseconds since the last byte from the radio at the time of the reset or the request, saturating u16 |
| 32–55 | the last 8 events, oldest first, 3 bytes each: event code, then 16-bit milliseconds since boot (wrapping) |

Event codes: 1 hello, 2 command sent, 3 reply complete, 4 notification, 5 attention pulse, 6 timeout, 7 overrun,
8 queue overflow, 9 output change, 10 power-source change, 11 OFF entered, 12 STOP entered, 13 wake, 14 reset seen.

Request log (sub 0x06, added 2026-12-01 after the second battery test: keys registered on battery, Fn+Ctrl+1 and Fn+Q
were pressed, yet no profile was ever active and pairing never started). Kept in the same reset-surviving area and
cleared with the radio record. Reply data, after the status byte, 58 bytes:

| Bytes | Value |
|---|---|
| 0 | entries used, 0-18 |
| 1 | index of the oldest entry |
| 2–3 | requests refused since cleared, u16 |
| 4–57 | 18 entries, 3 bytes each, oldest first after rotation: event, argument, milliseconds since boot / 256 (u8, wrapping every ~65 s) |

Request events (argument in brackets):
- 0x10 profile key pressed (keycode − 0x7E00), 0x11 power/display key pressed (keycode − 0x7E00);
- 0x20 request queued (kind: 1 select, 2 pair, 3 idle; high nibble slot);
- 0x21 request refused (reason: 1 no hello yet, 2 another request pending (low nibble its kind), 3 bad slot,
  4 powered off, 5 other);
- 0x22 request polled by the radio (kind), 0x23 request completed by the follow-up (kind), 0x24 request replaced
  (old kind), 0x25 request dropped (kind; by a timeout or reset of the link);
- 0x30 notification (the full byte, e.g. 0x01 disconnected, 0x13 connected to slot 1), 0x31 pairing state change
  (1 on, 0 off);
- 0x40 output change (0 USB, 1 Bluetooth), 0x41 power-source change (0 USB, 1 battery).
A pending request older than 10 s is logged once as 0x25 with its kind, and kept (no behaviour change).

Sub 0x05 and 0x06 are gated by SW5 like the rest of 0xF0. The record is written in both variants whether SW5 is ON or not
(it is the only evidence after a hang), but only read out with SW5 ON.

Compatibility with the old tool: it finds the keyboard by VID 0x04FE, PID 0x0022, usage page 0xFF00, usage 0x01
and the serial in the 0x02 reply (bytes 30–45), so it needs the stock USB identity (no identity override); it
uses sub 0x01 at 0x1000, 0x1100, 0x1200 (256 bytes each, in pieces of at most 58) and 0x1300 (0x40 bytes), sub
0x02 kinds 0–4 with `start` 0, 29, 58, 87, 116 and `cnt` = min(29, 128 − `start`), and sub 0x03. It treats any
non-zero status as "diagnostics not in this build". Kinds 5–11 and subs 0x04–0x06 need a newer tool.

## 8. Report pipeline (keyboard and consumer)

### 8.1 Queue

- One FIFO shared by keyboard-state entries and consumer entries, so presses and releases reach the host in the
  order they happened. Depth: 12 entries (main), 16 (recovery). An entry holds either a full keyboard state
  (mods, 6 slots, 29-byte bitmap) or one consumer usage.
- The pipeline also keeps the latest keyboard state and latest consumer usage ever handed to USB (updated
  atomically with respect to the other tasks before queueing). These are what a resync sends.
- Bluetooth diversion: if output currently goes to Bluetooth (hybrid.md), keyboard and consumer entries go to the
  Bluetooth link instead and neither the queue nor the latest-state copies are touched.

### 8.2 Producing (key task side)

For each new keyboard state or consumer usage on USB output:

1. If the device is suspended: request remote wakeup when USB power saving is off (always the case in main on USB
   power) or the host armed remote wakeup. Remote wakeup is only signalled if the host enabled the feature and the
   bus is suspended (otherwise the request does nothing). Signalling: RESUME on the bus per USB 2.0 (USB_CNTR
   RESUME set, cleared after three ESOF periods, so about 3 ms; USB 2.0 allows 1-15 ms).
2. If the device is not mounted or is suspended: the entry is not queued and the call reports success. (The
   latest state was already recorded; it is re-sent at mount/resume.)
3. Otherwise up to 8 attempts, each waiting up to 1 ms for a free queue slot, stopping early if the device
   becomes unmounted or suspended. On success, wake the USB task.
4. If all 8 attempts fail while still mounted and not suspended (the host stopped polling): drop the entry, mark
   "resync pending", wake the USB task, report failure. The producer can thus block for at most about 8 ms.

### 8.3 Sending (USB task side)

Each USB task pass, after the device stack has processed its events:

1. If "resync pending" and the queue is empty: clear the flag and resync (8.4).
2. If mounted, not suspended, the queue is not empty and the IN endpoint the head entry will use is free
   (interface 0 for a boot report, interface 1 for NKRO and consumer reports): format the head entry (7.1 / 7.2)
   and try to send it. Only on success is the head removed. At most one entry is sent per pass; the next pass
   comes immediately after the transfer completes (completion wakes the task), so the rate is one report per host
   poll (1 ms at bInterval 1).

Deliberate difference from the reference: the reference always checks interface 0's IN endpoint, even for
reports sent on interface 1. When interface 1 is busy the send fails and the entry stays at the head until a
later pass. The order of reports on the wire is the same either way; only the timing differs by up to one pass.

### 8.4 Resync

Atomically with respect to producers: empty the queue, then queue the latest keyboard state and the latest consumer
usage (in that order). Triggered by: mount (configuration set), bus resume, and a pending resync after a drop. All
earlier queued entries are lost; only the final state is guaranteed to reach the host.

## 9. USB task

### 9.1 Identity and priority

One task owns the device stack and the pipeline's sending side: priority 2 of 0-3 (the same as the key task and the
matrix task's resting level), stack 512 words (2 KiB). Only this task may tear down or re-initialize the device
stack.

### 9.2 Pass order and wake-up

Each pass, in order:

1. Battery/USB power handling (9.3).
2. Device stack event processing (skipped while torn down).
3. No-host LED handling (9.4).
4. Keyboard/consumer send (8.3).
5. PFU vendor: send queued replies; perform the updater handoff when due (7.4).
6. Vial reply flush (7.3), then main: one bada-tide event (7.4), then the Vial/keymap EEPROM write service
   (vial.md / eeprom.md).

The task then sleeps until notified or a timeout:

- notified by: every device-stack event, raised in the USB interrupt (setup, transfer complete, bus reset,
  suspend, resume, ...) or from task context; every report a producer queued; a producer's drop that sets
  "resync pending" (8.2);
- timeout: 2 ms while mounted, 1 ms while not mounted (enumeration must keep progressing even if a notification
  was coalesced), 100 ms while the stack is torn down on battery (so it does not poll at 1 kHz).

The 2 ms cap is what bounds the device stack's event queue: the stack's internal event queue has 8 entries and is
drained every pass.

### 9.3 Battery and USB power (with hybrid.md)

"On battery" is the hybrid module's power-source input (PC13 high). Whenever the task sees on battery while the
stack is up:

1. disable the USB interrupt, post a detach (unplugged) event and process it, so mounted/ready state and the
   unmount callback are not stale;
2. de-initialize the device stack;
3. USB peripheral: `CNTR` = `FRES` | `PDWN`; gate the USB and CRS clocks; HSI48 off; enable the SYSCFG clock
   (RCC_APB2ENR SYSCFGEN) and clear `SYSCFG_CFGR3.ENREF_HSI48`, `ENBUF_VREFINT_ADC`, `ENBUF_SENSOR_ADC`;
4. resume LEDs (the no-host suspension does not apply on battery).

When USB power returns while torn down: wait until the system clock is back at 32 MHz (the matrix task switches
it, hybrid.md). While waiting, each pass only checks the clock, then sleeps up to 1 ms (or until notified) and
starts the next pass; steps 2-6 of 9.2 are skipped. Once the clock is 32 MHz: set `ENREF_HSI48`, switch HSI48 on and wait for ready, enable USB and
CRS clocks (CRS keeps its earlier configuration), re-initialize the device stack (D+ pull-up on), enumerate again.

### 9.4 No-host LED suspension

On USB power with USB output: if not mounted and USB power saving is enabled, suspend the LEDs once (indicators.md);
when that condition goes away because of battery or Bluetooth output, resume them; mount resumes them too. There
is no timeout: the "no host for N ms" variant is disabled (0). With main's USB wake, power saving is never enabled on
USB power, so this never triggers in main.

## 10. Suspend, resume, remote wakeup, power saving

- Suspend (bus idle > 3 ms, reported by the stack): remember whether the host armed remote wakeup for this
  suspend; suspend the LEDs.
- Resume: forget the armed flag; resume LEDs; resync (8.4); wake the matrix task (it may be waiting in power-saving
  mode).
- Mount: mark mounted; resume LEDs; resync. Unmount: mark not mounted.
- USB power saving decides whether the keyboard keeps scanning while the host is absent or asleep:
  - main (ikarosu's "USB wake"): never on USB power, so keys are scanned during
    suspend and any key change requests remote wakeup (8.2 step 1). On battery the setting applies but has no USB
    effect.
  - recovery: the settings flag (eeprom.md, settings record byte `scan_rate` bit 7; default on when the record is
    missing). When on, on USB power with USB output, the matrix stops scanning and powers the sensor board down
    while the device is not mounted, or suspended without remote wakeup armed; it resumes when mounted and
    not suspended, or when the host armed remote wakeup (then scanning continues and a keypress wakes the host).
  - SW6 does not control power saving in ikarosu (SW6 is the recovery switch, dip.md).
- A key pressed and released entirely during suspend is lost: the press requests wakeup but is not queued; at
  resume the resync sends the latest state (released). A key still held at resume is reported by the resync.

## 11. Device stack configuration that matters

- HID class only; 4 HID instances in main, 3 in recovery; no CDC, MSC, MIDI, vendor class.
- HID endpoint buffer size 64 bytes (also the maximum SET_REPORT length).
- Endpoint table for endpoint numbers 0-6 (7).
- Device event queue: 8 entries (sufficient because the task drains it at least every 2 ms while mounted).
- Endpoint 0 size 64.
- The USB interrupt handler calls the stack's interrupt entry; the stack's event hook wakes the USB task (from the
  interrupt or from a task).

## 12. Timing and priorities (summary)

| Item | Value |
|---|---|
| Interrupt endpoint polling | bInterval 1 (1 ms) on all IN/OUT endpoints |
| Reports sent per USB task pass | at most 1 keyboard/consumer + vendor/Vial/tide as available |
| USB task timeout | 2 ms mounted, 1 ms not mounted, 100 ms torn down on battery |
| Producer enqueue | 8 x up to 1 ms |
| E0 handoff delay | >= 50 ms after the request and all replies sent |
| USB IRQ priority | 2 (0 = highest of 0-3) |
| Task priorities | USB 2, key task 2, matrix 2 (3 while waiting for a scan), see tasks.md |

## 13. Edge cases and failure handling

- Host never polls (mounted, not suspended): producers drop after 8 ms, then a resync sends the final state when
  the host polls again.
- Queue overrun during a burst: same as above; intermediate states lost, final state delivered.
- Consumer usage not in the stock map (USB): silently dropped. (Bluetooth uses a larger map, hybrid.md.)
- String index not served: STALL. GET_REPORT for anything but an input report listed in 6: STALL.
- Vendor request while replies pending: dropped, no reply (the tool must retry).
- Vial request while a reply is pending: held off by NAK until the reply has left (7.3).
- Battery -> USB while the system clock is still 4 MHz: re-init waits; USB never runs below 32 MHz.
- Output switched to Bluetooth while keys are held: the switch first sends an all-released state on the old output
  (hybrid.md), so the USB host's latest state is "released".

## 14. ikarosu-specific (versus dmk)

- Stock PFU identity and descriptors instead of dmk's; Vial added as a fourth interface with its own serial string
  (main).
- NKRO bitmap carried with every keyboard state; NKRO report 2 via the one-byte descriptor patch (main).
- Consumer keys mapped onto stock report IDs 1/3/4 with the "one active ID" rule.
- PFU vendor channel, E0 updater handoff with presence chord, bada-tide (main).
- Endpoint table 7 (Vial OUT 0x06), queue depths 12/16, task timeouts as above.
- No USB power saving on USB power (main).

## 15. Test vectors (host-checkable)

Descriptor SHA-256 (of the exact bytes in section 4):

| Bytes | SHA-256 |
|---|---|
| device, recovery | `844a39c9454dc5c733f9fda7ef2d87dd3eb62cbfcf0424ab1e16fa4db9ef4788` |
| device, main | `6ab932cc742f57eee467184e8cc61b987a15082ee9b0d1f44a865a94e01bebe3` |
| configuration, recovery (91) | `848c3d5c73d36ada49d03976654410fad7651bf25a38d058bc14c4b98122a672` |
| configuration, main (123) | `281c9ff732097177aac7dbbefb1f47aa5329868576934589d2e574965be4e88e` |
| report itf 0 | `84ea955d461489fa81142a00293f4c4897c74e39e157282d4eaae8dd8297e24a` |
| report itf 1, recovery | `9fabf07ab1654c46eb4387b0c933de1f3a92ab1744a1737f77ef213b8eb1e0cd` |
| report itf 1, main | `ea10d99e038592fb8b0da385d3e05a92c8fac90d716f771b300256a3130f58a6` |
| report itf 2 | `23e33901919ad6b26a0321a9637b177734d7d7a40d6167fb37811fa2c7a017e7` |
| report itf 3 (main) | `976250e67f15ecdefe897bd45cff3f90a20dbd6af8ea47c0d124ea774000deb2` |

Report formatting (keyboard state -> bytes on the wire, report ID first where there is one):

| State | Boot report (itf 0) | NKRO report (itf 1, main) |
|---|---|---|
| nothing pressed | `00 00 00 00 00 00 00 00` | `02 00` + 29 x `00` |
| LShift + A (0x04) | `02 00 04 00 00 00 00 00` | `02 00 10` + 27 x `00` + `02` |
| A, then B (0x05) | `00 00 04 05 00 00 00 00` | `02 00 30` + 28 x `00` |
| Space (0x2C) + RCmd (0xE7) | `80 00 2C 00 00 00 00 00` | `02 00 00 00 00 00 00 10` + 22 x `00` + `80` |

Consumer (USB), starting with no active ID:

| Events | Reports sent |
|---|---|
| Vol+ press, release | `01 20`, `01 00` |
| Play/Pause press, release | `03 40`, `03 00` |
| Next (0x0B5) press, release | `04 01`, `04 00` |
| Mute press, then Previous press, release | `01 10`, `01 00`, `03 80`, `03 00` |
| usage 0x0B5 while Vol+ active | `01 00`, `04 01` |
| unmapped usage 0x221 | nothing |

Pipeline:

- Mount with latest state "A held" and latest consumer usage 0: the first IN report after mount carries A; the
  consumer entry sends nothing if no consumer ID is active, or `ID 00` on the active ID if one is.
- 20 key changes in one burst with the host polling every 1 ms (queue 12): every change reaches the host in order
  if the producer's 8 x 1 ms waits suffice; if the host stops polling for >= 8 ms after the queue fills, the
  final state is delivered after polling resumes.
- Suspended, remote wakeup armed, key pressed: RESUME signalled; nothing queued; after resume the resync sends the
  state with the key if still held.

Vendor channel: the PFU protocol host tests in `recovery/tests/run_tests.py` cover request/reply content; the USB
layer additionally must show: request with 2 replies queued -> second request dropped; E0 accepted -> MCU reset
no earlier than 50 ms after the request, EEPROM words as in 7.4.

Diagnostic command 0xF0 (7.5, revised 2026-12-01 after the hardware failure); requests shown without the zero
padding:

- With SW5 OFF: `AA AA F0 02 03 00 00 1D` → `55 55 99 01 00 00 …`.
- `AA AA F0 01 03 00 10 3A` (0x1000, 58 bytes) → `55 55 F0 00 01 3A` + the 58 bytes at 0x08081000.
- `AA AA F0 01 03 06 13 3A` (0x1306 + 58 = 0x1340) → accepted; `AA AA F0 01 03 07 13 3A` → `55 55 F0 01 01 00`.
- `AA AA F0 01 03 00 17 10` (tide pairing keys at 0x1700) → `55 55 F0 01 01 00`, nothing read.
- `AA AA F0 01 03 00 10 3B` (59 bytes) → `55 55 F0 01 01 00`.
- `AA AA F0 02 03 03 74 0C` (kind 3, indices 116–127) → status 0, `n` = 0x18; indices 120–127 (col 15) are 0.
- `AA AA F0 02 03 03 75 0C` (`start` 117 + 12 = 129 > 128) → `55 55 F0 01 02 00`; kind 12 → status 1;
  `cnt` 30 → status 1.
- Ctrl with *T* = 2194 and F1 = 1926 → kind 3 at index 0 = `92 08`, kind 4 = `0C 01` (268), kind 5 = 268.
- `AA AA F0 03 00` → `55 55 F0 00 03 00`; then kind 1 for a key not sampled since → `FF FF`.
- `AA AA F0 04 00` → `55 55 F0 00 04 16` + 22 bytes; with the scan at 1 kHz on USB, bytes 2–3 ≥ 400 (100 µs).
- `AA AA F0 07 00` and `AA AA F0 04 01 00` → status 1 with the sub echoed.
- In main with a tide lease active: any 0xF0 request ends the lease and is answered as above.

## 16. Open questions

1. GET_REPORT (6) now answers with the current report. Stock's answer is still unknown; a capture would show
   whether stock does the same, and whether interfaces 2 and 3 should answer too.
2. Recovery keeps USB power saving (default on). Should recovery also never power-save on USB power, like main?
   With power saving on, a recovery keyboard cannot wake a host that did not arm remote wakeup.
3. Keys pressed and released during suspend are lost (10). Stock behaviour unknown; acceptable?
4. A vendor request that arrives while replies are queued or a handoff is pending is dropped without a reply
   (7.4). Our module does this on purpose (the PFU tool waits for each reply), but it is silent. Keep, or hold the
   request off with NAK as the Vial channel now does (7.3)?
5. Settled (2026-12-01): our CLI reads the identity string (build commit), so it stays, as `IKAROSU|…`
   (platform.md, Image identity).
6. Settled (2026-12-01): 0xF0 is in every build and answered only while DIP SW5 is ON (7.5).
