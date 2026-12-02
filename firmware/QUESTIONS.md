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
    **Done** in hybrid/settings_writer.c (H8).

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
    **Done:** `IKAROSU_UNIT=local/<unit>.json firmware/build.sh` (H15).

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
    **Done** by the hybrid module (hybrid_task.c defines `settings_save_service`, main only; H8).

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

## hybrid (hybrid.md; eeprom.md settings-record save; K3 unit identity; .hfb packing)

By the hybrid implementer, 2026-12-01. Numbered H1, H2, ...

H1. **Who runs the power-off procedure.** hybrid.md 8.3 lets the key task and the matrix task both run it. Here the
    key task (0x7E0B, 0x7E0C without matrix wake) only claims it atomically (orange LED on at once); the scan task
    carries it out at its next pass (<= 1.25 ms on USB power, <= 11 ms on battery). Only the scan task ever waits on
    the link for long, and the matrix stops scanning during the procedure. Profile requests and the output toggle
    (with its 40 ms drain) run in the caller's task, as specified.

H2. **Attention pulse** (hybrid.md 15 Q8/Q9): a true 500 µs, timed by TIM2's 4 MHz count (2,001 counts), at either
    core clock (deliberate difference, as the spec says). Still a busy wait in the calling task (Q9 kept as is), but
    outside any critical section: the rate-limit decision is taken under PRIMASK, so two tasks never pulse inside the
    5 ms / 100 ms limit, and the SPI interrupt stays free to answer the poll the pulse provokes.

H3. **Clock switch sequence.** Own code (hybrid_hw.c), not `platform_clock_init_usb_tree()`, which would also start
    HSI48, CRS and the USB clock that the USB task owns on the way back. Order, in one PRIMASK section with the scan
    module's prepare/finish hooks: flash latency 1, HSI16 on, SYSCLK = HSI16, PLL off, HSI16 /4 on (battery) or off
    (USB), PLL x4 /4 (4 MHz, VCO 16 MHz) or x4 /2 (32 MHz), PLL on, SYSCLK = PLL; on battery then latency 0 and MSI
    off; `platform_core_clock_hz`, `vPortSetupTimerInterrupt()`. VOS stays range 1 (no spec asks for a change).
    Check on hardware: USB re-enumerates after battery -> USB.

H4. **Pins the spec leaves open:** the SPI1 pins' pull-up/down are left as found; PC13 is set to input mode (its
    pull untouched: "no pull set by firmware"; GPIOC resets to analog, which reads 0 = USB); PB6 low speed.

