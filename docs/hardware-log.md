# Hardware log (test keyboard only)

Unit: see [test-keyboard.md](../archived-docs/20261202/test-keyboard.md). USB only, batteries out, DIP SW1+SW5 ON, SW6 OFF.

## 2026-11-27: first install of the recovery image

- Pre-install: `kbid.py --check` OK (A2.49 / B2.26). USB descriptors read from the registry differed from
  openhhkb's reconstruction (Multi-Media report 142 B, vendor OUT EP 0x04, country code 0x0F, 1 ms intervals);
  fixed in `1c09e47` before installing. No flash backup taken (decision: see the end of this entry).
- Installed `build/ikarosu-recovery-jis.hfb` (SHA-256 `20716a5e…060481`) with the official HHKB Keymap Tool.
- After install, over USB: reports the unit's type/revision/serial with app **A2.00**, boot B2.26; `--check` OK.
  Configuration and all three HID report descriptors byte-identical to stock A2.49. DIP read SW1+SW5 ON. Mode `01`.
  GetKeymap (std and Fn) equals the built keymap.
- Key health check (keyboard-troubleshooting `keyboard-health-check`): **every key registers.**
- **Observation: the ¥ key (PFU position 56, top row between ^ and BS, HID 0x89) actuates lower (deeper) than
  expected.** Possible causes:
  1. Mechanical, from the disassembly (dome/spring/housing seating at that position).
  2. Firmware: dmk on Hybrid ignores the factory EC calibration and uses a default baseline (800) with typical
     travel, so per-key actuation can differ from stock.

  To tell them apart: after reinstalling stock A2.49, check the ¥ key again. Still deep on stock → mechanical.
  Normal on stock → our image's thresholds; read the factory calibration at `0x08081000`–`0x080813FF` (EEPROM)
  for that key when we have a dump.

Skipped decision on the flash backup: the image writes EEPROM only on E0 (stock's three words) and SW6, and
Bank 1 is never written. The open risk is a crash before the SW6 check combined with RDP level 1.

## 2026-11-27: back to stock through the official tool (goal 1 done)

- The tool first refused A2.49: "Current firmware version: A2.50 … old version". It had not re-read the keyboard
  after our install and showed the version stamped in our `.hfb` container (dmk's packer writes A2.50). After
  quitting and reopening the tool it read A2.00 from our image and accepted A2.49.
  **Procedure: always restart the tool after an install before loading the next file.**
- Tool log: `02` AppVersion A2.00 → `E0` ok (00:37:35) → `E1` ok (00:37:48, 13 s for the handoff into Bank 1) →
  `E3` ok (00:40:31).
- After: `kbid.py --check` OK, app **A2.49**, boot B2.26, same serial. Our E0 handoff (stock's three EEPROM words +
  reset) works on hardware.
- **¥ key back to normal on stock**, so the deep actuation was our image's thresholds (dmk on Hybrid: fixed baseline
  800, typical travel 2370, actuation at 75 %), not the disassembly. Kept as is for the recovery image; next step
  is reading the factory calibration the way stock does (see `docs/calibration.md`).

## 2026-11-27: round trip with the ikarosu CLI (no official tool)

Batteries out, DIP SW1+SW5 ON, SW6 OFF. `ikarosu list` → `PD-KB820WS rev A8 serial <test-serial> app A2.49`.

1. `ikarosu flash build/ikarosu-recovery-jis.hfb --target <test-serial> --yes` (SHA-256 `09883d38…bdfc0651`, the
   build with the manifest): E0 accepted, keyboard came back with the same serial (PFU's updater answers `0x02`
   with it), E1–E3 ok, restart → **app A2.00**. 2 min 41 s.
2. `ikarosu flash vendor/HHKB820_FW_JP_A249.hfb --target <test-serial>` (official file, no prompt): E0 from our image,
   E1–E3 ok, restart → **app A2.49**, boot B2.26. 2 min 43 s.

Confirms on hardware: the CLI's E0–E3 framing, re-acquiring the keyboard by serial after E0 and after E3, and
our image's E0 handoff (second time).

## 2026-11-27: calibration step 1, diagnostics build

- Flashed with the CLI (recovery image + read-only command 0xF0). Key health check: **every key registered**;
  every key's maximum reading reached 2645–3094, so each was pressed to the bottom.
- **Both Fn keys light the LED while held.** That's dmk's `indicators_system` LED mode (layer 1 indicator), not
  stock behaviour. To remove in its own step.
- Factory tables and dmk readings saved in `docs/data/2026-11-27-*.txt`; analysis in `calibration.md`.

## 2026-11-27: calibration step 2, factory actuation points

- Build: stock's rule in dmk's scan loop (`patches/0002-ikarosu-scan-hooks.patch`, `ikarosu_calib.c`): pressed above
  T = rest at power-up + factory value at `0x08081100`, released at T − 50. Read-only; dmk's default only as fallback.
- Flashed with the CLI. All **69/69** keys got a factory threshold (`docs/data/2026-11-27-step2-thresholds.txt`).
  ¥: rest 180, T 1847 (its bottom-out reading was 2645, so about 68 % of travel instead of 97 %).
- User check: typed for a while, **everything feels normal** (same as stock). Every key registers. Step 2 passes.

## 2026-11-27: NKRO

- The recovery image only sent the 6-key boot report, so more than 6 simultaneous keys were dropped (stock has
  NKRO). Build: dmk's report builder keeps a full key bitmap beside its 6 slots (`patches/0003`); in report
  protocol our USB layer sends it as stock's NKRO report (report 2, interface 1); in boot protocol (BIOS) the
  boot report on interface 0. Each queued report carries its own snapshot, so fast taps aren't merged.
- Flashed with the CLI; factory thresholds still on all 69 keys. **Result: nothing typed.**
- Cause: stock's report 2 is declared `Input (Data,Array)` (`81 00`), 232 one-bit fields with logical 0–1, not
  a bitmap (`81 02`). A host reads every set bit as usage 0x01 (ErrorRollOver) and drops all keys.
- Reverted to the boot report (same behaviour as step 2) and reflashed. Open: how stock A2.49 actually delivers
  NKRO (capture its reports on interface 1, or read its report builder).
- User confirmed typing is back (6KRO). State at this point: recovery image + diagnostics + factory actuation
  points, 6KRO. Next: stock's NKRO format, then VIA. Keyboard returned to stock A2.49 for the case-open
  EEPROM/flash backup.

## 2026-11-27: ROM DFU backup #1 (original)

- Case open, batteries out. On this board **R85 is an empty footprint** (two tinned pads). A thin copper strand
  between **R6's right pad** (trace to the MCU's BOOT0 corner) and **R85's right pad** while plugging in USB gives
  the STM32 ROM bootloader (`0483:df11`, "STM32 BOOTLOADER"). First try: bad contact, booted normally; second
  try with the strand scraped clean and pressed flat: DFU. No meter needed.
