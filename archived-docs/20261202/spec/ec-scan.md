> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# EC matrix scan

Behaviour spec for the HHKB Professional HYBRID Type-S JIS (STM32L072, Cortex-M0+). Reference: tag
`ref-dmk-6cdd1ce` (dmk pin 226c3fc8 with `patches/`), main build Bank 2 49,132 B, verified on the test keyboard
2026-12-01. Values marked *(ELF)* were read from that build's image, not retyped from source.

What a key *means* (pressed or released for a given reading) is in [calibration.md](calibration.md). This spec
covers getting the readings: pins, analog sequencing, order, timing, scheduling, and handing the result on.

## Purpose

Measure each of the 69 populated electrostatic-capacitive key positions once per scan period with the 12-bit ADC,
turn each reading into a pressed/released bit (calibration.md), and hand changed rows to key processing
(keys.md, tasks.md).

## Hardware interface

All pins are push-pull outputs unless noted. "High"/"low" are the pin levels the firmware drives.

| Pin | Role | Idle level (between scans, USB) |
|---|---|---|
| PB0, PB1, PB2, PB10, PB11 | row strobes, rows 0–4 in that order; **active low** | all high |
| PB12, PB13, PB14 | column multiplexer address bits 0, 1, 2 (shared by both multiplexers) | last column's address |
| PC6 | multiplexer select line A: **high for columns 0–7**, low for 8–14 | low (after column 14) |
| PB15 | multiplexer select line B: **low for columns 0–7**, high for 8–14 | high (after column 14) |
| PC7 | sensor op-amp enable, high = on | low |
| PC8 | sense-capacitor (C57) discharge switch, high = discharging | low |
| PC14 | sensor board power, high = on | high |
| PA1 | analog input, ADC channel 1 (ADC_IN1); GPIO analog mode | analog |
| PD2 | Hybrid: driven low at the start of every scan (stock firmware does the same) | low |
| PC13 (input) | power source: high = on battery (Hybrid power, hybrid.md) | – |

Row strobe bit masks *(ELF, 5 × 16-bit LE)*: `01 00 02 00 04 00 00 04 00 08` = 0x0001, 0x0002, 0x0004, 0x0400,
0x0800. Mask of all row pins: 0x0C07.

Multiplexer address for column `c` is `c mod 8`, bit 0 on PB12. It is written in a single atomic port write
(BSRR): the address bits set and their complements cleared in the same write, so the three lines never pass
through an intermediate address.

### Initialisation (before the scheduler starts, at the end of platform clock setup; platform.md)

1. Enable GPIO A, B, C, D clocks.
2. PB0–PB2, PB10, PB11, PB12–PB15: output mode, very-high speed (OSPEEDR = 11). Rows driven high. PB12–PB15
   are not written here, so they start at their reset level (low) until the first pass.
3. PC6, PC7, PC8, PC14: output, very-high speed. PC6, PC7, PC8 low; PC14 high (sensor board on).
4. PA1: analog mode.
5. ADC (RM0376 register names):
   - enable the ADC clock (APB2), pulse the ADC reset;
   - set ADC_CR.ADVREGEN, then wait at least 2 ms, measured with a timer (the intended "conservative 2 ms").
     Deliberate difference from the reference: the reference uses an uncalibrated busy loop of 12,000 iterations,
     whose length depends on the core clock and the compiler (roughly 2–4 ms at 32 MHz). RM0376 needs only the
     regulator start-up time (about 20 µs);
   - ADC_CR.ADCAL, wait for it to clear (bounded poll, about 100,000 iterations; no failure handling);
   - ADC_CFGR1 = 0 (12-bit, right-aligned, single conversion, software trigger, AUTOFF off, WAIT off);
   - ADC_CFGR2: CKMODE = 01 (synchronous, PCLK/2 = 16 MHz at 32 MHz), oversampling off;
   - ADC_CHSELR = channel 1 only; ADC_SMPR = 0 (1.5 ADC clock cycles sampling);
   - clear ADC_ISR.ADRDY, set ADC_CR.ADEN, wait for ADRDY (bounded poll, about 100,000 iterations, no failure
     handling).
6. Load calibration and settings from EEPROM and set up per-key state (calibration.md). The actuation curve is
   switched off here (absent, see below).