H5. **STOP wake clock.** RCC_CFGR.STOPWUCK = 1 before STOP so the MCU wakes on HSI16 (hybrid.md 9.1 step 7 "run from
    HSI16"; RM0376 would wake on MSI otherwise, which step 7 just turned off). The saved CFGR is restored at exit.

H6. **STOP hold timing** (9.3): after a wake with the button down, the loop polls LPTIM1_CNT (read twice until
    equal, asynchronous clock) without entering STOP until the button is released or the orange warning ends; then
    STOP cycles again (also while waiting for the release after the warning). Tick deltas are taken modulo 501.
    The same state machine as soft-OFF (`hyb_offbtn_*`) with 289 / 2890 / 867 ticks.

H7. **Soft-OFF -> unplug -> STOP:** the scan task waits 10 ms before STOP so the USB task tears its stack down
    first (usb.md 9.3); STOP still turns USB off itself (9.1 step 6) if the USB clock is on. After a STOP wake the
    USB task's teardown runs with USB/CRS clocks already gated (writes ignored by the hardware). Check on hardware.

H8. **Settings writer details.** The 1 ms after each written word is enforced as >= 2 ticks between written words,
    one word per USB pass; equal words are skipped without delay. A failed word write (error flags) leaves the word
    as the hardware left it and retries 500 ms later. Gap: if a failure or power loss ever damages word 1 (the
    version byte), the writable check (JIS magic, version != 2, curve bytes non-zero) refuses that record forever,
    so the profile is never saved again (and the boot uses defaults). eeprom.md's "the next save rewrites it, since
    the magic still matches" assumes the version survives. Question: allow a rewrite whenever the magic is JIS?
    Cost: 342 B snapshot + 336 B image buffer of RAM (static, USB task).
    **Settled** by the spec (eeprom.md "Save", writable check, decided 2026-12-01): a record with the JIS magic is
    always writable, whatever its version and other bytes, so a damaged record is rewritten whole by the next save.
    `settings_record_writable` does so; test vector 5 and a host test of the damaged-version rewrite cover it.

H9. **Power source -> USB without manual Bluetooth** (5.7 step 1): the released packets are queued and idle is
    requested only if no control request is pending (the spec doesn't say "replace"; replacing could cut an
    in-flight follow-up). Power-off (8.3 step 4) and sleep entry replace, as specified.

H10. **Soft-OFF idle exchange** is non-blocking: while one runs, the OFF service runs every 1 ms (attention), else
    every 50 ms; it's done when the request is gone, no reply is in progress and SPI isn't busy (no 1,500-pass
    minimum: that is only in 8.3), or discarded after 3,000 ms. It repeats every 3,000 ms while OFF on USB power,
    as specified, so the radio is pulsed every 3 s in soft-OFF. Intended?

H11. **Sleep idle procedure** (8.2) is non-blocking too: idle requested at entry (replacing), repeated every
    200 ms up to 6 times while a profile stays connected; the sleep wait drops to 5 ms while a request is pending.
    In sleep, a release after >= 100 ms only wakes (no short action); a 2 s hold runs the long action.

H12. **Battery sampling** starts 1 s after the scan task starts (first report about 3 s after reset, 6).

H13. **Events discarded while a control request is pending** (5.3) report "sent" to the pipeline; only a consumer
    usage outside the radio's map reports "not sent".

H14. **`output_hybrid_powered()`** (indicators.md 4 rule 1 input) = not OFF; asleep counts as powered.

H15. **Unit identity (K3) done:** `IKAROSU_UNIT=local/<unit>.json firmware/build.sh` reads the unit file on the
    host (tools/unit_identity.py) and writes a CMake initial cache to `firmware/build/unit.cmake`; usb/module.cmake
    (unchanged) turns it into `build/generated/ikarosu_unit.h`. Optional override: a `usb_identity_override` object
    with vid, pid, bcd, country, manufacturer, product (all or none); the unit file's `usb` block (scan data) is
    ignored. (Until 2026-12-01 units with `"stable_only": true` were refused; that rule was dropped, the field is now
    ignored like any other.) Without a
    unit file the build warns, names the output `ikarosu-fw-<variant>-unbound.bin` and packs no `.hfb` (the CLI
    refuses unbound images anyway). Bound: `ikarosu-fw-<variant>-<type>-bound.{bin,hfb}`; the serial is never in a
    name, never printed, never outside `firmware/build/`.

H16. **Container.** Fully determined from cli/src/hfb.rs and docs/cli.md: Bank 2 replaced (FF padding), inner CRC
    over Bank 2, outer over [2..], everything else from the official A2.49 (SHA-256 checked). One choice: the footer
    version is stamped A2.50 (`0A 02 05 00`), as the hardware-proven dmk packer did (hardware-log 2026-11-27), so
    PFU's own tool accepts the file on a stock keyboard; `ikarosu flash` ignores it. What the CLI can't tell: whether
    PFU's updater checks anything beyond the CRCs (the A2.50 file installed fine). The packer re-checks its output
    with the CLI's rules and deletes it on any failure; `ikarosu check <file> [--require-bound]` (new, file only)
    runs the CLI's own checks.

H17. **Size.** The hybrid module adds about 10 KB to main with LTO inlining (main 43.8 KB of 64 KB). Fine for now;
    the first place to trim if Bank 2 gets tight.

## fix 2026-12-01 (after the first hardware install failed: Ctrl, row 0 col 0, chattered)

Implemented from the revised ec-scan.md "Start of pass" and "Scan timing record", calibration.md "Same conditions
for learning and deciding" and the diagnostic record, usb.md 7.5 / 15, dip.md "SW1-SW5" and docs/presence.md
"Bypass switch".

F1. **Warm-up placement.** Step 4 (rows high, PC7 + PC6 high, PB15 low), the warm-up (step 6) and the end-of-pass
    PC7 write now run inside the RAM pass (`scan_pass_cells`), so *t_on* is read right after the PC7 write (never
    earlier) and nothing between it and column 0 can stall on flash. The settings snapshot (step 5) moved before
    step 4 instead of inside the warm-up: the spec allows it inside; before is equivalent (still one snapshot per
    pass, never mid-pass) and keeps the warm-up a pure timed wait. Constants: `SCAN_OPAMP_WARMUP_USB_US` = 100,
    `SCAN_OPAMP_WARMUP_BAT_US` = 200 (scan_internal.h), overridable for the sweep (README).

F2. **"Readings are not collected" with SW5 OFF** read as: the per-key record (kinds 0-2 and 7: latest, min, max,
    change count) is not updated on passes that start with PA7 high. The pass reads PA7 itself (RAM code, register
    read). The learned rest and threshold (kinds 3-6) are calibration state and always kept. The scan timing record
    (sub 0x04) is collected regardless of SW5: it reveals no keys, and the warm-up check needs it from boot.
    Question: should timing also stop with SW5 OFF?

F3. **Timing record details.** Warm-up = *t_on* to the first cell's ADSTART (timestamp taken where ADSTART is
    written, also if that sample turns out invalid). Off time: 0xFFFF on the first pass and after any pause (timer
    stopped, sensor off, USB power saving, or >= 16 RTOS ticks since the previous pass, since the 16-bit timer can't
    show more; scan-rate index 0's 20 ms period is such a case, which the spec's "none exceeds 16 ms on USB" missed).
    A battery pass whose end-of-pass ADC disable times out counts both as completed (its cells ran) and as ended by
    an ADC timeout. The ADC-timeout counter is incremented through a RAM function (`scan_diag_note_adc_timeout`) so
    the record is written only from RAM code.

