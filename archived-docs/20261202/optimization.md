> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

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

**From this build on ikarosu is HHKB Professional HYBRID only**: it drops dmk's code for hardware the HYBRID
doesn't have.

## Step 2: upstream savings and the size audit (`patches/0014`, `patches/0015`, 2026-12-01)

`patches/0014` ports six upstream dmk savings (docs/upstream-sync.md). Then an independent audit measured the
ELF and the map (`nm`, a linker map, a static call graph) and the measured changes went in together:

| Change | Where | Saved (main) |
|---|---|---|
| Upstream savings: flash prefetch, scan tables in SRAM, computed mux address, one Vial consumer table, no FreeRTOS mutexes, TinyUSB endpoint table 7 | `patches/0014` | 432 B flash |
| No actuation curve (`IKAROSU_TRIM`): nothing can switch it on, and its float math was the only user of libgcc's soft-float. The settings bytes still load and save unchanged | `patches/0015`, `ec_curve.c` | 5,404 B flash, 256 B RAM |
| LTO, with the `.RamFunc` files (`classic_matrix.c`, `rapid_trigger.c`, `dip_switch.c`, `gpio.c`) left out: full LTO inlined flash helpers into the scanner (+848 B RAM) and moved `NVIC_SystemReset` out of line into flash | `scripts/build.sh`, `patches/0015` | ~4,500 B flash |
| No scan-loop debug feed: nothing reads it, and a flag left in EEPROM only cost scan time | `patches/0015` | 384 B flash, 264 B RAM |
| ChaCha20 as a quarter-round lane table instead of the unrolled macro (RFC 8439 vector and the tide tests unchanged) | `ikarosu_crypto.c` | 336 B flash |
| `-nostartfiles`, an empty `__libc_init_array` (crt's only constructor was `frame_dummy`) | `scripts/build.sh`, `pfu_usb.c` | 248 B flash, 24 B RAM |
| `-mlong-calls` on the scan files: no RAM→flash veneers | `patches/0015` | 152 B flash, 184 B RAM |

Result: main 57,044 → **45,492 B** (20,044 B free), RAM about 760 B less; recovery 44,420 → 33,304 B.
`-Oz` gave a byte-identical image (GCC 14.2.1) and is not used.

**Guard:** `scripts/check_ramfunc.py` runs in every build. It lists the flash functions RAM-resident code reaches
(veneers and long-call literals) and fails on any outside the set the build had before LTO (18 now): flash stalls
while the data EEPROM is programmed, and the scanner must not start depending on it.

## Candidates not done yet

Ranked by the 2026-11-28 review (read-only agents over the ELF and source):

- **dmk's VIA custom-value handler** (done since: removed from the main build with the presence chord,
  [presence.md](presence.md)) (`hhkb_via_controls.c`, usevia.app menus that Vial can't show; nothing of
  ikarosu's uses them): ~5.9 KB flash, ~410 B RAM; takes newlib's `snprintf`/`malloc` with it. Makes the
  actuation curve (~5.4 KB with soft-float, 252 B RAM) and dmk's user calibration recording (~1.3 KB, 574 B RAM)
  unreachable.
- **Vial combos and macros**: shown and saved by vial.rocks but never executed (dmk's combo and macro code is
  compiled out). Removing them changes the EEPROM slot layout (the keymap resets once).
- **`ikarosu_diag` (0xF0) out of the main build** (done since: removed from every dmk-based build,
  [presence.md](presence.md)): ~0.5 KB flash, 467 B RAM; `tools/calib.py` now needs `firmware/` with DIP SW5 ON.
- **Stacks** (main 2 KiB, USB task 2 KiB, keyboard task 1.5 KiB): up to ~2 KiB RAM, only after measuring
  high-water marks on the keyboard.
- **From the 2026-12-01 audit, estimated, not done:** task stacks sized by call graph (worst case: USB task
  944 B through tide's HMAC; up to ~2 KiB RAM, measure high-water marks first); dmk's calibration recording
  (~1.3 KB, 574 B RAM); the Vial keymap as 16-bit codes (~552 B RAM, resets the keymap once); compile-time USB
  descriptors (~283 B RAM); one shared TinyUSB HID control buffer (~300 B RAM); hook tables (~250 B flash).
