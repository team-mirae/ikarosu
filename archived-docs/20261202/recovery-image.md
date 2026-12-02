> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Goal 1: recovery image

A minimal firmware for Bank 2 of the STM32L072. It adds no features. It types the default keymap
([keymap.md](keymap.md)), looks like a stock HHKB-Hybrid to the official HHKB Keymap Tool, and reports an
application version older than A2.49. The tool has no automatic updates: you download the official `.hfb` from
PFU and load it in the tool by hand, and the tool installs it through PFU's own Bank 1 updater. The older version
is there in case the tool refuses files that aren't newer than the installed version, as the Realforce tool does
(openhhkb `analysis/realforce-x1p-jp-tkl/connect-protocol.md`). Whether the HHKB tool has that check isn't
confirmed; openhhkb's capture (reported A2.48, loaded A2.49) shows the older-version case works.

Success means a keyboard running our image goes back to bit-exact stock A2.49 Bank 2 using only the official tool.

## Base: aroum/dmk

Built on [dmk](https://github.com/aroum/dmk) (MIT), which already runs in Bank 2 of the Hybrid's STM32L072 and is
hardware-verified on ANSI. See [prior-art-dmk.md](prior-art-dmk.md). From dmk we take, unchanged where possible:

| From dmk | Used for |
|---|---|
| `platforms/stm32l072` (startup, clocks, USB, Bank 2 linker for L072**RB**, FreeRTOS port) | the whole platform layer |
| `keyboards/hhkb/modules/ec` | EC matrix scanning with the **factory thresholds read from EEPROM** |
| `keyboards/hhkb/modules/hybrid` | nRF52832 SPI link and power (parity with stock Bluetooth, not a new feature) |
| `keyboards/hhkb/modules/dip_switch` | SW6 → Bank 1 recovery, kept as the fallback path |
| `tools/hhkb/patch_hybrid_hfb.py` | packing our Bank 2 image into the official `HHKB820_FW_JP_A249.hfb` (SHA-256 `4978c459…34e`, matches our local copy) |

## What ikarosu adds (the recovery module)

1. **Stock USB identity**: `04fe:0022`, PFU strings, and the three stock interfaces with byte-exact report
   descriptors (openhhkb scan). This replaces dmk's VIA/Vial identity.
2. **PFU vendor protocol on interface 2**, from openhhkb's host-tested core (`AA AA`/`55 55` framing):
   - `02` GetKeyboardInformation: the stock type number, and an application version **below A2.49** (start with
     A2.00).
   - `05` DIP info, `06` keyboard mode, `09` sleep setting, and `87` GetKeymap (returns a notice in PFU encoding,
     the same for every profile and layer: the version and ikarosu's name, not the keymap).
   - `86` SetKeymap, `04` ConfirmKeymap, `07` and `08` are refused (status 1): only firmware updates are accepted.
3. **`E0` handoff**: ack, then do what stock A2.49 does: write EEPROM `0x08080360` = 0, `0x08080370` = 0,
   `0x08081350` = 1, `NVIC_SystemReset()` (no erase). Bank 1 starts as the updater, and the tool continues with
   `E1`–`E3`.
4. **Fixed keymap** in dmk format, generated from `docs/keymap.md`: the JIS base layer with our bottom row and the
   stock Mac Fn layer. DIP switches are ignored except SW6.

Switched off: VIA/Vial, rapid trigger, user calibration, scan-rate and LED options, gamepad/mouse/macros. The only
EEPROM writes left are stock's three words on `E0` and dmk's SW6 recovery.

## How we carry dmk

dmk is a git submodule at `third_party/dmk`, pinned to a commit (team-mirae/dmk `dev` `226c3fc8` since
2026-12-01, [upstream-sync.md](upstream-sync.md); `4a83f9d` before). Our code lives in `recovery/` as an
out-of-tree dmk module (`-DDMK_MODULES`, `hooks.h`). If the USB identity or keymap needs core
changes, they go in `patches/` and are applied at build time. We switch to a private mirror only if `patches/`
gets unwieldy. dmk's MIT notices stay with any copied code.

## Risks specific to our board

- **dmk's JIS Hybrid build is untested on hardware.** Matrix mapping, EEPROM threshold layout and pins must be
  checked against the stock A2.49 JIS app before flashing (plan step 3).
- **dmk's docs describe a different MCU (L072CZ) and radio (Taiyo Yuden).** The linker already targets L072RB,
  and the radio is nRF52832 either way. Check that the SPI pins and handshake lines match.
- **The tool must survive re-enumeration after `E0`.** That's unverified until the first hardware run. Fallbacks:
  SW6, then ROM DFU restore from our own backup.

## Hardware gate (before the first flash)

1. Locate R6/R85 (ROM DFU) on our board, and the SWD pads.
2. Take a ROM DFU backup: 128 KB flash, 6 KB EEPROM, option bytes. Keep it in `dumps/` (ignored) and store a copy
   off the machine.
3. Check that the dump's Bank 2 equals the A2.49 `.hfb` payload, and check the EEPROM flag `0x08080360`.