F4. **Diagnostic reset** (sub 0x03): the USB task increments a request counter; the next pass compares it with
    the count it last applied, so a request is never lost. Answered `55 55 F0 00 03 00` at once, as specified.

F5. **0xF0 framing.** A request whose transfer is shorter than 5 + `len` bytes is a bad request (status 1). Kind 4
    is computed literally as *T* − F1[i] from the EEPROM; kind 5 reads the rest count before the sum. Unpopulated
    cells answer the never-sampled values (kind 1 = 0xFFFF). The 0xF0 handler (`usb/pfu_diag.c`) sits in
    `pfu_channel.c` after the tide offer, so in main any lease ends first; with SW5 OFF the request falls through to
    `pfu_proto.c`'s default (`55 55 99 01`). `pfu_proto.c` stays unchanged.

F6. **RAM cost.** Per-key record 4 x 75 x 2 = 600 B plus the timing record; main is now 13,916 B static RAM
    (main stack 6,564 B), Bank 2 44,952 B.

F7. **DIP SW1 presence bypass** is in `keys/presence.c`: `presence_request` asks `presence_bypass_switch()` (strong
    definition in keys/key_task.c reading PA3 through `dip_read_all`, weak default 0) at every request. ON: the
    request is granted at once, the grant hook runs as after a chord (Vial unlocks; a critical request also opens
    the 10 s critical window), the confirm blink shows, a matching pending request is cleared; a conflict or another
    pending request does not block it. One caller change: `vial_gate.c` now proceeds with a critical write when
    `presence_request_now(PRESENCE_VIAL_CRITICAL)` returns 1 (only possible with SW1 ON; without it a Vial grant is
    always taken by the hook, so the return was and is 0). Note for the user: dip.md says ikarosu units have run with
    SW1 ON (stock's Mac mode). Any such keyboard now grants E0, tide pairing and Vial writes without the chord until
    SW1 is switched OFF.

F8. **Unit files**: the `"stable_only"` refusal in tools/unit_identity.py is removed (user, 2026-12-01); the field
    is ignored and such a unit builds like any other (test_pack_identity.py checks the same cache and name).

F9. **tools/calib.py** restored from 8082dae^ with: a header saying it needs DIP SW5 ON; no serial in any message
    (the old "no keyboard with serial ..." echoed it); `--unit <file>` as an alternative to `--target` so the
    serial never has to be typed or shown; `learned` (kinds 5, 6, 3, 7) and `timing` (sub 0x04). `eeprom`,
    `thresholds`, `readings [--reset]` are unchanged.

## radio record 2026-12-01 (hybrid.md 5.6 pulse setting, usb.md 7.5 sub 0x05, after the first battery test)

R1. **Reset-cause codes.** usb.md byte 2 refers to "platform.md reset-cause codes", but platform.md has no such
    table. Chosen (radio_record.h, platform.h): low nibble from the RCC_CSR reset flags, 0 none, 1 low-power,
    2 window watchdog, 3 independent watchdog, 4 software, 5 power-on/brown-out, 6 NRST pin, 7 option-byte load,
    8 firewall; high nibble the reason this firmware gave before resetting the MCU itself, 0 none, 1 fault or
    unexpected interrupt (Default_Handler), 2 `platform_reset()` (scheduler, E0 handoff; before 2026-12-02 also
    RTOS assert and stack overflow), 3 radio unresponsive at wake (8.5), 4 USB power while OFF from battery, 5 ADC
    timeouts, 6 reboot (reset keycode, VIA), 7 RTOS stack overflow, 8 RTOS assert (both 2026-12-02). The firmware never clears the CSR flags (RMVF), so Bank 1 sees them as before; the cause
    is a flag that is new since the previous boot (kept in the record), else the highest-priority flag (LPWR, WWDG,
    IWDG, SFT, POR, OBL, FW, PIN: PIN comes with every internal reset). Question: put a table in platform.md;
    should the firmware clear the flags after reading them?

R2. **Where `.noinit` is.** Right after `.bss` (main: 0x2000366C, 68 B), before the main stack. Bank 1 runs after
    every reset and its RAM use is unknown: if it writes there, the record will read as freshly cleared after every
    reset (resets survived 0, cause without a high nibble). Check once on the test keyboard: SW5 ON, `calib.py
    radio`, then the reset keycode (0x7C00) or VIA bootloader jump, then `radio` again: expect resets survived 1 and
    cause 0x64 (software reset, reboot). If it reads as cleared, the area must move.

R3. **Sealing.** A writer in the SPI1 interrupt cannot afford the CRC (about 330 µs at 4 MHz with the nibble
    table), so writers only set a dirty flag; the scan task's pass reseals (CRC computed with interrupts on, stored
    only if nothing was written meanwhile) at most every 10 ms after a write and every 1000 ms regardless (which
    also refreshes bytes 30-31). Every reset this firmware makes seals first, with interrupts masked:
    `platform_reset_why`, `Default_Handler`, the reboot hooks before `platform_reboot`, STOP's USB-power reset, and
    the scan task before STOP. A reset the firmware does not make (watchdog if Bank 1 ever starts one, brown-out,
    NRST) within ~10 ms of a write fails the CRC and clears the record, as the spec says.

