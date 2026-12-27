#!/usr/bin/env bash
# Reproducible build script for duosteam_mf_probe.exe (Win64 Media Foundation Venus V4L2 probe).
# Compiles toolkit/perf/duosteam_mf_probe.c via llvm-mingw or mingw-w64 x86_64 toolchain.
# Outputs outside git by default (/root/duo-build/pillar2-duosteam/duosteam_mf_probe.exe).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$SCRIPT_DIR/duosteam_mf_probe.c"
OUT="${1:-/root/duo-build/pillar2-duosteam/duosteam_mf_probe.exe}"

if [ ! -f "$SRC" ]; then
    echo "ERROR: Missing source file: $SRC" >&2
    exit 1
fi

CC_BIN="${MINGW_CC:-}"
if [ -z "$CC_BIN" ]; then
    for cand in \
        /root/fex2611_build/llvm-mingw/bin/x86_64-w64-mingw32-clang \
        /opt/llvm-mingw/bin/x86_64-w64-mingw32-clang \
        /usr/local/llvm-mingw/bin/x86_64-w64-mingw32-clang \
        x86_64-w64-mingw32-clang \
        x86_64-w64-mingw32-gcc; do
        if command -v "$cand" >/dev/null 2>&1 || [ -x "$cand" ]; then
            CC_BIN="$cand"
            break
        fi
    done
fi

if [ -z "$CC_BIN" ]; then
    echo "ERROR: No MinGW-w64 / llvm-mingw x86_64 compiler found (set MINGW_CC)." >&2
    exit 1
fi

mkdir -p "$(dirname "$OUT")"
echo "==> Building $OUT with $CC_BIN..."
"$CC_BIN" -O2 -s -Wall -Wextra -Werror "$SRC" -lmfplat -lmfreadwrite -lmfuuid -lole32 -o "$OUT"
chmod 0755 "$OUT"

if command -v file >/dev/null 2>&1; then
    file "$OUT"
fi
if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$OUT"
fi
ls -lh "$OUT"
