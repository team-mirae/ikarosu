> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Data EEPROM map and formats

Spec for the clean-room rewrite (REENGINEER.md, Phase 2). Behaviour and byte formats only. Reference: tag
`ref-dmk-6cdd1ce`. All multi-byte values are little-endian. Addresses are absolute (the data EEPROM is
`0x08080000`–`0x080817FF`, 6 KiB); "offset" means address − `0x08080000`.

Related: [platform.md](platform.md) (SW6 erase, resets), [dip.md](dip.md), [tasks.md](tasks.md) (which task
writes), calibration.md (what the calibration fields mean), hybrid.md (Bluetooth fields), vial.md (keycode
encoding, combos, macros, the commands that trigger saves), docs/tide.md (pairing protocol),
docs/rom-dfu-backup.md and docs/calibration.md (stock layout as found).

## Purpose

The data EEPROM is shared by PFU's updater (Bank 1), PFU's stock application (when installed) and ikarosu.
ikarosu must keep PFU's data intact (factory calibration above all: it is per unit and cannot be recreated), keep
its own data where stock does not destroy it by accident, and survive power loss during any of its writes.

The stored formats are a **compatibility interface**: the new firmware must read what the reference wrote (users'
keymaps, Bluetooth profile, tide pairings) and write the same formats, so a unit can move between the reference
and the new firmware in both directions during the rollout.

## Map

