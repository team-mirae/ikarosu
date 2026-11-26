# Goal 1: recovery image

A minimal firmware for the STM32L072 application slot. It adds no features. It enumerates as a normal HHKB-Hybrid
and answers the keymap tool well enough to connect. It reports an application version older than any release, so
the official HHKB Keymap Tool offers the stock firmware as an update and reinstalls it through the normal path.

Success means a keyboard running our image goes back to bit-exact stock firmware using only the official tool.

## What already exists (openhhkb, CC0)

- The config protocol (`AA AA` / `55 55` framing, commands `01 02 05 06 07 09 86 87 04`, `E0`–`E3`), host-tested
  against captures from the official tool and `happy-hacking-gnu`.
- The `.hfb` CRC-16 (poly `0x8408`, init `0xFFFF`, over `file[2:]`). The official tool is verified to accept a
  custom image when this CRC is correct.
- A USB HID descriptor set that matches the scanned device (3 interfaces, VID:PID `04fe:0022`).
- Version encoding: GetKeyboardInformation bytes 46..50, printed `%X%x.%x%x` (`0A 02 04 08` = A2.48). Reporting
  A2.48 already makes the tool offer A2.49.
- A Cortex-M0 build and a Unicorn emulator of the stock app. **Both target STM32F0, which is wrong**: the board
  is an STM32L072RBT6 (see `../hardware/README.md`). Port both to L0 (clocks, USB, flash/EEPROM, memory map).

## Design principle: never touch the stock bootloader

Flash: `0x08000000`–`0x0800FFFF` is the bootloader (inferred), and the app lives at `0x08010000`. The recovery image
replaces only the app. On `E0` (FirmupModeChange) it hands off to the stock bootloader exactly as the stock app
does. If the bootloader receives `E1`–`E3`, our image never writes flash at all, and the reinstall runs on stock
code. Our image also never writes the data EEPROM (keymap and settings are probably stored there).

## Open questions, in order

1. **Who receives `E1`–`E3`?** It could be the bootloader (no USB re-enumeration was seen, but only on a *virtual*
   device) or the app (self-flashing). This decides whether the image needs a flasher. Answer: static RE of the
   A2.49 app's command dispatch. Only an SWD dump settles it fully, because the bootloader is not in the `.hfb`.
2. **The `E0` handoff mechanism**: a RAM/EEPROM/RTC-backup flag plus a reset, or a direct jump. We must reproduce
   it exactly. Answer: run the stock app's `E0` path in the emulator (once ported to L0) and log every write
   before the reset.
3. **`.hfb` layout**: about 282 KB, far more than the 64 KB app. Where is the split between the STM32 app and the
   nRF52832 firmware (probably forwarded over `TX1/RX1`)? Is there a footer (`AHJX01` + version) the bootloader
   checks? Is a downgrade allowed? Needed so we can pack *our* image into an installable `.hfb`.
4. **Minimum reply set**: which commands the tool needs answered (and with what) to connect, show the version and
   offer the update. GetKeyboardInformation `RunningFirmwareState` (byte 62) is a candidate gate.
5. **nRF side**: does the stock app have to talk to MD1 for the tool to be satisfied, or can our image leave it
   alone?

## Hardware gate before any write to a real keyboard

1. Locate SWD (PA13/PA14), NRST and BOOT0 on the board. Bring out a debug header.
2. Read the option bytes (RDP level). If RDP0, dump all 128 KB of flash and the 6 KB EEPROM, then verify the
   dump's app region against the A2.49 `.hfb`.
3. Confirm recovery works: BOOT0 high gives the ROM DFU (`dfu-util -l`), and an SWD reflash of the dump works.
   Only after that is the tool path tried on hardware.

Vendor images and dumps stay out of git (`vendor/`, `dumps/`, ignored).
