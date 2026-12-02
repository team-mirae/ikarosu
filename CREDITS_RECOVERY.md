# Credits: recovery image

The **recovery image** (`IKAROSU_VARIANT=recovery`, `scripts/build.sh`, [docs/recovery-image.md](docs/recovery-image.md))
and the main builds before 1.0.0 are built on **[dmk](https://github.com/aroum/dmk)** by **aroum** (MIT, Copyright
(c) 2026 aroum), with contributions from its other authors. The main firmware from 1.0.0 on is our own code:
[CREDITS.md](CREDITS.md).

## dmk

dmk already ran in Bank 2 of the HHKB Classic and Hybrid's STM32L072, next to PFU's stock updater. That work
answered most of our open questions before we touched hardware:

- Bank 1 (the PFU updater) receives updates, and a Hybrid `.hfb` must carry the genuine nRF section.
- The Bank 2 boot flag at EEPROM `0x08080360`, and the SW6 recovery path back to the stock updater.
- ROM DFU through R6/R85, and the backup procedure.
- The EC matrix driver, the Hybrid support module, and the JIS matrix layout, which matched stock A2.49 key for key.
- `tools/hhkb/patch_hybrid_hfb.py`, which packs the image into an installable `.hfb`.

What the recovery image uses from dmk:

| Part | How |
|---|---|
| dmk core, FreeRTOS integration, STM32L072 platform | `third_party/dmk` (submodule, pinned to `team-mirae/dmk`), built from a copy with `patches/` applied |
| `keyboards/hhkb` modules `ec`, `hybrid`, `dip_switch`, `indicators_system` | unchanged |
| `keyboards/hhkb/config.h` | adapted as `recovery/keyboard/config.h` (MIT notice kept, `recovery/LICENSE.dmk`) |
| `tools/hhkb/patch_hybrid_hfb.py` | run unchanged by `scripts/build.sh` |

The Hybrid protocol code in dmk's `hybrid` module is MIT, Copyright (c) 2026 l3tnun, from
[l3tnun/hhkb_hybrid](https://github.com/l3tnun/hhkb_hybrid) (see dmk's `modules/hybrid/LICENSE.protocol`).

Upstream fixes we ported or left out: [docs/upstream-sync.md](docs/upstream-sync.md). Our JIS Hybrid results were
reported upstream in [aroum/dmk#21](https://github.com/aroum/dmk/issues/21).

## Libraries in the recovery image (through dmk)

| Library | License |
|---|---|
| [FreeRTOS](https://www.freertos.org/) kernel | MIT, Copyright (C) 2021 Amazon.com, Inc. or its affiliates |
| [TinyUSB](https://github.com/hathach/tinyusb) | MIT, Copyright (c) 2018 hathach (tinyusb.org) |
| STM32L0xx HAL/LL drivers | BSD-3-Clause, Copyright 2017 STMicroelectronics |
| CMSIS device headers for STM32L0 | Apache-2.0, STMicroelectronics / Arm |

BSD-3-Clause requires binary redistributions to reproduce the copyright notice: keep these notices with any
recovery image that leaves this repository.

Per-file details for `recovery/`: [recovery/THIRD_PARTY.md](recovery/THIRD_PARTY.md).