R4. **Readings chosen.** "Last command sent" (byte 24) and event 2: the last command byte from the radio that
    starts an exchange: any non-zero byte received outside a reply except the notification prefixes 0x83, 0x85,
    0x61, 0x93 (their value goes to byte 25 and event 4, 0x83 only); unknown commands included; hello logs event 1
    instead of 2. Events are logged after the command's effect, so the state bytes show a reply in progress.
    "Complete exchanges" (and event 3): every reply clocked out to its last payload byte (hello included).
    "Suppressed": every link-service call with hello and work pending that the rate limit held back, so it counts
    passes (1.25 ms on USB, 11 ms on battery), not distinct requests. "Queued": every keyboard or consumer packet handed
    to the queue (also the one that triggers an overflow resync; the resync's two packets and a profile request's
    released packets are not counted). "Fetched": polls answered from the queue (not the current-packet fallback).
    Timeouts (event 6): toggle/power-off drain not emptied in 40 ms, power-off follow-up wait 100 ms, power-off
    idle exchange 3000 passes without completion, OFF idle exchange discarded after 3000 ms, radio wake 100 ms
    (then reset 3). SPI errors: OVR or FRE seen in the SPI1 interrupt.

R5. **State bytes** (3, 24-29) are as at the latest event. The boot's "reset seen" event does not refresh them, so
    after a reset they still show the state at the reset (the link part is refreshed at the pre-reset seal) until
    the first event of the new boot. Bytes 30-31 are live if a byte arrived since this boot, else the value at the
    reset (0xFFFF if none ever). Sub 0x03 clears everything but the latest boot's reset cause. A bad record at boot
    is cleared without a "reset seen" event and without counting (only the cause is stored).

