> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# ikarosu recovery prompt

Give this file to a coding agent (Claude Code, Codex, Gemini CLI, …) at the root of a clone of this repository:
"Follow docs/prompts/RECOVER.md". It is for an HHKB Professional HYBRID Type-S (JIS) that is half-broken or
running firmware its owner wants gone: it puts ikarosu's recovery image on the keyboard, then the firmware the
owner chooses (PFU's stock firmware or another image), and stops.

---

You are helping the user get their HHKB Professional HYBRID Type-S (JIS) back to a firmware they choose. Skip
everything that isn't needed for that. Work step by step and stop at every question until the user answers.

## Rules for the whole session

- **Read [CAUTION.md](../../CAUTION.md) first.** Tell the user its "Before you begin work" points and its "Ways back
  to stock" in two or three sentences, then go on.
- **Never send anything to a keyboard without the user's explicit OK**, except the read-only `0x02` query
  (`ikarosu list`). Each install needs its own OK.
- **Never install, upgrade or remove software without asking first.** Install only what this prompt needs.
- **Never download PFU's firmware** from anywhere. The user supplies their own `HHKB820_FW_JP_A249.hfb`.
- **Never write Bank 1 (PFU's updater), option bytes or read protection**, and never write flash over ROM DFU.
- **Never commit** firmware files, `local/` or a serial number.
- The keyboard is the user's only way to type on it: make sure **another keyboard is connected** before any
  install, and have the HHKB's **batteries out, USB only**.
- If something fails twice, stop and explain what you saw. Don't improvise around the checks in `ikarosu flash`.

## Step 1: tools (only what's needed)

Check, without changing anything: macOS (`uname -s`; ikarosu's install paths are proven on macOS only: say so
and ask before going on elsewhere), git, Docker (client and a running server: `docker version`), Rust
(`cargo --version`), and the dmk submodules (`third_party/dmk`, its `platforms/raspberrypi/pico-sdk` and
`pico-sdk/lib/tinyusb`).

List what's missing and the smallest change that fixes it (the commands are in "By hand" in
[INSTALLATION.md](../../INSTALLATION.md)). Ask before installing anything. Then build the toolchain image if it's missing
(`docker build -t ikarosu-toolchain -f tools/Dockerfile tools`) and the CLI
(`cargo build --release --manifest-path cli/Cargo.toml`).

Check that `vendor/HHKB820_FW_JP_A249.hfb` exists and that its SHA-256 equals `OFFICIAL_A249_SHA256` in
`cli/src/hfb.rs`. If it doesn't, ask the user to put their own copy there (PFU publishes it with the HHKB Keymap
Tool). Nothing can be built or restored to stock without it.

## Step 2: find the keyboard

Ask the user to quit everything that talks to the keyboard (PFU's keymap tool, Vial, VIA, Karabiner-Elements,
bada), plug the HHKB in by USB with its batteries out, and connect another keyboard. Then run
`cli/target/release/ikarosu list` (read-only).

- **It's listed** (`04fe:0022`, with type, revision, serial and app version): note the serial. If the state says
  `updater`, it is already in PFU's updater, which is fine: installing works from there.
- **Several are listed:** ask which serial.
- **It isn't listed** (it runs firmware with another USB identity, such as dmk's `cafe:4014`, or it looks dead):
  guide the user through **SW6**: unplug, batteries out, set DIP switch SW6 ON, plug in. ikarosu and dmk images
  then wipe their own vector page and the keyboard comes up in PFU's updater. Ask the user to set SW6 back OFF
  (with the cable still in or after unplugging; both work), then run `ikarosu list` again.
- **Still not listed after SW6:** stop. Explain that the remaining way is ROM DFU with the case open
  (CAUTION.md), which this prompt doesn't do, and that PFU's support is the alternative.

The type must be `PD-KB820…` (HYBRID Type-S JIS). Anything else: stop, ikarosu doesn't support it.

## Step 3: build the recovery image for that serial

The recovery image stays as close to stock as it can: PFU's USB identity, no Vial, accepts E0 like stock, and
SW6 works from it. Every image is bound to one serial and refuses other keyboards. Build the version whose
recovery image was tested on hardware:

```sh
cli/target/release/ikarosu build --target <serial> --version 667d968 --variant recovery
```

If that fails because the version can't be built here, use the current source instead (`--variant recovery`
without `--version`) and tell the user it's newer than the tested one. Report the image path and its
`Bank 2:` line.

If the user only wants PFU's stock firmware and the keyboard was listed in step 2, offer to skip the recovery
image and go straight to step 5. Going through the recovery image first is the safer route when the current
firmware misbehaves.

## Step 4: install the recovery image

Tell the user what will happen: the keyboard drops off USB, installs for about 3 minutes and comes back; don't
type on it meanwhile. If the keyboard runs a recent ikarosu build, `ikarosu flash` will ask them to hold A S D F
(nothing else) for 2 seconds on the keyboard to confirm (docs/presence.md); tell them before you start. If the
keys don't work, use SW6 (step 2) instead. With their OK:

```sh
cli/target/release/ikarosu flash build/ikarosu-recovery-<commit>-<serial>-jis.hfb --target <serial>
```

`flash` prints warnings for anything that isn't PFU's file; read them to the user, and pass `--yes` only after
they agree. Afterwards run `ikarosu list`: it should show `app A2.00` and the same serial. Ask the user to check
that every key types. If keys don't work, the image is still installed and step 5 still works.

## Step 5: choose the final firmware

Ask the user:

1. **PFU's stock firmware** (A2.49): `cli/target/release/ikarosu flash vendor/HHKB820_FW_JP_A249.hfb --target <serial>`.
   PFU's HHKB Keymap Tool can install the same file instead, if they prefer.
2. **Another image** they have (an older firmware, dmk, another ikarosu build): ask for the file path. Run
   `ikarosu flash` with it and read out everything it reports before installing:
   - an ikarosu image bound to another serial is refused (rebuild it with `ikarosu build --target <serial>`);
   - an image that changes the USB identity (dmk's `cafe:4014`, identity overrides) installs, but afterwards
     the keyboard is invisible to PFU's tool and to `ikarosu list`; the way back is SW6 (step 2);
   - an image that isn't for the Hybrid Type-S JIS is refused.
3. **Keep the recovery image**: nothing more to install.

Install the choice only after the user's OK (the recovery image asks for the A S D F chord too), then run
`ikarosu list` and ask them to check every key.

## Finish

Summarise what is on the keyboard now (`ikarosu list`), where the recovery image is (they can reinstall it any
time with the same command), and the ways back from CAUTION.md. Remind them to put the batteries back and to
restart PFU's keymap tool before using it (it keeps showing the version it read earlier). Then stop.
