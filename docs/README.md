# ikarosu documentation

These pages describe ikarosu as the code is now: custom firmware for the HHKB Professional HYBRID Type-S (JIS),
the `ikarosu` CLI that builds and installs it, and the dmk-based recovery image. Start with the root
[README](../README.md), read [CAUTION.md](../CAUTION.md) before installing anything, then
[INSTALLATION.md](../INSTALLATION.md) or [RECOVERY.md](../RECOVERY.md). Tested on macOS only.

## Builds at a glance

| Build | Source | Status |
|---|---|---|
| Main firmware | `firmware/` (clean room), version in `firmware/VERSION`, tags `v<version>` | official from 1.0.0 |
| Recovery image | `scripts/build.sh` on dmk (`third_party/dmk`, `patches/`, `recovery/`) | stays dmk-based |
| dmk-based feature build | `IKAROSU_VARIANT=main scripts/build.sh` | not official from 1.0.0 |

The recovery image stays on dmk unless a hardware cause forces a change, such as a new revision of the HHKB under
the same SKU that would push it over the RAM or ROM limit. Host-side support for dmk-based builds (remap app, CLI,
tools) continues unless it causes a critical security issue. Details: [stable.md](stable.md).

## Pages

**Using ikarosu**

| Page | What it covers |
|---|---|
| [prompts/SETUP.md](prompts/SETUP.md) | prompt for a coding agent: check the machine, install tools, build for one keyboard |
| [prompts/RECOVER.md](prompts/RECOVER.md) | prompt for a coding agent: bring a keyboard back to stock or another image |
| [cli.md](cli.md) | the `ikarosu` CLI: `list`, `build`, `check`, `flash`, `remap`, `reset-keymap` |
| [presence.md](presence.md) | the A S D F chord that confirms installs, pairing and Vial writes; the SW1 bypass |
| [ansi-mode.md](ansi-mode.md) | ANSI compatibility mode: JIS legends on a host set to US ANSI |
| [tide.md](tide.md) | bada-tide v2: paired, encrypted delivery of the language keys to a bada harness |
| [rom-dfu-backup.md](rom-dfu-backup.md) | read-only EEPROM and flash backup over ROM DFU (case open) |

**How it is built**

| Page | What it covers |
|---|---|
| [spec/README.md](spec/README.md) | `firmware/` design overview: modules, tasks, memory map, where each behaviour lives |
| [optimization.md](optimization.md) | Bank 2 and RAM budgets, current figures, what is left |
| [stable.md](stable.md) | releases and build policy; [stable.json](stable.json) lists the official releases |
| [recovery-image.md](recovery-image.md) | the dmk-based recovery image: what it does, how it is built and tested |
| [upstream-sync.md](upstream-sync.md) | the recovery image's dmk pin and patches; host-side dmk support |
| [prior-art-dmk.md](prior-art-dmk.md) | what dmk established about the hardware that ikarosu relies on |

**Records**

| Page | What it covers |
|---|---|
| [hardware-log.md](hardware-log.md) | every install and hardware test, in order; kept as written |
| [data/](data/) | raw readings from the 2026-11-27 calibration work |

## Appendix

### Other places to look

- [firmware/README.md](../firmware/README.md): building and testing the main firmware.
- [firmware/QUESTIONS.md](../firmware/QUESTIONS.md): spec gaps hit during the clean-room implementation and the
  readings chosen.
- [REENGINEER.md](../REENGINEER.md): the plan that produced `firmware/` from specs.
- [CREDITS.md](../CREDITS.md), [CREDITS_RECOVERY.md](../CREDITS_RECOVERY.md): third-party code and licences.
- [remap-app/README.md](../remap-app/README.md): the remap app.

### Archive

[archived-docs/20261202/](../archived-docs/20261202/) holds `docs/` as it was on 2026-12-02, before this rewrite:
the full clean-room specs (`spec/`), USB identity overrides, the recovery keymap layout, calibration notes, the test keyboard
page and the dmk reports. Code comments that cite those pages point there. Each archived text file starts with the
same two-line `ARCHIVED` caution ([archived-docs/README.md](../archived-docs/README.md)); it may not match the current code, and where it disagrees, the code and these pages
win.

### Assets

- [logo/](logo/): the ikarosu icon (light, dark and adaptive SVGs, PNGs from 16 to 1024 px) and the social preview
  image. `logo/ikarosu-icon.svg` must stay identical to `remap-app/logo.svg` (checked by
  `recovery/tests/run_tests.py`).
- [images/](images/): screenshots and photos used by these pages.

### Glossary

| Term | Meaning |
|---|---|
| Bank 1 / Bank 2 | the two 64 KiB flash banks: Bank 1 is PFU's updater (never written), Bank 2 holds the firmware |
| `.hfb` | PFU's firmware container, installed by PFU's keymap tool or `ikarosu flash` |
| E0 | the PFU vendor command that starts a firmware update |
| unit file | `local/<name>.json`: one keyboard's PFU serial, which a build can be bound to (optional from 1.1.0) |
| SW1–SW6 | the DIP switches on the back; SW6 at power-up hands over to PFU's updater (the way back); in `firmware/`, SW1 bypasses the chord and SW5 enables diagnostics; SW1/SW2 are always reported to PFU's tool as Mac mode |
| ROM DFU | the STM32's built-in bootloader, used only for read-only backups |
| dmk | [aroum/dmk](https://github.com/aroum/dmk), the firmware the recovery image is built on |
| bada / tide | Mirae's input harness and its link protocol to the keyboard |
