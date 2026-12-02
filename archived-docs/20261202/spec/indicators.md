> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Spec: indicators (the two LEDs)

Status: written 2026-12-01 from the reference build `ref-dmk-6cdd1ce` (main image byte-identical to
`local/reference/ref-dmk-6cdd1ce/ikarosu-main-<serial>-bank2.bin`). The presence/ANSI override vectors in
section 9 come from running the reference's own override code on the host.
Reviewed 2026-12-01 against the reference sources; corrections are marked "Deliberate difference from the
reference" (REENGINEER.md, Decided).
Board: HHKB Professional HYBRID Type-S JIS.

Related specs: [hybrid.md](hybrid.md) section 10 (Hybrid status overrides, defined there), [keys.md](keys.md)
(layer state, ANSI mode), [vial.md](vial.md) (unlock gate), [usb.md](usb.md) (mount, suspend, host LED report),
[eeprom.md](eeprom.md) (settings record holding the LED modes), [tasks.md](tasks.md), docs/presence.md,
docs/ansi-mode.md.

## 1. Purpose

Drive the two status LEDs so that, in priority order, the user sees: Hybrid power/radio/battery status, the
presence chord's state (a request waiting, the chord held, a grant, a conflict), ANSI mode, and otherwise a
configurable meaning (Caps Lock, Fn, ...).

## 2. Hardware

| LED | Pin | Colour | Lit when |
|---|---|---|---|
| 0 | PA8 | blue | pin driven high |
| 1 | PA9 | orange | pin driven high |

Both are plain push-pull GPIO outputs, configured as outputs low at start (platform.md). The indicator module is
their only writer in normal operation (Hybrid's STOP/OFF code drives them directly while the key task is not
running, hybrid.md 9).

## 3. Inputs

