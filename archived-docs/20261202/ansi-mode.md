> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# ANSI compatibility mode (main build)

For a host set to the **US (ANSI) layout**, such as a borrowed PC, a game or a remote desktop: every key types
what its JIS keycap says.

Not needed on a Mac: macOS keeps a keyboard type per keyboard. It treats the HHKB as JIS (from its USB country
code) and types the keycaps under every input source, ABC included, so ANSI mode's US codes come out as JIS
there. Tested on Windows with the Korean 2-set layout, whose symbols are US ANSI ([hardware log](hardware-log.md)).

- **Enter:** Fn+RShift (`IKAROSU_K_ANSI`, `0x7E12`, "ANSI mode" in Vial). It turns on layer 3.
- **Leave:** Esc, either Fn, 半角/全角, 英数 (or 無変換), かな (or 変換), カタカナ or RShift. The keyboard returns to
  layer 0 and the key then does what it does there. For example, Esc still sends Esc. Ctrl doesn't leave the
  mode, because Ctrl+key is in daily use on Windows and Linux. LShift doesn't leave it either.
- **While on:** the orange LED blinks (1 s on, 1 s off), and bada-tide is refused: an active lease ends at once
  and `hello` answers 4 (blocked) until the mode ends ([tide.md](tide.md)). The keyboard keeps the language
  keys.

## What each key sends

Letters, digits, `, . /`, Space, Enter, arrows and modifiers are the same on both layouts and pass through.

| Key | Alone | Sent as (US) | With LShift | Sent as (US) |
|---|---|---|---|---|
| 2 | 2 | | " | Shift+' |
| 6 | 6 | | & | Shift+7 |
| 7 | 7 | | ' | ' (Shift lifted) |
| 8 | 8 | | ( | Shift+9 |
| 9 | 9 | | ) | Shift+0 |
| 0 | 0 | | nothing (no JIS label) | |
| - | - | | = | = (Shift lifted) |
| ^ | ^ | Shift+6 | ~ | Shift+` |
| ¥ | \ | \ | \| | Shift+\ |
| @ | @ | Shift+2 | ` | ` (Shift lifted) |
| [ | [ | [ | { | Shift+[ |
| ; | ; | | + | Shift+= |
| : | : | Shift+; | * | Shift+8 |
| ] | ] | ] | } | Shift+] |
| ろ | \ | \ | _ | Shift+- |

¥ sends a backslash, not ¥, because US has no ¥.

## How it works

- **Unshifted:** layer 3 of the keymap (`recovery/keymap/main-keymap.json`) holds the left half of the table as US
  keycodes. Symbols that need Shift on US are Vial's bare symbol keys (`LSFT(kc)`, shown as `^ @ :`). Every
  other key is transparent. Layer 3 can be edited in Vial.
- **Shifted:** LShift stays a real Shift, so Shift+letters, Shift+arrows and Ctrl/Alt/Cmd+Shift work as usual.
  The 15 keys in the right half are translated in firmware, by physical position, while LShift is held
  (`recovery/keyboard/modules/pfu/ikarosu_ansi.c`). This half can't be edited in Vial. A fifth layer for it
  doesn't fit: dmk keeps four layers of 32-bit keycodes in two EEPROM slots of 1264 B each, and those slots
  must end before the factory sensor data at `0x08081000` (its `_Static_assert`).
- **LED:** `patches/0009-ikarosu-led-override.patch` lets the module drive the orange LED (index 1, PA9) below
  Hybrid's own status patterns (battery, pairing) and above the configurable default.
- **Shift+key keycodes** (`LSFT(kc)`, layer 3's `^ @ :`) send the Shift in a report of its own before the key
  (`patches/0010-ikarosu-mk-mods-first.patch`). macOS reads an NKRO report in usage order, so a Shift sent in
  the same report as the key arrives after it. This applies to any `LSFT(kc)` set in Vial, in any mode.
- **Exit keys** are recognised by the key the keymap resolves, so they follow remaps on layer 0.

## Limits

- Overlapping Shift-translated keys share one Shift. Rolling from a "Shift lifted" key (7, - or @ with LShift) to a letter
  while LShift is still down can type the letter unshifted.
- Holding a key that sends Shift itself (`^ @ :` alone) while pressing another one shifts both. This is how
  any `LSFT(kc)` key behaves.
- If a key in Vial is set with Shift (`LSFT(kc)`), dmk stores it with both Shifts and shows it as `RSFT(kc)`
  afterwards (`from_via_mods` in dmk's `vial.c` tests `0x12` for Right Shift, which also matches `0x02`). It
  still types the right symbol.
