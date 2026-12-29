#!/usr/bin/env bash
# Reproducible ARM64 Cortex-A73 build script for duo-mem-reclaim (proactive MADV_PAGEOUT reclaimer).
#
# Usage:
#   bash toolkit/perf/build-duo-mem-reclaim.sh [OUTPUT_PATH_OR_DIR]
#   bash toolkit/perf/build-duo-mem-reclaim.sh --install
#   bash toolkit/perf/build-duo-mem-reclaim.sh --native [OUTPUT_PATH_OR_DIR]
#
# Default output: /root/duo-build/opt-ram-boot/duo-mem-reclaim
# Device install: /usr/local/sbin/duo-mem-reclaim
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC_FILE="$SCRIPT_DIR/duo_mem_reclaim.c"

DEFAULT_OUT_DIR="/root/duo-build/opt-ram-boot"
INSTALL_PATH="/usr/local/sbin/duo-mem-reclaim"

DO_INSTALL=0
NATIVE_BUILD=0
OUT_BIN="$DEFAULT_OUT_DIR/duo-mem-reclaim"

for arg in "$@"; do
    case "$arg" in
        --install)
            DO_INSTALL=1
            ;;
        --native)
            NATIVE_BUILD=1
            ;;
        -h|--help)
            echo "Usage: $0 [--install] [--native] [OUTPUT_BIN_OR_DIR]"
            echo "  Default output : $DEFAULT_OUT_DIR/duo-mem-reclaim"
            echo "  Install path   : $INSTALL_PATH"
            exit 0
            ;;
        *)
            if [ -d "$arg" ] || [[ "$arg" == */ ]]; then
                OUT_BIN="${arg%/}/duo-mem-reclaim"
            else
                OUT_BIN="$arg"
            fi
            ;;
    esac
done

if [ ! -f "$SRC_FILE" ]; then
    echo "ERROR: Missing source file: $SRC_FILE" >&2
    exit 1
fi

CC_BIN=""
CFLAGS=(-O2 -std=gnu11 -Wall -Wextra -Werror)

if [ "$NATIVE_BUILD" -eq 1 ]; then
    CC_BIN="${CC:-gcc}"
else
    CC_BIN="${ARM64_CC:-}"
    if [ -z "$CC_BIN" ]; then
        if [ "$(uname -m)" = "aarch64" ] && command -v gcc >/dev/null 2>&1; then
            CC_BIN="gcc"
        elif command -v aarch64-linux-gnu-gcc >/dev/null 2>&1; then
            CC_BIN="aarch64-linux-gnu-gcc"
        fi
    fi
    CFLAGS+=(-mcpu=cortex-a73 -s)
fi

if [ -z "$CC_BIN" ] || ! command -v "$CC_BIN" >/dev/null 2>&1; then
    echo "ERROR: Compiler '$CC_BIN' not found (install gcc-aarch64-linux-gnu or set ARM64_CC)." >&2
    exit 1
fi

mkdir -p "$(dirname "$OUT_BIN")"
echo "==> Building $OUT_BIN with $CC_BIN..."
"$CC_BIN" "${CFLAGS[@]}" "$SRC_FILE" -o "$OUT_BIN"
chmod 0755 "$OUT_BIN"

if command -v file >/dev/null 2>&1; then
    file "$OUT_BIN"
fi
if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$OUT_BIN"
fi
ls -lh "$OUT_BIN"

if [ "$DO_INSTALL" -eq 1 ]; then
    echo "==> Installing $OUT_BIN -> $INSTALL_PATH..."
    install -d -m 0755 "$(dirname "$INSTALL_PATH")"
    install -m 0755 "$OUT_BIN" "$INSTALL_PATH"
    ls -lh "$INSTALL_PATH"
fi
