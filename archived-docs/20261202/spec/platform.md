> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Platform: reset, clocks, memory map, vector table, RAM code, resets into Bank 1

Spec for the clean-room rewrite (REENGINEER.md, Phase 2). Behaviour only. Register and bit names are RM0376's;
addresses are the STM32L072RB's. The reference is tag `ref-dmk-6cdd1ce` (main variant; its Bank 2 image is
byte-identical to `local/reference/ref-dmk-6cdd1ce/ikarosu-main-*-bank2.bin`). Values marked *(ELF)* were read
from the reference ELF, not from source.

Related specs: [tasks.md](tasks.md) (who runs what after the scheduler starts), [dip.md](dip.md) (SW6),
[eeprom.md](eeprom.md) (the words written on the way to Bank 1), hybrid.md (battery clock tree, STOP, the
Bluetooth module's lines), ec-scan.md (TIM2, ADC), usb.md (descriptors, TinyUSB).

## Purpose

Bring the MCU from Bank 1's hand-over to a running scheduler on a known clock tree; lay out flash and RAM so
that PFU's updater (Bank 1) accepts and starts the image; provide the two ways back into Bank 1 (plain reset,
and the SW6 vector-page erase).

## The boot chain (context, not implemented by us)

- The MCU always boots from `0x08000000`: Bank 1, PFU's updater (B2.26). ikarosu never writes Bank 1, option
  bytes or read protection.
- Bank 1 starts Bank 2 (`0x08010000`) when the EEPROM boot flag at `0x08080360` says Bank 2 is valid and Bank 2's
  vector table looks valid (first word = initial SP, second = reset vector). Bank 1 stays in its updater when the
  flag is cleared or Bank 2's first page is erased ([eeprom.md](eeprom.md), [dip.md](dip.md)).
- The `.hfb` packer that `scripts/build.sh` runs refuses an image whose first word is not
  in `(0x20000000, 0x20005000]` and 8-aligned, or whose reset vector is not Thumb (bit 0 set) inside the image
  at or above `0x08010008`. It pads the image to 64 KiB with `0xFF`.
- Bank 1 jumps with its own clock tree, NVIC state, GPIO modes and EXTI configuration still in place. The
  platform must not assume reset values for anything Bank 1 may have touched (RCC, FLASH_ACR, PWR_CR, NVIC,
  GPIO, EXTI, SYSCFG). Interrupts may be enabled at entry.

## Inputs and outputs

| Input | Use |
|---|---|
| PC4 (SW6), read before anything else | stay or go back to Bank 1 ([dip.md](dip.md)) |
| Data EEPROM | settings record read during platform init ([eeprom.md](eeprom.md)) |

| Output | Effect |
|---|---|
| PD2 driven HIGH as early as possible | a line to the Bluetooth module; held HIGH until the Hybrid module has its SPI slave ready, then driven LOW (hybrid.md) |
| Clock tree: SYSCLK 32 MHz from PLL, HSI48 + CRS for USB | everything else |
| SCB_VTOR = `0x08010000` | our vector table |
| Image identity string in read-only data | read by the ikarosu CLI from the `.hfb` |

## Reset sequence (before `main`)

1. Load SP with the top of RAM, `0x20005000` (this is also vector-table word 0).
2. Set SCB_VTOR to `0x08010000`. Nothing else in the clock or power setup happens here.
3. Copy the initialised-data image (which includes the RAM-resident code, below) from flash to the start of RAM,
   then zero the zero-initialised region. Word-sized copies; both regions are 4-byte aligned and padded.
4. No C++ constructors or init arrays exist; nothing runs between zeroing and `main`.
5. Enter `main`. Returning from it is impossible (loop forever).

The core-clock variable used for software delays holds 2,097,152 (MSI reset value) until step 6 of the clock
setup sets it to 32,000,000 *(ELF)*. Any delay computed before that is calibrated for 2.1 MHz regardless of the
real clock Bank 1 left.

## Platform init, in order (first thing `main` does)

1. **Keep the image identity string referenced** so the linker keeps it (see "Image identity").
2. **SW6 check** ([dip.md](dip.md)): enable GPIOA/GPIOC clocks (RCC_IOPENR GPIOAEN, GPIOCEN), PC4 input with
   pull-up, settle, sample ten times; if SW6 is stably ON, go back to Bank 1 (below). This runs at whatever clock
   Bank 1 left, before any other platform change.
