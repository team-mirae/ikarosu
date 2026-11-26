# ikarosu

Custom driver for the **HHKB Professional HYBRID Type-S (JIS layout)**.

Internal Mirae Research project. Not for public release.

> [!WARNING]
> **Do not use ikarosu in games with kernel-level anti-cheat.** The firmware is non-stock, can present
> another vendor's USB identity, and its behaviour differs from what the keyboard reports as itself. Anti-cheat
> drivers may flag that, and an account ban is not reversible. Switch back to stock firmware first.

## Hardware

See [`hardware/`](hardware/README.md): STM32L072RBT6 main MCU + Kaga FEI EC2832 (nRF52832) BLE module.

## Goals

1. [Recovery image](docs/recovery-image.md): no features, reports an old version so the official tool reinstalls stock firmware. Default keymap: [docs/keymap.md](docs/keymap.md).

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
cargo build --release --manifest-path cli/Cargo.toml          # ikarosu CLI: list / recover / flash / reset-keymap
```

CLI: [docs/cli.md](docs/cli.md).
