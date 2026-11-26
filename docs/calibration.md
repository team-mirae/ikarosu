# Factory calibration (in progress)

Goal: read the Hybrid's per-key factory calibration the way stock A2.49 does, **read-only**, so actuation matches
stock on every key. Motivation: with dmk's defaults (baseline 800, travel 2370, actuation 75 %) the ¥ key
actuated deep on the test keyboard and was normal on stock ([hardware-log.md](hardware-log.md)).

## Findings so far (static, stock A2.49 Bank 2, disassembled from the official .hfb)

EEPROM constants referenced by the application, all inside its settings code (`0x0801ae00`–`0x0801b800`):
`0x08081000`, `0x08081100`, `0x08081200`, `0x08081310`, `0x08081320`, `0x08081338`, `0x08081340`, `0x08081350`,
`0x08081360`, plus the keymap/profile areas `0x08080000`–`0x08080700`.

- `0x0801af24`: writes the word at `0x08081310` and `0x08081320` (`0x0000FFFF`), clears `0x08081000` + 0x210
  bytes word by word, then writes `0x08081310`/`0x08081320` again (value 0). Looks like the erase path of the
  calibration block, with markers at `0x08081310`/`0x08081320` written before and after.
- `0x0801aed8`: same pattern for `0x08081200`–`0x080812FF` with marker `0x08081320`.
- The EEPROM writer is `0x08012144(type=2 word, addr, value)` between unlock `0x08012194` and lock `0x08012124`.

## Next
1. Find the readers of `0x08081000` / `0x08081100` / `0x08081200` in the scan / ADC path and work out the record
   layout (per-key index `col·8+row`?, 16-bit values?, which one is threshold vs baseline).
2. Check whether stock actually calls the erase paths above outside factory/service commands (it must not on
   normal boot, or the table couldn't survive).
3. Implement a read-only loader in our module, with range checks, falling back to dmk defaults.
