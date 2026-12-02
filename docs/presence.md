# Physical presence: the A S D F chord

Anything that changes what the keyboard is or does, or who can talk to it privately, needs the user's hand on the
keyboard. No program on the computer can produce this, whatever its privileges.

**The chord:** hold **A, S, D and F** together, with **every other key released**, for **2 seconds**. One hand
reaches it, and normal typing never holds exactly those four keys for that long. If a program asks for the chord
when you didn't start anything that needs it, treat that as suspicious in itself.

The keys still type while held (`asdf` and their auto-repeat go to the focused window). Hold the chord somewhere
harmless, such as the prompt that asked for it.

## What needs it

| Action | Builds | Without the chord | How it asks |
|---|---|---|---|
| **Installing firmware** (E0 on the PFU vendor channel) | every ikarosu build: main and recovery | E0 answers status 2 and waits | `ikarosu flash` prints the prompt and resends E0 for up to 60 s ([cli.md](cli.md)). PFU's Keymap Tool doesn't retry: hold the chord, then start its write again within 10 s. |
| **bada-tide pairing, and unpairing all** | main | answers status 5 and waits | the harness (bada, `tools/tide.py`) prompts and retries ([tide.md](tide.md)). Unpairing one computer is authenticated by its key instead and needs no chord. |
| **Vial writes**: keymap, macros, combos, settings | main | the write is refused; Vial stays locked | the [remap app](../remap-app/README.md) and `ikarosu remap` / `reset-keymap` ask for it. In vial.rocks: Security → Unlock, or make an edit; when the blue LED blinks slowly, hold the chord. Vial unlocks at once. |
| **Critical Vial writes**: a key whose old or new keycode reaches a hardware function (layer keys and layer-taps, Fn; Bluetooth, USB, ANSI and other custom keycodes; Power, system power/sleep/wake), keymap or EEPROM reset, reboot | main | refused, even while Vial is unlocked | a fresh chord for every send: the remap app and `ikarosu remap` ask for it and retry. After the chord, critical writes are accepted for 10 s (the whole batch). A critical chord also unlocks Vial. |

**SW6** is physical already and needs no chord: it stays the way back when keys don't work
([RECOVERY.md](../RECOVERY.md)).

## How it works

1. A gated request that arrives without a grant is **refused** and recorded as **pending** for 15 s. The blue LED
   blinks slowly (1 Hz).
2. While exactly A S D F are held, the blue LED stays on. After 2 s the pending request is **granted** for 10 s and
   the blue LED blinks fast (2 Hz). One hold confirms one request; release and hold again for the next.
3. The same request sent again within those 10 s is allowed, once. The CLI and bada retry by themselves. Vial is
   the exception: the chord unlocks it at once (the blue LED blinks fast for 1.5 s), so a slow editor doesn't miss
   the window.

**Conflicts.** If a different request arrives while one is pending or granted (a pairing request with a different
key counts as different), both are refused for 15 s and the orange LED blinks fast. A program can't slip its own
request under a chord you made for something else; at worst it blocks the action, and you notice.

**Vial** stays unlocked until 10 minutes pass without a write, until Vial's Lock, or until the keyboard resets.
Vial's unlock status lists A S D F as the unlock keys.

**LEDs.** Hybrid's own patterns (battery, Bluetooth pairing) take precedence over the presence patterns, and these
over the configured LED modes; the conflict blink also overrides ANSI mode's orange blink
(`firmware/keys/indicators.c`).

## Bypass switch (`firmware/` only)

With DIP SW1 ON, the clean-room firmware grants every chord request at once, as if the chord had just been held.
SW1 is read at each request, so flipping it needs no replug. It is a service switch for a keyboard on the bench,
e.g. one whose matrix holds a key so the chord can never be held. **Check SW1 before relying on the chord:** the
test keyboard has run with SW1 ON (see [hardware-log.md](hardware-log.md)), and with SW1 ON nothing asks for the
chord. The dmk-based recovery image ignores SW1. DIP switch details:
[archived-docs/20261202/spec/dip.md](../archived-docs/20261202/spec/dip.md).

## What the keyboard doesn't report

Beyond normal use, the keyboard tells the computer little about its state:

- **`0xF0` diagnostics** (per-key readings, counters, the calibration EEPROM; used by `tools/calib.py`): answered
  by `firmware/` only while DIP SW5 is ON. With SW5 OFF it is an unknown command, as on stock. The dmk-based
  recovery image doesn't have it.
- **Vial's switch-matrix query** (which keys are down right now; Vial's matrix tester): refused.
- **VIA custom values** (usevia.app menus for tuning, calibration and Bluetooth pairing): not offered. Bluetooth
  pairing stays on the keyboard (Fn+Q, Fn+Ctrl+1–4).
- **bada-tide** gives key events only to a paired, authenticated harness, encrypted ([tide.md](tide.md)).

## Code and tests

- `firmware/`: [`keys/presence.c`](../firmware/keys/presence.c) (chord, grants, conflicts; constants in
  `presence.h`), [`keys/key_task.c`](../firmware/keys/key_task.c) (glue, SW1),
  [`vial/vial_gate.c`](../firmware/vial/vial_gate.c) (Vial gate, critical writes), [`usb/pfu_channel.c`](../firmware/usb/pfu_channel.c) (E0, pairing),
  [`keys/indicators.c`](../firmware/keys/indicators.c) (LEDs). Host tests: `firmware/tests/test_kuv.py` [E] runs
  `recovery/tests`' presence checks on `firmware/keys/presence.c`.
- Recovery image (dmk-based): `recovery/keyboard/modules/pfu/ikarosu_presence.c` and `pfu_usb.c` (E0). Host
  tests: `recovery/tests/run_tests.py` [11]. The dmk-based main build also had `ikarosu_vial.c`
  (`patches/0012`) and `ikarosu_tide.c`; the host tools still support it.
