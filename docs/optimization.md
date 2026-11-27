# Flash and RAM optimization

Bank 2 is 64 KiB and RAM 20 KiB (2 KiB of it reserved for the main stack). Before this work the main build used
60,732 B of flash and left **64 B of RAM**. Every build prints its Bank 2 budget (`scripts/build.sh`,
`ikarosu build`).

## Step 1: `IKAROSU_TRIM` (`patches/0011-ikarosu-trim.patch`)

No feature is lost. All builds (recovery and main) define `IKAROSU_TRIM`.

| Change | Where | Saved |
|---|---|---|
| Ring indices unsigned, so `%` no longer links signed division (`__divsi3`) | `ikarosu_tide.c`, `pfu_usb.c` | ~470 B flash |
| No FreeRTOS heap: `main()` creates the matrix queue statically; the fallback `xQueueCreate` in dmk's `ec/matrix.c` was the heap's only user, so `ucHeap` (1 KiB), `pvPortMalloc` and `xQueueGenericCreate` are gone | `ec/matrix.c` | 1,024 B RAM, ~500 B flash |
| `debug_console_printf` is a macro that expands to nothing (ikarosu's function was already empty), so the `[EC]`/`[CAL]` strings and calls are gone | `usb_descriptors.h` | ~600 B flash |
| Vial storage without `encoder_keymap` (no encoders) and without the flash-page padding (the HHKB keeps keymap slots in EEPROM) | `vial.h`, `vial.c` | 276 B RAM |
| Keymap saves read the live keymap, combos and macros word by word instead of a 1,248 B snapshot. Before the commit word the payload in EEPROM is hashed again; if Vial changed something meanwhile the slot stays uncommitted and the save starts over. The EEPROM format is unchanged. | `hhkb_keymap_storage.c` | 1,248 B RAM |
| Sys 1 / Sys 2 keys do nothing and there is no "system 2" layer. ikarosu's layer 2 is the Bluetooth layer; system 2 would have left it on for good (a latent bug). | `indicators_system.c` | ~100 B flash |

Result (main): flash 60,732 → 58,952 B (6,584 B free); RAM .bss 16,492 → 13,916 B (about 2.6 KiB free).
Recovery: flash 46,228 → 44,356 B.

**From this build on ikarosu is HHKB Professional HYBRID only** (CAUTION.md): it drops dmk's code for hardware
the HYBRID doesn't have.

## Candidates not done yet

Ranked by the 2026-11-28 review (read-only agents over the ELF and source):

- **dmk's VIA custom-value handler** (`hhkb_via_controls.c`, usevia.app menus that Vial can't show; nothing of
  ikarosu's uses them): ~5.9 KB flash, ~410 B RAM; takes newlib's `snprintf`/`malloc` with it. Makes the
  actuation curve (~5.4 KB with soft-float, 252 B RAM) and dmk's user calibration recording (~1.3 KB, 574 B RAM)
  unreachable.
- **Vial combos and macros**: shown and saved by vial.rocks but never executed (dmk's combo and macro code is
  compiled out). Removing them changes the EEPROM slot layout (the keymap resets once).
- **`ikarosu_diag` (0xF0) out of the main build**: ~0.5 KB flash, 467 B RAM; `tools/calib.py` then needs the
  recovery image.
- **Stacks** (main 2 KiB, USB task 2 KiB, keyboard task 1.5 KiB): up to ~2 KiB RAM, only after measuring
  high-water marks on the keyboard.
- LTO (2–4 KB, risks RAM growth in the RAM-resident scan loop and timing), `-Oz`, the 20 RAM→flash veneers.
