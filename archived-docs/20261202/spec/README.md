> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Behaviour specs for the clean-room firmware

These specs describe what ikarosu's firmware for the HHKB Professional HYBRID Type-S (JIS, STM32L072) must do.
They were written from the reference build `ref-dmk-6cdd1ce` and reviewed against its sources and image.
Implementers work from these files, never from dmk's source (REENGINEER.md, Phase 3).

## Index

| Spec | Covers |
|---|---|
| [tasks.md](tasks.md) | RTOS tasks, priorities, stacks, queues, ownership, startup order |
| [platform.md](platform.md) | clocks, vector table in Bank 2, RAM functions, faults, hand-over from Bank 1 |
| [ec-scan.md](ec-scan.md) | EC matrix scan: mux, settle times, ADC sequence, JIS map, scan rate |
| [calibration.md](calibration.md) | factory calibration, rest levels, thresholds, rapid trigger, settings use |
| [keys.md](keys.md) | key processing: layers, keycodes, report state, custom keys, ANSI mode, default keymaps |
| [hybrid.md](hybrid.md) | battery and USB power, Bluetooth link and profiles, STOP mode, wake |
| [usb.md](usb.md) | descriptors, interfaces, endpoints, report pipeline, suspend and remote wakeup |
| [vial.md](vial.md) | VIA/Vial commands, keycode translation, the unlock gate, keymap storage seen from Vial |
| [eeprom.md](eeprom.md) | the data EEPROM map: PFU words, settings record, keymap slots, tide pairing |
| [indicators.md](indicators.md) | the two LEDs: modes, presence and ANSI patterns, refresh timing |
| [dip.md](dip.md) | DIP switch reads and what each switch does |

## The rule: equivalence for intended behaviour

The first `firmware/` build reproduces what the reference is meant to do, quirks of intent included, so the
Phase 4 equivalence tests mean something. Bugs and accidents of the reference are not kept. Each spec states the
correct behaviour and marks it "Deliberate difference from the reference"; the equivalence tests expect the
corrected behaviour there. Changes to intended behaviour wait for the "Later" list and land afterwards, one flash
each (REENGINEER.md, Decided).

## Fixed in the first build

Bugs and accidents of the reference, now requirements in the specs.

- calibration.md: the settings byte at offset 308 is read as 0 = off, anything else = on (the reference left
  other values undefined).
- dip.md: debounce spacing is timed, not a busy loop sized for another clock; PA3-PA7 get their pull-ups from us,
  not from Bank 1's leftovers.
- ec-scan.md: the ADC regulator start-up wait is the RM0376 time (about 20 µs), not an uncalibrated 2-4 ms loop.
- ec-scan.md, calibration.md (revised 2026-12-01 after the hardware failure): an explicit op-amp warm-up of at
  least 100 µs (USB) / 200 µs (battery) before the first cell of every pass. The reference had an incidental one
  (its per-pass preparation) that was long during rest learning and short afterwards; the first `firmware/`
  install had almost none, and Ctrl (row 0 col 0) chattered.
- usb.md 7.5 (revised 2026-12-01): diagnostic command 0xF0 (raw readings, rest, threshold, timing), a build
  answered only while DIP SW5 is ON, byte-compatible with the old `tools/calib.py`; EEPROM reads limited to the
  factory tables.
- eeprom.md: a failed keymap-save word is retried instead of dropping the save; tide pairing writes skip equal
  words, check the error flags and verify word 0.
