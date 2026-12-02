> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# bada-tide v2: the ikarosu side

bada-tide lets a bada harness (an IME) talk to the keyboard directly: it learns the language keys
(半角/全角, 無変換, 変換, カタカナ, 英数, かな, Caps Lock) as they happen and can take them out of the normal
keyboard reports. v1 was bada's open contract (`docs/bada-tide-v1.md` in team-mirae/bada), and any program
on the computer could claim the link. **v2 (this page) accepts only paired harnesses** and encrypts what the
keyboard sends. ikarosu no longer speaks v1. Main build only (`IKAROSU_TIDE`).

Hardware check: `tools/tide.py` (`--pair`, then a session, `--events`, `--take`, `--forget`, `--unpair`). It opens the
channel with hidapi, which on macOS takes it exclusively: quit bada while it runs.

## Security model

- **Pairing needs the presence chord** ([presence.md](presence.md)): A S D F held 2 s, nothing else. The harness
  generates a random 256-bit key K and sends it to the keyboard. That is computer-to-keyboard (an output report),
  which other programs can't read. The keyboard keeps up to 4 keys in EEPROM (`0x08081700`); no command reads
  them back.
- **Every session is a fresh challenge-response.** `hello` gets a random keyboard nonce, and `auth` proves the
  harness holds K with an HMAC-SHA-256 tag. Both sides derive two session keys from K and the two nonces.
- **Every request is authenticated:** a counter that must increase, and a truncated HMAC tag. Recordings can't
  be replayed and requests can't be forged.
- **Everything the keyboard sends during a session is encrypted** with ChaCha20: key events and state replies.
  Input reports reach every program that has the interface open, so this is what stops a silent observer.
- **Symmetric 256-bit keys only.** Against quantum computers (Grover) that leaves about 128-bit security. No
  RSA or ECC is involved.
- **What it can't do:** a program running as the same user can read the key bada stores, unless the operating
  system protects it. On macOS bada keeps K in the Keychain, readable only by its own signed binary. On Windows
  (DPAPI) and Linux (a user-only file), any process of the same user can read it. Pairing itself still needs
  your hand on the keyboard.
- **Still RAM only:** leases, sessions, take, events. Only the pairing keys are stored.

## Rules

- **A lease, not a switch.** `auth` starts a 3 s lease; every `state` renews it. A harness sends `state` at
  least once a second and on every change. If it stops, the lease runs out and the keyboard behaves as if tide
  had never been used.
- **Complete messages.** `state` carries the whole state.
- **Tide reaches nothing else.** It cannot update firmware, write the keymap or change settings.
- **Refused while it can't be honest:** in ANSI compatibility mode, and while output goes to Bluetooth (the USB
  computer must not see keys typed into the Bluetooth host). The lease ends, and `hello` answers 4 until it's
  over.
- **Backstop.** Any other vendor command (PFU's keymap tool, `ikarosu list`/`flash`) ends the lease at once,
  and `hello` answers 4 for 10 s.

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

On the PFU vendor interface, framed like the keymap tool's commands (`AA AA <cmd> <sub> <len> ...`; replies
`55 55 <cmd> <status> <sub> <len> ...`; 64-byte reports), command `0xF1`. Multi-byte numbers are little-endian.
`HMAC` is HMAC-SHA-256; `[a..b]` takes bytes a to b−1.

| Request | Meaning | Reply data |
|---|---|---|
| `AA AA F1 20 20 <K 32>` | pair: store K. Status 5 until the presence chord confirms it; retry every 500 ms | `<slot>` |
| `AA AA F1 21 00` | unpair all (presence chord): erase every key, end the lease | — |
| `AA AA F1 22 11 <slot> <tag 16>` | unpair one: `tag = HMAC(K, "tide-unpair" ‖ Nk ‖ Nh)[0..16]` after a `hello`; erases that slot, ends the lease (v2.1) | — |
| `AA AA F1 01 12 02 00 <Nh 16>` | hello: a new challenge (Nh random from the harness) | `<major> <minor> <features> <lease ms 16> <Nk 16> <Nh[0..4]>` |
| `AA AA F1 02 11 <slot> <tag 16>` | auth: `tag = HMAC(K, "tide-auth" ‖ Nk ‖ Nh)[0..16]` | `<remaining ms 16>` |
| `AA AA F1 03 14 <ctr 32> <mode> <profile> <caps> <take> <tag 12>` | state: `tag = HMAC(Kmac, 03 ‖ ctr ‖ mode profile caps take)[0..12]`; `ctr` starts at 1 and must increase | `E_R(<mode> <profile> <caps> <take> <remaining ms 16>)` |
| (from the keyboard) `55 55 F1 00 10 0C <seq 32> E_E(...)` | key event, sent unasked while a lease holds | `E_E(<usage> <edge> <mods> <time ms 32> <flags>)` |

- **Session keys:** `Kmac = HMAC(K, "tide-mac" ‖ Nk ‖ Nh)`, `Kenc = HMAC(K, "tide-enc" ‖ Nk ‖ Nh)`.
- **Encryption:** `E_R(x)` and `E_E(x)` are x XOR ChaCha20 (RFC 8439, block counter 0) with key `Kenc` and nonce
  `<'R' or 'E'> 00 00 00 <ctr or seq, 32-bit> 00 00 00 00`.
- **Status:** 0 ok; 1 unsupported (another major, unknown sub-command, no randomness); 2 no session (state)
  or no challenge (auth); 3 bad value (also: all 4 slots used, or a length beyond the report); 4 blocked
  (backstop or refusal); 5 presence chord needed; 6 authentication failed (wrong key or tag, replayed counter).
- **hello** doesn't end a running session. It replaces the pending challenge, and each challenge allows one
  `auth` try. The reply echoes `Nh[0..4]`, so a harness can tell its own challenge from someone else's (replies
  reach every client) and retry if it was replaced.
- **Key events:** a language key or Caps Lock went down (`edge` 1) or up (0), as sent after the keymap; `mods`
  is the report's modifier byte at that moment; `seq` counts from 0 per session; `flags` bit 0 = events were
  dropped before this one. There is a 6-event RAM queue.
- **Take:** bit 0 半角/全角, 1 無変換, 2 変換, 3 カタカナ, 4 英数, 5 かな, 6 Caps Lock (bit 7 must be 0). Taken keys are
  left out of the USB keyboard reports while the lease holds.
- `mode`: 0 muhenkan, 1 henkan. `profile`: index in the harness's cycle, `0xFF` none. `caps`: bit 0 on.
- `features` (v2.1) `0x71`: bit 0 key events, bit 4 take, bit 5 paired sessions with encryption, bit 6 unpair
  one. v2.0 keyboards answer `0x31` and have no unpair one.
- **Unpair one** needs no presence chord: only a holder of the slot's key can make the tag, and it can only take
  that computer's pairing away. It uses the challenge like `auth` (one try per `hello`, status 2 without one, 6
  for a wrong tag). A harness sends it on "Forget this keyboard", so that pairing again doesn't use up a new slot.

## Steps

1. v1: lease, key events, backstop, take (2026-11-27). Superseded.
2. v2: pairing with the presence chord, authenticated sessions, encrypted events; v1 removed (2026-11-28).
   v2.1: unpair one (2026-12-01).
3. bada: v2 support in the harness (bada repository), then its contract document.

Code: `recovery/keyboard/modules/pfu/ikarosu_tide.c`, `ikarosu_crypto.c`; host tests:
`recovery/tests/run_tests.py` [10]–[12]; hardware check: `tools/tide.py`.
