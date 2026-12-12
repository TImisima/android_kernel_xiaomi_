#!/bin/bash
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
cd "$src"
SRC="$src"
SCRIPT_DIR="$src/psyche"
OUT="$src/out"
BUILD="$OUT/kernel"
JOBS=${JOBS:-$(nproc)}
export ARCH=arm64 LLVM=1 LOCALVERSION=""
DTS_DEFINES=(-DPSYCHE_STAGE=6 -DPSYCHE_USB_TYPEC)
PSYCHE_STAGE=6
VARIANT=""
mkdir -p "$BUILD"
echo "==================================================================="
if [[ -n "$VARIANT" ]]; then
    RAW_DTB="$OUT/sm8250-xiaomi-psyche-6.18-${VARIANT}-raw.dtb"
    FINAL_DTB="$OUT/sm8250-xiaomi-psyche-6.18-${VARIANT}.dtb"
else
    RAW_DTB="$OUT/sm8250-xiaomi-psyche-6.18-raw.dtb"
    FINAL_DTB="$OUT/sm8250-xiaomi-psyche-6.18.dtb"
fi
DTB_INC="$SRC/arch/arm64/kernel/psyche-probe-dtb.inc"

echo "DT stage: PSYCHE_STAGE=$PSYCHE_STAGE (${DTS_DEFINES[*]})"
cpp -nostdinc \
    -I"$SRC/include" \
    -I"$SRC/arch/arm64/boot/dts" \
    -I"$SRC/arch/arm64/boot/dts/qcom" \
    -undef -x assembler-with-cpp "${DTS_DEFINES[@]}" \
    "$SRC/arch/arm64/boot/dts/qcom/sm8250-xiaomi-psyche-6.18.dts" \
    | dtc -I dts -O dtb -o "$RAW_DTB" - 2> "$OUT/dtc-warnings.txt"
# Board files must be warning-free (upstream sm8250.dtsi/pm8150*.dtsi warnings are inherited).
if grep -i 'warning\|error' "$OUT/dtc-warnings.txt" | grep -v '/arch/arm64/boot/dts/qcom/\(sm8250\|pm8150[bl]\?\)\.dtsi:' | grep -q .; then
    echo "ERROR: board DTS warnings:" >&2
    grep -i 'warning\|error' "$OUT/dtc-warnings.txt" | grep -v '/arch/arm64/boot/dts/qcom/\(sm8250\|pm8150[bl]\?\)\.dtsi:' >&2
    exit 1
fi

python3 "$SCRIPT_DIR/prepare-coloros-dtb.py" "$RAW_DTB" "$FINAL_DTB" --ufs-ice

DTB_BYTES=$(stat -c %s "$FINAL_DTB")
echo "Transformed DTB: $FINAL_DTB ($DTB_BYTES bytes)"
if (( DTB_BYTES > 262144 )); then
    echo "ERROR: DTB size $DTB_BYTES exceeds psyche_probe_tree SZ_256K (262144)" >&2
    exit 1
fi

python3 - "$FINAL_DTB" "$DTB_INC" <<'PY'
from pathlib import Path
import sys

data = Path(sys.argv[1]).read_bytes()
lines = [
    "\t" + ", ".join(f"0x{b:02x}" for b in data[start:start + 16]) + ",\n"
    for start in range(0, len(data), 16)
]
rendered = "".join(lines)
target = Path(sys.argv[2])
if not target.exists() or target.read_text(encoding="utf-8") != rendered:
    target.write_text(rendered, encoding="utf-8", newline="\n")
PY
echo "Verified compile-time embedded DTB include: $DTB_INC"
cp psyche/defconfig "$BUILD/.config"
make O="$BUILD" olddefconfig
make O="$BUILD" -j"$JOBS" Image modules
mkdir -p "$OUT/modules"
find "$BUILD" -type f -name '*.ko' -exec cp {} "$OUT/modules/" \;
for m in "$SCRIPT_DIR"/external/*; do
  dir="$OUT/$(basename "$m")"
  mkdir -p "$dir"
  cp -a "$m/." "$dir/"
  args=()
  case "$m" in
    */ext-kgsl) args+=(KGSL_PATH="$dir" KERNEL_SRC="$SRC");;
    */ext-touch) args+=(CONFIG_TOUCHSCREEN_ST_FTS_V521_SPI=m EXTRA_CFLAGS=-DCONFIG_TOUCHSCREEN_SUPPORT_NEW_GAME_MODE);;
  esac
  make -C "$BUILD" M="$dir" -j"$JOBS" "${args[@]}" modules
  find "$dir" -name '*.ko' -exec cp {} "$OUT/modules/" \;
done
cp "$BUILD/arch/arm64/boot/Image" "$OUT/Image"
llvm-strip --strip-debug "$OUT"/modules/*.ko
echo "Built $(find "$OUT/modules" -name '*.ko' | wc -l) modules"
