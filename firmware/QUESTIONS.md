# Questions from the clean-room implementation

Spec gaps hit while implementing `firmware/`, with the reading chosen until someone answers. Each choice is the
most conservative one available from the specs. Step 1 (platform foundation) by the platform implementer,
2026-12-01.

## Platform (platform.md, dip.md)

1. **Interrupts masked from the first instruction; Bank 1's interrupt state cleared.** platform.md's reset
   sequence doesn't mask interrupts, and its open question 5 asks whether Bank 1 leaves IRQs enabled. Chosen:
   the reset handler executes `cpsid i` first, and platform init (right after PD2) stops SysTick and clears
   every NVIC enable and pending bit plus pending SysTick/PendSV. Interrupts stay masked until the scheduler
   starts the first task (FreeRTOS's port unmasks there), which tasks.md already describes for the time after
   the first RTOS object exists. Any Bank 1 IRQ would otherwise land in the default handler, now a reset.
   Question: confirm this is acceptable (it changes nothing if Bank 1 leaves nothing enabled).

2. **CONTROL reset in the reset handler.** If Bank 1 jumped from thread mode on the process stack, setting SP
   would set PSP and FreeRTOS would start on the wrong stack. Chosen: `CONTROL = 0` (privileged, MSP) before
   SP is loaded with `0x20005000`. Not in the spec; no effect if Bank 1 jumps on the MSP.

3. **SW6 debounce clock.** dip.md allows "read which clock Bank 1 left from RCC" or "a timer on a clock the code
   selected". Chosen: HCLK computed from RCC_CR/CFGR/ICSCR (MSI range, HSI16 with or without /4, PLL from
   HSI16, AHB prescaler) and SysTick counting processor cycles. HSE, or a PLL fed by HSE, has no known frequency
   (the board's crystal, if any, isn't in the specs): it counts as 32 MHz, the maximum, so the delay can only be
   longer. Settle 2 ms (required >= 1 ms), spacing 2.5 ms before each of the 10 samples (required >= 2 ms): the
   margins cover oscillator tolerance (MSI's nominal frequency is the least accurate). Total about 27 ms.
   Question: does Bank 1 ever run from HSE? If so, what frequency?

4. **Data-EEPROM byte write error status.** platform.md 3.1 has no error check. `nvm_eeprom_write_byte` returns
   whether FLASH_SR shows an error, and the SW6 path ignores it (continues to the page erase) as the spec says.

5. **PD2 output speed** isn't specified. OSPEEDR is left as Bank 1 left it.

6. **DIP pins PA3-PA7 pull-ups**: dip.md says "once at boot, before any read" without a place in the platform
   order. Chosen: right after the clock tree, before the matrix hook and long before the USB task can answer
   `0x05`.

7. **IWDG** (platform.md open question 2): not refreshed anywhere yet. If the IWDG can be running at hand-over,
   the image resets within seconds; the specs say the reference relies on it not running.

8. **Vector table test vector 1** says indices 23, 29, 31, 41, 47 point at distinct handlers. Their modules
   don't exist yet: the slots point at weak aliases of the default handler (a reset), and none of these IRQs is
   enabled. The test accepts a weak alias and requires a distinct handler once a module defines it.

9. **"Hook table" in the Bank 2 layout** (platform.md, between read-only data and the `.data` image) is a
   reference-build structure. The new tree has no hook table; nothing is placed there.

## Build and licences

10. **No C library.** The image links with `-nostartfiles -nodefaultlibs`: `platform/libc_min.c` provides
    `memcpy`, `memmove`, `memset`, `memcmp`, `strlen`, and only libgcc (GCC's runtime, under the GCC Runtime
    Library Exception, which puts no notice requirement on binaries) is linked for compiler helpers such as
    division. Newlib's C library code is not linked (its licences aren't MIT). Question: is libgcc acceptable
    under REENGINEER.md's "MIT only: FreeRTOS and TinyUSB" goal? The alternative is our own `__aeabi_*` helpers.

11. **LTO exclusions beyond `.RamFunc`.** Besides `platform/ramfunc.c`, these are compiled without LTO:
    `platform/startup.c` (vector table, weak aliases, copy loops), `platform/libc_min.c` (so LTO can't drop or
    recurse the C library replacements) and FreeRTOS's `portable/GCC/ARM_CM0/portasm.c` (its naked assembly
    keeps literal pools next to the code only when compiled on its own; with LTO the assembler fails with
    "invalid offset, value too big").

12. **RAM-code check.** `scripts/check_ramfunc.py` was not read (clean-room rule). `tools/check_ramcode.py` is
    new: it decodes every Thumb BL in each RAM-resident function and scans its literal words for flash function
    addresses, against `tools/ramcode_allow.txt` (empty). It can't see addresses computed at run time.

## For the next modules

13. **TinyUSB's STM32 FS device driver includes ST's `stm32l0xx.h`** (`portable/st/stm32_fsdev/fsdev_stm32.h`
    with `CFG_TUSB_MCU = OPT_MCU_STM32L0`). ST's header can't be used. The USB implementer needs a small shim
    header of that name, written from `platform/stm32l072_regs.h`, that defines only the names the driver uses.
    Not done in this step (no USB code yet).

14. **TinyUSB's FreeRTOS OSAL** may create a mutex for the device stack; tasks.md turns mutexes off. The USB
    implementer should check which OSAL objects TinyUSB 0.21.0 creates with `CFG_TUSB_OS = OPT_OS_FREERTOS`
    and whether a custom OSAL (queue only) is needed.
