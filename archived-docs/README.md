# Archived documentation

Snapshots of `docs/` taken before a rewrite. They record what was written at the time and are kept for reference:
they may not match the current code, and where they disagree, the code and [docs/](../docs/README.md) win.
Nothing here is updated after it is archived.

| Snapshot | Taken | Why |
|---|---|---|
| [20261202/](20261202/) | 2026-12-02 | before `docs/` was rewritten for 1.0.0, when the official build became the clean-room `firmware/` |

## What 20261202 holds

All of `docs/` as it was, including pages that are no longer in `docs/`:

- [spec/](20261202/spec/): the full clean-room specs `firmware/` was written from (platform, tasks, EEPROM, EC scan,
  calibration, keys, indicators, USB, Vial, Hybrid, DIP switches). Code comments in `firmware/` cite these.
- [usb-identity.md](20261202/usb-identity.md), [keymap.md](20261202/keymap.md) (the layout
  `recovery/keymap/gen_keymap.py` was written from), [calibration.md](20261202/calibration.md),
  [test-keyboard.md](20261202/test-keyboard.md).
- [dmk-jis-report.md](20261202/dmk-jis-report.md), [dmk-scan-time-report.md](20261202/dmk-scan-time-report.md),
  [dmk-diagnostics-fix.patch](20261202/dmk-diagnostics-fix.patch): dated reports on dmk.
- The pre-rewrite versions of every page still in `docs/`, the hardware log and its data, images and logos.

Links inside the snapshot that leave `docs/` (for example to `../README.md`) were written for `docs/`, one folder
shallower, and don't resolve from here. They are left as they were.

## The header

Every archived Markdown, text and patch file starts with the same three lines:

```markdown
> [!CAUTION]
> **ARCHIVED** - snapshot of `docs/` from 2026-12-02; it may not match the current code. Current documentation is in `docs/`.

```

To restore a file's original text, drop those lines (`tail -n +4 <file>`). JSON files and images carry no header.
