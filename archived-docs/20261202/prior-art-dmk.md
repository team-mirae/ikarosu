> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# Prior art: aroum/dmk

<https://github.com/aroum/dmk> (MIT, Hybrid protocol module MIT © l3tnun). It is FreeRTOS keyboard firmware that
already runs on the **stock STM32L072 of HHKB Classic and Hybrid**, in Bank 2, keeping PFU's Bank 1 updater.
The ANSI Hybrid is hardware-verified. **The JIS Hybrid (our PD-KB820WS) builds (`HHKB_JIS`) but is untested on
hardware.** Read 2026-11-26. Its HHKB docs are in `keyboards/hhkb/docs/en/`.

## What it settles for us

| Our open question | dmk's answer (theirs, mostly from ANSI hardware) |
|---|---|
| Who receives `E1`–`E3` | **Bank 1** (the PFU updater, `0x08000000`–`0x0800FFFF`). On Hybrid it also forwards the nRF section to the nRF52832 over SPI. |
| What Bank 1 checks | The nRF checks its section (header, CRC16, MD5). If the nRF rejects it, **Bank 1 also refuses** to mark Bank 2 bootable. So an installable Hybrid `.hfb` must carry the **genuine nRF section** from the official update; dmk patches only the STM32 part locally. |
| Bank 2 boot flag | EEPROM byte `0x08080360` = `0x01` means Bank 2 is valid/bootable (Hybrid). Classic uses `0x08080348` and `0x08080370`. |
| Returning to stock | "SW6 recovery": the app, started with DIP SW6 ON, erases Bank 2's first 128-byte page (the vector table) and resets. Bank 1 then can't boot Bank 2, stays in updater mode, and the official Keymap Tool installs the stock `.hfb`. Verified on hardware. |
| EEPROM layout | `0x08080000`–`0x080817FF`. Factory EC thresholds at `0x08081000`–`0x080813FF` (board-specific, never copy between boards). dmk's own data from `0x08081500`. |
| ROM DFU | Short the right-hand pads of **R6 and R85** while plugging in USB, which pulls BOOT0 high and gives `0483:df11`. Dump commands are in their `backup-restore.md`. |
| SWD | 5 pads by "CN3" (`GND NRST VCC` / `SWCLK SWDIO`) on the Classic. Not yet located on our board. Our CN3 is the FPC connector, so check whether the pads are there. |
| Key scanning | EC matrix driver (`keyboards/hhkb/modules/ec/`), with factory thresholds read from EEPROM. |

## Where our board differs from dmk's docs

- MCU: dmk says **STM32L072CZY6** (192 KB). Ours reads **STM32L072RBT6** (LQFP64, 128 KB), so there is no "Bank 3".
- Radio: dmk says Taiyo Yuden EYSHCNZWZ. Ours is a **Kaga FEI EC2832**. Both are nRF52832.
- JIS Hybrid matrix and EEPROM threshold layout are unverified in dmk. Our photos and hardware could close that gap
  (they ask for exactly this in `models.md`).

## Consequences for goal 1 (recovery image)

- Our approach still holds: the image keeps the PFU USB identity and protocol, so the official tool sees it, reads
  an old version and accepts the official `.hfb` the user loads by hand. dmk's image instead changes the USB identity, which is why the tool can't see it.
- On `E0`, the simplest correct handoff is dmk's verified SW6 mechanism: invalidate Bank 2 and reset into Bank 1.
  Whether the stock app does the same, or hands off without erasing, is the narrowed Q2.
- Installing our image through the tool needs a `.hfb` = official A2.49 nRF section + our STM32 section (dmk's
  `patch_hybrid_hfb.py` / HTML patcher show the layout). The official file stays in `vendor/`, never in git.
- The keymap module and EC driver are references for the typing part. Taking code is fine under MIT if the
  copyright notices are kept. If we vendor anything, keep it in a separate directory with its LICENSE.
