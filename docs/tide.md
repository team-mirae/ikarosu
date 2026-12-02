# bada-tide v2: the ikarosu side

bada-tide lets a bada harness (an IME) talk to the keyboard directly: it learns the language keys (半角/全角, 無変換,
変換, カタカナ, 英数, かな, Caps Lock) as they are sent and can take them out of the normal keyboard reports. Only a
harness paired with the presence chord gets a link, and everything the keyboard sends during a session is encrypted.
ikarosu speaks v2.1 only.

## Where it is built

| Build | Tide |
|---|---|
| Official firmware (`firmware/`, `IKAROSU_VARIANT=main`, the default of `firmware/build.sh`) | yes |
| `firmware/` with `IKAROSU_VARIANT=recovery` | no |
| Recovery image (dmk, `scripts/build.sh`, default variant `recovery`) | no |
| Old dmk feature build (`IKAROSU_VARIANT=main scripts/build.sh`, `IKAROSU_TIDE`; no longer an official build) | yes, same protocol |

The protocol core is one portable file with no hardware access, kept identical in both trees:
[firmware/usb/ikarosu_tide.c](../firmware/usb/ikarosu_tide.c) (and
[recovery/keyboard/modules/pfu/ikarosu_tide.c](../recovery/keyboard/modules/pfu/ikarosu_tide.c) for the dmk build),
with SHA-256, HMAC-SHA-256 and ChaCha20 in `ikarosu_crypto.c` next to it. The firmware's platform side is in
[firmware/usb/pfu_channel.c](../firmware/usb/pfu_channel.c) (dispatch, backstop, refusal, pairing slots, presence),
[firmware/usb/usb_task.c](../firmware/usb/usb_task.c) (random numbers, event sending),
[firmware/usb/report_pipeline.c](../firmware/usb/report_pipeline.c) (take) and
[firmware/keys/key_task.c](../firmware/keys/key_task.c) (the key hook).

Host side, for any build that has tide: the translator [tide/ikarosu.json](../tide/ikarosu.json) and the hardware
check [tools/tide.py](../tools/tide.py).

## Security model

- **Pairing needs the presence chord** ([presence.md](presence.md)): A S D F held 2 s, nothing else, or DIP SW1 ON
  (the bypass switch, which grants every gated request). The harness generates a random 256-bit key K and sends it
  in an output report, which other programs on the computer can't read. The keyboard keeps up to 4 keys in EEPROM;
  no command reads them back, and the 0xF0 diagnostic reads only the factory tables.
- **Every session is a fresh challenge-response.** `hello` gets a keyboard nonce Nk from the STM32L072's hardware
  random number generator; `auth` proves the harness holds K with an HMAC-SHA-256 tag over Nk and the harness's
  nonce Nh. Both sides derive two session keys from K, Nk and Nh. Each challenge allows one `auth` (or unpair-one)
  try.
- **Every request is authenticated:** a counter that must increase and a truncated HMAC tag, so recordings can't be
  replayed and requests can't be forged. Tags are compared in constant time.
- **Everything the keyboard sends during a session is encrypted** with ChaCha20: key events and state replies.
  Input reports reach every program that has the interface open; this is what stops a silent observer.
