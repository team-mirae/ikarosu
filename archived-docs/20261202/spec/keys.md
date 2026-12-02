> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Spec: key processing (layers, keycodes, report state, custom keys, default keymaps)

Status: written 2026-12-01 from the reference build `ref-dmk-6cdd1ce` (main image byte-identical to
`local/reference/ref-dmk-6cdd1ce/ikarosu-main-<serial>-bank2.bin`). Behaviour was read from the patched tree and
checked by running the reference's key-processing, layer, report and Vial code on the host with the real keymap
(the vectors in section 13 are that run's output, not hand-written, except where a vector names a deliberate
difference from the reference).
Reviewed 2026-12-01 against the reference sources and image; bugs and accidents of the reference are corrected
and marked "Deliberate difference from the reference" (REENGINEER.md, Decided).
Board: HHKB Professional HYBRID Type-S JIS, 69 keys.

Related specs: [ec-scan.md](ec-scan.md) (where key edges come from), [usb.md](usb.md) (how the keyboard state
and consumer usages reach the host, report formats, queueing), [hybrid.md](hybrid.md) (Bluetooth output and the
Bluetooth keycodes' actions), [vial.md](vial.md) (how the keymap is read and written, keycode translation,
EEPROM format), [indicators.md](indicators.md), [tasks.md](tasks.md), docs/ansi-mode.md, docs/presence.md,
docs/keymap.md.

## 1. Purpose

Turn physical key edges into the keyboard's output: a keyboard state (modifier byte, six press-ordered slots,
a full bitmap), consumer-key usages, and actions (layers, Bluetooth, USB output, ANSI mode, reset). Resolve every
key through a stack of four keymap layers. Keep that state consistent whatever order keys are pressed and
released in, and whatever the layers do meanwhile.

## 2. Variants, and what is absent

| | recovery | main |
|---|---|---|
| Keymap | fixed in flash, 2 layers (section 11.2) | 4 layers in RAM, loaded from EEPROM, editable over Vial (vial.md) |
| Keyboard output to USB | boot report only (usb.md) | NKRO bitmap in report protocol, boot report in boot protocol |
| LSFT(kc)-style keys | modifier and key in one state change | modifier first, in a state change of its own (section 7.4) |
| Bluetooth keycodes, USB-output key, ANSI mode | absent from the keymap (the Bluetooth hook still exists) | present |
| bada-tide key-sent hook | absent | present (docs/tide.md) |
| Presence chord observer | present | present |

**Compiled out in every ikarosu build; an implementation must not add them:** hold-tap (mod-tap, layer-tap),
one-shot keys, combos and chords, key macros (static and Vial), mouse keys, gamepad, MIDI, RGB lighting,
encoders, Grave Escape, layer-triggered macros, the "system 1/2" selector keys, the debug LED and activity LED.
The reference still recognises layer up/down codes (0x7C01/0x7C02), but they cannot be stored (Vial maps them to
0), so they are unreachable; leave them out. Vial can still *store* combos, macros and keycodes of these kinds (vial.md); section 6.4 says
what such stored keycodes do when pressed.

## 3. Inputs

### 3.1 Key edges

From the scan task (ec-scan.md), one message per matrix row whose state changed during a scan pass. A message
carries: the row (0-4), the row's full 15-bit column state after the pass, and a "first changed row of this
pass" flag. Rows of one pass arrive in ascending row order. When calibration starts or the scanner republishes,
it may send all five rows as released.

The key task keeps the last state of every row. For each row message it derives the changed columns and turns
them into edges **in ascending column order**, each edge being (row, col, pressed/released). All edges of one
scan pass form one **batch**; the batch starts with the first edge derived from a message carrying the
"first changed row" flag.

The physical key behind (row, col) is the **key index** 0-68 from the table in section 11.1 (the order of
layout, left to right, top to bottom, Esc = 0, → = 68). The six positions not in the table, (1,0), (1,2), (1,4),
(1,5), (1,7) and (2,1), are unmapped; an edge there has key index "none", resolves to "no key" and is ignored after
the observers (3.2) have seen it.

### 3.2 Observers before the keymap

Every edge, in order, goes to these observers before anything else. Each may **consume** the edge (then nothing
else happens with it, see 6.1):

1. **Presence chord** (docs/presence.md, `recovery/keyboard/modules/pfu/ikarosu_presence.c`): sees the key index
   and press/release, never consumes.
2. **ANSI mode, shifted translation** (main; docs/ansi-mode.md, `ikarosu_ansi.c`): tracks the physical state of
   LShift (index 42); while ANSI mode is on and LShift is held, consumes presses of its 15 translated positions
   and their matching releases (section 9).

### 3.3 Other inputs

- Host keyboard LED state (Caps Lock etc.): not used by key processing (indicators.md).
- The current output (USB or Bluetooth, hybrid.md): not used by key processing; the report pipeline diverts.
- The keymap (main: RAM copy, vial.md; recovery: flash).

## 4. Keycodes (the stored 32-bit form)

