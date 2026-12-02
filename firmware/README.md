# firmware/: the clean-room ikarosu firmware

The new firmware tree for the HHKB Professional HYBRID Type-S (JIS, STM32L072, Bank 2), written from the
behaviour specs in [docs/spec/](../docs/spec/README.md) (REENGINEER.md, Phase 3). **This is ikarosu's main
firmware from 1.0.0** (`VERSION`; tag `v1.0.0`); `ikarosu build` builds main from here. The recovery image is still
the dmk-based `scripts/build.sh` with `recovery/` and `patches/`. Hardware rules (CLAUDE.md, CAUTION.md) apply to
every install.

State: every module of the specs is implemented (platform, scan + calibration, keys, USB, Vial, hybrid), the
settings-record writer runs, a build can be bound to one keyboard (optional from 1.1.0), and builds are packed into a `.hfb`
that the ikarosu CLI accepts. The first install (2026-12-01, hardware log) failed: Ctrl, the first cell of every
pass, chattered. Fixed after the spec revision of 2026-12-01 (QUESTIONS.md, "fix 2026-12-01"): an explicit op-amp
warm-up before the first cell, the scan timing and per-key diagnostic records, and the 0xF0 diagnostic command
(answered only while DIP SW5 is ON). DIP SW1 ON bypasses the presence chord. On hardware since 2026-12-01 (every
key over USB and Bluetooth, Vial, tide, E0 both ways, SW6, wake from sleep; docs/hardware-log.md); released as
1.0.0 on 2026-12-02.

## Layout