3. **PD2 HIGH** (Hybrid only, i.e. always for ikarosu): enable GPIOD clock and read RCC_IOPENR back once so the
   enable has taken effect; write BSRR to set PD2 *before* switching it to output; output type push-pull, no
   pull; then MODER = general-purpose output. The line must never glitch LOW during init.
4. **Clock tree** (next section).
5. **Matrix hardware init**: GPIO for rows, demux, analog controls, sensor power; ADC regulator, calibration and
   enable; then the settings record and calibration tables are loaded from EEPROM and the per-key thresholds
   derived. Details: ec-scan.md, calibration.md, [eeprom.md](eeprom.md). This happens **before** the scheduler
   starts, so the record is read exactly once per boot, from the main stack.

Then `main` continues with LEDs, USB, queues, tasks and the scheduler ([tasks.md](tasks.md)).

## Clock tree

### USB-powered tree (the boot tree)

Exact order. Each "wait" polls the named flag with no timeout (the reference never times out; see edge cases).

1. RCC_CR.HSION = 1; wait RCC_CR.HSIRDY = 1.
2. RCC_CFGR.SW = HSI16 (01); wait RCC_CFGR.SWS = HSI16. (Bank 1 may have left the PLL as system clock.)
3. RCC_CR.PLLON = 0; wait RCC_CR.PLLRDY = 0.
4. RCC_CR.HSIDIVEN = 0; wait RCC_CR.HSIDIVF = 0. (The battery tree and Bank 1 may leave HSI16 divided by 4.)
5. RCC_CFGR.HPRE, PPRE1, PPRE2 = 0 (AHB, APB1, APB2 undivided).
6. RCC_APB2ENR.SYSCFGEN = 1; SYSCFG_CFGR3.ENREF_HSI48 = 1. Must be set explicitly: the wake path can arrive with
   it cleared, and HSI48 then never reports ready.
7. RCC_CRRCR.HSI48ON = 1; wait RCC_CRRCR.HSI48RDY = 1.
8. RCC_CCIPR.HSI48SEL = 1 (USB and RNG clocked from the HSI48 RC oscillator).
9. RCC_APB1ENR.CRSEN = 1 and USBEN = 1.
10. CRS: CRS_CR = TRIM 32 (all other bits 0); CRS_CFGR = RELOAD 47,999, FELIM 34, SYNCSRC = USB SOF (10b),
    SYNCDIV = ÷1, SYNCPOL = rising; then CRS_CR.AUTOTRIMEN = 1 and CEN = 1. No CRS interrupt is enabled (the
    SOF-lock feature that uses it is off in ikarosu).
11. NVIC priority of the USB interrupt = 2 (of 0–3; register value `0x80`). Not enabled here.
12. RCC_APB1ENR.PWREN = 1; PWR_CR.VOS = range 1 (01, 1.8 V) leaving other PWR_CR bits; wait PWR_CSR.VOSF = 0.
13. FLASH_ACR.LATENCY = 1 and FLASH_ACR.PRFTEN = 1 (set together, other bits untouched); wait until LATENCY
    reads 1. Prefetch is required at one wait state: sequential fetches otherwise pay the wait state on every line.
14. RCC_CFGR: PLLSRC = HSI16, PLLMUL = ×4, PLLDIV = ÷2 (16 × 4 / 2 = 32 MHz; VCO 64 MHz).
15. RCC_CR.PLLON = 1; wait PLLRDY = 1.
16. RCC_CFGR.SW = PLL; wait SWS = PLL.
17. Core-clock variable = 32,000,000.

Result: SYSCLK = HCLK = PCLK1 = PCLK2 = 32 MHz; HSI16 on; MSI left as Bank 1 left it (on, normally);
HSI48 48 MHz trimmed by CRS from USB SOF (1 kHz, 48,000 HSI48 cycles per SOF).

### Battery tree (owned by the scan task)