Scan timer (in the scan task, when it starts; tasks.md): TIM2 clock on, TIM2 reset pulse, prescaler so the counter
runs at **4 MHz (4 ticks per µs)** at the current system clock (PSC = SYSCLK / 4 MHz − 1, i.e. 7 at 32 MHz),
ARR = 0xFFFF (free-running 16-bit), update event, counter enabled. Compare channel 1 is used as a timer only
(CCR1 = counter + period, CC1 interrupt enabled, no output). TIM2 interrupt at the **lowest** NVIC priority (3 of
0–3). The same counter times every analog delay below.

## One scan pass

### Order

Columns 0 → 14 (outer loop), rows 0 → 4 (inner loop). Unpopulated cells are skipped entirely (no strobe, no
conversion, no state update).

JIS populated map, one byte per column, bit `r` = row `r` populated *(ELF)*:
`1d 1b 1d 1f 1d 1d 1f 1d 1f 1f 1f 1f 1f 1f 1f`. The six unpopulated cells are (col, row) = (0,1), (1,2), (2,1),
(4,1), (5,1), (7,1). 69 cells are scanned per pass.

Physical key at each cell (stock JIS legends; factory index = col × 8 + row, used by calibration.md):

| Row \ Col | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 0 | Ctrl | Alt (left; 4th key from the left on the bottom row) | S | A | D | F | G | H | K | L | ; | J | : | Enter | ] |
| 1 | – | 半角/全角 | – | ◇ (left) | – | – | Space | – | かな | Alt (right) | Fn (right) | 変換 | ← | → | ↓ |
| 2 | Tab | – (unpopulated) | W | Q | E | R | T | Y | I | O | P | U | @ | BS | [ |
| 3 | LShift | 無変換 | X | Z | C | V | B | N | , | . | / | M | ろ (_) | RShift | ↑ |
| 4 | Esc | Fn (left) | 2 | 1 | 3 | 4 | 5 | 6 | 8 | 9 | 0 | 7 | - | ¥ | ^ |

(Row 2 col 1 and row 1 cols 0, 2, 4, 5, 7 are the unpopulated cells.) This map was cross-checked against the
factory-table dump in docs/data/2026-11-27-factory-tables.txt (e.g. Esc = index 4, ¥ = 108, Enter = 104).

### Start of pass (every pass, USB and battery)

1. Hybrid: PC14 high (sensor power re-asserted), PD2 low.
2. Prepare the ADC (see "ADC states"): apply an oversampling change, and on USB make sure the ADC is enabled.
3. If the previous pass left the op-amp on for calibration (only possible in dmk's interactive calibration, absent
   in ikarosu): PC7 and PC8 low, wait 130 µs. Never happens in ikarosu; implement or omit.
4. All rows high, PC7 high (op-amp on), PC6 high, PB15 low (multiplexers on columns 0–7). Note the time of the
   PC7 write, *t_on*.
5. Take a consistent copy of the decision settings for this pass (calibration.md); settings changes never take
   effect mid-pass. This, and any other per-pass preparation, may run inside the warm-up of step 6.
6. **Op-amp warm-up:** wait until at least **100 µs** (400 ticks) on USB power, **200 µs** (800 ticks) on battery,
   have passed since *t_on*, with interrupts enabled. Only then write column 0's multiplexer address and start the
   first cell. The wait is a minimum measured with the scan timer: an interrupt inside it only lengthens it.

> **Revised 2026-12-01 after the hardware failure.** The earlier text said "there is no explicit op-amp warm-up
> wait: the first cell's discharge interval is the only time between op-amp enable and the first strobe". That
> was wrong about the reference, and `firmware/` followed it: on the test keyboard the first cell of every pass,
> row 0 column 0 (Ctrl), read as pressed from power-up (about 30 presses in 13 s, mostly held, releases of
> 1–2 ms) while every other key was quiet.
>
> What the reference does: between the PC7 write and column 0's address write it runs its whole per-pass
> preparation from flash with interrupts on (calibration-state queries, the settings snapshot taken inside an
> RTOS critical section with two library copies, the scan-configuration copy, and the threshold-cache check). In
> the reference image (`ref-dmk-6cdd1ce`, scan routine at 0x2000018C in SRAM) PC7 is set at 0x200001FA and the
> column-0 address is written at 0x2000030A; in between are calls to 0x08014850, 0x080146B4, 0x080146E8 (with
> 0x080126C4/0x080126DC and two calls to 0x0801966C), 0x0801A2C8 and 0x08019F04. Estimated from the disassembly
> (not measured): about 15–25 µs from PC7 to the first conversion once running. During the first 38 passes after
> every reset the threshold-cache check also rebuilds two cells per pass (two 13-step searches each, plus two
> divisions; 0x0801A2F8 → 0x0801A1D4), which adds roughly 60–90 µs. Those first 38 passes are exactly when the
> rest learner takes the first cell's 16 rest samples (calibration.md). `firmware/` sets PC7, takes a short
> snapshot and starts column 0 at once: about 8–10 µs from PC7 to the first conversion.
>
> The first cell is the only one sampled right after the op-amp turns on, so it is the only one whose reading
> depends on this interval. Upstream dmk knew this: its interactive-calibration path turns the op-amp off for
> about 130 µs before a pass "so R0 C0 sees the same turn-on settle as in normal 1 kHz scans", and keeps it on
> across a skipped period "to avoid shifting R0 C0" (upstream commits df9d1624, f858ce3c; the "op-amp kept on"
> case in step 3 above). The hardware symptom fits a turn-on transient that has not settled after about 9 µs:
> the reading stays high (pressed), and the occasional pass in which an interrupt lands between PC7 and the first
> sample has a longer warm-up and a lower reading (a release of 1–2 ms).
>
> Requirement now: an explicit, timed warm-up, the same on every pass including the first passes after reset, so
> the first cell's rest is learned under the same conditions as its later decisions. 100 µs on USB is at least
> the reference's longest interval (during rest learning); 200 µs on battery is at least the reference's interval
> at the 4 MHz battery clock (its preparation runs 8 times slower there). Deliberate difference from the
> reference: the reference's interval changed after its first 38 passes; ours does not. Confirm on hardware with
> the diagnostic (usb.md 7.5; open question 8).

The op-amp is off between passes (from the end of one pass to step 4 of the next, so for the scan period minus
the pass duration; dmk's interactive calibration, absent, was the only exception).

### Per column

- At column 8: PC6 low, then PB15 high (switch multiplexers). Then write the address. At every other column only
  the address changes.
- Record the time of the address write ("last release time", used on battery only).

### Per populated cell: USB power (ADC not in auto-off)

Pipelined: the decision for the *previous* sampled cell is made while this cell's capacitor discharges.

| Step | Action | Interrupts |
|---|---|---|
| 1 | PC8 high (start discharge); note time *t_d* | enabled |
| 2 | Decide the previous cell's sample (calibration.md) and update its matrix bit | enabled |
| 3 | Wait until at least **2 µs** (8 ticks) since *t_d* | enabled |
| 4 | Save PRIMASK, disable interrupts. PC8 low (end discharge) | masked |
| 5 | Drive this cell's row pin low (strobe); note time *t_r* | masked |
| 6 | Wait for ADC_CR.ADSTP to read 0 (bounded, about 5,000 polls). If it never clears, no conversion is started and the sample is **invalid** | masked |
| 7 | Wait until at least **2 µs** since *t_r* (row settle) | masked |
| 8 | If not invalid: write 1 to ADC_ISR.EOC (discard a stale completion), set ADC_CR.ADSTART | masked |
| 9 | Wait for ADC_ISR.EOC (bounded, about 5,000 polls). On timeout the sample is **invalid**; otherwise sample = ADC_DR & 0x0FFF | masked |
| 10 | Drive the row pin high (release); restore PRIMASK | restored |
| 11 | Note the release time; keep (cell, sample) as "pending" for the next cell's step 2 | enabled |

After the last cell of the pass, the pending sample is decided at once (no sample carries over into the next
pass).

So interrupts are masked from the end of discharge to the row release: about 2 µs settle plus one conversion
(14 ADC clocks = 0.875 µs at 16 MHz) plus overhead, roughly 3.5–4 µs per cell. Discharge is at least 2 µs and
lasts as long as the previous cell's decision takes, if longer.

### Per populated cell: battery power (ADC auto-off)

Same steps with these differences:

- Step 3 waits until at least **4 µs** have passed since the **last release time** (the previous row release, or
  the multiplexer address write for the first cell of a column), not since *t_d*.
- Step 7 row settle is **25 µs**.
- Step 8: right after ADSTART, interrupts are restored to their saved state, so the Bluetooth module's SPI
  interrupts can run during the conversion (14 µs at the 1 MHz battery ADC clock, 4 × longer with oversampling).
  The row stays strobed until EOC (step 9), then is released.

### End of pass

1. Decide the last pending sample.
2. PC7 low (op-amp off). (dmk's calibration peak phase would instead keep PC7 on and PC8 high; absent.)
3. On battery: disable the ADC (ADC_CR.ADDIS, wait for ADEN = 0).
4. Return whether any matrix bit changed in this pass.

### Invalid samples

An invalid sample (step 6 or step 9 timeout) never changes a key's decision state: the key's matrix bit is set to
its current logical state, it is not counted as a rest sample (calibration.md), and it is not used for anything
else.

## ADC states

| | USB power | Battery power |
|---|---|---|
| System clock | 32 MHz | 4 MHz (hybrid.md, platform.md) |
| ADC clock | CKMODE = 01, PCLK/2 = 16 MHz | CKMODE = 10, PCLK/4 = 1 MHz |
| ADC_CFGR1.AUTOFF | 0 | 1 |
| ADC between passes | enabled (ADEN = 1) | disabled after every pass (ADDIS) |
| Row settle | 2 µs | 25 µs |
| Discharge reference | PC8 assertion, ≥ 2 µs | last row release or mux write, ≥ 4 µs |
| Interrupts during conversion | masked until EOC | restored after ADSTART |
| Scan period | from settings, default 1.25 ms | fixed 11 ms |

Oversampling (ADC_CFGR2.OVSE, ratio 4× (OVSR = 001), shift right 2 (OVSS = 0010); result stays 12-bit) is on when
requested **and** the effective scan-rate index is not 4 (the default, 1.25 ms; it was 1 kHz in the reference). Request source: on battery the battery-oversampling setting,
on USB the oversampling setting (both from the EEPROM settings record, calibration.md; both default off). With the
defaults, oversampling is never on. Changing it: wait for ADSTART = 0, set ADDIS, wait ADEN = 0, change CFGR2, then
(USB only) clear ADRDY, set ADEN and wait for ADRDY. This happens at the start of a pass, never mid-pass.

On USB the start of every pass also re-enables the ADC (waiting for any ADDIS to finish, then ADEN, wait ADRDY) if
something left it disabled.

Every ADC wait is bounded (decided 2026-12-01). Deliberate difference from the reference: only the init-time
polls and the two per-cell polls (steps 6 and 9) were bounded; the waits for ADSTART = 0, ADEN = 0 after ADDIS,
ADDIS = 0 and ADRDY = 1 (here and in the power-source switch) were not, and a stuck ADC hung the scan task.

- Each of those waits gives up after 1 ms (measured with a timer, not a loop count).
- On a timeout: the pass ends at once; every key keeps its decision state (as for an invalid sample); the ADC is
  recovered: ADDIS if ADEN is set (bounded wait), then disable the ADC clock, pulse the ADC reset, and redo the ADC
  part of initialisation (section on initialisation, step 5) before the next pass.
- Three passes in a row that end in an ADC timeout reset the MCU (a reset cause the platform records,
  platform.md). Any pass that completes clears the count.

Switching between USB and battery power happens between passes, inside a critical section (hybrid.md, platform.md
own the clock tree). For the ADC: the ADC is disabled first (ADDIS), CKMODE is set (01 USB / 10 battery), AUTOFF is
set on battery and cleared on USB, and on USB the ADC is re-enabled (ADRDY wait). TIM2's prescaler is reprogrammed
so the counter stays at 4 ticks/µs (PSC = 0 at 4 MHz) and its count value is preserved across the change.

Note: on battery the reference never sets ADEN again after disabling the ADC; it writes ADSTART with AUTOFF = 1
and ADEN = 0. RM0376 says ADSTART may only be set with ADEN = 1. Bluetooth typing on battery worked on an earlier
dmk build (docs/hardware-log.md, 2026-11-27), but this exact sequence has not been checked against the manual on
hardware. See open questions.

## Scheduling

### Scan period and timer

Scan-rate index → compare period *(ELF)*: periods in µs `10000, 8000, 4000, 2000, 1000, 5000, 11000` for index
0–6 (bytes `10 27 40 1f a0 0f d0 07 e8 03 88 13 f8 2a`) in the reference. **Index 4 is 1250 µs** (decided
2026-12-01): a pass with the op-amp warm-up takes about 1035 µs, longer than the reference's 1000 µs period, so
passes overran it and the real rate was below 1 kHz; 1250 µs gives every pass its full period. Deliberate
difference from the reference. Effective index: **6 on battery** (11 ms), otherwise the stored scan rate (0–4,
default 4 = 1.25 ms; out-of-range values mean 4). Index 5 is never selected.

Divider: a scan is requested on every compare, except every second compare when the index is 0 (so index 0 scans
every 20 ms) or when the index is 4 during dmk's interactive calibration (absent).

Timer interrupt (TIM2 CC1), on each compare match:

1. Clear the CC1 flag.
2. Next compare = this compare value + period (modulo 2^16). If the next compare is already behind the counter
   (that is, (next − counter) mod 2^16 > period, a late interrupt), set it to counter + period instead.
3. Count the divider; when it is reached, give the scan task a notification and request a context switch if that
   unblocked a higher-priority task.

The period grid is free-running: it is not reset by a scan, only by a rate change, a resume from power saving or
wake, which each set compare = counter + period.

**SOF lock is absent:** scans are not aligned to USB start-of-frame. The timer runs on its own 4 MHz count.

### Scan task loop and priority

The scan task runs at task priority 2, the same as the USB and keyboard tasks (configMAX_PRIORITIES = 4; tasks.md).
Each loop:

1. Apply pending calibration requests (none can be posted in ikarosu).
2. Hybrid power handling: power button, critical battery, power-off and sleep (hybrid.md). Switch clocks if the
   power source changed (above).
3. USB power saving (below).
4. If the effective scan rate or the calibrating flag changed since it was last applied: with the TIM2 interrupt
   disabled, set the new period, compare = counter + period, clear pending, re-enable.
5. **Raise own priority to 3**, then block until a scan notification (taking clears all pending notifications;
   missed ones are not counted). Raising *before* blocking means the wake preempts the USB and keyboard tasks at
   once instead of waiting for them to block.
6. Apply pending calibration requests again, then run one scan pass into the live matrix.
7. Publish changed rows (below).
8. **Drop back to priority 2**, then yield. A notification that arrived during the pass is kept, so an overrunning
   pass is followed immediately by the next one; the yield still lets same-priority consumers run between passes.

A USB resume also notifies the scan task (one extra pass right away).

### Publishing

The scan keeps the live physical matrix (5 rows × 15-bit column masks) and a "published" copy. After each pass,
for rows 0–4 in order: if the row differs from the published copy, send one per-row snapshot message (row index,
the row's full 15-bit state, and a "start of scan batch" flag on the first message of this pass) to the key queue
(48 entries, never blocks). If the queue is full, stop and retry the remaining rows after the next pass (with
their newest state); a row is marked published only when its message was accepted.

While dmk's interactive calibration runs, all-released is published instead of the live state (absent in
ikarosu).

On power-off and on entering sleep (hybrid.md) the queue is reset (pending messages dropped) and five all-released
row messages are queued (blocking until accepted), the first flagged as start of batch; the published copy and the
live matrix are cleared.

### USB power saving (scan paused)

Condition, checked every loop: not on battery, power saving enabled, output not Bluetooth, and (USB not mounted, or
suspended without the host having armed remote wakeup).

- **Main variant:** power saving is never enabled on USB power (the USB-wake feature), so scanning never pauses on
  USB: a keypress can always wake a suspended host (usb.md).
- **Recovery variant:** power saving follows the stored setting (EEPROM settings record, scan-rate byte bit 7,
  default on).

Entering: disable the CC1 interrupt, clear the flag and pending interrupt, drop pending notifications, PC14 and PC7
low (sensor board and op-amp off). Then re-check every 100 ms. Leaving: PC14 and PC7 high, wait 10 ms (analog
settle), compare = counter + period, clear the flag and pending interrupt, enable the TIM2 interrupt in the NVIC,
set the CC1 interrupt enable and the counter enable.

Entering power saving publishes nothing: the live matrix, the published copy and every key's decision state stay
as they were. A key held when the scan paused stays pressed for key processing until the first pass after the
pause.

### Battery, sleep and power-off (summary; hybrid.md owns this)

- Power-off: timer stopped, released matrix published, ADC disabled, PC14, PC7, PC8, PC6 low and every PB row and
  multiplexer pin low (mask 0xFC07). Power-on: PC14 high, ADC enabled if not auto-off (ADRDY cleared, ADEN set,
  no wait for ADRDY), wait 10 ms, rearm timer. Neither path resets the keys' decision state (calibration.md): only
  the live matrix and the published copy are cleared.
- Sleep (ikarosu: only from a critical battery or an explicit sleep request; no inactivity sleep): timer stopped,
  ADC disabled, PC14 and PC7 low, released matrix published. Optional wake probes (stored "matrix wake" setting,
  default off) at the stored sleep rate (1–10 Hz): power the sensor board, wait 10 ms, run one full pass into a
  scratch matrix; any pressed key wakes. A probe pass is a normal pass in every other respect (it feeds the rest
  sampling and key decision state of calibration.md).

## Inputs and outputs

- Inputs: PA1 analog level per cell; PC13 (power source); scan timer; settings snapshot (calibration.md).
- Outputs: the live matrix (5 × 15 bits), per-row snapshot messages, the pin levels above.

## State and lifetime

All RAM, lost at reset: live matrix, published copy, pending sample, applied oversampling flag, applied rate and
divider phase, "op-amp kept on" flag (always false in ikarosu). Nothing in this module is written to EEPROM.

### Scan timing record (for the diagnostic command)

Revised 2026-12-01 after the hardware failure. In builds with the diagnostic command (usb.md 7.5) the scan keeps,
in RAM, in 4 MHz ticks (16-bit, saturating at 0xFFFF where noted):

- warm-up of the latest pass: *t_on* to the first cell's ADSTART (so it includes step 6, the first discharge and
  the first row settle); the minimum and maximum of it since boot or the last diagnostic reset;
- pass duration of the latest pass: *t_on* to the PC7 write at the end of the pass; its maximum since boot or reset;
- op-amp off time before the latest pass: the previous pass's end-of-pass PC7 write to this pass's *t_on*,
  saturating (a pause in scanning reads 0xFFFF);
- count of passes ended by an ADC timeout, and count of invalid samples, since boot or reset (16-bit, saturating);
- count of completed passes since boot (32-bit, wrapping).

All are written by the scan task outside the interrupt-masked window of a cell, and only from RAM (same rule as
the scan routine). The timer is 16-bit: an interval is the 16-bit difference of two counter reads, which is valid
because none of these intervals exceeds 16 ms on USB; on battery the off time (about 11 ms) still fits.

The scan routine and the two lookup tables it reads on every cell (row masks, populated map) run from SRAM, not
flash: while the data EEPROM is being programmed (main variant, calibration.md), flash reads stall. Requirement:
nothing between discharge end and row release (the timed, interrupt-masked window) may touch flash. In the
reference, dmk's per-key decision code is in SRAM too, but ikarosu's factory-rule hooks (rest sampling, threshold
lookup) and the once-per-pass preparation before and after the cell loop are in flash; they run with interrupts
on, outside the timed window, so a stall there only lengthens a discharge (a minimum) or the pass
(`scripts/check_ramfunc.py` lists exactly which flash calls are allowed and why). An implementation may put all of
it in SRAM.

## Timing summary

| Item | USB | Battery |
|---|---|---|
| Timer resolution | 0.25 µs (4 MHz) | 0.25 µs |
| Op-amp warm-up (PC7 high → column 0 address write), revised 2026-12-01 | ≥ 100 µs | ≥ 200 µs |
| Discharge (PC8 high) | ≥ 2 µs from assertion | until ≥ 4 µs after previous release |
| Row settle before ADSTART | ≥ 2 µs | ≥ 25 µs |
| Conversion | 0.875 µs (3.5 µs with 4× OS) | 14 µs (56 µs with 4× OS) |
| Interrupts masked per cell | discharge end → row release | discharge end → ADSTART |
| Scan period | 1.25 ms default (10, 8, 4, 2 ms selectable by setting; index 0 effectively 20 ms) | 11 ms |
| ADC poll timeouts | about 5,000 polls each (step 6, step 9) | same |
| Power-saving / wake re-check | 100 ms; 10 ms settle on resume | sleep: per hybrid.md |

Waits are minimums: each is measured with the 4 MHz counter from the stated reference point, so a slower step
before it only shortens the remaining wait. A pass of 69 cells must fit in the scan period (1.25 ms) with room for the USB
and key tasks; the reference was not measured on hardware (an older, non-pipelined dmk was estimated at about
0.87 ms per pass, docs/dmk-scan-time-report.md). Revised 2026-12-01 after the hardware failure: the 100 µs warm-up
counts toward the pass; at about 6–7 µs per cell a USB pass is then roughly 0.55–0.6 ms. The scan records its own
timing (warm-up, pass duration, op-amp off time) for the diagnostic command (usb.md 7.5), so this can be read on
hardware instead of estimated.

## Edge cases and failure handling

- ADC never ready at init, or calibration never ends: bounded polls run out and initialisation continues; later
  samples then time out and are invalid (keys keep their state). No error is reported.
- ADSTP stuck (step 6) or EOC missing (step 9): invalid sample, see above.
- Late timer interrupt: compare re-based on the counter (no burst of catch-up scans).
- Pass longer than the period: the next pass starts immediately; missed notifications collapse into one.
- Key queue full: rows retried next pass with their latest state; no event is lost for good, but intermediate
  states can be skipped.
- Power source change mid-operation: handled between passes only.

## What is ikarosu-specific

- The per-key decision is ikarosu's factory-calibration rule when available (calibration.md, `patches/0002`):
  ikarosu's rest sampling is fed from the decision step of the pipeline (during the next cell's discharge, with
  interrupts on).
- Lookup tables in SRAM (`patches/0014`, upstream ad14041d).
- The scan never pauses on USB power in the main variant (`patches/0005`, USB wake).
- SOF lock is off (our config doesn't enable it); the debug feed is compiled out (`IKAROSU_TRIM`).
- Timing is upstream dmk's at the pin (pipelined scanner, 2 µs settle); our earlier builds used 3 µs settle and
  discharged with interrupts masked.
- Revised 2026-12-01 after the hardware failure: the op-amp warm-up before the first cell is explicit and fixed
  (100 µs USB, 200 µs battery); in the reference it was the side effect of its per-pass preparation and changed
  after the first 38 passes.

Absent (compiled out or unreachable in ikarosu): SOF lock; analog debug stream; analog snapshot (VIA 0x08 0xAC);
dmk's scan diagnostics and phase profiling (ikarosu's own timing record above replaces them, revised 2026-12-01);
dmk's interactive calibration (and with it the calibration divider, the op-amp-kept-on path and the all-released
publishing during calibration); VIA matrix-state query.

