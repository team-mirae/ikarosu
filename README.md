<p align="center"><img src="docs/logo/ikarosu-icon.svg" width="150" alt="ikarosu"></p>

# イカロス

**ikarosu** is custom firmware for the **HHKB Professional HYBRID Type-S JP** (JIS layout). It introduces complete
remapping support using the [official tool](https://ikarosu.teammirae.com) or any Vial-compatible remap tool such as
[vial.rocks](https://vial.rocks).

## Features

**True NKRO** - unlike the HHKB's stock firmware, which emulates NKRO by evicting the earliest key, ikarosu holds
every key down until it is physically released. Only supported over USB; 6KRO over Bluetooth.

**US-ANSI compatibility mode** - type using the JIS legends on a US-ANSI host. For example, `Shift + 2` (`"` on JIS,
`@` on ANSI) actually sends `Shift + '` (`"` on ANSI), so your JIS legends stay faithful to what you type. Enter by
pressing `Fn + Right Shift`, exit by `Right Shift` or other language keys. [More info](docs/ansi-mode.md)

**Second factor of authentication** - before a keymap rewrite or critical change, physical presence is confirmed by
[holding down `A + S + D + F` and nothing else](docs/presence.md) for 2 seconds. Bypass by setting DIP switch 1
to `ON` (not recommended).

**Bluetooth support** - pairs with up to 4 devices and supports battery power. The output device changes only on
explicit input. Plugging in a USB cable does not switch to USB output; it only starts drawing power. Press
`Fn + Control + 0` to switch to USB.

**bada-tide compliant** - a paired [bada](https://github.com/team-mirae/bada) harness can receive the language keys
(`無変換`, `変換`, `英数`, `かな`, `カタカナ`, `半角/全角` and Caps Lock) directly rather than relying on the operating
system to route them. This allows bypassing system logic and/or implementing custom behavior.

For a quick start, copy and paste the following prompts into a coding agent.

Read [CAUTION.md](CAUTION.md) before installing anything. Tested on macOS only.

## Install

```text
Clone https://github.com/team-mirae/ikarosu if it isn't cloned yet, then follow docs/prompts/SETUP.md in it.
```

It checks your machine, proposes what to install, and prepares a build for your keyboard. It stops before
installing firmware and asks first. Features, manual steps and keymap editing: [INSTALLATION.md](INSTALLATION.md).

## Recover

To get a half-broken HHKB back to stock (or to another image):

```text
Clone https://github.com/team-mirae/ikarosu if it isn't cloned yet, then follow docs/prompts/RECOVER.md in it.
```

The recovery image, SW6 and the other ways back, by hand: [RECOVERY.md](RECOVERY.md).

---

MIT, Copyright (c) 2026 Mirae Research ([LICENSE](LICENSE)). Built on what [dmk](https://github.com/aroum/dmk) by
aroum first showed possible; credits in [CREDITS.md](CREDITS.md) and [CREDITS_RECOVERY.md](CREDITS_RECOVERY.md).
Developed by [Mirae Research](https://teammirae.com/) for its own goals: fork freely, but outside feature changes
are accepted only when they align with them. HHKB and Happy Hacking Keyboard are trademarks of PFU Limited;
ikarosu is not affiliated with or endorsed by PFU.
