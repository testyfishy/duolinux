#!/bin/bash
# Cross-build and deploy the universal DuoLinux Unity IL2CPP runtime optimizer
# shim (toolkit/perf/duo_unity_opt.c -> /usr/local/lib/duosteam/shims/unity/version.dll).
#
# Usage:
#   bash toolkit/perf/build-unity-opt.sh [--out PATH] [--deploy [--host root@10.55.0.1] [--key /root/.ssh/duo_key]]
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT_DLL="${OUT_DLL:-/tmp/duo_unity_opt.dll}"
DEPLOY="0"
HOST="${DUO_HOST:-root@10.55.0.1}"
SSH_KEY="${DUO_KEY:-/root/.ssh/duo_key}"
LLVM_MINGW_DIR="${LLVM_MINGW_DIR:-}"

while [ $# -gt 0 ]; do
    case "$1" in
        --out) OUT_DLL="$2"; shift 2 ;;
        --deploy) DEPLOY="1"; shift ;;
        --host) HOST="$2"; shift 2 ;;
        --key) SSH_KEY="$2"; shift 2 ;;
        --llvm-mingw) LLVM_MINGW_DIR="$2"; shift 2 ;;
        *) echo "ERROR: unknown argument: $1" >&2; exit 2 ;;
    esac
done

resolve_cc() {
    if [ -n "$LLVM_MINGW_DIR" ] && [ -x "$LLVM_MINGW_DIR/bin/x86_64-w64-mingw32-clang" ]; then
        echo "$LLVM_MINGW_DIR/bin/x86_64-w64-mingw32-clang"
        return 0
    fi
    for cand in \
        "/root/fex2611_build/llvm-mingw/bin/x86_64-w64-mingw32-clang" \
        "/root/fex2612_build/llvm-mingw/bin/x86_64-w64-mingw32-clang" \
        "/opt/llvm-mingw/bin/x86_64-w64-mingw32-clang" \
        "$(command -v x86_64-w64-mingw32-clang 2>/dev/null || true)" \
        "$(command -v x86_64-w64-mingw32-gcc 2>/dev/null || true)"; do
        if [ -n "$cand" ] && [ -x "$cand" ]; then
            echo "$cand"
            return 0
        fi
    done
    echo "ERROR: x86_64-w64-mingw32-clang/gcc not found" >&2
    exit 1
}

CC="$(resolve_cc)"
echo "=== Building duo_unity_opt.dll with ${CC} ==="
"$CC" -O3 -Wall -Wextra -Wno-unused-function -Wno-cast-function-type-mismatch -Wno-unused-but-set-global \
    -shared -s \
    "$REPO/toolkit/perf/duo_unity_opt.c" \
    "$REPO/toolkit/perf/duo_unity_opt.def" \
    -o "$OUT_DLL" \
    -Wl,--enable-stdcall-fixup

ls -lh "$OUT_DLL"
sha256sum "$OUT_DLL"

if [ "$DEPLOY" = "1" ]; then
    echo "=== Deploying to ${HOST}:/usr/local/lib/duosteam/shims/unity/version.dll ==="
    ssh -n -i "$SSH_KEY" -o BatchMode=yes -o ConnectTimeout=10 "$HOST" "mkdir -p /usr/local/lib/duosteam/shims/unity"
    scp -i "$SSH_KEY" -o BatchMode=yes -o ConnectTimeout=10 "$OUT_DLL" "${HOST}:/usr/local/lib/duosteam/shims/unity/version.dll.new"
    ssh -n -i "$SSH_KEY" -o BatchMode=yes -o ConnectTimeout=10 "$HOST" "chmod 0755 /usr/local/lib/duosteam/shims/unity/version.dll.new && mv -f /usr/local/lib/duosteam/shims/unity/version.dll.new /usr/local/lib/duosteam/shims/unity/version.dll && sha256sum /usr/local/lib/duosteam/shims/unity/version.dll"
fi