## Test vectors

Host-checkable (from the reference image or derived from this spec):

1. Tables *(ELF)*: row masks `01 00 02 00 04 00 00 04 00 08`; populated map
   `1d 1b 1d 1f 1d 1d 1f 1d 1f 1f 1f 1f 1f 1f 1f` (popcount sum 69); periods
   `10 27 40 1f a0 0f d0 07 e2 04 88 13 f8 2a` (index 4 = 1250 µs; the reference had `e8 03`).
2. Scan order: the sequence of (col, row) visited in one pass starts (0,0), (0,2), (0,3), (0,4), (1,0), (1,1),
   (1,3), (1,4), (2,0), (2,2), … and ends (14,3), (14,4); 69 entries; the multiplexer select lines switch between
   column 7's last cell (7,4) and column 8's first cell (8,0).
3. Multiplexer port writes: column c ∈ 0..14 sets PB12–14 to c mod 8, e.g. column 13 → PB12 = 1, PB13 = 0,
   PB14 = 1, select lines PC6 = 0, PB15 = 1.
4. Timer compare: period 4000 ticks; compare at 0xFF00 → next 0x0EA0 (wraps); if the interrupt runs when the
   counter is already 0x0F00, next becomes 0x0F00 + 4000 = 0x1EA0.
5. Divider: index 0 → a notification on compares 2, 4, 6, …; index 4 → every compare.
6. Publishing: previous published rows all 0, live row 3 = 0x2000 (RShift) → exactly one message for row 3,
   state 0x2000, start-of-batch set. Next pass unchanged → no message.
