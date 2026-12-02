> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# ikarosu setup prompt

Give this file to a coding agent (Claude Code, Codex, Gemini CLI, …) at the root of a clone of this repository:
"Follow docs/prompts/SETUP.md". It checks the machine, proposes what to install, and prepares a firmware
install. It does not install firmware on its own.

Only want a keyboard back to stock (or to another image)? Use [RECOVER.md](RECOVER.md) instead.

---

You are setting up ikarosu, custom firmware for the HHKB Professional HYBRID Type-S (JIS), on the user's
machine. Work step by step and stop at every question below until the user answers.

## Rules for the whole session

- **Read [CAUTION.md](../../CAUTION.md) first** and pass its "Before you begin work" warnings on to the user before
  doing anything else.
- **Never send anything to a keyboard without the user's explicit OK**: no flashing, vendor commands or Vial
  writes. The only thing you may send unasked is the read-only `0x02` query (`ikarosu list`, `tools/kbid.py`).
  This prompt ends before any install; installing needs a separate OK from the user.
- **Never install, upgrade, downgrade or remove software without the user choosing to** in step 2.
- **Never download PFU's firmware** from anywhere. The user supplies their own copy of `HHKB820_FW_JP_A249.hfb`.
- **Never commit** firmware files, dumps, `local/` or a keyboard's serial number. They stay on this machine.
- Report what you find plainly. If a check fails or you can't tell, say so; don't guess versions.

## Step 1: the operating system

Check the OS (`uname -s`; on macOS also `sw_vers` and `uname -m`).

- **macOS:** continue.
- **Anything else:** tell the user that ikarosu has been tested on macOS only. Building may work elsewhere, but
  installing firmware and every way back to stock have only been proven on macOS (the CLI, PFU's keymap tool
  for Mac, USB access from a Linux VM or WSL is untested). Ask whether they want to proceed anyway. Stop if they
  don't.

## Step 2: what is installed, and what needs to change

Check each item and record the version found (or "missing"). Don't change anything yet.

| What | Check | Needed for |
|---|---|---|
| Xcode Command Line Tools (macOS) | `xcode-select -p` | git, python3, rsync and patch on macOS |
| git | `git --version` | the source and its submodules |
| Python 3 | `python3 --version` | `scripts/build.sh` (unit header, packing the `.hfb`) and the tests; 3.9 or newer |
| rsync, patch, bash | `rsync --version`, `patch --version`, `bash --version` | `scripts/build.sh` |
| Docker | `docker version` (client **and** server) | the firmware toolchain image (`tools/Dockerfile`) |
| Rust | `cargo --version`, `rustc --version` | the `ikarosu` CLI (`cli/`) |
| uv (optional) | `uv --version` | `tools/kbid.py` and other Python helpers |
| Homebrew (macOS, optional) | `brew --version` | a convenient way to install the above |

Then check the repository itself:

- The main firmware's submodules are checked out: `firmware/third_party/FreeRTOS-Kernel` and
  `firmware/third_party/tinyusb`. For the recovery image only: `third_party/dmk`, and inside it
  `platforms/raspberrypi/pico-sdk` and `platforms/raspberrypi/pico-sdk/lib/tinyusb` (see "By hand" in
  [INSTALLATION.md](../../INSTALLATION.md) for the exact commands).
- `vendor/HHKB820_FW_JP_A249.hfb` exists and its SHA-256 equals `OFFICIAL_A249_SHA256` in `cli/src/hfb.rs`. If it
  is missing, the user has to place their own copy there (from PFU); nothing can be built without it (step 3).
- The toolchain image exists: `docker image inspect ikarosu-toolchain`.

Decide what has to change, and why:

- **Docker:** the server must answer (Docker Desktop, OrbStack or Colima running), and it must be able to mount
  the repository's folder (Docker Desktop shares `/Users` by default). If the client is so old that
  `docker build` fails on `tools/Dockerfile`, it needs an upgrade. A daemon that is installed but not running
  only needs starting, not reinstalling.
