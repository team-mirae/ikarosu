# Stable builds

A stable build is a firmware-source commit that has run on the test keyboard and passed every check there
(every key registers, actuation as stock, wake from sleep, Vial keymap and bada's tide link intact), logged in
[hardware-log.md](hardware-log.md). Production keyboards get stable builds only: the same commit, rebuilt
unchanged for their serial with `ikarosu build --target <serial> --version <commit>` (byte-for-byte the same
source as tested; only the unit binding differs).

`stable.json` beside this file is the machine-readable list `ikarosu build` and `ikarosu flash` check for
keyboards marked `"stable_only": true` in `local/`.

| Commit | Variant | Date | What | Evidence |
|---|---|---|---|---|
| `526aec1` | main | 2026-11-28 | ANSI compatibility mode (Fn+RShift, layer 3; patches 0009, 0010) on top of `667d968` | hardware-log 2026-11-28 "ANSI compatibility mode": every key alone and with LShift, the exit keys and the LED on Windows (Korean 2-set); the committed build's code is byte-identical to the tested image (only the version stamp differs). Promoted by the owner before the tide-refusal check on hardware (host-tested only) |
| `667d968` | main | 2026-11-28 | Remote wakeup from upstream dmk (patch 0008) on top of everything before it: Vial, NKRO, USB wake, Bluetooth keys, bada-tide, no automatic sleep | hardware-log 2026-11-28: keys, ¥ depth, wake after 1 and 30 min on a MacBook, recovery wake, Vial and tide after return |

The history was rewritten on 2026-11-28 to remove a keyboard serial, so commits changed hashes: `667d968` was
`6dbf5e3`, with the same source. Images built before that carry `6dbf5e3` in their dmk stamp (both installed
keyboards); `stable.json` keeps it so `ikarosu flash` still accepts them. New builds stamp `667d968`.
