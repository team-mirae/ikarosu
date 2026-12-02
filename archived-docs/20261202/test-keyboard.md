> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# The test keyboard

> **Not enforced since 2026-12-01.** The user dropped the test/production rules: any build may go to any of
> their keyboards. This page is kept as a record of how the test keyboard was handled before.

Experimental (non-stock) firmware goes to **one** physical keyboard only. Several HHKB/Topre boards are in use,
some with the exact same SKU. On USB they look identical: same VID:PID `04fe:0022`, same descriptors, and no USB
serial (`iSerialNumber` = 0). The only per-unit ID reachable over USB is the PFU serial in the `0x02`
GetKeyboardInformation reply.

| Field | Test keyboard |
|---|---|
| Model | HHKB Professional HYBRID Type-S, JIS (label `PD-KB820WS`, rev A8, board Topre 39-AHJX-0121) |
| `0x02` type / revision | `PD-KB820WS` / `A8` |
| `0x02` serial | in `local/test-keyboard.json` (gitignored), recorded 2026-11-27 |
| Firmware at scan | app A2.49, boot B2.26, running state 0 |

`local/test-keyboard.json` also holds the full raw `0x02` reply from the scan. The `locationID` it lists is the USB
port, not an identity.

Not the test keyboard: the unit in openhhkb's 2026-11-17 passthrough capture reported `PD-KB820BS` rev A7, a
different keyboard. Its keymap is what tests [2] and [5] compare against.

## Rules

1. Before installing anything: unplug every other HHKB/Topre from USB, then run

   ```
   uv run --no-project --with 'hidapi==0.14.0.post4' python tools/kbid.py --check
   ```

   It sends only `0x02` (read-only) and refuses unless exactly one HHKB Hybrid is on USB and its type, revision
   and serial match `local/test-keyboard.json`. Only then open the `.hfb` in the official tool.
2. Builds are bound to this unit. `scripts/build.sh` won't run without `local/test-keyboard.json`. The image
   reports that unit's type, revision and serial (only the app version differs: A2.00), so `--check` still
   recognises the keyboard while our image runs. An image built for this unit must not be loaded into any
   other keyboard.
3. Stock firmware from PFU may be installed on any keyboard. These rules only cover non-stock images.
