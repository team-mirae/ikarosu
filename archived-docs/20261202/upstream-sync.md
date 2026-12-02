> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Upstream dmk fixes: ported or departed

ikarosu pins `third_party/dmk` and carries its changes as `patches/`. When upstream (aroum/dmk) ships a fix, it is
first taken into team-mirae/dmk `dev` (cherry-picked with `-x`), then ported here by hand if it applies to the
pinned tree. This file records every upstream fix we looked at, so a later pin bump or port doesn't redo the
work or undo a decision.

| Upstream | team-mirae/dmk `dev` | ikarosu | What |
|---|---|---|---|
| `70b61f74` + `2acaaefe` | `da691a4e`, `e33e61df` | **Ported** (2026-11-28): `patches/0008-ikarosu-remote-wakeup.patch` + `recovery/keyboard/modules/pfu/pfu_usb.c` | Remote wakeup and sensor power while USB is suspended |
| `b209eb96` | `22dca113` | **Departed: not ported, on purpose** | JIS geometry in VIA and the generated Vial layout |
| `f0b2e49c` | not taken | n/a | GitHub issue/PR templates and triage workflow (not a fix) |
| `3d7fbcaa` | merged (`226c3fc8`) | **Ported** (2026-12-01): `patches/0014` | Flash prefetch buffer on |
| `ad14041d` | merged | **Ported**: `patches/0014` (also the JIS `populated[]` table) | Scan tables in SRAM for the RAM-resident scanner |
| `a750efb9` | merged | **Ported**: `patches/0014` | Multiplexer address computed, no table |
| `4a7b8176` | merged | **Ported**: `patches/0014` (23 entries checked against `keys.h`) | One consumer-keycode table for Vial |
| `79aa9efa` | merged | **Ported**: `patches/0014` | No FreeRTOS mutexes on the L072 |
| `75a6429c` | merged | **Ported, changed**: `patches/0014`, endpoint table 7 (not 6), queue unchanged | TinyUSB table sizes |
| `86fba293`, `1afeba47`, `e2f6cee6` | merged | **Deferred** | Scan timing (shorter discharge and settle, overlapped ADC check, idle short-circuit) |
| `8f83a596`, `e4ef9689`, `f3a5d2bd` | merged | **Departed: not ported, on purpose** | SW1 "paranoid mode" |
| `633d6f57` | merged | **Not ported** | DF/TO layer keys; replaces the HHKB system selectors |
| `8bedc953` | merged | **Not ported** | Shared layout table, legacy settings migration removed (compact storage) |
| `b686226b` | merged | **Not ported** | Key processing and indicator streamlining (touches `indicators_system.c`, which `patches/0011` changes) |
| `f82e9d8b` | merged | n/a: the pinned tree has no L072 enumeration clamp | Battery USB-task cadence |
| `802509ac` | merged | n/a: the pinned tree has no VIA id 65 | Rapid-trigger bottom dead zone over VIA |
| `ab26e014` | merged | n/a: no SOF lock in the pinned tree | SOF-lock divide out of the ISR |
| `f1ceb4de` | merged | n/a: split/SPI/RGB drivers only | Mutexes kept for driver builds |
| `b1a9da07`, `f1bdbda8`, `3d26b689` | merged | n/a: diagnostics we don't build | ADC scan-phase diagnostics |
| `da763dd7`, `866126fb`, `129a8fb1`, `83acc8ee`, `2346ac9c`, `c3569af2` | merged | n/a | WebHID flasher, USB/TinyUSB/FreeRTOS refactors, test harness changes |
| the rest of the 72 (`efed36ee..226c3fc8`) | merged | n/a | Docs, formatting, the web editor and DIA configurator, other keyboards (nizkoteno, kabarga, le_capybara), analog fixes for other boards |

## 2026-12-01: pin bumped to team-mirae/dmk `dev` (`226c3fc8`, branch `rebase-dmk-dev`)

