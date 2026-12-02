> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Spec: Hybrid power and Bluetooth (power source, radio link, profiles, OFF/STOP, wake)

Status: written 2026-12-01 from the reference build `ref-dmk-6cdd1ce` (main image byte-identical to the saved
reference; recovery rebuilt from the same tree). Board: HHKB Professional HYBRID Type-S JIS: STM32L072 plus an
nRF52832 radio module (Kaga FEI EC2832 on our units) that runs PFU's own radio firmware (the nRF section of the
official A2.49 update; we never change it).

The radio-link protocol and the STOP wake sequence were worked out by l3tnun (hhkb_hybrid, MIT) and adapted by
dmk; credit both in CREDITS.md (REENGINEER.md Phase 5). This spec describes the behaviour on the wire and on the
pins, not their code.

Related specs: [usb.md](usb.md), [ec-scan.md](ec-scan.md) (scan timer, sensor power, battery scan rate),
[keys.md](keys.md), [indicators.md](indicators.md) (LED ownership), [eeprom.md](eeprom.md) (settings record),
[tasks.md](tasks.md), [platform.md](platform.md) (32 MHz clock tree).

## 1. Purpose

- Know whether the keyboard runs on USB power or on battery, and run the right clock and USB state for each.
- Send keyboard and consumer-key state to the radio when output is Bluetooth; let the user select and pair the
  four Bluetooth profiles and switch output between USB and Bluetooth.
- Handle the power button: profile display, power OFF, wake.
- OFF on battery is STOP mode with button and USB-power wake. No automatic sleep in any ikarosu build.

## 2. Pins and peripherals

| Pin | Direction | Function |
|---|---|---|
| PC13 | input, no pull set by firmware | power source: **high = battery**, low = USB power |
| PC5 | input, pull-up | power button, **low = pressed** |
| PB7, PB8, PB9 | inputs, pull-up | battery level thresholds, active low (section 6) |
| PA15 | AF0 SPI1_NSS | radio chip select (radio is SPI master) |
| PB3 | AF0 SPI1_SCK | radio clock |
| PB4 | AF0 SPI1_MISO, very high speed | MCU -> radio data |
| PB5 | AF0 SPI1_MOSI | radio -> MCU data |
| PB6 | output push-pull, idle high | "attention" request to the radio: a low pulse asks it to poll |
| PD2 | output push-pull | driven **high** as early as possible after reset (before clock setup), driven **low** once the SPI slave and its interrupt are ready (meaning: section 16 Q1) |
| PA8 / PA9 | LED 0 (blue) / LED 1 (orange) | owned by indicators.md; overridden as in section 10 |
| PC14, PC7, PC8, PC6, PB0-2, PB10-15 | EC sensor power, OpAmp, discharge, mux, rows | owned by ec-scan.md; this spec only switches them off for OFF/STOP |

SPI1: slave, mode 3 (CPOL = 1, CPHA = 1), 8-bit frames, MSB first, hardware NSS, receive-not-empty interrupt
enabled; the transmit-empty interrupt is enabled only while a reply is being sent. The SPI1 interrupt is set
explicitly to NVIC priority 0 (highest), so each reply byte is loaded before the radio clocks it out. Deliberate
difference from the reference: it never sets the priority and relies on the reset value 0. The transmit register
is primed with 0x00.

## 3. Power source, clocks and USB

- `on battery` = PC13 high, read live wherever needed (no debounce).
- System clock: on battery 4 MHz (HSI16 divided by 4, PLL x4 /4); on USB power 32 MHz (HSI16, PLL x4 /2). The
  matrix task checks the source on every pass and switches when it differs (with the scan timer stopped and the ADC
  disabled; flash latency 1 wait state during the switch, 0 at 4 MHz, 1 at 32 MHz; SysTick reloaded; ADC clock and
  auto-off adapted, ec-scan.md). The USB peripheral needs 32 MHz: USB re-initialization waits for it (usb.md 9.3).
- On battery the USB device stack is torn down and the USB, CRS and HSI48 clocks are off (usb.md 9.3). On USB power
  it is always up, also while OFF ("soft-OFF", 8.3).
- Battery scan rate: fixed 11 ms per scan on battery regardless of the configured rate (ec-scan.md).
- USB power saving: never on USB power in main (usb.md 10); it never applies on battery or with Bluetooth output.

## 4. Output selection

Revised 2026-12-01 (user decision): **the output changes only when the user says so.** Plugging or unplugging
USB only changes where the power comes from. Deliberate difference from the reference, where battery power always
meant Bluetooth output and USB power returned the output to USB unless a profile had been chosen on USB power.

- **Output choice**, USB or Bluetooth, stored in the settings record (eeprom.md, byte 321 bit 5: 1 = Bluetooth),
  so a reset keeps it. Default (no record, or bit clear): USB.
- Set to **Bluetooth** by: selecting a profile (Fn+Ctrl+1–4, keycodes 0x7E02–0x7E05), pairing (Fn+Q and the other
  pair keycodes), and the output toggle from USB. Set to **USB** by: Fn+Ctrl+0 (0x7E11) and the output toggle from
  Bluetooth. Nothing else changes it: not power source changes, not wake, not reset, not the radio connecting or
  disconnecting.
