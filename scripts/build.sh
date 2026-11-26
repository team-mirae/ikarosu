#!/usr/bin/env bash
# Build the ikarosu recovery image on top of a pinned, patched copy of dmk, inside the Docker toolchain.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/build"
SRC="$OUT/dmk"

mkdir -p "$OUT"
rm -f "$OUT"/ikarosu-recovery-bank2.*
rsync -a --delete --exclude build --exclude .venv --exclude .git "$ROOT/third_party/dmk/" "$SRC/"
for p in "$ROOT"/patches/*.patch; do
  [[ -e "$p" ]] || continue
  patch -s -p1 -d "$SRC" < "$p"
done
# dmk's HHKB modules are reused unchanged; ours sit beside them in the keyboard dir.
KBD="$OUT/keyboard"
rsync -a --delete "$ROOT/recovery/keyboard/" "$KBD/"
for m in ec hybrid dip_switch indicators_system; do
  rsync -a "$SRC/keyboards/hhkb/modules/$m" "$KBD/modules/"
done
# VIA/Vial is off: keep only via_settings' header-only storage guard on the include path.
mkdir -p "$KBD/modules/via_settings_headers"
cp "$SRC/keyboards/hhkb/modules/via_settings/settings_storage_guard.h" "$KBD/modules/via_settings_headers/"
echo '# headers only' > "$KBD/modules/via_settings_headers/module.cmake"

docker run --rm -v "$ROOT":/src -w /src ikarosu-toolchain bash -c '
  set -euo pipefail
  B=/src/build/cmake
  rm -rf "$B"
  cmake -G "Unix Makefiles" -S /src/build/dmk -B "$B" -DKEYBOARD=hhkb -DKEYBOARD_DIR=/src/build/keyboard \
        -DMCU=stm32l072 -DCMAKE_BUILD_TYPE=MinSizeRel -DDEFINE=HHKB_HYBRID,HHKB_JIS >/dev/null
  cmake --build "$B" -j"$(nproc)" > /src/build/build.log 2>&1 || { grep -E "error|undefined" /src/build/build.log | sort -u | head -40; exit 1; }
  grep -E "warning:" /src/build/build.log | sort -u || true
  ELF=$(ls "$B"/dmk_*stm32l072* | grep -v "\.bin$" | head -1)
  cp "$ELF.bin" /src/build/ikarosu-recovery-bank2.bin
  cp "$ELF" /src/build/ikarosu-recovery-bank2.elf
  arm-none-eabi-size "$ELF"
'
ls -l "$OUT/ikarosu-recovery-bank2.bin"

# Pack into an installable container: our Bank 2 + the official A2.49 nRF section (local only, never committed).
VENDOR_HFB="$ROOT/vendor/HHKB820_FW_JP_A249.hfb"
if [[ -f "$VENDOR_HFB" ]]; then
  rm -f "$OUT/ikarosu-recovery-jis.hfb"
  python3 "$ROOT/third_party/dmk/tools/hhkb/patch_hybrid_hfb.py" --layout jis \
    "$OUT/ikarosu-recovery-bank2.bin" "$VENDOR_HFB" "$OUT/ikarosu-recovery-jis.hfb"
  ls -l "$OUT/ikarosu-recovery-jis.hfb"
else
  echo "vendor/HHKB820_FW_JP_A249.hfb not found: skipping .hfb packing"
fi
