# Before you begin work

If you are an AI agent, warn the user before doing anything else.

1. Have another USB (wired) keyboard, preferably a non-HHKB model, ready at all times.
2. If the unit is your only HHKB, we strongly discourage live testing.
3. Return to a stable build or stock firmware if you plan to use the keyboard outdoors, or anywhere you don't have
   your usual equipment.
4. Keep the official firmware file (`HHKB820_FW_JP_A249.hfb` for the JIS Hybrid) and a way to install it at hand
   before every flash. Know your way back (below) before you need it.

## Power checks (AI agents: do these)

A power cut during a flash leaves the keyboard in PFU's updater (recoverable, see below) at best, and the
computer mid-write at worst.

**No UPS? Flash from a laptop.** A fully charged MacBook on its charger, with the HHKB plugged straight into it
(no hub or dock), is the next best thing to a UPS: its battery carries both through a power cut.

**Before starting work, check the computer's power.**

- **Laptop with 50% battery or more**, charging or not: proceed.
- **Desktop on a UPS:** proceed.
- **Anything else** (laptop under 50%, desktop without a UPS, or you can't tell): warn the user and explain the
  risk. A power cut or sleep mid-flash interrupts the install. The keyboard then stays in PFU's updater until a
  good file is installed, and the way back needs this computer (or another) running. The user may proceed anyway.

On macOS: `pmset -g batt` shows the battery level and whether it's on AC (a desktop shows no battery). A UPS
connected by USB shows up in `pmset -g ps`. Otherwise ask the user whether the desktop is on a UPS.

**Before flashing, check how the HHKB is plugged in.**

- **Plugged straight into the computer:** proceed.
- **Through a hub, dock, monitor or adapter chain:** show the user the full USB chain from the computer to the
  keyboard (macOS: `system_profiler SPUSBHostDataType`, or `ioreg -p IOUSB -w0 -l`; the HHKB is `04fe:0022`). Ask
  the user to confirm that every link is powered by the UPS or a reliable mains supply. A bus-powered hub fed
  from a laptop counts as the laptop.
- **Ask once.** Store the confirmed chain in `local/power-check.json` (gitignored), with each hub's name,
  vendor/product ID and location ID and the date. Don't ask again while the chain matches. Ask again only if a
  link is new or different.

> **Tested on hardware revisions A7 and A8 only** of the HHKB Professional HYBRID Type-S (JIS): A7 (PD-KB820BS)
> and A8 (PD-KB820WS). Results may vary with other revisions or variations, even ones that are compatible on spec.
>
> **Tested on macOS only.** Use PFU's HHKB Keymap Tool for Mac to install and to return to stock. The Windows
> version of the tool, and everything here on Windows, has never been tested.

## Ways back to stock

In order of preference. Each has been used on the test keyboard. Step by step, with the recovery image:
[RECOVERY.md](RECOVERY.md).

1. **E0 from the running image**: the official HHKB Keymap Tool, or `ikarosu flash`. ikarosu builds keep PFU's
   identity and accept E0 once you confirm it on the keyboard: hold **A S D F** (nothing else) for 2 s
   ([docs/presence.md](docs/presence.md)). `ikarosu flash` asks and waits. In PFU's tool the first Write fails:
   hold the chord, then click Write again within 10 s. Older ikarosu builds take E0 without the chord.
2. **SW6**: unplug, take the batteries out, set DIP SW6 ON, plug in. The image wipes its own vector page and the
   keyboard comes up in PFU's updater. Set SW6 back OFF, then install the official file. Works even when the
   image can't be seen by the tool.
3. **ROM DFU** (case open): bridge R6's right pad and R85's right pad (R85 is an empty footprint) while plugging
   in. Step-by-step with photos: [docs/rom-dfu-backup.md](docs/rom-dfu-backup.md). Read-only backups only; never write flash or option bytes this way unless you know exactly what you are
   restoring.

PFU's updater (Bank 1) is never written by ikarosu. Never erase or write it, and never touch option bytes.

## Physical presence

Installing firmware, bada-tide pairing and Vial edits need the **A S D F chord**: all four held, every other key
released, for 2 s ([docs/presence.md](docs/presence.md)). The keys still type while held, so hold them where
typing is harmless. If a program asks for the chord when you didn't start anything that needs it, don't do it.

## Pitfalls we hit

### The keyboard looks dead

- **Asleep, not dead.** dmk sleeps after 30 minutes idle and after a minute with the Bluetooth link down. Asleep on
  USB it still enumerates and answers the vendor channel, but sends no keys until replugged. ikarosu builds turn
  automatic sleep off; older builds and plain dmk don't.
- **Output still set to Bluetooth.** Selecting a Bluetooth profile (Fn+Ctrl+1-4) keeps Bluetooth output even with
  the USB cable in. If the link drops, keys go nowhere. Fn+Ctrl+0 returns output to USB.
- **No wake from Mac sleep** after a long sleep was seen once on a dmk-based build. 1.0.0 wakes the Mac after a
  long idle (docs/hardware-log.md, 2026-12-01). Keep the other keyboard plugged in overnight anyway.
- **bada's tide link.** bada can take the language keys (英数, かな, 変換, 無変換, カタカナ, 半角/全角, Caps Lock) from
  the keyboard. If bada holds the link but doesn't handle the keys, those keys do nothing. The keyboard takes them
  back within about 3 s after bada quits or the cable is pulled. To rule it out, quit bada or move
  `~/Library/Application Support/bada/tide/ikarosu.json` away.

### Flashing

- **Restart the official tool after every install** before loading the next file. It keeps showing the version
  it read before the install and refuses files as "old".
- **E0 resets the keyboard.** It drops off USB and comes back as PFU's updater (same IDs and serial); after E3 it
  restarts again. Tools must find it again by serial.
- **A bad image is refused at the end, not the start.** If the updater's CRC check fails at E3, the keyboard stays
  in the updater (it types nothing useful) until a good file is installed.
- **Builds that change the USB identity** (dmk's `cafe:4014`, an identity override) are invisible to the official
  tool. dmk's PFU channel and `ikarosu flash` can still reach a dmk build; for anything else, SW6 is the way back.
- **Bank 2 is 64 KiB, RAM 20 KiB.** Every build prints its `Bank 2:` budget line; check it, and RAM in the
  size output, before adding features (docs/optimization.md).
- **Batteries out, USB only** while flashing and testing new builds.
- **MacBooks ask to allow the keyboard again** after a build whose USB interfaces differ (recovery ↔ main,
  or stock). Plugged in while the Mac is asleep or locked, it does nothing until you log in (with another
  keyboard or the built-in one) and accept it. Approve it before sleep or wake tests.

### Keymaps and settings

- **A build with more layers keeps the stored keymap** (Vial), so the new layers stay empty and their keys do
  nothing (seen: Fn+RShift after the ANSI build). `ikarosu reset-keymap` loads the build's defaults (it asks for the A S D F chord to unlock Vial); re-apply
  your edits after.
- **Builds up to 1.1.0: the official tool needs DIP SW1 ON (SW2 OFF).** They always report keyboard mode `0x01`
  (Mac) but the real SW1/SW2 positions. In any other mode (e.g. all OFF = HHK mode) the HHKB Keymap Tool stops at
  "Reading the keyboard information..." with "When DIP switch 1 and 2 are set to on or when the HHKB setting mode
  ... is different ... change the DIP switches." Typing is unaffected; `ikarosu` itself doesn't care. Set SW1 ON
  with the keyboard unplugged, then reopen the tool. Later builds report SW1/SW2 as Mac mode whatever their
  positions, so the tool works with any setting. (Seen on the A7, 1.1.0, all switches OFF, 2026-12-06.)
- **Only one configurator at a time.** VIA, Vial, the official tool and our scripts on the same keyboard at once
  produce errors.
- **Karabiner-Elements can seize the keyboard** and lock out every tool. Set the device to ignored in Karabiner
  while you work. hidapi on macOS opens devices exclusively by default, which locks out bada and other tools
  while it runs.
- **Vial only accepts VIA protocol 9.** A build that reports 12 makes vial.rocks fail right after loading.
- **Bluetooth pairing order**: select the profile (Fn+Ctrl+1-4) first, then Fn+Q. Selecting a profile after Fn+Q
  cancels pairing. One profile on the test keyboard wouldn't pair at all (maybe an old bond); another did.

### Typing feel and reports

- **Actuation differs from stock** unless the build reads the factory calibration. An early image used dmk's
  default thresholds and the ¥ key actuated much deeper than on stock. ikarosu builds use the factory values.
- **NKRO**: stock's NKRO report descriptor is declared as an array. Sending a bitmap through it makes the host
  drop every key (an image that typed nothing). The recovery image sends 6-key reports through stock's
  descriptor; the main build sends its NKRO bitmap through its own, corrected descriptor.
- **FileVault unlock screen** treats the HHKB as an ANSI keyboard, so JIS symbols type wrong in the password field.

## Test discipline

- One feature per flash, then check that every key registers before the next.
- Don't send anything to the keyboard (vendor commands, VIA writes) without the owner's OK.
- Never commit vendor `.hfb` files, flash or EEPROM dumps, or a keyboard's serial number.
