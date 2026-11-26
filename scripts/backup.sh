#!/bin/bash
# Read-only backup of the STM32L072 over its ROM DFU bootloader (keyboard started with BOOT0 high via R6/R85).
# Only uploads (-U): nothing is written to the chip. Never add -D or option-byte writes here: lowering read
# protection mass-erases the chip, including PFU's updater, which can't be replaced.
# Output: dumps/<date>-<serial>/ (gitignored). Usage: scripts/backup.sh <serial-label>
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LABEL="${1:?usage: scripts/backup.sh <serial-label>}"
OUT="$ROOT/dumps/$(date +%Y%m%d-%H%M%S)-$LABEL"

dfu-util -l | grep -q "0483:df11" || { echo "no STM32 ROM DFU device (0483:df11): short R6/R85 while plugging in" >&2; exit 1; }
dfu-util -l
mkdir -p "$OUT"
dfu-util -d 0483:df11 -a 0 -s 0x08000000:131072 -U "$OUT/flash-128k.bin"
dfu-util -d 0483:df11 -a 2 -s 0x08080000:6144 -U "$OUT/eeprom-6k.bin"
dfu-util -d 0483:df11 -a 1 -s 0x1FF80000:32 -U "$OUT/option-bytes.bin"

python3 - "$OUT" "$ROOT/vendor/HHKB820_FW_JP_A249.hfb" <<'PY'
import hashlib, os, sys
out, hfb = sys.argv[1], sys.argv[2]
f = open(f"{out}/flash-128k.bin", "rb").read()
e = open(f"{out}/eeprom-6k.bin", "rb").read()
o = open(f"{out}/option-bytes.bin", "rb").read()
print(f"flash {len(f)} B, eeprom {len(e)} B, option bytes {len(o)} B")
if os.path.exists(hfb):
    stock = open(hfb, "rb").read()[4:0x10004]
    print("Bank 2 == official A2.49:", f[0x10000:0x20000] == stock)
print("EEPROM factory-table marker 0x1310:", e[0x1310:0x1312].hex(), "(aaaa = valid)")
print("Bank 2 boot flag 0x360:", e[0x360:0x364].hex())
print("RDP byte (option bytes[0]):", hex(o[0]), "(0xaa = level 0, no read protection)")
with open(f"{out}/SHA256SUMS", "w") as s:
    for n in ("flash-128k.bin", "eeprom-6k.bin", "option-bytes.bin"):
        s.write(hashlib.sha256(open(f"{out}/{n}", "rb").read()).hexdigest() + "  " + n + "\n")
print("saved to", out)
PY
chmod -R a-w "$OUT"
