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

## Scan (ec-scan.md, calibration.md, eeprom.md settings record)

Step "scan" by the scan implementer, 2026-12-01. Numbered S1, S2, ... so parallel modules don't collide.

S1. **Battery ADC enable** (ec-scan.md open question 1): the reference's behaviour is kept: on battery the ADC
    is never enabled (AUTOFF = 1, ADEN = 0) and ADSTART is written anyway, which RM0376 doesn't allow. Building
    with `-DSCAN_BATTERY_ADEN=1` enables the ADC on battery instead (pass start and switch). Settle on hardware
    with every key on battery before the Hybrid flash step.

S2. **ADC regulator wait.** ec-scan.md says "at least 2 ms, measured with a timer"; the spec README's "Fixed"
    list says "the RM0376 time (about 20 µs)". Chosen: 2 ms, timed (SysTick before the scheduler, TIM2 after),
    which meets both as a minimum. Costs 2 ms at boot and per ADC recovery.

S3. **ADC_CCR.LFMEN on battery.** RM0376 asks for LFMEN when the ADC clock is below 3.5 MHz; the battery ADC
    clock is 1 MHz (PCLK/4 at 4 MHz). No spec mentions it, so it is not set. Check together with S1.

S4. **Default peak with a custom baseline.** calibration.md: an invalid stored peak gives 3170; eeprom.md:
    "baseline + 2370 (<= 4095, else 4000)". Chosen 3170 (calibration.md is explicit, and its "unreachable" note
    about 4000 only holds with 3170).

S5. **Settings byte 321 bit 4** ("EC debug", "mirror"): what the writer puts there isn't specified. Kept as
    loaded and written back unchanged (default 0). Byte 308 is written normalised to 0/1.

S6. **ADC timeouts outside a pass.** A timeout in the power-source switch (`scan_power_prepare_switch`,
    `scan_power_finish_switch`) or in `scan_sensor_off` marks the ADC for recovery before the next pass but is
    not a strike (strikes count passes). A timeout in the battery end-of-pass ADDIS ends the pass after its
    cells were decided: those decisions stand and are published, and it counts as a strike. A wake-probe pass
    counts like any pass.

S7. **1 ms bound before the scan timer runs.** The 1 ms waits use TIM2's 4 MHz count. Before the scan task has
    set TIM2 up (boot) they are bounded by a poll count (core clock / 8000 polls, >= 1 ms at >= 8 cycles per
    poll). In practice only the init polls run then, which keep their ~100,000-poll bound.

S8. **"Timer stopped" (power-off, sleep, USB power saving)** is read as: CC1 interrupt off, NVIC disabled and
    pending cleared; the 16-bit counter keeps counting (it times the ADC waits and keeps the period grid). In STOP
    mode the clock stops anyway. `scan_timer_rearm` restarts it if the hybrid module cleared CEN.

S9. **PD2 low at every pass start** is done as specified. The first pass comes after `scan_hook_task_start`
    (where the hybrid module sets up the radio SPI link), as in the reference. Until a hybrid module exists, PD2
    goes low at the first pass with no SPI link behind it (hybrid.md question 1: meaning of PD2).

S10. **Recovery-variant USB power saving** needs the USB state ("not mounted, or suspended without remote wakeup
    armed") and the output (Bluetooth or not): weak hooks `scan_hook_usb_idle` (USB module) and
    `scan_hook_output_bluetooth` (hybrid module), both false by default, so the recovery variant never pauses
    the scan until the USB module defines the first.

S11. **Factory table reads** happen at each key's 16th valid sample, from the RAM-resident decision code (a data
    load, no call into flash), during the next cell's discharge with interrupts on. A data-EEPROM write in
    progress only stalls that read, i.e. lengthens a discharge (a minimum).

S12. **Settings record writer** (main variant, 500 ms deferred, word writes in the USB task) is not implemented
    here: `settings_record_build`, `settings_record_writable` and `settings_record_set_last_profile` are the
    pieces for the module that owns it (hybrid/USB). The snapshot under a critical section is the writer's.

S13. **Scan rate index 0 = 20 ms** (divider 2) and honouring stored scan rate / oversampling from an old record
    are kept for equivalence (ec-scan.md questions 5 and 6, "Later").

## keys/usb/vial (keys.md, usb.md, vial.md, indicators.md, eeprom.md keymap and tide slots)

By the keys/USB/Vial implementer, 2026-12-01. Items 13 and 14 above are answered by K1 and K2.

K1. **ST's device header (item 13).** `usb/stm32l0xx.h` is a hand-written stand-in built on
    `platform/stm32l072_regs.h` and `cm0plus.h`: `USB_PMAADDR`, `IRQn_Type`/`USB_IRQn`, `NVIC_EnableIRQ`/
    `NVIC_DisableIRQ`, `__DSB`/`__ISB`; `USB_BASE` and `USB_BCDR_DPPU` come from the register header. Nothing else
    is needed by TinyUSB 0.21.0's FSDEV driver for `OPT_MCU_STM32L0`.

