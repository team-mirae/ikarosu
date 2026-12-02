> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Spec: Vial/VIA channel (main build)

Status: written 2026-12-01 from the reference build `ref-dmk-6cdd1ce` (main image byte-identical to
`local/reference/ref-dmk-6cdd1ce/ikarosu-main-<serial>-bank2.bin`). Every request/response in section 11 was
produced by running the reference's own Vial request handler, keycode translation and unlock gate on the host with
the real default keymap; the translation-table hashes in 5.4 were computed the same way.
Reviewed 2026-12-01 against the reference sources and image; bugs and accidents of the reference are corrected
and marked "Deliberate difference" (REENGINEER.md, Decided), with the reference's values given alongside.
Board: HHKB Professional HYBRID Type-S JIS. The recovery build has no Vial interface: everything here is main only.

Related specs: [usb.md](usb.md) 7.3 (the raw-HID interface, reply slot), [keys.md](keys.md) (what stored keycodes
do; key indices; default keymap), [eeprom.md](eeprom.md) (byte-exact keymap slot format, save protocol),
[indicators.md](indicators.md) (LEDs during unlock), docs/presence.md (the chord), our modules
`recovery/keyboard/modules/pfu/ikarosu_vial.c` (the gate) and `ikarosu_presence.c` (the chord).

## 1. Purpose

Let Vial (vial.rocks, the Vial desktop app), ikarosu's remap app and `ikarosu remap`/`reset-keymap` read and edit
the four-layer keymap (plus stored combos and macros) over the VIA protocol 9 / Vial protocol 6 command set, with
every write gated by the physical presence chord, and keep the result in EEPROM.

## 2. Transport

- USB interface 3, raw HID usage page 0xFF60 usage 0x61 (usb.md 4, 7.3). Requests: 32-byte output reports;
  requests shorter than 32 bytes are ignored. Replies: one 32-byte input report per request.
- Requests are handled one at a time, immediately, in the USB task. Every request gets exactly one reply, in
  request order: no new request is taken while the previous reply is still waiting to be sent (usb.md 7.3).
  Deliberate difference from the reference: the reference took the next request at once and overwrote the
  waiting reply, which was then lost.
- Multi-byte fields are big-endian unless stated (VIA convention); Vial's own size/page fields are little-endian.

## 3. Handling order

1. The **gate** (section 6) looks at every request first. It may answer it itself (refusal, unlock commands,
   switch-matrix query) and stop.
2. Otherwise the reply starts as a copy of the 32 request bytes, and the command fills in its fields (section 4).
   Bytes a command does not set stay as the request had them ("echo").

## 4. Commands

`req[i]` / `resp[i]`: byte i. "W" = a write (needs Vial unlocked, 6.2). "C" = critical (needs a fresh chord, 6.3).