- `scripts/backup.sh <test-serial>-original` → `dumps/20261127-025909-<test-serial>-original/` (read-only, gitignored):
  Bank 2 == official A2.49, factory marker `0xAAAA`, Bank 2 boot flag 1, **RDP level 0** (no read protection), so
  ROM DFU can also restore the chip. SHA-256: flash `fd86f904…b4c3`, EEPROM `eb3cd74c…226b`, option bytes `3ef6dddc…00a9`.
- The ROM bootloader advertises 1536 × 128 B (192 KB) of flash, but reading `0x08020000` returns nothing: the chip
  has 128 KB, as the RBT6 marking says.
- Next for dmk (aroum/dmk#21 follow-up): change every key on every layer in the official tool, then backup #2.

## 2026-11-27: ROM DFU backup #2 (every key changed), for dmk's EEPROM layout

- Keymap changed with openhhkb's CLI (`load`, the official tool's apply sequence) on the active profile (mode 1,
  Mac): every position 1–69 on both layers to a different plain code (`0x04`–`0x48`); left Fn (pos 13) and
  Fn+Q (Fn layer pos 53, always 0) kept. Read-back matched. Files in `dumps/keymaps/` (gitignored).
- Jumper again → DFU → `scripts/backup.sh <test-serial>-all-keys-changed` (`dumps/20261127-030253-…`). Flash identical
  to backup #1.
- EEPROM diff (143 bytes, 4 ranges):
  - `0x08080101`–`0x08080145` and `0x08080181`–`0x080801C5`: profile 1's Standard and Fn layers. Layout confirmed:
    keymap of profile m at `0x08080000 + m·0x100`, Fn layer at `+0x80`, one byte per PFU position (index 0–127).
  - `0x080803D0` and `0x080803E0`: 5 bytes each went from zeros to `04 00 01 02 03`, the same record already at
    `0x080803C0`. Written by the tool's apply sequence (probably per-profile settings); meaning not yet known.

## 2026-11-27: SW6 recovery verified on this unit

- Installed the recovery build (A2.00) with the CLI. Batteries out, USB unplugged, SW6 ON, plugged in: our image
  wiped its vector page and reset into PFU's updater. `ikarosu list` → `… app A2.49 … updater` (running state ≠ 0;
  the updater reports the version stored at `0x08081338`; this entry first said `0x08081340`, a misreading), same serial.
- SW6 back OFF, then `ikarosu flash vendor/HHKB820_FW_JP_A249.hfb --target <test-serial>`: E0 skipped (updater already
  running), E1–E3 ok → **application A2.49**.
- All three ways back are now proven on this keyboard: E0 from our image (tool or CLI), SW6, and ROM DFU (R6/R85).

## 2026-11-27: dmk `dev` on the test keyboard (for the maintainer's scan-timing logs)

- dmk `origin/dev` `40e28db2` (worktree `build/dmk-dev`, our submodule pin unchanged), built in our toolchain with
  `HHKB_HYBRID,HHKB_JIS` (scan diagnostics on by default; Bank 2 image 64,344 B), packed with dmk's
  `patch_hybrid_hfb.py --layout jis` over the official A2.49 → `A2.50`.
- Installed with `ikarosu flash … --yes` (warnings: not PFU's, unknown firmware). It enumerates as dmk's
  `cafe:4014` "HHKB Professional", so the CLI's final wait timed out as expected.
- Bottom row set over VIA on base layers 0 and 2 (`tools/via_bottom_row.py`, read back): Fn 半角/全角 LOpt LCmd
  英数 Space かな カタカナ ROpt Fn ← ↓ →. dmk's defaults there were ◇/Alt swapped, 無変換 (0x8B), 変換 (0x8A).
- Way back: SW6 ON + official file (proven), or ROM DFU.

## 2026-11-27: dmk `dev` scan-timing logs (for aroum/dmk#21)

`tools/dmk_scan_logs.py` (VIA custom values: Polling Rate Diagnostics on, scan rate 1000 Hz; SOF phase lock ×
Rapid Trigger; 10 s settle, 60 s each, idle keyboard) → `dumps/dmk-scan/*.log` (gitignored):

| SOF lock | RT | `actual` | `raw` / `work_max` | `miss` | `q_full` |
|---|---|---|---|---|---|
| on | off | 913–915 Hz | 0 / 0 µs | 0 | 0 |
| off | off | 923–924 Hz | 0 / 0 µs | 0 | 0 |
| on | on | 962–963 Hz | 0 / 0 µs | 0 | 0 |
| off | on | 971–973 Hz | 0 / 0 µs | 0 | 0 |

`raw`, `max` and `work_max` read 0 in every report, so the timing fields don't appear to be measured on this
build/board, while scanning runs below the 1000 Hz target with no misses. Worth flagging to the maintainer.

## 2026-11-27: stock's rollover, recorded; recovery image matches it

- Stock A2.49 on macOS (key health check log, Input Monitoring): **6 keys over USB, newest wins**. With A S D F V N
  held, J evicts A, K evicts S, and so on. Report 2 on interface 1 never carried keys (raw capture of interface 1
  showed only consumer report 1: `01 40` Vol−, `01 00` release). So stock has no USB NKRO on macOS.
- Recovery image: dmk's 6 slots now keep press order and evict the oldest on a 7th key (`patches/0003`), like stock.
  Factory actuation points kept (69/69). Flashed with the CLI. User check: **rollover matches stock** (J evicts A,
  K evicts S, L evicts D; log `keyboard-health-check-20261127-035737.txt`), ¥ normal. Passes.

## 2026-11-27: main build, step 1: real NKRO

- `IKAROSU_VARIANT=main ./scripts/build.sh` → `build/ikarosu-main-jis.hfb`. Same as the recovery image (factory
  actuation points, stock rollover on the boot report) plus: report 2's Input item changed from Data,Array (`81 00`)
  to Data,Var (`81 02`) at runtime, and in report protocol every key goes out as that bitmap. Manifest flag bit 1;
  `ikarosu flash` warns that the report descriptor isn't stock.
- Flashed with the CLI; ioreg shows `29 e7 81 02` for interface 1. User check: types normally, NKRO works. Passes.

## 2026-11-27: main build, step 2: Vial (definitionless editing)

- `IKAROSU_VARIANT=main`: dmk's Vial (`VIAL,VIA_V3`, its `vial.json` embedded, `via_settings` storage module), a
  fourth HID interface (raw HID 0xFF60/0x61, EP 0x85/0x05, 32 B) and serial string `vial:f64c2b3c`. PFU IDs and
  the vendor channel unchanged. RAM: Vial's storage needed ~2 KB; per-key arrays compacted to 75 entries, rest
  average over 16 scans, report queue 12, FreeRTOS heap 1 KB in this variant (only the matrix queue uses it).
  Bank 2 58,396 B; RAM 18,616 B of 20 KB.
- EEPROM: dmk stores Vial keymaps in two slots from `0x08080600` (≤ 0xA00 bytes), overlapping stock A2.49's
  shortcut-layer area `0x08080700 + mode·0x200` (`0x0801b1e0` reads it, `0x0801b690` writes it). After dmk `dev`
  had saved a VIA edit and its settings, reinstalling stock left `0x0600`–`0x0FFF` and `0x1500`+ all zero, so a
  stock install clears them. Check this after every return to stock until it's understood.
- First flash: the Vial interface answered exactly 50 % of requests. Cause: its OUT endpoint was 32 B, so each
  32 B request was a full packet and TinyUSB's 64 B OUT transfer only completed every second request. With a
  64 B OUT endpoint (as dmk does) and OUT on its own endpoint number (6): **200/200 answered**. Protocol 12,
  layers 2, Esc = 0x29. Rollback image: `build/rollback-main-nkro-8685502.hfb`. User check (vial.rocks): pending.
- vial.rocks then failed with "Uncaught … emscripten_sleep" right after downloading the definition. Cause: Vial
  only accepts VIA protocol 9 (`vial-gui` `SUPPORTED_VIA_PROTOCOL = [-1, 9]`), dmk reports 12 with `VIA_V3`.
  Main build now sets `VIA_PROTOCOL_VERSION 9` (usevia.app's dmk custom menus won't show; Vial is the editor).
  Result: **vial.rocks opens the HHKB with no definition file**, our keymap on 2 layers. Remap + persistence:
  pending user test.
- Remap test: ¥ → W in vial.rocks worked live, then reverted. EEPROM shows dmk's two alternating slots:
  `0x08080600` (generation 1, ¥ = W) and `0x08080AF0` (generation 2, ¥ = JYEN, the revert); the newest loads, and
  both survived a firmware install with `ikarosu flash`. Persistence works.
- Vial definition: ours now (`recovery/keymap/gen_vial_json.py` → `recovery/keyboard/vial.json`): the real HHKB
  JIS shape from keyboard-troubleshooting's `hhkb-jis.html` geometry (two-row Enter, 2.5u Space, 0.25u gaps after
  left Fn and before the arrows), JIS only, matrix from dmk's verified LAYOUT. vial.rocks shows it correctly.

