> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Tasks: RTOS configuration, tasks, priorities, stacks, queues, ownership, startup order

Spec for the clean-room rewrite (REENGINEER.md, Phase 2). Behaviour only. The RTOS stays FreeRTOS (MIT), with
its upstream Cortex-M0 port; FreeRTOS configuration names below are FreeRTOS's own interface. Reference: tag
`ref-dmk-6cdd1ce`, main variant unless marked; sizes marked *(ELF)* come from the reference ELF.

Related: [platform.md](platform.md) (everything before the scheduler, clocks, interrupts), ec-scan.md,
hybrid.md, usb.md, vial.md, keys.md, indicators.md, [eeprom.md](eeprom.md).

## Purpose

Fix how the keyboard's work is split into execution contexts, which context owns which hardware and state,
how they hand data to each other, and the order everything starts in. The goals the reference meets and the
rewrite must keep: a scan every 1 ms that is never delayed by key processing or USB work; no lost key edges;
EEPROM written by one context only; USB stack touched by one context only.

## RTOS configuration (reference)

| Setting | Value | Why it matters |
|---|---|---|
| Preemption | on | ISRs wake tasks immediately |
| Time slicing | **off** | the scan task must not be round-robined out mid-scan by a tick when a peer of equal priority is ready (measured: doubled scan work time and missed scans) |
| Priorities | 4 levels (0–3) | idle 0; tasks 2; scan task 3 while waiting for and doing a scan |
| Tick | 1,000 Hz | all timeouts below are in ms = ticks |
| Tickless idle | on, sleep after ≥ 2 idle ticks | [platform.md](platform.md) |
| Idle hook | on: WFI | |
| Allocation | static only; no heap, no dynamic allocation | |
| Timers / timer task | off | |
| Mutexes, counting semaphores, queue sets | off | |
| Stack overflow check | method 2 (pattern check at every switch); hook = system reset | |
| Malloc-failed hook | present, counts only (never called: no heap) | |
| Assert | system reset | Deliberate difference from the reference: it masks interrupts and loops forever |
| Priority set API | on (the scan task changes its own priority) | |
| Task notifications | used as the wake mechanism everywhere | |

## Tasks

| Task (role) | Priority | Stack *(ELF)* | Created | Role |
|---|---|---|---|---|
| USB | 2 | 512 words = 2,048 B | 1st, inside USB init in `main` | owns the USB device stack; drains the report queue; PFU vendor channel; Vial/VIA requests; tide; every runtime EEPROM write; tears USB down / brings it up on battery transitions |
| Key | 2 | 384 words = 1,536 B | 2nd | keymap load at start; turns matrix events into key actions and HID reports; LED and indicator timing; presence-chord and ANSI-mode hooks |
| Scan | 2, raised to 3 around each scan | 256 words = 1,024 B | 3rd | TIM2 scan clock, ADC, sensor power, the EC scan; publishes row changes; Hybrid power/radio/battery service, sleep and off states; core-clock switching; applies calibration start/finish requests |
| Idle | 0 | 80 words = 320 B | by the scheduler | WFI; tickless sleep |

Task control blocks: 76 B each *(ELF)*. No other tasks exist (no RGB, split, timer, debug-console, MIDI tasks).

### Which task runs first

All three application tasks are created before the scheduler starts, at equal priority 2. FreeRTOS starts the
most recently created task of the highest priority: the **scan task runs first**. It configures TIM2 and the
Hybrid's SPI link (ending the PD2 HIGH phase), then blocks waiting for the first scan tick; then the key task
runs (keymap load from EEPROM), then the USB task.

### Scan task loop

Once per pass (details of each step in ec-scan.md and hybrid.md):

1. Apply a pending calibration start/finish request (requests are posted by other tasks into a one-byte mailbox
   under a critical section; only the scan task acts on them, at a scan boundary). In ikarosu nothing posts a
   request (no VIA calibration menu), so this step never fires; the only calibration restart left is the scan's
   own retry when a baseline capture misses a sample, which can only happen during a run.
2. Hybrid service: critical-battery poll, power-button poll; off / sleep / wake state machine. In those states
   the task waits on its notification with timeouts (50 ms in USB soft-off; 1 s or the wake-probe period while
   sleeping, shorter while the power button is held: hybrid.md) instead of scanning, and may switch the core
   clock.
3. Select the core clock for the power source (4 MHz on battery, 32 MHz on USB): a single interrupt-masked
   critical section (PLL relock, TIM2 prescaler, ADC clock, SysTick).
