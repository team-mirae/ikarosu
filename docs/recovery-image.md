# Recovery image

A minimal firmware for Bank 2 of the keyboard's STM32L072. It types a fixed keymap, presents itself to the
official HHKB Keymap Tool as a stock HHKB-Hybrid with an older application version (`A2.00`), and does what stock
A2.49 does on `E0`. Its job is to be a safe stop on the way back to PFU's firmware or to another image. How to
use it: [RECOVERY.md](../RECOVERY.md).

## Policy (decided 2026-12-02)

- **The official build is the clean-room firmware** in [`firmware/`](../firmware/README.md), from 1.0.0 on
  (`firmware/VERSION`, tags `v<version>`). It drops the dmk-based ancestry: the old dmk-based feature build
  (`IKAROSU_VARIANT=main ./scripts/build.sh`) is no longer an official build.
- **The recovery image stays dmk-based** (`scripts/build.sh`, `third_party/dmk`, `patches/`, `recovery/`). It
  changes base only for a hardware cause, for example a new revision of the HHKB model under the same SKU that
  would push the recovery image over the RAM (20 KiB) or Bank 2 (64 KiB) limit.
- **Host-side support for dmk-based builds continues** (remap app, `ikarosu` CLI, `tools/`) unless it causes a
  critical security issue ([upstream-sync.md](upstream-sync.md)).

`firmware/build.sh` also has a recovery variant (`IKAROSU_VARIANT=recovery firmware/build.sh`). It is not the
official recovery image.

## What it does

| Area | Behaviour | Code |
|---|---|---|
| USB identity | `04fe:0022`, "PFU Limited" / "HHKB-Hybrid", the three stock interfaces with descriptors byte-identical to stock A2.49 (keyboard, Multi-Media, vendor channel) | `recovery/keyboard/modules/pfu/pfu_usb.c`, checked against `recovery/tests/reference/pd-kb820ws-a249-descriptors.json` |
| Identity reply (`0x02`) | the bound unit's type number, revision and serial; application `A2.00`, boot `B2.26`, running state application | `pfu_usb.c` (`s_identity`), `pfu_proto.c` |
| Other reads | `0x05` DIP switch states, `0x06` mode `0x01` (Mac), `0x09` sleep setting `0x3C`, `0x01` acknowledged | `pfu_proto.c` |
| GetKeymap (`0x87`) | the same notice for every profile and layer, not the keymap: `a2.00` on the number row, then `ikarosu`, `.teammirae`, `.com` | `pfu_banner()` in `pfu_proto.c` |
| Refused (status 1) | `0x04`, `0x07`, `0x08`, `0x86` (no settings over this channel), `0xD0`, `0xE1`–`0xE7`; an unknown command gets `55 55 99 01` as on stock | `pfu_proto.c` |
| `E0` | only the bare request. Refused with status 2 until the A S D F chord confirms it ([presence.md](presence.md)); then acknowledged, and 50 ms later: EEPROM `0x08080360` = 0, `0x08080370` = 0, `0x08081350` = 1, reset. Bank 1 starts as PFU's updater and takes `E1`–`E3`. Bank 2 is not erased | `pfu_proto.c`, `enter_stock_updater()` in `pfu_usb.c` |
| Keymap | fixed, two layers: the factory JIS standard layer with ikarosu's bottom row (Fn, 半角/全角, Opt, Cmd, 英数, Space, かな, Cmd, Opt, Fn, ←, ↓, →) and stock's Mac-mode Fn layer (Fn+Esc Power, Fn+A/S/D/F volume down, volume up, mute, eject). Fn+Q does nothing | `recovery/keymap/gen_keymap.py` → `recovery/keyboard/keymap_generated.h` |
| Reports | 6-key reports through stock's descriptor; keys keep press order and a 7th key evicts the oldest, as stock | `patches/0003` |
| Actuation | stock's rule from the factory tables: threshold = rest level (first 16 scans) + factory value at `0x08081100`, used when `0x08081310` = `0xAAAA`; otherwise dmk's default | `ikarosu_calib.c`, `patches/0002` |
| SW6 | ON at power-up: dmk's SW6 path erases Bank 2's vector page and resets into PFU's updater. SW1–SW5 have no effect (SW1 "paranoid mode" is compiled out) | dmk `dip_switch` module, `HHKB_SW6_REBOOT_TO_BANK1` in `recovery/keyboard/config.h`, `patches/0016` |
| Power | no automatic sleep; power saving stays on over USB, and a keypress sends remote wakeup when the host armed it | `patches/0007`, `pfu_usb.c` |
| LEDs | the presence chord's states | `patches/0009`, `ikarosu_presence.c` |

