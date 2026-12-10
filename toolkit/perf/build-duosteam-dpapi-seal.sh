#!/usr/bin/env bash
# Reproducible build script for duosteam-dpapi-seal.exe (Win64 DPAPI ConnectCache sealer).
# Compiles toolkit/perf/duosteam_dpapi_seal.c using x86_64-w64-mingw32-gcc or llvm-mingw.
# Zero secrets are ever embedded; the helper reads entropy + token strictly from stdin.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
SRC="$SCRIPT_DIR/duosteam_dpapi_seal.c"
OUT="${1:-$REPO_ROOT/overlay/usr/local/libexec/duosteam-dpapi-seal.exe}"

if [ ! -f "$SRC" ]; then
    echo "ERROR: Missing source file: $SRC" >&2
    exit 1
fi

CC_BIN="${MINGW_CC:-}"
if [ -z "$CC_BIN" ]; then
    for cand in \
        x86_64-w64-mingw32-gcc \
        x86_64-w64-mingw32-clang \
        /opt/llvm-mingw/bin/x86_64-w64-mingw32-clang \
        /usr/local/llvm-mingw/bin/x86_64-w64-mingw32-clang; do
        if command -v "$cand" >/dev/null 2>&1 || [ -x "$cand" ]; then
            CC_BIN="$cand"
            break
        fi
    done
fi

if [ -z "$CC_BIN" ]; then
    echo "ERROR: No MinGW-w64 x86_64 compiler found (install mingw-w64 or llvm-mingw, or set MINGW_CC)." >&2
    exit 1
fi

mkdir -p "$(dirname "$OUT")"
echo "==> Building $OUT with $CC_BIN..."
"$CC_BIN" -O2 -s -Wall -Wextra -Werror "$SRC" -lcrypt32 -o "$OUT"
chmod 0755 "$OUT"

if command -v file >/dev/null 2>&1; then
    file "$OUT"
fi
if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$OUT"
fi
ls -lh "$OUT"