4. USB power saving (host gone or suspended without remote wakeup, not on Bluetooth output, not on battery):
   stop TIM2 interrupts, power down the sensor board and op-amp, sleep 100 ms, repeat. On exit: power up,
   wait 10 ms, restart the scan clock. Main variant: power saving never applies on USB power (so a keypress
   always wakes a suspended host). Recovery variant: it applies when the settings record's power-saving bit is
   set, which is the default ([eeprom.md](eeprom.md), [dip.md](dip.md), hybrid.md).
5. If the scan-rate setting or calibration mode changed: re-arm TIM2 with the new period (interrupt masked in
   NVIC meanwhile).
6. **Raise own priority to 3**, then block on the task notification (no timeout). TIM2's compare interrupt
   notifies it every scan period (1 ms at the default rate; every second period while calibrating at 1 kHz).
   The raised priority makes the wake preempt a running USB or key task immediately; at equal priority the wake
   was measured up to ~0.9 ms late.
7. Apply a pending calibration request; run one full scan (RAM code).
8. For each row 0..4: if its 15-bit state differs from what was last published, send one row event to the
   matrix queue **without blocking**. On a full queue stop publishing for this scan; the unsent rows go out on
   the next scan from their newest state. While calibrating, publish all rows as released.
9. **Drop back to priority 2 and yield**, so a ready key or USB task runs before the next scan even when the
   scan overran its period. Notifications that arrived meanwhile are kept (a late scan starts at once, not one
   period later).

### Key task loop

1. Compute the next deadline: the earliest of the LED/indicator timeouts and the platform indicator timeout
   (hold-tap, one-shot, combos, mouse, macros and encoders are compiled out). At least 1 tick.
2. Block on the matrix queue until the deadline. On receipt, expand each row event into per-key edges (columns
   ascending, only changed bits), and process them in order; drain the queue without blocking.
3. Before the first key of each new scan batch, and after the queue drains, flush the batched USB report
   (keys.md, usb.md), so all edges of one scan go out as one report where possible.

### USB task loop

Each pass, in this order:

1. Battery transition (Hybrid): on battery and USB still up → mask the USB interrupt, publish "unplugged" to the
   device stack, run it once, de-initialise it, reset and power down the USB peripheral (USB_CNTR FRES | PDWN),
   gate the USB and CRS clocks, turn HSI48 off, enable the SYSCFG clock and clear SYSCFG_CFGR3 ENREF_HSI48,
   ENBUF_VREFINT_ADC and ENBUF_SENSOR_ADC; resume LEDs. Back on USB power → until the scan task has restored the
   32 MHz clock, each pass only checks the clock and waits 1 ms on the notification, skipping steps 2–7; then
   ENREF_HSI48, HSI48 on (wait ready), USB and CRS clocks on, re-initialise the device stack.
2. Run the device stack's event processing (non-blocking).
3. Host-presence LED handling: when not mounted, not on battery and not on Bluetooth output, LEDs may be put to
   their suspended state, but only when power saving applies (step 4 of the scan loop): never in the main
   variant on USB power; by default in the recovery variant. They resume when the host mounts.
4. Report queue: if a resync is pending and the queue is empty, re-queue the latest keyboard and consumer state.
   Then send **at most one** queued report, only if mounted, not suspended and the HID endpoint is ready; remove
   it from the queue only once the stack accepted it.
5. PFU vendor channel: send queued replies; perform the E0 handoff once 50 ms have passed since the E0 request
   was handled (its acknowledgement is queued at that moment) and no reply is waiting ([eeprom.md](eeprom.md)).
6. Main variant: send a pending Vial reply; send one queued tide event if the vendor channel is idle;
   EEPROM service: settings record save (500 ms after the last change), keymap-slot save scheduling (500 ms after
   the last Vial change), one keymap-slot word per pass ([eeprom.md](eeprom.md)).
7. Block on the task notification for: 1 ms while not mounted (enumeration must keep moving even if an event
   notification was coalesced), 2 ms while mounted, 100 ms while USB is shut down on battery. USB interrupt
   events and report producers notify the task, so it usually wakes earlier.

Vendor, Vial and HID-output (LED) requests are handled inside step 2, in the USB task's context, never in the
interrupt.

## Interrupts

| IRQ | Priority (0 = highest) | Work in the ISR | Wakes |
|---|---|---|---|
| USB | 2 | device-stack interrupt handling; queues events | USB task (notify) |
| TIM2 | 3 | clear CC1IF, advance CCR1 by one period (restart from CNT if the compare was missed), every Nth fire notify | scan task |
| SPI1 | 0 | one byte of the Bluetooth module protocol; on a link-up notification while asleep, notify | scan task |
| EXTI4_15 | 3 | clear EXTI5/EXTI13 pending; notify if sleep wake is armed | scan task |
| LPTIM1 | 3 | clear ARRM (only used around STOP) | none |
| SysTick, PendSV | 3 | RTOS | |

