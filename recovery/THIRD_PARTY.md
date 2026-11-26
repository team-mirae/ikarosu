# Third-party material in `recovery/`

| Path | Source | License |
|---|---|---|
| `keyboard/config.h` | Derived from [aroum/dmk](https://github.com/aroum/dmk) `keyboards/hhkb/config.h` | MIT, see `LICENSE.dmk` |
| `keymap/factory-profile0.json` | openhhkb `analysis/hhkb-hybrid-jis/factory-keymap.json` | CC0 |
| `tests/captures/*.jsonl` | openhhkb `analysis/hhkb-hybrid-jis/captures/`, real keyboard serial redacted | CC0 |
| `tests/reference/openhhkb_usb_descriptors.h` | openhhkb `firmware-src/src/usb_descriptors.h` | CC0 |
| `keyboard/modules/pfu/pfu_proto.c` | Reply layouts follow openhhkb's `hhkb_proto.c` | CC0 |

dmk itself is a submodule (`third_party/dmk`, MIT). At build time it is copied to `build/dmk`, `patches/` are applied
to the copy, and dmk's HHKB modules (`ec`, `hybrid`, `dip_switch`, `indicators_system`) are used unchanged.
The official PFU firmware (`vendor/`, ignored) and anything packed from it never enter git.
