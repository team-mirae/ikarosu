# firmware/ design overview

ikarosu's official firmware, from 1.0.0 on, is the clean-room tree in [firmware/](../../firmware/README.md) for the
HHKB Professional HYBRID Type-S (JIS, STM32L072, Bank 2). It does not build on dmk. This page is the current map of
its design: modules, tasks, memory and where each behaviour lives. The detailed behaviour specs it was written
from are archived, unchanged, in [archived-docs/20261202/spec/](../../archived-docs/20261202/spec/README.md); the
code comments cite them by section. Where a spec and the code disagree, the code is current. Open spec gaps and
the readings chosen are in [firmware/QUESTIONS.md](../../firmware/QUESTIONS.md).

The recovery image is not this tree: it stays dmk-based (`scripts/build.sh`, `third_party/dmk`, `patches/`,
`recovery/`; [recovery-image.md](../recovery-image.md)). `firmware/` also builds a `recovery` variant
(`IKAROSU_VARIANT=recovery firmware/build.sh`), which is not the shipped recovery image. Release policy:
[stable.md](../stable.md).

## Modules

| Directory | What | Detailed spec |
|---|---|---|
| `platform/` | reset sequence and vector table, 32 MHz clock tree (HSI16 + PLL, HSI48 trimmed by CRS), SW6 at boot, DIP pins, RAM-resident reboot and vector-page erase, data-EEPROM byte write, identity string, linker script, a minimal libc | [platform.md](../../archived-docs/20261202/spec/platform.md), [dip.md](../../archived-docs/20261202/spec/dip.md) |
| `core/` | FreeRTOS configuration, static tasks and queues, `main` | [tasks.md](../../archived-docs/20261202/spec/tasks.md) |
| `scan/` | EC matrix scan, factory calibration, the settings record, the scan side of the 0xF0 diagnostic | [ec-scan.md](../../archived-docs/20261202/spec/ec-scan.md), [calibration.md](../../archived-docs/20261202/spec/calibration.md), [eeprom.md](../../archived-docs/20261202/spec/eeprom.md) |
| `keys/` | key processing and layers, default keymap, keymap slots, ANSI mode, presence chord, LEDs | [keys.md](../../archived-docs/20261202/spec/keys.md), [indicators.md](../../archived-docs/20261202/spec/indicators.md) |
| `usb/` | TinyUSB glue, descriptors, HID class, report pipeline, PFU vendor channel and E0 handoff, bada-tide v2 and its crypto, 0xF0 diagnostic, EEPROM word writes | [usb.md](../../archived-docs/20261202/spec/usb.md) |
| `vial/` | VIA/Vial commands, keycode translation, the unlock gate, the embedded Vial definition (main only) | [vial.md](../../archived-docs/20261202/spec/vial.md) |
| `hybrid/` | power source and clock switch, radio link (SPI1 slave), Bluetooth profiles and output selection, battery, power button, STOP, radio record, settings-record writer (main only) | [hybrid.md](../../archived-docs/20261202/spec/hybrid.md) |
| `tools/` | budget lines (`fw_size.py`), RAM-code check, unit binding, `.hfb` packer | |
| `tests/` | host tests (`run_tests.py`), no hardware | |

Third-party code: FreeRTOS-Kernel V11.3.3 (port `GCC/ARM_CM0`, unmodified) and TinyUSB 0.21.0, both submodules
under `firmware/third_party/`. No ST or CMSIS headers; the register header is hand-written from RM0376.

## Tasks and queues

All static (`configSUPPORT_DYNAMIC_ALLOCATION 0`, no heap); defined in `core/app.h` and `core/tasks.c`. Tick
1 kHz, tickless idle, idle task does WFI.

| Task | Body | Priority | Stack |
|---|---|---|---|
| USB | `usb/usb_task.c` | 2 | 512 words (2,048 B) |
| key | `keys/key_task.c` | 2 | 384 words (1,536 B) |
| scan | `scan/scan_task.c` | 2, raised to 3 while waiting for and doing a scan | 256 words (1,024 B) |

