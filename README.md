<p align="center"><img src="docs/logo/ikarosu-icon.svg" width="96" alt="ikarosu"></p>

# ikarosu

Custom driver for the **HHKB Professional HYBRID Type-S (JIS layout)**.

Internal Mirae Research project. Not for public release.

> [!WARNING]
> **Do not use ikarosu in games with kernel-level anti-cheat.** The firmware is non-stock, can present
> another vendor's USB identity, and its behaviour differs from what the keyboard reports as itself. Anti-cheat
> drivers may flag that, and an account ban is not reversible. Switch back to stock firmware first.

## Hardware

See [`hardware/`](hardware/README.md): STM32L072RBT6 main MCU + Kaga FEI EC2832 (nRF52832) BLE module.

Tested on HHKB Professional HYBRID Type-S (JIS) hardware revisions **A7** (PD-KB820BS) and **A8**
(PD-KB820WS). Results may vary with other revisions or variations, even ones that are compatible on spec.

## Goals

1. **Recovery image — done (2026-11-27).** [docs/recovery-image.md](docs/recovery-image.md). Stock USB identity,
   reports A2.00 so stock A2.49 can be reinstalled with the official tool or `ikarosu flash`. Default keymap:
   [docs/keymap.md](docs/keymap.md). Factory actuation points ([docs/calibration.md](docs/calibration.md)) and
   stock-style 6-key rollover. Ways back proven on the test keyboard: E0 handoff, SW6, ROM DFU.
2. **Main build (feature firmware), in progress.** `IKAROSU_VARIANT=main ./scripts/build.sh`: everything above plus
   real NKRO and Vial (definitionless editing on vial.rocks, real HHKB JIS shape, saved keymaps). One feature per
   flash ([docs/hardware-log.md](docs/hardware-log.md)).

Experimental firmware goes to one keyboard only: [docs/test-keyboard.md](docs/test-keyboard.md).
CLI (install / return to stock): [docs/cli.md](docs/cli.md).

### Checking an install

PFU's official HHKB Keymap Tool still sees a keyboard running ikarosu, but keymaps are edited in Vial, so the
keyboard answers the tool's keymap read with a notice instead: the version on the number row (`A2.00`), then
`IKAROSU`, `PLEASE USE` and `VIAL.ROCKS`, every other key blank. Seeing it means ikarosu is installed and
answering on PFU's channel; the tool can still install PFU's official file to go back to stock.

<p align="center"><img src="docs/images/official-tool-ikarosu.png" width="600" alt="PFU's HHKB Keymap Tool showing the keymap of a keyboard running ikarosu: the number row reads A 2 . 0 0, the Q row IKAROSU, the A row PLEASE USE, the Z row VIAL.ROCKS, and every other key is blank"></p>

## Context

- [`hhkb-hardware`](https://github.com/team-mirae/hhkb-hardware) — hardware breakdown of the keyboard (`hhkb-professional-hybrid-type-s-jis`).
- [`openhhkb`](https://github.com/team-mirae/openhhkb) — open-source hardware remapper and reverse-engineering notes for the configuration protocol.
- [`aroum/dmk`](https://github.com/aroum/dmk): open firmware already running on the Hybrid's STM32L072. See [docs/prior-art-dmk.md](docs/prior-art-dmk.md).

## Credits

The firmware is built on [**dmk**](https://github.com/aroum/dmk) by aroum (MIT). dmk's HHKB work (Bank 2 on the
stock updater, SW6 recovery, the EC matrix driver, the Hybrid module and the `.hfb` patcher) made the recovery
image possible. Full credits and the libraries in the image: [CREDITS.md](CREDITS.md).

## License

Copyright (c) 2026 Mirae Research. All Rights Reserved. See [LICENSE](LICENSE). Third-party code keeps its own
license (see [CREDITS.md](CREDITS.md)).

## Build and test

```sh
docker build -t ikarosu-toolchain -f tools/Dockerfile tools   # once
git submodule update --init third_party/dmk && (cd third_party/dmk && git submodule update --init --depth 1 platforms/raspberrypi/pico-sdk && cd platforms/raspberrypi/pico-sdk && git submodule update --init --depth 1 lib/tinyusb)
cp /path/to/HHKB820_FW_JP_A249.hfb vendor/                    # official file, never committed
./scripts/build.sh                                            # build/ikarosu-recovery-bank2.bin + .hfb
python3 recovery/tests/run_tests.py
python3 recovery/keymap/gen_keymap.py                         # after editing the keymap
cargo build --release --manifest-path cli/Cargo.toml          # ikarosu CLI: list / flash / reset-keymap
```

CLI: [docs/cli.md](docs/cli.md).
