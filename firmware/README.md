# firmware/: the clean-room ikarosu firmware

The new firmware tree for the HHKB Professional HYBRID Type-S (JIS, STM32L072, Bank 2), written from the
behaviour specs in [docs/spec/](../docs/spec/README.md) (REENGINEER.md, Phase 3). It doesn't replace the
current build yet: `scripts/build.sh`, `recovery/` and `patches/` are untouched, and nothing here has been
flashed. Hardware rules (CLAUDE.md, CAUTION.md) apply before any image from this tree goes near a keyboard.

Step 1 (this state): the platform foundation. The image boots, sets up the clock tree, creates the three
tasks and queues, and idles. It has no USB, scan, keys, LEDs logic or EEPROM service yet.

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
| `platform/stm32l072_bank2.ld` | linker script: Bank 2 64 KiB, SRAM 20 KiB, 2 KiB main-stack reserve asserted |
| `core/FreeRTOSConfig.h` | RTOS configuration per tasks.md |
| `core/app.h` | the task/queue interface for the next modules |
| `core/tasks.c` | static task and queue storage, creation order, weak stub task bodies |
| `core/main.c` | platform init, LEDs off, tasks, scheduler |
| `core/rtos_hooks.c` | idle (WFI), stack overflow (reset), malloc-failed (counts) |
| `third_party/FreeRTOS-Kernel` | submodule, V11.3.3 (MIT); port `portable/GCC/ARM_CM0`, unmodified |
| `third_party/tinyusb` | submodule, 0.21.0 (MIT); not compiled yet |
| `tools/` | `fw_size.py` (budget lines), `check_ramcode.py` + `ramcode_allow.txt` (RAM-code rule), `elf32.py` |
| `tests/run_tests.py` | host tests (below) |
| `QUESTIONS.md` | spec gaps and the readings chosen |

## Build

```sh
git submodule update --init firmware/third_party/FreeRTOS-Kernel firmware/third_party/tinyusb
firmware/build.sh                          # main variant (report queue 12)
IKAROSU_VARIANT=recovery firmware/build.sh # recovery variant (report queue 16)
python3 firmware/tests/run_tests.py
```

`build.sh` runs CMake + Ninja in the `ikarosu-toolchain` Docker image (arm-none-eabi-gcc 14.2), mounting only
`firmware/`. Flags: `-mcpu=cortex-m0plus -mthumb -Os -ffunction-sections -fdata-sections -flto`, linked with
`-nostartfiles -nodefaultlibs --gc-sections` and libgcc. Outside LTO: `platform/ramfunc.c` (`.RamFunc`),
`platform/startup.c`, `platform/libc_min.c` and FreeRTOS's `portasm.c` (QUESTIONS.md 11). The version in the
identity string is the ikarosu checkout's commit date and short hash (`IKAROSU_VERSION` overrides it).

Output: `firmware/build/ikarosu-fw.elf`, `.bin`, `.map`. Every build prints:

```
RAM code: 2 functions (platform_reboot, platform_erase_bank2_vector_page), no calls into flash outside the allow-list
Bank 2: 4976 of 65536 bytes used, 60560 free
RAM: 6496 of 20480 bytes static (.data+RAM code 272, .bss 6224), main stack 13984 bytes (reserve 2048)
```

The build fails if the image exceeds Bank 2, if less than 2,048 B of RAM remain for the main stack, if the
identity string isn't there exactly once, or if RAM code calls flash code outside the allow-list. No `.hfb` is
packed (the packer belongs to the dmk tree; packing comes with the first flashable step).

## Tests

`tests/run_tests.py` runs on the host (no hardware):

- C tests with a register model (`tests/host_platform_test.c`, host `cc`): the SW6 debounce vectors and timing
  (settle >= 1 ms, spacing >= 2 ms, >= 20 ms in all, dip.md), HCLK from RCC for MSI/HSI16/PLL/HSE and AHB
  prescalers, µs-to-cycle rounding, the clock-tree register sequence from "Bank 1 left PLL on, HSI16 /4,
  AHB /2" (platform.md test vector 6, incl. CRS values `0x2022BB7F` / `0x00002060` and USB priority `0x80`),
  and the SW6 path end to end on the model: boot-flag byte, page erase, locks, reset (test vector 7).
- Image checks on `build/ikarosu-fw.elf/.bin`: vector table (SP, reset vector, packer rule, reserved slots 0,
  RTOS handlers, module slots, everything else the default handler), identity string, section placement
  against platform.md's memory map, the RAM-code rule, no heap.

## Implemented, stubbed, missing

Implemented: reset sequence, vector table, default handler (reset), clock tree, SW6 recovery, reboot,
EEPROM byte write, PD2 high, DIP pull-ups, every IRQ priority written at boot, LEDs off, FreeRTOS configuration,
task/queue creation in tasks.md order, RTOS hooks.

Stubbed (weak, replaced by the module that defines the strong symbol):

| Stub | Owner spec |
|---|---|
| `usb_task`, `key_task`, `scan_task`: block forever on their notification | usb.md, keys.md, ec-scan.md/hybrid.md |
| `usb_device_init`, `report_state_clear`: no-ops | usb.md, keys.md |
| `platform_matrix_hw_init`: no-op | ec-scan.md, calibration.md, eeprom.md |
| `EXTI4_15_IRQHandler`, `LPTIM1_IRQHandler`, `TIM2_IRQHandler`, `SPI1_IRQHandler`, `USB_IRQHandler`: aliases of the default handler (reset); the IRQs are never enabled | hybrid.md, ec-scan.md, usb.md |

Missing: the battery clock tree and core-clock switch (hybrid.md), E0 handoff (eeprom.md), everything
behind the stubs, `.hfb` packing.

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