7. Invalid sample for a key whose logical state is pressed → its matrix bit stays 1.
8. Oversampling: battery + battery-oversampling on → OVSE set; USB at index 4 with oversampling requested → off;
   USB at index 3 with oversampling requested → on.
9. Op-amp warm-up (revised 2026-12-01 after the hardware failure), in the host register model: in every pass,
   including the first pass after reset, the PC7-high write comes before the column-0 multiplexer write, and the
   timer advances by at least 400 ticks (USB) / 800 ticks (battery) between them; interrupts are enabled in that
   interval; no cell is strobed before the column-0 write. A simulated interrupt of 50 µs inside the warm-up
   delays the column-0 write by at most 50 µs beyond the minimum, never shortens it.

On hardware, after any change to the first cell's timing (revised 2026-12-01): with no key touched, read
`0xF0 02` kinds 0–2 and 5–7 for row 0 (usb.md 7.5) for 60 s. Pass: Ctrl (index 0) has a factory threshold
(kind 3 ≠ 0), its learned rest (kind 5) is within the spread of the other row-0 keys' rests, its maximum (kind 2)
is below its threshold − 50, and its change count (kind 7) is 0. Read `0xF0 04` too: minimum warm-up ≥ 400 ticks.

On hardware (a second reader, Phase 2 review): a logic analyser on PC8, PB0, PA1-trigger (or ADC start via a
spare GPIO in a test build) should show discharge ≥ 2 µs, strobe-to-ADSTART ≥ 2 µs, one strobe per populated cell,
69 strobes per pass, passes every 1.25 ms on USB.

