# Re-engineering plan: rebase, then a clean-room ikarosu

Status (2026-12-02): Phases 0-4 done for the main build: the clean-room firmware is **1.0.0** (tag `v1.0.0`), the
main firmware on the test keyboard and what `ikarosu build` makes for main. The recovery image stays on dmk until
the new firmware has proven reliable (Phase 5 not started). Started 2026-12-01. The hardware rules in CLAUDE.md and CAUTION.md apply to
every step: experimental images go to the test keyboard only, one feature (plus hard dependencies) per flash,
every install logged in docs/hardware-log.md.

## Goal

ikarosu stops depending on dmk's source and on ST's BSD-3-Clause and Apache-2.0 code. Every behaviour the
keyboard has today is reimplemented in this repository from written behaviour specs, not from reading the code.
dmk (aroum, MIT) stays credited as the origin of the design. What remains third-party is MIT only: FreeRTOS and
TinyUSB.

dmk is MIT, so a clean room isn't a legal requirement (MIT allows copying with the notice). It is how we choose to
work: we get code we understand and can size, and a written spec for every behaviour.

## Where we are (measured 2026-12-01, main build)

- dmk pin `4a83f9da` (upstream `main`), 168 commits behind upstream `dev`. team-mirae/dmk `dev` has upstream
  `dev` merged (`226c3fc8`). Our changes to dmk: `patches/0001`–`0015`.
- Bank 2: 45,492 of 65,536 B (with 0014 + 0015). Recovery: 33,304 B.
- What the main build compiles (`build/build.log`):

| Origin | Files | License | Rewrite? |
|---|---|---|---|
| dmk core | `core/{hooks,keyboard,main,memory}`, `drivers/{adc,app_usb_tinyusb,gpio,led,usb,usb_descriptors}`, `features/{ec_curve,layers,vial}` | MIT | yes |
| dmk HHKB modules | `ec/{classic_matrix,ec_settings,matrix,rapid_trigger}`, `hybrid/{hybrid,hybrid_stop}`, `dip_switch`, `indicators_system`, `via_settings/hhkb_keymap_storage` (~3,500 lines) | MIT | yes |
| dmk platform | `platforms/stm32l072/{platform,syscalls}`, startup, linker script `stm32l072_bank2.ld`, FreeRTOS port `freertos_port/port` | MIT | yes (port: see below) |
| ST LL drivers | `stm32l0xx_ll_{adc,gpio,pwr,rcc,utils}.c` + headers | **BSD-3-Clause** | remove |
| CMSIS device | `system_stm32l0xx.c` (`SystemInit`, `SystemCoreClock`), `stm32l072xx.h` | **Apache-2.0** | replace |
| CMSIS core | `core_cm0plus.h` (NVIC, SysTick, SCB inlines) | **Apache-2.0** | replace |
| FreeRTOS | `heap_4`, `list`, `queue`, `tasks` | MIT | keep |
| TinyUSB | `tusb`, `usbd`, `usbd_control`, `hid_device`, `tusb_fifo`, `dcd_stm32_fsdev` | MIT | keep |
| ours | `recovery/keyboard/modules/pfu/*` (PFU channel, calibration, presence, tide, crypto, ANSI, Vial gate, USB identity) | MIT | already ours |

Facts that shrink the license work:
- **BSD-3 (ST LL):** no `LL_` function is in the image; the linker drops all five files. The only use is four
  header inlines in `dmk_core/drivers/gpio.c` (`LL_GPIO_SetPinMode`, `SetPinPull`, `SetPinSpeed`,
  `SetPinOutputType`).
- **Apache-2.0 (CMSIS):** in the image: `SystemInit` (16 B) and `SystemCoreClock`, plus register definitions
  and core inlines from headers.
- Don't generate register headers from ST's SVD (its own license). Use the reference manual RM0376 and the
  Cortex-M0+ architecture manual.

## Phase 0: finish the current work

- The size-audit flash (patches 0014 + 0015, the Vial unlock fix): user's checks (every key, calibration, Vial
  unlock shows only A S D F, media keys in Vial, tide), then record in docs/upstream-sync.md, docs/optimization.md
  and docs/hardware-log.md, commit, push.

## Phase 1: rebase onto upstream `dev`

Gives the reference behaviour the rewrite is checked against.

