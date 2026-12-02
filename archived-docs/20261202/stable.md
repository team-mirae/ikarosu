> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Stable builds

> **Replaced by version numbers.** From 1.0.0 (2026-12-02) releases are numbered in `firmware/VERSION` and tagged
> `v<version>`; build one with `ikarosu build --target <serial> --version 1.0.0`. The test/production rules were
> dropped on 2026-12-01. This page is kept as a record of the dmk-based stable builds before 1.0.0.

A stable build is a firmware-source commit that has run on the test keyboard and passed every check there
(every key registers, actuation as stock, wake from sleep, Vial keymap and bada's tide link intact), logged in
[hardware-log.md](hardware-log.md). Production keyboards get stable builds only: the same commit, rebuilt
unchanged for their serial with `ikarosu build --target <serial> --version <commit>` (byte-for-byte the same
source as tested; only the unit binding differs).

`stable.json` beside this file was the machine-readable list `ikarosu build` and `ikarosu flash` checked for
keyboards marked `"stable_only": true` in `local/` (the check was dropped with the rules).

| Commit | Variant | Date | What | Evidence |
|---|---|---|---|---|
| `2d29571` | main | 2026-11-28 | A S D F presence chord (E0, tide pairing, Vial writes; critical writes need a fresh hold), bada-tide v2 (paired sessions, encrypted events; v1 removed), size trim (patch 0011), state reporting removed (0xF0, Vial matrix query, dmk VIA custom handler), patch 0013 | hardware-log 2026-11-28 "presence chord, tide v2": E0 chord, tide v2 pairing/auth/encrypted events, every key (health check), new splash, remap app incl. critical prompt, vial.rocks after unlock, overnight USB wake. bada needs tide v2 before this goes on a keyboard bada uses; HHKB Professional HYBRID only |
| `526aec1` | main | 2026-11-28 | ANSI compatibility mode (Fn+RShift, layer 3; patches 0009, 0010) on top of `667d968` | hardware-log 2026-11-28 "ANSI compatibility mode": every key alone and with LShift, the exit keys and the LED on Windows (Korean 2-set); the committed build's code is byte-identical to the tested image (only the version stamp differs). Promoted by the owner before the tide-refusal check on hardware (host-tested only) |
| `667d968` | main | 2026-11-28 | Remote wakeup from upstream dmk (patch 0008) on top of everything before it: Vial, NKRO, USB wake, Bluetooth keys, bada-tide, no automatic sleep | hardware-log 2026-11-28: keys, ¥ depth, wake after 1 and 30 min on a MacBook, recovery wake, Vial and tide after return |

The history was rewritten on 2026-11-28 to remove a keyboard serial, so commits changed hashes: `667d968` was
`6dbf5e3`, with the same source. Images built before that carry `6dbf5e3` in their dmk stamp (both installed
keyboards); `stable.json` keeps it so `ikarosu flash` still accepts them. New builds stamp `667d968`.