REENGINEER.md Phase 1, steps 1-3. The submodule URL is now team-mirae/dmk (`226c3fc8` is a merge commit there).
Not on a keyboard yet; the per-commit table rows (Phase 1 step 5) are still to be written.

- **Dropped, now upstream:** `0004` (FreeRTOS heap: the L072 build has no heap), `0006` (`usb_current_mods`),
  `0008` (remote wakeup; `pfu_usb.c` keeps the flag and now also calls `keyboard_usb_resume_cb()` on resume, as
  dmk's own callback does), `0013` (`from_via_mods`). From `0011`: the heap, matrix-queue and system-selector
  hunks (the selectors are gone with `633d6f57`, so is the "system 2" layer). From `0014`: everything but the
  JIS `populated[]` table in SRAM and the endpoint table 7.
- **TinyUSB event queue:** upstream's 8. The tree has the L072 USB-task wake clamp (1 ms unmounted, 2 ms
  mounted) that `75a6429c` assumes.
- **Redone by hand:** `0001` (USB glue), `0002` (calibration hooks now in the pipelined scanner's per-key step,
  which runs while C57 discharges), `0003` (NKRO and press-order slots, with dmk's new slot ownership counts),
  `0009` (the LED override, plus a refresh on every tick: dmk now skips LED updates when its own inputs are
  unchanged), `0010` (with dmk's modifier counts), `0011`, `0014`, `0015`.
- **New:** `0016` turns SW1 paranoid mode off and compiles the SW5+SW6 erase only with compact storage, which
  ikarosu doesn't use; `0017` removes ST's LL drivers (BSD-3-Clause; images unchanged apart from the order of two
  linker veneers).
- **`b209eb96` (Vial from `via.json`) needs no patch:** dmk applies the `via.json` rule only when the keyboard
  directory is named `hhkb`. Ours is `build/keyboard`, so dmk's generic path embeds our `vial.json` (the blob is
  byte-identical to aa7f271's).
- **Scan timing is upstream's** (the base has `86fba293`, `1afeba47`, `e2f6cee6` and the pipelined scanner they
  build on); SOF lock stays off (`HHKB_SOF_LOCK` is not set in our `config.h`). Undecided (REENGINEER.md).
- **Settings record** at `0x08081500`: same layout and magic; new fields in former spare bits (Grave Escape in
  `scan_rate` bits 3-4 and `led_mode[1]`'s high nibble, the RT bottom dead zone in the old padding byte, flagged
  by `debug_flags` bit 6). Records written by aa7f271 load unchanged.
- **dmk's own tests** (`tests/run_all_tests.sh`) pass on the pinned tree. On the patched tree, three
  `test_core.c` assertions expect dmk's slot-0 reuse (`0003` keeps press order) and
  `test_sw56_clears_before_recovery_and_stops_on_write_failure` expects the SW5 path `0016` compiles out.

## Ported: remote wakeup (`70b61f74`)

The host tells the keyboard at suspend whether it armed remote wakeup. Upstream records it and, when armed,
(1) sends a remote wakeup on a keypress even with power saving on, and (2) keeps the key sensors powered while
suspended so the keypress is seen at all. Ported parts: both of those. The flag lives in our `pfu_usb.c`, not
dmk's `usb_descriptors.c`, because `patches/0001` swaps dmk's USB callbacks for ours (`IKAROSU_USB`).

Not ported, because the pinned tree doesn't need it: upstream's re-arming of TIM2 (`NVIC_EnableIRQ`, `CEN`) and
`sof_lock_reset()` after sensor power-up, and the `keyboard_usb_resume_cb()` that kicks the matrix task on
resume. The pinned `matrix.c` never stops TIM2 during power saving (it only polls with `vTaskDelay`) and has no
SOF lock. **If the pin is bumped past upstream's SOF-lock/power-down rework, drop patch 0008 and take
upstream's version whole**, with the flag still supplied by `pfu_usb.c`.

Verified on hardware (2026-11-28, docs/hardware-log.md): the recovery build woke a sleeping MacBook with one
keypress; the main build still wakes it after 1 and 30 minutes.

Effect: the recovery build (power saving on over USB, the default) can now wake a sleeping Mac with a
keypress. The main build already never power-saves on USB power (`patches/0005`, `IKAROSU_USB_WAKE`), so there
it only changes the battery-powered case with output on USB.

## Departed: JIS geometry in VIA/Vial (`b209eb96`)

**ikarosu uses Vial with its own definition and does not follow this change.** Our `recovery/keyboard/vial.json`
is generated by `recovery/keymap/gen_vial_json.py` from the real HHKB JIS shape and already has the geometry
upstream's fix adds (1.5u Tab, stepped 2-row Enter, 1.75u Ctrl, 2u Shift, 2.5u Space, gaps around Fn and the
arrows).

