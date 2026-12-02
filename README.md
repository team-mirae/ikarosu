<p align="center"><img src="docs/logo/ikarosu-icon.svg" width="150" alt="ikarosu"></p>

# イカロス

**ikarosu** is custom firmware for the **HHKB Professional HYBRID Type-S** (JIS). It makes your HHKB completely
remappable with [its own remap tool](remap-app/README.md) (Vial protocol), and
[bada-tide](https://github.com/team-mirae/bada/blob/v0.3.2/docs/bada-tide-v1.md) compliant. Current version: **1.0.0**.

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

Paste one of these into a coding agent (Claude Code, Codex, Gemini CLI, …).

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

Read [CAUTION.md](CAUTION.md) before installing anything. Tested on macOS only.

MIT, Copyright (c) 2026 Mirae Research ([LICENSE](LICENSE)). Built on what [dmk](https://github.com/aroum/dmk) by
aroum first showed possible; credits in [CREDITS.md](CREDITS.md) and [CREDITS_RECOVERY.md](CREDITS_RECOVERY.md).
Developed by [Mirae Research](https://teammirae.com/) for its own goals: fork freely, but outside feature changes
are accepted only when they align with them. HHKB and Happy Hacking Keyboard are trademarks of PFU Limited;
ikarosu is not affiliated with or endorsed by PFU.
