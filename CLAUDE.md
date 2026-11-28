# ikarosu: instructions for AI agents

Custom firmware for the HHKB Professional HYBRID Type-S (JIS), built on [dmk](https://github.com/aroum/dmk).
Open source (MIT) since 2026-11-28; developed by Mirae Research for its own goals.

**Read [CAUTION.md](CAUTION.md) first and warn the user before doing anything else.** It lists the ways back to
stock and the pitfalls already hit on real hardware. Tested on macOS only.

## Hardware rules

- **Never send anything to a keyboard without the user's OK**: no flashing, vendor commands, VIA/Vial writes or
  tide requests. Gated actions (E0, tide pairing, Vial writes) also need the user's A S D F chord on the keyboard
  ([docs/presence.md](docs/presence.md)): ask them to hold it; never ask for it unprompted. Read-only `0x02` (`ikarosu list`, `tools/kbid.py`) is fine.
- **Experimental firmware goes to the test keyboard only** ([docs/test-keyboard.md](docs/test-keyboard.md)):
  identify it by its PFU serial (`local/test-keyboard.json`, gitignored) and pass it with `--target`.
- **Production keyboards get stable builds only** ([docs/stable.md](docs/stable.md)): a unit file in `local/` with
  `"stable_only": true`. Build for one only with `ikarosu build --target <serial> --version <stable commit>`;
  `build` and `flash` refuse anything not in `docs/stable.json` (PFU's official file is always allowed). A
  commit becomes stable only after it passed every check on the test keyboard and is in the hardware log.
- **One feature (plus its hard dependencies) per flash.** After each, the user checks that every key registers
  and is calibrated. Log every install in [docs/hardware-log.md](docs/hardware-log.md).
- **Never** write Bank 1 (PFU's updater), option bytes or read protection, and never write over ROM DFU. ROM DFU
  is for read-only backups (`scripts/backup.sh`).
- Pause bada's tide link (move `~/Library/Application Support/bada/tide/ikarosu.json` away) while flashing, and
  restore it after.

## Repository

| Path | What |
|---|---|
| `third_party/dmk` | dmk submodule (pinned); never edited in place |
| `patches/` | our changes to dmk, applied at build time (`0007` = no automatic sleep, `0011` = size trim, etc.) |
| `recovery/keyboard/` | our modules: PFU vendor channel, calibration, presence chord, tide v2 (crypto), ANSI mode, Vial gate, USB identity |
| `recovery/keymap/` | default keymaps and the generators for them and for Vial's definition |
| `recovery/tests/run_tests.py` | host tests for the PFU protocol, tide and the built images |
| `scripts/build.sh` | builds `build/ikarosu-recovery-jis.hfb`; `IKAROSU_VARIANT=main` for the feature build |
| `cli/` | `ikarosu` CLI: `list`, `build`, `flash`, `reset-keymap` ([docs/cli.md](docs/cli.md)) |
| `tools/` | Python helpers (`kbid.py`, `tide.py` for tide v2, …) |
| `tide/ikarosu.json` | bada-tide translator for this firmware ([docs/tide.md](docs/tide.md)) |
| `docs/` | design notes, hardware log, calibration, USB identity, ANSI mode, stable builds |
| `docs/optimization.md` | flash/RAM savings done and the ranked candidates left |
| `docs/upstream-sync.md` | upstream dmk fixes we ported or departed from (read before bumping the dmk pin) |

Build and test (the tests need the recovery build to be the most recent one):

```sh
./scripts/build.sh && python3 recovery/tests/run_tests.py
IKAROSU_VARIANT=main ./scripts/build.sh
```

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
