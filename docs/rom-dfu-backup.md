# Dumping the EEPROM and flash (ROM DFU, case open)

A full, read-only backup of the keyboard's STM32L072: the 6 KB data EEPROM (factory calibration, keymaps, boot
flags), all 128 KB of flash (PFU's updater in Bank 1 and the application in Bank 2) and the option bytes. It uses the
STM32's own ROM bootloader, which doesn't depend on any firmware on the keyboard. It works even when the
application and the updater are both broken.

Done on a PD-KB820WS rev A8 (two backups, [hardware-log.md](hardware-log.md)). Other revisions may have a
different board.

> [!CAUTION]
> This is for **reading only**. `scripts/backup.sh` only uploads from the chip (`dfu-util -U`). Never download to
> it (`-D`) and never touch the option bytes. Lowering read protection mass-erases the chip, including PFU's
> updater in Bank 1, which can't be replaced. To install firmware, use the normal ways in
> [CAUTION.md](../CAUTION.md), not this one.

> [!WARNING]
> **What we used, and why you shouldn't.** For the verified backups we bridged the pads with copper threads
> from the power line of a cut and stripped USB cable, held by hand. That is very dangerous: loose bare strands
> next to a powered board can short neighbouring parts, and a cut cable's other conductors can carry USB power.
> It was also unreliable: the first try failed on contact. Use proper equipment (an insulated jumper with probe
> tips, or insulated tweezers), and keep everything else on the board clear.

## You need

- `dfu-util` (`brew install dfu-util`).
- Something to bridge two small pads safely: an insulated jumper wire with fine probe tips, or insulated
  fine-tip tweezers. It must not touch anything but the two pads.
- A screwdriver to open the case, and another keyboard.
- The power checks in [CAUTION.md](../CAUTION.md). A laptop on battery is fine for this, since nothing is written.

The dump contains the keyboard's serial number and its keymaps. `dumps/` is gitignored: never commit or publish a
dump.

## Steps

1. **Unplug USB and take the batteries out.** Open the case so the controller board's component side is
   reachable (the controller board carries the USB-C port).
2. **Find R6 and R85.** R6 is a small resistor marked `103` just above-left of the MCU's pin 64 corner. R85 is an
   **empty footprint** (two tinned pads, no part) to the lower left of the MCU, just below the `R85` and `VZ14`
   labels.

   ![Controller board: R6 near the MCU, R85 to its lower left, the bridge between their right pads](images/rom-dfu/1-overview.jpg)

3. **The right pad of each.** R6's right pad connects to the MCU's BOOT0 pin. R85's right pad is the one to
   bridge it to.

   ![R6 close-up: the right pad of the resistor marked 103](images/rom-dfu/2-r6-right-pad.jpg)

   ![R85 close-up: the right pad of the empty footprint](images/rom-dfu/3-r85-right-pad.jpg)

4. **Bridge the two right pads and plug in USB while holding the bridge.** Press the probe tips (or tweezer
   tips) firmly on both pads. The MCU reads BOOT0 only at power-up, so once the cable is in (about a second) you can let
   go. The first try often fails on contact: if the keyboard boots normally, unplug and try again with firmer
   contact. No meter or soldering is needed.
5. **Check it's in ROM DFU:** `dfu-util -l` lists `0483:df11` ("STM32 BOOTLOADER"). The keyboard types nothing in
   this mode. If it doesn't show up, go back to step 4.
6. **Dump:** run `scripts/backup.sh <label>` (any label, e.g. `my-hhkb-original`). It writes
   `dumps/<date>-<label>/`:

   | File | What |
   |---|---|
   | `flash-128k.bin` | `0x08000000`, 128 KB: Bank 1 (PFU's updater) and Bank 2 (the application) |
   | `eeprom-6k.bin` | `0x08080000`, 6 KB data EEPROM |
   | `option-bytes.bin` | `0x1FF80000`, 32 B (read protection, boot options) |
   | `SHA256SUMS` | hashes of the three |

   It then prints a few checks:
   - Bank 2 compared with PFU's A2.49, if `vendor/HHKB820_FW_JP_A249.hfb` is present.
   - The factory-table marker: `aaaa` means valid.
   - The Bank 2 boot flag.
   - The read-protection level: `0xaa` is level 0, no protection. The tested unit is level 0.

   The folder is made read-only afterwards. The script reads only the chip's 128 KB of flash.
7. **Unplug, reassemble, plug in normally.** Without the bridge the keyboard boots its firmware as before. Nothing
   on it has changed.

## What's in the EEPROM

Offsets in `eeprom-6k.bin` (add `0x08080000` for the chip address), as far as they're known. PFU's areas are as
found with stock A2.49; ikarosu's are the ones its firmware uses (`firmware/keys/keymap_store.h`,
`firmware/scan/settings_record.h`, `firmware/usb/pfu_channel.c`). The recovery image writes none of ikarosu's
areas.

| Offset | Contents |
|---|---|
| `0x0000 + m·0x100` | PFU: stored keymap of profile `m`: standard layer, Fn layer at `+0x80`, one byte per PFU position |
| `0x0360` | PFU: Bank 2 boot flag (`0x01` = Bank 1 starts Bank 2); cleared by `E0` and SW6 |
| `0x0370` | PFU: companion word, cleared by `E0` |
| `0x0600`, `0x0AF0` | ikarosu: Vial keymap slots 0 and 1 (stock leaves this area zero) |
| `0x1000`, `0x1100`, `0x1200` | PFU factory calibration: rest level (T0), actuation distance above rest (T1), unknown (T2) |
| `0x1310` | PFU factory-table marker (`0xAAAA` = valid) |
| `0x1330`, `0x1338` | PFU: updater and application version (e.g. B2.26, A2.49) |
| `0x1350` | PFU: update request (`1` = Bank 1 starts in updater mode); set by `E0` |
| `0x1500` | ikarosu: settings record |
| `0x1700` | ikarosu: bada-tide pairing slots ([tide.md](tide.md)) |

The full map, with sizes and who writes what: [archived spec eeprom.md](../archived-docs/20261202/spec/eeprom.md).
The calibration tables: [archived calibration.md](../archived-docs/20261202/calibration.md).
