# ikarosu CLI

`ikarosu` installs firmware on the HHKB Professional HYBRID Type-S JIS without PFU's HHKB Keymap Tool: ikarosu
builds, or your own copy of PFU's official `HHKB820_FW_JP_A249.hfb` to return to stock. It also builds ikarosu for
one keyboard and edits the keymap over Vial. Source: [`cli/src/`](../cli/src/).

```sh
cargo build --release --manifest-path cli/Cargo.toml     # -> cli/target/release/ikarosu
```

`build` and `flash` find the repository by searching upwards from the current directory for `scripts/build.sh`
and `recovery/`, so run them inside the repository.

| Command | What it does |
|---|---|
| `ikarosu list` | Lists connected HHKB Hybrids: type, revision, **serial**, application and boot versions, application or updater running. Read-only (sends only `0x02`). |
| `ikarosu flash <file> --target <serial> [--yes \| --ignore-warnings] [--official <file>]` | Installs a `.hfb`. Back to stock: flash your copy of `HHKB820_FW_JP_A249.hfb`. |
| `ikarosu check <file> [--official <file>] [--require-bound]` | Runs `flash`'s container checks on the file only (no keyboard, nothing sent) and prints the Bank 2 bytes used. Says whether a build is bound to a serial without printing the serial. `--require-bound` also fails unless the manifest names a `PD-KB820*` type, a revision and a serial. Used by `firmware/tests/test_pack_identity.py`. |
| `ikarosu build [--target <serial>] [--version <commit\|tag\|number>] [--variant main\|recovery]` | Builds ikarosu (below): bound to one keyboard with `--target`, or (1.1.0 on, main only) not bound. Sends nothing to a keyboard, except `0x02` when the serial isn't in `local/`. |
| `ikarosu remap --target <serial> <file>` | Applies an `ikarosu-remap/1` file (below), writing only the keys that differ. |
| `ikarosu remap --target <serial> --dump` | Prints the whole keymap (every layer, every key) as an `ikarosu-remap/1` file. |
| `ikarosu reset-keymap --target <serial>` | Resets the stored keymap, macros and combos to the build's defaults (VIA `0x0A`), after unlocking Vial. Calibration is untouched. Refuses on firmware without a VIA interface (stock, the recovery image). |

## Which builds are official

The policy, as decided by the user on 2026-12-02:

- **Official build:** from 1.0.0 on (`firmware/VERSION`, tags `v<version>`) the main firmware is the clean-room
  code in [`firmware/`](../firmware/README.md). The dmk-based feature build (`scripts/build.sh` with
  `IKAROSU_VARIANT=main`) is no longer an official build.
- **Recovery image:** stays dmk-based (`scripts/build.sh`, `third_party/dmk`, `patches/`, `recovery/`;
  [recovery-image.md](recovery-image.md)), unless a hardware cause forces a change, such as a new revision of the
  model under the same SKU that would push the recovery image over the RAM or ROM (Bank 2) limit.
- **Host side:** this CLI, the [remap app](../remap-app/README.md) and `tools/` keep supporting dmk-based builds
  unless that causes a critical security issue.

## `build`

Builds one version for one keyboard, checks it, and leaves
`build/ikarosu-<variant>-<label>-<serial>-jis.hfb`, then prints the `flash` command for it. `<label>` is
`<version>-<commit>` for the clean-room main firmware (e.g. `ikarosu-main-1.0.0-d19c186d909c-<serial>-jis.hfb`)
and `<commit>` otherwise; a working tree with changes to tracked files adds `-dirty`.

- **What:** `--variant main` (default) of a version that has `firmware/VERSION` is the clean-room firmware, built by
  `firmware/build.sh`. `--variant recovery` is always the dmk-based recovery image, built by `scripts/build.sh`.
  `main` at a version before 1.0.0 is the old dmk-based feature build: it still builds, but isn't official.
