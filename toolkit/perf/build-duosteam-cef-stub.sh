#!/usr/bin/env bash
# Reproducible build script for Pillar 1 Zero-CEF runtime components:
#   1. duosteam_cef_stub.exe  (<16 KiB Win64 PE32+ GUI stub via llvm-mingw / mingw-w64)
#   2. libduo_cef_guard.so    (ARM64 Cortex-A73 LD_PRELOAD guard via aarch64-linux-gnu-gcc)
#
# Usage:
#   bash toolkit/perf/build-duosteam-cef-stub.sh [OUTPUT_PATH_OR_DIR]
#   bash toolkit/perf/build-duosteam-cef-stub.sh --install
#
# Default output dir: /root/duo-build/pillar1-cef-stub/
# Device install dir: /usr/local/lib/duosteam/
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
STUB_SRC="$SCRIPT_DIR/duosteam_cef_stub.c"
GUARD_SRC="$SCRIPT_DIR/duo_cef_guard.c"

DEFAULT_OUT_DIR="/root/duo-build/pillar1-cef-stub"
INSTALL_DIR="/usr/local/lib/duosteam"
MAX_STUB_BYTES=16384

DO_INSTALL=0
OUT_STUB="$DEFAULT_OUT_DIR/duosteam_cef_stub.exe"
OUT_GUARD="$DEFAULT_OUT_DIR/libduo_cef_guard.so"
BUILD_GUARD=1

for arg in "$@"; do
    case "$arg" in
        --install)
            DO_INSTALL=1
            ;;
        --stub-only)
            BUILD_GUARD=0
            ;;
        -h|--help)
            echo "Usage: $0 [--install] [--stub-only] [OUTPUT_EXE_OR_DIR]"
            echo "  Default stub   : $DEFAULT_OUT_DIR/duosteam_cef_stub.exe"
            echo "  Default guard  : $DEFAULT_OUT_DIR/libduo_cef_guard.so"
            echo "  Install dir    : $INSTALL_DIR"
            exit 0
            ;;
        *)
            if [[ "$arg" == *.exe ]]; then
                OUT_STUB="$arg"
                OUT_GUARD="$(dirname "$arg")/libduo_cef_guard.so"
            else
                OUT_STUB="$arg/duosteam_cef_stub.exe"
                OUT_GUARD="$arg/libduo_cef_guard.so"
            fi
            ;;
    esac
done

if [ ! -f "$STUB_SRC" ]; then
    echo "ERROR: Missing source file: $STUB_SRC" >&2
    exit 1
fi

CC_BIN="${MINGW_CC:-}"
if [ -z "$CC_BIN" ]; then
    for cand in \
        /root/fex2612_build/llvm-mingw/bin/x86_64-w64-mingw32-clang \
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
    echo "ERROR: No MinGW-w64 x86_64 compiler found (install llvm-mingw or mingw-w64, or set MINGW_CC)." >&2
    exit 1
fi

mkdir -p "$(dirname "$OUT_STUB")"
echo "==> Building $OUT_STUB with $CC_BIN..."
"$CC_BIN" \
    -Os -s -nostdlib -fno-builtin \
    -fno-asynchronous-unwind-tables -fno-ident \
    -ffunction-sections -fdata-sections \
    -Wall -Wextra -Werror \
    -Wl,--subsystem,windows,-e,WinMainCRTStartup,--gc-sections \
    "$STUB_SRC" -lkernel32 -o "$OUT_STUB"

chmod 0755 "$OUT_STUB"

SIZE_BYTES="$(wc -c < "$OUT_STUB" | tr -d ' ')"
echo "==> Built PE size: ${SIZE_BYTES} bytes (limit: ${MAX_STUB_BYTES} bytes)"
if [ "$SIZE_BYTES" -gt "$MAX_STUB_BYTES" ]; then
    echo "ERROR: $OUT_STUB exceeds ${MAX_STUB_BYTES}-byte budget (${SIZE_BYTES} bytes)" >&2
    exit 1
fi

if command -v file >/dev/null 2>&1; then
    file "$OUT_STUB"
fi
if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$OUT_STUB"
fi
ls -lh "$OUT_STUB"

if [ "$BUILD_GUARD" -eq 1 ]; then
    if [ ! -f "$GUARD_SRC" ]; then
        echo "ERROR: Missing source file: $GUARD_SRC" >&2
        exit 1
    fi
    ARM64_CC_BIN="${ARM64_CC:-}"
    if [ -z "$ARM64_CC_BIN" ]; then
        if [ "$(uname -m)" = "aarch64" ] && command -v gcc >/dev/null 2>&1; then
            ARM64_CC_BIN="gcc"
        elif command -v aarch64-linux-gnu-gcc >/dev/null 2>&1; then
            ARM64_CC_BIN="aarch64-linux-gnu-gcc"
        fi
    fi
    if [ -z "$ARM64_CC_BIN" ]; then
        echo "ERROR: No ARM64 C compiler found (install gcc-aarch64-linux-gnu or set ARM64_CC)." >&2
        exit 1
    fi
    mkdir -p "$(dirname "$OUT_GUARD")"
    echo "==> Building $OUT_GUARD with $ARM64_CC_BIN..."
    "$ARM64_CC_BIN" \
        -O2 -mcpu=cortex-a73 -shared -fPIC -s \
        -Wall -Wextra -Werror \
        "$GUARD_SRC" -o "$OUT_GUARD" -ldl
    chmod 0755 "$OUT_GUARD"
    if command -v file >/dev/null 2>&1; then
        file "$OUT_GUARD"
    fi
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$OUT_GUARD"
    fi
    ls -lh "$OUT_GUARD"
fi

if [ "$DO_INSTALL" -eq 1 ]; then
    echo "==> Installing Pillar 1 Zero-CEF artifacts to $INSTALL_DIR..."
    mkdir -p "$INSTALL_DIR"
    install -m 0755 "$OUT_STUB" "$INSTALL_DIR/duosteam_cef_stub.exe"
    if [ "$BUILD_GUARD" -eq 1 ]; then
        install -m 0755 "$OUT_GUARD" "$INSTALL_DIR/libduo_cef_guard.so"
    fi
    ls -lh "$INSTALL_DIR/duosteam_cef_stub.exe" "$INSTALL_DIR/libduo_cef_guard.so" 2>/dev/null || ls -lh "$INSTALL_DIR/duosteam_cef_stub.exe"
fi
