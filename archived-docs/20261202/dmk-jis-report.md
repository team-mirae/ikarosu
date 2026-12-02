> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Report: recovery image on the HHKB Hybrid Type-S JIS, and dmk JIS verification

Part A is our internal report (private). Part B is a draft for a GitHub issue on aroum/dmk, written so that it
mentions neither this project nor Mirae Research, and holds no serial numbers or PFU firmware bytes. Edit it freely.

---

## Part A: what we did (2026-11-26 – 2026-11-27)

**Goal 1, done:** a recovery image that adds no features, looks like a stock HHKB-Hybrid to the official HHKB
Keymap Tool, reports an older version (A2.00), and lets the tool reinstall stock A2.49. Proven on hardware on
2026-11-27.

### Hardware facts established
- MCU **STM32L072RBT6** (LQFP64, 128 KB flash, 6 KB EEPROM), read from the board photo. openhhkb had assumed an F0;
  dmk's docs say L072CZY6. Bluetooth module **Kaga FEI EC2832** (nRF52832).
- Flash: Bank 1 = PFU updater `0x08000000`–`0x0800FFFF` (never touched); Bank 2 = application at `0x08010000`.
- `.hfb` layout: outer CRC-16/MCRF4XX, inner STM32 CRC, 64 KB Bank 2, the nRF section (must stay genuine), model
  `AHJX01`, version.
- Test keyboard: `PD-KB820WS` rev A8 (serial in `local/test-keyboard.json`). USB has no serial; units are told
  apart only by the PFU serial in the `0x02` reply. Experimental firmware goes to this unit only
  ([test-keyboard.md](test-keyboard.md)).

### Stock A2.49, from static analysis
- **E0 handoff** = write EEPROM `0x08080360`=0, `0x08080370`=0, `0x08081350`=1, flush the nRF link, reset. No erase,
  no jump. E1–E3 are refused by the application: Bank 1 receives the update.
- **JIS key matrix** table at `0x0801d9ac` equals dmk's JIS `LAYOUT` for all 69 keys (Part B).
- Factory per-key calibration lives in EEPROM `0x08081000`–`0x0808133F` (in progress: `docs/calibration.md`).

### The image
- dmk (submodule, pinned) with its `ec`, `hybrid`, `dip_switch` and `indicators_system` modules unmodified, VIA/Vial
  and extras compiled out, one patch so our module owns the USB layer.
