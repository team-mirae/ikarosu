<p align="center"><img src="docs/logo/ikarosu-icon.svg" width="150" alt="ikarosu"></p>

# イカロス

**ikarosu** is custom firmware for the **HHKB Professional HYBRID Type-S** (JIS): fully remappable with
[its own remap tool](remap-app/README.md) (Vial protocol), true NKRO, a US-ANSI compatibility mode, and
[bada-tide](https://github.com/team-mirae/bada/blob/v0.3.2/docs/bada-tide-v1.md) support. Current version: **1.0.0**.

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
