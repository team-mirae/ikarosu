# Credits

## dmk

ikarosu's firmware is built on **[dmk](https://github.com/aroum/dmk)** by **aroum** (MIT, Copyright (c) 2026 aroum),
with contributions from its other authors.

dmk already ran in Bank 2 of the HHKB Classic and Hybrid's STM32L072, next to PFU's stock updater. That work
answered most of our open questions before we touched hardware:

- Bank 1 (the PFU updater) receives updates, and a Hybrid `.hfb` must carry the genuine nRF section.
- The Bank 2 boot flag at EEPROM `0x08080360`, and the SW6 recovery path back to the stock updater.
- ROM DFU through R6/R85, and the backup procedure.
- The EC matrix driver, the Hybrid support module, and the JIS matrix layout, which matched stock A2.49 key for key.
- `tools/hhkb/patch_hybrid_hfb.py`, which packs our image into an installable `.hfb`.

What we use from dmk:

| Part | How |
|---|---|
| dmk core, FreeRTOS integration, STM32L072 platform | `third_party/dmk` (submodule), built from a copy with `patches/` applied |
| `keyboards/hhkb` modules `ec`, `hybrid`, `dip_switch`, `indicators_system` | unchanged |
| `keyboards/hhkb/config.h` | adapted as `recovery/keyboard/config.h` (MIT notice kept, `recovery/LICENSE.dmk`) |
| `tools/hhkb/patch_hybrid_hfb.py` | run unchanged by `scripts/build.sh` |

The Hybrid protocol code in dmk's `hybrid` module is MIT, Copyright (c) 2026 l3tnun, from
[l3tnun/hhkb_hybrid](https://github.com/l3tnun/hhkb_hybrid) (see dmk's `modules/hybrid/LICENSE.protocol`).

Our results for the JIS Hybrid were reported back upstream in
[aroum/dmk#21](https://github.com/aroum/dmk/issues/21).

## Libraries in the firmware image (through dmk)

| Library | License |
|---|---|
| [FreeRTOS](https://www.freertos.org/) kernel | MIT, Copyright (C) 2021 Amazon.com, Inc. or its affiliates |
| [TinyUSB](https://github.com/hathach/tinyusb) | MIT, Copyright (c) 2018 hathach (tinyusb.org) |
| STM32L0xx HAL/LL drivers | BSD-3-Clause, Copyright 2017 STMicroelectronics |
| CMSIS device headers for STM32L0 | Apache-2.0, STMicroelectronics / Arm |

The clean-room tree `firmware/` takes FreeRTOS-Kernel (V11.3.3) and TinyUSB (0.21.0) as git submodules under
`firmware/third_party/`, both MIT, with the copyrights above.

BSD-3-Clause requires binary redistributions to reproduce the copyright notice. Keep these notices with any
image that leaves this repository.

## Our own earlier work

- [openhhkb](https://github.com/team-mirae/openhhkb) (CC0): the PFU vendor protocol, captures, the factory keymap
  and the virtual HHKB used for testing.
- [hhkb-hardware](https://github.com/team-mirae/hhkb-hardware): the teardown photos.
- The `cli/` PFU protocol code is adapted from openhhkb's CLI (CC0); its update framing follows the official
  tool's captured traffic and dmk's `tools/hhkb/hhkb_flasher.py` (MIT).

Per-file details for `recovery/`: [recovery/THIRD_PARTY.md](recovery/THIRD_PARTY.md).

PFU's firmware is not included. The official `.hfb` is supplied locally (`vendor/`, never committed).
