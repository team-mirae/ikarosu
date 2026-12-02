# Installing ikarosu

ikarosu is custom firmware for the **HHKB Professional HYBRID Type-S** (JIS layout). The quick way is the agent
prompt in the [README](README.md); this page has the details behind it.

**Current version: 1.0.0.** From 1.0.0 the firmware is ikarosu's own, written from scratch for this one keyboard
([`firmware/`](firmware/README.md)). Earlier builds were based on [dmk](https://github.com/aroum/dmk); the
recovery image still is ([RECOVERY.md](RECOVERY.md)). Version numbers live in [`firmware/VERSION`](firmware/VERSION),
and releases are tagged `v<version>`.

> [!WARNING]
> **Do not use ikarosu in games with kernel-level anti-cheat.** Non-stock firmware is known to get accounts
> banned, and an account or hardware ban is irreversible in most cases. Use stock firmware for playing games, or
> use a separate keyboard for games (recommended: the HHKB is a poor fit for most games anyway).

## Features

**True NKRO** - the HHKB does not have NKRO by default. It feels like NKRO because it does not reject the seventh
key; instead, it evicts the first. ikarosu implements true NKRO: the first key is not evicted until you physically
release it.

**bada-tide** - a paired [bada](https://github.com/team-mirae/bada) harness receives the language keys
(`無変換`, `変換`, `英数`, `かな`, `カタカナ`, `半角/全角` and Caps Lock) directly. Pairing needs the A S D F chord on
the keyboard, every session is authenticated, and the key events are encrypted, so other programs on the computer
can neither claim the link nor listen in. See [docs/tide.md](docs/tide.md).

**Second factor of authentication** - before a critical change or keymap rewrite, physical ownership of the
keyboard is confirmed with a [presence check](docs/presence.md), proven by holding down `A`, `S`, `D`, `F` for
2 seconds, with all other keys remaining released.

**US-ANSI compatibility mode** - some hosts read every keyboard as US ANSI, so a JIS keyboard types the wrong
symbols. In this mode ikarosu sends whatever US keycode produces the symbol printed on the key: Shift+`2` types
`"` as it does on JIS, because ikarosu sends Shift+`'` instead of Shift+`2`. Fn+RShift enters the mode by
default, and keys such as Esc, `英数` and `かな` exit it. See [docs/ansi-mode.md](docs/ansi-mode.md).

**Bluetooth support** - all four Bluetooth profiles, pairing and battery power. The output (USB or Bluetooth)
changes only when you choose: Fn+Ctrl+1-4 for a Bluetooth profile, Fn+Ctrl+0 for USB. Plugging the cable in only
powers the keyboard.

## Limitations

- **Tested on hardware revisions `A7` and `A8` only** (PD-KB820BS and PD-KB820WS). See [`hardware/`](hardware/README.md).
- **Tested on macOS only.** Building may work elsewhere; installing and the ways back to stock have only been
  proven on macOS.

## With a coding agent

Paste this into Claude Code, Codex, Gemini CLI or similar:

```text
Clone https://github.com/team-mirae/ikarosu if it isn't cloned yet, then follow docs/prompts/SETUP.md in it.
```

It checks your machine, proposes what to install, and prepares a released version (1.0.0) or the latest build
for your keyboard ([docs/prompts/SETUP.md](docs/prompts/SETUP.md)). It stops before installing firmware and asks
first.

## By hand

Read [CAUTION.md](CAUTION.md) first: it lists the ways back to stock and the pitfalls.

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

   Leave out `--version` to build the source as it is (not recommended). For the recovery image, see
   [RECOVERY.md](RECOVERY.md).

4. Install the image it printed:

   ```sh
   cli/target/release/ikarosu flash build/ikarosu-main-1.0.0-<commit>-<serial>-jis.hfb --target <serial>
   ```

   The keyboard drops off USB, installs for about a minute, and comes back. Don't type on it meanwhile. If the
   keyboard already runs a recent ikarosu build, hold A S D F (nothing else) for 2 seconds when `ikarosu flash`
   asks. Then check that every key registers, and edit the keymap (below).

**Back to stock:** see [RECOVERY.md](RECOVERY.md).

More on the CLI: [docs/cli.md](docs/cli.md).

## Checking installation

Open the PFU keymap tool. You should see the ikarosu version (`1.0.0`), `IKAROSU`, `.TEAMMIRAE`, and `.COM`. The
tool's own version field still says `A2.00`: that is the number PFU's updater compares, kept below the official
A2.49 so that the official firmware can always be installed over ikarosu.

<p align="center"><img src="docs/images/official-tool-ikarosu.png" width="600" alt="PFU's HHKB Keymap Tool showing the keymap of a keyboard running ikarosu: the number row reads the ikarosu version (1 . 0 . 0), the Q row IKAROSU, the A row .TEAMMIRAE, the Z row ends in .COM, and every other key is blank"></p>

It will not comply with any key remap requests from the tool, and forcing it may break things. Apart from
installing firmware, don't use the official keymap tool or any utility built around PFU's stock firmware settings
while on ikarosu firmware. This includes our project [openhhkb](https://github.com/team-mirae/openhhkb).

## Editing the keymap

- **[ikarosu.teammirae.com](https://ikarosu.teammirae.com)** (the [remap app](remap-app/README.md), Chrome or
  Edge): stage your changes, click **Send to keyboard**, and hold **A S D F** (nothing else) for 2 seconds when it
  asks. Or from the command line: `ikarosu remap`.
- **[vial.rocks](https://vial.rocks/)** works too, after unlocking: **Security → Unlock**, then hold **A S D F** for
  2 seconds. Edits stick for 10 minutes after the last one. Without the unlock, vial.rocks shows your edits but
  the keyboard doesn't store them (reload to see what it really has).
- Changes to keys that reach a hardware function (Fn and layer keys, Bluetooth, USB, ANSI mode, power) ask for a
  fresh A S D F hold every time, unlocked or not. See [docs/presence.md](docs/presence.md).

## Related projects

- [`hhkb-hardware`](https://github.com/team-mirae/hhkb-hardware): hardware breakdown of the keyboard (`hhkb-professional-hybrid-type-s-jis`).
- [`openhhkb`](https://github.com/team-mirae/openhhkb): open-source hardware remapper and reverse-engineering notes for the configuration protocol.
- [`aroum/dmk`](https://github.com/aroum/dmk): open firmware already running on the Hybrid's STM32L072, the base of our recovery image and of builds before 1.0.0. See [docs/prior-art-dmk.md](docs/prior-art-dmk.md).

Special thanks to [@park-csu](https://github.com/park-csu) for introducing me to [aroum/dmk](https://github.com/aroum/dmk).