- `output is Bluetooth` = the output choice is Bluetooth, on either power source.
- On battery with the output choice USB, keys go nowhere: the keyboard scans, the indicators work, the profile
  and pair keys work (they set the choice to Bluetooth), and nothing is typed. No automatic fallback.
- Keyboard and consumer state go to the radio when output is Bluetooth (usb.md 8.1 "Bluetooth diversion"), else
  to USB.
- bada-tide is refused while output is Bluetooth (docs/tide.md).
- A change of the output choice is saved like the last-used profile (eeprom.md: the deferred record writer); it
  happens only on the user's keys, so it adds no wear from power changes.

**Toggle output** (keycode 0x7E10, button short action 5; and in main Fn+Ctrl+0 = keycode 0x7E11, which only ever
sets USB):

1. Send an all-released keyboard state and consumer release on the current output.
2. If output is Bluetooth: let the radio fetch the queued packets (service the link every 1 ms, up to 40 ms, until
   the input queue is empty); request "idle" (5.5) unless another control request is pending; set the output
   choice to USB.
3. Else (output USB, toggle only): only if the radio has said hello (5.3), set the output choice to Bluetooth and
   request "select" of the last-used profile. Without hello: nothing changes.
4. Send an all-released state again on the (new) output.

**Power source changes** (seen by the link service, 5.7) never change the output. To battery: if output is
Bluetooth, an automatic selection of the last-used profile becomes due (reconnecting to the chosen profile, not a
switch). To USB power: nothing changes for the output or the radio; if output is Bluetooth the connection stays up.

## 5. The radio link at the wire level

### 5.1 Roles and framing

The radio is the SPI master and starts every exchange; the MCU never clocks. The MCU can only ask for attention by
pulsing PB6 low (5.6). An exchange is one NSS-low period. The first byte the radio sends is a **command**; the
MCU's reply, if any, follows on MISO:

```
MOSI: cmd   x     x     x   ...
MISO: 00    AA    p0    p1  ...  pN-1  00 00 ...
```

The byte on MISO during the command is whatever was left in the transmit register (0x00 after every completed
reply). The reply is the marker 0xAA followed by N payload bytes, then 0x00 for any further clocks; then the
transmit-empty interrupt is disabled again. Bytes the radio sends while a reply is being sent are ignored, except
the value byte of a notification (5.4). Command 0x00 and unknown commands get no reply. A receive overrun discards
the byte (read data and status to clear it).

Every received byte resets the attention back-off (5.6); an overrun does not.

The reply state is not tied to NSS. If the radio ends an exchange before the whole reply was clocked out, the
remaining reply bytes go out at the start of the next exchange, and that exchange's command byte is ignored like any
byte received during a reply.

### 5.2 Commands from the radio and replies

| Cmd | Name | MCU reply payload | Effect |
|---|---|---|---|
| 0x01 | hello | `E5` (1 byte) | radio is up: "hello seen" (RAM, never cleared until reset) |
| 0x02 | poll | 8 bytes, chosen in this order: (a) control request pending: `40` (pair or idle) or `10` (select), then 7 x `00`; marks it "polled"; (b) battery report pending: `80` + 7 x `00`; clears pending; (c) input queue not empty: the oldest 8-byte input packet, removed; (d) otherwise the current keyboard packet | |
| 0x03 | control follow-up (pair / idle) | only if a pair or idle request is pending **and** was polled: pair -> `01 slot` (2 bytes); idle -> `10 00` (2 bytes). Clears the request. Otherwise no reply. | |
| 0x05 | battery | 1 byte: last reported level (0, 5, 15, 100; `FF` before the first report) | |
| 0x06 | select follow-up | only if a select request is pending and polled: `slot` (1 byte); clears it. Otherwise no reply. | |
| 0x83, 0x85, 0x61, 0x93 | notification | none | the **next** received byte is its value (5.4) |

### 5.3 Input packets (MCU -> radio, 8 bytes, via poll)

- Keyboard: `01 mods k1 k2 k3 k4 k5 k6` (the six key slots of the keyboard state, keys.md; no reserved byte,
  no NKRO). The "current keyboard packet" starts as `01 00 00 00 00 00 00 00`.
- Consumer: `02 r2 r3 r4 r5 00 00 00`: four bytes of consumer bits, one per report ID 2-5 of the radio's own
  BLE report map. At most one bit is set (one usage at a time); all zero = release. Map (bit 0..7):

| Byte | Usages, bit 0 to bit 7 |
|---|---|
| r2 | 0x06F, 0x070, 0x030, 0x0B7, 0x0E2, 0x0E9, 0x0EA, 0x0B8 |
| r3 | 0x087, 0x18A, 0x192, 0x088, 0x196, 0x221, 0x223, 0x224 |
| r4 | 0x225, 0x226, 0x227, 0x22A, 0x0CD, 0x0B5, 0x0B6, 0x153 |
| r5 | 0x154, 0x155, 0x206, 0x0B2, 0x0B3, 0x0B4, 0x003, 0x152 |

  (Dumped from the image; this map is the radio firmware's, not the USB descriptor's.) A usage not in the map is
  dropped (reported as not sent).