### Known issue: no wake from sleep (main build, 2026-11-27)

- Observed (user): after an overnight sleep started with Ctrl+Cmd+Q (lock), the test keyboard on the main build
  did not wake the Mac mini. Another keyboard was needed.
- Cause (from the code, not yet confirmed on hardware): dmk's `usb_enqueue_key_report()` only calls
  `tud_remote_wakeup()` when `keyboard_power_saving_enabled()` is false, and the matrix task stops scanning while
  suspended when it is true. On HHKB, with `HHKB_SW6_REBOOT_TO_BANK1` (SW6 = recovery, our builds), power saving
  is just dmk's VIA setting, which defaults to on (`ec_settings.c` `s_power_saving = true`). So a suspended host
  never gets a wakeup request, even though the configuration descriptor advertises remote wakeup (0xA0, as stock).
- Stock A2.49 on USB wakes the Mac; to check before fixing. Fix candidates: send remote wakeup on keypress
  regardless of power saving on USB (keep scanning at a slow rate while suspended), or default power saving off.
- Fix (main build, `patches/0005-ikarosu-usb-wake.patch`, define `IKAROSU_USB_WAKE`): `keyboard_power_saving_enabled()`
  returns false while not on battery (`hhkb_hybrid_on_battery()`, PC13), so on USB the matrix keeps scanning
  while suspended and a keypress sends remote wakeup. On battery dmk's VIA setting still applies; SW6 stays
  recovery. Built (Bank 2 57,952 B); hardware check pending: overnight sleep via Ctrl+Cmd+Q, wake from the HHKB.

### dmk `dev` scan timing, round 2 (2026-11-27)

- dmk `dev` (code unchanged since round 1; newer commits are docs) reinstalled with `ikarosu flash --yes`. The
  CLI reports "did not come back" afterwards because dmk enumerates as `cafe:4014`; the install itself worked.
- Maintainer's suggestion: ignore the first seconds after a settings change. `SETTLE=20 RECORD=120`
  `tools/dmk_scan_logs.py` (output dir via `OUT`), logs in the dmk-eeprom repo `dumps/dmk-scan-round2/`.
  Rates are flat over 120 s, identical to round 1, so 913 Hz is not a settling artefact:

  | SOF lock | Rapid Trigger | min / median / max Hz |
  |---|---|---|
  | on | off | 913 / 914 / 915 |
  | on | on | 962 / 963 / 963 |
  | off | off | 923 / 924 / 924 |
  | off | on | 971 / 972 / 973 |

  RT on is ~50 Hz faster than RT off (unexpected); SOF lock costs ~10 Hz. `miss`, `q_full` 0; `raw` and
  `work_max` read 0 µs throughout (diagnostic counters look broken).
- 2026-11-27 17:5x: main build with USB wake (`e3d0f52`) installed on the test keyboard (from dmk's VIA
  "return to Bank 1", no SW6). Back as `04fe:0022` A2.00, Vial serial string, VIA protocol 9, factory thresholds
  in use. Pending: key health check, then the overnight wake test.
- Bluetooth: the test keyboard showed up on the Mac but couldn't connect. dmk has no stock Fn+Q pairing; it
  needs its own BT keycodes in the keymap, and ours had none. Main build now has stock's keys
  (`IKAROSU_BT_KEYS`): Fn+Q = BT Pair Last (0x7E0D), Fn+LCtrl = MO(2), layer 2: 1-4 = BT Select 1-4
  (0x7E02-0x7E05), 0 = USB (`IKAROSU_K_USB` 0x7E11, ikarosu hook: toggles only when Bluetooth output is
  active on USB power). Vial shows them by name (customKeycodes). Recovery keymap unchanged.
  Installed; VIA layer count 3. The layer count change reset the stored Vial keymap to defaults (user's
  bottom-row edits re-applied over VIA, verified). Pending: pairing and battery test.