K2. **TinyUSB without FreeRTOS objects (item 14).** `CFG_TUSB_OS = OPT_OS_NONE`. Only the USB task calls the
    device stack (tasks.md ownership), so the stack's event queue only needs the interrupt-vs-task guard, which
    OS_NONE does by masking the USB IRQ in the NVIC; no mutex, semaphore or queue is created. TinyUSB's own HID
    class is not used (`CFG_TUD_HID 0`): `usb/hid_class.c` is ours, because usb.md needs GET_REPORT contents, the
    Vial OUT hold-off and per-interface readiness, which TinyUSB's class doesn't do.

K3. **Unit identity for the PFU 0x02 reply and the manifest.** The recovery build bound each image to one unit
    (type, revision, serial from `local/<unit>.json`). `usb/module.cmake` takes them as CMake cache variables
    `IKAROSU_UNIT_TYPE`, `IKAROSU_UNIT_REVISION`, `IKAROSU_UNIT_SERIAL` (default empty) into a generated
    `build/generated/ikarosu_unit.h`. `firmware/build.sh` doesn't pass them yet, so the 0x02 reply is blank and
    `tools/kbid.py --check` / the PFU tool will not recognise the unit. **Needed before any flash:** build.sh must
    read the unit file and pass `-DIKAROSU_UNIT_*` (never commit the generated header). The USB identity override
    (usb.md 2) is the same mechanism: `-DIKAROSU_HID_VID/PID/BCD/COUNTRY/MANUFACTURER/PRODUCT` (all or none).

K4. **Vial unlock race (fix, our own code).** In `ikarosu_vial.c` the chord's grant could fire inside the
    presence request made by Vial's unlock poll (presence_request polls first): the hook unlocked Vial, and then
    the request was recorded as pending again, so a stray "Vial" request stayed pending for 15 s and the next
    critical write became a conflict. Reached when the 2 s mark falls between the last LED refresh and Vial's
    poll. Now the gate polls the chord before it asks (`presence_poll_now`). Equivalence vectors are unchanged
    (vial.md 11's unlock sequence needs this to pass when the poll comes before a refresh). Confirm as a
    deliberate difference.

K5. **Chord completion needs a poll while the chord is held.** As in the reference, the 2 s are noticed only at a
    key edge or an LED refresh; releasing the chord first (before any poll after 2 s) grants nothing. The key task
    refreshes at every loop start and at least every 250 ms, so in practice a hold of 2.25 s always works.

K6. **Keymap save start.** eeprom.md lists 317 steps after the target is chosen; here the pass that picks the
    target also runs step 0. When step 0's word is already 0 (a blank slot) it is skipped (common writer, skip
    equal), so the first word actually written is the magic; the slot is still uncommitted throughout.

K7. **Mid-save change.** At step 316 a mismatch makes a save pending at once (eeprom.md), and the Vial change
    also restarted the 500 ms timer, so a second save can follow; both carry the latest RAM. A change to a word
    already written (re-hash still matches the start checksum) commits the older image, and the timer's save
    then writes the change: no change is lost.

K8. **Settings record.** `keys/settings_needs.h` declares what keys/usb need: `settings_led_mode(i)`,
    `settings_power_saving()` and `settings_save_service(now)`. `keys/settings_weak.c` reads scan's `g_settings`
    when `settings_record.h` is in the build (`__has_include` + a weak reference), else returns the defaults.
    The record **save** (main, 500 ms after a change, 84 words with 1 ms between written words, eeprom.md) is not
    written yet: the USB task calls the weak `settings_save_service(now)` each pass (main only); its owner (hybrid,
    which makes the only runtime change, or the main thread) defines it with `settings_record_build`,
    `settings_record_writable` and `eeprom_word_write` (`usb/eeprom_word.h`). The 1 ms delay between words means
    the writer can't run inline in one USB pass: one word per pass (passes are <= 2 ms apart) meets it.

K9. **E0 reset path.** The handoff masks interrupts, writes the three words with the stock sequence (no error
    check) and resets with `platform_reset()` (flash code). Bank 2 is not erased and program memory is never
    unlocked (host test checks PRGKEYR/PROG/ERASE stay untouched).

K10. **LED decisions under a critical section.** Both the key task and the USB task (mount, resume, suspend, host
    LED report) refresh the LEDs; the decision and the two pin writes run in one critical section so the last
    writer is always right. The hybrid override (`output_led_override`) therefore runs with interrupts masked: it
    must only decide, not wait.

K11. **Host LED report before mount / Caps Lock at boot.** Caps Lock starts off and is never cleared
    (indicators.md 3); no change.

K12. **GET_REPORT on interface 0 in report protocol (main).** usb.md 6 says interface 0 answers the boot report
    whatever the protocol; done so. Interface 1 ID 2 answers the NKRO report in both variants.

K13. **Scan task wake on resume.** usb.md 10 "wake the matrix task": `xTaskNotifyGive(scan_task_handle)`
    (scan.h also offers `scan_request_pass()`, which does the same). `scan_hook_usb_idle` (scan.h) is defined by
    usb/usb_task.c: not mounted, or suspended without remote wakeup armed.

K14. **Default unit identity in tests.** Host tests use type PD-KB820BS, revision A7, no serial (the openhhkb
    capture's unit), as recovery/tests did.

K15. **`firmware/tests/test_kuv.py`** is a separate runner (keys/usb/vial); `tests/run_tests.py` was not edited.
    Hook it in (one call) when convenient.