Not in the recovery image: VIA/Vial, NKRO, bada-tide, ANSI mode, Bluetooth keys, the diagnostic command, macros,
combos, mouse and gamepad keys. Those sources are in `recovery/keyboard/modules/pfu/` because the old dmk-based
main build uses them; the recovery defines leave them out.

The only EEPROM writes are stock's three words on `E0` and dmk's SW6 path.

## Build

```sh
git submodule update --init third_party/dmk
./scripts/build.sh                                    # bound to local/test-keyboard.json
IKAROSU_UNIT=local/<unit>.json ./scripts/build.sh     # bound to another unit; the serial goes in the file names
cli/target/release/ikarosu build --target <serial> --variant recovery [--version <commit>]
```

`scripts/build.sh` copies `third_party/dmk` (submodule from `team-mirae/dmk`, pinned to `226c3fc8`) to
`build/dmk`, applies `patches/*.patch`, puts `recovery/keyboard/` beside dmk's unchanged HHKB modules (`ec`,
`hybrid`, `dip_switch`, `indicators_system`) and builds in the `ikarosu-toolchain` Docker image
(`tools/Dockerfile`) with `HHKB_HYBRID,HHKB_JIS,IKAROSU_NO_SLEEP,IKAROSU_TRIM,IKAROSU_PRESENCE`, `MinSizeRel`
and LTO. It then:

- checks the RAM-resident scanner with `scripts/check_ramfunc.py`;
- prints the `Bank 2:` budget line and fails above 65,536 bytes (warns under 2,048 bytes free);
- if `vendor/HHKB820_FW_JP_A249.hfb` is present, packs the image with the official nRF section using dmk's
  `tools/hhkb/patch_hybrid_hfb.py --layout jis`.

Outputs: `build/ikarosu-recovery-bank2.bin` / `.elf` and `build/ikarosu-recovery-jis.hfb` (with `IKAROSU_UNIT`:
`build/ikarosu-recovery-<serial>-…`). The unit file (from `tools/kbid.py`) gives the type number, revision and
serial that the image reports, so the CLI can refuse it for another keyboard. `IKAROSU_HID_VID`/`IKAROSU_HID_PID`
and the other `IKAROSU_HID_*` variables build a non-stock USB identity, which the official tool can't see
(background: [archived usb-identity.md](../archived-docs/20261202/usb-identity.md)).

`patches/` and what each does: [upstream-sync.md](upstream-sync.md). Size history: [optimization.md](optimization.md).

## Tests

```sh
./scripts/build.sh && python3 recovery/tests/run_tests.py
```

Host tests of the PFU protocol (replayed openhhkb captures, the update sequence, the fixed keymap and its dmk
form), the descriptors, the presence chord, tide and crypto (used by the old main build) and the remap app's
layout. The `.hfb` check needs the default build (`build/ikarosu-recovery-jis.hfb`) and the vendor file, the unit
check `local/test-keyboard.json`; each is skipped otherwise.

## Hardware status

Recovery builds installed so far: the first on 2026-11-27 (back to stock A2.49 from it through the official tool,
and SW6, both verified), and `667d968` on 2026-11-28, which [RECOVERY.md](../RECOVERY.md) recommends. The
recovery image from the current tree (dmk pin `226c3fc8`) has not been installed on a keyboard yet; the same pin
and patches have, as the dmk-based main build of 2026-12-01. Details: [hardware-log.md](hardware-log.md).

## History

The original design notes (goal, open risks, the hardware gate before the first flash) are in
[archived-docs/20261202/recovery-image.md](../archived-docs/20261202/recovery-image.md).
