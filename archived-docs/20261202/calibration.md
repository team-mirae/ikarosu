> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Factory calibration

Goal: read the Hybrid's per-key factory calibration the way stock A2.49 does, **read-only**, so actuation matches
stock on every key. Motivation: with dmk's defaults (baseline 800, travel 2370, actuation 75 %) the ¥ key
actuated deep on the test keyboard and was normal on stock ([hardware-log.md](hardware-log.md)).

## Findings (static, stock A2.49 Bank 2, disassembled from the official .hfb)

Per-key tables are 128 signed 16-bit values, indexed like the matrix table (`col·8+row`, 120 used):

| RAM | EEPROM | Loaded at boot | Role (from the code) |
|---|---|---|---|
| T0 `0x2000066e` | `0x08081000` | **no** | Written by the calibration routine in state 0 (`0x0801c00e`) and saved by `0x0801b46c`. Probably the measured rest level |
| T1 `0x2000076e` | `0x08081100` | yes (`0x0801b0b4`) | Written by the calibration routine in state 2 (`0x0801c020`); saved by `0x0801b46c` |
| T2 `0x2000086e` | `0x08081200` | yes (`0x0801b1ac`) | Adjusted at runtime by `0x0801bee0` (adds a delta per key); unknown purpose |

- **Key decision** (`0x08014da8`): press threshold = **T0[k] + T1[k]**; while the key is down the release
  threshold is that **− 50** (hysteresis). A key is pressed when the reading (`0x0801c3b4`) is **greater**.
- When flag `0x20000071` is set, a fixed threshold **0x55F = 1375** is used instead (release 1175): likely the
  uncalibrated / calibration-mode fallback. That's far below dmk's Hybrid default (800 + 0.75 × 2370 ≈ 2578),
  which fits every key (¥ most noticeably) actuating deeper on our image.
- `0x08081310` holds `0xAAAA` once the tables are valid (written last by the save routines).
- Boot order (`0x0801c56e`…): `0x0801b788` (version word at `0x08081338`), load T1, load T2, …
- The tables are also served by a factory message handler (`0x08014044`, commands `0x10`–`0x30`, reached from
  `0x08016a56`), which looks like the nRF/factory channel, not the USB vendor protocol.
- Open: where T0 comes from on a normal boot (not loaded from EEPROM: measured at power-up?), the reading's
  scale versus dmk's ADC reading, and what T2 is for.

## Measured on the test keyboard (2026-11-27, step 1 build)

Data: `data/2026-11-27-factory-tables.txt`, `data/2026-11-27-dmk-readings-bottom-out.txt`.

- EEPROM `0x08081000` (T0): 210–538. `0x08081100` (T1): 1388–2063. `0x08081200` (T2): all 0 except Ctrl = 1.
  `0x08081310` = `0xAAAA` (valid). `0x08081330` = B2.26, `0x08081338` = A2.49 (corrected 2026-11-28; was misread as `0x1338`/`0x1340`).
- dmk's readings: rest about 0–350, bottom-out **2645–3094** (¥ lowest, 2645), full travel 2565–3006.
- T0 tracks dmk's rest level (correlation 0.73) about +170 higher: T0 looks like the factory-measured rest level
  on a slightly offset scale. T1 is then the factory actuation point above rest.
- **Why ¥ felt deep:** dmk's fixed threshold is 800 + 0.75 × 2370 = **2578**, which is 97 % of ¥'s bottom-out
  reading (2645). Other keys reach 2750–3100, so they actuate at 83–93 %, deep but less noticeably.
- Stock's rule on these numbers puts actuation around **63–73 %** of each key's range (¥: T1 = 1667, or
  rest + T1 ≈ 1804, against 2645).

## Plan (one step per flash, see the workflow in hardware-log.md); both steps done 2026-11-27

1. **Diagnostic build, no behaviour change:** our vendor channel gets a read-only command that returns the
   EEPROM tables (`0x08081000`–`0x0808133F`) and dmk's live raw reading per key. Flash, read the tables and the
   rest/bottom-out readings for a few keys, including ¥. Done 2026-11-27 (hardware-log.md).
2. **Factory thresholds:** compute each key's threshold from the factory tables on dmk's scale, read-only, with
   range checks and dmk's defaults as fallback. Flash, check every key and actuation depth. Done 2026-11-27:
   every key registers and feels like stock (hardware-log.md). The clean-room firmware implements the same rule
   (spec/calibration.md).