- **Symmetric 256-bit keys only** (about 128-bit security against Grover's algorithm); no RSA or ECC.
- **Limit:** a program that can read the key the harness stores can act as that harness. How the key is stored is
  bada's side. Pairing a new computer still needs a hand on the keyboard.
- **RAM only:** lease, session keys, take, event queue. Only the pairing keys are stored.

## Rules

- **A lease, not a switch.** `auth` starts a 3 s lease; every `state` renews it. A harness sends `state` at least
  once a second and on every change. If it stops, the lease runs out and the keyboard behaves as if tide had never
  been used.
- **Complete messages.** `state` carries the whole state.
- **Tide reaches nothing else.** It can't update firmware, write the keymap or change settings.
- **Refused while it can't be honest:** in ANSI compatibility mode ([ansi-mode.md](ansi-mode.md)) and while output
  goes to Bluetooth (the USB computer must not see keys typed into the Bluetooth host). The lease ends, and `hello`
  and `auth` answer 4 until it's over. The refusal is re-checked on each vendor request, each event pass and each
  ANSI mode change.
- **Backstop.** Any other request on the PFU vendor channel (PFU's keymap tool, `ikarosu list`/`flash`, the 0xF0
  diagnostic) ends the lease at once, and `hello` and `auth` answer 4 for 10 s. Vial uses its own interface and
  doesn't trigger it.

## Conflicts: checks before the link

Programs that use the same channel must not run while a harness holds a lease: tide's unsolicited reports would
reach them, and their requests end the lease anyway. The translator lists them under `conflicts`. A harness checks
the list of running programs before every `hello` and again while it holds a lease; on a match it doesn't send
`hello`, or stops renewing (the lease runs out within 3 s, nothing to undo), and tries again once the program has
quit (`retry_ms`, 10 s, the backstop time). A check never touches the other program.

| id | Program | macOS | Windows |
|---|---|---|---|
| `pfu-hhkb-keymap-tool` | HHKB Keymap Tool (PFU) | bundle id `jp.co.pfu.hhkb-keymap-tool` | process `HHKBKeymapTool.exe` (not confirmed on a Windows machine) |

## Wire format

On the PFU vendor interface (HID usage page 0xFF00, usage 1, 64-byte reports; VID 0x04FE, PID 0x0022 unless the
build overrides the USB identity), framed like the keymap tool's commands: requests `AA AA <cmd> <sub> <len> ...`,
replies `55 55 <cmd> <status> <sub> <len> ...`; command `0xF1`. Multi-byte numbers are little-endian. `HMAC` is
HMAC-SHA-256, `‖` concatenation, `[a..b]` bytes a to b−1.

| Request | Meaning | Reply data |
|---|---|---|
| `AA AA F1 20 20 <K 32>` | pair: store K. Status 5 until the presence chord confirms it; retry every 500 ms | `<slot>` |
| `AA AA F1 21 00` | unpair all (presence chord): erase every slot, end the lease | — |
| `AA AA F1 22 11 <slot> <tag 16>` | unpair one: `tag = HMAC(K, "tide-unpair" ‖ Nk ‖ Nh)[0..16]`; erases that slot, ends the lease | — |
| `AA AA F1 01 12 <major> <minor> <Nh 16>` | hello: a new challenge (major must be 2) | `<major> <minor> <features> <lease ms 16> <Nk 16> <Nh[0..4]>` |
| `AA AA F1 02 11 <slot> <tag 16>` | auth: `tag = HMAC(K, "tide-auth" ‖ Nk ‖ Nh)[0..16]` | `<remaining ms 16>` |
| `AA AA F1 03 14 <ctr 32> <mode> <profile> <caps> <take> <tag 12>` | state: `tag = HMAC(Kmac, 03 ‖ ctr ‖ mode profile caps take)[0..12]`; `ctr` must be above the last accepted one (start at 1) | `E_R(<mode> <profile> <caps> <take> <remaining ms 16>)` |
| (from the keyboard) `55 55 F1 00 10 0C <seq 32> E_E(...)` | key event, sent unasked while a lease holds | `E_E(<usage> <edge> <mods> <time ms 32> <flags>)` |

- **Session keys:** `Kmac = HMAC(K, "tide-mac" ‖ Nk ‖ Nh)`, `Kenc = HMAC(K, "tide-enc" ‖ Nk ‖ Nh)`.
- **Encryption:** `E_R(x)` and `E_E(x)` are x XOR ChaCha20 (RFC 8439, block counter 0) with key `Kenc` and nonce
  `<'R' or 'E'> 00 00 00 <ctr or seq, 32-bit> 00 00 00 00`.
- **Status:** 0 ok; 1 unsupported (another major, unknown sub-command or length, no randomness, EEPROM write
  failed); 2 no session (`state`) or no challenge (`auth`, unpair one); 3 bad value (all-zero key, all 4 slots used,
  a field out of range, a length beyond the report); 4 blocked (backstop or refusal); 5 presence chord needed; 6
  authentication failed (empty or unknown slot, wrong tag, counter not above the last).
- **pair** with a key that is already stored answers its existing slot. With all 4 slots used it answers 3: unpair
  one or unpair all first.
- **hello** doesn't end a running session; it replaces the pending challenge. The reply echoes `Nh[0..4]` so a
  harness can tell its own challenge from someone else's (replies reach every client) and retry if it was
  replaced. A refused `hello` still carries major, minor, features and lease (5 bytes).
- **auth** that succeeds ends any previous session and starts a new one (counter reset, event queue cleared).
- **state** values: `mode` 0 muhenkan, 1 henkan; `profile` index in the harness's cycle, `0xFF` none; `caps` bit 0
  on (other bits 0); `take` bit 7 must be 0. The tag is checked before the values.
- **Take:** bit 0 半角/全角 (0x35), 1 無変換 (0x8B), 2 変換 (0x8A), 3 カタカナ (0x88), 4 英数 (0x91), 5 かな (0x90),
  6 Caps Lock (0x39). Taken usages are left out of the USB keyboard reports (6KRO and NKRO) while the lease holds.
  Take applies to the HID usage sent, after the keymap.
- **Key events:** one of the seven usages above went down (`edge` 1) or up (0), as sent after the keymap; `mods` is
  the report's modifier byte at that moment; `time` the keyboard's ms clock; `seq` counts from 0 per session;
  `flags` bit 0 = events were dropped before this one. The queue holds 6 events (the oldest is dropped when full)
  and is cleared when the lease ends. One event is sent per USB loop pass, only while no reply is waiting.
- **Unpair one** needs no presence chord: only a holder of the slot's key can make the tag, and it can only remove
  that pairing. It uses the challenge like `auth`. A harness sends it on "Forget this keyboard", so pairing again
  doesn't use up a new slot.
- `features` `0x71`: bit 0 key events, bit 4 take, bit 5 paired sessions with encryption, bit 6 unpair one. Lease
  3000 ms.

Pairing slots: 4 × 36 B at `0x08081700` + 36·n, each a magic word `"TIDP"` and the 32-byte key; an erased slot is
all zero. Detail in [archived-docs/20261202/spec/eeprom.md](../archived-docs/20261202/spec/eeprom.md) ("Tide
pairing slots").

## Testing

- Host: `python3 firmware/tests/run_tests.py` runs [firmware/tests/test_kuv.py](../firmware/tests/test_kuv.py),
  whose [E] sections check the crypto against references, the presence chord and the tide protocol (with a fake
  clock, through [firmware/tests/cli/tide_cli.c](../firmware/tests/cli/tide_cli.c)); [A] covers the pairing slots.
  `recovery/tests/run_tests.py` [10]–[12] run the same checks on the dmk tree's copy.
- Hardware ([tools/tide.py](../tools/tide.py), hidapi). It talks only tide, keeps its test key in
  `local/tide-test-key.bin` (gitignored) and needs the user's OK like any request to a keyboard. Quit bada first:
  hidapi opens the interface exclusively on macOS.

  ```sh
  uv run --no-project --with 'hidapi==0.14.0.post4' python tools/tide.py --pair   # hold A S D F 2 s
  uv run --no-project --with 'hidapi==0.14.0.post4' python tools/tide.py          # session, 3 renewals, expiry
  ... tools/tide.py --events [--take]   # hold a lease and print decrypted key events (--take: all 7 keys)
  ... tools/tide.py --forget            # unpair one: this test key's slot, no chord; deletes the key file
  ... tools/tide.py --unpair            # unpair all (hold A S D F 2 s)
  ```

History (v1, the first v2 and v2.1): [docs/hardware-log.md](hardware-log.md) and
[archived-docs/20261202/tide.md](../archived-docs/20261202/tide.md).