On battery power the scan task switches to SYSCLK = 4 MHz (HSI16 ÷ 4 via HSIDIVEN, × 4, ÷ 4), flash latency 0,
MSI off, and back to the tree above when USB power returns. USB, CRS and HSI48 are shut down by the USB task
while on battery and brought back only once the core clock is 32 MHz again. Every switch is one interrupt-masked
critical section that also rescales TIM2, the ADC clock mode and SysTick. Sequence and ownership: hybrid.md and
[tasks.md](tasks.md).

### SysTick

- Clock source: processor clock (SYST_CSR.CLKSOURCE = 1), TICKINT = 1, ENABLE = 1.
- Reload: HCLK / 1000 − 1 = 31,999 at 32 MHz (3,999 at 4 MHz): a 1 kHz tick. Started by the scheduler.
- On every core-clock change: in the same critical section, SysTick is stopped, reload rewritten for the new
  HCLK, current value cleared, restarted; the tickless-idle limits are recomputed too. Tick count is not adjusted
  (a switch loses at most the partial tick in progress).
- SysTick and PendSV priority: lowest (SHPR3 bytes written `0xFF`, effective 3). SVC is used once to start the
  first task.
- Tickless idle is on: when all tasks block for at least 2 ticks, the idle task stops SysTick, reloads it for
  the whole expected idle time (at most floor((2^24 − 1) / (HCLK/1000)) ticks: 524 at 32 MHz, 4,194 at 4 MHz),
  executes WFI (Sleep mode, not STOP), then restores the tick count from what elapsed. Otherwise the idle task
  executes WFI once per pass. STOP mode is entered only by the Hybrid's off path (hybrid.md).

### Watchdog

The firmware never starts the IWDG. It refreshes it (IWDG_KR = `0xAAAA`) only inside the Hybrid's battery STOP
and power-off loops (hybrid.md). In normal operation no refresh happens, so the IWDG must not be running when
Bank 1 hands over (it is not, or every reference image would reset within seconds). See open questions.

## Memory map and section placement

| Region | Range | Notes |
|---|---|---|
| Flash Bank 1 | `0x08000000`–`0x0800FFFF` | PFU's updater. Never written. |
| Flash Bank 2 | `0x08010000`–`0x0801FFFF` (64 KiB) | ours. Pages are 128 B. |
| Data EEPROM | `0x08080000`–`0x080817FF` (6 KiB) | [eeprom.md](eeprom.md). No linker sections are placed here. |
| SRAM | `0x20000000`–`0x20004FFF` (20 KiB) | |

Bank 2 image, in this order (reference main *(ELF)*; recovery in brackets):

| Content | Start | Size |
|---|---|---|
| Vector table, 48 words | `0x08010000` | 192 B |
| Code | `0x080100C0` | 41,664 B [32,040 B] |
| Read-only data (descriptors, tables, strings, the manifest, the identity string) | `0x0801A380` | 3,484 B [1,568 B] |
| Hook table (constant, 4-byte aligned) | `0x0801B11C` | 288 B [240 B] |
| Initial values of RAM data, incl. RAM code | `0x0801B23C` [`0x080184F8`] | 3,504 B [3,488 B] |
| End of image (`.bin` length) | `0x0801BFEC` | 49,132 B [37,528 B] |

The image must end below `0x08020000` (build fails otherwise; `scripts/build.sh` warns under 2,048 B free).
Nothing is placed after the image; the packer fills the rest of Bank 2 with `0xFF`.

RAM (reference main *(ELF)*; recovery in brackets):

| Content | Range | Size |
|---|---|---|
| Initialised data + RAM code (copied at reset) | `0x20000000`–`0x20000DAF` | 3,504 B [3,488 B] |
| Zero-initialised data (all task stacks, TCBs, queues, buffers: [tasks.md](tasks.md)) | `0x20000DB0`–`0x2000415F` [`0x20000DA0`–`0x20003A8B`] | 13,232 B [11,500 B] |
| Main stack (MSP) | from `0x20005000` down to the end of zeroed data | 3,744 B [5,492 B] |

- The link must fail unless at least 2,048 B remain between the end of zeroed data and the top of RAM (the MSP
  reserve). No heap: the RTOS heap and the C library heap are both absent; every object is static.
- The MSP is never reset when the scheduler starts (Cortex-M0+ port behaviour): `main`'s frame stays at the top
  of the MSP and interrupt handlers nest below it. Worst case on the MSP: [tasks.md](tasks.md).