- **Rust:** whatever `cargo build --release --manifest-path cli/Cargo.toml` accepts. If it fails because the
  compiler is too old for a dependency, `rustup update` (or Homebrew's `rust`) is the change.
- **Python:** 3.9 or newer. macOS's own `python3` from the Command Line Tools is enough.
- Don't propose downgrades unless a check actually fails with the newer version; say which check.

Present the result as one list: each item, what was found, what you propose (install / upgrade / reinstall /
downgrade / start / nothing) and why. Then ask the user to choose:

1. **Install all**: everything the list proposes.
2. **Install only Docker and work inside it**: install or fix only Docker; build the firmware with
   `firmware/build.sh`, whose compiler runs in the toolchain image. Explain the trade-offs before they choose:
   - The `ikarosu` CLI isn't built (no Rust). Docker on macOS can't reach USB devices, so neither `ikarosu list`
     nor `ikarosu flash` runs inside the container.
   - Installing then goes through **PFU's HHKB Keymap Tool for Mac** (it installs ikarosu's `.hfb` like any
     firmware file; proven in docs/hardware-log.md), and the way back to stock is the same tool with the official file.
   - Reading the keyboard's serial (needed for every build) uses `tools/kbid.py` in a Python virtual environment
     inside `build/` (`python3 -m venv build/.venv && build/.venv/bin/pip install hidapi==0.14.0.post4`).
     Nothing outside the repository is installed.
   - `firmware/build.sh` (and `scripts/build.sh` for the recovery image) still need the host's bash, git and
     python3; `scripts/build.sh` also rsync and patch (the Command Line Tools).
3. **Abort**: change nothing and stop.

Carry out exactly what they chose. Afterwards, build the toolchain image if it is missing
(`docker build -t ikarosu-toolchain -f tools/Dockerfile tools`) and, unless they chose 2, the CLI
(`cargo build --release --manifest-path cli/Cargo.toml`). Re-run the checks and report the new state.

## Step 3: what's next

Ask the user to choose:

1. **Prepare a released version installation** (the newest `v<version>` tag; 1.0.0 now)
2. **Prepare the latest build installation**
3. **Brief me on how to start my own firmware**

### 1. Released version

1. Have the user plug in the HHKB by USB with its batteries out and quit anything that talks to it (PFU's
   keymap tool, Vial, Karabiner-Elements, bada). Make sure another keyboard is connected.
2. Read the serial (read-only): `cli/target/release/ikarosu list`, or `build/.venv/bin/python tools/kbid.py` in
   option 2. If several HHKBs are connected, ask which one.
3. The version is the newest `v<version>` tag (`git tag -l 'v*' --sort=-v:refname | head -1`), the same as
   `firmware/VERSION` on a released `main`.
4. Build it for that keyboard: `cli/target/release/ikarosu build --target <serial> --version <version>`.
   In option 2, do what `ikarosu build` does by hand ([docs/cli.md](../cli.md), section "build"): a local clone of
   that tag under `build/`, the FreeRTOS and TinyUSB submodules at its pins, a unit file (`type_number`,
   `revision`, `serial` from the `0x02` reply), then `IKAROSU_UNIT=<unit file> firmware/build.sh`.
