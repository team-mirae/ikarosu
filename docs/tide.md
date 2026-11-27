# bada-tide: the ikarosu side

bada-tide lets a bada harness talk to the keyboard directly. The spec, its translator format and the
generic harness side will live in bada; this page is the keyboard side ikarosu implements, and what
its translator will describe. Main build only (`IKAROSU_TIDE`); the recovery image has none of it.

## Rules

- **Stateless.** Nothing tide sends is stored: no flash or EEPROM write, no pairing. Everything is in
  RAM and is gone after an unplug, a power cycle or a reset.
- **A lease, not a switch.** `hello` starts a 3 s lease; every `state` renews it. A harness sends
  `state` at least once a second and on every change. If it stops (crash, quit, unplug) the lease runs
  out and the keyboard behaves as if tide had never been used. There is no "off" message to forget.
- **Complete, idempotent messages.** `state` carries the whole state; sending anything twice gives the
  same result. No sequence numbers or session IDs survive anything.
- **Recognition doesn't depend on tide.** A harness finds the keyboard by its USB descriptors (PFU
  vendor interface, usage page 0xFF00/0x01, 64-byte reports) and sends `hello` after every connect.
- **Tide reaches nothing else.** It cannot update firmware, write the keymap or change settings; those
  stay on their own paths (E0 handoff, Vial).

## Conflicts: checks before the link

Some programs use the same channel, and a harness must not take a lease while one of them runs. The spec
will carry this as a list of **conflicts** in each translator: checks a harness runs **before every
`hello`**, and again while it holds a lease (on app launch where the platform tells it, otherwise at
least every few seconds). If one matches, the harness doesn't send `hello`, or stops renewing; the lease
runs out within 3 s and the keyboard is plain again (nothing to undo). It publishes the reason under
`harness.tide` and tries again once the program has quit.

| id | Program | Why | macOS | Windows | Linux |
|---|---|---|---|---|---|
| `pfu-hhkb-keymap-tool` | HHKB Keymap Tool (PFU) | Uses this vendor channel; tide's unsolicited reports would reach it | bundle id `jp.co.pfu.hhkb-keymap-tool` (2.0.1, executable `hhkb-keymap-tool`) | to be confirmed on a Windows machine | no Linux version |

Translator draft:

```json
"conflicts": [
  {"id": "pfu-hhkb-keymap-tool", "name": "HHKB Keymap Tool",
   "reason": "uses the same vendor channel",
   "match": {"macos": {"bundle_id": ["jp.co.pfu.hhkb-keymap-tool"]},
             "windows": {"process": []}}}
]
```

A check only reads the list of running programs; it never touches the other program.

## Wire format

On the PFU vendor interface, framed like the keymap tool's commands (`AA AA <cmd> <sub> <len> ...`,
replies `55 55 <cmd> <status> <sub> <len> ...`, 64 bytes), command `0xF1`:

| Request | Meaning | Reply data |
|---|---|---|
| `AA AA F1 01 02 <major> <minor>` | hello: start or renew the lease | `<major> <minor> <features> <lease ms LE16> 00` |
| `AA AA F1 02 03 <mode> <profile> <caps>` | state: the harness's full state; renews the lease | `<mode> <profile> <caps> <remaining ms LE16>` |
| `AA AA F1 03 00` | status: read-only, does not renew | `<active> <remaining ms LE16> <mode> <profile> <caps>` |
| (from the keyboard) `55 55 F1 00 10 09 ...` | key event, sent unasked while a lease holds | `<usage> <edge> <mods> <seq> <time ms LE32> <flags>` |

- Status: 0 ok; 1 unsupported (another major in `hello`, an unknown sub-command); 2 no lease (`state`
  before `hello` or after expiry: send `hello`); 3 bad value; 4 blocked (see the backstop below).
- Key events: a language key or Caps Lock (HID usages `35` 半角/全角, `8B` 無変換, `8A` 変換, `88` カタカナ,
  `91` 英数, `90` かな, `39` Caps Lock) went down (`edge` 1) or up (0), as the keyboard sent it after the
  keymap, mod-tap and combos (so remaps follow). `mods` is the report's modifier byte at that moment;
  `seq` counts from 0 after each `hello`; `time` is the keyboard's clock; `flags` bit 0 = events were
  dropped before this one. A 6-event RAM queue; when full the oldest is dropped. The queue is emptied by
  `hello` and when the lease ends. Events wait behind any reply in flight, so they never split one.
  The keys still reach the OS as usual (step 3 changes that).
- **Backstop.** Any other vendor command (the HHKB Keymap Tool's, `ikarosu list`/`flash`) ends the lease
  at once, and `hello` answers 4 (blocked) until 10 s after the last such command. RAM only, like the rest.
- `mode`: 0 muhenkan, 1 henkan. `profile`: index in the harness's cycle, `0xFF` none. `caps`: bit 0 on.
- When the lease ends the stored state goes back to muhenkan / none / off.
- `features` (v1.0): bit 0 `key` events, bit 1 keyboard-side tap/hold, bit 2 indicator, bit 3 layer.
  Now: bit 0.

## Steps (one feature per flash)

1. Lease, `hello`, `state`, `status`. Done.
2. `key` events, and the backstop. Done.
3. Language keys left out of the normal HID reports while a lease holds (back the moment it ends).
4. Later: indicator or layer, keyboard-side tap/hold.

Code: `recovery/keyboard/modules/pfu/ikarosu_tide.c`; host tests: `recovery/tests/run_tests.py` [10];
hardware check: `tools/tide.py`.