- **Keyboard:** the first unit file `local/*.json` whose `serial` matches and that has `type_number` and `revision`.
  If none does, the connected keyboard with that serial is asked (`0x02`) and a unit file is written to
  `build/units/<serial>.json`. The type must be `PD-KB820*`; fields must be `A-Z`, `0-9` or `-` (type ≤ 20,
  revision ≤ 4, serial ≤ 16 characters).
- **Version:** a commit, a tag, or a version number such as `1.0.0` (tried as given, then as the tag `v1.0.0`).
  Omitted: the working tree as it is, built in place with `IKAROSU_UNIT` set to the unit file.
- **Another version** is cloned locally into `build/worktrees/<commit>` (objects hardlinked, not a `git worktree`:
  the build runs in Docker with only the checkout mounted, and dmk stamps its version from the git repository it
  finds). Every submodule that version pins and the main checkout has initialized (dmk and its own, FreeRTOS and
  TinyUSB) is cloned from the local submodule stores at that version's pin. `vendor/` is symlinked in, the unit is
  written as the clone's `local/test-keyboard.json`, and that version's own build script runs. The clone is
  removed afterwards.
- **Checked:** a bound image must carry the target's serial, type and revision in its manifest (versions from
  before builds were bound to a keyboard are refused), an unbound one a blank binding; both must pass `flash`'s
  container checks.
- **Without `--target`** (1.1.0 on, `--variant main` only): an unbound image,
  `build/ikarosu-main-<version>-<commit>-jis.hfb`, with no serial in its name. It answers the PFU `0x02` request
  with the keyboard's own factory identity (type, revision and serial from the identity block in its data EEPROM,
  which ikarosu never writes), so one file fits every HHKB Hybrid Type-S JIS. `flash` still names the keyboard
  with `--target`, and the official HHKB Keymap Tool installs it the same way as a bound build. The dmk-based
  builds (recovery, main before 1.0.0) are bound-only; a version before 1.1.0 packs no unbound `.hfb`.
- **Size budget:** prints `Bank 2: <used> of 65536 bytes used, <free> free` (the STM32 section without its trailing
  `FF` padding). Over 64 KiB is refused; under 2048 bytes free gives a warning. `firmware/build.sh` and
  `scripts/build.sh` print the same line. `firmware/`'s linker script also refuses more than 64 KiB of flash or less
  than 2048 B of its 20 KiB RAM left for the stack (`firmware/platform/stm32l072_bank2.ld`).
- Needs Docker (image `ikarosu-toolchain`) and `vendor/HHKB820_FW_JP_A249.hfb`. Any build may go to any of your
  keyboards; there is no test or production distinction.

## Targeting

Every command that talks to a keyboard for writing (`flash`, `remap`, `reset-keymap`) needs `--target`: the PFU
serial from the keyboard's `0x02` reply, as `list` shows it. Several keyboards may be connected; only the one
reporting that serial is touched, and the command refuses if none or several do. USB has no serial number on these
keyboards, so the `0x02` serial is the only per-unit ID.

`list` and target lookup open every HID interface with usage page `0xFF00`, usage `0x01` (the PFU vendor
interface) on VID `04FE`, on dmk's `cafe:4014`, and on any VID:PID listed in `local/identities.json`, and ask each
for `0x02`. `scripts/build.sh` records a USB identity override there when it builds one; for a `firmware/` build
with `usb_identity_override` in its unit file, add the VID:PID to that file yourself (`[{"vid": "1209", "pid":
"0001"}]`) or `list` won't find the keyboard. Identity overrides:
[archived-docs/20261202/usb-identity.md](../archived-docs/20261202/usb-identity.md).

## What `flash` checks

**Errors** (never overridable):

- not a 282,672-byte Hybrid container, no `AHJX01` model ID, outer or inner CRC wrong (CRC-16/MCRF4XX), Bank 2
  reset vector not a Thumb address inside Bank 2;