- Initialised RAM data must be 4-byte aligned at both ends (word copy).

### RAM-resident code

Some code runs from SRAM, copied from flash with the initialised data:

| Routine (by role) | Size *(ELF)* | Why in RAM |
|---|---|---|
| The EC scan routine and its per-key decision helpers (rapid trigger, normalisation, cached thresholds) | 2,272 + 808 B | keeps scanning at full rate while flash fetches stall during data-EEPROM programming; deterministic timing |
| The scan's constant tables (populated-position mask 15 B, row pin table 10 B) | 25 B | read every scan without flash wait states |
| Bank 2 vector-page erase (SW6) | 244 B | cannot execute from the flash page/bank being erased |
| "Bootloader jump" (mask interrupts, system reset) | 28 B | works even while flash is busy |

Rule (enforced by `scripts/check_ramfunc.py` on the reference): RAM code may call flash code only through a fixed
allow-list of per-scan or calibration-only helpers (scan ADC prepare/idle, scan-config and calibration accessors,
key-index lookup, ikarosu's factory-threshold sample and lookup). Calls from RAM to flash need long calls or
veneers (Bank 2 is ~384 MiB from SRAM, far outside BL's ±16 MiB reach: call through a register). The new
implementation needs an equivalent check.

## Vector table

48 words at `0x08010000` (16 system + 32 IRQ). Word 0 = `0x20005000`. Handlers used *(ELF)*:

| Index | Exception / IRQ | Handler role |
|---|---|---|
| 1 | Reset | reset sequence above |
| 11 | SVCall | RTOS: start first task |
| 14 | PendSV | RTOS: context switch |
| 15 | SysTick | RTOS tick |
| 23 | IRQ 7 EXTI4_15 | Hybrid wake lines (EXTI5 = PC5, EXTI13 = PC13): notify the scan task (hybrid.md) |
| 29 | IRQ 13 LPTIM1 | clear ARRM flag only (STOP wake timer, hybrid.md) |
| 31 | IRQ 15 TIM2 | scan period compare: notify the scan task (ec-scan.md) |
| 41 | IRQ 25 SPI1 | Bluetooth module link, byte-wise (hybrid.md) |
| 47 | IRQ 31 USB | TinyUSB device interrupt |

All other entries, including NMI and HardFault, point at one default handler. It requests a system reset
(SCB_AIRCR.SYSRESETREQ, as in "Ways back into Bank 1"); after the reset Bank 1 runs first and starts us again.
Deliberate difference from the reference: its default handler loops forever with interrupts as they were (no
reset, no LED), so a fault left the keyboard dead until power was removed. Reserved slots (4–10, 12–13, IRQ 19,
IRQ 30) are 0.

## Ways back into Bank 1

Both end in a system reset (SCB_AIRCR.SYSRESETREQ, i.e. NVIC system reset). After any reset Bank 1 runs first.

1. **Reboot ("bootloader jump")**: from RAM, mask interrupts (PRIMASK), system reset. The boot flag is untouched,
   so Bank 1 starts Bank 2 again: in effect a reboot. Reached from the VIA "bootloader jump" command and the
   bootloader keycode (vial.md, keys.md decide whether these are reachable). There is no ROM-DFU entry.
2. **Updater entry over the PFU channel (E0)**: three EEPROM words then reset; Bank 2 is not erased
   ([eeprom.md](eeprom.md), usb.md).
3. **SW6 vector-page erase** (both variants), in order:
   1. EEPROM byte `0x08080360` := `0x00` (single byte write: unlock PECR with PEKEY1 `0x89ABCDEF`, PEKEY2
      `0x02030405` if PELOCK; wait PELOCK = 0; wait FLASH_SR.BSY = 0; write the byte; wait BSY = 0; set PELOCK).
      The Classic-only words `0x08080348` and `0x08080370` are not touched.
   2. From RAM, interrupts masked (PRIMASK), no return:
      1. If PECR.PELOCK: PEKEYR ← `0x89ABCDEF`, `0x02030405`; wait PELOCK = 0.
      2. If PECR.PRGLOCK: PRGKEYR ← `0x8C9DAEBF`, `0x13141516`; wait PRGLOCK = 0.
      3. Wait FLASH_SR.BSY = 0. Clear EOP, WRPERR, PGAERR, SIZERR, OPTVERR, RDERR, FWWERR, NOTZEROERR (write 1s).
      4. PECR.ERASE = 1 and PECR.PROG = 1; write the word `0x00000000` to `0x08010000` (page erase of the
         128-byte page `0x08010000`–`0x0801007F`); wait BSY = 0.
      5. Read FLASH_SR once. If any of WRPERR, PGAERR, SIZERR, NOTZEROERR, FWWERR: store it in a RAM diagnostic
         word and write it back to clear. If EOP: clear EOP.
      6. PECR.ERASE = 0, PROG = 0; PECR.PRGLOCK = 1; PECR.PELOCK = 1.
      7. Verify all 32 words of the page read `0x00000000` (erased flash reads 0 on the L0); on mismatch set bit
         31 of the diagnostic word. Continue either way: the cleared boot flag is the fallback.
      8. System reset; loop forever if it returns.
   Result: Bank 1 sees SP = 0 / reset vector = 0 and stays in its updater until a new Bank 2 is installed.

## Resets the platform must provide (callers elsewhere)

| Cause | Spec |
|---|---|
| SW6 at boot | above, [dip.md](dip.md) |
| E0 handoff | [eeprom.md](eeprom.md), usb.md |
| VIA bootloader jump / bootloader keycode | above, vial.md |
| RTOS stack-overflow detection, RTOS assert, failed object creation at startup | [tasks.md](tasks.md) |
| HardFault, NMI, any unexpected interrupt | above ("Vector table") |
| Bluetooth module unresponsive; USB inserted while off; off-path button/USB events | hybrid.md |

## Image identity

A NUL-terminated ASCII string in read-only data, kept even though no firmware code reads it:
`IKAROSU|AHJX01|<version>|END` (decided 2026-12-01). Deliberate difference from the reference, which holds
`DMKHHKB1|AHJX01|26.11.30-dev|END` *(ELF)*; the CLI accepts both prefixes, because production keyboards run
reference-era images. The string must occur exactly once in the image. `<version>` is
`x.y.z-<7 hex commit>`: the semantic version in `firmware/VERSION` (bumped by hand per release; 1.0.0 from
2026-12-02) and the short hash of the ikarosu checkout, or `x.y.z-dev` when no commit is known. The PFU keymap
tool's splash (GetKeymap) shows the `x.y.z` part on the number row; the PFU app version stays A2.00. The ikarosu CLI (`cli/src/hfb.rs`) finds `IKAROSU|` or `DMKHHKB1|`, reads up to `|END`, and takes the
part after the last `-` of the second field as the build commit when it is ≥ 7 hex digits. `AHJX01` is the
HHKB Professional HYBRID JIS model ID. The 63-byte `IKAROSU-MANIFEST` record (ours) is specified with the USB
identity (usb.md).

## State and lifetime

| State | Where | Lifetime |
|---|---|---|
| Core-clock value (Hz) | RAM | set at clock setup and on every battery/USB switch |
| SW6 diagnostic word | RAM | written only on the SW6 path, lost at the reset that follows (debugger only) |
| Clock tree, VOS, flash latency | registers | until the next switch or reset |

Nothing in this spec is stored in EEPROM except the SW6 byte.

## Timing and priorities

- Everything here runs before the scheduler, single-threaded. Clock setup polls without timeouts.
- SW6 debounce timing: [dip.md](dip.md).
- NVIC priorities (2 bits, 0 = highest): USB 2; TIM2 3; EXTI4_15 3; SPI1 0; LPTIM1 3; SysTick and PendSV 3.
  Every IRQ the firmware enables gets its priority written explicitly before it is enabled. Deliberate
  difference from the reference: it never writes the SPI1 and LPTIM1 priorities, so they run at the reset value
  0 or whatever Bank 1 left (hybrid.md gives the SPI1 and LPTIM1 reasons).
  The Cortex-M0+ RTOS port masks all interrupts (PRIMASK) in critical sections, so any priority may call the
  RTOS's from-ISR functions.

## Edge cases and failure handling

- A clock-ready flag that never sets (HSI16, HSI48, PLL, VOSF) hangs boot with PD2 HIGH and USB not connected.
  The reference accepts this. The HSI48 case was real (ENREF_HSI48 cleared by the wake path) and is prevented
  by step 6.
- Switching to HSI16 before touching the PLL is mandatory: Bank 1 may run from the PLL.
- VOS is raised while running from HSI16 (16 MHz, valid in every range); latency is raised before the PLL.
- Any fault (HardFault, NMI) or an unexpected interrupt resets the MCU (see "Vector table"). A fault that
  repeats at every boot therefore gives a reset loop through Bank 1 instead of a hang. (The reference hangs:
  with USB the host sees a stalled device; on battery the keyboard looks dead until the batteries are removed.)
- SW6 erase errors are not fatal: the cleared EEPROM boot flag alone keeps Bank 1 in its updater.

## What is ikarosu-specific

- The SW6 path always goes back to Bank 1 (it is also dmk's default); SW6 no longer selects power saving.
- RAM-code rule and its allow-list (ikarosu's size audit): calls into flash from the scanner are limited.
- No C runtime start files; no constructors; no heap at all.
- The identity string is read by ikarosu's CLI; the manifest record is ikarosu's.
- Recovery variant: same platform behaviour; only sizes differ (tables above).

## Test vectors

Host-checkable against a built image (no hardware):

1. Vector table: words 0–1 of the `.bin` are `0x20005000` and an odd address inside the image; words at indices
   23, 29, 31, 41, 47 point at distinct handlers; every other non-zero entry points at one shared handler.
   Reference main: `00 50 00 20 05 9C 01 08` (SP `0x20005000`, reset `0x08019C05`).
2. The packer's acceptance rule (above) passes for the `.bin`.
3. The `.bin` contains exactly one `IKAROSU|AHJX01|`, no `DMKHHKB1|`, and the string ends with `|END` + NUL within 64 bytes.
4. Image length ≤ 65,536; RAM end of zeroed data ≤ `0x20005000 − 2048`.
5. Disassembly check: no RAM routine calls a flash routine outside the allow-list.
6. Register-sequence test (host model of RCC/PWR/FLASH): starting from "Bank 1 left PLL on as SYSCLK with
   HSIDIVEN = 1 and AHB ÷ 2", the sequence ends with SW = PLL, PLLMUL ×4, PLLDIV ÷2, PLLSRC HSI16, HPRE/PPRE = 0,
   VOS = 01, LATENCY = 1, PRFTEN = 1, HSI48ON = 1, HSI48SEL = 1, CRS_CFGR = RELOAD 47,999 | FELIM 34 | SYNCSRC 10b
   (value `0x2022BB7F`), CRS_CR = TRIM 32 | AUTOTRIMEN | CEN (value `0x00002060`).
7. SW6 page erase on a flash model: PECR ends with PELOCK and PRGLOCK set, ERASE/PROG clear; page reads 0.

## Open questions

1. Bank 1's exact acceptance test for Bank 2 (boot-flag value at `0x08080360`: byte or word, `0x01` or non-zero;
   vector checks; CRC tag at `0x08080370`?). Known only from behaviour.
2. Is the IWDG ever running at hand-over (option byte IWDG_SW, or Bank 1 starting it)? The reference relies on
   "no". If it can be, the new firmware must refresh it.
3. Settled (2026-12-01): the marker is `IKAROSU|`; the CLI accepts both (Image identity).
4. MSI is left running on USB power (the battery switch turns it off, the USB switch never turns it back on).
   Harmless, but worth an explicit decision.
5. Bank 1 may hand over with interrupts enabled and with some of its own IRQs still enabled in the NVIC. The
   reference neither masks interrupts at reset nor clears Bank 1's NVIC enables, so such an IRQ would land in
   the default handler (now a reset). Which IRQs, if any, does Bank 1 leave enabled? If any, the rewrite should
   clear all NVIC enables and pending bits at reset.
6. Settled (2026-12-01): clock-ready waits (HSI16, HSI48, PLL, VOSF) keep no timeout. The oscillators are internal
   and essentially always start; a reset would only repeat the wait through Bank 1. A fallback is on the Later list.
