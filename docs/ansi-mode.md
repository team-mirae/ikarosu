# ANSI compatibility mode (main build)

For a host set to the **US (ANSI) layout**, such as a borrowed PC, a game or a remote desktop: every key types what
its JIS keycap says. The main firmware has it; the recovery image doesn't.

Not needed on a Mac: macOS keeps a keyboard type per keyboard. It treats the HHKB as JIS (from its USB country
code) and types the keycaps under every input source, ABC included, so ANSI mode's US codes come out as JIS there.
Tested on Windows with the Korean 2-set layout, whose symbols are US ANSI, on the dmk-based main build of
2026-11-28 ([hardware-log.md](hardware-log.md)); `firmware/` ports the same behaviour.

- **Enter:** Fn+RShift (`0x7E12`, "ANSI mode" in Vial). It turns on layer 3. Pressing it again while the mode is on
  does nothing.
- **Leave:** Esc, either Fn, 半角/全角, 英数 (or 無変換), かな (or 変換), カタカナ/ひらがな or RShift. Layer 3 turns
  off and the key then does what it does without the mode; Esc still sends Esc. Ctrl doesn't leave the mode,
  because Ctrl+key is in daily use on Windows and Linux. LShift doesn't leave it either.
- **While on:** the orange LED blinks (1 s on, 1 s off), and bada-tide is refused: an active lease ends at once
  and `hello` answers 4 (blocked) until the mode ends ([tide.md](tide.md)). The language keys keep working.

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

- **Unshifted:** layer 3 of the default keymap (`recovery/keymap/main-keymap.json`, compiled into
  `firmware/keys/keymap_default.h` by `firmware/keys/gen_default_keymap.py`) holds the left half of the table as
  US keycodes. Symbols that need Shift on US are Shift+key keycodes (`LSFT(kc)`, shown as `^ @ :` in Vial). Every
  other key is transparent. Layer 3 can be edited in Vial.
- **Shifted:** LShift stays a real Shift, so Shift+letters, Shift+arrows and Ctrl/Alt/Cmd+Shift work as usual. The
  15 keys in the right half are translated in firmware, by physical position, while LShift is held
  ([`firmware/keys/ansi.c`](../firmware/keys/ansi.c)). "Shift lifted" hides Shift from the host while the key is
  held (`keys_lift_mods` in `firmware/keys/keys.c`); the Shift held is not counted down, so it can't drift. This
  half can't be edited in Vial. A fifth layer for it
  doesn't fit: the keymap is stored as four layers of 32-bit keycodes in two EEPROM slots of 1264 B each
  (`firmware/keys/keymap_store.h`), which must end before the factory sensor data at `0x08081000`.
- **LED:** the orange LED's ANSI blink sits below Hybrid's own patterns (battery, pairing) and the presence
  conflict blink, and above the configured LED mode (`firmware/keys/indicators.c`).
- **Shift+key keycodes** (`LSFT(kc)`, such as layer 3's `^ @ :`) send the Shift in a report of its own before the
  key, and release the key first (`modified_key` in `firmware/keys/keys.c`). macOS reads an NKRO report in usage
  order, so a Shift sent in the same report as the key would arrive after it. This applies to any `LSFT(kc)` set in
  Vial, in any mode.
- **Exit keys** are recognised by the keycode the keymap resolves, so they follow remaps on layer 0.

## Limits

- A key that sends Shift itself (`^ @ :` alone, or any `LSFT(kc)` key) ends when the next key is pressed, so a
  roll types both as labelled (1.1.2 on). Up to 1.1.1 the next key was shifted too: `@` then `a` rolled typed
  `@A`, which made a quickly typed password fail. Held alone it repeats as usual; a modifier key doesn't end it.
- The same for the keys translated with LShift (1.1.3 on): the next key press ends them the way their release
  would (the key goes up, then Shift is back if LShift is held), and their own release then does nothing. So with
  LShift held, `'` then `a` rolled types `'A`; up to 1.1.2 it typed `'a`, because the "Shift lifted" key (7, - or @
  with LShift) kept Shift off until its release. While a "Shift lifted" key is held the host sees no Shift, even
  if LShift is released and pressed again; at its end the host gets exactly the LShift that is physically held.
  Up to 1.1.2, LShift released and pressed again while `'` was held left the host with Shift held after
  everything was up.

## The dmk-based builds

The dmk-based main build (no longer official) had the same mode (`recovery/keyboard/modules/pfu/ikarosu_ansi.c`,
LED through `patches/0009`, Shift first through `patches/0010`). There, a key set in Vial with Shift was stored with
both Shifts and shown as `RSFT(kc)` afterwards; `firmware/` stores it as Left Shift. The recovery image, dmk-based
or not, has no ANSI mode.