1. Bump `third_party/dmk` to team-mirae/dmk `dev` (contains upstream `dev`).
2. Rebuild `patches/` on it. Known work:
   - 0008 (remote wakeup): drop; take upstream's version whole (docs/upstream-sync.md says so), flag still from
     `pfu_usb.c`.
   - `b209eb96`: new patch to keep embedding our `vial.json` (CMake would otherwise FATAL_ERROR without
     `via.json`).
   - `8f83a596` + `e4ef9689` SW1 paranoid mode: disable or move off SW1. Our units run SW1 ON; as is, it turns
     off the PFU channel (E0 / `ikarosu flash`), Vial and tide.
   - `633d6f57` (DF/TO, system selectors replaced): redo 0011's selector removal against it.
   - 0011, 0014, 0015: upstream reformatted those files; redo by hand. Some 0014 items are upstream now
     (drop those hunks; keep our endpoint max 7 for Vial OUT 0x06).
   - Re-run `scripts/check_ramfunc.py`; update its allow-list only with a reason.
3. Remove ST LL (BSD-3): our own `gpio` helpers (four functions), stop compiling the LL `.c` files and drop the
   include path. The image should be byte-identical apart from what moved; diff the disassembly.
4. Build both variants, host tests, flash the test keyboard, full checks. That image is **the reference**:
   tag it (e.g. `ref-dmk-<commit>`), keep its `.elf`, map, descriptors and a Vial/EEPROM dump.
5. Record every upstream commit taken, departed or deferred in docs/upstream-sync.md (one table row each).
   The scan-timing commits (`86fba293`, `1afeba47`, `e2f6cee6`) are deferred: one flash each with calibration
   checks, or leave them to the spec phase.

## Phase 2: behaviour specs (spec writers only)

Spec writers read the patched dmk tree (Phase 1's reference) and write `docs/spec/`. They describe behaviour,
never code. No code, no identifiers copied beyond names that are part of an interface (VIA/Vial command ids,
EEPROM field names we already publish).

One file per module, each with: purpose; inputs and outputs; state and its lifetime (RAM, EEPROM); timing and
priorities; edge cases; what ikarosu's patches change; and test vectors (captured from the reference build where
possible).

| Spec | Covers |
|---|---|
| `tasks.md` | tasks, priorities, stacks, queues, who owns what; startup order |
| `platform.md` | clocks (HSI16→PLL 32 MHz, VOS range 1, flash latency + prefetch), CRS/HSI48 for USB, SysTick, vector table in Bank 2, `.RamFunc` copy, bootloader jump, Bank 2 vector-page erase (SW6) |
| `ec-scan.md` | EC matrix scan: mux addressing, row/column order, settle times, ADC sequence, OpAmp, JIS populated map, SOF lock, scan rate |
| `calibration.md` | factory calibration use (ours), baselines, thresholds, rapid trigger, actuation, what EEPROM holds |
| `keys.md` | key processing: layers, transparency, hold-tap, combos, macros, LSFT(kc) ordering (0010), report building incl. NKRO bitmap (0003), consumer keys |
| `hybrid.md` | battery vs USB power, Bluetooth module link and profiles (Fn+Ctrl+0-4, Fn+Q), STOP mode, wake, no automatic sleep (0007), USB wake (0005/0008) |
| `usb.md` | descriptors per variant (byte-exact), interfaces/endpoints, suspend/resume/remote wakeup, report queueing and retries |
| `vial.md` | every VIA/Vial command we answer, keycode translation tables, unlock (our gate), keymap/EEPROM storage format |
| `eeprom.md` | the full data-EEPROM map: PFU's words, calibration, dmk settings, keymap slots, tide pairing slots |
| `indicators.md` | LEDs: modes, heartbeat, Caps/Fn, ANSI-mode blink, LED override (0009) |
| `dip.md` | DIP switch reads and what each switch does (SW6 recovery, SW1/SW5 keyboard modes) |

Spec review: a second reader checks each spec against the reference on hardware or in host tests, not against
the code alone.

## Phase 3: clean-room implementation (implementers only)

- Implementers never see `third_party/dmk` or the reference sources: their inputs are `docs/spec/`, this repo's
  own code (`recovery/keyboard/modules/pfu/*`), RM0376, the ARM manuals, and the FreeRTOS/TinyUSB APIs.
  With agents: a separate agent per module whose brief forbids reading `third_party/dmk`, the reference worktree
  and docs/upstream-sync.md's code excerpts. Spec writers and implementers never share an agent or a context.
