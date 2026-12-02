> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

**JIS scan time: where it goes and what could be cut** (`dev` @ 40e28db2)

From reading the code and disassembling a local `HHKB_HYBRID,HHKB_JIS` build (arm-none-eabi-gcc 14.2.1). Cycle counts come from that disassembly; times are estimates, nothing was measured on hardware.

**Summary.** Per key at 32 MHz (classic mode, idle key) I count about 388 CPU cycles, 12.1 µs: 1.6 µs bookkeeping after row release, 3.8 µs previous-key processing, 0.9 µs IRQ mask/GPIO, 3.0–3.25 µs row settle, 2.5 µs ADC start to read (conversion about 1.1 µs). Times 69 keys plus about 35 µs overhead gives about 0.87 ms raw (RT, idle keys: about 0.82 ms). That leaves about 130 µs per frame for three ISRs, context switches, Hybrid polls and the USB task, and 913–973 Hz means the loop really takes 1.03–1.10 ms. The ADC is already at its floor (16 MHz, 1.5-cycle sampling, no oversampling at 1 kHz), unpopulated cells are skipped and the loop runs from RAM at -O2, so ADC tuning or DMA would not help. Flash and RAM are nearly full (about 1.2 KB / 0.7 KB free), so everything below is size-neutral.

**Suggestions, ranked**

1. **The diagnostics print constants (bug).** The weak fallbacks at `usb_descriptors.c:405-432` share an LTO unit (`ec/module.cmake:10-16`) with their caller `vial_diag_task`; the real getters are in non-LTO `matrix.c:503` and `sof_lock.c:176`. In my ELF the stubs are inlined: `raw`, `max`, `work_max`, `miss`, `q_full` and the whole `[LAT]` line are literal zeros; only `actual=` and `usb=` are live. So `miss=0` does not rule out overruns: at 913–973 Hz it should read about 27–87 per second. Fix: guard the stubs with `#ifndef HHKB_SCAN_DIAGNOSTICS`. Also export the maximum of `s_matrix_period_us` (`matrix.c:438`, never read), since `work` starts after wake-up and cannot show a loop overrun.

2. **The 4 µs discharge wait never waits** (`classic_matrix.c:303-307`). From `settle_start` to the first timer check I count 172 cycles, 5.4 µs (RT: 4.7 µs), so the loop is CPU-bound there. The compiler recomputes `15*col+3*row` three times from spilled locals. Keep `rt_key_t *` and `rt_raw_cache_t *` in `scan_pending_t`, advance them once per position (both arrays are in scan order), and fold the `debug_topre`/`cache_all_valid`/`rt_enabled` tests into one. At 128 cycles or fewer this saves about 1.4 µs per key, 95 µs per scan (RT: about 47 µs). Risk: low, but discharge shortens from about 4.4 µs to about 3 µs; asserting PC8 right after line 322 (and clearing it after the last key) keeps about 4 µs.

3. **Release the row once sampling is over.** Only the first 0.4 µs or so after ADSTART needs the input (datasheet figures); the 0.78 µs SAR phase can overlap the next discharge. After `adc_start_sample()` wait about 0.5 µs, release the row, assert discharge, take `settle_start`, then poll EOC (lines 317-324, not with oversampling). Up to 35–55 µs per scan. Risk: medium, switching during the bit trials may add noise.

4. **Flash prefetch.** `FLASH->ACR` only ever gets `LATENCY` (`platform.c:90`, `matrix.c:117/140`); `PRFTEN` is never set, so flash-resident code may run without prefetch unless Bank 1 leaves it on. One line, cleared before `LATENCY` is dropped. Gain unknown (hypothesis), risk low.

5. **Analog windows** (`classic_matrix.c:232`, `:307`). After (2), each 1 µs taken from row settle or discharge is 69 µs per scan, if the CPU work still fits. The comment at `:300-302` targets 2 µs of discharge. Needs a scope.

6. **Small per-frame costs**, perhaps 5–30 µs together (estimate): `__udivsi3` in every TIM2 IRQ (`sof_lock.c:85`), two `vTaskPrioritySet` calls per scan (`matrix.c:422/492`), USB task woken every 2 ticks when idle (`app_usb_tinyusb.c:286`).

**Needs measurement**

- Real raw, work, loop period and miss count after (1), cross-checked with a GPIO toggle around the scan.
- `FLASH->ACR` read back at boot.
- PA1 settling after the row strobe and C57 discharge time: hold one key and watch the next-scanned key's raw value while shortening discharge.
- Idle-key raw noise with and without (3); recalibrate after any timing change.