| Id | Name | Gate | Request | Reply |
|---|---|---|---|---|
| 0x01 | get protocol version | | | `resp[1..2]` = `00 09` (VIA protocol 9, the only one Vial accepts) |
| 0x02 | get keyboard value | | `req[1]` = sub | sub 0x01 uptime: `resp[2..5]` = ms since start, big-endian (wraps at 2^32). Sub 0x02 layout options: `resp[2..5]` = `00 00 00 01` (fixed: JIS layout option). Sub 0x03 switch matrix: **refused by the gate**: `resp` = `FF` then 31 × `00`. Sub 0x04 firmware version: `resp[2..5]` = `00 00 00 04`. Other subs: `resp[0]` = `FF`, rest echo (deliberate difference: the reference echoed the request unchanged, which reads as handled) |
| 0x03 | set keyboard value | W | `req[1]` = sub | sub 0x02: nothing stored; `resp[2..5]` = `00 00 00 01`. Other subs: `resp[0]` = `FF` |
| 0x04 | get keycode | | layer, row, col | `resp[4..5]` = VIA keycode (5.2) of that entry; `00 01` if the layer is ≥ 4 or (row, col) is not a key |
| 0x05 | set keycode | W, C if old or new code is critical | layer, row, col, keycode (`req[4..5]`) | entry = stored form of the keycode (5.1) if layer < 4 and (row, col) is a key, else nothing; save scheduled only if the entry changed; echo |
| 0x06 | dynamic keymap reset | W, C | | `resp[0]` = `FF` (not implemented in the reference, even when allowed) |
| 0x07 | custom set value | W | | no effect; `resp[0]` = `FF`, rest echo |
| 0x08 | custom get value | | | `resp[0]` = `FF`, rest echo |
| 0x09 | custom save | W | | no effect, no save; `resp[0]` = `FF`, rest echo |
| 0x0A | EEPROM reset | W, C | | RAM keymap ← compiled defaults (keys.md 11.1), combos and macros ← zero; save scheduled if RAM changed; echo |
| 0x0B | bootloader jump | W, C | | immediate MCU reset (no reply) |
| 0x0C | macro count | | | `resp[1]` = 16 |
| 0x0D | macro buffer size | | | `resp[1..2]` = `00 40` (64 bytes) |
| 0x0E | macro get buffer | | offset `req[1..2]`, size `req[3]` | size clamped to 28; if offset + size ≤ 64: `resp[4..]` = that many buffer bytes, else echo |
| 0x0F | macro set buffer | W | offset, size, data from `req[4]` | size clamped to 28; if offset + size ≤ 64: copied, save scheduled if a byte changed; else nothing; echo |
| 0x10 | macro reset | W | | macro buffer ← zero; save scheduled if it changed; echo |
| 0x11 | get layer count | | | `resp[1]` = 4 |
| 0x12 | get buffer | | offset `req[1..2]` (bytes), size `req[3]` | size clamped to 28, count = ⌊size/2⌋ keycodes starting at entry ⌊offset/2⌋; entry n is layer ⌊n/75⌋, row ⌊(n mod 75)/15⌋, col n mod 15; `resp[4+2i..5+2i]` = VIA keycode or `00 01` for non-keys and layers ≥ 4; remaining bytes echo |
| 0x13 | set buffer | W, C if any covered key's old or new code is critical | same addressing, keycodes from `req[4]` | each in-range entry stored (5.1), others skipped; save scheduled if an entry changed; echo |
| 0x14 | get encoder | | | `resp[4..5]` = `00 01` (no encoders) |
| 0x15 | set encoder | W | | nothing; echo |
| 0xFE | Vial | see 4.1 | `req[1]` = Vial command | see 4.1 |
| other | | | | `resp[0]` = `FF`, rest echo |

Notes:
- "Save scheduled" restarts the 500 ms save timer (section 7). A command that leaves the RAM image (keymap,
  combos, macros) as it was schedules nothing.
- Deliberate differences from the reference in this table: 0x07 and 0x08 answered as if RGB lighting existed
  (zeros for lighting channel 2 and ids 0x80-0x83, echo otherwise) and 0x09 scheduled a save; 0x05, 0x0A, 0x0F,
  0x10, 0x13 and combo set scheduled a save even when nothing changed (0x13 always, even with no entry in
  range). Every save rewrites an EEPROM slot (eeprom.md), so these were wasted EEPROM writes.
- Rows and columns are the EC matrix's (5 × 15); the key table is keys.md 11.1. Matrix size used for buffer
  addressing: 5 rows × 15 columns = 75 entries per layer.
- Only 69 of 75 positions are keys; Vial's definition (section 8) shows exactly those.

### 4.1 Vial commands (`req[0]` = 0xFE)

| `req[1]` | Name | Gate | Reply |
|---|---|---|---|
| 0x00 | get keyboard id | | `resp[0..3]` = `06 00 00 00` (Vial protocol 6, little-endian); `resp[4..11]` = keyboard id `F6 8A 27 05 97 A8 E1 05`; rest echo |
| 0x01 | get size | | `resp[0..3]` = definition size 738 = `E2 02 00 00` (little-endian); rest echo |
| 0x02 | get definition page | | page = `req[2]` + 256·`req[3]`; `resp` = definition bytes [32·page, 32·page+32), padded with `FF`; all `FF` past the end (pages 0-23 hold data, page 23 has 2 bytes) |
| 0x03 | get encoder | | `resp[0..3]` = `00 01 00 01`; rest echo |
| 0x04 | set encoder | W | nothing; echo |
| 0x05 | get unlock status | gate answers | 6.4 |
| 0x06 | unlock start | gate answers | 6.4 |
| 0x07 | unlock poll | gate answers | 6.4 |
| 0x08 | lock | gate answers | all `FF`; Vial locked (6.4) |
| 0x09 | QMK settings query | | all `FF` |
| 0x0A | QMK settings get | | all `FF` |
| 0x0B, 0x0C | QMK settings set / reset | W | all `FF` |
| 0x0D | dynamic entry op, `req[2]` = op | W for even ops ≥ 2 | op 0: `resp` = `00 08 00 00` then 28 × `00` (0 tap dances, 8 combos, 0 key overrides, 0 alt-repeat). Op 3 (combo get), index `req[3]`: < 8: `resp[0]` = 0, `resp[1..10]` = the entry's 10 bytes, rest `00`; ≥ 8: `resp[0]` = 1, rest `00`. Op 4 (combo set), index `req[3]`, entry bytes `req[4..13]`: < 8: stored, save scheduled if the entry changed, `resp[0]` = 0, rest `00`; ≥ 8: `resp[0]` = 1, rest `00`. Other ops: all `FF` |
| other | | | all `FF` |

