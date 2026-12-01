# Calibration and key decision

Behaviour spec for the HHKB Professional HYBRID Type-S JIS. Reference: tag `ref-dmk-6cdd1ce` (main build Bank 2
49,132 B; recovery build the same in everything below unless stated). Values marked *(ELF)* were read from the
reference image. Background and measurements: [../calibration.md](../calibration.md) (ours).

## Purpose

Turn each 12-bit reading of a populated key (ec-scan.md) into a logical pressed/released state, the way stock
firmware A2.49 does: a per-key actuation threshold built from the factory calibration in EEPROM and a rest level
measured at power-up, with a fixed 50-count release hysteresis. Where that isn't possible for a key, a fallback
decides: a fixed actuation point on a per-key calibrated range ("classic"), or rapid trigger if a stored setting
asks for it.

## Inputs and outputs

- Input per valid sample: key position (col 0–14, row 0–4), reading 0–4095, the key's decision state.
- Input per pass: a settings snapshot (fallback parameters, below).
- Read-only EEPROM: the factory tables (below), the settings record (below).
- Output per sample: pressed/released (the key's matrix bit, ec-scan.md).
- Main variant only: rewrites of the settings record (below).

Invalid samples (ADC timeout, ec-scan.md) bypass this module: the key keeps its logical state and nothing here
changes.

## Decision order (every valid sample)

1. **Rest sampling** (always first): feed the reading to the key's rest learner (below). This may set the key's
   factory threshold *T* on this very sample.
2. **Factory rule**, if the key has a factory threshold *T* (non-zero):
   - if the key is currently down: pressed ⇔ reading > *T* − 50;
   - if the key is currently up: pressed ⇔ reading > *T*.

   That is, it presses strictly above *T* and releases at or below *T* − 50. Afterwards the key's fallback state is
   overwritten: logical state = the result, "latched" = the result, extreme = 0 (so the fallback would resume
   cleanly, though in practice a key never loses *T* once it has one).
3. **Fallback** otherwise (no *T* yet, or none possible for this boot): classic or rapid trigger, below.

"Currently down" is the key's logical state from its previous decision, whichever rule made it.

## Factory data (EEPROM, read-only; ikarosu never writes it)

| Address | Content | Used |
|---|---|---|
| 0x08081000 + 2·i | table T0, signed 16-bit LE, i = col·8 + row | no (factory rest level on another scale; see open questions) |
| 0x08081100 + 2·i | table F1, signed 16-bit LE: factory actuation distance above rest | **yes** |
| 0x08081200 + 2·i | table T2 (all 0 on the test keyboard except Ctrl = 1) | no |
| 0x08081310 | 16-bit validity word, 0xAAAA = tables valid | **yes** |
| 0x08081330, 0x08081338 | firmware version words (B2.26, A2.49 on the test keyboard) | no |

Index i = col × 8 + row (128 entries per table, 120 meaningful, 69 populated). Factory indices of every key are in
ec-scan.md's map.

## Rest learner and factory threshold (ikarosu)

Per key position, RAM only, reset at every MCU reset:

- a 16-bit sum and a sample count, both starting at 0; the threshold *T* starts at 0 (= none).
- Each valid sample while count < 16: add the reading to the sum, increment the count. Samples after the 16th
  are ignored for good (no re-learning, no tracking).
- On the 16th sample: rest = sum ÷ 16 (integer, rounded down). Read F1[i] and the validity word now. If
  validity = 0xAAAA **and** rest ≤ 700 **and** 800 ≤ F1[i] ≤ 2600, then *T* = rest + F1[i]. Otherwise *T* stays 0
  for the rest of this boot and the fallback decides this key until the next reset.

Consequences:

- The first 15 valid samples of every key are decided by the fallback; the 16th and later by the factory rule.
  At 1 kHz that is the first ~16 ms after the scan starts.
- A key held down at power-up gets a rest above 700 and stays on the fallback until the next reset. A key held
  only lightly can get an inflated rest ≤ 700 and so a deeper actuation point until the next reset.
- Every pass counts, including Hybrid wake-probe passes (ec-scan.md).
- *T* ranges 800…3300; *T* − 50 ≥ 750, so the arithmetic never underflows. 16 × 4095 fits the 16-bit sum.

**Same conditions for learning and deciding** (revised 2026-12-01 after the hardware failure). *T* is only as good
as the rest it is built on: the 16 rest samples must be taken under the same analog conditions as every later
sample of that key, because a constant offset in the reading is absorbed by the live rest only if it is present
in both. The scan guarantees this with a fixed op-amp warm-up on every pass (ec-scan.md, "Start of pass" step 6).
It matters for the first cell of a pass, row 0 column 0 (Ctrl), whose reading depends on how long the op-amp has
been on. In the reference it did not hold: Ctrl's rest was learned during the first 38 passes after reset, with a
long, incidental warm-up (about 75–110 µs, estimated), and decided afterwards with a short one (about 15–25 µs);
this happened to stay within Ctrl's factory margin. `firmware/`, built to the earlier ec-scan.md, sampled Ctrl
about 9 µs after op-amp enable on every pass, and Ctrl read as pressed from power-up. Deliberate difference from
the reference: one warm-up for all passes.

The learner does not try to detect or correct such a cell (it has no reference to compare with). A reading of the
learned rest, the threshold and the latest readings per key is available through the diagnostic command (usb.md
7.5), so a cell like this can be seen on hardware instead of guessed.

## Fallback: per-key range

Each key position has a range: baseline (reading at rest) and peak (reading bottomed out), from which:

- range = peak − baseline if peak > baseline, else 0; if range < 150, range = 1000 (unreachable: the loader only
  accepts a stored peak more than 150 above the baseline, and the defaults give 2370);
- scale = ⌊65,536,000 ÷ range⌋ (Q16 permille per count);
- travel(reading) = 0 if reading ≤ baseline, else min(1100, ⌊(reading − baseline) × scale ÷ 65,536⌋), in
  permille of the range (1000 = peak). The product fits 32 bits for every reachable range.

Ranges at boot:

- Defaults: baseline 800, peak 800 + 2370 = 3170 for every position (if baseline + 2370 exceeded 4095 the peak would
  be 4000; unreachable with these defaults).
- If the settings record is valid **and** its "custom calibration" flag is set, per key: baseline = stored value if
  20 ≤ value ≤ 2000, else 800; then peak = stored value if stored peak > (chosen baseline + 150) and ≤ 4095, else
  3170.

Nothing in ikarosu measures new ranges (dmk's interactive calibration can't be started: see Absent). Stored ranges
can only come from a record an earlier firmware wrote, or from ikarosu re-saving what it loaded.

All keys start up, not latched, extreme 0.

## Fallback parameters

Defaults *(ELF: initial values `00 05 ee 02 19 00 19 00 32 00`, classic hysteresis `64 00`; the loader then applies
the same values)*:

| Parameter | Default | From the settings record if valid | Range check |
|---|---|---|---|
| rapid trigger enabled | off | byte at offset 308 | 0 = off, non-zero = on (see below) |
| bottom dead zone (steps of 25 permille) | 5 | byte 309, only if debug-flags bit 6 is set | ≤ 10 |
| actuation point (permille) | 750 | u16 at 310 | 25…1125 |
| RT press distance | 25 | u16 at 312 | 25…1125 |
| RT release distance | 25 | u16 at 314 | 25…1125 |
| reset zone (top dead zone) | 50 | u16 at 316 | ≤ 150 |
| classic release hysteresis | 100 | u16 at 322 | 25…1125 |

Out-of-range stored values keep the default. After loading: if actuation ≤ reset zone, actuation = reset zone + 25.

Deliberate difference from the reference: the reference copies byte 308 into a C boolean without normalising it,
so stored values other than 0 and 1 give undefined results. The requirement is 0 = off, any other value = on. No
firmware writes values other than 0 and 1 there.

Per pass, the snapshot used for every key of the pass:

- in classic mode, the "release" parameter is the classic hysteresis (not the RT release distance);
- in rapid-trigger mode with the custom-calibration flag clear, RT press and release distances are raised to at
  least 100;
- actuation, press and release are capped at 1000 (the bottom of travel; no curve, see Absent).

## Fallback: classic mode (rapid trigger off)

With actuation *A*, hysteresis *H*, reset zone *Z* (*A* > *Z* always holds):

- press point P = *A*; release point R = max(*Z*, *A* − *H*) if *A* > *H*, else *Z*;
- key up → down when travel ≥ P; key down → up when travel ≤ R. (Travel ≤ *Z* is always up, which R ≥ *Z* already
  implies.)

Equivalently, in raw counts per key: press when reading ≥ P_raw, release when reading < R_raw, where P_raw is the
smallest reading with travel ≥ P and R_raw the smallest reading with travel ≥ R + 1. The reference precomputes
these two raw thresholds per key and uses them directly; results are identical to evaluating travel each sample,
and an implementation may do either.

With the defaults (*A* = 750, *H* = 100, *Z* = 50) and the default range, every key presses at reading ≥ 2578 and
releases at reading ≤ 2342. This is the fallback that made ¥ actuate deep before the factory rule
(../calibration.md).

## Fallback: rapid trigger (only if a stored record enables it)

Per key: logical state (down), latched flag, extreme (a travel value). Per sample, with travel *v* capped at 1000,
reset zone *Z*, actuation *A*, press distance *p*, release distance *r*, dead-zone edge E = 1000 − 25 × (bottom dead
zone) (0 if that would be negative), and anchor = min(*v*, E):

1. *v* ≤ *Z*: up, not latched, extreme = *v*.
2. Not latched: if *v* ≥ *A*: latched, down, extreme = anchor. Else up, extreme = *v*.
3. Latched and down: first lower the extreme to E if above it. If anchor > extreme: extreme = anchor (stays down).
   Else if extreme − *v* ≥ *r*: up, extreme = *v*.
4. Latched and up: if *v* < extreme: extreme = *v*. Else if *v* − extreme ≥ *p*: down, extreme = anchor.

Result = down. Rapid trigger is fixed for a boot (nothing in ikarosu can toggle it at run time).

The extreme is only read while the key is latched, and steps 1 and 2 overwrite it before it can be read again. So
its value while not latched is unobservable. (The reference stores 0 instead of *v* in step 1 once its per-key raw
thresholds are built, a few dozen passes after boot; this changes no output.)

## Settings record (EEPROM 0x08081500, 336 bytes)

The record holds the fallback ranges and parameters above plus other settings owned by other specs (hold-tap,
LEDs, Grave Escape, Hybrid power and Bluetooth; see eeprom.md, hybrid.md). Little-endian throughout.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic 0x484B4A45 (bytes `45 4A 4B 48`, JIS geometry) |
| 4 | 1 | version 2 |
| 5 | 1 | actuation percent (= actuation ÷ 10, written, not read) |
| 6 | 2 | CRC-16 of bytes 8–335 |
| 8 | 150 | baseline, u16 × 75, index col × 5 + row (unpopulated cells included) |
| 158 | 150 | peak, u16 × 75, same order |
| 308 | 10 | fallback parameters (rapid trigger, bottom dead zone, actuation, press, release, reset; table above) |
| 318 | 1 | scan rate: bits 0–2 rate index 0–4 (ec-scan.md); bits 3–4 Grave Escape ignore; bit 7 USB power saving |
| 319 | 1 | tapping term (10 ms units, 5–50) |
| 320 | 1 | quick-tap term (10 ms units, 0–50) |
| 321 | 1 | flags: bit 0 permissive hold, bit 1 tap preferred, bit 2 USB oversampling, **bit 3 custom calibration**, bit 4 debug (mirror), bits 6–7 LED 0 mode low bits |
| 322 | 2 | classic release hysteresis |
| 324 | 6 | actuation-curve bytes (absent feature; kept, see below) |
| 330 | 2 | LED modes (low nibbles); high nibble of byte 330: Bluetooth sleep-probe Hz; high nibble of 331: Grave Escape overrides |
| 332 | 1 | debug flags: bits 0–5 debug (no effect in ikarosu; loaded and re-saved), bit 6 bottom-dead-zone byte valid, bit 7 packed Hybrid format |
| 333 | 3 | Hybrid: battery oversampling, sleep minutes, matrix wake, indicator flags, button actions, deep-sleep timer, last Bluetooth profile (hybrid.md) |

CRC: CRC-16/CCITT-FALSE (polynomial 0x1021, initial 0xFFFF, no reflection, no final XOR) over bytes 8–335
(328 bytes). Check value: "123456789" → 0x29B1.

**Loading** (once, at scan initialisation, before the first pass): the record is used only if magic, version and
CRC all match; otherwise every value is the default. When used: the curve bytes are each range-checked and kept
only if valid, otherwise that byte keeps its built-in default (defaults `00 0f 32 50 28 0a`). Valid ranges, by
offset: 324 enable 0–1, 325 point 1 2–94, 326 point 2 4–96, 327 point 3 6–98, 328 depth 31–45, 329 smoothing
0–10. Each byte is checked on its own; no cross-check between points. Calibration-related fields are as in the
tables above; the other fields are per their owners' specs (eeprom.md has the full decode).

**Writing (main variant only; the recovery variant never writes it).** Any change to a stored setting marks the
record dirty; in ikarosu the only thing that can is the Bluetooth last-profile byte (hybrid.md). 500 ms after the
latest change, the USB task (tasks.md) writes the whole record:

1. Write only if the region is ours: magic and version match; or the magic is ours with another version and bytes
   324–335 are all zero; or all 336 bytes are zero. Any other content (foreign or legacy data) is never
   overwritten; the change is then dropped (the dirty flag was already cleared, so the next change tries again).
2. Unlock data-EEPROM writes if locked (FLASH_PEKEYR ← 0x89ABCDEF, then 0x02030405). If still locked: mark dirty
   again and stop.
3. Build the record from a consistent snapshot of all values (taken with interrupts masked): the currently loaded
   ranges (defaults or stored), parameters, custom-calibration flag (default set), curve bytes, and the other
   fields; then the CRC.
4. For each 32-bit word whose EEPROM content differs: wait for not-busy, clear the error flags (WRPERR, PGAERR,
   SIZERR, NOTZEROERR, FWWERR) and EOP, write the word, wait for not-busy, verify. On an error flag or a mismatch:
   relock (PECR.PELOCK), mark dirty again (retried after another 500 ms) and stop. After each written word,
   sleep 1 ms.
5. Relock.

The CRC is in the second word (bytes 4–7) and words are written in address order, so it changes before the body;
a reset part-way leaves a record whose CRC fails, and the next boot uses defaults (the factory rule is unaffected; only fallback ranges and settings revert).

Consequence: on a keyboard with no record, the first Bluetooth profile change in the main variant creates one
holding the defaults (baseline 800, peak 3170 for all 75 cells, custom-calibration flag set). Loading that record
gives the same behaviour as having none.

## State and lifetime

| State | Where | Lifetime |
|---|---|---|
| rest sum, rest count, factory threshold *T* per key position (75) | RAM | reset |
| baseline, peak, scale per key; fallback parameters | RAM, loaded from the record | reset; never changed at run time |
| per-key decision state: down, latched, extreme | RAM | reset; cleared to up at load |
| settings record | EEPROM 0x08081500 | permanent; main variant rewrites it as above |
| factory tables | EEPROM 0x08081000–0x0808133F | permanent; read-only |
| diagnostic record per key position (75): latest valid reading, minimum, maximum, logical-change count (revised 2026-12-01; only in builds with the diagnostic command) | RAM | reset; minimum, maximum and change count also cleared by the diagnostic reset (usb.md 7.5) |

Diagnostic record (revised 2026-12-01 after the hardware failure), updated in the decision step for every valid
sample (ec-scan.md: interrupts enabled, outside the timed window, from RAM only):

- latest = the reading; minimum and maximum since boot or the last diagnostic reset (start 0xFFFF and 0, so a
  position never sampled reads minimum 0xFFFF, maximum 0);
- change count: incremented, saturating at 0xFFFF, whenever the key's logical state after this decision differs
  from before it, whichever rule decided (factory rule or fallback). A press and its release count 2.

Invalid samples change none of these (they are counted per pass in ec-scan.md's timing record). A diagnostic
reset requested over USB is applied by the scan task at the start of its next pass, so the record is only ever
written by the scan task.

## Timing and priorities

- The decision for a cell runs in the scan task, during the following cell's discharge with interrupts enabled
  (ec-scan.md); the last cell of a pass is decided right after the pass. Every decision of a pass is made before
  that pass's rows are published, so the pipelining adds no latency.
- The factory threshold is fixed from the 16th valid sample of each key (≈ 16 ms after the first pass at 1 kHz,
  ≈ 176 ms on battery at 11 ms).
- Record writes run in the USB task at priority 2, 500 ms after the last change: per changed word the EEPROM
  programming time (a few ms on the L0) plus a 1 ms sleep; a full 84-word record takes a few hundred ms. The scanner keeps running meanwhile (its timed window runs from SRAM, ec-scan.md).

## Edge cases and failure handling

- Factory validity word not 0xAAAA (e.g. a board whose tables were never written): no key gets *T*; the fallback
  decides every key for the whole boot.
- F1 out of 800–2600 for a key (corrupt or unexpected): that key alone uses the fallback.
- ADC timeouts during the first samples: not counted; rest learning just takes longer.
- A key down when its *T* appears: the 16th sample is judged with the "down" rule (> *T* − 50) using the fallback's
  logical state.
- A settings record with rapid trigger on: keys on the fallback (first 15 samples, or keys without *T*) use rapid
  trigger; keys with *T* never do.
- A key whose resting reading is high for an analog reason (revised 2026-12-01; seen on Ctrl, the first cell of a
  pass, with too short an op-amp warm-up): if its 16-sample rest is above 700 it gets no *T* and the fallback
  decides it (press at 2578 with the defaults), so it chatters when its readings straddle the fallback's points; if
  the rest is ≤ 700 but later readings run higher than during learning, its effective actuation is shallower by the
  difference. Neither is reported by the key itself; the diagnostic command shows both (rest kind 5, threshold
  kind 3, latest/min/max kinds 0–2, change count kind 7; usb.md 7.5).
- Stored curve bytes outside their valid ranges are replaced by defaults the next time the main variant saves.

## What is ikarosu-specific

- The rest learner, factory threshold and stock-style rule (our `recovery/keyboard/modules/pfu/ikarosu_calib.c`,
  hooked into the scan by `patches/0002`). Everything above "Fallback" is ours.
- The fallback is dmk's, unchanged in behaviour; on the Hybrid, dmk ignores the factory baseline (it uses 800).
- The main variant writes the settings record only through dmk's deferred writer, and only for the Bluetooth
  profile byte, because ikarosu builds no VIA tuning controls.

## Absent (compiled out or unreachable)

- Actuation curve: always off (travel is linear); the curve bytes load and save but never apply.
- Analog debug feed, calibration progress log, analog snapshot (no console, no VIA custom channel).
- dmk's interactive calibration (16-sample baseline capture and peak recording, "finish" and "enable" requests):
  the code exists in the reference image but nothing can start it, because the VIA custom-value handler is not
  built. Its stored results are still honoured.
- Every run-time setter for actuation, rapid trigger, hysteresis, scan rate, oversampling, debug flags: none
  reachable.
- The diagnostic read-back of thresholds and rest levels (our module has one; nothing calls it, and the linker
  drops it). Revised 2026-12-01 after the hardware failure: the new firmware has it again, as part of the
  diagnostic command 0xF0 (usb.md 7.5), in the builds that enable that command. This is a deliberate difference
  from the reference, which removed 0xF0 on 2026-11-28 (docs/presence.md).

## Test vectors

Factory rule (host-checkable from this spec):

1. Rest learning: 16 valid samples of 180, F1 = 1667 (¥ on the test keyboard), validity 0xAAAA → *T* = 1847.
   Readings 180, 1846, 1847, 1848, 1900, 1798, 1797, 1796, 1848, 0 after that → pressed 0, 0, 0, 1, 1, 1, 0, 0, 1,
   0.
2. Samples 175, 185 alternating × 8 → rest 180. Samples 0 × 15 and 15 → sum 15 → rest 0.
3. Rest 701 → no *T*. Rest 700, F1 1900 → *T* = 2600. F1 799 or 2601 → no *T*. Validity 0xAAAB → no *T*.
4. An invalid sample between valid ones does not count: 15 valid, 1 invalid, 1 valid → *T* set on the 17th
   sample, not the 16th.
5. Before *T* (samples 1–15), with defaults: reading 2578 → pressed, 2577 → not (from up); 2343 → stays pressed,
   2342 → released (from down).
6. Diagnostic record (revised 2026-12-01 after the hardware failure): after a reset, a key with valid samples 180,
   175, 2700, 190 → latest 190, minimum 175, maximum 2700. With *T* = 1847 already set and readings 100, 1900,
   1900, 100 → change count 2 (one press, one release). An invalid sample in between changes nothing. After a
   diagnostic reset and no further sample: minimum 0xFFFF, maximum 0, change count 0, latest unchanged.
7. Learned rest as reported by the diagnostic (kind 5, usb.md 7.5): 16 valid samples of 900 → kind 5 = 900, kind
   6 = 16, *T* = 0 (rest above 700), kind 4 = 0. 10 valid samples so far → kind 5 = 0, kind 6 = 10.

From hardware (test keyboard, an earlier ikarosu build with the same rule, docs/data/2026-11-27-step2-thresholds.txt;
rest values depend on scan timing, so treat as plausibility checks): Esc rest 151 → *T* 1970 (F1 1819); ¥ rest 180
→ 1847 (F1 1667); 4 rest 338 → 2401 (F1 2063). Factory F1 range on that keyboard 1388–2063; bottom-out readings
2645–3094 (docs/data/2026-11-27-dmk-readings-bottom-out.txt).

Classic fallback (defaults *A* 750, *H* 100, *Z* 50):

| baseline | peak | scale | press at reading ≥ | released at reading ≤ |
|---|---|---|---|---|
| 800 | 3170 | 27652 | 2578 | 2342 |
| 150 | 2900 | 23831 | 2213 | 1940 |
| 20 | 4095 | 16082 | 3077 | 2672 |
| 2000 | 4095 | 31282 | 3572 | 3363 |

Rapid trigger (range 800/3170, *A* 750, *p* = *r* = 25, *Z* 50, dead zone 5 → E = 875). Input travel sequence and
expected (down, extreme) after each:

| travel | 0 | 500 | 749 | 750 | 900 | 1000 | 860 | 851 | 850 | 849 | 824 | 850 | 874 | 875 | 600 | 60 | 50 | 700 | 750 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| down | 0 | 0 | 0 | 1 | 1 | 1 | 1 | 1 | 0 | 0 | 0 | 1 | 1 | 1 | 0 | 0 | 0 | 0 | 1 |
| extreme | 0 | 500 | 749 | 750 | 875 | 875 | 875 | 875 | 850 | 849 | 824 | 850 | 874 | 875 | 600 | 60 | 50 | 700 | 750 |

(Readings for a given travel: the smallest reading with that travel, e.g. 750 → 2578, 1000 → 3171.)

Settings record (CRC-16/CCITT-FALSE): the records ikarosu's main variant writes on a keyboard that started without
one. With last profile 0: header `45 4a 4b 48 02 4b 37 31` (CRC 0x3137), body = `20 03` × 75, `62 0c` × 75, then
bytes 308–335 = `00 05 ee 02 19 00 19 00 32 00 84 16 0f 89 64 00 00 0f 32 50 28 0a 12 03 c0 9f 3e 86`. Same with
last profile 1: byte 335 = `a6`, CRC 0x1555. The last profile starts at 0 and only a change marks the record
dirty, so the first record written is never the profile-0 one: selecting profile 1 writes the `a6` record, and
the profile-0 record appears only after a later switch back to 0. (Field values from the defaults above and the Hybrid/LED
defaults in hybrid.md and indicators.md; the byte at 333 encodes the stored sleep minutes, 30, which ikarosu
ignores.)

## Open questions

1. **Re-learning rest:** stock's source of T0 on a normal boot is unknown (../calibration.md). Should a key held at
   power-up get a second chance (for example re-learn once it has read below some level), or keep the reference's
   "fallback until reset"?
2. **Fallback for keys without *T*:** the fallback's defaults (actuation at reading 2578) are much deeper than
   stock's uncalibrated rule (fixed 1375, release 1175, ../calibration.md). Keep dmk's for equivalence, or switch
   to stock's fixed threshold as the fallback?
3. **Rapid trigger and the settings record:** nothing in ikarosu can turn rapid trigger on or measure ranges. Drop
   the RT and stored-range paths (read the record only to preserve it), or keep them for equivalence with a record
   left by older firmware?
4. **Writing the whole record for a Bluetooth profile change** rewrites calibration ranges and settings too. Should
   the new firmware keep the profile byte elsewhere (eeprom.md) and leave this record read-only?
5. **T0 and T2:** unused. If T0 turns out to be the factory rest level, *T* could be T0 + F1 on the factory scale
   instead of a live rest (would need the scale offset, about +170 counts on the test keyboard).