- Bluetooth pairing works on the main build (user, 2026-11-27 ~18:45): paired and connected on profile 2
  (Fn+Ctrl+2, then Fn+Q). Profile 1 didn't pair (not investigated; it may still hold a stock-era bond).
  Order on our build: select the profile first, then Fn+Q (selecting a profile after Fn+Q cancels pairing).
  Pending: typing over Bluetooth on battery, sleep/wake on battery, overnight USB wake test.
- Bluetooth on battery (user): every key types; rollover 6KRO with the newest key winning, as expected (dmk
  sends 6-key reports to the nRF). Pending: sleep/wake on battery, overnight USB wake test.
- Main build default keymap = the test keyboard's keymap as read over VIA (`recovery/keymap/main-keymap.json`,
  generated into `keymap_generated.h`; recovery keymap unchanged). At the read, the Fn layer's bottom row was
  back to the old defaults and Fn+P was Play/Pause (changed on the keyboard since the earlier VIA writes);
  saved as read. Built, not yet installed (same layer count, so installing keeps the stored keymap anyway).
- PFU keymap-tool channel (both variants): only firmware updates are accepted. SetKeymap (0x86), ConfirmKeymap
  (0x04), DIP reset (0x07) and sleep setting (0x08) are refused (status 1); 0x01/0x02/0x05/0x06/0x09 and E0
  unchanged. GetKeymap (0x87) reports a notice for every profile and layer: number row from 1 = the version
  (`a2.00`, keypad digits and period), Q row = `ikarosu`, A row = `please use` (the `_` is a blank key), Z row ending at ろ = `vial.rocks`, all else blank.
  Installed on the test keyboard (main); read back over 0x87, writes refused, Vial unaffected.
- bada-tide step 1 (main build, `IKAROSU_TIDE`, docs/tide.md): RAM-only lease on the vendor channel, command
  0xF1 (hello / state / status). RAM was 8 B over; freed 150 B by no longer storing the per-key rest level
  (diagnostics derive it as threshold − F1; behaviour unchanged). Installed; `tools/tide.py` on the test
  keyboard: no lease at boot, hello v1.0 (no features, 3000 ms), four renewals held, expired and forgotten
  3.3 s after the last one, state after expiry refused until a new hello. Calibration diagnostics read
  back plausible rest levels (134–368).
- bada-tide step 2 (main): key events for the language keys and Caps Lock (dmk `key_sent` hook, so remaps,
  mod-tap taps and combos count; modifier byte via `patches/0006`), 6-event RAM queue, seq reset by hello,
  and the backstop (any other vendor command ends the lease; hello answers 4 for 10 s). Fixed a latent wrap:
  an expired lease/block clears its flag, so a 24.8-day-old lease can't look live. RAM 18,528 B.
  Installed; on the test keyboard: lease check passes (features 0x01), a 0x02 request ended a held lease,
  hello answered 4, and was accepted again 10 s later. Pending: user key-event test (`tools/tide.py --events`).
- Step 2 user test (`tools/tide.py --events`): 半角/全角, 英数, かな, カタカナ and Caps Lock (Fn+Tab) each reported
  down and up with the right usage; seq 0–23 with no gaps (nothing dropped); mods correct for ⇧/⌃/⌘/⌥ +
  カタカナ and ⌥ + かな; no events for other keys. Pending: language keys still switch input in bada with no
  lease; lease expiry after the script stops. Both done: keys type normally (user); after the script had
  stopped there was no lease, and a fresh lease counted down 1990 → 988 → 86 ms and was gone at 3.1 s, after
  which state needed a new hello.
- bada-tide step 3 (main): `take`. `state` carries a bitmask of the language keys the harness takes (len 3 =
  none); taken keys are filtered out of the boot and NKRO reports while the lease holds and reach the harness
  only as events; expiry, a new hello and the backstop release them. Features 0x11. Installed; lease check
  passes; take=0x7F accepted and reported, cleared on expiry. User test (`tools/tide.py --events --take`): while it ran, the language keys and Caps
  Lock did nothing in bada but printed their events; other keys typed normally; after it stopped they worked
  in bada again.
- bada 0.3.0 (branch `dev-tide`, macOS harness with bada-tide) installed with `tide/ikarosu.json`: it holds a
  lease on the test keyboard, renewed every second (1.9–2.9 s left at each read), take = 半角/全角, 変換,
  カタカナ, 英数, かな (the keys its table binds). An early "no renewal" was the checking tool: hidapi opens
  the channel exclusively on macOS and took it from bada; read status with a non-exclusive client.
- bada-tide end to end (bada 0.3.0, branch `dev-tide`): the first version taken into the input method
  took the keys but never heard the events. Cause: in an NSApplication (an input method is one) macOS
  mostly doesn't deliver the keyboard's HID input reports (same code: 1/4 leases under NSApplication,
  4/4 under a plain run loop; App Nap off helped only sometimes), while sends still went out. bada now
  holds the link in a helper process (`Bada --tide-helper`), stops renewing when the keyboard goes quiet
  for 2 s (the keys go back to macOS), and gives up on a keyboard that never answers hello. User: every
  language key works through tide. Killing the helper: bada restarted it within 2 s with a new lease.
- SW6-free round trip with team-mirae/dmk `feat/hhkb-pfu-channel` (a1c4868a, Hybrid JIS, `HHKB_TIDE=1`,
  65,344 B): (1) `ikarosu flash` installed dmk; it came back as `cafe:4014` and the CLI found it by serial
  through dmk's PFU channel (0x02: PD-KB820WS A8, app A0.00). (2) bada's tide helper with bada's
  `tide/dmk-hhkb-hybrid.json`: first `hello` answered blocked (the backstop: `ikarosu list` had just used
  the channel), then lease held with keys + take. (3) User: the keys either side of Space and 半角/全角
  switch bada's modes through tide on dmk. (4) openhhkb's corrected `firmware-flash` (99a3212) put
  ikarosu back through dmk's channel: E0, updater found by serial, E1–E3, back as 04fe:0022 A2.00. No SW6
  at any point. The Vial keymap matched the saved default afterwards (3 layers, 0 differences); bada's
  ikarosu link is held again.
- 2026-11-28: after a night idle the test keyboard looked dead on USB (it enumerated and answered the vendor
  channel, the matrix scanned, but no keys reached the Mac) until replugged: dmk's inactivity sleep (default
  30 min, plus sleep after a minute with the Bluetooth link down). All ikarosu builds now force the
  inactivity timeout to 0 (`patches/0007-ikarosu-no-sleep.patch`, `IKAROSU_NO_SLEEP`); the power button and a
  critical battery can still put it to sleep. Main build installed; bada's tide lease held again after.