- Input queue: FIFO of 8 packets of 8 bytes, keyboard and consumer packets mixed in event order. Each new
  keyboard state updates the current keyboard packet and is queued; each consumer event updates the remembered
  consumer bits and is queued.
- Queue full when a packet arrives (radio stalled): replace the whole queue by exactly two packets, the current
  keyboard packet and the current consumer packet (latest full states, releases included). The new packet is not
  queued separately (its content is in those states).
- While any control request is pending, keyboard and consumer events for the radio are **discarded** (neither the
  current packet nor the queue changes).

### 5.4 Notifications (radio -> MCU)

Command 0x83 followed by a value byte:

| Value | Meaning | MCU state change |
|---|---|---|
| 0x02 | pairing started (advertising) | pairing on, pairing-active on, active slot none |
| 0x01 | disconnected | pairing and pairing-active off, active slot none, "disconnected" set, "disconnected since" = now |
| `s3` with s = 0-3 (0x03, 0x13, 0x23, 0x33) | connected to profile s | pairing and pairing-active off, active slot s, "disconnected" cleared, link-wake flag set (notifies the matrix task when its wake interrupts are armed, that is while sleeping or OFF), profile display of slot s for 3 s, and if a battery level was ever reported, report it again |
| other | none | |

Values after 0x85, 0x61, 0x93 are consumed and ignored.

### 5.5 Control requests (MCU -> radio)

At most one control request is pending at a time. The MCU announces it in the next poll; the radio answers with the
follow-up command:

| Request | Poll reply byte 0 | Follow-up cmd | Follow-up payload |
|---|---|---|---|
| select profile s | 0x10 | 0x06 | `s` |
| pair profile s | 0x40 | 0x03 | `01 s` |
| idle (disconnect / stop advertising) | 0x40 | 0x03 | `10 00` |

**Request a profile** (select or pair, s = 0-3) is refused if s > 3, the radio has not said hello, or a control
request is already pending. Otherwise:

1. send an all-released state on the current output;
2. set the output choice to Bluetooth, on either power source (section 4);
3. atomically: clear the current keyboard packet (`01 00 ...`) and consumer bits, reset the input queue to the two
   released packets, reset the attention back-off, set the request (not yet polled), pairing flag = (pair),
   pairing-active off, display slot = s, profile display for 3 s;
4. automatic selection no longer due, "disconnected" cleared; if the matrix is sleeping, wake it (8.2);
5. remember s as the last-used profile (EEPROM, section 11).

### 5.6 Attention line (PB6)

When the radio has said hello and there is something to fetch (input queue not empty, a control request pending, or
a battery report pending), the link service pulls PB6 low for the attention pulse length (a busy wait) and releases
it high. The pulse length is a build setting, default **1600 µs**, timed with a timer (not a loop count), at both 4
and 32 MHz. Revised 2026-12-01 after the first battery test (the radio link stalled; cause unknown): the reference's
pulse is about 1.6 ms (its microsecond loop is miscalibrated: it assumes 4 cycles per pass and takes about 13), and
the radio is only known to accept that length, so the default matches it. An earlier revision of this spec asked
for a true 500 µs; that is now one value of the build setting, to be tried on hardware (open questions). Rate limit: at most one pulse per 5 ms for
the first 5 pulses since the back-off was last reset, then at most one per 100 ms. The back-off is reset by any byte
from the radio, by every packet queued, and by every new control request. The service runs on every matrix-task pass (each scan: 1 ms on USB power, 11 ms on battery),
in the waits of the power-off and toggle procedures (every 1 ms), and in soft-OFF.

### 5.7 Link service (called from the matrix task)

Each call (skipped entirely while OFF, unless a power-off or OFF idle exchange is in progress):

1. Track the power source (first call: just record it); on a change apply section 4 "power source changes".
2. Automatic selection: if powered, not sleeping, no power-off in progress, output is Bluetooth, selection due,
   hello seen, no control request pending: request "select" of the last-used profile. Selection is due at reset,
   after waking from OFF, on every change to battery, and after a sleep wake if output is Bluetooth and no profile is
   connected and no pairing/select is in flight (8.2). It stops being due when a profile request is accepted and
   when an idle exchange starts (power-off, sleep).
3. If a profile is connected and differs from the last-used profile, the last-used profile becomes it.
4. Battery sampling once per 1000 ms (6).
5. Attention pulse if due (5.6).

## 6. Battery level

| PB9 | PB8 | PB7 | Level |
|---|---|---|---|
| low | x | x | 0 (critical) |
| high | low | x | 5 |
| high | high | low | 15 |
| high | high | high | 100 |

On USB power the level is always 100. Sampled once per second; a new level is reported only after 3 consecutive
equal samples (so the first report is about 3 s after reset). Reporting = remember it, and mark a battery report
pending (radio fetches it via poll `80` then command 0x05).