- `matrix_queue`: scan → key, 48 × 3-byte row events (row, 15 column bits, "first of scan" and "snapshot" flags).
- `hid_report_queue`: producers → USB task, 42-byte items; depth 12 (main) or 16 (recovery variant).
- Startup order (`core/main.c`): `platform_init`, LEDs off, report queue, `usb_device_init`, USB task, matrix
  queue, key task, scan task, scheduler. Any creation failure, RTOS assert or fault resets the MCU (reset causes in
  the radio record: 7 stack overflow, 8 RTOS assert, since 2026-12-02).
- Stack use: `tools/calib.py stacks` (0xF0 sub 0x07, SW5 ON) reads each task's high-water mark and the main stack's
  (painted at startup). The stack sizes above are not yet trimmed: measure first.
- Interrupt priorities (`platform/platform.h`): SPI1 0, USB 2, TIM2 3, EXTI4-15 3, LPTIM1 3; all written before
  the interrupt is enabled.
- Everything that waits in the hybrid module (power-off, sleep, STOP) runs in the scan task.

## Memory budget

Bank 2 is 64 KiB, SRAM 20 KiB with 2,048 B kept for the main stack. `firmware/tools/fw_size.py` prints the
`Bank 2:` and `RAM:` lines on every build and fails the build on overflow, on less than 2,048 B for the main
stack, or if the identity string is missing or duplicated. `.noinit` (the radio record) sits after `.bss` and is
not cleared at reset. Current figures: [optimization.md](../optimization.md).

RAM-resident code (`.RamFunc`, compiled without LTO) is limited to the scan pass and decision (`scan/scan_ram.c`)
and the platform reboot and vector-page erase (`platform/ramfunc.c`). It must not call flash code, because flash
fetches stall while the data EEPROM is programmed; `tools/check_ramcode.py` enforces it, and the allow-list
`tools/ramcode_allow.txt` is empty.

## Data EEPROM

| Address | Contents | Code |
|---|---|---|
| `0x08080360`, `0x08080370`, `0x08081350` | PFU words written on E0 (boot flag, companion, update request); SW6 clears the boot-flag byte | `usb/eeprom_word.h`, `platform/sw6.c` |
| `0x08080600`, `0x08080AF0` | two keymap slots, magic `DMJ2`, written alternately and committed last (main) | `keys/keymap_store.c` |
| `0x08081100`, `0x08081310` | factory calibration tables (read only) | `scan/scan_internal.h` |
| `0x08081500` | settings record, 336 B, CRC-16/CCITT-FALSE (scan rate, output choice, Bluetooth profile and more); saved 500 ms after a change on USB and on battery, words written as word 0, words 2-83, then word 1 with the CRC last (2026-12-02) | `scan/settings_record.c`, `hybrid/settings_writer.c` |
| `0x08081700` | tide pairing slots (4 computers); written with the scheduler running (2026-12-02) | `usb/pfu_channel.c`, `usb/ikarosu_tide.c` |

## Where behaviour lives