- 2026-11-28: remote wakeup port (dmk upstream 70b61f74, `patches/0008-ikarosu-remote-wakeup.patch`, commit
  `667d968`). Main build installed (59,760 B, `ikarosu flash`); batteries out, USB only. User: every key
  registers, ¥ actuates as before. Wake on a MacBook Neo (USB-C to C, on battery, lid open), Apple menu → Sleep:
  after 1 min one HHKB keypress woke it, and after 30 min one keypress woke it; password and typing correct both
  times. (Main already never power-saves on USB power, so this is the no-regression check; the recovery build is
  where the fix changes behaviour.)
- 2026-11-28: recovery build from `667d968` (`ikarosu build --version 667d968 --variant recovery`, byte-identical
  to the in-place build) installed. User: keys good. Wake on the MacBook Neo (USB-C, on battery, lid open): one
  HHKB keypress woke it after Apple menu → Sleep, and typing was correct after. This is the case the remote wakeup
  port changes: recovery keeps power saving on over USB, and before the port it powered the sensors down while
  suspended and never sent remote wakeup. Seen on the way: plugged into the MacBook while it slept, the keyboard
  wasn't usable until the user logged in and allowed the accessory (macOS accessory security; the recovery build's
  USB interfaces differ from main's, so macOS asks again).
- 2026-11-28: back to main from `667d968` (byte-identical to the build tested above). User: Vial keymap intact,
  every key works, bada's language keys work through tide (lease held; take now includes 無変換 for bada's new
  NonConvert binding). **`667d968` main is the first stable build** (docs/stable.md).
