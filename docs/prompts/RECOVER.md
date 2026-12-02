# ikarosu recovery prompt

Give this file to a coding agent (Claude Code, Codex, Gemini CLI, …) at the root of a clone of this repository:
"Follow docs/prompts/RECOVER.md". It is for an HHKB Professional HYBRID Type-S (JIS) that is half-broken or
running firmware its owner wants gone: it puts ikarosu's recovery image on the keyboard, then the firmware the
owner chooses (PFU's stock firmware or another image), and stops. The steps behind it: [RECOVERY.md](../../RECOVERY.md).

---

You are helping the user get their HHKB Professional HYBRID Type-S (JIS) back to a firmware they choose. Skip
everything that isn't needed for that. Work step by step and stop at every question until the user answers.

## Rules for the whole session

- **Read [CAUTION.md](../../CAUTION.md) first.** Tell the user its "Before you begin work" points and its "Ways back
  to stock" in two or three sentences, then go on. Do its power checks before any install.
- **Never send anything to a keyboard without the user's explicit OK**, except the read-only `0x02` query
  (`ikarosu list`). Each install needs its own OK.
- **Never ask for the A S D F chord unprompted**; only when an install the user approved waits for it.
- **Never install, upgrade or remove software without asking first.** Install only what this prompt needs.
- **Never download PFU's firmware** from anywhere. The user supplies their own `HHKB820_FW_JP_A249.hfb`.
- **Never write Bank 1 (PFU's updater), option bytes or read protection**, and never write flash over ROM DFU.
- **Never commit** firmware files, `local/` or a serial number.
- The keyboard is the user's only way to type on it: make sure **another keyboard is connected** before any
  install, and have the HHKB's **batteries out, USB only**, straight into the computer if possible.
- If something fails twice, stop and explain what you saw. Don't improvise around the checks in `ikarosu flash`.

## Step 1: tools (only what's needed)

Check, without changing anything: macOS (`uname -s`; ikarosu's install paths are proven on macOS only: say so
and ask before going on elsewhere), git, Python 3, bash, rsync and patch (`scripts/build.sh` uses them), Docker
(client and a running server: `docker version`), Rust (`cargo --version`), and the dmk submodules: `third_party/dmk`,
and inside it `platforms/raspberrypi/pico-sdk` and its `lib/tinyusb` (`git submodule status` in each; a leading
`-` means not checked out).

List what's missing and the smallest change that fixes it (the commands are in "By hand" in
[INSTALLATION.md](../../INSTALLATION.md)). Ask before installing anything. Then build the toolchain image if it's
missing (`docker build -t ikarosu-toolchain -f tools/Dockerfile tools`) and the CLI
(`cargo build --release --manifest-path cli/Cargo.toml`, giving `cli/target/release/ikarosu`).

Check that `vendor/HHKB820_FW_JP_A249.hfb` exists and that its SHA-256 (`shasum -a 256`) equals
`OFFICIAL_A249_SHA256` in [`cli/src/hfb.rs`](../../cli/src/hfb.rs). If it doesn't, ask the user to put their own copy
there (PFU publishes it with the HHKB Keymap Tool). Nothing can be built or restored to stock without it.

## Step 2: find the keyboard

Ask the user to quit everything that talks to the keyboard (PFU's keymap tool, Vial, VIA, Karabiner-Elements,
bada; or pause bada's tide link by moving `~/Library/Application Support/bada/tide/ikarosu.json` away, and restore
it at the end), plug the HHKB in by USB with its batteries out, and connect another keyboard. Then run
`cli/target/release/ikarosu list` (read-only). It finds PFU's ID (`04fe:0022`), dmk's `cafe:4014`, and any ID an
identity-override build recorded in `local/identities.json`.

- **It's listed** with type, revision, serial and app version: note the serial. If the state says `updater`, it
  is already in PFU's updater, which is fine: installing works from there.
- **Several are listed:** ask which serial.
- **It isn't listed, or it's listed but doesn't answer `0x02`** (another USB identity, or it looks dead): guide
  the user through **SW6**: unplug, batteries out, set DIP switch SW6 ON, plug in. ikarosu and dmk images then
  wipe their own vector page and the keyboard comes up in PFU's updater. Ask the user to set SW6 back OFF (with
  the cable still in or after unplugging; both work), then run `ikarosu list` again.
