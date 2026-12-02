# Recovery

How to get an HHKB Professional HYBRID Type-S (JIS) back to PFU's stock firmware, or to another image, from
ikarosu, a half-broken build or anything else. The quick way is the agent prompt in the [README](README.md); this
page has the details behind it. [CAUTION.md](CAUTION.md) has the pitfalls we hit on real hardware.

## With a coding agent

Paste this into Claude Code, Codex, Gemini CLI or similar:

```text
Clone https://github.com/team-mirae/ikarosu if it isn't cloned yet, then follow docs/prompts/RECOVER.md in it.
```

It finds the keyboard (guiding you through SW6 if needed), installs the recovery image, then the firmware you
choose, and asks before every install ([docs/prompts/RECOVER.md](docs/prompts/RECOVER.md)).

## Before you start

- Have **another keyboard** connected.
- Take the HHKB's **batteries out** and connect it **by USB**, straight into the computer if you can.
- Quit everything that talks to the keyboard: PFU's keymap tool, Vial, VIA, Karabiner-Elements, bada.
- Have your own copy of PFU's official file, `HHKB820_FW_JP_A249.hfb`, in `vendor/`. ikarosu never ships it.
- For the CLI commands below, set up the source, toolchain and CLI as in [INSTALLATION.md](INSTALLATION.md)
  ("By hand", step 1).

## Ways back to stock

In order of preference.

### 1. Install the official file (E0)

From a keyboard that is listed by `cli/target/release/ikarosu list`, running ikarosu, the recovery image or stock:

```sh
cli/target/release/ikarosu flash vendor/HHKB820_FW_JP_A249.hfb --target <serial>
```

Or install the same file with PFU's HHKB Keymap Tool. ikarosu builds keep PFU's identity and accept the install
once you confirm it on the keyboard: hold **A S D F** (nothing else) for 2 seconds ([docs/presence.md](docs/presence.md)).
`ikarosu flash` asks and waits. In PFU's tool the first Write fails: hold the chord, then click Write again within
10 seconds. Restart PFU's tool after every install; it keeps showing the version it read before.

### 2. SW6

When the keyboard isn't listed (another USB identity, such as dmk's `cafe:4014`) or looks dead:

1. Unplug it and take the batteries out.
2. Set DIP switch SW6 ON and plug it in. ikarosu and dmk images wipe their own vector page, and the keyboard comes
   up in PFU's updater.
3. Set SW6 back OFF (with the cable in or after unplugging; both work).
4. Install the official file as in 1. `ikarosu list` shows the state as `updater`, which is fine.

### 3. ROM DFU (case open)

Bridge R6's right pad and R85's right pad (R85 is an empty footprint) while plugging in. Step by step with photos:
[docs/rom-dfu-backup.md](docs/rom-dfu-backup.md). This is for read-only backups; never write flash or option
bytes this way unless you know exactly what you are restoring. If SW6 doesn't bring the keyboard back, PFU's
support is the alternative.

## The recovery image

The recovery image is a minimal firmware that stays as close to stock as it can: PFU's USB identity, no Vial,
accepts E0 like stock, and SW6 works from it. It is built on [dmk](https://github.com/aroum/dmk)
([CREDITS_RECOVERY.md](CREDITS_RECOVERY.md)). Like the main build, it reports itself as version `A2.00` of the
stock firmware, so that the PFU keymap tool or [openhhkb](https://github.com/team-mirae/openhhkb)-style utilities
can flash it back to stock, or to another compatible image. Most features are disabled; for normal use, use the
main build. Design notes: [docs/recovery-image.md](docs/recovery-image.md).

Going through the recovery image first is the safer route when the current firmware misbehaves. Build the
version whose recovery image was tested on hardware, for your keyboard's serial:

```sh
cli/target/release/ikarosu build --target <serial> --version 667d968 --variant recovery
```

Then install it:

```sh
cli/target/release/ikarosu flash build/ikarosu-recovery-<commit>-<serial>-jis.hfb --target <serial>
```

The keyboard drops off USB, installs for about 3 minutes, and comes back as `app A2.00` with the same serial. From
there, install the official file (way 1), another image, or keep the recovery image. `ikarosu flash` refuses an
ikarosu image bound to another serial and an image that isn't for the Hybrid Type-S JIS. An image that changes the
USB identity installs, but afterwards the keyboard is invisible to PFU's tool and to `ikarosu list`; the way back
is SW6.

After any install, check that every key types, then put the batteries back.
