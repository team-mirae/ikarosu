> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# ikarosu CLI

Installs firmware on the HHKB Professional HYBRID Type-S JIS without the official HHKB Keymap Tool: ikarosu
builds, or your own copy of PFU's official `.hfb` to return to stock. Remapping: `ikarosu remap` (below).

```sh
cargo build --release --manifest-path cli/Cargo.toml     # -> cli/target/release/ikarosu
```

| Command | What it does |
|---|---|
| `ikarosu list` | Lists connected HHKB Hybrids: type, revision, **serial**, versions, application/updater. Read-only (sends only `0x02`). |
| `ikarosu flash <file> --target <serial> [--yes \| --ignore-warnings] [--official <file>]` | Installs a `.hfb`. Back to stock = flash your copy of PFU's `HHKB820_FW_JP_A249.hfb`. |
| `ikarosu check <file> [--official <file>] [--require-bound]` | Runs `flash`'s container checks on a file only (no keyboard, nothing sent): size, model ID, CRCs, reset vector, nRF section against the official A2.49, the manifest; prints whether the build is bound to a serial without printing it. Used by `firmware/tests`. |
| `ikarosu build --target <serial> [--version <commit\|tag\|number>] [--variant main\|recovery]` | Builds ikarosu for one keyboard (below). Sends nothing to a keyboard, except `0x02` when the serial isn't in `local/`. |
| `ikarosu remap --target <serial> <file>` / `--dump` | Changes keys in one batch from an `ikarosu-remap/1` file (as the remap app exports: `{"format": "ikarosu-remap/1", "changes": [{"layer", "row", "col", "keycode": "0x0004"}]}`), writing only what differs: unlocks Vial (the A S D F chord), writes, reads every key back, and fails with the keys that didn't stick (run it again to retry). `--dump` prints the whole keymap in that format. |
| `ikarosu reset-keymap --target <serial>` | Resets Vial's stored keymap, macros and combos to the build's defaults (VIA command `0x0A`; dmk has no `0x06`). Unlocks Vial first: on ikarosu that's the A S D F chord ([presence.md](presence.md)); it prompts and waits 60 s. Calibration is untouched. Refuses on firmware without VIA (stock, the recovery image). |

## `build`

Builds one version for one keyboard and leaves `build/ikarosu-<variant>-<version>-<commit>-<serial>-jis.hfb`
(`<version>-` only for the main firmware, e.g. `ikarosu-main-1.0.0-d19c186d909c-<serial>-jis.hfb`), then prints
the `flash` command for it.

- **What:** the main variant of a version that has `firmware/VERSION` (1.0.0 on) is the clean-room firmware, built
  by `firmware/build.sh`. The recovery variant, and main before 1.0.0, are dmk-based (`scripts/build.sh`).

- **Keyboard:** the unit file in `local/*.json` with that `serial` (`type_number`, `revision`, `serial`, as in
  `local/test-keyboard.json`). If none has it, the connected keyboard with that serial is asked (`0x02`).
- **Version:** a commit, a tag, or a version number such as `1.0.0` (tried as given, then as the tag `v1.0.0`). Omitted: the
  working tree as it is; the file name then says `<commit>-dirty` if tracked files have changes.
- **How:** the working tree builds in place (its build script with `IKAROSU_UNIT`). Another version is cloned
  locally into `build/worktrees/<commit>` (objects hardlinked) with every submodule it pins (dmk and its own,
  FreeRTOS and TinyUSB) at that version's pins from the local submodule stores, then built by that version's own
  build script and removed. A version builds byte-for-byte the same as that commit built in place (the image
  carries the ikarosu commit: `1.0.0-<hash>` in the main firmware, `yy.mm.dd-<hash>` in dmk builds; a
  `git worktree` couldn't, inside Docker). Checked for 1.0.0: `--version 1.0.0` gives the installed image byte for
  byte.
- **Checked:** the image must carry the target's serial, type and revision (versions from before builds were
  bound to a keyboard are refused), and pass `flash`'s container checks against the official file.
- **Size budget:** prints `Bank 2: <used> of 65536 bytes used, <free> free` (the STM32 section without its `FF`
  padding). More than 64 KiB is refused; under 2048 bytes free gives a warning. Both linker scripts already
  refuse more than 64 KiB of flash or 20 KiB of RAM (2 KiB of it reserved for the stack), and both build scripts
  print the same budget line for every build.
- There is no production-keyboard restriction any more (dropped 2026-12-01): `build` and `flash` treat every unit
  the same.
- `--variant` defaults to `main`. Needs Docker (`ikarosu-toolchain`) and `vendor/HHKB820_FW_JP_A249.hfb`.

## Targeting

Every command that writes needs `--target`: the PFU serial from the keyboard's `0x02` reply, as `list` shows it.
Several keyboards may be connected; only the one reporting that serial is touched, and the command refuses if
none or several do. USB itself has no serial on these keyboards (`iSerialNumber` 0), so the `0x02` serial is the
only per-unit ID.

`list` and target lookup query PFU's vendor interface (VID `04FE`, usage page `0xFF00`/`0x01`), dmk's `cafe:4014`
and any VID:PID an identity-override build recorded in `local/identities.json`, so a keyboard running such a build
is still found.

## What `flash` checks

**Errors** (never overridable):
- not a 282,672-byte Hybrid container, no `AHJX01` model ID, outer or inner CRC wrong, Bank 2 reset vector
  outside Bank 2;
- nRF section different from the official A2.49 (PFU's updater would reject it);
- an ikarosu build bound to another serial, or to another type/revision than the target;
- the target isn't a `PD-KB820*`.

**Warnings:** the tool lists them and asks you to type `yes`. `--yes` (same as `--ignore-warnings`) accepts them
without asking, for scripts; without a terminal and without the flag it refuses.
- the file is not PFU's official firmware (SHA-256 differs from `HHKB820_FW_JP_A249.hfb`): every ikarosu build;
- the build presents another USB identity (manifest flag; [usb-identity.md](usb-identity.md)): the official
  tool won't see the keyboard and the way back is SW6;
- neither the official A2.49 nor an ikarosu build;
- the official file isn't available to compare the nRF section (`--official`, default `vendor/HHKB820_FW_JP_A249.hfb`).

PFU's official file installs without questions.

ikarosu builds carry a manifest in Bank 2 (`ikarosu_manifest` in `firmware/usb/usb_descriptors.c`, or
`pfu_usb.c` in the recovery image: bound type, revision, serial,
presented VID:PID, country code, override flag), which is what these checks read.

## Presence (E0)

ikarosu builds from the presence chord on answer E0 with status 2 until you hold A S D F (nothing else) for 2 s
on the keyboard ([presence.md](presence.md)). `flash` then prints `confirm on the keyboard: …` and sends E0 again
every 500 ms for up to 60 s. Older builds, stock and dmk accept E0 at once.

## The update

The same frames as the official tool (openhhkb captures) and dmk's hardware-verified flasher:
`E0` (skipped if PFU's updater is already running, e.g. after SW6), wait for the keyboard to come back with the
same serial, `E1` (size + outer CRC), `E2` × 4,960 (57 bytes each, block number LE16), `E3`, then wait for the
restart and print the new versions.

**Status:** verified on the test keyboard on 2026-11-27: stock A2.49 → recovery image → stock A2.49, each about
2 min 40 s ([hardware-log.md](hardware-log.md)). PFU's updater answers `0x02` with the keyboard's serial, so the
keyboard is found again after E0. If an install stops half-way, Bank 1 (PFU's updater) is untouched and the
official tool or `ikarosu flash` with the official file can still install A2.49.
