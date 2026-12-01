# ikarosu CLI

Installs firmware on the HHKB Professional HYBRID Type-S JIS without the official HHKB Keymap Tool: ikarosu
builds, or your own copy of PFU's official `.hfb` to return to stock. Remapping is done through VIA, not here.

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

Builds one version for one keyboard and leaves `build/ikarosu-<variant>-<commit>-<serial>-jis.hfb`, then prints
the `flash` command for it.

- **Keyboard:** the unit file in `local/*.json` with that `serial` (`type_number`, `revision`, `serial`, as in
  `local/test-keyboard.json`). If none has it, the connected keyboard with that serial is asked (`0x02`).
- **Version:** a commit, a tag, or a version number (tried as given, then as the tag `v<number>`). Omitted: the
  working tree as it is; the file name then says `<commit>-dirty` if tracked files have changes.
- **How:** the working tree builds in place (`scripts/build.sh` with `IKAROSU_UNIT`). Another version is cloned
  locally into `build/worktrees/<commit>` (objects hardlinked) with dmk and its submodules at that version's pins
  from the local submodule stores, then built by that version's own `scripts/build.sh` and removed. A version
  builds byte-for-byte the same as that commit built in place (dmk stamps the ikarosu commit, `yy.mm.dd-<hash>`,
  into the image; a `git worktree` couldn't, inside Docker).
- **Checked:** the image must carry the target's serial, type and revision (versions from before builds were
  bound to a keyboard are refused), and pass `flash`'s container checks against the official file.
- **Size budget:** prints `Bank 2: <used> of 65536 bytes used, <free> free` (the STM32 section without its `FF`
  padding). More than 64 KiB is refused; under 2048 bytes free gives a warning. dmk's linker script already
  refuses more than 64 KiB of flash or 20 KiB of RAM (2 KiB of it reserved for the stack), and
  `scripts/build.sh` prints the same budget line for every build.
- **Production keyboards** (`"stable_only": true` in their unit file): `build` needs `--version` with a commit and
  variant listed in `docs/stable.json`, and refuses USB identity overrides. `flash` to such a keyboard accepts
  only PFU's official file or an image whose stamped commit and variant are in `docs/stable.json`
  ([stable.md](stable.md)). An image built by hand from a dirty tree carries its HEAD's hash, so build production
  images with `ikarosu build` only.
- `--variant` defaults to `main`. Needs Docker (`ikarosu-toolchain`) and `vendor/HHKB820_FW_JP_A249.hfb`.

## Targeting

Every command that writes needs `--target`: the PFU serial from the keyboard's `0x02` reply, as `list` shows it.
Several keyboards may be connected; only the one reporting that serial is touched, and the command refuses if
none or several do. USB itself has no serial on these keyboards (`iSerialNumber` 0), so the `0x02` serial is the
only per-unit ID.

`list` and target lookup query PFU's vendor interface (VID `04FE`, usage page `0xFF00`/`0x01`) and any VID:PID an
identity-override build recorded in `local/identities.json`, so a keyboard running such a build is still found.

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

ikarosu builds carry a manifest in Bank 2 (`ikarosu_manifest` in `pfu_usb.c`: bound type, revision, serial,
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
