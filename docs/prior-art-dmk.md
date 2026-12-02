# Prior art: aroum/dmk

[dmk](https://github.com/aroum/dmk) (MIT; its Hybrid protocol code MIT © l3tnun) is FreeRTOS keyboard firmware
that runs on the stock STM32L072 of the HHKB Classic and Hybrid, in Bank 2, next to PFU's updater in Bank 1. It
showed that custom firmware on this keyboard was possible, and it is still the base of ikarosu's recovery image
([recovery-image.md](recovery-image.md)). The official firmware from 1.0.0 on (`firmware/`) is clean-room code,
written from behaviour specs ([archived-docs/20261202/spec/](../archived-docs/20261202/spec/README.md)), not from
dmk's source. Credits: [CREDITS_RECOVERY.md](../CREDITS_RECOVERY.md).

## What dmk established that ikarosu relies on

Both firmwares and the CLI depend on these. All but the nRF rejection (dmk's finding, not tried here) have been
confirmed on the test keyboard, a JIS Hybrid (PD-KB820WS rev A8; [hardware-log.md](hardware-log.md)).

| Fact | Where ikarosu uses it |
|---|---|
| PFU's updater in Bank 1 (`0x08000000`–`0x0800FFFF`) receives `E1`–`E3`; the application only hands over on `E0` | `E0` handlers (`recovery/keyboard/modules/pfu/`, `firmware/usb/`), `cli/src/device.rs` |
| A Hybrid `.hfb` must carry PFU's genuine nRF section: if the radio rejects its part, Bank 1 won't mark Bank 2 bootable | the recovery image is packed over the official A2.49 file with dmk's `tools/hhkb/patch_hybrid_hfb.py`; `firmware/tools/pack_hfb.py` does the same for the main firmware. The official file stays in `vendor/`, never in git |
| EEPROM `0x08080360` is the Hybrid's Bank 2 boot flag | SW6 and `E0` in both firmwares |
| SW6 recovery: with DIP SW6 ON at power-up the application erases Bank 2's vector page and resets, so Bank 1 stays in the updater | dmk's `dip_switch` module in the recovery image; `firmware/platform/sw6.c` |
| Factory EC calibration tables in EEPROM from `0x08081000`; they are per unit and must never be copied between boards | read-only, `recovery/keyboard/modules/pfu/ikarosu_calib.c` and `firmware/scan/` |
| ROM DFU by pulling BOOT0 high through R6/R85 at power-up (`0483:df11`) | [rom-dfu-backup.md](rom-dfu-backup.md), `scripts/backup.sh` |
| The EC matrix scanner and the JIS matrix layout | recovery image (dmk's `ec` module, `recovery/keyboard/config.h`); the clean-room scanner was specified from the reference build |

## Where our board differs from dmk's docs

- **MCU:** dmk's docs say STM32L072CZY6 (192 KB flash). Ours is marked STM32L072RBT6 (LQFP64, 128 KB), so there is
  no Bank 3. `scripts/backup.sh` reads 128 KB; dmk's and our linker scripts give Bank 2 64 KiB.
- **Radio module:** dmk's docs say Taiyo Yuden; ours is a Kaga FEI EC2832. Both are nRF52832.
- **USB identity:** dmk's own builds enumerate as `cafe:4014`, which the official HHKB Keymap Tool can't see.
  ikarosu's builds keep PFU's `04fe:0022` and vendor channel, so the official tool and `ikarosu flash` can install
  over them; `ikarosu list` and `flash` also find a dmk Hybrid image at `cafe:4014` that keeps the PFU channel
  (team-mirae/dmk's `HHKB_PFU_CHANNEL`).

The board markings come from photos of the test keyboard
([archived dmk-jis-report.md](../archived-docs/20261202/dmk-jis-report.md)), not from code.

## History

The first reading of dmk (2026-11-26) and the questions it settled are in
[archived-docs/20261202/prior-art-dmk.md](../archived-docs/20261202/prior-art-dmk.md); the report we prepared for
dmk's JIS support is [archived-docs/20261202/dmk-jis-report.md](../archived-docs/20261202/dmk-jis-report.md).
