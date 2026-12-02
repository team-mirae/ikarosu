# Credits

This page covers the **main firmware** (1.0.0 on): the clean-room tree in [`firmware/`](firmware/README.md).
The **recovery image** is still built on dmk; its credits are in [CREDITS_RECOVERY.md](CREDITS_RECOVERY.md).

## Code in the firmware image

`firmware/` is our own code (MIT, Copyright (c) 2026 Mirae Research), written from our behaviour specs in
[`docs/spec/`](docs/spec/README.md), with our own register header and startup code (no vendor HAL or CMSIS). The
only third-party code in the image is two libraries, taken as git submodules under `firmware/third_party/`:

| Library | Version | License |
|---|---|---|
| [FreeRTOS](https://www.freertos.org/) kernel, ARM_CM0 port | V11.3.3 | MIT, Copyright (C) 2021 Amazon.com, Inc. or its affiliates |
| [TinyUSB](https://github.com/hathach/tinyusb), with its `stm32_fsdev` device driver | 0.21.0 | MIT, Copyright (c) 2018 hathach (tinyusb.org); driver: Copyright (c) 2019 Nathan Conrad, 2019 Ha Thach, 2022 Simon Küppers, 2022 HiFiPhile |

Binary releases carry no notices of their own; their release notes point to this page, which with each
submodule's `LICENSE` file is the record of these notices.

## Prior work we learned from

- **[dmk](https://github.com/aroum/dmk)** by **aroum** and its contributors (MIT). The main firmware contains no
  dmk code, but dmk is where we learned that this hardware could run open firmware at all: Bank 2 next to PFU's
  updater, the SW6 way back, ROM DFU, how the EC matrix and the Hybrid's radio behave. Our specs were checked
  against the dmk-based reference build (`ref-dmk-6cdd1ce`). Details: [CREDITS_RECOVERY.md](CREDITS_RECOVERY.md).
- **[l3tnun/hhkb_hybrid](https://github.com/l3tnun/hhkb_hybrid)** (MIT): the first open description of the Hybrid's
  Bluetooth module protocol.

## Our own earlier work

- [openhhkb](https://github.com/team-mirae/openhhkb) (CC0): the PFU vendor protocol, captures, the factory keymap
  and the virtual HHKB used for testing.
- [hhkb-hardware](https://github.com/team-mirae/hhkb-hardware): the teardown photos.
- The `cli/` PFU protocol code is adapted from openhhkb's CLI (CC0); its update framing follows the official
  tool's captured traffic and dmk's `tools/hhkb/hhkb_flasher.py` (MIT).

PFU's firmware is not included. The official `.hfb` is supplied locally (`vendor/`, never committed); the packer
copies its Bluetooth (nRF) section into each image, as PFU's updater requires.