5. Report the image's path and what installing will do, and give the exact install command
   (`ikarosu flash <image> --target <serial>`, or, in option 2, installing the file as firmware in PFU's keymap tool) and the
   way back to stock. **Don't run it.** Installing needs the user's explicit OK, as a separate step. Tell them
   that a keyboard already running a recent ikarosu build asks for confirmation on the keyboard during the
   install: hold A S D F (nothing else) for 2 seconds when `ikarosu flash` says so (docs/presence.md).

### 2. Latest build

The same as the released version, but from the newest commit on `main` (`git pull`, then
`ikarosu build --target <serial>` with no `--version`, which builds the working tree). Tell the user first:

- The latest commit may not have been tested on hardware yet. Released versions have
  ([docs/hardware-log.md](../hardware-log.md)).
- Install it only on a keyboard they can afford to have misbehave, with another keyboard at hand, and check
  every key afterwards.
- If the working tree has local changes, the image's file name says `-dirty`; ask before building it.

### 3. Brief: starting your own firmware

Read the files named here before you explain them, and keep the briefing short and concrete:

- **How the image is made:** the main firmware (1.0.0 on) is ikarosu's own code in `firmware/`
  ([firmware/README.md](../../firmware/README.md)), written from the behaviour specs in `docs/spec/`, with FreeRTOS
  and TinyUSB as submodules. `firmware/build.sh` compiles it in the toolchain image and packs the `.hfb`. The
  recovery image is still [dmk](https://github.com/aroum/dmk) (pinned in `third_party/dmk`) plus `patches/` and
  the modules in `recovery/keyboard/`, built by `scripts/build.sh` ([docs/recovery-image.md](../recovery-image.md)).
- **Where to change things:** the spec first (`docs/spec/`), then the module under `firmware/` (`scan/`, `keys/`,
  `usb/`, `vial/`, `hybrid/`, `platform/`). The default keymap and Vial's definition come from `recovery/keymap/`
  and `recovery/keyboard/vial.json`. Bump `firmware/VERSION` for a release.
- **Limits:** Bank 2 is 64 KiB and RAM 20 KiB: check the `Bank 2:` budget line of every build
  ([docs/optimization.md](../optimization.md)). ikarosu is HHKB Professional HYBRID only. Never write Bank 1 (PFU's
  updater), option bytes or read protection.
- **Testing:** host tests with `python3 firmware/tests/run_tests.py` (and `python3 recovery/tests/run_tests.py`
  after a recovery build); on hardware, one feature per install, checking every key each time, logged in
  [docs/hardware-log.md](../hardware-log.md). A version is released (tagged) only after that.
- **Testing without a keyboard:** [openhhkb](https://github.com/team-mirae/openhhkb)'s virtual keyboard tools
  let PFU's keymap tool, or anything else that talks HID, meet a fake HHKB, so protocol work can be tried before
  any real keyboard is touched:
  - [`tools/vhhkb`](https://github.com/team-mirae/openhhkb/tree/main/tools/vhhkb): a virtual HID keyboard inside a
    throwaway macOS VM (tart). Its setup turns SIP off **in the VM only**; never do that on the host Mac.
  - [`tools/responder`](https://github.com/team-mirae/openhhkb/tree/main/tools/responder): drives `vhhkb` from the
    host with a device profile and reply rules that reload while the tool is connected; logs every report.
  - [`tools/passthrough`](https://github.com/team-mirae/openhhkb/tree/main/tools/passthrough): lets a tool in the
    VM talk to the real keyboard on the host, logging everything, with writes and firmware installs blocked by
    default.
  - [`tools/hybrid-emu`](https://github.com/team-mirae/openhhkb/tree/main/tools/hybrid-emu): a full-system emulator
    that runs PFU's own firmware on a dump of a keyboard's EEPROM, to see what stock does.
  - ikarosu's own [`recovery/tests/vm/vm_tool_test.py`](../../recovery/tests/vm/vm_tool_test.py) uses `vhhkb` to
    serve ikarosu's vendor-channel code (`build/proto_cli`) to PFU's keymap tool in the VM, with ikarosu's USB
    descriptors.
  Read each tool's README before setting it up, and tell the user what the VM setup changes.
- **Upstream:** fixes from dmk (recovery image only) are tracked in [docs/upstream-sync.md](../upstream-sync.md),
  including the ones ikarosu deliberately doesn't follow.
- **Ways back:** [CAUTION.md](../../CAUTION.md), before their first experimental install.

End by asking what they want to build first.
