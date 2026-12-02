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
  doing anything else. Do its power checks before any install.
- **Never send anything to a keyboard without the user's explicit OK**: no flashing, vendor commands or Vial
  writes. The only thing you may send unasked is the read-only `0x02` query (`ikarosu list`, `tools/kbid.py`).
  This prompt ends before any install; installing needs a separate OK from the user.
- **Never ask for the A S D F chord unprompted.** Ask the user to hold it only when a command they approved waits
  for it ([docs/presence.md](../presence.md)).
- **Never install, upgrade, downgrade or remove software without the user choosing to** in step 2.
- **Never download PFU's firmware** from anywhere. The user supplies their own copy of `HHKB820_FW_JP_A249.hfb`.
- **Never commit** firmware files, dumps, `local/` or a keyboard's serial number. They stay on this machine.
- Report what you find plainly. If a check fails or you can't tell, say so; don't guess versions.

## Step 1: the operating system

Check the OS (`uname -s`; on macOS also `sw_vers` and `uname -m`).

- **macOS:** continue.
- **Anything else:** tell the user that ikarosu has been tested on macOS only. Building may work elsewhere, but
  installing firmware and every way back to stock have only been proven on macOS (the CLI and PFU's keymap tool
  for Mac; USB access from a Linux VM or WSL is untested). Ask whether they want to proceed anyway. Stop if they
  don't.

## Step 2: what is installed, and what needs to change

Check each item and record the version found (or "missing"). Don't change anything yet.

| What | Check | Needed for |
|---|---|---|
| Xcode Command Line Tools (macOS) | `xcode-select -p` | git, python3, rsync, patch and a C compiler on macOS |
| git | `git --version` | the source and its submodules |
| Python 3 | `python3 --version` | `firmware/build.sh` (unit file, packing the `.hfb`) and the host tests |
| bash | `bash --version` | `firmware/build.sh`, `scripts/build.sh` |
| rsync, patch | `rsync --version`, `patch --version` | `scripts/build.sh` (recovery image only) |
| Docker | `docker version` (client **and** server) | the firmware toolchain image (`tools/Dockerfile`) |
| Rust | `cargo --version`, `rustc --version` | the `ikarosu` CLI (`cli/`) |
| uv (optional) | `uv --version` | `tools/kbid.py` and other Python helpers |
| Homebrew (macOS, optional) | `brew --version` | a convenient way to install the above |

Then check the repository itself:

- The firmware's submodules are checked out: `firmware/third_party/FreeRTOS-Kernel` and
  `firmware/third_party/tinyusb` (`git submodule status`; a leading `-` means not checked out). The dmk submodules
  (`third_party/dmk`, and inside it `platforms/raspberrypi/pico-sdk` and its `lib/tinyusb`) are needed only for
  the recovery image. The commands are in "By hand" in [INSTALLATION.md](../../INSTALLATION.md).
- `vendor/HHKB820_FW_JP_A249.hfb` exists and its SHA-256 (`shasum -a 256`) equals `OFFICIAL_A249_SHA256` in
  [`cli/src/hfb.rs`](../../cli/src/hfb.rs). If it is missing, the user has to place their own copy there (PFU
  publishes it with the HHKB Keymap Tool). Without it the build packs no `.hfb`, and there is no way back to stock.
- The toolchain image exists: `docker image inspect ikarosu-toolchain`.

Decide what has to change, and why:

- **Docker:** the server must answer (Docker Desktop, OrbStack or Colima running), and it must be able to mount
  the repository's folder (Docker Desktop shares `/Users` by default). If `docker build` fails on
  `tools/Dockerfile` because the client is too old, it needs an upgrade. A daemon that is installed but not
  running only needs starting, not reinstalling.
