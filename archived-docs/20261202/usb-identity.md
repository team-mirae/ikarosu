> **ARCHIVED CAUTION:** this is an archived snapshot of `docs/` from 2026-12-02 and may not match the current code. Current documentation is in `docs/`.

# USB identity override (non-default build option)

By default every image presents the stock identity: `04fe:0022`, "PFU Limited" / "HHKB-Hybrid", JIS country code
15, with descriptors byte-identical to stock A2.49. That is what lets PFU's keymap tool see the keyboard, and it
is the only identity the ways back to stock have been proven with.

For experiments, `scripts/build.sh` can present another USB identity instead:

```sh
IKAROSU_HID_VID=<vid> IKAROSU_HID_PID=<pid> ./scripts/build.sh
```

| Variable | Default | Meaning |
|---|---|---|
| `IKAROSU_HID_VID`, `IKAROSU_HID_PID` | unset | Hex. Setting either enables the override (both are required) |
| `IKAROSU_HID_BCD` | `0001` | Hex `bcdDevice` |
| `IKAROSU_HID_COUNTRY` | `15` | Decimal HID country code of the keyboard interface (15 = Japan, 13 = ISO, 33 = US) |
| `IKAROSU_HID_MANUFACTURER`, `IKAROSU_HID_PRODUCT` | stock strings | Printable ASCII, up to 31 characters |

Only these fields change. The interfaces, their reports, the PFU vendor channel and the keymap stay as they are.
Outputs get a suffix (`build/ikarosu-<variant>-hid-<vid>-<pid>-jis.hfb`), the build prints a warning, and the
identity is recorded in `local/identities.json` so `ikarosu list` can still find the keyboard.

## Consequences

- **PFU's keymap tool can't see the keyboard.** The way back to stock is `ikarosu flash` with the official file,
  or **SW6** (see [CAUTION.md](../CAUTION.md)).
- **`tools/kbid.py --check` can't find it either** (it looks for `04fe:0022`). Run the check before installing.
- **Only use an ID you are entitled to.** Presenting another vendor's VID/PID breaks the USB-IF's rules.
- `ikarosu flash` warns before installing an identity override. Production keyboards refused them until the
  test/production rules were dropped on 2026-12-01 ([stable.md](stable.md), [test-keyboard.md](test-keyboard.md)).
