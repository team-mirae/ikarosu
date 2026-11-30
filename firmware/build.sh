#!/usr/bin/env bash
# Build the clean-room firmware (firmware/) in the ikarosu-toolchain Docker image.
# Output: firmware/build/ikarosu-fw.elf and .bin. IKAROSU_VARIANT=main (default) or recovery.
set -euo pipefail
FW="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
VARIANT="${IKAROSU_VARIANT:-main}"

# Identity version (platform.md, Image identity): commit date and short hash, or yy.mm.dd-dev.
if VERSION="$(git -C "$FW" log -1 --format=%cd --date=format:%y.%m.%d 2>/dev/null)-$(git -C "$FW" rev-parse --short=7 HEAD 2>/dev/null)"; then
  :
else
  VERSION="$(date +%y.%m.%d)-dev"
fi
VERSION="${IKAROSU_VERSION:-$VERSION}"

for m in FreeRTOS-Kernel tinyusb; do
  [[ -e "$FW/third_party/$m/LICENSE.md" || -e "$FW/third_party/$m/LICENSE" ]] || {
    echo "third_party/$m missing: git submodule update --init firmware/third_party/$m" >&2; exit 1; }
done

echo "version: $VERSION, variant: $VARIANT"
docker run --rm -e VERSION="$VERSION" -e VARIANT="$VARIANT" -v "$FW":/fw -w /fw ikarosu-toolchain bash -c '
  set -euo pipefail
  rm -rf build
  cmake -G Ninja -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake \
        -DIKAROSU_VERSION="$VERSION" -DIKAROSU_VARIANT="$VARIANT" >/dev/null
  cmake --build build 2>&1 | grep -vE "^\[[0-9]+/[0-9]+\] (Building|Linking)" || true
  test -f build/ikarosu-fw.bin
  arm-none-eabi-size build/ikarosu-fw.elf
'
ls -l "$FW/build/ikarosu-fw.elf" "$FW/build/ikarosu-fw.bin"
