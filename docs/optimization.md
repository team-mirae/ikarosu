# Flash and RAM budget

Bank 2 is 64 KiB (65,536 B) and SRAM 20 KiB (20,480 B), of which 2,048 B are kept for the main stack. Check the
budget lines of every build before adding a feature.

| Build | Budget lines | Enforced by |
|---|---|---|
| `firmware/` (official, 1.0.0 on) | `Bank 2:` and `RAM:` from `firmware/tools/fw_size.py` | fails on Bank 2 overflow, main stack under 2,048 B, identity string missing or doubled; warns under 2,048 B of Bank 2 free |
| recovery image (dmk, `scripts/build.sh`) | `Bank 2:` from the image size, plus `arm-none-eabi-size` | fails on Bank 2 overflow, warns under 2,048 B free; dmk's linker script enforces flash and RAM |

`ikarosu build` checks the Bank 2 size of every image again, for old versions too (`cli/src/build.rs`).

## Current figures

Last recorded numbers.

| Build | Bank 2 | RAM (static) | Source |
|---|---|---|---|
| `firmware/` main, bound, after the 2026-12-02 audit (below) | 47,068 B (18,468 B free) | 13,800 B, leaving 6,680 B for the main stack | `firmware/build.sh`, 2026-12-02 |
| `firmware/` 1.0.0 main, bound | 47,744 B (17,792 B free) | 14,776 B, leaving 5,704 B for the main stack | [hardware-log.md](hardware-log.md), 2026-12-02 |
| `firmware/` main, bound, `5e977a9` (last code change before 1.0.0, which only added the version) | 47,712 B | 14,776 B, leaving 5,704 B for the main stack (3,656 B above the reserve) | commit message of `5e977a9` |
| recovery image (dmk) | 33,304 B (32,232 B free) | not recorded | commit `aa7f271` (size audit, 2026-12-01) |

The recovery figure predates the dmk pin bump of 2026-12-01 (`226c3fc8`, patches `0016` and `0017`); its size since
then has not been recorded. `scripts/build.sh` prints no RAM budget line for the recovery image.

## What keeps `firmware/` small

- No heap and no C library: every task, queue and buffer is static (`configSUPPORT_DYNAMIC_ALLOCATION 0`), and
  `platform/libc_min.c` supplies the five string functions used. Linked with `-nostartfiles -nodefaultlibs` and
  libgcc only.
- `-Os`, LTO, `-ffunction-sections -fdata-sections`, `--gc-sections`. Outside LTO: the RAM-resident code
  (`platform/ramfunc.c`, `scan/scan_ram.c`), `platform/startup.c`, `platform/libc_min.c` and FreeRTOS's
  `portasm.c`.
- RAM-resident code is kept to the scan pass and two platform routines, and must not call flash
  (`firmware/tools/check_ramcode.py`, empty allow-list `firmware/tools/ramcode_allow.txt`).
- Main-only parts (Vial, keymap slots, settings writer, tide) are left out of the `recovery` variant by
  `IKAROSU_VARIANT` in the module `module.cmake` files.

Static RAM by owner (from `core/app.h`, `core/FreeRTOSConfig.h`): task stacks 2,048 + 1,536 + 1,024 B and the idle
task's 320 B; report queue 12 × 42 B; matrix queue 48 × 3 B. The 0xF0 chatter counters cost about 742 B
(`firmware/QUESTIONS.md`, C4).

## What keeps the recovery image small

All in `patches/`, applied to the pinned dmk by `scripts/build.sh`; defines `IKAROSU_TRIM` (every dmk-based build).