Every priority is written explicitly before the IRQ is enabled. Deliberate difference from the reference: it
never writes the SPI1 and LPTIM1 priorities, so both run at the reset value 0 or whatever Bank 1 left
([platform.md](platform.md), hybrid.md).

All "notify" calls are FreeRTOS from-ISR task notifications with a yield-from-ISR when a higher-priority task
was woken. The device stack's event hook also notifies the USB task when an event is raised from task context.

## Queues and other channels

| Channel | Producer(s) → consumer | Depth × size *(ELF)* | Full / overflow behaviour |
|---|---|---|---|
| Matrix event queue | scan task → key task | 48 × 3 B | scan task never blocks on it while scanning: stops and retries next scan. When the keyboard powers off or sleeps, the scan task **empties it**, then posts an all-released event for every row, blocking until each fits |
| HID report queue | key task (and any task that sends a report, e.g. the Hybrid's output release in the scan task) → USB task | main 12, recovery 16 × 42 B (report kind + full keyboard report incl. NKRO bitmap, or a consumer usage) | producer tries up to 8 times with a 1 ms block each while mounted and not suspended; then drops the report and sets "resync pending" (the USB task later re-queues the latest full state). Not mounted or suspended: nothing is queued; if suspended and remote wakeup is allowed, a wakeup is signalled first. Bluetooth output bypasses this queue |
| Device-stack event queue | USB ISR → USB task | 8 × 12 B | device-stack behaviour |
| Vendor replies | USB task only | up to 3 × 64 B | a new request is ignored while replies or a handoff are pending |
| Vial reply | USB task only | 1 × 32 B | no new request is taken while a reply waits (usb.md 7.3; deliberate difference from the reference, which overwrites it) |
| Bluetooth input packets | key task (reports), scan task (output release) → SPI1 ISR | 8 × 8 B ring | when full, replaced by two packets: the latest keyboard state and the latest consumer state; packets offered while a radio control request is pending are dropped (hybrid.md); guarded by interrupt-masking critical sections |
| Calibration request mailbox | any task → scan task | 1 byte | latest request wins |
| Task notifications | TIM2/EXTI/SPI ISRs and the USB resume callback → scan task; USB ISR and report producers → USB task | counting | |

Row event content (the contract between scan and key tasks): row index 0–4; a flag "row snapshot"; a flag
"first row event of this scan"; the row's full 15-bit column state (bit n = column n pressed). The key task keeps
its own copy of each row and derives edges by difference, so a lost intermediate state never leaves a key stuck.

## Ownership

| Resource / state | Owner (writes) | Others |
|---|---|---|
| Device stack (init, deinit, event processing, endpoint writes) | USB task | report producers only enqueue; init happens once in `main` before the scheduler |
| USB peripheral, CRS, HSI48 enable | `main` at boot, then USB task | |
| Core clock tree, TIM2, ADC, sensor power GPIO, EXTI wake lines, STOP | scan task | USB task waits for 32 MHz before re-enabling USB |
| Calibration and threshold tables in RAM | scan task | settings save snapshots them under a critical section |
| Bluetooth module link state | SPI1 ISR + scan task (service) + key task (profile keys) | shared under interrupt-masked critical sections |
| Keymap, combos, macros in RAM | USB task (Vial writes) | key task reads |
| Data EEPROM | USB task (all runtime writes); `main` before the scheduler (SW6 byte only) | scan task reads factory tables; key task reads keymap slots once at start |
| LEDs | key task (timeouts, indicators); USB task (suspend/resume, host LED reports) | |
| Presence chord state | key task (matrix hook) | USB task asks |
| Tide session state | USB task; key task (key hook) | key-hook updates in a critical section; USB-side work with the scheduler suspended |

## Critical sections and scheduler suspension

- Interrupt-masking critical sections (PRIMASK, nestable) guard all shared RAM state; they must stay short.
  The longest are the core-clock switch (waits for PLL lock and ADC disable) and the settings snapshot (copies
  336 B).
- Scheduler suspension, interrupts on: tide request handling (HMAC-SHA-256, a few ms, plus up to 9 EEPROM word
  writes when pairing) and tide event encryption (ChaCha20). This keeps the key task out of the tide state
  while the scan clock and USB interrupts still run.
- From the first RTOS object creation in `main` until the first task starts, interrupts are masked (FreeRTOS's pre-scheduler critical nesting). USB interrupts raised by the
  early USB connect wait until then.

## Startup order

1. Reset sequence and platform init: SW6, PD2, clocks, matrix hardware, settings record load
   ([platform.md](platform.md)).
2. LED GPIO init (both LEDs off).
3. USB init: create the HID report queue; initialise the device stack (USB peripheral, D+ pull-up: the host
   sees the device attach here); create the USB task. Clear the report state.
4. Create the matrix event queue.
5. Create the key task, then the scan task.
   With static allocation these cannot fail; if one does anyway, system reset. Deliberate difference from the
   reference: it hangs with interrupts masked.
6. Early-init hooks: none in ikarosu.
7. Start the scheduler (SysTick at 1 kHz; idle task created). Scan task, key task, USB task run in that order.

The keymap is loaded by the key task, after the scheduler starts and after the USB device has attached; the
first reports can only come after it, because the key task processes no events before.

## Stack worst cases (static analysis of the reference)

Method: frame sizes from the disassembly (push lists, SP adjustments), worst path over the call graph; indirect
calls resolved by hand (device-stack class callbacks, hook-table subscribers). Plus 64 B per task for the
exception frame and the saved context at a switch. Script: scratch `tools/stack.py` of the spec writer
(not committed). Treat as estimates; confirm with high-water marks on hardware (open question 1).

| Context | Size | Worst path found | Main | Recovery |
|---|---|---|---|---|
| USB task | 2,048 | device-stack task → class control/transfer callback → vendor request → tide HMAC-SHA-256 | ≈ 1,100 + 64 B | ≈ 780 + 64 B (no tide) |
| USB task, other | | settings-record save (336 B record on the stack) | 568 + 64 B | n/a |
| Key task | 1,536 | key event → hook subscriber (Bluetooth profile key) → power-off request → Hybrid service → report enqueue | ≈ 450 + 64 B | ≈ 470 + 64 B |
| Scan task | 1,024 | Hybrid power-off chain → report enqueue; the scan itself is 440 B | ≈ 500 + 64 B | ≈ 510 + 64 B |
| Idle | 320 | tick bookkeeping | 112 + 64 B | same |
| MSP | 3,744 (main) / 5,492 (rec) | `main` before the scheduler 144 B; afterwards nested ISRs SPI1 (88) over USB (216) over TIM2/SysTick (≤ 56), with 32 B hardware frames each | ≈ 520 B | same |

Rule for the rewrite: keep at least 25 % headroom per task after measuring; the stack-overflow hook resets.

## Edge cases and failure handling

- Matrix queue full: no event is lost in effect (rows are retried from their newest state); intermediate
  presses shorter than the backlog can be missed.
- Report queue full for 8 ms: the report is dropped and full state is resent later; the key task can block up
  to 8 ms per report while the host is not polling.
- Stack overflow detected at a context switch: system reset (Bank 1, then us again).
- RTOS assert: system reset (Bank 1, then us again). Deliberate difference from the reference: it masks
  interrupts and hangs, so the keyboard is dead until power is removed.
- Calibration overruns (scan longer than its period): the scan task never blocks; the priority drop and yield
  in step 9 still let key and USB work run each pass.

## What is ikarosu-specific

- Recovery variant report queue depth 16, main 12 (RAM for Vial).
- No heap at all; everything static (size audit).
- E0 handoff, tide, presence and Vial gating run in the USB task (ours).
- Absent (compiled out): RGB task, split-keyboard tasks and their queues, timer task, mutexes, debug console
  output and its formatting, MIDI, mouse, gamepad, encoders, hold-tap, one-shot, combos, macros processing.

## Test vectors

Host-checkable:

1. Row-event expansion: previous rows all 0; events (row 2, state `0x0005`, first) then (row 0, state `0x4000`)
   → key edges in order: (2,0) press, (2,2) press, (0,14) press. Then (row 2, state `0x0004`, first) →
   (2,0) release only.
2. Overflow retry: queue capacity 1; scan publishes rows 0 and 1 changed → only row 0 sent; next scan with the
   same states → row 1 sent; with row 1 changed again meanwhile → its newest state sent.
3. Power-off flush: queue holding 5 stale events → after power-off, the queue holds exactly 5 all-released row
   events (rows 0–4, the first flagged as scan start).
4. Report enqueue: queue full, host not polling → producer returns after 8 × 1 ms; resync flag set; once the
   queue empties, the next USB pass queues {latest keyboard report, latest consumer usage}.
5. Scheduling (simulated FreeRTOS on host or target trace): with the key task busy for 3 ms, TIM2 fires at
   t = 1 ms → scan task runs at t = 1 ms (not after the key task blocks).

## Open questions

1. Measure stack high-water marks on the test keyboard (the high-water API is compiled in) under tide pairing,
   Vial saves, Bluetooth profile switching and power-off, to confirm the static estimates.
2. Should the rewrite keep "scan task at priority 2, raised to 3 around the scan", or simply run the scan task
   at 3 with an explicit yield? The reference's form exists for dmk's generic task layout.
3. The key task can block up to 8 ms on the report queue; on a host that stopped polling this delays LED and
   presence processing. Accept, or make enqueue non-blocking with resync?
