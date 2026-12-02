# ikarosu: instructions for AI agents

Custom firmware for the HHKB Professional HYBRID Type-S (JIS). The main firmware (1.0.0 on, version in
`firmware/VERSION`, tags `v<version>`) is our own clean-room code in `firmware/`; the recovery image is still built
on [dmk](https://github.com/aroum/dmk).
Open source (MIT) since 2026-11-28; developed by Mirae Research for its own goals.

**Read [CAUTION.md](CAUTION.md) first and warn the user before doing anything else.** It lists the ways back to
stock and the pitfalls already hit on real hardware. Tested on macOS only.

## Hardware rules

- **Never send anything to a keyboard without the user's OK**: no flashing, vendor commands, VIA/Vial writes or
  tide requests. Gated actions (E0, tide pairing, Vial writes) also need the user's A S D F chord on the keyboard
  ([docs/presence.md](docs/presence.md)): ask them to hold it; never ask for it unprompted. Read-only `0x02` (`ikarosu list`, `tools/kbid.py`) is fine.
- Commands that write take the keyboard's PFU serial with `--target`; unit files are in `local/` (gitignored).
  There are no test/production rules any more (dropped 2026-12-01): any build may go to any of the user's
  keyboards with their OK.
- **One feature (plus its hard dependencies) per flash.** After each, the user checks that every key registers
  and is calibrated. Log every install in [docs/hardware-log.md](docs/hardware-log.md).
- **Never** write Bank 1 (PFU's updater), option bytes or read protection, and never write over ROM DFU. ROM DFU
  is for read-only backups (`scripts/backup.sh`).
- Pause bada's tide link (move `~/Library/Application Support/bada/tide/ikarosu.json` away) while flashing, and
  restore it after.

## Repository

| Path | What |
|---|---|
| `firmware/` | the main firmware (clean room; [firmware/README.md](firmware/README.md)), overview in [docs/spec/README.md](docs/spec/README.md), detailed specs archived in `archived-docs/20261202/spec/`; `firmware/build.sh`, `firmware/tests/run_tests.py` |
| `third_party/dmk` | dmk submodule (pinned; recovery image only); never edited in place |
| `patches/` | our changes to dmk, applied at build time (`0007` = no automatic sleep, `0011` = size trim, etc.) |
| `recovery/keyboard/` | our modules: PFU vendor channel, calibration, presence chord, tide v2 (crypto), ANSI mode, Vial gate, USB identity |
| `recovery/keymap/` | default keymaps and the generators for them and for Vial's definition |
| `recovery/tests/run_tests.py` | host tests for the PFU protocol, tide and the built images |
| `scripts/build.sh` | builds the dmk-based recovery image, `build/ikarosu-recovery-jis.hfb` (`IKAROSU_VARIANT=main`: the old dmk feature build) |
| `cli/` | `ikarosu` CLI: `list`, `build` (main from `firmware/`, recovery from dmk), `flash`, `remap`, `reset-keymap` ([docs/cli.md](docs/cli.md)) |
| `tools/` | Python helpers (`kbid.py`, `tide.py` for tide v2, …) |
| `tide/ikarosu.json` | bada-tide translator for this firmware ([docs/tide.md](docs/tide.md)) |
| `docs/` | current docs only (those linked from root files) plus the hardware log; older docs are in `archived-docs/` |
| `archived-docs/20261202/` | snapshot of `docs/` on 2026-12-02, each text file under a fixed `> [!CAUTION]` / `> **ARCHIVED** - …` header ([archived-docs/README.md](archived-docs/README.md)) |
| `docs/optimization.md` | flash/RAM savings done and the ranked candidates left |
| `docs/upstream-sync.md` | upstream dmk fixes we ported or departed from (read before bumping the dmk pin) |

Build and test:

```sh
python3 firmware/tests/run_tests.py                            # main firmware host tests
IKAROSU_UNIT=local/<unit>.json firmware/build.sh               # main firmware, bound to one keyboard
./scripts/build.sh && python3 recovery/tests/run_tests.py      # recovery image (dmk); tests need it built last
```

Releases: bump `firmware/VERSION`, commit, tag `v<version>`; the PFU keymap tool's splash shows the version.

Build policy (2026-12-02, [docs/stable.md](docs/stable.md)): official builds, 1.0.0 on, are the clean-room `firmware/` only;
the dmk-based feature build is not official. The recovery image stays dmk-based unless a hardware cause (e.g. a new
revision of the HHKB under the same SKU) would push it over the RAM or ROM limit. Host-side support for dmk-based
builds (remap app, CLI, tools) continues unless it causes a critical security issue.

Bank 2 is 64 KiB and RAM 20 KiB (2 KiB stack reserve): check the `Bank 2:` budget line of every build and
[docs/optimization.md](docs/optimization.md) before adding features. ikarosu is HHKB Professional HYBRID only.

## Never commit

Vendor firmware (`*.hfb`, `vendor/`), flash or EEPROM dumps, `local/`, a keyboard's serial number, `.env` files.

## Other repositories

- Never open PRs, issues or comments on other people's repositories (dmk upstream included). The user reports
  upstream. Work for upstream goes on branches of `team-mirae/dmk`.
- [openhhkb](https://github.com/team-mirae/openhhkb) is a separate public project: don't mention ikarosu or Mirae
  there.
- bada (`team-mirae/bada`) has its own CLAUDE.md; follow it when working there.