**Critical battery** = on battery and PB9 low, read live from the pin (not the 3-sample reported level). Checked on every matrix-task pass while powered. Entering it:
indicators refresh (orange steady, 10), key scanning stops (the matrix enters the sleep state with critical set,
8.2). Leaving it (USB power or level recovered) ends that sleep. Continuously critical for 180 s while powered:
deep OFF (8.4). A long button press while critical: deep OFF at once. Short presses are ignored while critical.

## 7. Profiles and keys

Keycodes (16-bit, in the user keycode range; they are part of the Vial-visible keymap interface):

| Keycode | Action |
|---|---|
| 0x7E02-0x7E05 | select profile 0-3 (shown to the user as 1-4) |
| 0x7E06-0x7E09 | pair profile 0-3 |
| 0x7E0A | show battery level (LED, if indicator flag bit 0) |
| 0x7E0B | power OFF (8.3/8.4) |
| 0x7E0C | sleep request (= power OFF unless matrix wake is enabled, 8.2) |
| 0x7E0D | pair the connected profile, or the last-used one if none is connected |
| 0x7E0E | show profile (connected, else last-used) for 3 s |
| 0x7E0F | select the next profile (connected or last-used, +1 modulo 4) |
| 0x7E10 | toggle output (4) |
| 0x7E11 | main only: output to USB (if output is Bluetooth, on either power source; section 4) |

All act on press only; releases are swallowed.

Default keymap (keymap.md, keys.md):
- main: Fn+Q = 0x7E0D (pair); Fn+Ctrl turns on layer 2, where 1-4 = 0x7E02-0x7E05 and 0 = 0x7E11.
- recovery: Fn+Q does nothing; no Bluetooth keys. On battery the recovery image still reconnects to the last-used
  profile automatically and sends keys over Bluetooth.

Note: pairing or selecting a profile while on USB power switches output to Bluetooth (5.5 step 2).

## 8. Power states

```
              key 0x7E0B / button long (default) / sleep request (default)
     ON  --------------------------------------------------------------->  OFF
      ^   (power-off procedure 8.3)                                         |
      |                                                                     | on battery: STOP (9)
      +---- button held 1-10 s and released (USB soft-OFF or STOP) ---------+
      +---- USB power appears while OFF entered on battery: MCU reset ------+
```

### 8.1 No automatic sleep (ikarosu)

The inactivity timeout always reads as 0 minutes in every ikarosu build, whatever the settings record holds. So:
no sleep after inactivity, and no sleep after the Bluetooth link has been down for 60 s (that rule needs a non-zero
timeout). Only an explicit request (key 0x7E0C, button actions) and critical battery stop the keyboard. Reason: a
keyboard that fell asleep on USB looked dead until replugged.

### 8.2 Sleep (reachable only with "matrix wake" enabled in the settings record, or critical battery)

"Matrix wake" is a settings-record flag ikarosu cannot set (default off). With it off, every sleep request is a
power OFF instead (8.3). With it on, or for critical battery:

- Enter: stop the scan timer, enable PC5/PC13 edge interrupts as wake sources for the matrix task, disable the ADC,
  sensor power (PC14) and OpAmp (PC7) off, publish all keys released, and (unless critical) put the radio idle with
  the idle procedure of 8.3 step 4 (minimum 0 ms; the idle request is repeated every 200 ms up to 6 times while a
  profile stays connected).
- Wake when: the power source changes; or (not critical) a button press of >= 100 ms, a radio "connected"
  notification, or a profile request; or critical ended; or (matrix wake) a probe scan sees any key. Probe scans run
  at the configured sleep rate (1-10 Hz): sensors on, 10 ms settle, one raw scan, sensors off again.
- On battery, after the configured "deep" minutes asleep (choices 0, 1, 3, 5, 10, 20, 30, 40, 50, 60; default 3;
  0 = never) with no wake and the button up: power OFF.
- While asleep without a wake, the matrix task waits on its notification: 1000 ms when critical or without matrix
  wake, otherwise until the next probe scan; shorter if the button is down, so a long press fires at 2000 ms. It
  runs the link service and the button poll on each pass.
- Leaving sleep: radio wake procedure (8.5), restart scanning.

### 8.3 Power OFF procedure ("request power off", normal or deep)

Ignored if already OFF, already in progress, or deep was asked on USB power. Only one caller wins (claimed
atomically: the key task and the matrix task can both ask).

1. Mark "power-off in progress" (orange LED on, 10).
2. Send an all-released state on the current output; if output is Bluetooth, service the link every 1 ms for up to
   40 ms until the input queue is empty.
3. Wait up to 100 ms for any control follow-up already in flight to finish.
4. Request idle (replacing any request still pending, polled or not), reset the attention back-off, and service the
   link every 1 ms for up to 3000 passes; finished when at least 1500 passes have run and no request is pending, no
   profile is connected, no reply is in progress and SPI is not busy. After 3000 passes OFF follows anyway. If the
   procedure started on battery and USB power appears, abort: stay ON.
