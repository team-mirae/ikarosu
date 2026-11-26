# ikarosu

Custom driver for the **HHKB Professional HYBRID Type-S (JIS layout)**.

Internal Mirae Research project. Not for public release.

## Hardware

See [`hardware/`](hardware/README.md): STM32L072RBT6 main MCU + Kaga FEI EC2832 (nRF52832) BLE module.

## Goals

1. [Recovery image](docs/recovery-image.md): no features, reports an old version so the official tool reinstalls stock firmware. Default keymap: [docs/keymap.md](docs/keymap.md).

## Context

- [`hhkb-hardware`](https://github.com/team-mirae/hhkb-hardware) — hardware breakdown of the keyboard (`hhkb-professional-hybrid-type-s-jis`).
- [`openhhkb`](https://github.com/team-mirae/openhhkb) — open-source hardware remapper and reverse-engineering notes for the configuration protocol.
- [`aroum/dmk`](https://github.com/aroum/dmk): open firmware already running on the Hybrid's STM32L072. See [docs/prior-art-dmk.md](docs/prior-art-dmk.md).

## License

Copyright (c) 2026 Mirae Research. All Rights Reserved. See [LICENSE](LICENSE).