| Behaviour | Code | User-facing doc |
|---|---|---|
| Scan period 1.25 ms (scan-rate index 4), op-amp warm-up 100 µs on USB / 200 µs on battery before the first cell, bounded ADC waits (two cells in a row timing out end the pass as an ADC timeout: recovery and a strike, 2026-12-02); no rapid trigger | `scan/scan_logic.c`, `scan/scan_ram.c`, `scan/scan_hw.c`, `scan/scan_internal.h` | |
| Thresholds from the factory tables, learned rest levels; edge confirmation (2026-12-02, as stock A2.49 under emulation): a press needs two readings over the line in a row, a release 20 ms of readings under the release line (T − 50), any reading back on the held side cancels it; 0xF0 kinds 10/11 record readings by the side of the line they fell on | `scan/scan_ram.c`, `scan/scan_logic.c` | |
| Layers, keycodes, NKRO report over USB (6KRO over Bluetooth), consumer keys | `keys/keys.c`, `keys/keymap.c`, `usb/report_pipeline.c`, `usb/usb_descriptors.c` | |
| Default keymap | `keys/keymap_default.h` (generated by `keys/gen_default_keymap.py`) | [INSTALLATION.md](../../INSTALLATION.md) |
| ANSI compatibility mode (Fn+RShift) | `keys/ansi.c` | [ansi-mode.md](../ansi-mode.md) |
| Presence chord (A S D F held 2 s); DIP SW1 ON grants at once | `keys/presence.c`, `keys/key_task.c` | [presence.md](../presence.md) |
| The two LEDs: modes from the settings record, presence and ANSI blink patterns, overrides from the hybrid module | `keys/indicators.c`, `hybrid/hybrid_logic.c` | |
| USB identity (stock PFU HHKB-Hybrid plus the Vial interface and serial in main), suspend and remote wakeup; replies still queued are dropped on mount and unmount (2026-12-02) | `usb/usb_descriptors.c`, `usb/usb_task.c`, `usb/hid_class.c` | |
| PFU keymap-tool protocol, E0 handoff to Bank 1 (gated by the chord) | `usb/pfu_proto.c`, `usb/pfu_channel.c` | [cli.md](../cli.md) |
| bada-tide v2 (pairing, HMAC-SHA-256 sessions, ChaCha20 events) | `usb/ikarosu_tide.c`, `usb/ikarosu_crypto.c` | [tide.md](../tide.md) |
| 0xF0 diagnostic (raw readings, timing, chatter counters, radio record, request log, stack high-water marks: sub 0x07, 2026-12-02), answered only with DIP SW5 ON | `usb/pfu_diag.c`, `scan/scan_diag.c`, `hybrid/radio_record.c`; host side `tools/calib.py` | |
| Vial commands, translation, unlock = presence chord | `vial/vial.c`, `vial/vial_translate.c`, `vial/vial_gate.c` | |
| Bluetooth profiles and pairing keys, output selection (changes only on the user's keys, stored), battery levels, power button, no automatic sleep, STOP | `hybrid/hybrid_task.c`, `hybrid/hybrid_link.c`, `hybrid/hybrid_logic.c`, `hybrid/hybrid_hw.c` | |
| Radio attention pulse, 1600 µs by default | `hybrid/hybrid_hw.c` (`HYB_ATTN_PULSE_US`) | |
| SW6 recovery: erase the Bank 2 vector page so Bank 1's updater starts | `platform/sw6.c`, `platform/ramfunc.c` | [RECOVERY.md](../../RECOVERY.md) |
| Image identity `IKAROSU\|AHJX01\|<version>-<commit>\|END` | `platform/identity.c` | |
| PFU `0x02` identity: the bound unit's type, revision and serial, or (unbound, 1.1.0 on) the keyboard's factory identity block in the data EEPROM (`0x08080310`/`0x324`/`0x328`, valid when `0x08080350` = `0xAAAA`, blank otherwise) | `usb/pfu_channel.c`, `usb/pfu_proto.c` | [docs/cli.md](../cli.md) |

No watchdog is used (user decision): a hang on battery needs a power cycle.

## Build and tests

```sh
IKAROSU_UNIT=local/<unit>.json firmware/build.sh   # bound main image (+ .hfb when vendor/ has A2.49)
firmware/build.sh                                  # unbound main image (+ .hfb), 1.1.0 on
python3 firmware/tests/run_tests.py                # host tests
```

Flags, outputs, build-time settings and the list of host tests: [firmware/README.md](../../firmware/README.md).

## Comparing images

The identity string carries the version and commit (`1.0.0-d19c186`), so two builds of the same source from
different commits differ in that string. Compare images with it taken out, or compare symbols and sections.

## History

The full clean-room specs, their "Later" backlog and the questions answered on hardware are in
[archived-docs/20261202/spec/](../../archived-docs/20261202/spec/README.md); installs are in
[hardware-log.md](../hardware-log.md).