A combo entry is 4 input keycodes then 1 output keycode, each 16-bit little-endian, as VIA keycodes (no
translation). Combos are stored only; the firmware never acts on them (keys.md 2).

Macro buffer: 64 bytes, 16 macros separated by `00`, Vial's macro encoding, stored verbatim; never played
(keys.md 2: macro keys are compiled out; a macro keycode on a key does nothing, keys.md 6.4).

## 5. Keycode translation

The keymap is stored in the firmware's 32-bit form (keys.md 4, the EEPROM format). Vial speaks 16-bit VIA
keycodes (QMK's "v6" numbering used by VIA protocol 9 / Vial). Notation below: `u'` = the low byte with Vial's
mouse-key numbers moved into the stored mouse range (0xCD-0xD5 → 0xF0-0xF8, 0xD9-0xDF → 0xF9-0xFF, others
unchanged). `mask(M)` for a 5-bit VIA modifier field M = (M & 0x0F) if bit 4 is clear (left-hand modifiers),
else (M & 0x0F) shifted left by 4 (right-hand modifiers).

### 5.1 VIA → stored (every 16-bit value)

| VIA range | Stored |
|---|---|
| 0x0000 (KC_NO) | `40000000` (no key). Deliberate difference from the reference: it stored 0, the same as KC_TRNS |
| 0x0001 (KC_TRNS) | `00000000` (transparent) |
| 0x0002-0x00A4 | same value |
| 0x00A5, 0x00A6, 0x00A7 (system power/sleep/wake) | 0 (unsupported: there is no system-control report). Deliberate difference from the reference: it stored them as `00000081`-`00000083`, the values of keyboard usages 0x81-0x83, so they went out as Keyboard Volume Down, Locking Caps Lock and Locking Num Lock |
| 0x00A8-0x00BE | `20000000` + consumer usage from table 5.3 |
| 0x00BF-0x00CC | same value |
| 0x00CD-0x00D5 (mouse) | 0xF0-0xF8 |
| 0x00D6-0x00D8 | same value |
| 0x00D9-0x00DF (mouse) | 0xF9-0xFF |
| 0x00E0-0x00FF | same value |
| 0x0100-0x1FFF (modified key, M = bits 8-12) | `01000000` + mask(M)·0x100 + u' |
| 0x2000-0x3FFF (mod-tap, M = bits 8-12) | `88000000` + mask(M)·0x100 + u' |
| 0x4000-0x4FFF (layer-tap, L = bits 8-11) | `84000000` + L·0x100 + u' |
| 0x5000-0x51FF | 0 |
| 0x5200-0x520F (TO) | `0C000000` + (v & 0x0F) |
| 0x5210-0x521F | 0 |
| 0x5220-0x523F (MO) | `10000000` + (v & 0x0F) |
| 0x5240-0x524F (DF) | `0D000000` + (v & 0x0F) |
| 0x5250-0x525F | 0 |
| 0x5260-0x527F (TG) | `08000000` + (v & 0x0F) |
| 0x5280-0x529F (one-shot layer) | `02020000` + (v & 0x0F) |
| 0x52A0-0x52BF (one-shot modifier, M = bits 0-4) | `02010000` + mask(M)·0x100 |
| 0x52C0-0x5BFF | 0 |
| 0x5C00 (old QK_BOOT) | `00007C00` |
| 0x5C01-0x70FF | 0 |
| 0x7100-0x71FF | same value |
| 0x7200-0x76FF | 0 |
| 0x7700-0x771F (macros M0-M31) | 0xC0-0xDF |
| 0x7720-0x781F | 0 |
| 0x7820-0x782B (RGB) | same value |
| 0x782C-0x79FF | 0 |
| 0x7A00-0x7AFF | same value |
| 0x7B00-0x7BFF | 0 |
| 0x7C00 (QK_BOOT) | `00007C00` |
| 0x7C01-0x7DFF | 0 |
| 0x7E00-0x7F3F (user/custom, keys.md 8) | same value |
| 0x7F40-0xFFFF | 0 |

Everything unsupported (tap dance, key overrides, Space Cadet, Grave Escape, layer-tap-toggle, ...) becomes 0,
i.e. transparent, and reads back as `0x0001`.

### 5.2 Stored → VIA (for every value 5.1 can produce, and the defaults)

Rules, first match wins:

1. One-shot class (`02xxxxxx`): modifier form (bit 16 set): the 8-bit mask must not mix left and right
   modifiers (else 0x0000); VIA = 0x52A0 + vmods, where vmods = mask if only left bits, else 0x10 + (mask >> 4).
   Layer form: 0x5280 + (v & 0x0F).
2. 0 → 0x0001; `40000000` → 0x0000.
3. Consumer class: the table index i of the usage → 0x00A8 + i; usage not in the table → 0x0000.
4. 0x7820-0x782B → same; `00007C00` → 0x7C00.
5. 0xC0-0xDF → 0x7700 + (v − 0xC0).
6. MO class → 0x5220 + low byte; TG class → 0x5260 + low byte.
7. TO / DF class with layer < 16 → 0x5200 / 0x5240 + layer; otherwise 0x0000.
8. Hold-tap (top nibble 8, kinds in bits 24-27): tap must be a plain key; VIA tap byte = the tap usage with stored
   mouse numbers moved back (0xF0-0xF8 → 0xCD-0xD5, 0xF9-0xFF → 0xD9-0xDF). Hold MO(L) → 0x4000 + L·0x100 + tap.
   Hold modifier mask (mixed sides → 0x0000) → 0x2000 + vmods·0x100 + tap. Anything else → 0x0000.
9. Modified-key class: mixed sides → 0x0000; else vmods·0x100 + tap (mouse numbers moved back). A mask of 0
    therefore reads back as the plain key.
10. 0x7100-0x71FF, 0x7A00-0x7AFF, 0x7E00-0x7F3F → same.
11. 0xF0-0xFF → Vial mouse numbers (as in rule 8).
12. ≤ 0xFF → same; anything else → 0x0000.

Not round-tripping (VIA v → stored → VIA ≠ v): every unsupported code stored as 0 (→ 0x0001),
0x00A5-0x00A7 included; 0x00C0-0x00CC and 0x00D6-0x00D8 (→ macro numbers 0x7700 + …); 0x00F0-0x00FF (→ mouse numbers); in the
modified/mod-tap/layer-tap ranges, low bytes 0xF0-0xFF likewise; 0x1000-0x10FF (→ 0x00xx) and 0x3000-0x30FF
(→ 0x20xx) (empty modifier field with the side bit); 0x5230-0x523F, 0x5270-0x527F, 0x5290-0x529F (layer ≥ 16
wraps to 0-15 and reads back below 16); 0x52B0 (→ 0x52A0); 0x5C00 (→ 0x7C00).

Consequence visible in Vial (docs/ansi-mode.md, "Limits"): none for `LSFT(kc)` any more; the old "stored with both
Shifts" defect is fixed in the reference (right-hand flag in bit 4 only).

### 5.3 Consumer table (VIA 0x00A8 + i), dumped from the reference image

| i | VIA | usage | | i | VIA | usage |
|---|---|---|---|---|---|---|
| 0 | 0x00A8 | 0x0E2 Mute | | 12 | 0x00B4 | 0x221 WWW Search |
| 1 | 0x00A9 | 0x0E9 Vol+ | | 13 | 0x00B5 | 0x223 WWW Home |
| 2 | 0x00AA | 0x0EA Vol− | | 14 | 0x00B6 | 0x224 WWW Back |
| 3 | 0x00AB | 0x0B5 Next | | 15 | 0x00B7 | 0x225 WWW Forward |
| 4 | 0x00AC | 0x0B6 Previous | | 16 | 0x00B8 | 0x226 WWW Stop |
| 5 | 0x00AD | 0x0B7 Stop | | 17 | 0x00B9 | 0x227 WWW Refresh |
| 6 | 0x00AE | 0x0CD Play/Pause | | 18 | 0x00BA | 0x22A Bookmarks |
| 7 | 0x00AF | 0x183 Media Select | | 19 | 0x00BB | 0x0B3 Fast Forward |
| 8 | 0x00B0 | 0x0B8 Eject | | 20 | 0x00BC | 0x0B4 Rewind |
| 9 | 0x00B1 | 0x18A Mail | | 21 | 0x00BD | 0x06F Brightness+ |
| 10 | 0x00B2 | 0x192 Calculator | | 22 | 0x00BE | 0x070 Brightness− |
| 11 | 0x00B3 | 0x194 My Computer | | | | |

Raw (46 bytes, 23 little-endian 16-bit usages): `e200e900ea00b500b600b700cd008301b8008a01920194012102230224022502260227022a02b300b4006f007000`.

### 5.4 Whole-table check

- Stored form of every VIA value 0x0000-0xFFFF, as 65,536 little-endian 32-bit words (VIA 0x0000 first):
  SHA-256 `6f90838069b430ebc56235c4a1ede30657b5bc9298ec05eacf6ac32867026590`.
- Round trip, VIA value → stored → VIA, as 65,536 little-endian 16-bit words:
  SHA-256 `caf48578359a08158cee1defd2017ff7a6680c87439be9e68931aab7cf72b902`.

An implementation matches this spec's translation exactly if and only if both hashes match. They differ from the
reference only by KC_NO (VIA 0x0000 stored as `40000000` and read back as 0x0000, one entry in each table) and by the
system power/sleep/wake change in 5.1 (stored: VIA 0x00A5-0x00A7 give 0 instead of
0x81-0x83; round trip: 0x0081-0x0083 read back as themselves, 0x00A5-0x00A7 as 0x0001). The reference's hashes
were `9882265030ea2b9260f301a59636f02a2583608a6215e8f7603a43dfbcdf1685` and
`fb6f981803f4fb95ef9bc8be809135cd30cc016344ac00f3128fbe6d075ca788`. Stored values `00000081`-`00000083` already
in EEPROM keep acting as keyboard usages 0x81-0x83 (as in the reference) and now read back as 0x0081-0x0083.

## 6. The unlock gate (ikarosu)

Our module `ikarosu_vial.c` (docs/presence.md); the core calls it first for every request (section 3).

### 6.1 State (RAM; locked at every reset)

- **unlocked** (bool), **last write** time, **unlock in progress** (bool: Vial has asked to unlock and the chord is
  awaited), **critical window open** until a time.
- Presence chord state lives in the presence module: one pending request (kind, tag, since), one grant, one
  conflict deadline, the chord timer. Constants: hold 2,000 ms; a request stays pending 15,000 ms after it was last
  made (strictly longer expires); a grant is valid 10,000 ms; a conflict lasts 15,000 ms; the "confirm" LED shows
  1,500 ms. Times are tick milliseconds.
- **Idle lock**: unlocked becomes false when more than 600,000 ms (10 min) passed since the last write. Checked
  whenever unlocked is consulted.

### 6.2 Writes

The write commands: 0x03, 0x05, 0x06, 0x07, 0x09, 0x0A, 0x0B, 0x0F, 0x10, 0x13, 0x15, and 0xFE with `req[1]` =
0x04, 0x0B, 0x0C, or 0x0D with an even op ≥ 2. Everything else is a read.

### 6.3 Critical writes

A write is critical if:
- 0x06, 0x0A or 0x0B; or
- 0x05 and the new keycode or the VIA form of the currently stored keycode at (layer, row, col) is a critical
  code, where (layer, row, col) is a key on layers 0-3 (positions the command would ignore are never critical);
- 0x13 and that holds for any entry the command would store (same addressing and clamping as 0x13 itself).

Critical VIA codes: 0x4000-0x5FFF (layer-tap, every layer key, old QK_BOOT), 0x7000-0x7FFF (custom, Bluetooth,
USB, ANSI, RGB, reset, macros 0x77xx, MIDI 0x71xx), 0x0066 (Power), 0x00A5-0x00A7.

### 6.4 Gate decisions, in order

1. **Switch-matrix query** (`02 03`): reply `FF` + 31 × `00`; nothing else happens.
2. **Vial 0x05-0x08** (`req[0]` = 0xFE):
   - 0x08 lock: unlocked ← false, in progress ← false; reply 32 × `FF`.
   - 0x06 unlock start: in progress ← not (try unlock).
   - 0x07 unlock poll: if in progress: in progress ← not (try unlock).
   - Reply for 0x05/0x06/0x07: start from 32 × `FF`; `resp[0]` = unlocked (0/1), `resp[1]` = in progress (0/1).
     - 0x05 also: `resp[2..9]` = `00 03 00 02 00 04 00 05` (the chord keys as (row, col): A, S, D, F);
       `resp[29]` = high byte and `resp[31]` = low byte of the seconds of unlock left, ⌊(600,000 − idle ms) /
       1000⌋ while unlocked, else 0; `resp[28]` and `resp[30]` stay `FF` (Vial reads bytes 2-31 as 15 (row, col)
       pairs and ignores pairs containing `FF`).
     - 0x07 also: `resp[2]` = 50 − ⌊held · 50 / 2000⌋, where held = ms the chord has been held in the current
       attempt (0 if not held or already completed, capped at 2000); `resp[2]` = 0 when not in progress.
   - **try unlock**: if unlocked, success. Else make a presence request of kind "Vial" (tag 0): this records it as
     pending (or refreshes it if already pending, which restarts its 15 s; or starts a conflict if a different
     request is pending or granted) and fails.
3. **Critical write with the critical window closed**: make a presence request of kind "Vial critical" (tag 0);
   reply = echo with `resp[0]` = `FF`; nothing changes.
4. **Write**: try unlock; failed: reply = echo with `resp[0]` = `FF`, nothing changes. Success: last write ← now;
   continue to the command (section 4).
5. **Read**: continue to the command.

**When the chord completes** (A S D F, nothing else, held 2 s) while a "Vial" or "Vial critical" request is pending
and there is no conflict: unlocked ← true, in progress ← false, last write ← now, and for "Vial critical" the
critical window opens for 10,000 ms. The grant is taken at once (no resend needed); the blue LED shows the 1.5 s
confirm blink (indicators.md). Several critical writes may follow within the window (one batch).

Notes:
- A refused write while locked is itself an unlock request (blue LED slow blink); so is a refused critical write.
- Lock (0xFE 0x08) does not clear a pending presence request or an open critical window; a critical write after
  Lock is still refused because step 4 needs unlocked.
- Conflicts (docs/presence.md): e.g. a pending "Vial" request (from unlock start or a locked write) followed by a
  critical write makes both refused for 15 s; the orange LED blinks fast; the chord does nothing meanwhile.

## 7. Keymap storage

RAM image: 4 layers × 69 keys of stored keycodes (keys.md 4), the 64-byte macro buffer, 8 combo entries of 10
bytes. Byte-exact EEPROM format, slot choice, checksum and save protocol: [eeprom.md](eeprom.md), "Keymap slots".
Behaviour seen from Vial:

- **Load**: once, when the key task starts: RAM ← compiled defaults (keys.md 11.1) with zero combos/macros; then,
  if a valid slot exists, its keymap, combos and macros replace them.
- **Save**: every write that changes RAM (0x05, 0x13, 0x0A, 0x0F, 0x10, combo set; section 4) restarts a 500 ms
  timer; 500 ms after the last one, a save runs in the background from the USB task, one
  EEPROM word per pass (about 0.65 s plus write time). Requests keep being answered during a save; a change during
  the save makes it start over.
- Nothing is lost on power loss: the previous slot stays valid until the new one is committed.
- EEPROM reset (0x0A) does not erase slots; it saves the defaults as a new generation.
- Layer count reported is 4; there is no room for a fifth (eeprom.md).

## 8. The Vial definition

- 738 bytes: LZMA "alone" format (`.lzma`, default parameters: lc=3, lp=0, pb=2, dictionary 8 MiB, unknown size)
  of `recovery/keyboard/vial.json` re-serialised as compact JSON (no spaces: separators `,` and `:`, keys in file
  order, UTF-8, 2,389 bytes). Python's `lzma.compress(data, format=lzma.FORMAT_ALONE)` reproduces it byte for byte.
  SHA-256 of the 738 bytes: `c0fc63a50ee8ebd822d3be1605c9bb4642f04f99ce1ee497654e1d6938586873`; of the
  2,389-byte JSON: `fd3da1485057b59ed4cbe11c048f1b0e170121ab3110a83da6b9e8e1d98b6b60`. First 13 bytes:
  `5D 00 00 80 00 FF FF FF FF FF FF FF FF`.
- Keyboard id: the first 8 bytes of the MD5 of that compact JSON: `F6 8A 27 05 97 A8 E1 05`.
- Content (generated by `recovery/keymap/gen_vial_json.py`): name "HHKB Professional HYBRID Type-S (JIS)", vendor
  0x04FE, product 0x0022, matrix 5 × 15, the 69-key JIS layout with (row, col) labels, and 19 custom keycodes
  whose order gives their numbers 0x7E00-0x7E12 (keys.md 8).
- Vial finds the keyboard by the USB serial string `vial:f64c2b3c` (usb.md 4.4).

## 9. Timing and priorities

- Every request is answered within one USB task pass (no blocking work), except 0x0B and an allowed 0x0A (0x0A
  only schedules the save).
- The gate's time checks use the tick count (1 ms). The chord timer advances on key edges and at every LED refresh
  (≤ 250 ms, indicators.md 5), so a grant can be up to one refresh late after the 2 s.
- Vial polls unlock (0x07) repeatedly while it waits; each poll refreshes the pending request, so it does not
  expire while Vial keeps polling.

## 10. Edge cases and failure handling

- Requests shorter than 32 bytes: ignored, no reply.
- A layer ≥ 4, or a (row, col) that is not a key, reads as `00 01` and ignores writes.
- 0x0E/0x0F with offset + size > 64: no data, echo (0x0F stores nothing and schedules nothing).
- 0x12/0x13 sizes above 28 are clamped; an odd size drops the last byte.
- Reset (0x0B) never replies; Vial sees the device disconnect.
- A save that cannot find a writable slot is silently dropped (eeprom.md); Vial is not told.

## 11. Test vectors (reference output)

Requests and replies are 32 bytes; trailing zero bytes are omitted as `…00` (the request bytes not shown are 0).
Fresh start, defaults loaded, tick 1234 for the uptime.

| Request | Reply |
|---|---|
| `01` | `01 00 09 …00` |
| `02 01` (t = 1234 ms) | `02 01 00 00 04 D2 …00` |
| `02 02` | `02 02 00 00 00 01 …00` |
| `02 03 00` | `FF …00` |
| `02 04` | `02 04 00 00 00 04 …00` |
| `02 09 AA` | `FF 09 AA …00` (reference: `02 09 AA …00`) |
| `11` | `11 04 …00` |
| `04 00 04 00` (Esc) | `04 00 04 00 00 29 …00` |
| `04 01 04 00` | `04 01 04 00 00 66 …00` |
| `04 01 00 03` (Fn+A) | `04 01 00 03 00 AA …00` |
| `04 00 04 01` (Fn) | `04 00 04 01 52 21 …00` |
| `04 02 04 03` | `04 02 04 03 7E 02 …00` |
| `04 01 03 0D` (Fn+RShift) | `04 01 03 0D 7E 12 …00` |
| `04 03 04 0D` (¥ key, ANSI layer) | `04 03 04 0D 00 31 …00` |
| `04 03 04 0E` (^ key, ANSI layer: LSFT(6), stored `01000223`) | `04 03 04 0E 02 23 …00` |
| `04 00 01 00` (not a key) | `04 00 01 00 00 01 …00` |
| `04 04 04 00` (layer 4) | `04 04 04 00 00 01 …00` |
| `12 00 00 1C` | `12 00 00 1C 00 E0 00 E3 00 16 00 04 00 07 00 09 00 0A 00 0B 00 0E 00 0F 00 33 00 0D 00 34 00 28` |
| `12 00 96 1C` (layer 1 row 0) | `12 00 96 1C 52 22 00 01 00 A9 00 AA 00 A8 00 B0 00 01 00 55 00 4A 00 4B 00 50 00 54 00 4F 00 58` |
| `12 00 00 28` (size 40) | same as `12 00 00 1C` except `resp[3]` = `28` |
| `0C` | `0C 10 …00` |
| `0D` | `0D 00 40 …00` |
| `0E 00 3C 08` (past end) | `0E 00 3C 08 …00` |
| `08 02 01` | `FF 02 01 …00` (reference: `08 02 01 00 …00`) |
| `14 00 00 00` | `14 00 00 00 00 01 …00` |
| `20 01 02 03` | `FF 01 02 03 …00` |
| `FE 00` | `06 00 00 00 F6 8A 27 05 97 A8 E1 05 …00` |
| `FE 01` | `E2 02 00 00 …00` |
| `FE 02 00 00` | `5D 00 00 80 00 FF FF FF FF FF FF FF FF 00 3D 88 89 C6 54 36 C3 17 4F E4 E0 0A 87 67 59 DE 47 52` |
| `FE 02 17 00` | `A2 EB` + 30 × `FF` |
| `FE 02 18 00` | 32 × `FF` |
| `FE 03 00 00` | `00 01 00 01 …00` |
| `FE 09` | 32 × `FF` |
| `FE 0D 00` | `00 08 00 00 …00` |
| `FE 0D 03 08` | `01 …00` |
| `FE 0D 01 00` | 32 × `FF` |
| `FE 0E` | 32 × `FF` |

Unlock sequence (fresh start; times in ms after the first request; chord = key indices 30-33 pressed in one scan):

| Step | Request | Reply |
|---|---|---|
| status, locked | `FE 05` | `00 00 00 03 00 02 00 04 00 05` + 19 × `FF` + `00 FF 00` |
| locked write | `05 00 00 06 00 05` | `FF 00 00 06 00 05 …00` (now pending: blue slow blink) |
| unlock start | `FE 06` | `00 01` + 30 × `FF` |
| poll, no chord | `FE 07` | `00 01 32` + 29 × `FF` |
| poll, chord held 1000 ms | `FE 07` | `00 01 19` + 29 × `FF` |
| poll, held > 2000 ms | `FE 07` | `01 00 00` + 29 × `FF` |
| status, just unlocked | `FE 05` | `01 00 00 03 00 02 00 04 00 05` + 19 × `FF` + `02 FF 57` (599 s) |
| write G = B | `05 00 00 06 00 05` | `05 00 00 06 00 05 …00` (accepted) |
| read it back | `04 00 00 06` | `04 00 00 06 00 05 …00` |
| write G = MO(1) | `05 00 00 06 52 21` | `FF 00 00 06 52 21 …00` (critical: refused, critical request pending) |
| write Fn = A | `05 00 04 01 00 04` | `FF 00 04 01 00 04 …00` (old code critical) |
| set buffer: key (0, 0), LCtrl, = Esc | `13 00 00 02 00 29` | `13 00 00 02 00 29 …00` (accepted) |
| status after 60 s idle | `FE 05` | `01 00 00 03 … FF 02 FF 1C` (540 s) |
| macro set "ab" | `0F 00 00 03 61 62 00` | echo |
| macro get | `0E 00 00 04` | `0E 00 00 04 61 62 00 00 …00` |
| layout set | `03 02 00 00 00 00` | `03 02 00 00 00 01 …00` |
| set value sub 1 | `03 01` | `FF 01 …00` |
| combo set 0 | `FE 0D 04 00 04 00 05 00 00 00 00 00 06 00` | 32 × `00` |
| combo get 0 | `FE 0D 03 00` | `00 04 00 05 00 00 00 00 00 06 00 …00` |
| EEPROM reset | `0A` | `FF …00` (critical, refused) |
| keymap reset | `06` | `FF …00` |
| lock | `FE 08` | 32 × `FF` |
| status | `FE 05` | `00 00 00 03 00 02 00 04 00 05` + 19 × `FF` + `00 FF 00` |
| critical write while locked | `05 00 00 06 52 21` | `FF …` (critical request pending) |
| (chord held 2.1 s, released) | | |
| status | `FE 05` | `01 00 …` + `02 FF 57` |
| write G = MO(1) | `05 00 00 06 52 21` | echo (accepted, window open) |
| write G = TG(1) | `05 00 00 06 52 61` | echo (accepted) |
| 10 s later: write G = A | `05 00 00 06 00 04` | `FF …` (old code TG(1) is critical, window closed) |

Conflict (fresh start):

| Step | Request | Reply / effect |
|---|---|---|
| unlock start | `FE 06` | `00 01` + 30 × `FF`; Vial request pending |
| critical write | `05 00 00 06 52 21` | `FF …`; conflict: blue off, orange fast blink for 15 s |
| chord held 2.1 s, poll | `FE 07` | `00 01 32` + 29 × `FF` (still locked) |
| 15 s later, unlock start | `FE 06` | `00 01` + 30 × `FF` (pending again) |

## 12. What is ikarosu-specific

- The whole gate (section 6): dmk answers "unlocked" to everything and offers the switch-matrix query.
- The seconds-left bytes 29/31 of the unlock status.
- VIA protocol 9 instead of dmk's 12 for VIA v3 (Vial rejects 12).
- The Vial definition from our own `vial.json` (real JIS geometry, ikarosu's custom keycodes).
- Without dmk's VIA custom-value menus (tuning, calibration, debug, Bluetooth pairing over raw HID): 0x07, 0x08
  and 0x09 are unhandled.
- Settings reset commands (VIA custom values 37-39 in dmk's own HHKB build) are not built.

## 13. Open questions

1. **Unsupported keycodes become transparent** silently (5.1), and some storable Vial keycodes do nothing when
   pressed (keys.md 6.4). Should writes of unsupported codes be refused (reply `FF`) so Vial shows the old value,
   or should Vial's definition hide them? The translation itself is part of the EEPROM format and must stay
   stable for stored values.
2. **0x06 dynamic keymap reset** is gated as critical (it asks for a chord) but is not implemented (`FF`).
   Implement it (= 0x0A without clearing macros and combos?), or answer `FF` without involving the gate?
3. Settled (2026-12-01): KC_NO is stored as `40000000` (5.1).
4. **System power/sleep/wake** (5.1) are now unsupported. If a system-control report is ever added (usb.md),
   give them distinct stored values and send them there.
5. **Reset with a save pending**: 0x0B (and the reset key, keys.md) reset at once. A change made in the last
   500 ms, or a save still being written, is lost (the previous slot stays valid). Finish the save first?
