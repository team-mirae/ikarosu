> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# DIP switches

Spec for the clean-room rewrite (REENGINEER.md, Phase 2). Behaviour only. Reference: tag `ref-dmk-6cdd1ce`
(main and recovery variants behave the same here unless noted).

Related: [platform.md](platform.md) (where the SW6 check sits in boot, the erase sequence),
[eeprom.md](eeprom.md) (the boot-flag byte), usb.md (PFU vendor channel replies), CAUTION.md ("Ways back to
stock").

## Purpose

The HHKB Professional HYBRID has six DIP switches on the back. Stock firmware uses them for keyboard mode, key
swaps and power saving. ikarosu uses three: **SW6 = go back to PFU's updater**, SW1 = presence bypass and SW5 =
diagnostics (below). SW2–SW4 have no effect on behaviour; their positions are only reported to the PFU keymap tool.

## Hardware

| Switch | Pin | Stock meaning (PFU manual) | ikarosu |
|---|---|---|---|
| SW1 | PA3 | keyboard mode, bit 1 (with SW2: HHKB / Windows / Mac / …) | **presence bypass: ON = every A S D F chord request is granted at once** |
| SW2 | PA4 | keyboard mode, bit 2 | **no effect** |
| SW3 | PA5 | Delete key = BS / Delete | **no effect** |
| SW4 | PA6 | left ◇ = ◇ / Fn | **no effect** |
| SW5 | PA7 | swap Alt and ◇ | **diagnostics: ON = the 0xF0 diagnostic command is answered** (usb.md 7.5) |
| SW6 | PC4 | wake-up / power saving | **recovery to Bank 1 at boot** |

All switches close to GND when ON: a pin reads 0 when its switch is ON (active low). Pull-ups are needed
(internal pull-up; whether the board also has external pull-ups is not known).

## Inputs and outputs

| Input | When read |
|---|---|
| PC4 | once per boot, before clocks are set up ([platform.md](platform.md)) |
| PA3–PA7, PC4 | on each PFU "GetDipswInformation" request (USB task) |

| Output | |
|---|---|
| Bank 1 entry (SW6) | EEPROM boot-flag byte cleared, Bank 2 vector page erased, reset |
| PFU reply `0x05` | switch states |

## SW6: recovery

### Detection

1. Enable the GPIOA and GPIOC clocks. Configure PC4 as input (MODER 00) with pull-up (PUPDR 01).
2. Let the line settle: a busy loop of 500 iterations (reference; roughly 0.1–2 ms depending on the clock Bank 1
   left).
3. Take 10 samples. Before each sample wait a busy loop of (core-clock value / 1000) iterations, where the
   core-clock value is still the reset value 2,097,152 (so 2,097 iterations; each iteration includes a software
   32-bit division in the reference, roughly 50–100 cycles). Real spacing therefore depends on the clock Bank 1
   left: roughly 100 ms per sample at 2.1 MHz, ~10 ms at 16 MHz, ~5 ms at 32 MHz.
4. SW6 counts as ON only if **all 10 samples read PC4 low**. One high sample → normal boot, immediately.

Requirement for the rewrite: a settle time of at least 1 ms after the pull-up is enabled, then at least 10
consecutive low samples, 2 ms apart (at least 20 ms in all), timed against a clock the code knows: either read
which clock Bank 1 left running from RCC and time the delay for it, or time it with a timer on a clock the code
has selected itself. A delay calibrated for a clock that may not be running is not acceptable. Must happen before anything is written, before USB connects, and before PD2 is
touched. Deliberate difference from the reference: its spacing is a busy loop sized for 2.1 MHz, so the real
debounce time depends on the clock Bank 1 left (roughly 50 ms to 1 s in all).

### Action when ON

1. Write EEPROM byte `0x08080360` := `0x00` (Bank 2 boot flag, Hybrid; [eeprom.md](eeprom.md)).
2. Erase Bank 2's first 128-byte flash page from RAM with interrupts masked, verify, system reset
   ([platform.md](platform.md), "Ways back into Bank 1"). Bank 1 then stays in its updater.

No settings, keymap or pairing data are touched: a later ikarosu install finds them again.

### What the user sees and does (CAUTION.md)

Unplug, remove the batteries, set SW6 ON, plug in: the keyboard comes up in PFU's updater and the official tool
installs the stock file. SW6 must be set back OFF before installing anything that should keep running: with SW6
ON, every boot of an ikarosu image erases itself again (that is the intended "always back to stock" behaviour).
Removing the batteries guarantees a fresh boot when USB is plugged (otherwise a battery-powered keyboard keeps
running and never re-reads SW6).

### SW6 is not power saving

Stock uses SW6 for wake-up/power saving. In ikarosu, power saving comes from the settings record's power-saving
bit (default on; [eeprom.md](eeprom.md)), and in the main variant it never applies on USB power (a keypress
always wakes a suspended host). Battery behaviour: hybrid.md.

## SW1–SW5

- SW2–SW4 change nothing: the keymap is fixed (recovery) or Vial-defined (main), always behaving like stock's Mac
  mode; Delete/BS, ◇/Fn and Alt/◇ are keymap matters only.
- **SW1 bypasses the presence chord** (decided by the user 2026-12-01). While SW1 reads ON, every request that
  would wait for the A S D F chord (E0 install, tide pairing and unpair-all, Vial unlock and critical Vial writes;
  docs/presence.md) is granted at once, as if the chord had just been held. SW1 is read at the moment each request
  asks for the chord, so flipping it needs no replug. With SW1 OFF the chord works as specified. Nothing else
  changes: keys, layers and the keyboard-mode reply are unaffected. Reason: a DIP switch is itself physical access,
  and a keyboard whose matrix holds a key (the 2026-12-01 failure: Ctrl stuck, chord impossible) can still be
  reinstalled over USB.
- **SW5 gates the diagnostic command** (decided 2026-12-01): ON = 0xF0 is answered, OFF = it is not (usb.md 7.5).
  It is read for each 0xF0 request, so it can be flipped without a replug. It changes nothing about keys.
- **SW1 paranoid mode is absent on purpose.** Upstream dmk latches SW1 at boot and, when ON, hides every USB
  interface but the keyboard (no PFU channel, so no E0 or `ikarosu flash`; no tide; no Vial). ikarosu units run
  with SW1 ON (Mac mode on stock), so that would cut off the way back over USB. Do not implement it on any
  switch without a decision (docs/upstream-sync.md).
- **SW5 + SW6 erase is absent.** Upstream dmk with its compact storage format erases its own EEPROM records when
  SW5 and SW6 are both ON at boot; ikarosu doesn't use that storage format and doesn't compile the erase. SW5 has
  no effect on the SW6 path.
- No switch is read at runtime for any purpose other than the PFU reply, the SW1 presence bypass and the SW5
  diagnostic gate.

## PFU reply: GetDipswInformation (`0x05`)

Answer to request `AA AA 05 …` on the vendor channel (both variants; full framing in usb.md):
`55 55 05 00 00 0C` then 12 data bytes: byte i (i = 0–5) = 1 if switch SW(i+1) is ON (pin reads 0), else 0;
bytes 6–11 = 0; rest of the 64-byte report 0. The pins are read at request time.

Pin configuration caveat: the reference configures **only PC4** (input, pull-up). PA3–PA7 are never configured by
ikarosu; the reply relies on whatever mode Bank 1 left them in. On hardware (2026-11-27, docs/dmk-jis-report.md)
the official tool showed DIP states matching the switches, so Bank 1 evidently leaves them readable. The rewrite
configures PA3–PA7 as inputs with pull-ups itself, once at boot, before any read. Deliberate difference from the
reference: it relies on Bank 1's leftover pin modes.

The keyboard-mode reply (`0x06`) is a constant `0x01` (Mac), independent of SW1/SW2 (usb.md).

## State and lifetime

None persistent. The SW6 decision exists only during boot. The diagnostic word written on an erase failure
lives in RAM until the reset that follows it.

## Timing and priorities

- SW6: before every other platform step; about 20 ms plus the settle time (the reference: tens of ms to ~1 s,
  depending on Bank 1's clock).
- `0x05` reply: USB task, on request.

## Edge cases and failure handling

- SW6 bouncing or moved during boot: any high sample means normal boot. A switch moved to ON after boot has no
  effect until the next boot.
- SW6 ON with batteries in and USB unplugged then plugged: no reset happens, so no recovery (CAUTION.md says to
  remove the batteries).
- EEPROM write of the flag fails, or the page erase reports an error: the sequence continues and resets anyway;
  either one alone keeps Bank 1 in the updater ([platform.md](platform.md)).
- Both fail: Bank 1 boots us again and SW6 repeats the attempt on every boot.

## What is ikarosu-specific

- SW6 means recovery only (stock: power saving; dmk: configurable, recovery by default).
- No SW1 paranoid mode, no SW5+SW6 erase (upstream dmk has both).
- DIP state goes only to the PFU tool's `0x05` reply, the SW1 presence bypass and the SW5 diagnostic gate.

## Test vectors

Host-checkable (GPIO model):

| PC4 samples (0 = low = ON) | Result |
|---|---|
| 0,0,0,0,0,0,0,0,0,0 | recovery: EEPROM `0x08080360` byte → `0x00`, page `0x08010000`–`0x0801007F` erased, reset |
| 0,0,0,0,0,0,0,0,0,1 | normal boot, nothing written |
| 1 (first sample) | normal boot after one sample |

`0x05` reply with pins PA3 = 0, PA4 = 1, PA5 = 1, PA6 = 1, PA7 = 0, PC4 = 1 (SW1 and SW5 ON):
`55 55 05 00 00 0C 01 00 00 00 01 00 00 00 00 00 00 00` followed by zeros to 64 bytes.

## Open questions

1. Does the HHKB Hybrid board have external pull-ups on the DIP lines, and what mode does Bank 1 leave PA3–PA7
   in? (Decides whether the rewrite's own pull-up configuration changes anything electrically.)
2. SW1 (presence bypass) and SW5 (diagnostics) have a meaning since 2026-12-01; SW2–SW4 still have none.