- Our `pfu` module: stock USB descriptors (byte-identical to the unit's, read 2026-11-27), the PFU vendor protocol,
  fixed keymap (factory JIS + new bottom row, stock Mac Fn layer), stock's E0 handoff. Keymap writes from the tool
  are acknowledged and discarded. EEPROM is written only by E0 (stock's three words) and by dmk's SW6 recovery.
- Builds are bound to the test unit and report its type, revision and serial. `tools/kbid.py --check` guards
  every install.
- Host tests: 162 captured tool requests replayed, replies equal to a real keyboard's, keymap, descriptors,
  packed `.hfb` CRCs, unit identity. A virtual HHKB (openhhkb's `vhhkb`) ran the official tool against our protocol.

### On hardware (2026-11-27)
1. Pre-install descriptor check found three differences from openhhkb's reconstruction (Multi-Media report
   142 B, vendor OUT endpoint 0x04, JIS country code, 1 ms intervals); fixed first.
2. Official tool installed our `.hfb` (A2.49 nRF section + our Bank 2). The image booted: all 69 keys registered in
   the key health check, the tool read A2.00 and our keymap, descriptors and DIP state matched.
3. The ¥ key actuated deep. Normal again on stock, so it's dmk's default thresholds on Hybrid (fixed baseline 800,
   actuation 75 %), not the disassembly. Kept for the recovery image.
4. Back to stock: the tool first showed a stale "A2.50" (the version in our container) until it was restarted;
   then E0 → E1 → E3 and the keyboard reported **A2.49** again. Our E0 handoff works.

### Not done or not verified
- No flash backup (ROM DFU) was taken: skipped by decision. RDP level unknown.
- SW6 recovery not exercised on this unit (E0 path was enough).
- dmk's own (VIA) JIS build was never installed; only our build, which shares its matrix and EC code.
- Bluetooth was not used; the nRF section stayed stock.

### Next
- Read the factory calibration the way stock does (read-only), so actuation matches stock on every key.

---

## Part B: draft GitHub issue for aroum/dmk

**Title:** HHKB Hybrid Type-S JIS (PD-KB820WS): JIS matrix verified on hardware and against stock A2.49

Hi! Feedback for the JIS Hybrid, which `models.md` lists as unverified.

**Board**
- HHKB Professional HYBRID Type-S JIS, `PD-KB820WS`, rev A8, board Topre 39-AHJX-0121.
- MCU marking: **STM32L072RBT6** (LQFP64, 128 KB flash), not the L072CZY6 in the docs. BLE module: Kaga FEI
  EC2832 (nRF52832), not the Taiyo Yuden part.
- Stock firmware A2.49, boot B2.26.

**Matrix**
- Statically: the stock A2.49 application holds a matrix-to-key-position table (index `col·8+row`, at
  `0x0801D9AC` in Bank 2). It matches dmk's JIS `LAYOUT` for all 69 keys, and has no entries outside it.
- On hardware: a build using dmk's `hhkb` keyboard with `HHKB_HYBRID` + `HHKB_JIS` (matrix, EC and DIP modules
  unmodified; my own USB layer) registered all 69 keys.

**Install and return to stock**
- `patch_hybrid_hfb.py --layout jis` over the official `HHKB820_FW_JP_A249.hfb` was accepted by the stock
  updater through the official Keymap Tool.
- The way back worked without SW6: stock's own `0xE0` handler (from the A2.49 disassembly) writes EEPROM
  `0x08080360` = 0, `0x08080370` = 0, `0x08081350` = 1, then resets. No erase. Doing the same from Bank 2 put the
  keyboard back in the updater, and the Keymap Tool reinstalled A2.49.

**Calibration**
- With the default Hybrid thresholds (baseline 800, typical travel, 75 %) every key works, but the ¥ key
  (row 4, col 13, i.e. `{4, 13}`) actuates noticeably deeper than on stock. It's back to normal on stock firmware,
  so this is the unmapped factory calibration, not mechanical.

**Not tested:** dmk's own VIA build, SW6 recovery, Bluetooth, battery.

<details><summary>JIS matrix table (dmk LAYOUT vs stock A2.49)</summary>

Stock position = 69 − dmk physical index.

| # | Key | dmk `{row, col}` | Stock index `col·8+row` | Stock position | Match |
|---|---|---|---|---|---|
| 0 | Esc | {4, 0} | 4 | 69 | yes |
| 1 | 1 | {4, 3} | 28 | 68 | yes |
| 2 | 2 | {4, 2} | 20 | 67 | yes |
| 3 | 3 | {4, 4} | 36 | 66 | yes |
| 4 | 4 | {4, 5} | 44 | 65 | yes |
| 5 | 5 | {4, 6} | 52 | 64 | yes |
| 6 | 6 | {4, 7} | 60 | 63 | yes |
| 7 | 7 | {4, 11} | 92 | 62 | yes |
| 8 | 8 | {4, 8} | 68 | 61 | yes |
| 9 | 9 | {4, 9} | 76 | 60 | yes |
| 10 | 0 | {4, 10} | 84 | 59 | yes |
| 11 | - | {4, 12} | 100 | 58 | yes |
| 12 | ^ | {4, 14} | 116 | 57 | yes |
| 13 | ¥ | {4, 13} | 108 | 56 | yes |
| 14 | BS | {2, 13} | 106 | 55 | yes |
| 15 | Tab | {2, 0} | 2 | 54 | yes |
| 16 | Q | {2, 3} | 26 | 53 | yes |
| 17 | W | {2, 2} | 18 | 52 | yes |
| 18 | E | {2, 4} | 34 | 51 | yes |
| 19 | R | {2, 5} | 42 | 50 | yes |
| 20 | T | {2, 6} | 50 | 49 | yes |
| 21 | Y | {2, 7} | 58 | 48 | yes |
| 22 | U | {2, 11} | 90 | 47 | yes |
| 23 | I | {2, 8} | 66 | 46 | yes |
| 24 | O | {2, 9} | 74 | 45 | yes |
| 25 | P | {2, 10} | 82 | 44 | yes |
| 26 | @ | {2, 12} | 98 | 43 | yes |
| 27 | [ | {2, 14} | 114 | 42 | yes |
| 28 | Enter | {0, 13} | 104 | 41 | yes |
| 29 | Ctrl | {0, 0} | 0 | 40 | yes |
| 30 | A | {0, 3} | 24 | 39 | yes |
| 31 | S | {0, 2} | 16 | 38 | yes |
| 32 | D | {0, 4} | 32 | 37 | yes |
| 33 | F | {0, 5} | 40 | 36 | yes |
| 34 | G | {0, 6} | 48 | 35 | yes |
| 35 | H | {0, 7} | 56 | 34 | yes |
| 36 | J | {0, 11} | 88 | 33 | yes |
| 37 | K | {0, 8} | 64 | 32 | yes |
| 38 | L | {0, 9} | 72 | 31 | yes |
| 39 | ; | {0, 10} | 80 | 30 | yes |
| 40 | : | {0, 12} | 96 | 29 | yes |
| 41 | ] | {0, 14} | 112 | 28 | yes |
| 42 | LShift | {3, 0} | 3 | 27 | yes |
| 43 | Z | {3, 3} | 27 | 26 | yes |
| 44 | X | {3, 2} | 19 | 25 | yes |
| 45 | C | {3, 4} | 35 | 24 | yes |
| 46 | V | {3, 5} | 43 | 23 | yes |
| 47 | B | {3, 6} | 51 | 22 | yes |
| 48 | N | {3, 7} | 59 | 21 | yes |
| 49 | M | {3, 11} | 91 | 20 | yes |
| 50 | , | {3, 8} | 67 | 19 | yes |
| 51 | . | {3, 9} | 75 | 18 | yes |
| 52 | / | {3, 10} | 83 | 17 | yes |
| 53 | _ (ろ) | {3, 12} | 99 | 16 | yes |
| 54 | ↑ | {3, 14} | 115 | 15 | yes |
| 55 | RShift | {3, 13} | 107 | 14 | yes |
| 56 | Fn (left) | {4, 1} | 12 | 13 | yes |
| 57 | 半角/全角 | {1, 1} | 9 | 12 | yes |
| 58 | ◇ (LGUI) | {1, 3} | 25 | 11 | yes |
| 59 | Alt (left) | {0, 1} | 8 | 10 | yes |
| 60 | 無変換 | {3, 1} | 11 | 9 | yes |
| 61 | Space | {1, 6} | 49 | 8 | yes |
| 62 | 変換 | {1, 11} | 89 | 7 | yes |
| 63 | かな | {1, 8} | 65 | 6 | yes |
| 64 | Alt (right) | {1, 9} | 73 | 5 | yes |
| 65 | Fn (right) | {1, 10} | 81 | 4 | yes |
| 66 | ← | {1, 12} | 97 | 3 | yes |
| 67 | ↓ | {1, 14} | 113 | 2 | yes |
| 68 | → | {1, 13} | 105 | 1 | yes |

</details>
