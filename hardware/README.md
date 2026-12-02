# Hardware: HHKB Professional HYBRID Type-S (JIS), PD-KB820WS

The photos in `images/` are 2400 px copies of [`hhkb-hardware/hhkb-professional-hybrid-type-s-jis/images`](https://github.com/team-mirae/hhkb-hardware/tree/main/hhkb-professional-hybrid-type-s-jis/images).
The full-resolution (6000x4000) originals stay in that repo. Use them for reading markings.

## Controller board (Topre `39-AHJX-0121`)

| Ref | Part | Read from | Notes |
| --- | --- | --- | --- |
| U (main MCU) | **ST STM32L072RBT6** | `closeup-28` | Cortex-M0+, LQFP64, 128 KB flash, 20 KB RAM, 6 KB data EEPROM, crystalless USB FS, ROM USB-DFU/UART bootloader |
| MD1 | **Kaga FEI EC2832** (FCC ID 2AGNFEC2832) | `closeup-28` | Nordic **nRF52832** BLE module |
| CN6 + pads | `GND` / `TX1` / `RX1` | `closeup-28` | 3-pin UART header footprint, most likely between the MCU and MD1 |
| CN3 | FPC connector | `closeup-17` | Cable to the key (capacitive sensing) board |
| CN5 | 2-pin connector | `closeup-17` | Battery/power lead (red/black wires) |
| CN1 | USB-C receptacle | `closeup-28` | |
| SW2 | 6-way DIP switch (KSD625) | `closeup-16` | Layout and mode DIP switches |
| SW1 | Tactile switch | `closeup-12` | Power button |

## Corrections to [`openhhkb`](https://github.com/team-mirae/openhhkb)

- The main MCU is **STM32L0 (L072)**, not STM32F0. openhhkb inferred F0 from the 32-IRQ vector table and the
  RCC address `0x40021000`. STM32L0 has the same properties, so that evidence never told the two apart.
  The linker script, clock tree (MSI/HSI16 + HSI48 for USB), flash programming (half-page writes, PECR
  unlock) and the emulator peripheral models all need to target L0.
- The radio is a Kaga FEI EC2832, not a Taiyo Yuden EYSHCN. It is still an nRF52832, so the two-MCU picture holds.

## Not yet found

- SWD (PA13 = SWDIO, PA14 = SWCLK) test points or pads.
- Parts on the key board (two ICs, visible in `snapshot-1`).

BOOT0 is found: bridging R6's right pad and the empty R85 footprint's right pad while plugging in starts the STM32's
ROM USB-DFU bootloader (verified on a PD-KB820WS A8). See [docs/rom-dfu-backup.md](../docs/rom-dfu-backup.md).