Upstream's fix also makes dmk's CMake derive the embedded Vial definition from the keyboard directory's
`via.json` and stop the build (`FATAL_ERROR`) when there is none. Our keyboard directory (`recovery/keyboard`)
has only `vial.json`. **When the dmk pin is bumped past `b209eb96`, the HHKB branch of
`dmk_core/CMakeLists.txt` must be patched back to embed `vial.json` directly** (a new patch in `patches/`);
don't add a `via.json` to make the error go away, and don't switch to dmk's `keyboards/hhkb/via.json`.

## 2026-12-01: upstream `dev` at `60f49591` (72 commits)

Merged whole into team-mirae/dmk `dev` as `226c3fc8` (two conflicts, both upstream's formatter next to our tide
code). ikarosu's pin (`4a83f9da`, on upstream `main`) is 168 commits behind upstream `dev`.

- **Ported (`patches/0014`):** the six savings above, measured: main 57,044 → 56,612 B. `75a6429c` sizes
  TinyUSB's endpoint table for dmk's interfaces (highest endpoint 5); ours reach 6 (Vial OUT 0x06 in the main
  build), so 7. Its event queue cut (16 → 8) assumes upstream's 2 ms USB-task wake, which the pinned tree lacks.
- **Deferred:** the three scan-timing changes alter what the calibration was taken with. Each needs its own flash
  and an every-key and calibration check.
- **Departed: SW1 paranoid mode.** With SW1 ON at boot only the keyboard interface is shown: no PFU channel
  (no `ikarosu flash`/E0, no tide), no Vial. ikarosu units run with SW1 ON. **A pin bump past `8f83a596` needs a
  patch that turns it off** (or moves it to a switch we don't use).
- **Not ported:** DF/TO (`633d6f57`) would redo `patches/0011`'s system-selector change; compact-storage and
  key-processing refactors don't apply to how ikarosu stores and sends keys.

Verified on hardware (2026-12-01, docs/hardware-log.md): the test keyboard with 0014 and 0015, every key works.

## Found in dmk while working on ikarosu (not reported yet)

For the maintainer to report upstream if wanted (we never post on others' repositories).

- **`from_via_mods` (`dmk_core/features/vial.c`)** tests `via_mod & 0x11`, `0x12`, `0x14`, `0x18` for the
  right-hand modifiers, which also match the left-hand bits: LSFT(kc) set in Vial is stored with both Shifts
  and reads back as RSFT(kc). Fix: test bit 4 (`0x10`) and then the mod bits.
- **No handler for VIA `0x06`** (dynamic keymap reset): it falls to the default and never answers.
  `0x0A` (EEPROM reset) does the job. `ikarosu reset-keymap` uses `0x0A`.
- **Dead heap user:** `ec/matrix.c` creates the matrix queue with `xQueueCreate` if `main()` hasn't, but
  `main()` always creates it statically, so the FreeRTOS heap is reserved for nothing (1-2 KiB of RAM).
  ikarosu drops the fallback (`patches/0011`).
- **`debug_console_printf` strings** are compiled in even when there is no console.
- **"System 2" layer** (`indicators_system.c`) takes layer 2 for itself; a keymap that uses layer 2 for
  something else gets it pinned on by the Sys 2 key. ikarosu turns the selector off (`patches/0011`).