| Patch or file | What |
|---|---|
| `0011-ikarosu-trim.patch` | `debug_console_printf` compiled out (no debug-print strings); for the Vial builds, compact Vial storage and keymap saves without a RAM snapshot |
| `0014-ikarosu-upstream-savings.patch` | what upstream dmk doesn't have of the savings ported from it: the JIS `populated[]` table in SRAM, TinyUSB endpoint table 7 ([upstream-sync.md](upstream-sync.md)) |
| `0015-ikarosu-size-audit.patch` | no actuation curve (no soft-float), no scan-loop debug feed, `-mlong-calls` on the scan files, the `.RamFunc` files kept out of LTO |
| `scripts/build.sh` | LTO and `-nostartfiles` (an empty `__libc_init_array` in `recovery/keyboard/modules/pfu/pfu_usb.c`) |

Guard: `scripts/check_ramfunc.py` runs in every dmk-based build and fails if RAM-resident code reaches a flash
function outside its allow-list of 18 names (each with its reason).

## The 2026-12-02 audit

Same behaviour, fewer bytes (each its own commit; Bank 2 and RAM from the bound main build):

| Change | Bank 2 | RAM |
|---|---|---|
| Settings writer builds the image from `g_settings` (no 344-byte `s_snap`) | | -344 |
| Per-key scan state packed: `uint16_t` value + `uint8_t` state (was a 6-byte struct) | | -240 |
| Diagnostic reset (sub 0x03) applied from flash, not RAM code | -128 | -112 |
| One shared ADC wait function (was 5 inlined copies) | -64 | |
| PFU replies built in the send queue (no 192-byte local) | -244 | usb stack -192 |
| HID IN reports sent from the caller's buffer (FSDEV copies the packet at once) | -44 | -136 |
| Chatter-counter edge times in 16 bits, aged every 16 s | +84 | -136 |
| Main's default keymap as 16-bit VIA codes, converted at load | -508 | |
| Radio link replies written in place in the SPI interrupt | -112 | |
| FreeRTOS: no handler-installation check, unused APIs out, no malloc-failed hook | -32 | -4 |
| String descriptors built in the HID control buffer | +16 | -64 |
| Vial definition with tuned LZMA parameters (708 B) | -32 | |

The fixes made in the same audit cost some of it back: settings saved on battery, the CRC word written last,
stale replies dropped on mount/unmount, an ADC that stops mid-pass recovered, tide slots written with the scheduler
running, and the stack readout (0xF0 sub 0x07, main stack painted at startup).

Looked at and not done: Vial endpoints renumbered to allow 6 endpoint slots (-32 B RAM, departs from usb.md 5);
`s_press_code` as the layer instead of the code (-207 B RAM, but a key remapped while held could stick);
`g_settings.peak[]` dropped (-150 B RAM, exact only while the stored record is the one loaded at boot); one table
for the language keys in the report pipeline and tide (+4 B with LTO); `configMAX_PRIORITIES 3` and task names of
length 1 (save RAM, cost more flash).

## What is left

`firmware/`:

- **Task stacks** (usb 2,048, key 1,536, scan 1,024, idle 320 B): `tools/calib.py stacks` reads the high-water
  marks (0xF0 sub 0x07). Measure them on the keyboard under tide pairing, Vial saves, profile switching, STOP and
  power-off, then size the stacks with a margin. Estimates from the call graph: usb about 1.05 KB deepest (before
  the PFU change above), key about 470 B, scan about 300 B.
- Nothing else is planned: with about 18 KB of Bank 2 free there is no pressure.

Recovery image: nothing planned (about half of Bank 2 is free). By policy it stays dmk-based unless a hardware
cause, such as a new revision of the HHKB under the same SKU, would push it over the RAM or Bank 2 limit
([stable.md](stable.md)). If that happens, the 2026-12-01 audit's measured and estimated savings are in
[archived-docs/20261202/optimization.md](../archived-docs/20261202/optimization.md).

## History

Step-by-step savings on the dmk-based builds (60,732 B → 45,492 B for the old main build) are in
[archived-docs/20261202/optimization.md](../archived-docs/20261202/optimization.md) and the
[hardware log](hardware-log.md).