R6. **The ring floods.** Every exchange logs two events (command, reply complete) and every pulse one, so 8
    events hold about 4 exchanges, or 0.8 s of 100 ms pulses once the radio stops answering. The moment before a
    hang (a timeout, the last good exchange) is pushed out within a second. As specified, but consider: coalescing
    repeated pulses, not logging polls, or a second ring frozen at the first timeout / first pulse without an
    answer. The counters keep the totals either way.

R7. **Event times** are RTOS ticks (ms) since that boot, low 16 bits: they wrap every 65.5 s and do not advance in
    STOP. Events before a reset keep their old boot's times.

R8. **Attention pulse.** `HYB_ATTN_PULSE_US` (default 1600, `IKAROSU_RADIO_PULSE_US`, 50-10000, the build warns)
    waits `us x 4 + 1` TIM2 ticks (4 ticks/µs at 4 and 32 MHz; TIM2 keeps counting while the scan interrupt is
    off); if TIM2 is not counting, SysTick cycles at the core clock (`platform_core_clock_hz`), if SysTick runs. The
    pulse is still a busy wait in the scan task (1.6 ms of every 11 ms pass on battery when a pulse is due; open
    question 9). hybrid.md 13 ("Attention pulse 500 us") and open questions 8-9 still name 500 µs.

R9. **Interrupt cost.** The SPI1 handler now also counts each byte and logs events (LTO inlines them:
    `SPI1_IRQHandler` 1,092 B). At 4 MHz that is a few µs more per byte. If the radio clocks bytes back to back
    fast enough, overruns would rise: the record's byte 16-17 shows it.

R10. **Reading after a hang.** The record survives a reset, not a power loss: removing the batteries clears it.
    Plugging USB into a keyboard that is ON on battery does not reset it; if the firmware still runs, USB
    enumerates and `radio` can be read (SW5 is read per request). If it is OFF from battery, USB power resets it
    (cause 0x44) and the record survives. If the firmware is truly hung, nothing resets it without a power loss
    (no watchdog: hybrid.md open question 2).

R11. **Size.** Main bound 47,136 B of Bank 2 (9bab759: 44,992 B), RAM 14,004 B static (68 B `.noinit`), main stack
    6,476 B; recovery 36,112 B / 11,912 B.

## request log 2026-12-01 (usb.md 7.5 sub 0x06, after the second battery test)