Every keymap entry is a 32-bit value. In the main build this is also the **EEPROM storage format** (vial.md), so
the encoding is an external interface: keymaps written by the reference must mean the same to the new firmware.

| Value (hex) | Class | Meaning when pressed (section 6) |
|---|---|---|
| `00000000` | transparent | fall through to the next active layer below; if nothing below, no key |
| `00000001`-`000000BF` | HID keyboard usage (page 0x07) | key in the report |
| `000000E0`-`000000E7` | HID modifier | modifier bit 0-7 (LCtrl, LShift, LAlt, LGUI, RCtrl, RShift, RAlt, RGUI) |
| `000000E8`-`000000FF` | (usage numbers above modifiers; Vial's mouse keys land in F0-FF) | nothing (6.4) |
| `0100MMKK` | modified key ("LSFT(kc)" etc.): modifier mask MM (bit 0 LCtrl ... bit 7 RGUI), usage KK | section 7.4 |
| `100000LL` | momentary layer LL (0-15) ("MO", Fn) | layer on while held |
| `080000LL` | toggle layer LL ("TG") | layer toggled on press |
| `0C0000LL` | move to layer LL ("TO") | only layer LL latched, on press |
| `0D0000LL` | default layer LL ("DF") | default layer set, on press |
| `2000UUUU` | consumer usage UUUU (page 0x0C) | consumer press/release |
| `00007C00` | reset ("bootloader") | immediate MCU reset on press (this board has no bootloader jump: it is NVIC system reset) |
| `00007820`-`0000782B` | RGB keys | nothing (6.4) |
| `00007E00`-`00007F3F` | custom keycodes | section 8 |
| `00007100`-`000071FF`, `00007A00`-`00007AFF` | Vial MIDI and other passthrough ranges | nothing (6.4) |
| `000000C0`-`000000DF` | Vial macro M0-M31 (stored as these usage numbers) | nothing (6.4) |
| `8xxxxxxx` (top nibble 8), `04xxxxxx`, `40xxxxxx` | hold-tap (layer-tap, mod-tap) | nothing (6.4) |
| `02xxxxxx` | one-shot layer/modifier | nothing (6.4) |
| `00000081`-`00000083` | HID usages 0x81-0x83 (Keyboard Volume Down, Locking Caps Lock, Locking Num Lock) | key in the report, like any usage. Vial's System Power/Sleep/Wake are not stored as these (vial.md 5.1). Deliberate difference from the reference: the reference stored System Power/Sleep/Wake as these values, so they went out as these three keyboard usages |
| `40000000` | no key (Vial's KC_NO), both variants | consumed: stops the fall-through, no effect. Deliberate difference from the reference: main stored KC_NO as 0 (transparent), so an upper-layer key could not be made dead, and only recovery had this value (Fn+Q) |
| any other value | | nothing (6.4) |

Encodings of hold-tap and one-shot are defined in vial.md (they only ever come from Vial writes).

## 5. Layers

### 5.1 State

RAM only, reset at every start:

- **held**: a set of layers 0-15, each with a reference count (saturating at 255). A momentary press adds a
  reference; its release removes one; the layer is held while its count is non-zero. Two Fn keys held together
  keep layer 1 until both are released.
- **latched**: a 16-bit set, initially {0}. Changed by toggle (flip one bit), move (replace the set with one bit),
  and by the default-layer action (below).
- **default**: none, or one layer. Initially none.

Derived:

- **overlay** = latched ∪ held.
- **active set** (the "layer state" other modules and the LEDs read) = overlay ∪ {default}; if that is empty,
  {0}. **top layer** = the highest layer in the active set.
- Setting the default layer the first time removes layer 0 from latched (so layer 0 stops being a base under
  everything); later default changes keep latched as it is. Move (TO) sets latched to exactly {LL}.

Every change recomputes the active set; observers are told the new top layer only when the active set actually
changed (no subscriber uses this in ikarosu).

### 5.2 Lookup

To resolve key index k:

1. Lookup set = overlay if not empty; else {default} if set; else {0}.
2. From the highest layer in the lookup set down to 0, skipping layers not in the set: the first entry that is
   not 0 is the key. Layers 4-15 exist in the state but have no keymap: they read as 0 (transparent).
3. If nothing was found and a default layer is set and the lookup set is not exactly {default}: the key is the
   default layer's entry (which may be 0).
4. Otherwise: no key.

Consequence (reference): after DF(n), keys that are transparent on layer n give nothing at all when no other
layer covers them (with the main keymap, DF(2) leaves only Fn+... unusable and 1-4/0 working: vector K16). After
TO(n) with no default set, keys transparent on layer n give nothing.

### 5.3 Press-time resolution

A key's code is resolved **once, at press**, and remembered per key index. The release acts on the remembered
code, whatever the layers are by then (vector K19: A pressed on layer 0, Fn pressed, A released: A is released).
If a release arrives for a key with nothing remembered (the press was consumed by an observer, or the remembered
code was 0), the release resolves through the current layers instead. Remembered codes are cleared on release.

### 5.4 What changes layers

Only these, all in the key task: momentary keys (press/release), toggle, move and default keys (press only),
ANSI mode (adds/removes a held reference on layer 3, section 9), and nothing else. No layer state is persisted.
The keymap reports 4 layers; momentary or toggle keys for layers 4-15 change the state but select empty layers.

## 6. Processing a key edge

### 6.1 Order

For each edge (in batch order):

1. Observers (3.2). Consumed: stop.
2. Press: resolve (5.2) and remember (5.3). Release: take the remembered code (or resolve).
3. Code 0: stop (nothing happens; on press the batch is not flushed either).
4. **Key hooks**, in this order; the first that claims the code stops processing (each hook sees both press and
   release):
   1. ANSI mode (main): claims 0x7E12 (enter ANSI mode on press). For any other code, on press, while ANSI mode is
      on, if the code is an exit key it leaves ANSI mode and does **not** claim the code (section 9).
   2. USB output / no-op (`pfu_usb.c`): claims 0x7E11 (main) and 0x40000000 (recovery) (section 8).
   3. Bluetooth (hybrid.md): claims 0x7E02-0x7E10.
5. Classes, in this order (first match wins):
   1. HID usage 0x01-0xBF, or modifier 0xE0-0xE7: send it (section 7).
   2. Momentary layer: press adds a held reference, release removes one.
   3. Toggle layer: on press flip the layer in latched; release does nothing.
   4. Move / default layer (layer number < 16): on press as in 5.1; release does nothing.
   5. Modified key: section 7.4.
   6. Reset 0x7C00: on press reset the MCU at once (no report, no release). Release: nothing.
   7. Consumer class: send the consumer usage (section 7.5).
   8. Anything else: nothing (6.4).

### 6.2 Key-sent notification (main)

Every usage that reaches the report state (keyboard usages and modifiers as 16-bit values, consumer usages as
0x8000 | usage, on release too) is announced, with press/release, to bada-tide's key observer
(docs/tide.md). Keys sent by ANSI mode's translation are announced too. Modified keys (7.4) are **not**
announced. For keys added to a batch (7.2) the announcement happens when the key is added, before the batch's
report is produced.

### 6.3 Batching rule (main and recovery)

An ordinary key (HID usage below 0xE0) arriving as part of a scan batch is added to the keyboard state without
producing a state change on its own; the accumulated change is produced ("flushed") when:

- the next batch starts (its first edge), or
- any edge in the batch is something other than an ordinary key (a modifier, a layer key, a custom code, a
  consumer key, a modified key ... ): the flush happens **before** that edge is acted on, or
- the same usage is added or removed a second time within the batch (flush first, then apply), or
- the matrix queue is drained (end of the key task's processing round).

A flush produces one keyboard-state change only if something changed. Effect: keys pressed in the same scan pass
reach the host in one report; a modifier in the same pass is reported after the ordinary keys of lower rows/columns
and before those of higher ones (vectors K4, K21).

Edges that do not come from a batch (none in ikarosu; the ANSI translation's own sends) take the immediate path.

### 6.4 Stored codes with no handler

Every code not covered by a class in 6.1 step 5 does nothing when pressed or released: no state change, no
announcement (6.2), no layer change, no EEPROM write. This covers hold-tap and one-shot codes, the macro numbers
0xC0-0xDF, 0xE8-0xFF (Vial's mouse keys), the MIDI and 0x7Axx ranges, RGB keys 0x7820-0x782B, the custom codes
without a handler (section 8) and every value that no class matches. The batch rule still applies (6.3): codes
0xE0 and above flush a pending batch, 0xC0-0xDF do not.

These codes are reachable only by Vial writes (most need a fresh presence chord, vial.md 6.3). Equivalence tests
expect nothing for them.

Deliberate difference from the reference: the reference sent the low 16 bits of such a code as if it were a key.
Bit 15 set gave a consumer usage; 0xE0-0xE7 a modifier; anything else the low 8 bits as a keyboard usage, 0x00
included (it set bit 0 of the bitmap and took a reference on an empty slot), and 0xE8-0xFF took a slot without a
bitmap bit. So layer-tap LT1(A) and mod-tap LSFT_T(A) typed A, OSL(1) sent usage 0x01, M0 sent 0xC0, and 0x7E13
sent 0x13 (P). RGB keys did nothing visible but scheduled a full keymap save (an EEPROM slot rewrite) on every
press.

## 7. Keyboard state and report production

### 7.1 State

RAM, reset at start:

- **real modifiers**: 8 bits, each with a reference count (saturating at 255). Physical modifier keys and the
  modifier primitive (used by ANSI mode) change these.
- **weak modifiers**: 8 bits with reference counts. Only modified keys (7.4) change these.
- **modifier byte** = real ∪ weak.
- **slots**: six usages in press order (slot 1 oldest), each with a reference count; empty slots are 0 and are
  always after the used ones.
- **bitmap**: one bit per usage 0x00-0xDF (bits for 0xE0-0xE7 exist in the report format but are filled from the
  modifier byte at send time, usb.md 7.1).

A **state change** is a snapshot (modifier byte, slots, bitmap) handed to the report pipeline (usb.md 8). When
output is Bluetooth the pipeline gives the modifier byte and the six slots to the radio (hybrid.md); the bitmap is
not used there.

### 7.2 Key press (usage U, 0x01-0xBF)

1. Set U's bit in the bitmap.
2. If U is already in a slot: add a reference to that slot; the state changed only if the bitmap bit changed.
3. Else: if all six slots are used, drop slot 1 (the oldest) and shift the rest down; put U in the first free slot
   with one reference. The state changed.

So a 7th held key evicts the oldest of the six boot-report slots (usb.md relies on this). An evicted key stays in the bitmap while held and is not put back into a slot when another key is released
(vector K2). This matches stock A2.49's newest-wins behaviour.

### 7.3 Key release

1. If U is in a slot with more than one reference: remove one reference; nothing changed (vector K18: two keys
   mapped to the same usage; only the second release produces a change).
2. If U is in a slot with one reference: remove it, close the gap (press order kept), clear U's bitmap bit. Changed.
3. If U is in no slot (it was evicted): clear its bitmap bit; changed if the bit was set.

Modifier key press/release: add/remove a reference on that real-modifier bit; changed if the modifier byte
changed. A modifier is never batched: any pending batch is flushed first, then the modifier's own change is
produced.

### 7.4 Modified keys ("LSFT(kc)": class 01, mask MM, usage KK)

Main (ikarosu, because macOS reads an NKRO report's key bit before its modifier bit):

- Press: flush any batch; add a weak reference to each modifier in MM; if the modifier byte changed, produce a
  change; then, if KK is a usage 0x01-0xBF, press KK as in 7.2 and produce a change if it changed.
- Release: flush; if KK is a usage 0x01-0xBF, release KK as in 7.3 and produce a change if it changed; then
  remove the weak references; produce a change if the modifier byte changed.
- KK equal to 0xE0-0xE7 (for example LSFT(LCtrl)) adds that modifier's bit to MM. Any other KK (0x00,
  0xC0-0xDF, 0xE8-0xFF) is ignored, and the key acts as its modifiers alone. Deliberate difference from the
  reference: the reference put such a KK into a slot as if it were a key (a modifier usage in a boot-report slot,
  outside the bitmap and the modifier byte).

So `LSFT(6)` gives two reports on press (`02 00 00…`, then `02 00 23…`) and two on release (vector K10).

Recovery: same state changes, but modifier and key go out in **one** change (press and release each produce at
most one change). The recovery keymap has no modified keys.

Weak and real modifiers combine: holding `LSFT(6)` and then pressing A sends A with Shift (vector K12); this is
the documented limitation in docs/ansi-mode.md.

### 7.5 Consumer usages

Press of consumer class `2000UUUU`: flush; hand usage UUUU to the pipeline. Release: flush; hand usage 0.
There is no consumer state beyond "the last usage sent": releasing any consumer key sends 0 even if another
consumer key is still held. Which usages can reach a USB host is decided by the stock descriptor (usb.md 7.2:
e.g. Mute, Vol±, Eject, Play/Pause, Previous, Next, Brightness±, Home, Mail, Calculator, Media Select, Browser,
Bookmarks; others such as WWW Search, Back, Forward, Fast Forward, Rewind are dropped on USB) and by the radio's
table on Bluetooth (hybrid.md).

### 7.6 When nothing is produced

No change is produced for: a release whose code was 0; an edge consumed by an observer or hook; a layer, reset or
custom-key edge (beyond the batch flush it causes); a press or release that leaves the state unchanged.

## 8. Custom keycodes (0x7E00-0x7E12)

Numbers are VIA "user" keycodes, in the order of the Vial definition's `customKeycodes` list (vial.md); the same
value is stored. Handled on press; the release is claimed and does nothing.

| Code | Vial name | Action (main) |
|---|---|---|
| 0x7E00 | System 1 | no handler (6.4) |
| 0x7E01 | System 2 | no handler (6.4) |
| 0x7E02-0x7E05 | BT Select 1-4 | select Bluetooth profile 1-4 (hybrid.md) |
| 0x7E06-0x7E09 | BT Pair 1-4 | pair profile 1-4 (hybrid.md) |
| 0x7E0A | BT Battery | show battery level on the orange LED (indicators.md, hybrid.md) |
| 0x7E0B | BT Power | Hybrid power off (hybrid.md) |
| 0x7E0C | BT Sleep | request sleep (hybrid.md) |
| 0x7E0D | BT Pair Last | pair the last profile (stock Fn+Q) |
| 0x7E0E | BT Profile | flash the active profile number on the blue LED |
| 0x7E0F | BT Next | next profile |
| 0x7E10 | BT / USB | toggle output (hybrid.md 4) |
| 0x7E11 | Output USB | ikarosu: if output is Bluetooth, set the output choice to USB (hybrid.md 4), on either power source; otherwise nothing |
| 0x7E12 | ANSI mode | ikarosu: turn ANSI mode on (section 9) |
| 0x7E13-0x7F3F | (none) | no handler (6.4) |

Recovery: 0x40000000 (Fn+Q) is claimed and does nothing; the Bluetooth and ikarosu codes are not in its keymap
(the Bluetooth hook would still act on 0x7E02-0x7E10 if they were).

## 9. ANSI mode (main)

Implemented by our module `recovery/keyboard/modules/pfu/ikarosu_ansi.c` (docs/ansi-mode.md); the core must
provide what it uses. Behaviour:

- **On**: layer 3 is in the active set. Entering: key 0x7E12 pressed adds one held reference to layer 3 (like a
  momentary key that stays down). Leaving: removes one held reference.
- **Exit keys** (checked on press, against the code resolved by the keymap, before the key acts; the key then acts
  normally): Esc 0x29, 0x35 (半角/全角), 0x88 (カタカナ), 0x8A (変換), 0x8B (無変換), 0x90 (かな), 0x91 (英数),
  RShift 0xE5, and momentary layer 1 (either Fn). Example: Esc leaves the mode and sends Esc (vector K10).
- **Shifted translation**: LShift's physical state is tracked by key index 42 (independent of what it is mapped
  to). While the mode is on and LShift is held, a press of one of these key indices is consumed and sends:

  | Index | Key | Sends | Shift during the key |
  |---|---|---|---|
  | 2 | 2 | 0x34 | kept |
  | 6 | 6 | 0x24 | kept |
  | 7 | 7 | 0x34 | lifted |
  | 8 | 8 | 0x26 | kept |
  | 9 | 9 | 0x27 | kept |
  | 10 | 0 | nothing | (unchanged) |
  | 11 | - | 0x2E | lifted |
  | 12 | ^ | 0x35 | kept |
  | 13 | ¥ | 0x31 | kept |
  | 26 | @ | 0x35 | lifted |
  | 27 | [ | 0x2F | kept |
  | 39 | ; | 0x2E | kept |
  | 40 | : | 0x25 | kept |
  | 41 | ] | 0x30 | kept |
  | 53 | ろ | 0x2D | kept |

  "Lifted": before the key, one real reference on LShift is removed (a change is produced: Shift released); the
  key is pressed (immediate path, one change). On release: the key is released; then, if LShift is still
  physically held, one real reference on LShift is added back (a change). "Kept": press/release the key only.
  The matching release is consumed only if the press was translated (a key pressed before LShift releases
  normally). Translation is decided at press; leaving the mode while a translated key is held still releases it
  through the translation.
- Every edge at a position outside the translation table re-evaluates whether bada-tide must refuse (ANSI mode on
  or Bluetooth output; docs/tide.md), so a layer-3 change made some other way (a Vial-set TG/MO key) is noticed;
  entering and leaving the mode re-evaluate it too.
- The orange LED blinks while the mode is on (indicators.md).
- Entering while the mode is already on (layer 3 already in the active set) does nothing, so one exit key always
  leaves the mode. With the default keymap this never arises: the Fn press (an exit key) always comes first.
  Deliberate difference from the reference: the reference added a second held reference (possible only with
  0x7E12 put on layer 0 through Vial), and one exit then left layer 3 on.

## 10. Services the core must offer ikarosu's modules

Our modules (`recovery/keyboard/modules/pfu/*`) call the core for: the key index of a (row, col); the active layer
set; adding/removing a held reference on a layer; sending a keyboard usage press/release through the immediate
path (flushes any batch, produces a change, announces it as in 6.2); changing real modifiers by mask (flushes,
produces a change if the byte changed, not announced); the current modifier byte of the keyboard state (bada-tide);
registration as an edge observer (3.2) and as a key hook (6.1 step 4). The hook order is fixed:
presence, ANSI, USB-output/no-op, then the indicator module (host LED state only, no key hook), then Bluetooth.

## 11. Default keymaps

### 11.1 Main build (4 layers; `recovery/keymap/main-keymap.json`)

Values are VIA keycodes as Vial shows them (vial.md 3 converts to the stored form; for these values the stored
form is the same number except: `5221` → `10000001`, `5222` → `10000002`, `00A8`/`00A9`/`00AA`/`00AE`/`00B0` →
`200000E2`/`200000E9`/`200000EA`/`200000CD`/`200000B8`, `0223`/`021F`/`0233` → `01000223`/`0100021F`/`01000233`,
and `·` (transparent) → `00000000`). The stored image of all four layers (69 × 4 × 32-bit little-endian, layer 0
first, 1104 bytes) has SHA-256 `2198d56fef838b774ba4b42370f403ebc37679ad96dcf4d6abaeb9c3d9d4ab1b` (dumped from
the reference image).

Row, col: the matrix position (ec-scan.md); Vial and VIA address keys by it.

| # | row,col | keycap | L0 | L1 (Fn) | L2 (Fn+Ctrl) | L3 (ANSI) |
|---|---|---|---|---|---|---|
| 0 | 4,0 | Esc | `0029` Esc | `0066` Power | · | · |
| 1 | 4,3 | 1 | `001E` 1 | `003A` F1 | `7E02` BT Select 1 | · |
| 2 | 4,2 | 2 | `001F` 2 | `003B` F2 | `7E03` BT Select 2 | · |
| 3 | 4,4 | 3 | `0020` 3 | `003C` F3 | `7E04` BT Select 3 | · |
| 4 | 4,5 | 4 | `0021` 4 | `003D` F4 | `7E05` BT Select 4 | · |
| 5 | 4,6 | 5 | `0022` 5 | `003E` F5 | · | · |
| 6 | 4,7 | 6 | `0023` 6 | `003F` F6 | · | · |
| 7 | 4,11 | 7 | `0024` 7 | `0040` F7 | · | · |
| 8 | 4,8 | 8 | `0025` 8 | `0041` F8 | · | · |
| 9 | 4,9 | 9 | `0026` 9 | `0042` F9 | · | · |
| 10 | 4,10 | 0 | `0027` 0 | `0043` F10 | `7E11` Output USB | · |
| 11 | 4,12 | - | `002D` - | `0044` F11 | · | · |
| 12 | 4,14 | ^ | `002E` | `0045` F12 | · | `0223` LSFT(6) |
| 13 | 4,13 | ¥ | `0089` Int3 | `0049` Insert | · | `0031` \ |
| 14 | 2,13 | BS | `002A` Backspace | `004C` Delete | · | · |
| 15 | 2,0 | Tab | `002B` Tab | `0039` Caps Lock | · | · |
| 16 | 2,3 | Q | `0014` | `7E0D` BT Pair Last | · | · |
| 17 | 2,2 | W | `001A` | · | · | · |
| 18 | 2,4 | E | `0008` | · | · | · |
| 19 | 2,5 | R | `0015` | · | · | · |
| 20 | 2,6 | T | `0017` | · | · | · |
| 21 | 2,7 | Y | `001C` | · | · | · |
| 22 | 2,11 | U | `0018` | · | · | · |
| 23 | 2,8 | I | `000C` | `0046` PrtSc | · | · |
| 24 | 2,9 | O | `0012` | `0047` ScrLk | · | · |
| 25 | 2,10 | P | `0013` | `00AE` Play/Pause | · | · |
| 26 | 2,12 | @ | `002F` | `0052` Up | · | `021F` LSFT(2) |
| 27 | 2,14 | [ | `0030` | · | · | `002F` [ |
| 28 | 0,13 | Enter | `0028` | `0058` KP Enter | · | · |
| 29 | 0,0 | Ctrl | `00E0` LCtrl | `5222` MO(2) | · | · |
| 30 | 0,3 | A | `0004` | `00AA` Vol- | · | · |
| 31 | 0,2 | S | `0016` | `00A9` Vol+ | · | · |
| 32 | 0,4 | D | `0007` | `00A8` Mute | · | · |
| 33 | 0,5 | F | `0009` | `00B0` Eject | · | · |
| 34 | 0,6 | G | `000A` | · | · | · |
| 35 | 0,7 | H | `000B` | `0055` KP* | · | · |
| 36 | 0,11 | J | `000D` | `0054` KP/ | · | · |
| 37 | 0,8 | K | `000E` | `004A` Home | · | · |
| 38 | 0,9 | L | `000F` | `004B` PgUp | · | · |
| 39 | 0,10 | ; | `0033` | `0050` Left | · | · |
| 40 | 0,12 | : | `0034` | `004F` Right | · | `0233` LSFT(;) |
| 41 | 0,14 | ] | `0032` | · | · | `0030` ] |
| 42 | 3,0 | LShift | `00E1` | · | · | · |
| 43 | 3,3 | Z | `001D` | · | · | · |
| 44 | 3,2 | X | `001B` | · | · | · |
| 45 | 3,4 | C | `0006` | · | · | · |
| 46 | 3,5 | V | `0019` | · | · | · |
| 47 | 3,6 | B | `0005` | · | · | · |
| 48 | 3,7 | N | `0011` | `0057` KP+ | · | · |
| 49 | 3,11 | M | `0010` | `0056` KP- | · | · |
| 50 | 3,8 | , | `0036` | `004D` End | · | · |
| 51 | 3,9 | . | `0037` | `004E` PgDn | · | · |
| 52 | 3,10 | / | `0038` | `0051` Down | · | · |
| 53 | 3,12 | ろ | `0087` Int1 | · | · | `0031` \ |
| 54 | 3,14 | Up | `0052` | `00E5` RShift | · | · |
| 55 | 3,13 | RShift | `00E5` | `7E12` ANSI mode | · | · |
| 56 | 4,1 | Fn (left) | `5221` MO(1) | `5221` MO(1) | · | · |
| 57 | 1,1 | 半角/全角 | `0035` | · | · | · |
| 58 | 1,3 | Opt (left) | `00E2` LAlt | · | · | · |
| 59 | 0,1 | Cmd (left) | `00E3` LGUI | · | · | · |
| 60 | 3,1 | 英数 | `0091` Lang2 | · | · | · |
| 61 | 1,6 | Space | `002C` | · | · | · |
| 62 | 1,11 | かな | `0090` Lang1 | · | · | · |
| 63 | 1,8 | カナ | `0088` Int2 | · | · | · |
| 64 | 1,9 | Opt (right) | `00E6` RAlt | · | · | · |
| 65 | 1,10 | Fn (right) | `5221` MO(1) | `5221` MO(1) | · | · |
| 66 | 1,12 | ← | `0050` | `004C` Delete | · | · |
| 67 | 1,14 | ↓ | `0051` | `00E7` RGUI | · | · |
| 68 | 1,13 | → | `004F` | `00E4` RCtrl | · | · |

Layer 2 is reached by Fn (layer 1) then Ctrl (MO(2) on layer 1); releasing Fn first leaves layer 2 held until
Ctrl is released (separate references). Layer 3 is reached only by ANSI mode.

The keymap the user actually has is the EEPROM copy (vial.md); these defaults are used when no valid EEPROM copy
exists and on Vial's EEPROM reset.

### 11.2 Recovery build (2 layers, fixed)

Same as main layers 0 and 1, except: index 63 is `00E7` (RGUI) on layer 0; on layer 1, index 16 (Q) is
`40000000` (does nothing), index 25 (P) is `0048` Pause, index 29 (Ctrl) is transparent, index 55 (RShift) is
transparent. No layers 2 and 3.

## 12. Timing, priorities, edge cases

- All key processing runs in the key task (tasks.md), one edge at a time, to completion; no timers (no hold-tap,
  no one-shot). Latency from a scan pass to the state change is the key task's wake-up plus processing, well
  under 1 ms; the pipeline (usb.md 8) then sends at one report per host poll.
- The keymap is read without locking while Vial may write it from the USB task; a key resolves to either the old
  or the new 32-bit value (aligned word writes). Keys held across a keymap write release with their press-time code.
- Reset key (0x7C00) and Vial's reset command reset immediately; held keys are not released first (the host sees
  the device disappear).
- Layer numbers ≥ 16 in move/default codes are ignored; ≥ 16 in momentary/toggle codes cannot be stored (Vial
  masks to 0-15).
- Reference counts saturate at 255; after 255 presses without release of the same layer/modifier/slot the state
  can stick until reset (not reachable with 69 keys).
- A matrix row message for row ≥ 5 is ignored.

## 13. Test vectors (from running the reference code on the host)

Notation: `#n` = key index; one line per produced state change, shown as the boot form `mods 00 s1..s6` and the
NKRO bitmap's set usages (modifiers included as E0-E7). "Consumer U" = consumer usage handed to the pipeline.
Wire forms (usb.md 7.1): `A` alone in NKRO = `02 00 10 00 … 00` (31 bytes, byte 2 = 0x10); LShift+A =
`02 00 10 00 … 00 02`.

- **K1** press #30, release #30 (separate scans): `00 00 04 00 00 00 00 00` {04}; `00 00 00 …` {}.
- **K2** press #30,#31,#32,#33,#34,#43,#44 in separate scans: slots fill `04`, `04 16`, … `04 16 07 09 0A 1D`; the
  7th gives `00 00 16 07 09 0A 1D 1B` {04,07,09,0A,16,1B,1D}. Release #30 (evicted): `00 00 16 07 09 0A 1D 1B`
  {07,09,0A,16,1B,1D}. Release #44: `… 16 07 09 0A 1D 00`. Then #31,#32,#33,#34,#43 one by one: slots close up
  in order to empty.
- **K3** #30,#31,#32 in one scan: one change `00 00 16 04 07 00 00 00` (S is column 2, A column 3, D column 4).
  Released in one scan: one change, all empty.
- **K4** #42 (LShift, row 3) and #30 (A, row 0) in one scan: `00 00 04 …` {04}, then `02 00 04 …` {04,E1}. Released
  in one scan: `02 00 00 …` {E1}, then empty.
- **K5** Fn #56, Esc #0, release Fn, release Esc: `00 00 66 …` {66}, then on Esc release `00 00 00 …` (Power is
  released although Fn is up).
- **K6** Fn+A, Fn+D: Consumer 0x0EA, Consumer 0, Consumer 0x0E2, Consumer 0.
- **K7** press #56, press #65, release #56, press #0, release #65, release #0: Esc gives 0x66 (layer 1 still held by
  #65), active set returns to {0} only at #65's release.
- **K8** Fn, Ctrl (#29), 1: Bluetooth action 0x7E02; 0: USB-output action; no state changes; active sets {0,1},
  {0,1,2}, {0,1}, {0}.
- **K9** Fn+Q: Bluetooth action 0x7E0D.
- **K10** (main) Fn+RShift: active set {0,3} after Fn release. `^` (#12, LSFT(6)): `02 00 00…` {E1}, `02 00 23…`
  {23,E1}; release: `02 00 00…` {E1}, `00 00 00…`. `@` (#26, LSFT(2)): same with 1F. LShift down: `02 00 00…`.
  #2: `02 00 34…`; release `02 00 00…`. #7: `00 00 00…` {}, `00 00 34…` {34}; release `00 00 00…`, then
  `02 00 00…` {E1}. #10 (0): nothing. LShift up: `00 00 00…`. Esc: active set {0}, then `00 00 29…`.
- **K11** ANSI on, LShift, #7 down, A down, #7 up, A up: `02…`; `00…`; `00 00 34`; `00 00 34 04` {04,34};
  `00 00 04` {04}; `02 00 04` {04,E1}; `02 00 00` {E1}; LShift up `00…`. (A typed without Shift: documented limit.)
- **K12** ANSI on, `^` down, A down, `^` up, A up: `02 00 00`, `02 00 23`, `02 00 23 04` {04,23,E1},
  `02 00 04` {04,E1}, `00 00 04` {04}, `00…`.
- **K13** (6.4, 7.4) key G set from Vial, then pressed and released. Nothing at all (no state change, no
  consumer usage) for: `4104` (stored `84000104`), `2204` (`88000204`), `3204` (`88002004`), `5281` (`02020001`),
  `52A2` (`02010200`), `7E00`, `7E01`, `7E13`, `7700` (stored `000000C0`), `00CD` (stored `000000F0`), `7820`,
  `7100`, and `00A5` (stored 0, so G is transparent on layer 0 and gives no key). `7C00`: reset. `00A8`:
  Consumer 0x0E2, then 0. `00BD`: Consumer 0x06F, then 0. `00B4`: Consumer 0x221, then 0 (dropped by USB).
  `0204`: `02 00 00` {E1}, `02 00 04` {04,E1} on press, the reverse on release. `1204` (stored `01002004`):
  `20 00 00` {E5}, `20 00 04`. `0A04` (stored `01000A04`): modifier byte 0A. `02E0` (stored `010002E0`): one
  change, modifier byte 03, no slot used. The reference differed for every "nothing" code and for `02E0`
  (section 6.4, 7.4).
- **K14** TG(1) on G: tap G: {0,1}; Esc sends 0x66; tap G: {0}; Esc sends 0x29.
- **K15** TO(2) on G, TO(0) on layer 2's `1`: tap G: active {2}; A: nothing (transparent on 2, nothing below);
  `1`: active {0}; A: 0x04.
- **K16** DF(2) on G: tap G: active {2}; A: nothing; Fn: nothing; Esc: nothing.
- **K17** layer 1 entry for A set to KC_NO (stored `40000000`): Fn+A sends nothing. Set to KC_TRNS (stored 0): Fn+A sends 0x04.
- **K18** G set to 0x04: A down `00 00 04`; G down: no change; A up: no change; G up: `00 00 00`.
- **K19** A down, Fn down, A up: A released (`00 00 00`), active {0,1} until Fn up.
- **K20** G set to 0x04, A and G in one scan: one change `00 00 04` (second add flushes nothing new); released in
  one scan: one change.
- **K21** LCtrl (#29, row 0 col 0), LShift (#42, row 3), A (#30, row 0 col 3) in one scan: `01 00 00` {E0};
  `01 00 04` {04,E0}; `03 00 04` {04,E0,E1}. Released in one scan: `02 00 04` {04,E1}; `02 00 00` {E1}; `00…`.
- **K22** eight keys of row 0 (#30-#37) in one scan: one change `00 00 07 09 0A 0B 0E 0D` with all eight in the
  bitmap {04,07,09,0A,0B,0D,0E,16} (S and A, columns 2 and 3, were evicted by the 7th and 8th).

## 14. What is ikarosu-specific (versus dmk)

- Six slots kept in press order with eviction of the oldest, plus the full bitmap (stock A2.49 behaviour, NKRO).
- Modified keys send the modifier in a change of its own first (main).
- Keycodes 0x7E11 (Output USB) and 0x7E12 (ANSI mode), the recovery no-op 0x40000000, ANSI mode, the presence
  observer, the tide key-sent observer.
- Removed: everything listed as compiled out in section 2.

## 15. Open questions

1. **Hold-tap** (layer-tap, mod-tap): Vial can store them, but they do nothing (6.4). Implement them later as a
   feature of their own, or hide them from Vial (vial.md open question 1)?
2. **DF and TO** make the keyboard partly unusable until reset with the main keymap (5.2, K15/K16) and are not
   persisted. This matches QMK's meaning of a default layer. Keep, or make DF also keep layer 0 below?
3. Settled (2026-12-01): KC_NO has its own stored value, `40000000` (section 4), from the first build.
4. **Consumer release semantics**: releasing any consumer key releases whatever consumer usage is down. Stock
   behaviour unknown; keep unless measured otherwise.
5. Whether the batch rule (6.3) should also cover modifiers (one report for Shift+A pressed in the same scan). The
   reference reports them separately; macOS ordering issues (7.4) suggest keeping it.
6. The Vial definition still offers "System 1/2" (0x7E00/0x7E01), which do nothing. Drop them from vial.json or
   give them a meaning?
