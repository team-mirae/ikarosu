# Hardware log (test keyboard only)

Unit: see [test-keyboard.md](test-keyboard.md). USB only, batteries out, DIP SW1+SW5 ON, SW6 OFF.

## 2026-11-27: first install of the recovery image

- Pre-install: `kbid.py --check` OK (A2.49 / B2.26). USB descriptors read from the registry differed from
  openhhkb's reconstruction (Multi-Media report 142 B, vendor OUT EP 0x04, country code 0x0F, 1 ms intervals);
  fixed in `bca06b5` before installing. No flash backup taken (decision: see the end of this entry).
- Installed `build/ikarosu-recovery-jis.hfb` (SHA-256 `20716a5e…060481`) with the official HHKB Keymap Tool.
- After install, over USB: reports the unit's type/revision/serial with app **A2.00**, boot B2.26; `--check` OK.
  Configuration and all three HID report descriptors byte-identical to stock A2.49. DIP read SW1+SW5 ON. Mode `01`.
  GetKeymap (std and Fn) equals the built keymap.
- Key health check (keyboard-troubleshooting `keyboard-health-check`): **every key registers.**
- **Observation: the ¥ key (PFU position 56, top row between ^ and BS, HID 0x89) actuates lower (deeper) than
  expected.** Possible causes:
  1. Mechanical, from the disassembly (dome/spring/housing seating at that position).
  2. Firmware: dmk on Hybrid ignores the factory EC calibration and uses a default baseline (800) with typical
     travel, so per-key actuation can differ from stock.

  To tell them apart: after reinstalling stock A2.49, check the ¥ key again. Still deep on stock → mechanical.
  Normal on stock → our image's thresholds; read the factory calibration at `0x08081000`–`0x080813FF` (EEPROM)
  for that key when we have a dump.

Skipped decision on the flash backup: the image writes EEPROM only on E0 (stock's three words) and SW6, and
Bank 1 is never written. The open risk is a crash before the SW6 check combined with RDP level 1.