5. Then atomically: remember whether OFF started on battery, deep = (deep asked or critical battery), clear the
   orange flash deadline, OFF.

The matrix task then (once): stops the scan timer, publishes all keys released, disables the ADC, switches off
sensor power, OpAmp, discharge, column-select (PC14, PC7, PC8, PC6) and all row/mux lines (PB0-2, PB10-15), and
enables the PC5/PC13 wake interrupts. On battery it enters STOP (9). On USB power it stays in **USB soft-OFF**.

### 8.4 OFF behaviour

**USB soft-OFF** (OFF on USB power): the USB device stays enumerated; no keys are scanned; the matrix task runs the
OFF service every 50 ms (or on a PC5/PC13 edge):

- USB power lost (now on battery): mark "OFF from battery", run a pending idle retry, and the matrix task enters
  STOP.
- OFF entered on battery and USB power now present: MCU reset.
- Button: wait for the button to be released once after entering OFF. Then a press held >= 1000 ms lights LED 0
  ("release to wake"); released between 1000 ms and 10000 ms: wake (state reset as in 9.4 with wake, indicators
  refreshed, scanning restarts after the matrix wake steps). Held >= 10000 ms: LED 0 off, orange LED on for 3000 ms,
  no wake; after release and the 3 s, an idle retry is scheduled.
- Every 3000 ms (or when a retry is scheduled), repeat the idle exchange (request idle, service the link until done
  or 3000 ms; on timeout discard the half-finished exchange: clear the request and any reply, reset the transmit
  register to 0x00).

**Deep OFF** (critical battery): STOP with the button masked; only USB power wakes it (by reset).

### 8.5 Radio wake (after sleep or OFF)

1. If an idle follow-up is still in flight, service the link for up to 100 ms; still in flight: MCU reset (the
   radio is unresponsive).
2. Automatic selection becomes due if output is Bluetooth, no profile is connected, not pairing, and no select or
   pair request is pending.
3. Clear "disconnected" and the link-wake flag; drop an idle request that has not been polled yet.

## 9. STOP mode (OFF on battery)

Entered by the matrix task, which does not return from it until wake (keys released and published before).

### 9.1 Entry

1. Save: clock configuration (RCC CFGR), the core clock value, NVIC enables, EXTI IMR/EMR/RTSR/FTSR, the EXTI5 and
   EXTI13 port selections, the row/mux output state (PB0-2, PB10-15), SPI1 CR1, PWR CR, PRIMASK.
2. Stop TIM2 (scan timer, interrupt off); SPI1 off (SPE = 0); ADC disabled and its regulator off; PC14, PC7, PC8
   low; both LEDs off; PB0-2, PB10-15 low; PC6 low.
3. Disable interrupts (PRIMASK); stop SysTick; clear pending SysTick and PendSV.
4. Wake sources: EXTI5 = PC5 both edges (not in deep OFF), EXTI13 = PC13 falling edge (USB power appears),
   EXTI line 29 (LPTIM1) rising; EMR 0; all other EXTI lines off. LSI on; LPTIM1 clocked from LSI, prescaler /128,
   auto-reload 500, auto-reload-match interrupt enabled, continuous mode: a wake about every 501 ticks (~1.7 s at
   nominal LSI 37 kHz; 289 ticks ~ 1 s). All NVIC interrupts disabled and cleared except EXTI4_15 and LPTIM1. LSI
   stays on after STOP. The LPTIM1 handler only clears the match flag and never actually runs (PRIMASK is set
   whenever LPTIM1 is enabled in the NVIC). Set the LPTIM1 priority explicitly to 3. Deliberate difference from the
   reference: it never sets it (reset value 0).
5. Without an attached debugger (DHCSR bit 0 clear): clear DBGMCU DBG_SLEEP, DBG_STOP, DBG_STANDBY.
6. USB: clear BCDR.DPPU, CNTR = FRES | PDWN, USB and CRS clocks off, HSI48 off, ENREF_HSI48 / VREFINT / sensor
   buffers off.
7. Run from HSI16 (switch SYSCLK to HSI, PLL and MSI off).

### 9.2 Each STOP cycle

Clear EXTI pending bits for the wake lines, the LPTIM match flag and NVIC pending; PWR CR: CWUF, PDDS = 0,
LPSDSR = 1 (low-power regulator); SLEEPDEEP; WFI. Wake-ups with PRIMASK set do not run handlers; the loop inspects
pins. Around every cycle: refresh the watchdog key (IWDG KR = 0xAAAA) and, if PC13 is low (USB power), reset the MCU.

### 9.3 Button handling in STOP

- Before the first sleep: while the button that caused OFF is still held, keep doing STOP cycles (so its release is
  not lost).
- After a wake with the button down (and the button line enabled): measure the hold with LPTIM ticks (wrap-safe):
  - at >= 289 ticks (~1 s): LED 0 on;
  - at >= 2890 ticks (~10 s): LED 0 off, orange LED on for 867 ticks (~3 s, during which USB power still resets),
    orange off, wait (in STOP cycles) for release, then leave STOP **without** wake;
  - released with 289 <= ticks < 2890: LED 0 off, leave STOP **with** wake;
  - released earlier: LED 0 off, back to sleep.
