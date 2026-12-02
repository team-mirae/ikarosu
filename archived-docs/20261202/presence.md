> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Physical presence: the A S D F chord

Anything that changes what the keyboard is or does, or who can talk to it privately, needs the user's hand on
the keyboard. No program on the computer can produce this, whatever its privileges.

**The chord:** hold **A, S, D and F** together, with **every other key released**, for **2 seconds**. One hand
reaches it, and normal typing never holds exactly those four keys for that long. If a program asks for the
chord when you didn't start anything that needs it, treat that as suspicious in itself.

The keys still type while held (`asdf` and their auto-repeat go to the focused window). Hold the chord in a
harmless place, such as the prompt that asked for it.

## What needs it

| Action | Without the chord | How it asks |
|---|---|---|
| **Installing firmware** (E0 on the PFU vendor channel; recovery and main builds) | E0 answers status 2 and waits | `ikarosu flash` prints the prompt and retries for 60 s. PFU's keymap tool reports a failed write: hold the chord, then click Write again within 10 s. |
| **bada-tide pairing and unpairing** (main build, [tide.md](tide.md)) | pairing answers status 5 and waits | the harness (bada, `tools/tide.py --pair`) prompts and retries |
| **Vial writes**: keymap, macros, combos, layout options, EEPROM reset, reboot (main build) | the write is ignored; Vial stays locked | the [remap app](../remap-app/README.md) and `ikarosu remap` / `reset-keymap` ask for it before sending. vial.rocks: Security → Unlock, or make an edit; when the blue LED blinks slowly, hold the chord. Vial unlocks at once (fast blink for 1.5 s) and stays unlocked for 10 minutes. |
| **Critical Vial writes**: a change whose old or new keycode reaches a hardware function (MO/TG/layer-tap keys and Fn; Bluetooth, USB, ANSI and system keycodes; Power, sleep), keymap/EEPROM reset, reboot | refused, even while Vial is unlocked | a fresh hold on every send: the remap app and `ikarosu remap` ask for it and retry; the keyboard then accepts critical writes for 10 s (the whole batch). A critical hold also unlocks Vial. |

**SW6** is physical already and needs no chord: it stays the way back when keys don't work.

## How it works

1. A gated request that arrives without a grant is **refused** and recorded as **pending** for 15 s. The blue
   LED blinks slowly (1 Hz).
2. While A S D F are held (and nothing else), the blue LED stays on. After 2 s the pending request is
   **granted** for 10 s, and the blue LED blinks fast.
3. The same request sent again within those 10 s is allowed, once. ikarosu's CLI and bada retry by themselves.
   Vial is the exception: the chord unlocks it at once, so a slow editor doesn't miss the window.

**Conflicts.** If a different request arrives while one is pending or granted, or a pairing request with a
different key, both are refused for 15 s and the orange LED blinks fast. A program can't slip its own request
under a chord you made for something else. At worst it blocks the action, and you notice.

**Vial** stays unlocked after the chord until 10 minutes pass without a write, until Vial's Lock, or until the
keyboard resets.

## Bypass switch (clean-room firmware)

In `firmware/`, DIP SW1 ON grants every chord request at once (docs/spec/dip.md). It is a service switch for a
keyboard on the bench, e.g. one whose matrix holds a key so the chord can never be held. The dmk-based builds
ignore SW1.

## What was removed with it (no state reporting beyond normal use)

- **`0xF0` diagnostics** (per-key raw sensor readings, the full 6 KB EEPROM): gone from every dmk-based build, and
  `tools/calib.py` with it. Both are back in `firmware/`, answered only while DIP SW5 is ON (spec/usb.md 7.5).
- **Vial's switch-matrix query** (which keys are down right now; Vial's matrix tester): refused.
- **dmk's VIA custom-value handler** (usevia.app menus: tuning, calibration UI, debug readouts, key/raw/travel
  strings, Bluetooth pairing over raw HID): not in the main build. Vial never showed these menus. Bluetooth
  pairing stays on the keyboard (Fn+Q, Fn+Ctrl+1–4).
- **Unauthenticated bada-tide (v1):** replaced by paired sessions with encrypted events (v2, [tide.md](tide.md)).

Code: `recovery/keyboard/modules/pfu/ikarosu_presence.c` (chord, grants, LEDs), `ikarosu_vial.c` (Vial gate,
`patches/0012`), `pfu_proto.c`/`pfu_usb.c` (E0), `ikarosu_tide.c` (pairing). Host tests:
`recovery/tests/run_tests.py` [11], [12].