- hybrid.md: the radio attention pulse is 500 µs (the reference's delay loop made it about 1.6 ms); LPTIM1's
  interrupt priority is set explicitly.
- platform.md: a fault resets the MCU instead of hanging with the keyboard dead.
- tasks.md: RTOS asserts and startup failures reset instead of hanging; every interrupt priority is written
  before the interrupt is enabled.
- usb.md: GET_REPORT answers with the current report; the Vial OUT endpoint is held off while a reply waits, so no
  reply is lost; the send path checks the IN endpoint of the interface it sends on.
- keys.md: stored codes with no handler (hold-tap, one-shot, macros, mouse, MIDI, RGB, unassigned custom codes) do
  nothing, instead of sending stray usages or rewriting the keymap slot; a modified key whose key byte is a
  modifier adds that modifier instead of putting it into a report slot; pressing the ANSI key while ANSI mode is
  on does nothing.
- vial.md: every request gets its own reply; unknown "get keyboard value" subcommands and the custom value
  commands 0x07, 0x08, 0x09 answer "unhandled" instead of as if lighting existed; a save is scheduled only when a
  command changed the keymap, combos or macros; System Power/Sleep/Wake are unsupported (stored as transparent)
  instead of going out as keyboard usages 0x81-0x83. New translation hashes in vial.md 5.4.
- indicators.md: blinks get their full phase lengths (the key task wakes at each blink edge); LEDs are refreshed
  at once on USB mount and resume.

- hybrid.md 5.6, usb.md 7.5 sub 0x05 (2026-12-01, after the first battery test): the attention pulse defaults to the
  reference's ~1.6 ms again (a build setting; 500 µs is a value to try); a radio record that survives resets.

## Later

Changes to intended behaviour or new features, after the first build has passed on hardware. Format: spec: what
the reference does → proposed change (why).

- calibration.md 1: a key held at power-up keeps its fallback until reset → re-learn its rest level once it reads
  normal (a held key should not stay mis-calibrated).
- calibration.md 2: keys without factory data use dmk's deep fallback threshold → use stock's fixed threshold
  (closer to stock feel).
- calibration.md 3: rapid-trigger and stored-range paths are kept though nothing can enable them → read the record
  only to preserve it (less code).
- calibration.md 4: a Bluetooth profile change rewrites the whole settings record → keep the profile byte elsewhere
  (less EEPROM wear, calibration data untouched).
- calibration.md 5: factory values T0 and T2 are unused → derive the threshold from T0 if it proves to be the
  factory rest level.
- dip.md 2: SW1-SW5 mean nothing → give one a use, for example ANSI mode at boot (only if wanted).
- ec-scan.md 5: scan rate and oversampling follow an old settings record → fix them at 1 kHz, no oversampling
  (nothing in ikarosu can set them).
- ec-scan.md 6: scan-rate index 0 means 20 ms → treat it as 10 ms (looks unintended upstream).
- eeprom.md 4: keymap slots store dmk's 32-bit keycodes → a new slot format with migration (only with the KC_NO
  decision below; loses keymaps on downgrade).
- eeprom.md 5: endurance of keymap and settings saves is not quantified → put a number on it.
- hybrid.md 3: an unreachable sleep state with its settings is kept → every sleep request becomes power OFF (less
  code).
- hybrid.md 6: key events are dropped while a radio control request is pending → re-send the current state after
  it (no stuck or lost keys).
- hybrid.md 9: the attention pulse is a ~1.6 ms busy-wait in the scan task → a timer or one-pulse output (scan
  timing).
- hybrid.md 10: indicator flags, button actions and deep-sleep minutes come from the settings record → fixed
  constants (nothing in ikarosu writes them).
- platform.md 4: MSI stays on after returning to USB power → turn it off (explicit, slightly less power).
- tasks.md 2: the scan task runs at priority 2 raised to 3 around each scan → run at 3 with an explicit yield
  (simpler).
- tasks.md 3: the key task can block up to 8 ms on a full report queue → non-blocking enqueue with resync (LEDs
  and presence keep running when the host stops polling).
- usb.md 2: recovery keeps USB power saving on by default → never power-save on USB power, like main (a recovery
  keyboard could then wake any host).
- usb.md 4: a vendor request arriving while replies are queued is dropped silently → hold it off with NAK like
  the Vial channel (no silent loss).
- keys.md 1: hold-tap codes can be stored but do nothing → implement layer-tap and mod-tap as a feature, or hide
  them in Vial.
- keys.md 2: DF and TO can leave most keys dead until reset → make DF keep layer 0 below (usability).
- keys.md 5: a modifier and a key in the same scan go out as two reports → one report (only if macOS ordering
  allows).
- keys.md 6: Vial offers "System 1/2" (0x7E00/0x7E01), which do nothing → drop them from vial.json or give them a
  meaning.
- vial.md 1: unsupported keycodes are stored as transparent silently → refuse the write or hide them in Vial
  (Vial would show the truth).
- vial.md 2: 0x06 dynamic keymap reset asks for a chord, then answers "unhandled" → implement it, or answer
  without the gate.
- vial.md 4: System Power/Sleep/Wake are unsupported → distinct stored values and a system-control report (needs
  a usb.md descriptor change).
- vial.md 5: reset (0x0B or the reset key) loses a change saved less than 500 ms ago → finish the save first.
- indicators.md 1: LED modes come only from an old settings record → fix them at Caps Lock and Fn.
- indicators.md 2: Caps Lock state is never cleared → clear it on unmount and output change (stale LED on
  Bluetooth), if the host's resend behaviour allows.
