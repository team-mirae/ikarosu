<p align="center"><img src="docs/logo/ikarosu-icon.svg" width="150" alt="ikarosu"></p>

# イカロス

**ikarosu** is a custom driver for the **HHKB Professional HYBRID Type-S** (JIS layout). It makes your
HHKB completely remappable with [its own remap tool](remap-app/README.md) (Vial protocol), and
[bada-tide](https://github.com/team-mirae/bada/blob/v0.3.2/docs/bada-tide-v1.md) compliant.

**Current version: 1.0.0.** From 1.0.0 the firmware is ikarosu's own, written from scratch for this one keyboard
([`firmware/`](firmware/README.md)). Earlier builds were based on [dmk](https://github.com/aroum/dmk); the
recovery image still is. Version numbers live in [`firmware/VERSION`](firmware/VERSION), and releases are tagged
`v<version>`. PFU's keymap tool shows the version on its first row (see "Checking installation").

> [!WARNING]
> **Do not use ikarosu in games with kernel-level anti-cheat.** Non-stock firmware is known
> to get accounts banned, and an account or hardware ban is irreversible in most cases. Use stock
> firmware for playing games, or use a separate keyboard for games (recommended: the HHKB is a poor
> fit for most games anyway).

## Features

**True NKRO** - the HHKB does not have NKRO by default. It feels like NKRO because it does not reject
the seventh key; instead, it evicts the first. ikarosu implements true NKRO: the first key is not evicted
until you physically release it.

**bada-tide** - a paired [bada](https://github.com/team-mirae/bada) harness receives the language keys
(`無変換`, `変換`, `英数`, `かな`, `カタカナ`, `半角/全角` and Caps Lock) directly. Pairing needs the A S D F chord on
the keyboard, every session is authenticated, and the key events are encrypted, so other programs on the computer
can neither claim the link nor listen in. See [docs/tide.md](docs/tide.md).

**Second factor of authentication** - before a critical change or keymap rewrite, physical ownership of
the keyboard is confirmed with a [presence check](docs/presence.md), proven by holding down `A`, `S`, `D`,
`F` for 2 seconds, with all other keys remaining released.

**US-ANSI compatibility mode** - some hosts read every keyboard as US ANSI, so a JIS keyboard types the wrong
symbols. In this mode ikarosu sends whatever US keycode produces the symbol printed on the key: Shift+`2`
types `"` as it does on JIS, because ikarosu sends Shift+`'` instead of Shift+`2`. Fn+RShift enters the mode
by default, and keys such as Esc, `英数` and `かな` exit it. See [docs/ansi-mode.md](docs/ansi-mode.md).

**Bluetooth support** - all four Bluetooth profiles, pairing and battery power. The output (USB or Bluetooth)
changes only when you choose: Fn+Ctrl+1-4 for a Bluetooth profile, Fn+Ctrl+0 for USB. Plugging the cable in only
powers the keyboard.

## Limitations

**Hardware-specific** - ikarosu is focused on supporting only one hardware model and its variants.
It has only been tested on revisions `A7` and `A8`. See [`hardware/`](hardware/README.md).

> [!CAUTION]
> **HHKB Professional HYBRID only.** From the size-optimization build on (`b299325`), ikarosu is unsafe to
> install on any other model. See [CAUTION.md](CAUTION.md).

## Recovery image

A recovery image is available. It is still built on [dmk](https://github.com/aroum/dmk)
([CREDITS_RECOVERY.md](CREDITS_RECOVERY.md)) and stays as close to stock as it can (stock USB identity, no Vial).
Like the main build, it reports itself as version `A2.00` of the stock firmware, so that the PFU keymap tool or
[openhhkb](https://github.com/team-mirae/openhhkb)-style utilities can flash it back to stock, or to another
compatible image.

To get a half-broken HHKB back to stock (or to another image) with a coding agent, paste this:

```text
Clone https://github.com/team-mirae/ikarosu if it isn't cloned yet, then follow docs/prompts/RECOVER.md in it.
```

Most features are disabled in recovery mode. For normal use, use the main build.

## Scope

ikarosu started as an internal project of [Mirae Research](https://teammirae.com/) and is now open source. It is
developed for our own goals, so we don't accept feature additions or changes from outside contributors unless
they align with them.

You are free, and encouraged, to fork or clone this repository and use it however you like under the
[MIT license](LICENSE).

## How to build and install

Tested on macOS only. Read [CAUTION.md](CAUTION.md) first: it lists the ways back to stock and the pitfalls.

**With a coding agent** (Claude Code, Codex, Gemini CLI, …), paste this:

```text
Clone https://github.com/team-mirae/ikarosu if it isn't cloned yet, then follow docs/prompts/SETUP.md in it.
```

It checks your machine, proposes what to install, and prepares a released version (1.0.0) or the latest build for your keyboard
([docs/prompts/SETUP.md](docs/prompts/SETUP.md)). It stops before installing firmware and asks first.

**By hand:**

**You need:** Docker, Rust (`cargo`), Python 3, git, and PFU's official firmware file for the JIS Hybrid,
`HHKB820_FW_JP_A249.hfb`. The official file is used to pack the image, and it is your way back to stock. It is
never committed: put your own copy in `vendor/`.

**Before you install:** have another USB keyboard plugged in, take the HHKB's batteries out and connect it by
USB. Quit the PFU keymap tool, Vial, Karabiner-Elements and anything else that talks to the keyboard (bada
included).

1. Get the source and the build toolchain (once):

   ```sh
   git clone https://github.com/team-mirae/ikarosu.git && cd ikarosu
   git submodule update --init firmware/third_party/FreeRTOS-Kernel firmware/third_party/tinyusb
   # only for the recovery image (dmk):
   git submodule update --init third_party/dmk
   (cd third_party/dmk && git submodule update --init --depth 1 platforms/raspberrypi/pico-sdk \
     && cd platforms/raspberrypi/pico-sdk && git submodule update --init --depth 1 lib/tinyusb)
   docker build -t ikarosu-toolchain -f tools/Dockerfile tools
   cargo build --release --manifest-path cli/Cargo.toml   # the CLI: cli/target/release/ikarosu
   cp /path/to/HHKB820_FW_JP_A249.hfb vendor/
   ```

2. Find your keyboard's serial (read-only):

   ```sh
   cli/target/release/ikarosu list
   ```

3. Build a released version for that keyboard. Every image is built for one keyboard and refuses any other:

   ```sh
   cli/target/release/ikarosu build --target <serial> --version 1.0.0
   ```

   Leave out `--version` to build the source as it is (not recommended). Add `--variant recovery` for the
   recovery image.

4. Install the image it printed:

   ```sh
   cli/target/release/ikarosu flash build/ikarosu-main-1.0.0-<commit>-<serial>-jis.hfb --target <serial>
   ```

   The keyboard drops off USB, installs for about a minute, and comes back. Don't type on it meanwhile. Then
   check that every key registers, and edit the keymap with the [remap app](remap-app/README.md) (or
   `ikarosu remap`).

**Back to stock:** `cli/target/release/ikarosu flash vendor/HHKB820_FW_JP_A249.hfb --target <serial>`, or install
the same file with PFU's keymap tool. If the keyboard can't be reached, use DIP switch SW6 (see CAUTION.md).

More on the CLI: [docs/cli.md](docs/cli.md).

## Editing the keymap

- **[ikarosu.teammirae.com](https://ikarosu.teammirae.com)** (the [remap app](remap-app/README.md), Chrome or
  Edge): stage your changes, click **Send to keyboard**, and hold **A S D F** (nothing else) for 2 seconds when it
  asks. Or from the command line: `ikarosu remap`.
- **[vial.rocks](https://vial.rocks/)** works too, after unlocking: **Security → Unlock**, then hold **A S D F** for
  2 seconds. Edits stick for 10 minutes after the last one. Without the unlock, vial.rocks shows your edits but
  the keyboard doesn't store them (reload to see what it really has).
- Changes to keys that reach a hardware function (Fn and layer keys, Bluetooth, USB, ANSI mode, power) ask for a
  fresh A S D F hold every time, unlocked or not. See [docs/presence.md](docs/presence.md).

## Checking installation

Open the PFU keymap tool. You should see the ikarosu version (`1.0.0`), `IKAROSU`, `.TEAMMIRAE`, and `.COM`. The
tool's own version field still says `A2.00`: that is the number PFU's updater compares, kept below the official
A2.49 so that the official firmware can always be installed over ikarosu.

<p align="center"><img src="docs/images/official-tool-ikarosu.png" width="600" alt="PFU's HHKB Keymap Tool showing the keymap of a keyboard running ikarosu: the number row reads the ikarosu version (1 . 0 . 0), the Q row IKAROSU, the A row .TEAMMIRAE, the Z row ends in .COM, and every other key is blank"></p>

It will not comply with any key remap requests from the tool, and forcing it may break things.
Apart from installing firmware, don't use the official keymap tool or any utility built around PFU's stock
firmware settings while on ikarosu firmware. This includes our project
[openhhkb](https://github.com/team-mirae/openhhkb).

## Context

- [`hhkb-hardware`](https://github.com/team-mirae/hhkb-hardware): hardware breakdown of the keyboard (`hhkb-professional-hybrid-type-s-jis`).
- [`openhhkb`](https://github.com/team-mirae/openhhkb): open-source hardware remapper and reverse-engineering notes for the configuration protocol.
- [`aroum/dmk`](https://github.com/aroum/dmk): open firmware already running on the Hybrid's STM32L072, the base of our recovery image and of builds before 1.0.0. See [docs/prior-art-dmk.md](docs/prior-art-dmk.md).

## Credits

The main firmware (1.0.0 on) is ikarosu's own code, with [FreeRTOS](https://www.freertos.org/) and
[TinyUSB](https://github.com/hathach/tinyusb) (both MIT): [CREDITS.md](CREDITS.md). It would not exist without
[**dmk**](https://github.com/aroum/dmk) by aroum (MIT), which first showed this keyboard could run open firmware
(Bank 2 on the stock updater, SW6 recovery, the EC matrix, the Hybrid module, the `.hfb` packer). The recovery
image is still built on dmk: [CREDITS_RECOVERY.md](CREDITS_RECOVERY.md).

### Special thanks to

- [@park-csu](https://github.com/park-csu) for introducing me to [aroum/dmk](https://github.com/aroum/dmk).

## License

MIT, Copyright (c) 2026 Mirae Research. See [LICENSE](LICENSE). Third-party code keeps its own license (see
[CREDITS.md](CREDITS.md) and [CREDITS_RECOVERY.md](CREDITS_RECOVERY.md)). PFU's firmware is not included and not covered.

HHKB and Happy Hacking Keyboard are trademarks of PFU Limited. ikarosu is an independent project, not affiliated
with or endorsed by PFU.
