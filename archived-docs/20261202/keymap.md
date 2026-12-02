> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Default keymaps

## Main build

Four Vial layers, from `recovery/keymap/main-keymap.json` (generated into `keymap_generated.h` by `gen_keymap.py`;
Vial's definition by `gen_vial_json.py`). Editing in Vial changes the stored copy; `ikarosu reset-keymap` loads
these defaults again.

| Layer | What | Reached by |
|---|---|---|
| 0 | the recovery standard layer below (Mac bottom row) | always on |
| 1 | stock Mac Fn layer below, plus Fn+Q = pair, Fn+Ctrl = layer 2, Fn+RShift = ANSI mode | either Fn |
| 2 | Bluetooth: 1-4 select profiles 1-4, 0 = USB | Fn+Ctrl |
| 3 | ANSI compatibility mode ([ansi-mode.md](ansi-mode.md)) | Fn+RShift; Esc, Fn, RShift or a language key leaves |

dmk keeps four layers in EEPROM on the HHKB; there is no room for a fifth.

# Recovery image default keymap

Positions follow the keyboard's own numbering (openhhkb `factory-keymap.json`): 69 = Esc (top-left), numbers fall
left to right, row by row, down to 1 = Right arrow. Values are keymap bytes: HID keyboard usages, plus `0x01`
assignable Fn, `0x02` fixed Fn, and `0xE8`–`0xED`/`0x66` internal media/system codes (openhhkb
`analysis/firmware/hybrid-keycodes.md`).

The keymap is fixed in flash. The recovery image ignores the DIP switches (it always behaves as Mac mode) and
never writes the stored keymap profiles.

## Standard layer

Stock (factory) for rows 1–4. The bottom row is replaced:

| Pos | 13 | 12 | 11 | 10 | 9 | 8 | 7 | 6 | 5 | 4 | 3 | 2 | 1 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Key | Fn | 半角/全角 | LOpt | LCmd | 英数 | Space | かな | RCmd | ROpt | Fn | ← | ↓ | → |
| Value | `02` | `35` | `E2` | `E3` | `91` | `2C` | `90` | `E7` | `E6` | `01` | `50` | `51` | `4F` |
| Factory | `02` | `35` | `E3` | `E2` | `8B` 無変換 | `2C` | `8A` 変換 | `88` かな | `E6` | `01` | `50` | `51` | `4F` |

`91` = LANG2 (英数), `90` = LANG1 (かな). The left-hand order becomes Opt, Cmd (Mac order). The Factory row is the
stored profile; in factory Mac mode the Kana key (`88`) sends right Cmd, so the right-hand RCmd/ROpt pair matches
stock Mac mode.

## Fn layer: stock Mac mode

Mac-mode Fn functions, as measured on this keyboard (keyboard-troubleshooting `hhkb/key-legends/hhkb-jis.md`):

| Key | Fn | | Key | Fn |
|---|---|---|---|---|
| Esc | Power | | A S D F | Vol− Vol+ Mute Eject |
| 1 … 0, -, ^ | F1 … F12 | | H J | KP* KP/ |
| ー | Insert | | K L | Home PgUp |
| BS | Delete | | ; : | ← → |
| Tab | Caps Lock | | N M | KP+ KP− |
| Q | BT connect (fixed, emits nothing over USB) | | , . / | End PgDn ↓ |
| I O P | PrtSc ScrLk Pause | | Up | RShift |
| @ | ↑ | | ← ↓ → | Delete RCmd RCtrl |
| Enter | KP Enter | | | |

Every other key passes through to its standard-layer value, including the new bottom row (so Fn+LOpt is still
LOpt).

**Resolved 2026-11-26** (from openhhkb's real-keyboard passthrough capture, profile 1 = Mac): the standard layer above equals the keyboard byte for byte. In the stock Fn layer, `0x00` falls through to the standard layer (LCtrl, RShift); Fn+Q (`0x00`) is Bluetooth connect, a no-op in the recovery image. The keyboard's Fn layer has four user edits (Fn+かな/英数/半角/I) that the spec replaces with stock Mac values.

Original note: openhhkb's `factory-keymap.json` is profile 0. Its Fn layer has A–F and Esc as passthrough, not
media/Power, so it is not the Mac profile. The authoritative bytes come from a read-only `GetKeymap` of the Mac
profile (`87 00 02 <mode> 01`, mode from `GetKeyboardMode`) on the real keyboard. Until then the table above, which
was measured, is the spec. Expected bytes: Esc `66`, A–F `E8 E9 EA EB`. Fn+LCtrl and Fn+RShift are `00` in
profile 0 but passthrough in the measurement.