- nRF section different from the official A2.49 (PFU's updater would reject it);
- an ikarosu build bound to another serial, or to another type or revision than the target (unbound builds,
  1.1.0 on, fit any target);
- an unbound ikarosu build from before 1.1.0 (it would answer `0x02` with a blank identity);
- the target isn't a `PD-KB820*`.

**Warnings:** listed, then you type `yes` to go on. `--yes` (same as `--ignore-warnings`) accepts them without
asking; without a terminal and without the flag, `flash` refuses.

- not PFU's official firmware (SHA-256 differs from `HHKB820_FW_JP_A249.hfb`): every ikarosu build;
- USB descriptors differ from stock (manifest flag; main builds: NKRO report, Vial interface, serial string);
- another USB identity (manifest flag): the official tool won't see the keyboard and the way back is SW6;
- neither the official A2.49 nor an ikarosu build;
- the official file isn't available to compare the nRF section (`--official`, default
  `vendor/HHKB820_FW_JP_A249.hfb`).

PFU's official file installs without questions.

The checks read the 63-byte manifest every ikarosu build carries in Bank 2 (`ikarosu_manifest` in
`firmware/usb/usb_descriptors.c`, or `recovery/keyboard/modules/pfu/pfu_usb.c` in the recovery image): flags
(identity override, non-stock descriptors), presented VID:PID and country code, and the bound type, revision and
serial.

## The update

The same frames as PFU's tool:

1. `E0` hands over to PFU's updater (Bank 1), skipped if the updater is already running (e.g. after SW6). ikarosu
   builds answer status 2 until you hold A S D F for 2 s ([presence.md](presence.md)); `flash` prints
   `confirm on the keyboard: …` and sends E0 again every 500 ms for up to 60 s. Stock firmware accepts E0 at once.
2. Wait up to 30 s for the keyboard to come back with the same serial (PFU's updater answers `0x02` with it).
3. `E1` (container size and outer CRC), `E2` × 4,960 (57 bytes each, block number LE16), `E3`.
4. Wait up to 60 s for the restart and print what the keyboard now reports. ikarosu builds report application
   version A2.00 to `0x02`.

An install that stops half-way leaves Bank 1 (PFU's updater) untouched: the official tool, or `ikarosu flash`
with the official file, can still install A2.49. Installs and round trips on hardware are in
[hardware-log.md](hardware-log.md).

## `remap` and `reset-keymap`

Both use the VIA raw HID interface (usage page `0xFF60`, usage `0x61`) on the target's VID:PID; exactly one must
exist. Main builds have one; stock firmware and the recovery image don't.

- **File format:** `{"format": "ikarosu-remap/1", "changes": [{"layer": 0, "row": 0, "col": 3, "keycode":
  "0x0004"}, …]}`, as the [remap app](../remap-app/README.md) exports. `keycode` is a VIA keycode, as a hex string
  or a number. Valid positions come from the Vial definition the firmware is built with
  (`recovery/keyboard/vial.json`, compiled into the CLI).
- **remap** reads every listed key and writes only those that differ (`KC_NO` and `KC_TRNS` count as the same).
  A change whose old or new keycode is critical (layer keys and layer-taps `0x4000`–`0x5FFF`, `0x7000`–`0x7FFF`
  such as Bluetooth, USB and ANSI keys, Power `0x0066`, system power/sleep/wake `0x00A5`–`0x00A7`) needs a fresh
  chord: those go first, retried every 400 ms for up to 60 s, and their chord also unlocks Vial. Without critical
  changes, Vial is unlocked first (the chord, up to 60 s). Every key is read back after writing; keys that didn't
  stick are listed and the command fails (run it again to retry). The keyboard saves to EEPROM within a second.
- **reset-keymap** unlocks Vial (the chord) and sends VIA `0x0A`. Neither `firmware/` nor dmk implements VIA
  `0x06` (dynamic keymap reset). Known gap, from reading the code and not checked on hardware: `0x0A` is a
  critical write, which needs a chord of its own, and `reset-keymap` doesn't retry it, so it fails with
  `no VIA reply to 0x0A`. The refused request waits 15 s for the chord: hold A S D F, then run the command again
  within 10 s. With DIP SW1 ON (`firmware/`), it goes through at once.