- **Rust:** whatever `cargo build --release --manifest-path cli/Cargo.toml` accepts. If it fails because the
  compiler is too old for a dependency, `rustup update` (or Homebrew's `rust`) is the change.
- **Python:** macOS's own `python3` from the Command Line Tools is enough.
- Don't propose downgrades unless a check actually fails with the newer version; say which check.

Present the result as one list: each item, what was found, what you propose (install / upgrade / reinstall /
downgrade / start / nothing) and why. Then ask the user to choose:

1. **Install all**: everything the list proposes.
2. **Install only Docker and work inside it**: install or fix only Docker; build the firmware with
   `firmware/build.sh`, whose compiler runs in the toolchain image. Explain the trade-offs before they choose:
   - The `ikarosu` CLI isn't built (no Rust). Docker on macOS can't reach USB devices, so neither `ikarosu list`
     nor `ikarosu flash` runs inside the container.
   - Installing then goes through **PFU's HHKB Keymap Tool for Mac**, which installs an ikarosu `.hfb` like any
     firmware file, and the way back to stock is the same tool with the official file. With the presence chord,
     the tool's first Write fails: the user holds A S D F for 2 seconds, then clicks Write again within 10 seconds.
   - Reading the keyboard's serial (needed for every build) uses `tools/kbid.py` in a Python virtual environment
     inside `build/` (`python3 -m venv build/.venv && build/.venv/bin/pip install hidapi==0.14.0.post4`).
     Nothing outside the repository is installed.
   - `firmware/build.sh` still needs the host's bash, git and python3 (the Command Line Tools).
3. **Abort**: change nothing and stop.

Carry out exactly what they chose. Afterwards, build the toolchain image if it is missing
(`docker build -t ikarosu-toolchain -f tools/Dockerfile tools`) and, unless they chose 2, the CLI
(`cargo build --release --manifest-path cli/Cargo.toml`, giving `cli/target/release/ikarosu`). Re-run the checks
and report the new state.

## Step 3: what's next

Ask the user to choose:

1. **Prepare a released version installation** (the newest `v<version>` tag)
2. **Prepare the latest build installation**
3. **Brief me on how to start my own firmware**

The official build is the clean-room firmware in `firmware/`, from 1.0.0 on. Both 1 and 2 build it.

### 1. Released version

1. Have the user plug in the HHKB by USB with its batteries out and quit anything that talks to it (PFU's
   keymap tool, Vial, VIA, Karabiner-Elements, bada). Make sure another keyboard is connected.
2. Read the serial (read-only): `cli/target/release/ikarosu list`, or `build/.venv/bin/python tools/kbid.py` in
   option 2. The type must start with `PD-KB820`. If several HHKBs are connected, ask which one.
3. The version is the newest tag: `git tag -l 'v*' --sort=-v:refname | head -1` (`v1.0.0` now).
4. Build it for that keyboard: `cli/target/release/ikarosu build --target <serial> --version <version>`. It
   clones that version into `build/worktrees/`, builds it with `firmware/build.sh`, checks that the image is
   bound to this keyboard and passes `flash`'s container checks, prints its `Bank 2:` line and leaves
   `build/ikarosu-main-<version>-<commit>-<serial>-jis.hfb` (`<commit>` is 12 hex digits). Details:
   [docs/cli.md](../cli.md).

   In option 2, do the same by hand:
   - Write a unit file `local/<name>.json` with `type_number`, `revision` and `serial` from `kbid.py`'s output.
   - If the checkout is at the tag with no changes (`git describe --exact-match --tags` prints it and
     `git status --porcelain --untracked-files=no` prints nothing), build in place. Otherwise clone the tag
     locally (`git clone --local . build/<version> && git -C build/<version> checkout v<version>`), check out
     its two `firmware/third_party` submodules at its pins, and link `vendor/` into the clone.
   - `IKAROSU_UNIT=$PWD/local/<name>.json <checkout>/firmware/build.sh`. The image is
     `<checkout>/firmware/build/ikarosu-fw-main-<type>-bound.hfb`; report the `Bank 2:` line the build printed.
5. Report the image's path and what installing will do, and give the exact install command and the way back to
   stock. **Don't run it.** Installing needs the user's explicit OK, as a separate step. Tell them:
   - The command: `cli/target/release/ikarosu flash <image> --target <serial>` (it lists warnings, such as "not
     PFU's official firmware", and asks to type `yes`), or in option 2 installing the file as firmware in PFU's
     keymap tool.
   - The keyboard drops off USB, installs for about 3 minutes and comes back as `app A2.00` with the same serial.
     Don't type on it meanwhile.
   - A keyboard already running an ikarosu build with the presence chord asks for it: hold A S D F (nothing
     else) for 2 seconds when `ikarosu flash` prints `confirm on the keyboard`. Stock A2.49 doesn't ask.
   - If bada is installed, pause its tide link during the install (quit bada, or move
     `~/Library/Application Support/bada/tide/ikarosu.json` away) and restore it after.
   - Afterwards, check that every key registers, and restart PFU's keymap tool before using it again. Editing the
     keymap: "Editing the keymap" in [INSTALLATION.md](../../INSTALLATION.md).
   - The way back: [RECOVERY.md](../../RECOVERY.md) (the official file with `ikarosu flash` or PFU's tool, or SW6).

### 2. Latest build

The same as the released version, but from the newest commit on `main` (`git pull`, then
`ikarosu build --target <serial>` with no `--version`, which builds the working tree in place). The file name then
carries `firmware/VERSION` and the current commit, plus `-dirty` if tracked files have changes; ask before
building a dirty tree. Tell the user first:

- The latest commit may not have been tested on hardware yet. Released versions have been
  ([docs/hardware-log.md](../hardware-log.md)).
- Install it only on a keyboard they can afford to have misbehave, with another keyboard at hand, and check
  every key afterwards.

### 3. Brief: starting your own firmware

Read the files named here before you explain them, and keep the briefing short and concrete:

- **Which builds are official** (the project's decision of 2026-12-02):
  - The official build, from 1.0.0 on (`firmware/VERSION`, tags `v<version>`), is ikarosu's own clean-room code
    in `firmware/` ([firmware/README.md](../../firmware/README.md)), with FreeRTOS and TinyUSB as submodules. It
    drops the dmk-based ancestry: the old dmk-based main build (`IKAROSU_VARIANT=main scripts/build.sh`) is no
    longer an official build.
  - The recovery image stays dmk-based ([dmk](https://github.com/aroum/dmk) pinned in `third_party/dmk`, plus
    `patches/` and `recovery/`, built by `scripts/build.sh`; [docs/recovery-image.md](../recovery-image.md)),
    unless a hardware cause forces a change, such as a new revision of the HHKB under the same SKU that would
    push it over the RAM or ROM (Bank 2) limit.
  - Host-side support for dmk-based builds (the remap app, the `ikarosu` CLI, `tools/`) continues, unless it
    causes a critical security issue.
- **How the image is made:** `firmware/build.sh` compiles `firmware/` in the toolchain image and, with a unit file
  (`IKAROSU_UNIT`) and `vendor/HHKB820_FW_JP_A249.hfb`, packs a `.hfb` bound to one keyboard
  (`firmware/tools/pack_hfb.py`). Without a unit file it builds an unbound `.bin` only, which `ikarosu flash`
  refuses.
- **Where to change things:** the behaviour specs the firmware was written from are archived in
  [archived-docs/20261202/spec/](../../archived-docs/20261202/spec/README.md); the code wins where they disagree.
  The modules are `platform/`, `core/`, `scan/`, `keys/`, `usb/`, `vial/` and `hybrid/` under `firmware/`. The
  default keymap comes from `recovery/keymap/main-keymap.json` (`firmware/keys/gen_default_keymap.py` writes
  `keymap_default.h`) and Vial's definition from `recovery/keyboard/vial.json`
  (`firmware/vial/gen_vial_definition.py`); run the generator after changing either. Bump `firmware/VERSION`
  for a release; the PFU keymap tool's splash shows it.
- **Limits:** Bank 2 is 64 KiB and RAM 20 KiB (2 KiB reserved for the stack); the linker script refuses more.
  Check the `Bank 2:` budget line of every build ([docs/optimization.md](../optimization.md)). ikarosu is HHKB
  Professional HYBRID only. Never write Bank 1 (PFU's updater), option bytes or read protection.
- **Testing:** host tests with `python3 firmware/tests/run_tests.py` (some checks need a build first); for the
  recovery image, `./scripts/build.sh && python3 recovery/tests/run_tests.py`. On hardware: one feature per
  install, checking every key each time, logged in [docs/hardware-log.md](../hardware-log.md). A version is
  released (tagged) only after that. DIP SW1 ON makes `firmware/` builds grant the presence chord at once
  ([docs/presence.md](../presence.md)), for a bench keyboard whose chord can't be held; dmk-based builds ignore
  SW1.
- **Testing without a keyboard:** [openhhkb](https://github.com/team-mirae/openhhkb)'s `tools/vhhkb` is a
  virtual HID keyboard inside a throwaway macOS VM (tart), so PFU's keymap tool can meet a fake HHKB. Its setup
  turns SIP off **in the VM only**; never do that on the host Mac. ikarosu's
  [`recovery/tests/vm/vm_tool_test.py`](../../recovery/tests/vm/vm_tool_test.py) uses it to serve the recovery
  image's vendor-channel code (`build/proto_cli`) to PFU's keymap tool in the VM. Read openhhkb's READMEs before
  setting anything up, and tell the user what the VM setup changes.
- **Upstream:** dmk fixes concern the recovery image only; they are tracked in
  [docs/upstream-sync.md](../upstream-sync.md), including the ones ikarosu deliberately doesn't follow.
- **Ways back:** [CAUTION.md](../../CAUTION.md) and [RECOVERY.md](../../RECOVERY.md), before their first
  experimental install.

History of this prompt: [archived-docs/20261202/prompts/SETUP.md](../../archived-docs/20261202/prompts/SETUP.md).

End by asking what they want to build first.