- indicators.md 3: LED mode 4 shows "default layer is 2" → drop or redefine it.

- platform.md 6: if a clock never becomes ready, fall back to HSI16 without USB and blink an error on the LEDs,
  instead of waiting forever (a reset only repeats the wait through Bank 1).

## Needs an answer

Facts only hardware or the user can supply, and real policy choices. Until answered, the first build follows the
spec as written (the reference's behaviour, or the stated deliberate difference).

From hardware or stock firmware:
- platform.md 1: what Bank 1 checks before it hands over to Bank 2 (boot flag at `0x08080360`: byte or word,
  value; vector checks; the tag at `0x08080370`).
- platform.md 2, hybrid.md 2: can the IWDG be running at hand-over (option byte or Bank 1)? If yes, the new
  firmware must refresh it.
- platform.md 5: which interrupts, if any, Bank 1 leaves enabled in the NVIC at hand-over.
- dip.md 1: are there external pull-ups on the DIP lines, and what mode does Bank 1 leave PA3-PA7 in?
- eeprom.md 1-3: stock's use of `0x0700`+ and `0x1400`+; the PFU profile words and `0x0348`, `0x0360`, `0x0370`;
  whether a stock install (application or Bank 1) also clears `0x1700` (tide).
- hybrid.md 1, ec-scan.md 7: what PD2 does on the radio module, and whether its early high level is needed.
- hybrid.md 4: does stock switch output to Bluetooth when a profile is paired or selected on USB power?
- hybrid.md 7: which voltages the battery levels on PB7-PB9 stand for.
- hybrid.md 8: does the radio accept the 500 µs attention pulse (check on the test keyboard before relying on
  the fix)?
- ec-scan.md 1: why battery mode starts ADC conversions with the ADC not enabled (ADEN = 0), and whether its
  readings are valid (every key on battery). Settle on hardware before the Hybrid power and Bluetooth flash step.
- ec-scan.md 2, 3: actuation depth versus stock with upstream's scan timing, and the measured pass duration,
  before any timing change.
- tasks.md 1: stack high-water marks on the test keyboard under tide pairing, Vial saves, profile switching and
  power-off.
- usb.md 1: what stock answers to GET_REPORT, and on which interfaces.
- usb.md 3: does stock lose keys pressed and released during USB suspend?
- keys.md 4: stock's consumer-key release behaviour when two consumer keys overlap.

From hardware, added 2026-12-01 after the hardware failure:
- ec-scan.md 8: the op-amp warm-up value (sweep with the 0xF0 diagnostic on the test keyboard).

Policy, settled (2026-12-01):
- No rapid trigger (calibration.md); the scan period at index 4 is 1.25 ms (ec-scan.md); per-key chatter
  counters for the diagnostic (usb.md 7.5 kinds 8–11).
- No watchdog (user decision): a hang on battery needs a power cycle, which clears the radio record. Battery use
  is a lower priority.
- hybrid.md 4: the output (USB or Bluetooth) changes only on the user's keys, never on power changes; stored in the
  settings record; on battery with USB output nothing is typed.
- usb.md 6: the 0xF0 diagnostic is in every build and answered only while DIP SW5 is ON (dip.md).
- dip.md: DIP SW1 ON grants every presence-chord request at once (a service switch).

Policy choices, settled by the user (2026-12-01):
- KC_NO (keys.md 4, vial.md 5.1, eeprom.md): its own stored value, `40000000`, from the first build. Same
  "DMJ2" format; existing 0 entries stay transparent; no migration.
- ADC waits (ec-scan.md, ADC states): all bounded at 1 ms; a timeout ends the pass and re-initialises the ADC;
  three such passes in a row reset the MCU.
- Image marker (platform.md, Image identity): `IKAROSU|AHJX01|<version>|END`; the CLI accepts it and the old
  `DMKHHKB1|`.
- Clock-ready waits (platform.md 6): no timeout. These oscillators are internal and essentially always start, and
  a reset would only repeat the same wait through Bank 1. A timeout is only useful with a fallback (Later).

## Comparing images

Every build embeds the identity string `DMKHHKB1|AHJX01|<date>-<commit or dev>|END` (`IKAROSU|…` in `firmware/`, platform.md). Its length
changes with the date and commit (`26.11.30-dev` in the reference, `26.12.01-a7ecbf7` in a later build), which
shifts everything after it, so two builds of the same tree are not byte-identical. Compare images with that string
taken out, or compare extracted tables and symbols, as the reviews did.