Q1. **Store.** The log (58 bytes as specified: used, oldest, refused u16, 18 x 3) sits in the `.noinit` store
    right after the record's ring state, under the same magic and one CRC-16 over magic, record and log (122 B).
    The magic changed ("CERR" -> "CER2") so a store of the earlier 68-byte layout is cleared, not misread; sub 0x05
    byte 0 stays 1 as usb.md says. A boot also clears the whole store if `used` > 18 or `oldest` >= 18. Sub 0x03
    clears it with the record. The store is now 128 B (`.noinit`); the CRC takes about 630 µs at 4 MHz (still
    computed with interrupts on by the scan task; the resets the firmware makes, STOP entry and sub 0x03 compute it
    with interrupts masked, as before).

Q2. **Byte 1, "index of the oldest entry".** The entries in the reply are already rotated oldest first, so byte 1
    is the ring slot (0-17) the oldest entry is stored in, not its position in the reply (which is always 0). With
    `used` = 18 it tells how many entries were written modulo 18. usb.md could say so.

Q3. **Which key is which.** 0x10 (profile key): 0x7E02-0x7E09, 0x7E0D, 0x7E0F, the keys that ask for a profile.
    0x11 (power/display key): 0x7E0A, 0x7E0B, 0x7E0C, 0x7E0E and also the output keys 0x7E10, 0x7E11 (usb.md
    names only "power/display"). Logged in the key task's key hooks (keys.c, through `output_key_pressed()`, weak
    no-op without the hybrid module) for every press of 0x7E02-0x7E11 that reaches them, after the ANSI hook and
    before the key acts; 0x7E11 is logged even when it then does nothing (output not Bluetooth on USB).