| Path | What |
|---|---|
| `platform/stm32l072_regs.h` | register definitions, hand-written from RM0376 and the ARMv6-M ARM: RCC, PWR, FLASH (PECR/EEPROM), GPIO, ADC, TIM2, LPTIM1, SPI1, USB, CRS, SYSCFG, EXTI, IWDG, SysTick/NVIC/SCB, IRQ numbers |
| `platform/cm0plus.h` | Cortex-M0+ helpers: interrupt masking, barriers, NVIC enable/priority (`nvic_setup`), system reset, `WAIT_UNTIL` |
| `platform/gpio.h` | per-pin GPIO helpers, the board's platform pins (DIP, PD2, LEDs), `led_init`/`led_set`, `dip_read_all` |
| `platform/startup.c` | vector table (48 words), reset handler (SP, VTOR, `.data`/`.RamFunc` copy, `.bss`), default handler = reset |
| `platform/clock.c` | the USB-powered clock tree, platform.md steps 1-17; `platform_core_clock_hz` |
| `platform/platform.c` | `platform_init` in platform.md order; pre-scheduler SysTick delay; `platform_reset` |
| `platform/sw6.c` | SW6 at boot (dip.md): timed debounce, boot-flag byte, vector-page erase |
| `platform/timing.c/.h` | pure logic, also compiled on the host: HCLK from RCC, µs to cycles, SW6 debounce |
| `platform/ramfunc.c` | RAM-resident: reboot ("bootloader jump") and the Bank 2 vector-page erase |
| `platform/nvm.c` | data-EEPROM byte write |
| `platform/identity.c` | `IKAROSU\|AHJX01\|<version>\|END` |
| `platform/libc_min.c` | `memcpy`, `memmove`, `memset`, `memcmp`, `strlen` (no C library is linked) |
| `platform/stm32l072_bank2.ld` | linker script: Bank 2 64 KiB, SRAM 20 KiB, 2 KiB main-stack reserve asserted; `.noinit` after `.bss` (not cleared at reset: the radio record) |
| `core/FreeRTOSConfig.h` | RTOS configuration per tasks.md |
| `core/app.h` | the task/queue interface for the next modules |
| `core/tasks.c` | static task and queue storage, creation order, weak stub task bodies |
| `core/main.c` | platform init, LEDs off, tasks, scheduler |
| `core/rtos_hooks.c` | idle (WFI), stack overflow (reset), malloc-failed (counts) |
| `third_party/FreeRTOS-Kernel` | submodule, V11.3.3 (MIT); port `portable/GCC/ARM_CM0`, unmodified |
| `third_party/tinyusb` | submodule, 0.21.0 (MIT): device stack, FSDEV driver |
| `scan/` | EC scan, calibration, the settings record (ec-scan.md, calibration.md, eeprom.md); `scan_ram.c` also holds the op-amp warm-up and the diagnostic records, `scan_diag.c` their read-only views for 0xF0 |
| `usb/pfu_diag.c/.h` | diagnostic command 0xF0 (usb.md 7.5): framing, the factory-table EEPROM read, kinds 0-11, timing, the radio record (sub 0x05), the request log (sub 0x06); gated by DIP SW5 in `pfu_channel.c` |
| `keys/`, `usb/`, `vial/` | key processing, LEDs, presence chord; USB, PFU vendor channel, tide; Vial (keys.md, usb.md, vial.md) |
| `hybrid/hybrid_link.c/.h` | the radio link at the wire level: SPI byte protocol, packets, queue, notifications, control requests, attention back-off (hybrid.md 5); pure, host-tested |
| `hybrid/hybrid_logic.c/.h` | battery level and report rule, power button (ON, soft-OFF, STOP ticks), LED overrides and period (hybrid.md 6, 8-10, 12); pure |
| `hybrid/hybrid_hw.c/.h` | pins, SPI1 slave + its IRQ (priority 0), attention pulse (`HYB_ATTN_PULSE_US`, default 1600 µs, on TIM2's count), clock switch, wake IRQs, STOP with LPTIM1 (priority 3), the pre-reset seal of the radio record |
| `hybrid/radio_record.c/.h` | the radio record (usb.md 7.5 sub 0x05): counters, state, 8 events in `.noinit`, magic + CRC-16/CCITT-FALSE, reset cause; and the request log (sub 0x06, 18 entries) in the same store under the same CRC; pure, host-tested |
| `hybrid/hybrid_task.c` | scan-task hooks (power service, sleep, power-off, soft-OFF, STOP), link service, output selection and Bluetooth keys (`keys/output.h`), `settings_save_service` (main) |
| `hybrid/settings_writer.c/.h` | settings-record save, 500 ms deferred, word by word (eeprom.md "Save"); main only; pure with injected EEPROM I/O |
| `tools/` | `fw_size.py` (budget lines), `check_ramcode.py` + `ramcode_allow.txt` (RAM-code rule), `elf32.py`, `unit_identity.py` (unit file -> build identity), `pack_hfb.py` (`.hfb` packer) |
| `tests/run_tests.py` | host tests (below) |
| `QUESTIONS.md` | spec gaps and the readings chosen |

## Build

```sh
git submodule update --init firmware/third_party/FreeRTOS-Kernel firmware/third_party/tinyusb
firmware/build.sh                          # main variant (report queue 12), not bound: any keyboard
IKAROSU_VARIANT=recovery firmware/build.sh # recovery variant (report queue 16)
python3 firmware/tests/run_tests.py
```

### A bound image for one keyboard

```sh
IKAROSU_UNIT=local/test-keyboard.json firmware/build.sh
cli/target/release/ikarosu check firmware/build/ikarosu-fw-main-PD-KB820WS-bound.hfb --require-bound
```

`IKAROSU_UNIT` names a unit file (relative to the repository root, gitignored `local/`): `type_number`,
`revision`, `serial`, and optionally `usb_identity_override` (`vid`, `pid`, `bcd`, `country`, `manufacturer`,
`product`, all or none; archived-docs/20261202/usb-identity.md). `tools/unit_identity.py` reads it on the host and writes a CMake
initial cache into `firmware/build/`; `usb/module.cmake` turns that into `build/generated/ikarosu_unit.h` (PFU
`0x02` reply and the manifest). The serial stays in `firmware/build/` (gitignored): it is never printed and never
part of a file name. Other fields of the unit file (`stable_only`, the scan's `usb` block) are ignored.

Outputs: bound `ikarosu-fw-<variant>-<type>-bound.bin` and, when `vendor/HHKB820_FW_JP_A249.hfb` is present,
`ikarosu-fw-<variant>-<type>-bound.hfb` (`-override-bound` with an identity override). Without a unit file (1.1.0
on, binding is optional) the image is not bound: `ikarosu-fw-<variant>-unbound.bin` and, with the official file,
`ikarosu-fw-<variant>-unbound.hfb`. An unbound image answers the PFU `0x02` request with the keyboard's own factory
identity block in the data EEPROM (type `0x08080310`, revision `0x08080324`, serial `0x08080328`, valid when
`0x08080350` holds `0xAAAA`; blank otherwise), so it fits any HHKB Hybrid Type-S JIS; `ikarosu flash` and the
official tool install it like a bound one.

`tools/pack_hfb.py` takes PFU's official A2.49 (SHA-256 checked), replaces Bank 2 (padded with `FF`), stamps the
container version A2.50, recomputes the inner (Bank 2) and outer CRC-16/MCRF4XX, then re-checks the result with
the CLI's rules and deletes it on any failure (QUESTIONS.md H16). `ikarosu check <file>` runs the CLI's own
container checks on a file without touching a keyboard. Installing is `ikarosu flash` (docs/cli.md), with the
user's OK and the checks of CAUTION.md and CLAUDE.md.

### Op-amp warm-up sweep (ec-scan.md open question 8)

The warm-up is 100 µs on USB and 200 µs on battery (`SCAN_OPAMP_WARMUP_USB_US` / `_BAT_US` in
`scan/scan_internal.h`). For the sweep only, `IKAROSU_SCAN_WARMUP_USB_US=<µs>` / `IKAROSU_SCAN_WARMUP_BAT_US=<µs>`
rebuild with another value (0-10000; the build warns). Set `IKAROSU_VERSION` as well so each sweep image is
distinguishable in the hardware log. The host tests assert the spec minimums, so run them on a default build.

### Attention-pulse length (hybrid.md 5.6, revised 2026-12-01)

The PB6 attention pulse is 1600 µs by default (`HYB_ATTN_PULSE_US` in `hybrid/hybrid_logic.h`), timed by TIM2 at
both clocks. `IKAROSU_RADIO_PULSE_US=<µs>` (50-10000) rebuilds with another length, e.g. 500 (the build warns);
set `IKAROSU_VERSION` too. Read the radio record (`tools/calib.py ... radio`, DIP SW5 ON) after each try.

`build.sh` runs CMake + Ninja in the `ikarosu-toolchain` Docker image (arm-none-eabi-gcc 14.2), mounting only
`firmware/`. Flags: `-mcpu=cortex-m0plus -mthumb -Os -ffunction-sections -fdata-sections -flto`, linked with
`-nostartfiles -nodefaultlibs --gc-sections` and libgcc. Outside LTO: `platform/ramfunc.c` (`.RamFunc`),
`platform/startup.c`, `platform/libc_min.c` and FreeRTOS's `portasm.c` (QUESTIONS.md 11). The version in the
identity string is `firmware/VERSION` plus the checkout's short hash, e.g. `1.0.0-abc1234` (`IKAROSU_VERSION`
overrides it); PFU's keymap tool shows `1.0.0` on its splash. Bump `firmware/VERSION` for each release.

Output: `firmware/build/ikarosu-fw.elf`, `.bin`, `.map`. Every build prints:

```
RAM code: 5 functions (scan_pass_cells, scan_decide, platform_reboot, scan_diag_note_adc_timeout, platform_erase_bank2_vector_page), no calls into flash outside the allow-list
Bank 2: 47112 of 65536 bytes used, 18424 free
RAM: 14004 of 20480 bytes static (.data+RAM code 1676, .bss 12260, .noinit 68), main stack 6476 bytes (reserve 2048)
```

(main, unbound; bound to a unit 47,136 B; recovery: 36,112 B of Bank 2, 11,912 B RAM.) The build fails if the image exceeds Bank 2, if less than
2,048 B of RAM remain for the main stack, if the identity string isn't there exactly once, or if RAM code calls
flash code outside the allow-list.

## Tests

`tests/run_tests.py` runs on the host (no hardware):

- C tests with a register model (`tests/host_platform_test.c`, host `cc`): the SW6 debounce vectors and timing
  (settle >= 1 ms, spacing >= 2 ms, >= 20 ms in all, dip.md), HCLK from RCC for MSI/HSI16/PLL/HSE and AHB
  prescalers, µs-to-cycle rounding, the clock-tree register sequence from "Bank 1 left PLL on, HSI16 /4,
  AHB /2" (platform.md test vector 6, incl. CRS values `0x2022BB7F` / `0x00002060` and USB priority `0x80`),
  and the SW6 path end to end on the model: boot-flag byte, page erase, locks, reset (test vector 7).
- Image checks on `build/ikarosu-fw.elf/.bin`: vector table (SP, reset vector, packer rule, reserved slots 0,
  RTOS handlers, module slots, everything else the default handler), identity string, section placement
  against platform.md's memory map, the RAM-code rule, no heap; the hybrid handlers, and the settings writer
  present in main only.
- `tests/host_scan_test.c` (scan): besides the earlier vectors, ec-scan.md vector 9 (op-amp warm-up on the
  register model: every pass from the first after reset, >= 400 / 800 ticks from the PC7 write to the column-0
  address write, interrupts enabled, no strobe before it, a simulated 50 µs interrupt only lengthens it), the scan
  timing record, calibration.md vectors 6-7 (diagnostic record, learned rest; SW5 OFF collects nothing), the
  chatter counters (usb.md 7.5 kinds 8-11: the 20 / 30 ms boundaries, SW5, the millisecond wrap, saturation, reset,
  whole passes at 1.25 ms), no rapid trigger (byte 308 = 1, 2, 0xFF gives the classic results and is written back
  unchanged), the 1.25 ms period at index 4, and the usb.md 15 0xF0 byte vectors on `usb/pfu_diag.c`. It prints
  the host model's USB pass duration (register-access ticks only; CPU time of the decision is not modelled).
- calib.py compatibility: `git show 8082dae^:tools/calib.py` runs unchanged (its own request bytes and parsing,
  through a fake hidapi) against `host_scan_test serve`, a model keyboard answering 0xF0; then the restored
  `tools/calib.py` (`learned`, `timing`, `radio`, `requests`, `chatter`, `--unit`), which never prints a serial; `radio`
  against a model record that survived a reset (counters, decoded state, the 8 events oldest first); `requests`
  against a model log that wrapped (18 entries oldest first, every event and refusal reason named).
- `tests/test_kuv.py` (keys/usb/vial; its own runner), including the 0xF0 routing and the SW5 gate (OFF ->
  `55 55 99 01`, ON -> answered, flips, tide lease ended) and the SW1 presence bypass (E0, Vial critical write,
  Vial unlock, tide pairing; flips take effect on the next request).
- `tests/host_hybrid_test.c`, main and recovery, ASan/UBSan: hybrid.md 15 vectors 1-19 against a simulated SPI
  master with the slave's transmit buffer and shift register (marker, polls, follow-ups, notifications, queue
  overflow, discarded events, consumer map, a reply cut short, back-off); battery levels and the 3-sample rule;
  the button in ON, soft-OFF and STOP ticks (vectors 22-24, 26); LED overrides and periods; the settings writer
  (eeprom.md vector 4, CRCs 0x1555/0x3137, skipped equal words, >= 1 ms gaps, injected write failures and their
  500 ms retry, the writable check); and `hybrid_task.c` itself with a simulated radio and fakes for the
  hardware, scan module and pipeline: automatic selection, profile keys, pairing, output toggle and selection,
  power-source changes, power-off to soft-OFF and wake, STOP and its retry, USB during a battery power-off,
  critical battery to deep OFF, silent radio, sleep (vectors 3-5, 10-15, 20-21, 25-27). Recovery: the record is
  never written. The radio record (usb.md 7.5 sub 0x05): layout byte-exact, CRC check value, a simulated reset
  with the `.noinit` area kept (and cleared when its CRC, magic or version is bad), saturation, sealing, reset-cause
  codes, every counter and event on the radio simulation and in `hybrid_task.c` (timeouts, OFF, STOP, wake, the
  resets for USB-while-OFF and an unresponsive radio). The attention pulse at 4 and 32 MHz for 500 and 1600 µs
  (TIM2 and the SysTick fallback). The request log (usb.md 7.5 sub 0x06): layout and ring byte-exact, covered by
  the CRC, kept over a reset and cleared with the record; every event on the radio simulation (refusal reasons 1,
  2, 3; queued, polled once, completed, replaced, dropped, stale after 10 s with the request kept; notifications
  with the full byte; pairing) and in `hybrid_task.c` (key presses, output and power-source changes, the idle
  request left pending by a silent radio and a select press refused with reason 2). `test_kuv.py`: sub 0x05 and
  0x06 under the SW5 gate.
