# ikarosu CLI

Installs ikarosu builds and reinstalls stock firmware on the HHKB Professional HYBRID Type-S JIS, without the
official HHKB Keymap Tool. Remapping is done through VIA, not here.

```sh
cargo build --release --manifest-path cli/Cargo.toml     # -> cli/target/release/ikarosu
```

| Command | What it does |
|---|---|
| `ikarosu list` | Lists connected HHKB Hybrids: type, revision, **serial**, versions, application/updater. Read-only (sends only `0x02`). |
| `ikarosu recover --target <serial> [--official <file>]` | Reinstalls PFU's official A2.49. The file must match its SHA-256 (`vendor/HHKB820_FW_JP_A249.hfb` by default). |
| `ikarosu flash <file> --target <serial> [--ignore-warnings] [--official <file>]` | Installs a `.hfb`: an ikarosu build or the official firmware. |
| `ikarosu reset-keymap --target <serial>` | Resets the VIA-stored keymap (VIA command `0x06`). Refuses on firmware without VIA (stock, the recovery image). |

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

**Warnings** (need `--ignore-warnings`):
- the build presents another USB identity (manifest flag; [usb-identity.md](usb-identity.md)): the official
  tool won't see the keyboard and the way back is SW6;
- neither the official A2.49 nor an ikarosu build;
- the official file isn't available to compare the nRF section.

ikarosu builds carry a manifest in Bank 2 (`ikarosu_manifest` in `pfu_usb.c`: bound type, revision, serial,
presented VID:PID, country code, override flag), which is what these checks read.

## The update

The same frames as the official tool (openhhkb captures) and dmk's hardware-verified flasher:
`E0` (skipped if PFU's updater is already running, e.g. after SW6), wait for the keyboard to come back with the
same serial, `E1` (size + outer CRC), `E2` × 4,960 (57 bytes each, block number LE16), `E3`, then wait for the
restart and print the new versions.

**Status:** checks tested on files and against the real keyboard read-only. The write path has not run on
hardware yet. If it stops half-way, Bank 1 (PFU's updater) is untouched and the official tool can still install
A2.49.