Q4. **Refusal reasons in use.** 1 no hello, 2 pending (low nibble the pending kind), 3 bad slot are checked in this
    order (hybrid.md 5.5's order). 4 "powered off" and 5 "other" are never logged: no code path refuses a profile
    request for being OFF, and a request that passes the key task's check but loses the race inside
    `link_request_profile` (the scan task's automatic select got there first) is logged with its real reason (2).
    An idle request without replace while another request is pending (toggle to USB, USB plugged without manual
    Bluetooth) is logged as refused, reason 2, and counted: hybrid.md treats it as "not requested".

Q5. **Polled once.** 0x22 is logged at the first poll of each request only. A radio that polls the same request
    again and again without the follow-up would otherwise fill the 18 entries in under 2 s (attention every 100
    ms). The stale entry (0x25 after 10 s) marks that case; the radio record's exchange and pulse counters count
    the repeats.

Q6. **Dropped.** 0x25 is logged where a pending request is cleared without its follow-up: the OFF idle-exchange
    timeout (`hyb_link_discard`), the STOP-exit and soft-OFF-wake link resets (`link_reset_after_stop`, also
    pairing off), radio wake dropping an unpolled idle (8.5 step 3), `link_clear_request`; and once per request
    after 10 s pending (the request is kept, `link_check_stale()` on every scan-task pass, also while OFF or
    asleep; not during STOP, where the tick stops). Replacing (power-off, sleep, OFF repeats) logs 0x24 with the old
    kind, then 0x20 for the idle.

Q7. **Output and power source.** 0x41 where the link service sees the pin change (hybrid.md 5.7 step 1, the place
    the firmware acts on it), immediately followed by 0x40 if the output changed with it; 0x40 also where manual
    Bluetooth changes (a profile request on USB power, the toggle), before the request it leads to. The radio
    record's event 9 moved to the same places (it was detected once per link-service pass).

Q8. **Flooding.** Soft-OFF on USB repeats the idle exchange every 3 s: queued, polled, completed (3 entries), so
    18 entries hold about 18 s of soft-OFF. Battery OFF (STOP) does not repeat it. Not filtered, as specified.

Q9. **Not logged** (not in usb.md's list): the radio's hello (a radio that resets and says hello again while a
    request is polled would never send the follow-up; the radio record's ring shows hello events, briefly), battery
    reports, and replies cut short. Consider a 0x26 "hello while a request is pending".

Q10. **Size.** Main bound 47,856 B of Bank 2 (+720 B), RAM 14,076 B static (128 B `.noinit`, +60), main stack
    6,404 B; recovery 36,880 B / 11,980 B.


## RTOS tick 8 times slow (hardware-found bug, 2026-12-01)

Q1. **Found on hardware.** On battery the request log's ms-since-boot timestamps moved about 2 s while the user
    waited about 10 s and 15 s, the pairing blink (250 ms) was visibly slow, and holding the power button did not
    turn the keyboard off. **Root cause:** `core/FreeRTOSConfig.h` defined `configSYSTICK_CLOCK_HZ` (as
    `configCPU_CLOCK_HZ`). FreeRTOS's ARM_CM0 port takes any definition of it to mean "SysTick runs from the other
    clock" and writes SYST_CSR with CLKSOURCE = 0 (CSR = 3 instead of 7, in `vPortSetupTimerInterrupt` and on
    every tickless-idle exit). On the STM32L0 that clock is HCLK / 8 (RM0376 clock tree), while the reload stays
    HCLK / 1000 - 1: every tick lasted 8 ms, **at both core clocks**, not only on battery (platform.md "SysTick"
    says CLKSOURCE = 1). The clock-switch code itself was right: `hyb_clock_switch` and the STOP exit update
    `platform_core_clock_hz` and call `vPortSetupTimerInterrupt()` inside the masked section.
    **Fix:** the define is gone; `core/rtos_hooks.c` refuses to build if it comes back. Everything else timed by the
    core clock was checked and is right: TIM2 follows the clock (`scan_power_finish_switch`, 4 ticks/µs at 4 and 32
    MHz, already host-tested), the attention pulse uses TIM2 (its SysTick fallback assumes CLKSOURCE = 1, now true),
    `platform_delay_us_at` sets CLKSOURCE itself, the scan's poll bounds are computed per call from
    `platform_core_clock_hz`, and every RTOS wait is in ms = ticks.
    **Test:** `tests/host_tick_test.c` runs the port's own tick code (extracted from the FreeRTOS sources by
    run_tests.py) with the real FreeRTOSConfig.h, clock.c and hybrid_hw.c against an RCC/SysTick model in which
    CLKSOURCE = 0 counts HCLK / 8: reload, CSR and tickless limits at 32 MHz, after the switch to 4 MHz, back, and
    after a STOP exit; 1000 ticks per simulated second; tickless sleeps; the 250 ms blink; request-log timestamps
    10 s and 15 s apart; the power button's 2 s long press and soft-OFF wake. With the old define it fails the way
    the hardware did (10 s logged as 5 x 256 ms, no long press within 3 s).

Q2. **Power button on battery.** The 8 ms tick explains it: the long press (2000 ms) needed 16 s of holding, and a
    2-3 s hold was released inside the "short" window (500 ticks = 4 s), so it showed the profile instead. Nothing
    else blocks power-off: the procedure is bounded (drain 40 ms, follow-up 100 ms, idle exchange 1500-3000 passes,
    then OFF regardless); it is refused only while a power-off is already claimed, or if the stored long action
    (`g_settings.long_action`) is not 0; it is aborted if USB power appears. Worth checking that the test keyboard's
    record has long action 0.

## Output choice (hybrid.md 4 revised 2026-12-01)

Q3. **keys.md 8 is stale.** keys.md's table (0x7E11: "only if output is Bluetooth and on USB power") and hybrid.md
    7's keycode table (line 251) still describe the old rule. Implemented hybrid.md 4 as revised: 0x7E11 sets USB
    whenever output is Bluetooth, on either power source (`keys.c` no longer checks the power source). Please
    update keys.md and hybrid.md 7.

Q4. **Automatic selection with the choice Bluetooth.** At reset, on STOP wake and on unplug, the selection of the
    last-used profile is due only if the choice is Bluetooth (the radio is otherwise left alone). On unplug with a
    connection already up it still re-selects the profile, as section 4 says ("reconnecting, not a switch").

Q5. **Recovery variant.** The choice lives in g_settings like the last-used profile: read from the record at
    boot, changed in RAM by the keys, never written (the recovery variant never writes the record).

Q6. **Request log.** The power-change idle request is gone, so the second battery test's case (an idle left
    pending by plugging USB in) can no longer happen that way; the host test now produces the reason-2 refusal
    through a toggle to USB with a silent radio. Main bound 47,768 B of Bank 2 (88 B smaller than the request-log
    build), RAM unchanged.

## No rapid trigger, 1.25 ms scan period, chatter counters (spec commit 167c858, 2026-12-01)

C1. **Rapid trigger removed.** `scan_params_t` is now just the classic press and release points; `scan_key_t` lost
    the extreme and the latched flag (the factory rule's "latched = result, extreme = 0" only fed rapid trigger, so
    nothing observable changes). The settings field is `rt_byte`: byte 308 as stored, never read by the decision,
    written back as is (it used to be normalised to 0/1 on write). The RT press/release distances and the bottom
    dead zone are still loaded and written back for the same reason. Spec leftovers: calibration.md "Edge cases"
    still says a record with rapid trigger on uses it for fallback keys, and eeprom.md's table still calls byte
    308 "rapid trigger enabled (0/1)"; both are stale against "No rapid trigger" (implemented: never used).

C2. **1.25 ms at index 4.** `scan_period_us[4]` = 1250 (5000 ticks). Nothing else assumed a pass per 1 ms: the
    USB task waits on its own (2 ms mounted / 1 ms unmounted / 100 ms battery), key handling, LEDs, hold-tap, the
    power button and every hybrid timer use RTOS milliseconds, the soft-OFF idle exchange counts its own 1 ms
    delays, and the only pass counter (`scan_timing.passes`) is reported, not used as time. The 1 ms ADC waits are
    a timeout, not the period. Two readings of the spec: (a) oversampling stays off at index 4 ("not 1 kHz" read as
    "not the default index"; ec-scan.md still says "1 kHz" there and in test vector 8); (b) ec-scan.md test vector
    1 still lists the reference's period bytes `e8 03` for index 4; the test now expects `e2 04`.

C3. **Kinds 8-11.** Bookkeeping is in `scan_decide` (RAM), where the state change is decided: per sample one more
    compare against the up or the down extreme (by the state the reading was decided into, so "highest while up"
    never includes the reading that pressed the key); everything else runs only on a state change. Times come
    from `scan_pass_ms`, the RTOS tick (1 ms) read by the scan task before each pass (flash code, so the RAM code
    needs no tick access); one u32 per key holds the time of its last change (press or release). That edge time is
    kept whatever SW5 says (never reported), so a press begun with SW5 OFF and released with it ON is timed from
    its real start; the counters themselves move only with SW5 ON. At boot it is 0x80000000 ms back, so the first
    press is never "quick" (a key untouched for exactly 24.9 days could misread once). "< 20 ms" / "< 30 ms" are
    strict, in whole ticks at pass starts. Sub 0x03 clears 8, 9, 10 (to 0) and 11 (to 0xFFFF), not the edge times.
    usb.md 7.5 still says "accepted only if `kind` <= 7" and its byte vectors say "kind 8 -> status 1"; implemented
    <= 11 (kind 12 -> status 1), since the kinds table adds 8-11.

C4. **Cost.** RAM +742 B counted from the source (4 x 150 B counters, 300 B edge times, 4 B clock, minus the 150 B
    extremes and 12 B of rapid-trigger parameters; first recorded as +704 B, which those parts don't add up to). Bank
    2 -40 B (unbound 47,688 B). `scan_decide` 548 -> 468 B; its common path (T set, no change, SW5 ON) is about 64
    Thumb instructions against about 65 before (static count from the disassembly). The host model's pass duration is
    unchanged (2,074 ticks, 518.5 µs), as it advances time only at register accesses.