- **Still not listed after SW6:** stop. Explain that the remaining way is ROM DFU with the case open
  ([docs/rom-dfu-backup.md](../rom-dfu-backup.md)), which is for read-only backups and which this prompt doesn't
  do, and that PFU's support is the alternative.

The type must start with `PD-KB820` (HYBRID Type-S JIS). Anything else: stop, ikarosu doesn't support it.

## Step 3: build the recovery image for that serial

The recovery image is dmk-based and stays as close to stock as it can: PFU's USB identity, no Vial, accepts E0
like stock, and SW6 works from it ([docs/recovery-image.md](../recovery-image.md)). Every image is bound to one
serial and refuses other keyboards. Build the version whose recovery image was tested on hardware:

```sh
cli/target/release/ikarosu build --target <serial> --version 667d968 --variant recovery
```

This clones that commit into `build/worktrees/` with its own dmk pin (fetched from the network if the local
submodule store doesn't have it) and builds it with that commit's `scripts/build.sh`. It leaves
`build/ikarosu-recovery-667d968ce67e-<serial>-jis.hfb` and prints its `Bank 2:` line. `667d968` predates the
presence chord, so this image takes E0 without it.

If that fails because the version can't be built here, use the current source instead (`--variant recovery`
without `--version`; file `build/ikarosu-recovery-<commit>-<serial>-jis.hfb`) and tell the user that it is newer
than the tested one and asks for the A S D F chord on E0.

If the user only wants PFU's stock firmware and the keyboard was listed in step 2, offer to skip the recovery
image and go straight to step 5. Going through the recovery image first is the safer route when the current
firmware misbehaves.

## Step 4: install the recovery image

Tell the user what will happen: the keyboard drops off USB, installs for about 3 minutes and comes back; don't
type on it meanwhile. If the keyboard runs an ikarosu build with the presence chord, `ikarosu flash` prints
`confirm on the keyboard` and waits up to 60 seconds: hold A S D F (nothing else) for 2 seconds
([docs/presence.md](../presence.md)). Tell them before you start. If the chord can't be held (a stuck key):
on a `firmware/` build (1.0.0 on), DIP SW1 ON grants it at once (set SW1 back OFF afterwards); otherwise use SW6
(step 2). With their OK:

```sh
cli/target/release/ikarosu flash build/ikarosu-recovery-<commit>-<serial>-jis.hfb --target <serial>
```

`flash` lists warnings for anything that isn't PFU's file and asks to type `yes`; read them to the user and pass
`--yes` only after they agree. Afterwards run `ikarosu list`: it should show `app A2.00` and the same serial. Ask
the user to check that every key types. If keys don't work, the image is still installed and step 5 still works.

## Step 5: choose the final firmware

Ask the user:

1. **PFU's stock firmware** (A2.49): `cli/target/release/ikarosu flash vendor/HHKB820_FW_JP_A249.hfb --target <serial>`.
   It installs without warnings. PFU's HHKB Keymap Tool can install the same file instead, if they prefer.
2. **Another image** they have (an ikarosu build, an older firmware, dmk): ask for the file path. Run
   `ikarosu flash` with it and read out everything it reports before installing. To check a file without a
   keyboard, `cli/target/release/ikarosu check <file>` runs the same container checks.
   - Refused: an ikarosu image bound to another serial, type or revision (rebuild it with
     `ikarosu build --target <serial>`, see [SETUP.md](SETUP.md)); a file that isn't a Hybrid Type-S JIS
     container or whose Bluetooth (nRF) section differs from the official A2.49.
   - Installs after warnings: an ikarosu build that presents another USB identity (afterwards PFU's tool can't
     see the keyboard; the way back is SW6), and an image that is neither the official file nor an ikarosu build
     (such as dmk with `cafe:4014`: `ikarosu list` still finds dmk's ID; for any other ID, SW6 is the way back).
3. **Keep the recovery image**: nothing more to install.

Install the choice only after the user's OK (the recovery image from `667d968` takes E0 at once; a newer one asks
for the chord), then run `ikarosu list` and ask them to check every key.

## Finish

Summarise what is on the keyboard now (`ikarosu list`), where the recovery image is (they can reinstall it any
time with the same command), and the ways back from CAUTION.md. Remind them to put the batteries back, restore
bada's tide link if it was paused, and restart PFU's keymap tool before using it (it keeps showing the version it
read earlier). Then stop.

History of this prompt: [archived-docs/20261202/prompts/RECOVER.md](../../archived-docs/20261202/prompts/RECOVER.md).