- PC13 low at any point: reset.

### 9.4 Exit

1. HSI16 on, then PLL on with the saved configuration; wait for the PLL to be the system clock; restore the core
   clock value, PWR CR, EXTI registers and port selections, the row/mux outputs.
2. With wake: sensor power on (PC14), ADC regulator on, wait 3 LPTIM ticks (~10 ms).
3. LPTIM off; read SPI1 data and status (discard); reset the link state: powered = wake, nothing in progress, sleep
   flags off, button state cleared, no control request, empty input queue, no reply in progress, no pending
   notification value, automatic selection due = wake, idle retry pending = not wake, no profile connected, pairing
   off, consumer bits and current keyboard packet cleared (`01 00 ...`), transmit register 0x00 and its interrupt
   off. "hello seen" is kept (the radio kept running).
4. Restore SPI1 CR1; clear all NVIC enables and pending bits, restore the SysTick reload for the saved clock, restore
   NVIC enables and PRIMASK. The RTOS tick did not advance during STOP.
5. Without wake: OFF continues: the matrix task runs the OFF service (idle retry) and enters STOP again.
6. With wake: the matrix task disables the PC5/PC13 wake interrupts, leaves the sleep flags, runs the radio wake
   (8.5), turns sensor power on and enables the ADC unless ADC auto-off is set (it is on battery, ec-scan.md), waits
   10 ms, restarts the scan timer and refreshes indicators. The OpAmp (PC7) is switched on by the scan itself.

## 10. Indicator overrides

The hybrid state overrides the normal LED meaning (indicators.md) in this priority order. "Flags" are the indicator
flags from the settings record (default 0x0F: bit 0 battery display, bit 1 low-battery warning, bit 2 pairing blink,
bit 3 profile display). Battery levels here are read live from the pins (on USB power: 100).

| Condition | LED 0 (blue) | LED 1 (orange) |
|---|---|---|
| OFF (soft-OFF on USB) | on while the button is held >= 1 s ("release to wake") | on until the 3 s warning deadline |
| power-off in progress | off | on |
| critical battery, on battery | off | on (mandatory, ignores flags) |
| sleeping | off | off |
| battery display active (flags bit 0; 4 s from the request) | not overridden | 1/2/3/4 blinks for level 0/5/15/100: 200 ms on per 400 ms, from the start of the 4 s window |
| low battery (flags bit 1, on battery, level <= 15) | not overridden | level 15: 150 ms flash every 30 s; level 5: two 150 ms flashes (0 and 400 ms) every 15 s; phase = RTOS tick count modulo the period |
| pairing (flags bit 2) | 50 % blink, period 500 ms (requested) or 250 ms (radio advertising) | not overridden |
| profile display active (flags bit 3; 3 s) | (slot + 1) blinks of 200 ms per 400 ms | not overridden |
| otherwise | normal | normal |

Indicator refresh period requested by this module: 50 ms while OFF or while any of the above animations is active,
1000 ms while sleeping, otherwise 250 ms (so unsolicited radio status shows within 250 ms).

## 11. State and its lifetime

RAM (lost at reset; partly reset after STOP, 9.4): hello seen, control request (kind, slot, polled), input queue
(8 x 8 B), current keyboard packet, consumer bits, reply buffer (up to 9 B) and position, pending notification,
active slot (0-3 or none), pairing / pairing-active, battery candidate / reported / pending, display deadlines,
attention back-off counter, powered, power-off in progress, OFF-from-battery, deep, sleeping, button state,
output choice, automatic-selection due, critical battery and since when, disconnected and since when, link-wake.