- Layout: `firmware/` (new tree): `platform/` (our register header `stm32l072_regs.h`, startup, `SystemInit`,
  linker script, Cortex-M0+ inlines), `core/`, `hhkb/`, `usb/`, `vial/`, plus our existing modules moved in.
  `third_party/` keeps only FreeRTOS and TinyUSB (as submodules, pinned).
- Build: our own CMake (or Makefile) in `firmware/`, same Docker toolchain, same flags (`-Os`, LTO with the
  `.RamFunc` files excluded, `-nostartfiles`), same budget checks and `check_ramfunc.py`.
- FreeRTOS Cortex-M0 port: dmk ships its own copy; FreeRTOS's upstream `GCC/ARM_CM0` port is MIT, so take that
  from FreeRTOS itself rather than re-deriving it.

## Phase 4: equivalence and hardware rollout

- Host differential tests (`firmware/tests/`): the same inputs to the reference and the new code (scan sample
  streams, key event sequences, keymaps, Vial/VIA requests, PFU requests, tide sessions); outputs must match:
  HID reports and their order, Vial replies, EEPROM writes.
  The reference runs from Phase 1's build or from captured traces, never from implementers' reading of its code.
- Byte-exact checks: USB descriptors per variant, EEPROM layout, Vial definition blob.
- Hardware, one module per flash, test keyboard only, in this order:
  1. platform + startup + register header (no behaviour change; CMSIS gone)
  2. USB glue and descriptors
  3. Vial/VIA and keymap storage
  4. key processing (layers, hold-tap, combos, report building)
  5. indicators, DIP
  6. EC scan
  7. calibration and rapid trigger
  8. Hybrid power and Bluetooth (last: risk of a keyboard that looks dead; keep the other keyboard plugged in)

  Each: every key, calibration, the CAUTION.md checks, the hardware log.
- A module can ship in a mixed image (new module + remaining dmk) only if its interface to the rest is the
  spec's; otherwise group it with its hard dependencies.
- Production keyboards: only after the whole new tree has passed every check on the test keyboard and a commit is
  in docs/stable.json (docs/stable.md).

## Phase 5: cut over

- Remove `third_party/dmk`, `patches/`, `scripts/build.sh`'s patch step and the ST/CMSIS paths.
- `CREDITS.md` (decided 2026-12-01): dmk by aroum (MIT), the origin of ikarosu's design and behaviour, with its
  copyright notice; l3tnun's Hybrid protocol (MIT); FreeRTOS and TinyUSB. README credit stays.
- Binary releases carry no notices (decided 2026-12-01). MIT asks for the notice in "all copies or substantial
  portions", which covers binaries while MIT code is in them: until FreeRTOS and TinyUSB are gone too, a release
  should still point to CREDITS.md (one line in the release notes is enough).
- Update CLAUDE.md (repository table, build commands, "never edited in place" rule), docs/upstream-sync.md
  (from then on, upstream dmk changes are read as behaviour reports and folded into `docs/spec/`, then
  implemented clean), docs/optimization.md, CAUTION.md if any recovery path changes.
- PFU's official firmware stays the way back (CAUTION.md "Ways back to stock"); nothing here touches Bank 1,
  option bytes or ROM DFU.

## Decided

- Credits live in `CREDITS.md`; binary releases carry no notice files (see Phase 5 for the MIT caveat).
- **Strict clean room** (2026-12-01), for performance as much as licensing: dmk is general, ikarosu is
  hardware-specific. Spec writers read dmk; implementers never do (separate people or agents, briefs that forbid
  `third_party/dmk`, `patches/` and dmk's repositories). Specs describe what the HHKB Professional HYBRID JIS
  must do, not how dmk does it, so the implementation can be built for this one board.
- **The new tree is `firmware/`.**
- **Equivalence for intended behaviour, not for bugs** (2026-12-01): the first `firmware/` build reproduces what the
  reference is meant to do (`ref-dmk-6cdd1ce`). Bugs and accidental behaviour (junk sent for unhandled keycodes,
  hangs on faults, unset interrupt priorities, wasted EEPROM writes, and the like) are not kept: the spec says the
  correct behaviour and marks it as a deliberate difference, so Phase 4's equivalence tests expect it. Changes to
  intended behaviour (new features, different policies) go on the "Later" list in `docs/spec/README.md`.
- **Scan timing:** the reference keeps upstream's timing (accepted on hardware 2026-12-01).
- **The recovery variant stays as it is** (built from dmk with `patches/`) until the new firmware has been proven
  reliable on hardware. It is the fallback during the whole rollout; it moves to the new tree last, if at all.

## Open decisions for the user

- None at the moment.