- **LED modes**: one per LED, 0-4, from the settings record (eeprom.md: low nibble of each `led_mode` byte; a
  stored value above 4 is ignored and the default kept). Defaults: LED 0 = 2 (Caps Lock), LED 1 = 3 (Fn). The main
  build has no runtime path to change them (dmk's VIA control menu is not built); they change only if the settings
  record holds other values.
- **Caps Lock**: bit 1 of the last host LED output report received on USB interface 0 (usb.md). RAM, initially
  off, never cleared (not on unplug, suspend, or Bluetooth output; Bluetooth hosts do not update it).
- **Layer state** (keys.md 5.1): the active set and the default layer.
- **USB**: mounted, suspended.
- **Power saving active** (below).
- **Hybrid status** (hybrid.md 10).
- **Presence state** (docs/presence.md; our module `recovery/keyboard/modules/pfu/ikarosu_presence.c`):
  0 none, 1 chord held, 2 grant open or "confirm" (1.5 s after a grant taken at once, e.g. Vial unlock), 3
  conflict, 4 a request waiting for the chord. Priority inside: 3 > 2 > 1 > 4.
- **ANSI mode** (main): layer 3 in the active set.
- **Time** t: the RTOS tick count in milliseconds since start (1 tick = 1 ms), unsigned 32-bit.

## 4. Output rule

For each LED i (0, 1), at each refresh, the first matching rule decides `on`:

1. **Power saving active** → off.
2. **Hybrid override** (hybrid.md 10): OFF, power-off in progress, critical battery, sleeping, battery display,
   low-battery warning, pairing, profile display. Each case either sets this LED or leaves it to the next rule.
3. **Presence/ANSI override** (both variants have presence; ANSI only in main):
   - presence 3 (conflict): LED 0 off; LED 1 on when ⌊t/250⌋ is even (fast blink, 250 ms on, 250 ms off).
   - presence 2: LED 0 on when ⌊t/250⌋ is even (fast blink); LED 1 not decided here (falls to ANSI, then mode).
   - presence 1: LED 0 on steady; LED 1 falls through.
   - presence 4: LED 0 on when ⌊t/500⌋ is even (slow blink, 1 Hz); LED 1 falls through.
   - presence 0: LED 0 falls through.
   - ANSI mode on (and LED 1 not decided above): LED 1 on when ⌊t/1000⌋ is even (1 s on, 1 s off).
4. **Mode** of LED i:
   - 0: off.
   - 1: heartbeat, on when ⌊t/500⌋ is odd.
   - 2: Caps Lock.
   - 3: "Fn": on while layer 1 or layer 3 is in the active set (so also steady during ANSI mode, when not
     overridden; it is overridden in main by the ANSI blink).
   - 4: on while the default layer is layer 2 ("DF(2)", keys.md 5.1; RAM-only, so off after every reset).

Then the pin is driven to `on` and not suspended and not power-saving-active, where suspended = USB suspended
(usb.md 10).

**Power saving active** = the keyboard's USB power-saving setting is effective and (not mounted or suspended), and
the keyboard is on USB power with USB output, and Hybrid is powered. In the main build USB power saving is never
effective on USB power, so this is always false. In the recovery build it follows the settings flag (default on,
eeprom.md): with no host, or a suspended host, both LEDs are off.

## 5. Refresh timing

- Refresh happens in the key task (tasks.md) at the start of every loop: after every round of key edges and at
  least once per wait period. The wait period is the Hybrid request (hybrid.md 10): 50 ms while Hybrid is OFF or
  an animation is active, 1000 ms while the keyboard sleeps, otherwise 250 ms. Both builds refresh on every loop
  whether or not an input changed (both have the presence chord, whose patterns are time-driven).
- While an LED shows a time-driven pattern (presence states 2, 3 and 4, the ANSI blink, mode 1 heartbeat), the
  key task also wakes at that pattern's next edge (the next multiple of 250, 500 or 1000 ms of t), so every phase
  has its full length. A key edge or a Vial-driven change shows within one loop.
  Deliberate difference from the reference: the reference woke only at its wait period, so on an idle keyboard
  the 250 ms fast blink was sampled once per phase and phases were shortened or lengthened by up to 250 ms.
- On USB suspend (and, in the recovery build, when power saving turns the LEDs off with no host) both pins go low
  at once. On mount and on resume the LEDs are refreshed at once by the rule in section 4.
  Deliberate difference from the reference: on mount and resume the reference first drove both pins low and the
  LEDs stayed dark until the key task's next refresh (up to one wait period).

## 6. State and lifetime

RAM only: Caps Lock bit; the last-refresh time. Presence and ANSI state belong to their modules; LED modes are
read from the settings record at start (eeprom.md). Nothing is written to EEPROM by this module.

## 7. Edge cases

- Hybrid overrides beat presence: while the battery display or pairing blink runs, a pending presence request is
  not shown on the affected LED (blue during pairing/profile display, orange during battery display).
- Presence conflict also hides ANSI mode's blink and the orange LED's mode (orange shows only the conflict blink).
- Presence state 1 appears whenever exactly A S D F are held, even with no request pending: the blue LED is lit for
  the first 2 s of any such hold (the chord "completes" after 2 s; with nothing pending, the LED returns to normal).
- ANSI mode with LED 1 in mode 3: the blink replaces the steady Fn indication.
- Caps Lock state survives switching to Bluetooth; the blue LED may show a stale Caps Lock there.
- Tick wrap (49.7 days): blink formulas use t directly; phases jump once at the wrap. Harmless.

## 8. What is ikarosu-specific

- The presence/ANSI override layer between Hybrid status and the configurable mode (patch 0009 in the
  reference), and the refresh on every loop.
- Mode 4 meaning "default layer is 2" (upstream dmk's replacement for its removed "system 2" selector).
- Removed versus dmk: the "mounted: debug LED solid" rule, the activity LED, the heartbeat debug LED driver, LED
  mode changes over VIA.

## 9. Test vectors

Formula vectors (main, no Hybrid override, not suspended):

| t (ms) | presence | ANSI | mode0 / mode1 | Caps | layer set | LED 0 | LED 1 |
|---|---|---|---|---|---|---|---|
| 1000 | 0 | off | 2 / 3 | 1 | {0} | on | off |
| 1000 | 0 | off | 2 / 3 | 0 | {0,1} | off | on |
| 1250 | 0 | off | 1 / 0 | 0 | {0} | off (⌊1250/500⌋=2, even) | off |
| 1750 | 0 | off | 1 / 0 | 0 | {0} | on (3, odd) | off |
| 2000 | 4 | off | 2 / 3 | 1 | {0} | on (⌊2000/500⌋=4, even) | off |
| 2500 | 4 | off | 2 / 3 | 1 | {0} | off | off |
| 2000 | 3 | on | 2 / 3 | 1 | {0,3} | off | on (⌊2000/250⌋=8, even) |
| 2250 | 3 | on | 2 / 3 | 1 | {0,3} | off | off |
| 3000 | 0 | on | 2 / 3 | 0 | {0,3} | off | off (⌊3000/1000⌋=3, odd) |
| 4000 | 0 | on | 2 / 3 | 0 | {0,3} | off (Caps off) | on (⌊4000/1000⌋=4, even) |

Override trace from the reference code (`--` = not decided by the override, the mode applies):

```
t=10000 idle                         blue:--  orange:--
t=10000 Vial unlock pending          blue:ON  orange:--      (Vial UNLOCK_START at t=10000)
t=10500 Vial unlock pending          blue:off orange:--
t=11000 Vial unlock pending          blue:ON  orange:--
t=11250 chord held                   blue:ON  orange:--      (A S D F pressed at t=11250)
t=13000 chord held                   blue:ON  orange:--
t=13250 chord done, Vial unlocked    blue:off orange:--      (2 s reached: confirm blink until 14750)
t=13500 confirm                      blue:ON  orange:--
t=13750 confirm                      blue:off orange:--
t=14750 confirm over                 blue:--  orange:--
t=15250 ANSI mode on                 blue:--  orange:off     (⌊15250/1000⌋ odd)
t=16250 ANSI mode on                 blue:--  orange:ON
t=17750 conflict (ANSI still on)     blue:off orange:off     (Vial lock, unlock start, then a critical write)
t=18000 conflict                     blue:off orange:ON
t=18250 conflict                     blue:off orange:off
t=34000 conflict expired (15 s)      blue:--  orange:ON      (ANSI blink again)
```

Recovery, settings flag "power saving" on (default), USB not mounted: both LEDs off whatever the mode.

## 10. Open questions

1. LED modes are not changeable at runtime in main. Keep the settings-record field (compatibility with records
   written by dmk builds) or fix the modes at Caps Lock / Fn?
2. Caps Lock is never cleared on unplug or on switching to Bluetooth. Clear it on unmount and on output change?
   The host may not resend its LED state when output returns to USB, so clearing can also show a wrong state.
3. Mode 4 ("default layer 2") is reachable only through a Vial-set DF(2) key, which makes the keyboard hard to use
   (keys.md open question 2). Drop mode 4, or redefine it?