EEPROM (settings record at 0x08081500, layout and CRC in eeprom.md; read at boot; the hybrid fields are decoded only
if the record's magic, version and CRC are valid and, for the extended fields, the markers below are set). Order of
decoding: BT oversampling and sleep rate are decoded from any valid record. Sleep minutes and matrix wake are decoded
only when 0x0808164D bits 0-5 are 1-61; the fields marked "needs 0x0808164F bit 7" additionally need that bit. Older
deep/long layout (0x0808164C bit 7 clear): deep index 2 and long action = 0x0808164F bits 3-4. A decoded deep index
of 10 or more or a long action of 3 leaves both at their defaults. Short actions 6 and 7 are accepted and do nothing.

| Field | Address (byte) | Meaning | Default |
|---|---|---|---|
| sleep minutes + 1 | 0x0808164D bits 0-5 (valid 1-61) | inactivity timeout; **ignored by ikarosu (always 0)** but kept | 30 min |
| BT oversampling | 0x0808164D bits 6-7 = 11 | scan oversampling on battery (ec-scan.md) | off |
| matrix wake | 0x0808164E bit 0 | sleep instead of OFF, probe scans | off |
| indicator flags | 0x0808164E bits 1-4 (needs 0x0808164F bit 7) | section 10 | 0x0F |
| short action | 0x0808164E bits 5-7 (needs 0x0808164F bit 7) | 0 none, 1 show profile, 2 show battery, 3 sleep, 4 next profile, 5 toggle output | 1 |
| deep index and long action | 0x0808164F bits 0-4 = deep index x 3 + long action, when 0x0808164C bit 7 is set (older layout otherwise) | deep minutes choice; long action 0 power OFF, 1 sleep, 2 pair | index 2 (3 min), action 0 |
| last-used profile | 0x0808164F bits 5-6 (needs bit 7) | profile auto-selected and paired by default | 0 |
| sleep rate | 0x0808164A bits 4-7 (valid 1-10) | probe scans per second while sleeping | 1 Hz |

ikarosu builds have no interface that changes these (dmk's VIA menus are not built); the only field the firmware
itself changes is the last-used profile, on every accepted select/pair and when the radio connects a different
profile. A change marks the settings record dirty; the settings writer rewrites the record (eeprom.md), writing the
other hybrid fields back as they were read (with the current-format markers set).

## 12. Power button (ON state)

Polled on every matrix-task pass while ON (and on PC5 edge wake-ups while sleeping):

| Press | Effect |
|---|---|
| held 2000 ms | long action (default: power OFF) fires while still held; the release is then ignored |
| released after <= 500 ms | short action (default: show profile) |
| released after 501-1999 ms | nothing |
| critical battery: long | deep OFF; short: ignored |
| sleeping: released after >= 100 ms | wake |

## 13. Timing summary

| Item | Value | Tolerance / note |
|---|---|---|
| Attention pulse | 1600 us low by default (build setting) | busy-wait in the matrix task |
| Attention rate | >= 5 ms apart (first 5), then >= 100 ms | reset by any received SPI byte or new packet |
| Battery sampling | 1000 ms, 3 equal samples | RTOS ticks (1 ms) |
| Profile display / battery display | 3000 ms / 4000 ms | |
| Toggle / power-off drain | up to 40 ms | 1 ms steps |
| Power-off idle exchange | min 1500 ms, max 3000 ms | aborted by USB power if started on battery |
| Soft-OFF service | every 50 ms; idle repeat every 3000 ms | |
| Button: wake from OFF | hold 1000-9999 ms, then release | STOP: 289-2889 LPTIM ticks (LSI/128, LSI 26-56 kHz per RM0376, so +-50 %) |
| Button: OFF warning | >= 10000 ms; orange 3000 ms | STOP: 2890 / 867 ticks |
| Button: long / short | >= 2000 ms / <= 500 ms | |
| Critical battery to deep OFF | 180 s | |
| STOP periodic wake | 501 LPTIM ticks (~1.7 s) | |
| Wake sensor settle | 10 ms (task) / 3 LPTIM ticks (~10 ms, STOP exit) | |

Priorities: SPI1 interrupt 0 (highest, set explicitly, section 2); USB 2; scan timer TIM2 and EXTI4_15 at 3 (lowest). All link state shared
with the SPI interrupt is changed inside critical sections (on Cortex-M0+ these mask all interrupts) or with the
SPI1 interrupt disabled.

## 14. Edge cases and failure handling

- Radio silent (no hello): no profile request is accepted, output toggle to Bluetooth does nothing, key packets
  still queue (overflow resync keeps the latest state) but no attention pulses are sent.
- Radio stops polling: the input queue collapses to the two latest states; attention pulses fall back to 100 ms.
- Keys typed while a control request is pending are not sent to the radio (5.3); after the request completes,
  the radio has the released state until the next key change.
- A select/pair while a request is pending is refused (the key does nothing).
- Unresponsive radio during wake (idle follow-up stuck > 100 ms): MCU reset.
- USB plugged during a battery power-off procedure: power-off aborted.
- USB plugged while OFF from battery (STOP or soft-OFF that began on battery): MCU reset (the bootloader restarts
  cleanly; the radio keeps its own state).
- Unplugging USB while in USB soft-OFF: becomes battery OFF, enters STOP.
- Critical battery stops scanning immediately (no grace period); only USB power or the level recovering resumes.

## 15. Test vectors (host-checkable with a simulated SPI master)

Notation: `MOSI -> MISO` per exchange, MISO starting with the byte clocked during the command. Start state after
reset unless said otherwise: on battery, last-used profile 0, nothing pressed.

| # | Situation | Exchange(s) | Expected |
|---|---|---|---|
| 1 | hello | `01 00 00` | `00 AA E5`; hello seen |
| 2 | poll, no request pending and input queue empty (a select leaves two released packets queued; drain them first) | `02` + 9 x `00` | `00 AA 01 00 00 00 00 00 00 00` (current keyboard packet) |
| 3 | automatic select after hello on battery | PB6 pulse; `02 ...`; `06 00` | poll `00 AA 10 00 00 00 00 00 00 00`; follow-up `00 AA 00`; request cleared |
| 4 | LShift + A pressed (Bluetooth output) | `02 ...` | `00 AA 01 02 04 00 00 00 00 00` |
| 5 | Vol+ press | `02 ...` | `00 AA 02 20 00 00 00 00 00 00` |
| 6 | Play/Pause (0x0CD) press | `02 ...` | `00 AA 02 00 00 10 00 00 00 00` |
| 7 | Next (0x0B5) press | `02 ...` | `00 AA 02 00 00 20 00 00 00 00` |
| 8 | AC Search (0x221) press | `02 ...` | `00 AA 02 00 20 00 00 00 00 00` |
| 9 | usage 0x0E0 (not in the map) | none | nothing queued |
| 10 | key 0x7E04 (select profile 2) | PB6 pulse; `02 ...`; `06 00` | poll byte 0 = `10`; follow-up `00 AA 02`; last-used profile = 2 (settings dirty) |
| 11 | key 0x7E0D, connected to profile 1 | `02 ...`; `03 00 00` | poll byte 0 = `40`; follow-up `00 AA 01 01`; pairing on (LED 0 blinks at 500 ms) |
| 12 | radio reports advertising | `83 02` | no reply; pairing-active (blink 250 ms); active slot none |
| 13 | radio reports connected to profile 3 | `83 33` | no reply; active slot 3; last-used profile = 3; profile display 3 s (4 blinks); battery report pending if one was reported before |
| 14 | power-off requested while connected | `02 ...`; `03 00 00`; then `83 01` | poll byte 0 = `40`; follow-up `00 AA 10 00`; after disconnect and >= 1500 ms: OFF |
| 15 | battery pins PB8 low for 3 s | `02 ...`; `05 00` | poll byte 0 = `80`; follow-up `00 AA 05` |
| 16 | before any battery report | `05 00` | `00 AA FF` |
| 17 | 9 key changes, no polls | then 2 polls | the 2 polls return the current keyboard packet then the current consumer packet; queue empty after |
| 18 | `03` without a polled pair/idle request | `03 00` | no reply (MISO stays `00`) |
| 19 | a key while a select is pending | key A press, then complete the select | A never reaches the radio; poll after completion returns `01 00 00 ...` |
| 20 | USB plugged while ON on battery, output choice Bluetooth | | output stays Bluetooth, the connection stays up, no idle request; clock -> 32 MHz, USB enumerates |
| 20b | USB unplugged with output choice USB | | output stays USB; nothing typed; no automatic select; profile keys still work |
| 21 | USB plugged during STOP | | MCU reset |
| 22 | STOP, button held 500 LPTIM ticks then released | | LED 0 on from tick 289; wake on release; automatic select due |
| 23 | STOP, button held 3000 ticks | | LED 0 on at 289, off at 2890, orange on for 867 ticks, then back to STOP after release |
| 24 | button pressed 300 ms (ON) | | short action 1: profile display (last-used or connected slot + 1 blinks) |
| 25 | button held 2 s (ON, on USB power) | | power-off procedure; then USB soft-OFF with USB still enumerated |
| 26 | soft-OFF, button held 1.5 s, released | | wake; scanning restarts after 10 ms |
| 27 | battery level 0 for 180 s | | scanning stopped at once, orange LED steady, deep OFF at 180 s; PC5 no longer wakes |

## 16. Open questions

1. PD2: what does it control on the radio module (reset, wake or a "host ready" line)? The reference holds it high
   from the first instructions after reset until the SPI slave is ready, then low. Is the early high needed, and
   what happens if it is low during boot?
2. The STOP and OFF paths refresh the independent watchdog, but nothing in the firmware starts it. Does PFU's
   Bank 1 (or an option byte) ever start the IWDG? If not, the refreshes can go.
3. The sleep state (8.2) and its settings (matrix wake, sleep rate, deep minutes, sleep minutes) are unreachable in
   ikarosu unless a settings record from older firmware carries them. Keep them, or make every sleep request a
   power OFF and drop the probe-scan machinery?
4. Pairing or selecting a profile on USB power switches output to Bluetooth (stock behaviour?). Confirm with the
   stock keyboard.
5. Settled (2026-12-01): the output choice changes only on the user's keys (section 4).
6. Key events are discarded while a control request is pending (5.3). Should the current state be re-sent after the
   request completes?
7. Battery level labels (0/5/15/100 %) come from the stock analysis; what voltages do PB7-PB9 represent?
8. Try a 500 us attention pulse on the test keyboard (5.6, build setting; the default is the reference's ~1.6 ms); the reference's pulse was
   about 1.6 ms.
9. The attention pulse is a busy-wait (1.6 ms by default) inside the matrix task (up to every 5 ms). Acceptable for the scan
   timing, or should it be a timer/one-pulse output?
10. Should the indicator flags, short/long actions and deep minutes stay configurable (EEPROM record) or become
    fixed constants in the new firmware, given no ikarosu interface writes them?
- First battery test (2026-12-01): the Mac's log shows the radio bonded and connected with firmware/ on USB and at
  the start of the battery test, then a supervision timeout about 2.5 min in (the radio stopped answering), a
  reconnect, and the keyboard hung. Keys never reached the Mac over Bluetooth. Measure with the radio record
  (usb.md 7.5 sub 0x05) and the attention-pulse setting (5.6) before changing link behaviour.
