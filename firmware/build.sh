#!/usr/bin/env bash
# Build the clean-room firmware (firmware/) in the ikarosu-toolchain Docker image.
#
#   firmware/build.sh                                            # main, not bound: reports the keyboard's own identity
#   IKAROSU_VARIANT=recovery firmware/build.sh
#   IKAROSU_UNIT=local/<unit>.json firmware/build.sh            # bound to that unit, packed into a .hfb
#   IKAROSU_SCAN_WARMUP_USB_US=50 firmware/build.sh             # op-amp warm-up sweep (ec-scan.md question 8)
#   IKAROSU_RADIO_PULSE_US=500 firmware/build.sh                 # attention pulse length (hybrid.md 5.6)
#
# IKAROSU_SCAN_WARMUP_USB_US / IKAROSU_SCAN_WARMUP_BAT_US: the op-amp warm-up in µs (default 100 / 200, the spec
# values). Only for the warm-up sweep; set IKAROSU_VERSION too so the hardware log can tell the builds apart.
#
# IKAROSU_RADIO_PULSE_US: the attention pulse on PB6 in µs, 50-10000 (default 1600, hybrid.md 5.6). Only to try
# other lengths on hardware (500 is the value the spec names); set IKAROSU_VERSION too.
#
# IKAROSU_UNIT: a unit file (relative to the repository root, or absolute) with type_number, revision, serial and
# optionally usb_identity_override (firmware/tools/unit_identity.py). It is read on the host; its values reach
# build/generated/ikarosu_unit.h (gitignored) through a CMake initial-cache file in build/. The serial is never
# printed and never part of a file name.
#
# Output (firmware/build/): ikarosu-fw.elf/.bin/.map, plus
#   bound:   ikarosu-fw-<variant>-<type>-bound.bin and, with vendor/HHKB820_FW_JP_A249.hfb, ...-bound.hfb
#   unbound: ikarosu-fw-<variant>-unbound.bin and, with vendor/HHKB820_FW_JP_A249.hfb, ...-unbound.hfb (1.1.0 on:
#            binding is optional; the PFU 0x02 reply comes from the keyboard's factory identity block in its EEPROM)
set -euo pipefail
FW="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$FW/.." && pwd)"
VARIANT="${IKAROSU_VARIANT:-main}"
UNIT="${IKAROSU_UNIT:-}"
OFFICIAL="$ROOT/vendor/HHKB820_FW_JP_A249.hfb"

# Version (platform.md, Image identity): firmware/VERSION (semantic version, bumped by hand per release), then the
# commit: 1.0.0-abc1234, or 1.0.0-dev outside git. The PFU keymap tool's splash shows the part before the '-'.
SEMVER="$(tr -d ' \n' < "$FW/VERSION")"
[[ "$SEMVER" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "firmware/VERSION must be x.y.z, not '$SEMVER'" >&2; exit 1; }
if HASH="$(git -C "$FW" rev-parse --short=7 HEAD 2>/dev/null)"; then
  VERSION="$SEMVER-$HASH"
else
  VERSION="$SEMVER-dev"
fi
VERSION="${IKAROSU_VERSION:-$VERSION}"

for m in FreeRTOS-Kernel tinyusb; do
  [[ -e "$FW/third_party/$m/LICENSE.md" || -e "$FW/third_party/$m/LICENSE" ]] || {
    echo "third_party/$m missing: git submodule update --init firmware/third_party/$m" >&2; exit 1; }
done

rm -rf "$FW/build"
mkdir -p "$FW/build"
if [[ -n "$UNIT" ]]; then
  [[ "$UNIT" = /* ]] || UNIT="$ROOT/$UNIT"
  python3 "$FW/tools/unit_identity.py" "$UNIT" --cmake "$FW/build/unit.cmake" --name-file "$FW/build/unit.name" \
    --variant "$VARIANT"
  NAME="$(cat "$FW/build/unit.name")"
else
  echo "note: IKAROSU_UNIT not set: not bound to a keyboard; the image reports the keyboard's own identity (EEPROM)." >&2
  echo "# no unit: identity from the keyboard's EEPROM" > "$FW/build/unit.cmake"
  NAME="ikarosu-fw-$VARIANT-unbound"
fi

echo "version: $VERSION, variant: $VARIANT"
WARM_USB="${IKAROSU_SCAN_WARMUP_USB_US:-}"
WARM_BAT="${IKAROSU_SCAN_WARMUP_BAT_US:-}"
[[ -z "$WARM_USB$WARM_BAT" ]] || echo "warning: op-amp warm-up override: USB ${WARM_USB:-100} us, battery ${WARM_BAT:-200} us (sweep build)" >&2
PULSE="${IKAROSU_RADIO_PULSE_US:-}"
[[ -z "$PULSE" ]] || echo "warning: attention pulse override: $PULSE us (default 1600 us; hybrid.md 5.6)" >&2
docker run --rm -e VERSION="$VERSION" -e VARIANT="$VARIANT" -e WARM_USB="$WARM_USB" -e WARM_BAT="$WARM_BAT" \
  -e PULSE="$PULSE" \
  -v "$FW":/fw -w /fw ikarosu-toolchain bash -c '
  set -euo pipefail
  cmake -G Ninja -S . -B build -C build/unit.cmake -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake \
        -DIKAROSU_VERSION="$VERSION" -DIKAROSU_VARIANT="$VARIANT" \
        -DIKAROSU_SCAN_WARMUP_USB_US="$WARM_USB" -DIKAROSU_SCAN_WARMUP_BAT_US="$WARM_BAT" \
        -DIKAROSU_RADIO_PULSE_US="$PULSE" >/dev/null
  cmake --build build 2>&1 | grep -vE "^\[[0-9]+/[0-9]+\] (Building|Linking)" || true
  test -f build/ikarosu-fw.bin
  arm-none-eabi-size build/ikarosu-fw.elf
'
cp "$FW/build/ikarosu-fw.bin" "$FW/build/$NAME.bin"
ls -l "$FW/build/ikarosu-fw.elf" "$FW/build/$NAME.bin"

if [[ -f "$OFFICIAL" ]]; then
  if [[ -n "$UNIT" ]]; then
    python3 "$FW/tools/pack_hfb.py" --bank2 "$FW/build/ikarosu-fw.bin" --official "$OFFICIAL" \
      --out "$FW/build/$NAME.hfb" --require-bound
  else
    python3 "$FW/tools/pack_hfb.py" --bank2 "$FW/build/ikarosu-fw.bin" --official "$OFFICIAL" \
      --out "$FW/build/$NAME.hfb"
  fi
else
  echo "warning: $OFFICIAL not found: no .hfb packed (the nRF section comes from PFU's official file)" >&2
fi