## Open questions

1. **Battery ADC enable:** the reference leaves ADEN = 0 on battery and relies on AUTOFF + ADSTART. Replicate
   exactly, or keep ADEN = 1 with AUTOFF as RM0376 describes? Needs a battery-mode check on the test keyboard
   (every key on battery), and a look at whether battery readings are valid or all timeouts.
2. **Scan-timing decision** (REENGINEER.md): the reference runs upstream's timing (2 µs settle, discharge during
   processing). The factory rule learns the rest level live, so it adapts; actuation depth relative to stock with
   this timing has been checked only by feel ("it works").
3. **Pass duration:** not measured for the reference. Measure (GPIO toggle or timer capture) before deciding
   whether a faster implementation may shorten discharge or settle; any change alters readings.
4. Settled (2026-12-01): every ADC wait is bounded; recovery and reset rule in "ADC states".
5. **Scan-rate settings:** nothing in ikarosu can change the stored scan rate or oversampling; they only come from
   a settings record left by an earlier firmware. Keep honouring them, or fix 1 kHz/off?
6. **Index 0 = 20 ms** (divider 2 on a 10 ms period) looks unintended upstream; keep for equivalence or treat
   index 0 as 10 ms?
7. **PD2 low at every pass:** meaning not documented here (stock does it); hybrid.md should say what PD2 is.
8. **Op-amp warm-up value** (revised 2026-12-01 after the hardware failure). 100 µs / 200 µs are chosen to be no
   shorter than the reference ever was, not measured. Settle on the test keyboard with the diagnostic: in a test
   build where the warm-up is a build constant, read Ctrl's latest/min/max (`0xF0 02` kinds 0–2) next to its
   row-0 neighbours at warm-ups of 10, 25, 50, 100, 200 µs (one flash each, the user's OK for each). The value is
   right when Ctrl's readings no longer change with a longer warm-up. If Ctrl still reads high at 200 µs, the
   cause is elsewhere (the op-amp off time between passes, which upstream also found shifts this cell: compare
   `0xF0 04`'s off time with the reference's, about 0.4–0.5 ms at 1 kHz, estimated); measure before changing
   anything else.