| Offset | Size | Owner | Content | ikarosu reads | ikarosu writes |
|---|---|---|---|---|---|
| `0x0000` + m·`0x100` | `0x100` each | PFU | stored keymap of profile m: standard layer, Fn layer at +`0x80`, one byte per PFU key position (number of profiles not established) | no | never |
| `0x0348` | 1 | PFU (Classic) | Bank 2 status (Classic models only) | no | never |
| `0x0360` | 4 | PFU | Bank 2 boot flag (`0x01` = valid, Bank 1 starts Bank 2) | no | SW6 (byte `0x00`); E0 (word `0x00000000`) |
| `0x0370` | 4 | PFU | companion word (a CRC tag on Classic; cleared by stock's own E0) | no | E0 (word `0x00000000`) |
| `0x0600`–`0x0AEF` | 1,264 | ikarosu | keymap slot 0 | at key-task start | Vial saves |
| `0x0AF0`–`0x0FDF` | 1,264 | ikarosu | keymap slot 1 | at key-task start | Vial saves |
| `0x0FE0`–`0x0FFF` | 32 | — | unused | | |
| `0x1000`–`0x10FF` | 128 × int16 | PFU factory | T0: factory rest level per key | no | never |
| `0x1100`–`0x11FF` | 128 × int16 | PFU factory | T1: factory actuation distance above rest per key | yes (calibration) | never |
| `0x1200`–`0x12FF` | 128 × int16 | PFU factory | T2: unknown (all 0 but Ctrl = 1 on the test unit) | no | never |
| `0x1310` | 2 | PFU factory | `0xAAAA` = factory tables valid | yes | never |
| `0x1330` | 4 | PFU | updater version (B2.26 on the test unit) | no | never |
| `0x1338` | 4 | PFU | application version (A2.49) | no | never |
| `0x1350` | 4 | PFU | update-request word (`1` = Bank 1 starts in updater mode) | no | E0 (word `0x00000001`) |
| `0x1500`–`0x164F` | 336 | ikarosu | settings record | at boot | main variant: on change |
| `0x1650`–`0x16FF` | 176 | — | unused by ikarosu | | |
| `0x1700`–`0x178F` | 4 × 36 | ikarosu | tide pairing slots | on tide auth/pair | main variant: tide pair/unpair |
| `0x1790`–`0x17FF` | 112 | — | unused by ikarosu | | |

Everything ikarosu never writes must stay byte-for-byte as found. Known overlaps and uncertainties (open
questions 1–3): stock A2.49 uses a shortcut-layer area at `0x0700` + mode·`0x200` that overlaps the keymap
slots; an ikarosu source note places PFU "profile shortcut maps" at `0x1400` + p·`0x100` (p = 0–2), which would
include `0x1500`. On the test unit, reinstalling stock left `0x0600`–`0x0FFF` and `0x1500`+ all zero
(docs/hardware-log.md), i.e. a stock install clears ikarosu's areas.

Factory-table index: entry k at offset base + 2k, k = col·8 + row (col 0–14, row 0–7; 120 of 128 used).

## Writing the data EEPROM (all writers)

One word (or, for the SW6 flag, one byte) at a time, per RM0376:

1. If FLASH_PECR.PELOCK: write FLASH_PEKEYR ← `0x89ABCDEF` then `0x02030405`. If still locked: fail.
2. Wait FLASH_SR.BSY = 0. Clear WRPERR, PGAERR, SIZERR, NOTZEROERR, FWWERR and EOP (write 1s).
3. Store the aligned word (FLASH_PECR.FIX left 0: the hardware erases first only when needed).
4. Wait BSY = 0. Success = none of those error flags set **and** the word reads back equal.
5. Set PECR.PELOCK again.

Rules for ikarosu's own areas:
- Skip the write when the word already holds the value (wear and time; a skipped word still counts as a step
  where the format says so).
- Only the USB task writes at runtime ([tasks.md](tasks.md)); the only other writer is the SW6 path before the
  scheduler. No two writers ever interleave.
- A word write takes milliseconds (datasheet t_prog); flash instruction fetches stall meanwhile, which is why
  the scanner runs from RAM ([platform.md](platform.md)).

## Keymap slots (main variant)

Two slots of 316 words (1,264 B) each, at `0x08080600` (slot 0) and `0x08080AF0` (slot 1). Recovery never reads
or writes them.

### Slot format

| Word | Content |
|---|---|
| 0 | magic `0x324A4D44` (bytes `44 4D 4A 32`, "DMJ2": JIS, format 2) |
| 1 | generation, uint32, increases by 1 per save attempt |
| 2 | checksum (below) |
| 3 | commit marker `0x54494D43` (bytes `43 4D 49 54`, "CMIT") when complete; `0` while being written |
| 4–279 | keymap: 4 layers × 69 keys, one 32-bit keycode each; word 4 + l·69 + k = layer l, key index k |
| 280–299 | combos: 8 entries × 10 B, packed bytes (entry: input[4] uint16, output uint16) = 80 B |
| 300–315 | macro buffer: 64 B |

- Keycodes are the firmware's 32-bit internal keycodes, the same encoding Vial's keycode translation maps to and
  from (vial.md). The new firmware keeps this encoding and the "DMJ2" magic. One addition: `40000000` means
  "no key" (Vial's KC_NO, keys.md section 4); the reference stored KC_NO as 0 (transparent). Existing slots need no
  migration: their 0 entries stay transparent. The reference main firmware reads `40000000` as an empty key (HID
  usage 0, nothing sent), so going back to it keeps the keymap.
- Key index k (0–68) is the position in the physical layout table (row, column of the EC matrix):

  | k | (r,c) | k | (r,c) | k | (r,c) | k | (r,c) | k | (r,c) |
  |---|---|---|---|---|---|---|---|---|---|
  | 0 | 4,0 | 14 | 2,13 | 28 | 0,13 | 42 | 3,0 | 56 | 4,1 |
  | 1 | 4,3 | 15 | 2,0 | 29 | 0,0 | 43 | 3,3 | 57 | 1,1 |
  | 2 | 4,2 | 16 | 2,3 | 30 | 0,3 | 44 | 3,2 | 58 | 1,3 |
  | 3 | 4,4 | 17 | 2,2 | 31 | 0,2 | 45 | 3,4 | 59 | 0,1 |
  | 4 | 4,5 | 18 | 2,4 | 32 | 0,4 | 46 | 3,5 | 60 | 3,1 |
  | 5 | 4,6 | 19 | 2,5 | 33 | 0,5 | 47 | 3,6 | 61 | 1,6 |
  | 6 | 4,7 | 20 | 2,6 | 34 | 0,6 | 48 | 3,7 | 62 | 1,11 |
  | 7 | 4,11 | 21 | 2,7 | 35 | 0,7 | 49 | 3,11 | 63 | 1,8 |
  | 8 | 4,8 | 22 | 2,11 | 36 | 0,11 | 50 | 3,8 | 64 | 1,9 |
  | 9 | 4,9 | 23 | 2,8 | 37 | 0,8 | 51 | 3,9 | 65 | 1,10 |
  | 10 | 4,10 | 24 | 2,9 | 38 | 0,9 | 52 | 3,10 | 66 | 1,12 |
  | 11 | 4,12 | 25 | 2,10 | 39 | 0,10 | 53 | 3,12 | 67 | 1,14 |
  | 12 | 4,14 | 26 | 2,12 | 40 | 0,12 | 54 | 3,14 | 68 | 1,13 |
  | 13 | 4,13 | 27 | 2,14 | 41 | 0,14 | 55 | 3,13 | | |

  (k = 0 is Esc, row by row to k = 68, the right arrow; key names: keys.md.)
- Combos and macros are stored and editable through Vial even though combo and macro processing is compiled
  out; keep them byte-exact.

### Checksum

32-bit FNV-1a over bytes: start with `2166136261`; for each byte b: h ← (h XOR b) × `16777619` mod 2^32. The
bytes are word 1 (generation) then words 4–315, each word's four bytes least-significant first. Words 0, 2 and 3
are not covered.

### Validity and choice at load (key-task start)

- A slot is **valid** when word 0 = magic, word 3 = commit marker, and word 2 = checksum of its contents.
- Both valid: use slot 1 if (generation₁ − generation₀), taken as a signed 32-bit value, is > 0, else slot 0
  (wrap-safe "newer").
- One valid: use it. None valid: keep the compiled-in default keymap with combos and macros zeroed; nothing is
  written until the first change. (The ANSI format-1 slots, "DMK1", are never valid on JIS.)
- The active slot's generation becomes the current generation.

### Save protocol

Trigger: every Vial change (keymap, combos, macros, VIA EEPROM reset) restarts a 500 ms timer; when 500 ms
pass without a change, a save becomes pending. VIA "EEPROM reset" loads the defaults into RAM and saves them as
a new generation; it does not clear the slots.

When a save is pending and none is in progress, choose the target:
1. Candidate = the slot that is not active (slot 0 if none is active).
2. A slot is **writable** if its word 0 is the magic; or (slot 0 only) its word 0 is the format-1 magic
   `0x314A4D44`; or the other slot is valid; or all 316 of its words are 0.
3. If the candidate is not writable: if a slot is active, or slot 1 is not writable either, **drop the save**
   (silently; it is retried only after the next change). Otherwise the candidate is slot 1.

Then increment the generation, compute the checksum over the current RAM keymap/combos/macros, and write one
step per USB-task pass (≤ 2 ms apart), in this order:

| Step | Word | Value |
|---|---|---|
| 0 | 3 | `0` (uncommit first) |
| 1 | 0 | magic |
| 2 | 1 | generation |
| 3 | 2 | checksum |
| 4 … 315 | 4 … 315 | payload, read live from RAM |
| 316 | — | re-hash the slot as now stored in EEPROM; if it differs from the checksum (Vial changed something during the save), stop here, leave the slot uncommitted and make a save pending again (next pass starts over with a new generation) |
| 316 | 3 | commit marker |

After the commit the target becomes the active slot. Any failed word write aborts the save: the slot stays
uncommitted and the save is retried as if Vial had just changed something (the 500 ms timer restarts; the retry
starts over with a new generation). Deliberate difference from the reference: it drops the save after a failed
word and retries only after the next Vial change, so a change could be silently lost. The other slot is never
touched, so power loss at any point leaves the previous keymap loadable.

Timing: a full save is 317 steps, ≥ 634 ms plus write time for changed words; an unchanged word costs one pass.
Every save writes at least words 3 (twice), 1 and 2.

## Settings record (`0x08081500`, 336 B)

Read once at boot (platform init, before the scheduler). Written only by the main variant's USB task; the
recovery variant reads it but never writes it.

### Layout

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `0x484B4A45` (bytes `45 4A 4B 48`): JIS record |
| 4 | 1 | version = 2 |
| 5 | 1 | actuation % (written as actuation ‰ / 10; ignored on load) |
| 6 | 2 | CRC-16 over offsets 8–335 (below) |
| 8 | 150 | baseline[col][row], 15 × 5 uint16, entry at 8 + 2·(col·5 + row) |
| 158 | 150 | peak[col][row], same indexing |
| 308 | 1 | rapid-trigger byte: kept as stored and written back unchanged; never used (calibration.md) |
| 309 | 1 | bottom dead zone, 0–10 (steps of 25 ‰) |
| 310 | 2 | actuation point, ‰ of range |
| 312 | 2 | rapid-trigger press delta, ‰ |
| 314 | 2 | rapid-trigger release delta, ‰ |
| 316 | 2 | reset zone, ‰ |
| 318 | 1 | bits 0–2 scan-rate index; bits 3–4 Grave Escape "ignore"; bits 5–6 0; bit 7 power saving |
| 319 | 1 | tapping term, units of 10 ms |
| 320 | 1 | quick-tap term, units of 10 ms |
| 321 | 1 | bit 0 permissive hold; bit 1 tap preferred; bit 2 oversampling (USB); bit 3 custom calibration; bit 4 EC debug; bit 5 output choice (1 = Bluetooth, hybrid.md 4; written 0 by the reference); bits 6–7 copy of LED mode 0's low 2 bits |
| 322 | 2 | classic release hysteresis, ‰ |
| 324 | 6 | response curve: enable, P1, P2, P3, depth, smoothing (calibration.md) |
| 330 | 1 | low nibble LED mode 0 (0–4); high nibble Bluetooth sleep probe rate, Hz (1–10; 0 = 1) |
| 331 | 1 | low nibble LED mode 1 (0–4); high nibble Grave Escape override flags |
| 332 | 1 | bits 0–5 debug flags; bit 6 "bottom dead zone byte valid"; bit 7 "packed Bluetooth power format" |
| 333 | 1 | bit 7 written as 1; bit 6 Bluetooth oversampling; bits 0–5 Bluetooth sleep minutes + 1 (1–61) |
| 334 | 1 | bit 0 Bluetooth matrix wake; bits 1–4 Bluetooth indicator flags; bits 5–7 power-button short-press action |
| 335 | 1 | bit 7 "extended Bluetooth fields valid"; bits 0–4 deep-sleep index × 3 + long-press action; bits 5–6 last Bluetooth profile (0–3) |

CRC-16: polynomial `0x1021`, initial `0xFFFF`, MSB first, no reflection, no final XOR (CRC-16/CCITT-FALSE), over
the 328 bytes at offsets 8–335.

Deep-sleep index → minutes: 0, 1, 3, 5, 10, 20, 30, 40, 50, 60. Long-press action 0–2, short-press action 0–7:
hybrid.md. Scan-rate index → period: 0 = 10 ms, 1 = 8 ms, 2 = 4 ms, 3 = 2 ms, 4 = 1.25 ms (ec-scan.md).

### Load (boot)

Start from defaults (table below). The record is used only if magic = `0x484B4A45` **and** version = 2 **and**
the CRC matches; otherwise every field keeps its default (no partial use, no older versions, no ANSI records).
With a valid record, each field is taken only if in range, else its default stays:

| Field | Accepted | Default |
|---|---|---|
| scan-rate index | ≤ 4 | 4 (1.25 ms) |
| power saving | any | on |
| tapping term | 5–50 | 22 (220 ms) |
| quick-tap term | ≤ 50 | 15 (150 ms) |
| permissive hold, tap preferred, oversampling, custom calibration | any | 1, 0, 0, 1 |
| LED modes 0 / 1 | ≤ 4 each | 2 / 3 |
| Bluetooth sleep probe rate | 1–10 | 1 Hz |
| debug flags (bits 0–5) | any | 0 |
| Grave Escape overrides / ignore | any | 0 / 0 |
| actuation, press, release | 25–1125 ‰ each | 750, 25, 25 |
| reset zone | ≤ 150 ‰ | 50 |
| (after the above) if actuation ≤ reset zone | actuation := reset zone + 25 | |
| rapid trigger enabled | any | off (kept as stored; never used, calibration.md) |
| bottom dead zone | ≤ 10, only if byte 332 bit 6 | 5 |
| classic release | 25–1125 ‰ | 100 |
| response curve | per field (calibration.md) | 0, 15, 50, 80, 40, 10 |
| baseline (per key) | custom calibration set and 20–2000 | 800 |
| peak (per key) | custom calibration set and > baseline + 150 and ≤ 4095 | baseline + 2370 (≤ 4095, else 4000) |
| Bluetooth oversampling | byte 333 bits 7 and 6 both set (any valid record) | off |
| Bluetooth: only if byte 333 bits 0–5 are 1–61 | sleep minutes = value − 1; matrix wake | 30 min, off |
| … and only if also byte 335 bit 7 | indicator flags, short action, deep index and long action (packed if byte 332 bit 7, else deep index 2 and long action = byte 335 bits 3–4), last profile. A decoded deep index ≥ 10 or long action ≥ 3 leaves those two at their defaults; the other three fields are still taken | `0x0F`, 1, 2 (3 min), 0, 0 |

(The Hybrid's factory baseline is not used for these defaults: every key defaults to 800 / 3170. ikarosu's
factory actuation from T1 is separate: calibration.md.)

### Save (main variant)

- Trigger: any setting change restarts a 500 ms timer; the save runs in the USB task when it expires. In ikarosu
  the only runtime change is the active Bluetooth profile (byte 335 bits 5–6, whenever the selected profile
  differs from the stored one). There is no VIA settings menu, and nothing in ikarosu can start a calibration
  run (the request mailbox exists, but no command or key posts to it), so the calibration fields only ever
  carry what was loaded or the defaults.
- If a calibration run were in progress, the save is postponed (marked changed again) instead.
- Writable check: stored magic = JIS magic → writable, whatever the version and the other bytes say (a record
  damaged by a failed write or a power loss is rewritten whole by the next save); stored magic = 0 → writable only
  if all 336 bytes are 0; any other magic (ANSI records, foreign data) → never written. Deliberate difference from
  the reference (decided 2026-12-01): with JIS magic it also required version 2, or bytes 324–335 all 0, so a record
  whose version byte was damaged was never written again and the Bluetooth profile was never saved.
- Build the whole record from current RAM state (fields snapshotted in one critical section), with: magic,
  version 2, actuation % = actuation ‰ / 10, byte 332 = debug flags | `0x40` | `0x80`, byte 333 = `0x80` |
  (`0x40` if Bluetooth oversampling) | (sleep minutes + 1), byte 335 = `0x80` | packed power | profile << 5,
  byte 321 bits 6–7 = LED mode 0 & 3, byte 330 high nibble = sleep probe Hz, byte 331 high nibble = Grave Escape
  overrides; CRC last.
- Write the 84 words in order, skipping equal words, **1 ms task delay after each word written**. On any failure:
  relock, mark changed again (retry 500 ms later).
- Not atomic: power loss mid-save leaves a record whose CRC fails, so the next boot uses defaults (and the next
  save rewrites it, since the magic still matches).

## Tide pairing slots (main variant)

Four slots of 36 B at `0x08081700` + 36·n (n = 0–3). Protocol: docs/tide.md, ikarosu's tide module.

| Offset in slot | Size | Content |
|---|---|---|
| 0 | 4 | magic `0x50444954` (bytes `54 49 44 50`, "TIDP") |
| 4 | 32 | pairing key K, byte i at offset 4 + i |

- Load: the slot holds a key iff the magic matches and the key is not all zero.
- Store (pair into slot n): word 0 ← 0; the eight key words; if the key is non-zero, word 0 ← magic; then read
  the eight key words back; success iff all equal. Unpair = store an all-zero key (magic stays 0). "Unpair all"
  stores an all-zero key into each of the four slots in turn.
- Each word goes through the common writer above (skip equal words, clear and check the error flags, read back).
  Success additionally needs word 0 to read back as written. Deliberate difference from the reference: it writes
  these words without skipping equal values and without clearing or checking the error flags, and it never reads
  word 0 back, so a failed magic write still reports success. The stored bytes are the same.
- Runs in the USB task with the scheduler suspended (interrupts on) while the tide request is handled: 9 word
  writes for a pair or a single unpair, 36 for "unpair all"; tens of ms (up to a few hundred for unpair all).
- No command reads a key back out.

## PFU words written on the way to Bank 1

| Path | Writes | Then |
|---|---|---|
| E0 accepted (both variants; after the presence chord), once 50 ms have passed since the request was handled (the acknowledgement is queued at that moment) and no reply is waiting | interrupts masked; word `0x08080360` ← 0; word `0x08080370` ← 0; word `0x08081350` ← 1 (each: unlock if locked, wait BSY, write, wait BSY, relock; no error check) | system reset; Bank 1 starts in updater mode; Bank 2 is not erased |
| SW6 at boot | byte `0x08080360` ← `0x00` | Bank 2 page erase, reset ([platform.md](platform.md)) |

These copy what stock A2.49's own E0 handler does (docs/dmk-jis-report.md).

## State and lifetime

| State | RAM | EEPROM |
|---|---|---|
| Keymap, combos, macros | live copy (key task reads, USB task writes) | slots; survive firmware installs that keep the EEPROM; stock install clears them |
| Active slot, generation, save progress | USB task | — |
| Settings | live copy | record at `0x1500` |
| Tide keys | none persistent | pairing slots |
| Factory tables | ikarosu reads T1 and the valid marker per key, once, during the first 16 scans | PFU's, read-only |

## Timing and priorities

- Settings record: read in platform init before the scheduler (no concurrency).
- Keymap slots: read once at key-task start (before the first key event is processed).
- All runtime writes: USB task, priority 2. Keymap saves are spread one word per pass so USB keeps working;
  settings saves yield 1 ms between words; tide writes happen with the scheduler suspended.

## Edge cases and failure handling

- Power loss during a keymap save: the target slot is uncommitted (word 3 = 0) → invalid; the other slot loads.
- Power loss during a settings save: CRC fails → defaults next boot.
- Both keymap slots unwritable (foreign data present, no valid slot): saves are silently dropped; the keyboard
  keeps working from RAM until power-off.
- Factory marker `0x1310` ≠ `0xAAAA`: no factory thresholds (calibration.md); nothing is written.
- An EEPROM area of another model (ANSI magic `0x484B4345` etc.) is never interpreted or overwritten.

## What is ikarosu-specific

- The keymap slots, settings record and their formats come from dmk; ikarosu keeps them so keymaps persist
  across reference ↔ new firmware.
- Tide pairing slots, the E0 words and the factory-T1 reads are ikarosu's.
- Absent: dmk's compact storage format, its SW5+SW6 erase, the VIA "full settings reset" (which clears slots and
  record), any VIA custom settings menu. The firmware never clears its own areas.

## Test vectors

Host-checkable; computed for this spec.

1. CRC-16/CCITT-FALSE of ASCII `123456789` = `0x29B1`.
2. Keymap checksum, generation 1, all 312 payload words 0: `0x7DA03404`. Generation 2, payload 0: `0xCC9577B7`.
   Generation 1, payload word i = i (i = 0–311): `0x6C8AA4FC`.
3. Slot choice: slot 0 valid gen `0xFFFFFFFF`, slot 1 valid gen `0x00000000` → slot 1 (wrap). Slot 0 gen 5,
   slot 1 gen 5 → slot 0. Slot 1 word 3 = 0 → slot 0 only.
4. Settings record for a fresh unit (all defaults; Hybrid factory baselines unused) after selecting Bluetooth
   profile 1: bytes 0–7 `45 4A 4B 48 02 4B 55 15`; offsets 8–157 = `20 03` × 75; 158–307 = `62 0C` × 75;
   308–335 = `00 05 EE 02 19 00 19 00 32 00 84 16 0F 89 64 00 00 0F 32 50 28 0A 12 03 C0 9F 3E A6`. CRC `0x1555`.
   Same with profile 0 (byte 335 = `86`): CRC `0x3137`.
5. Writable check: 336 zero bytes → writable; magic `0x484B4345` (ANSI) → not writable; JIS magic, version 1,
   byte 330 non-zero → writable (reference: not writable); JIS magic, version 0xFF, all other bytes 0xFF →
   writable.
6. Tide slot: key bytes `00 01 … 1F` in slot 2 → `0x08081748` = `54 49 44 50`, `0x0808174C` = `00 01 02 03`, …,
   `0x08081768` = `1C 1D 1E 1F`.
7. Factory index: key at col 13, row 2 → T1 entry at `0x08081100` + 2·(13·8 + 2) = `0x080811D4`. Measured on
   the test unit: ¥ is index 108 (col 13, row 4), T0 295, T1 1667 (docs/data/2026-11-27-factory-tables.txt).

## Open questions

1. Stock's exact use of `0x0700` + mode·`0x200` (overlaps the keymap slots) and of `0x1400`+ (the source note's
   "profile shortcut maps", which would cover `0x1500`). A ROM-DFU dump of a unit running stock with every
   profile used would settle it.
2. How many PFU keymap profiles at `0x0000`, and what exactly `0x0348`, `0x0360` (byte or word, value) and
   `0x0370` mean to Bank 1 on the Hybrid.
3. A stock install clears ikarosu's areas on the test unit: is that the stock application or Bank 1, and does it
   also clear `0x1700` (tide)?
4. Settled (2026-12-01): keep the 32-bit encoding and "DMJ2"; KC_NO is `40000000` (see Layout).
5. Data EEPROM endurance: every keymap save rewrites the slot header (commit word twice); settings saves happen
   on every Bluetooth profile change. Fine at datasheet endurance, but worth a number if profiles switch often.