- `tests/test_pack_identity.py`: unit-file validation, the CMake cache and the header `usb/module.cmake`
  generates from it (host cmake), output names; packer rule and CRCs; with `vendor/` present, a packed container
  passes `ikarosu check` and damaged ones (Bank 2 byte, nRF byte, size) fail it.

## Implemented, stubbed, missing

Implemented: the platform (reset sequence, vector table, clock tree, SW6, reboot, EEPROM byte write, PD2, IRQ
priorities, FreeRTOS, tasks and queues), scan and calibration, keys, LEDs, presence chord, USB and the PFU channel
(E0 handoff, tide), Vial, and the hybrid module: power source and the 4/32 MHz clock switch, the radio link
(SPI1 slave mode 3, reply marker, commands, notifications, 8-byte packets, queue with overflow resync, a timed
attention pulse, 1600 µs by default), Bluetooth profiles and pairing keys, output selection, battery levels and critical
battery, the power button, no automatic sleep, sleep (critical battery, or matrix wake from an old record),
power-off, USB soft-OFF, STOP with LPTIM1, LED overrides, explicit SPI1/LPTIM1 priorities; the settings-record
writer (main); unit binding and `.hfb` packing.

Stubbed: none left in the image (every vector slot has its module's handler). Weak defaults remain only for
builds without a module and for the host tests: `keys/output_weak.c` (no hybrid), `keys/settings_weak.c` (the
recovery variant keeps the no-op `settings_save_service`), `scan_hook_usb_idle` (defined by usb/).

Missing: nothing from the specs. Open items are in QUESTIONS.md (hybrid: H1-H17) and need hardware.

## Interfaces for the next modules

- **Tasks** (`core/app.h`): define `void usb_task(void *)`, `key_task`, `scan_task`; handles
  `usb_task_handle`, `key_task_handle`, `scan_task_handle` for ISR notifications
  (`vTaskNotifyGiveFromISR` + `portYIELD_FROM_ISR`). Priorities `TASK_PRIO_DEFAULT` (2) and
  `TASK_PRIO_SCAN_ACTIVE` (3); stacks 512/384/256 words.
- **Queues**: `matrix_queue` (48 x `row_event_t`, 3 B: `row_event_make`, `row_event_row`, `row_event_cols`,
  flags `ROW_EVENT_FIRST`, `ROW_EVENT_SNAPSHOT`); `hid_report_queue` (12 main / 16 recovery x
  `hid_report_item_t`, 42 B: `kind` + 41 data bytes whose layout usb.md/keys.md fix).
- **Startup hooks**: `usb_device_init()` (between report-queue and USB-task creation), `report_state_clear()`,
  `platform_matrix_hw_init()` (before the scheduler, main stack).
- **Interrupts**: `nvic_setup(irq, prio)` with `IRQ_*` numbers (`stm32l072_regs.h`) and `IRQ_PRIO_*`
  (`platform.h`); define the handler by its vector name (`TIM2_IRQHandler`, ...). Priorities are already
  written at boot.
- **Registers**: `RCC`, `PWR`, `FLASH`, `GPIOA..D`, `ADC1`/`ADC_CCR`, `TIM2`, `LPTIM1`, `SPI1` (`SPI_DR8`),
  `USB` (+ `USB_PMA_BASE`), `CRS`, `SYSCFG`, `EXTI`, `IWDG`, `SYSTICK`, `SCB`, `NVIC_*`; bit masks
  `<PERIPH>_<REG>_<FIELD>`. Access goes through `PERIPH()`/`REG32()` so code can be host-tested with
  `PLATFORM_HOST_MODEL` (see `tests/host_platform_test.c`); poll flags with `WAIT_UNTIL(cond)`.
- **GPIO/LEDs** (`platform/gpio.h`): `gpio_output_init`, `gpio_input_init`, `gpio_set_mode/pull/speed/otype/af`,
  `gpio_high/low/write/read`; `led_set(0|1, on)` (PA8 blue, PA9 orange); `dip_read_all()` for the PFU `0x05`
  reply.
- **Clock**: `platform_core_clock_hz`; after a core-clock switch, update it and call FreeRTOS's
  `vPortSetupTimerInterrupt()` in the same critical section: it rewrites the SysTick reload and recomputes the
  tickless-idle limits from `configCPU_CLOCK_HZ` (= `platform_core_clock_hz`). `platform_clock_init_usb_tree()`
  is the 32 MHz tree.
- **Resets**: `platform_reset()` (flash, for faults/asserts), `platform_reboot()` (RAM, the VIA bootloader jump),
  `platform_erase_bank2_vector_page()` (RAM, SW6 only). RAM code goes in `section(".RamFunc")` in a file listed
  in `NO_LTO_SRC`; any flash function it calls must be in `tools/ramcode_allow.txt` with a reason.
- **EEPROM**: `nvm_eeprom_write_byte(addr, value)`; the word writer and the rest of eeprom.md are the EEPROM
  module's.

## Clean-room note

Written without reading dmk (`third_party/dmk`, `patches/`, dmk's repositories), the reference build, or the
docs that quote dmk code. Inputs used: `docs/spec/` (README, platform, tasks, dip, indicators, and the pin tables
of ec-scan and hybrid), REENGINEER.md, CLAUDE.md, CREDITS.md, `scripts/build.sh` (only for the Docker invocation),
RM0376 (STM32L0x2 reference manual) for every register address and bit, the ARMv6-M Architecture Reference
Manual for the core registers and the BL encoding, and the FreeRTOS-Kernel V11.3.3 sources (the ARM_CM0 port's
handler names and weak functions). No ST or CMSIS header or SVD file was used; the register header is
hand-written. FreeRTOS and TinyUSB are credited in CREDITS.md.

Hybrid module: written from archived-docs/20261202/spec/hybrid.md (with eeprom.md, ec-scan.md, platform.md, tasks.md, keys.md,
indicators.md), this tree's own code, `cli/src/hfb.rs` and docs/cli.md, stable.md, CAUTION.md and the hardware log
for the container, RM0376 and the ARMv6-M ARM. The radio-link protocol was worked out by l3tnun (hhkb_hybrid, MIT)
and adapted by dmk; both are credited in CREDITS.md. The packer was written from the CLI's container checks, not
from dmk's packer.
