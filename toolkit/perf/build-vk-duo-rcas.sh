#!/usr/bin/env bash
# Build native ARM64 (Cortex-A73) Phase C performance shims & Vulkan FP16 RCAS layer:
#   - libduo_sched.so          (universal SM6125 big.LITTLE scheduler, A53->A73 remap & managed-mem THP guard)
#   - libVkLayer_duo_rcas.so   (zero-dependency opt-in Vulkan FP16 RCAS post-sharpen layer, default DUO_VK_RCAS=0)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_DIR="${1:-$SCRIPT_DIR/out-arm64}"
CC="${ARM64_CC:-aarch64-linux-gnu-gcc}"
mkdir -p "$OUT_DIR"

if command -v glslangValidator >/dev/null 2>&1; then
    echo "==> Rebuilding SPIR-V C headers with glslangValidator..."
    for stage in vert frag comp; do
        glslangValidator -V --target-env vulkan1.1 "$SCRIPT_DIR/rcas.$stage" -o "$OUT_DIR/rcas_$stage.spv"
        python3 - "$OUT_DIR/rcas_$stage.spv" "$SCRIPT_DIR/rcas_${stage}_spv.h" "rcas_${stage}_spv" <<'PY'
import struct, sys
data = open(sys.argv[1], "rb").read()
assert len(data) % 4 == 0
words = struct.unpack(f"<{len(data)//4}I", data)
with open(sys.argv[2], "w", encoding="utf-8") as f:
    f.write(f"/* Auto-generated SPIR-V for {sys.argv[3]} ({len(words)} words) */\n")
    f.write(f"static const uint32_t {sys.argv[3]}[] = {{\n")
    for i in range(0, len(words), 8):
        f.write("    " + ", ".join(f"0x{w:08x}u" for w in words[i:i+8]) + ",\n")
    f.write("};\n")
PY
    done
fi

echo "==> Compiling libduo_sched.so (ARM64 Cortex-A73)..."
"$CC" -O3 -mcpu=cortex-a73 -shared -fPIC -Wall -Wextra \
    "$SCRIPT_DIR/duo_sched.c" -o "$OUT_DIR/libduo_sched.so" -ldl -lpthread

echo "==> Compiling libVkLayer_duo_rcas.so (ARM64 Cortex-A73, zero external deps)..."
"$CC" -O3 -mcpu=cortex-a73 -shared -fPIC -fvisibility=hidden -Wall -Wextra \
    -I"$SCRIPT_DIR" \
    "$SCRIPT_DIR/vk_layer_duo_rcas.c" -o "$OUT_DIR/libVkLayer_duo_rcas.so" -lpthread

ls -lh "$OUT_DIR/libduo_sched.so" "$OUT_DIR/libVkLayer_duo_rcas.so"