- 2026-11-28: **first production install.** Production keyboard PD-KB820BS rev A7 (`local/production-keyboard.json`,
  `stable_only`), stock A2.49 before. Stable `667d968` main, built with `ikarosu build --version 667d968` (differs
  from the test unit's image only in CRCs and the unit strings); `ikarosu flash`, batteries out. First ikarosu
  install on an A7: user reports every key registers and calibration is fine. bada's tide lease held; language
  keys work through bada. Seen: the first LED lights with Caps Lock and the second with Fn (dmk's default LED
  modes, kept by ikarosu; stock doesn't light them that way). PFU's Keymap Tool on the production keyboard shows
  ikarosu's notice keymap (A2.00 / IKAROSU / PLEASE USE / VIAL.ROCKS): `docs/images/official-tool-ikarosu.png`
  (metadata stripped), also in the README as the check for a successful install.
- 2026-11-28: history rewritten to remove the test keyboard's serial (git filter-repo; backup bundle in `local/`).
  Commit hashes from 2026-11-27 on changed; this log was updated to the new ones (`6dbf5e3` is now `667d968`).
  Installed images still carry the old hash in their dmk stamp (docs/stable.md).
- 2026-11-28: history rewritten again before publishing (internal planning documents and experiment notes removed;
  backup bundle in `local/`). Hashes changed again; this log, `stable.md` and `stable.json` use the new ones.

## 2026-11-28: ANSI compatibility mode (branch `ansi-compat`, main build)

- Feature: Fn+RShift enters layer 3 (the JIS keycaps as US keycodes), keys translated by position while LShift is
  held, orange LED blinks, tide refused; Esc, Fn, 半角, 英数/無変換, かな/変換, カタカナ and RShift leave the mode
  (docs/ansi-mode.md). Bank 2: 60,716 B. Installed on the test keyboard with `ikarosu flash` (tide paused).
- First test, on the Mac with a JIS input source: everything decoded as designed except the three `LSFT(kc)` keys
  (`^ @ :` alone typed `6 2 ;`). Cause: Shift and the key in the same NKRO report; macOS reads the bitmap in usage
  order, key (low usage) before modifier (0xE0+). Fix: `patches/0010-ikarosu-mk-mods-first.patch` (define
  `IKAROSU_MK_MODS_FIRST`): the modifier goes in its own report before the key, and is released after it.
- Fixed build (Bank 2 60,732 B, SHA-256 `81529154…e4848a32307`, dirty tree) installed on the test keyboard. On
  the Mac with U.S./ABC input sources the output still looked JIS: macOS keeps the HHKB's keyboard type as JIS
  (from its USB country code) and maps the key codes JIS-style under every input source. The firmware's output
  matched the design key for key, and `^ @ :` were fixed.
- On Windows with the Korean 2-set layout (US-ANSI symbols), user: **everything works**: every key alone and
  with LShift, the exit keys, the LED.
- 2026-11-28: `526aec1` main promoted to stable by the owner (docs/stable.md); tide refusal is host-tested only so
  far. Installed on the production keyboard (A7) from `ikarosu build --version 526aec1`.
- 2026-11-28: on the A7, Fn+RShift did nothing after the install: the stored Vial keymap from `667d968` (3 layers)
  was kept, so layer 3 and Fn+RShift were empty. `ikarosu reset-keymap` first got no reply: dmk has no handler for
  VIA `0x06`. The CLI now sends `0x0A` (dmk's reset of Vial storage to the build defaults); reset done.
- 2026-11-28: A7 after the reset, user: ANSI compatibility mode types as designed. **Tide refusal (bada loses the
  lease while the mode is on): unverified on hardware** (host-tested only).

## 2026-11-28: size optimization step 1 (`IKAROSU_TRIM`, patches/0011)

- Main build: Bank 2 58,952 B (was 60,732), RAM .bss 13,916 B (was 16,492; about 2.6 KiB free instead of 64 B).
  Installed on the test keyboard with `ikarosu flash` (tide paused). docs/optimization.md.
- User: everything works so far, including Bluetooth (profile selected over USB power). Not marked stable yet;
  the Vial keymap save path (live payload, re-hash before commit) has no explicit persistence test logged yet.

## 2026-11-28: presence chord, tide v2, state reporting removed (uncommitted build)

- Main build (Bank 2 56,400 B): A S D F presence chord gating E0, tide pairing and Vial writes; bada-tide v2 (paired
  HMAC sessions, encrypted events; v1 removed); `0xF0` diagnostics, Vial's matrix query and dmk's VIA custom handler
  removed (docs/presence.md, docs/tide.md). Installed on the test keyboard from `b299325` (no chord yet then).
- Reinstalled the same image with `ikarosu flash` to test the E0 gate: the CLI printed the chord prompt, the user
  held A S D F, E0 was accepted and the install completed (keyboard back as A2.00, same serial). **E0 presence gate
  verified on hardware.**
- Pairing sub-commands moved from 0x10/0x11 to 0x20/0x21: the first pairing succeeded on the keyboard, but its
  `55 55 F1 00 10 …` reply was indistinguishable from a key event (sub 0x10) and `tools/tide.py` dropped it,
  orphaning the slot. Rebuilt and reinstalled (chord again); unpair-all (chord) erased the orphan.
- **Tide v2 on hardware** (bada stopped, `tools/tide.py`): pair (chord) → slot 0; hello v2.0, features 0x31; auth
  (HMAC challenge-response) ok; encrypted state reply decrypts; 3 renewals, then expiry → no session. `--events`:
  英数, かな, 半角/全角, カタカナ and Caps Lock (Fn+Tab) down/up events decrypted correctly, sequence numbers contiguous,
  no drops. A stray LCmd press produced no event, as designed (not a language key).
- Seen: the first chord attempt for unpair and for pair each timed out after 60 s, and the retry succeeded both
  times. Possibly prompt timing (the user saw the request late); not yet explained.
- Every-key check (keyboard-health-check, HID mode, rebuilt with duplicate suppression and the Mac 英数/かな keys):
  every key registers once per press, 英数 (0x91), かな (0x90), カタカナ (0x88), 半角/全角 (0x35), ろ, ¥ included; media
  key (Fn layer) as consumer Play/Pause; no chatter. bada stopped, so nothing was taken.
- Vial via vial.rocks didn't work in practice: every remap needed a chord and none stuck, with the blue LED still
  blinking after the chord. Cause: the grant waited 10 s for vial.rocks' next write, which takes longer to pick in
  its UI. Fix: the chord unlocks Vial at once (`presence_grant_hook`). Also: ikarosu's own remap app
  (`remap-app/`, Vercel project `ikarosu-remap`) and `ikarosu remap`, and patches/0013 (dmk's `from_via_mods` fix,
  so LSFT(kc) reads back as written). Splash: `.teammirae` on the A row, `.com` on , . / ろ.
- Pending: install that build; remap app and `ikarosu remap` on hardware.
- 2026-11-28: `8082dae` main installed on the test keyboard (chord). User: every key works; PFU's keymap tool shows
  the new splash (A2.00 / IKAROSU / .TEAMMIRAE / .COM; `docs/images/official-tool-ikarosu.png` replaced). Pending:
  remap through the web app (ikarosu.teammirae.com).
- 2026-11-28: `2d29571` main installed on the test keyboard (chord). Remap app (ikarosu.teammirae.com): ordinary
  changes go through on the 10-minute unlock; adding BT 1 to base-layer G asked for a fresh hold (critical), and
  removing it shortly after did not, as designed while the 10 s critical window from that hold was still open. Fn+R
  (transparent → ordinary key) is not critical: the rule is keycode-based, not layer-based.
- Overnight from 2026-11-28: `2d29571` main on the test keyboard. User: the host woke from overnight sleep with
  the HHKB (overnight USB wake confirmed for this build).
- 2026-11-28: `2d29571` main installed on the production keyboard (A7) from `ikarosu build --version 2d29571`
  (Bank 2 56,904 B), `ikarosu flash` with the chord; bada's tide link paused during the install. Back as A2.00,
  same serial. bada still has the tide v1 translator, so bada has no link to this build until it gets tide v2.
  Pending: every-key and calibration check by the user.
- 2026-12-01: tide v2.1 (unpair one, `AA AA F1 22`; uncommitted tree on `6a800ee`, Bank 2 57,044 B) main installed
  on the test keyboard from `ikarosu build --variant main`, `ikarosu flash` with the chord; bada's tide link paused
  during the install. Back as A2.00, same serial. Pending: every-key and calibration check by the user; then
  pair → Forget → pair again in bada (`dev-tide-v2`) should reuse the same slot.
- 2026-12-01: tide v2.1 on the test keyboard with bada `dev-tide-v2` (installed): erase all (chord) → pair → slot 0
  → Forget (unpair one, no chord) → pair again → **slot 0** again. Forget frees the slot.
- 2026-12-01: `patches/0014` (upstream dmk savings: flash prefetch, scan tables in SRAM, computed mux address,
  shared Vial consumer table, no FreeRTOS mutexes, TinyUSB endpoint table 7) on `34183b7`, main, Bank 2 56,612 B,
  installed on the test keyboard (chord); bada's tide link paused during the install. Back as A2.00, same serial.
  Pending: every-key and calibration check, media keys in Vial, tide session.
- 2026-12-01: size-audit build (patches 0014 + 0015, LTO without the .RamFunc files, -nostartfiles, smaller
  ChaCha20, Vial unlock-status fix) on `34183b7` (dirty), main, Bank 2 45,492 B, installed on the test keyboard
  (chord); bada's tide link paused during the install. Back as A2.00, same serial. Pending: every-key and
  calibration check, Vial unlock shows only A S D F, media keys in Vial, tide session.
  User: **every key works** (keyboard-health-check).
- 2026-12-01: **dmk rebase** (`rebase-dmk-dev` `6cdd1ce`: pin team-mirae/dmk `dev` 226c3fc8 = upstream `dev`
  60f49591, patches rebuilt, 0016 no SW1 paranoid mode, 0017 no ST LL), main, Bank 2 49,132 B, installed on the
  test keyboard (chord); bada's tide link paused during the install. Back as A2.00, same serial. Runs upstream's
  scan timing (pipelined scanner, 2 µs row settle). Pending: every-key and calibration check (actuation compared
  with the previous build), Vial, tide.
  User: **it works.** This image is the reference build for the clean-room rewrite (tag `ref-dmk-6cdd1ce`).
- 2026-12-01: **first install of the clean-room firmware** (`firmware/`, `1d9d530`, main, bound, Bank 2 43,764 B,
  our own packer, container A2.50) on the test keyboard, USB only, batteries out, `ikarosu flash` with the chord;
  bada's tide link paused during the install. Updater accepted it; back as A2.00, same serial; the PFU `0x02`
  identity reply and the USB descriptors (Vial serial string) come from our own USB stack. Pending: every key,
  Vial unlock, tide, then E0 back to stock A2.49 and reinstall (proves the way back).
  **Result: failed.** From power-up, Control (matrix row 0, column 0: the first cell of every scan pass) chattered
  between pressed and released with no key touched (health checker: ~30 presses in 13 s, mostly held). Every Mac
  click became a right-click. The chord was unusable (Control never released), so E0 was out.
- 2026-12-01: **SW6 recovery with the clean-room firmware worked**: SW6 ON, plugged in, our startup erased its
  vector page and the keyboard came up in PFU's updater; SW6 OFF; `ikarosu flash` installed the reference build
  `ref-dmk-6cdd1ce` from the updater. Back as A2.00, same serial. Next: find why the first cell reads high in
  `firmware/` (raw-reading readout, compare with the reference) before any further install.
- 2026-12-01: **firmware/ `9bab759`** (op-amp warm-up before the first cell, 0xF0 diagnostic gated by SW5, SW1
  chord bypass), main, bound, Bank 2 44,992 B, installed on the test keyboard (chord; it was on the reference),
  USB only, SW1 and SW5 ON; tide paused during the install. Back as A2.00, same serial.
  `tools/calib.py` with nothing touched: warm-up min 429 ticks (107 µs), 0 ADC timeouts, 0 invalid samples over
  12,249 passes; pass ~1.04 ms (just over the 1 ms period). Ctrl: rest 273 (row-0 neighbours 121–369), threshold
  2199, readings over 60 s 257–289, 0 state changes; no key changed state. **The first-cell chatter is fixed.**
  User: every key, Vial and tide work.
- 2026-12-01: **E0 round trip with firmware/**: from `9bab759`, `ikarosu flash` of the official A2.49 (E0 granted
  by SW1, no chord) → stock A2.49; then E0 from stock → `9bab759` again. Both installs accepted, back as A2.00,
  same serial; scan timing normal right after (warm-up min 107 µs, no timeouts). The way back to stock works
  through our own USB and PFU code.
- 2026-12-01: firmware/ with the radio record and request log (`1cbc891`+request log, bound), batteries in, USB
  unplugged. Session A: battery → automatic select of profile 1, then Fn+Ctrl+1: both selects queued, polled and
  completed, no notification (profile 1 isn't bonded to this Mac; the Mac's bond is profile 2, "HHKB-Hybrid_2").
  Session B: Fn+Q → pair request completed, radio notification "pairing started"; the Mac listed
  "HHKB-Hybrid_1" as nearby. Then Fn+Ctrl+2: **typing over Bluetooth works**; the ¥ key feels normal. Found: on
  battery every RTOS-tick timing runs about 8 times slow (core clock 4 MHz, tick not reconfigured): slow pairing
  blink, log timestamps; fix in progress. The earlier "hang" was most likely this plus profile 1 having no host.
- 2026-12-01: firmware/ with the RTOS tick fix (SysTick on HCLK, 1 ms ticks) and the stored output choice,
  bound, installed on the test keyboard (SW1 bypass); tide paused during the install. Back as A2.00, same serial;
  scan healthy (warm-up min 107 µs, no ADC errors). Logs cleared. User: **every key works over Bluetooth**
  (profile 4; health checker log); radio record: 839 packets queued / 843 fetched, 0 overflows, 0 timeouts,
  0 SPI errors; output stayed Bluetooth after plugging USB in. "Held 0 ms" re-presses only while more than six
  keys were down (6-key rollover over Bluetooth, the 7th evicts the oldest, as stock). User: Fn+Ctrl+0 back to
  USB (nothing typed when unplugged), the power button on battery (off and wake), and the pairing blink speed all
  tested. Back on USB, batteries out.
- 2026-12-01: firmware/ with no rapid trigger, the 1.25 ms scan period and per-key chatter counters, bound,
  installed on the test keyboard (SW1 bypass, batteries out); tide paused during the install. Back as A2.00, same
  serial; pass 1017 µs within the 1250 µs period, warm-up min 107 µs, no ADC errors. Counters cleared for a day of
  normal typing (SW5 ON), then `calib.py chatter` (the user saw occasional drops/doubles on the dmk builds).
- 2026-12-01: same build (no rapid trigger, 1.25 ms scan period, chatter counters), USB: **waking the computer
  after a long idle works**. The Mac slept and the USB bus suspended; a key press woke it (USB remote wakeup), and
  typing resumed normally after the wake.
- 2026-12-02: chatter counters read before reinstalling (a day of typing on the no-RT, 1.25 ms build): 1,738 state
  changes over 44 keys, 2 short presses (T, /: released < 20 ms after the press), 1 quick re-press (T: pressed
  < 30 ms after the release). No key chattered.
- 2026-12-02: **firmware/ 1.0.0** (`1.0.0-d19c186`, tag `v1.0.0`; versions start here, `firmware/VERSION`), main,
  bound, Bank 2 47,744 B, installed on the test keyboard; tide paused during the install. Back as A2.00 (PFU's
  version, unchanged), same serial. GetKeymap read back from the keyboard: the splash shows `1.0.0` on the number
  row, then ikarosu / .teammirae / .com.
- 2026-12-02: **firmware/ 1.0.0 on the A7** (`1.0.0-d19c186`, `ikarosu build --version 1.0.0`, main, bound to the A7,
  Bank 2 47,744 B), first clean-room install on this keyboard (it ran a dmk-based build before);
  `ikarosu flash` with the chord; tide paused during the install. Back as A2.00, same serial.
  User (preliminary): **it works.**
- 2026-12-02: **firmware/ audit batch** (`1.0.0-4bf438d`, 20 commits after `v1.0.0`: settings saved on battery and
  CRC written last, stale replies dropped on mount, ADC-timeout recovery, tide writes outside the suspended
  scheduler, 0xF0 sub 0x07 stack readout, RAM/flash savings), main, bound, Bank 2 47,068 B, RAM 13,800 B static,
  installed on the test keyboard (A8) in one flash at the user's request (one-feature rule waived); E0 granted
  without the chord (SW1 bypass); tide paused during the install. Back as A2.00, same serial.
  Pending: every key and calibration, scan timing, battery profile save, Vial, tide, PFU tool, Bluetooth, stacks.
- 2026-12-02: `tools/typing-check.html` on the audit batch (A8), English pangrams: one double. K reported down,
  up 1.7 ms later, down again 0.9 ms after, released 100 ms later ("quickk"): a one-pass dip under the release
  line. The user has seen doubles on every board, possibly on stock too. Stock A2.49 in openhhkb's hybrid-emu
  (the A8's dumps) confirms both edges: press on two readings in a row (a re-read about 0.6 ms after the first),
  release on two readings a scan apart (about 20 ms in emulation, not checked on hardware); same thresholds
  (press >= T1 + 2, release <= T1 - 49). Next: edge confirmation in `firmware/` (press on 2 readings, release
  after 20 ms under the line).
- 2026-12-02: **firmware/ edge confirmation** (`1.0.0-ea82e61`, main, bound, Bank 2 47,124 B, RAM 13,928 B static)
  installed on the test keyboard (A8); E0 granted without the chord (SW1 bypass); tide paused during the install.
  Back as A2.00, same serial. Typing check (pangrams, `lllllllll`, home row, `znzn…`, Enter x4):
  every press one event, no doubles, shortest hold 32 ms (was 2 ms), median 120 ms (was 100: the 20 ms release
  confirmation); three re-presses 12-25 ms after the reported release on fast repeats, real gaps 32-45 ms.
  User: **all keys work**, feels more stable.
- 2026-12-02: **firmware/ 1.1.0, unbound** (`1.1.0-48e65ab`, main, no unit binding, Bank 2 47,148 B, RAM 13,928 B
  static) installed on the test keyboard (A8) with `ikarosu flash`; E0 granted without the chord (SW1 bypass); tide
  paused during the install. Back as A2.00; `ikarosu list` shows PD-KB820WS rev A8 and the same serial, now read from
  the keyboard's own EEPROM identity block (first install of an unbound image). User: **everything
  works**; the PFU keymap tool's splash shows 1.1.0. Tagged `v1.1.0` (`48e65ab`, the installed image).
- 2026-12-02: tide on 1.1.0 (A8): bada 0.4.2's Forget left a slot in use. Cause: the HHKB Keymap Tool was still
  open, so bada had paused its link ("HHKB Keymap Tool is running"); Forget then gives up after 5 s, drops its key and
  leaves the slot, and the note saying so is discarded outside `--tide-probe`. With the tool closed, through
  `Bada --tide-probe` (bada's link paused): erase all (chord) → pair (chord) → **slot 0** → Forget → "slot 0 freed
  on the keyboard" → pair (chord) → **slot 0**. Unpair one works on 1.1.0; bada left paired (slot 0).
- 2026-12-04: **firmware/ 1.1.0, unbound, on the A7** (`1.1.0-48e65ab`, tag `v1.1.0`, the image installed on the A8,
  Bank 2 47,148 B) with `ikarosu flash`; E0 granted with the A S D F chord; tide paused during the install. Back as
  A2.00; `ikarosu list` shows PD-KB820BS rev A7 and the same serial. User: **installed** (install succeeded). Pending:
  key and calibration check (user will revisit).
- 2026-12-06: A7 (1.1.0 unbound, DIP all OFF): `ikarosu list` shows PD-KB820BS rev A7, app A2.00, application
  running. The HHKB Keymap Tool stops at "Reading the keyboard information..." with its DIP-mode error ("When DIP
  switch 1 and 2 are set to on or when the HHKB setting mode ... is different to the one that is set with the DIP
  switches"). Cause: `firmware/` answers `0x06` with a constant `0x01` (Mac), while `0x05` reports SW1/SW2 OFF
  (HHK mode); the tool rejects the mismatch. The A8 runs with SW1 ON (Mac on stock), so it never showed. Keyboard
  otherwise fine; documented in CAUTION.md. Fix (user's call): `0x05` now always reports SW1 ON, SW2 OFF
  (Mac mode); SW3-SW6 as set; the SW1 chord bypass still reads the real switch.
- 2026-12-06: **firmware/ 1.1.1, unbound** (`1.1.1-a76f6e7`, main, Bank 2 47,148 B) installed on the A7 with
  `ikarosu flash`; E0 granted with the A S D F chord (DIP all OFF); tide paused during the install. Back as A2.00;
  `ikarosu list` shows PD-KB820BS rev A7 and the same serial. User: **the HHKB Keymap Tool now
  works** with DIP all OFF. Pending: key and calibration check.
- 2026-12-06: **firmware/ 1.1.1, unbound** (`1.1.1-a76f6e7`, main, Bank 2 47,148 B, the image installed on the A7)
  installed on the A8 with `ikarosu flash`, plugged straight into the Mac mini; E0 granted without the chord (SW1
  bypass); tide paused during the install. Back as A2.00; `ikarosu list` shows PD-KB820WS rev A8 and the same
  serial. User: **install success**, works for now. Pending: full key and calibration check.
- 2026-12-13: ANSI mode and the FileVault password (user: fails on both units since the dmk build, LED blinking,
  no RShift/Fn used). The A7's stored layer 3 equals the default. Found in a macOS 27.2 VM with a virtual HHKB
  replaying `firmware/`'s own reports: single keys are all right (96/96), but a key rolled after `@ ^ :` went out
  shifted (`@` then `a` typed `@A`), because the modified key's Shift stayed until its release. Fix in 1.1.2: the
  next key press ends a held modified key ([ansi-mode.md](ansi-mode.md)); the VM replay then types `@a`, `@2`,
  `2@`, `^a@`, `:s;`. Not yet confirmed as the cause on the real lock screen.
- 2026-12-13: **firmware/ 1.1.2, unbound** (`1.1.2-ac0d8ac`, main, Bank 2 47,524 B, RAM 13,940 B) installed on the
  A7 with `ikarosu flash`, on the UPS-backed USB chain of `local/power-check.json`; E0 granted with the A S D F
  chord; tide paused during the install and restored. Back as A2.00; `ikarosu list` shows PD-KB820BS rev A7 and the
  same serial. Pending: key and calibration check, and the password at the lock screen in ANSI mode.
- 2026-12-13: A7 on 1.1.2. User: **the password finally works** in ANSI mode at the lock screen, so the rollover
  after `@ ^ :` was the cause. Full key and calibration check not reported.
- 2026-12-13: **firmware/ 1.1.2, unbound** (`1.1.2-ac0d8ac`, main, Bank 2 47,524 B, the image installed on the A7)
  installed on the A8 with `ikarosu flash`, on the first Razer dock's hub (UPS-backed, chain confirmed by the user);
  E0 granted without the chord (SW1 bypass); tide paused during the install. Back as A2.00; `ikarosu list` shows
  PD-KB820WS rev A8 and the same serial. Pending: key and calibration check, and the password in ANSI mode.
- 2026-12-13: A8 on 1.1.2. It typed nothing after the install although USB and `ikarosu list` saw it: output was
  still set to Bluetooth (CAUTION.md); Fn+Ctrl+0 fixed it. User: **works**, the ¥ key feels fine, and ANSI mode
  types as expected. Full key and calibration check not reported.
- 2026-12-20: Two ANSI-mode Shift faults found by reading `firmware/` 1.1.2 (not seen on hardware): with LShift
  held, a roll from `'` (7, Shift lifted) to `a` typed `'a`, and LShift released and pressed again while `'` was
  held left the host with Shift held after everything was up. Fix in 1.1.3: the next key press ends a translated
  key too, and "Shift lifted" hides Shift instead of counting it down ([ansi-mode.md](ansi-mode.md)). Pending: an
  install and the sequences on hardware.
- 2026-12-20: **firmware/ 1.1.3, bound** (`1.1.3-969bef914dff`, main, Bank 2 47,692 B, RAM 13,948 B) installed with
  `ikarosu flash` on both units, one at a time on the same UPS-backed port (0x00111320, chain of 2026-11-28): the A7
  first (E0 granted with the A S D F chord), then the A8 (E0 granted without the chord). Both back as A2.00 with the
  same model, revision and serial. User: **successful install** on both, looks good so far. The ANSI Shift
  sequences were not reported individually.
