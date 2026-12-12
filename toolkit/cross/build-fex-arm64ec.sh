#!/bin/bash
# Cross-build, validate, atomically deploy, and roll back upstream FEX-Emu
# ARM64EC (libarm64ecfex.dll) and WOW64 (libwow64fex.dll) PE DLLs for Hangover
# Wine on Retroid Pocket Duo Lite (SM6125, Cortex-A73 ARMv8.0-A).
#
# Usage:
#   bash toolkit/cross/build-fex-arm64ec.sh [--ref FEX-2612.1] [--cpu cortex-a73] [--out-dir PATH]
#   bash toolkit/cross/build-fex-arm64ec.sh --deploy [--host root@10.55.0.1] [--key /root/.ssh/duo_key]
#   bash toolkit/cross/build-fex-arm64ec.sh --rollback [--host root@10.55.0.1] [--key /root/.ssh/duo_key]
#   bash toolkit/cross/build-fex-arm64ec.sh --status [--host root@10.55.0.1] [--key /root/.ssh/duo_key]
#   bash toolkit/cross/build-fex-arm64ec.sh --validate-only [--out-dir PATH]
#
# Notes:
#   - Uses official mstorsjo/llvm-mingw (LLVM 23.1.7+ UCRT) to cross-compile
#     arm64ec-w64-mingw32 (libarm64ecfex.dll) and aarch64-w64-mingw32 (libwow64fex.dll).
#   - LTO is intentionally disabled (-DENABLE_LTO=False): LLVM-MinGW static
#     libc++.a / ARM64EC EC-mangled symbols and WOW64 inline-asm thunks fail
#     COFF ThinLTO linking (matches upstream FEX Data/nix/cmake_configure_woa*.sh).
#   - Deploy preserves original Hangover 11.16 DLLs in /opt/duosteam/fex-orig-backup/
#     (never overwritten if already present) and swaps DLLs atomically via temp+mv.
#   - Does NOT touch /opt/duosteam/wine-11.16-ntsync/ (ntdll.so, wineserver,
#     winewayland.so) or user Wine prefixes.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
FEX_REF="${FEX_REF:-FEX-2612.1}"
TUNE_CPU="${FEX_TUNE_CPU:-cortex-a73}"
WORK_DIR="${FEX_WORK_DIR:-/root/fex2612_build}"
OUT_DIR="${FEX_OUT_DIR:-$WORK_DIR/out}"
LLVM_MINGW_DIR="${LLVM_MINGW_DIR:-}"
LLVM_MINGW_RELEASE="${LLVM_MINGW_RELEASE:-20261202}"
LLVM_MINGW_TARBALL="llvm-mingw-${LLVM_MINGW_RELEASE}-ucrt-ubuntu-22.04-x86_64.tar.xz"
LLVM_MINGW_URL="https://github.com/mstorsjo/llvm-mingw/releases/download/${LLVM_MINGW_RELEASE}/${LLVM_MINGW_TARBALL}"

HOST="${DUO_HOST:-root@10.55.0.1}"
SSH_KEY="${DUO_KEY:-}"
MODE="build"
DEPLOY_AFTER_BUILD="0"
TARGET_WINE_DIR="/usr/lib/wine/aarch64-windows"
BACKUP_DIR="/opt/duosteam/fex-orig-backup"

while [ $# -gt 0 ]; do
    case "$1" in
        --ref)
            FEX_REF="$2"
            shift 2
            ;;
        --cpu)
            TUNE_CPU="$2"
            shift 2
            ;;
        --work-dir)
            WORK_DIR="$2"
            OUT_DIR="$WORK_DIR/out"
            shift 2
            ;;
        --out-dir)
            OUT_DIR="$2"
            shift 2
            ;;
        --llvm-mingw)
            LLVM_MINGW_DIR="$2"
            shift 2
            ;;
        --host)
            HOST="$2"
            shift 2
            ;;
        --key)
            SSH_KEY="$2"
            shift 2
            ;;
        --deploy)
            MODE="deploy"
            shift
            ;;
        --build-and-deploy)
            MODE="build"
            DEPLOY_AFTER_BUILD="1"
            shift
            ;;
        --rollback)
            MODE="rollback"
            shift
            ;;
        --status)
            MODE="status"
            shift
            ;;
        --validate-only)
            MODE="validate"
            shift
            ;;
        -h|--help)
            sed -n '2,23p' "$0"
            exit 0
            ;;
        *)
            echo "ERROR: unknown argument: $1" >&2
            exit 2
            ;;
    esac
done

resolve_ssh_key() {
    if [ -n "$SSH_KEY" ]; then
        return 0
    fi
    for cand in /root/.ssh/duo_key "$HOME/.ssh/duo_key" "$HOME/.ssh/duo_ssh_key"; do
        if [ -f "$cand" ]; then
            SSH_KEY="$cand"
            return 0
        fi
    done
    echo "ERROR: SSH key not found (pass --key PATH)" >&2
    exit 1
}

ssh_cmd() {
    resolve_ssh_key
    ssh -i "$SSH_KEY" -o BatchMode=yes -o ConnectTimeout=10 "$HOST" "$@"
}

scp_cmd() {
    resolve_ssh_key
    scp -i "$SSH_KEY" -o BatchMode=yes -o ConnectTimeout=10 "$@"
}

resolve_llvm_mingw() {
    if [ -n "$LLVM_MINGW_DIR" ] && [ -x "$LLVM_MINGW_DIR/bin/arm64ec-w64-mingw32-clang++" ]; then
        return 0
    fi
    for cand in \
        "$WORK_DIR/llvm-mingw" \
        "/root/fex2611_build/llvm-mingw" \
        "/opt/llvm-mingw" \
        "$HOME/llvm-mingw"; do
        if [ -x "$cand/bin/arm64ec-w64-mingw32-clang++" ] && [ -x "$cand/bin/aarch64-w64-mingw32-clang++" ]; then
            LLVM_MINGW_DIR="$cand"
            return 0
        fi
    done

    echo "=== Downloading official llvm-mingw ${LLVM_MINGW_RELEASE} (UCRT) ==="
    mkdir -p "$WORK_DIR"
    local tmp_tar="$WORK_DIR/${LLVM_MINGW_TARBALL}.part"
    curl -fSL -o "$tmp_tar" "$LLVM_MINGW_URL"
    mv -f "$tmp_tar" "$WORK_DIR/${LLVM_MINGW_TARBALL}"
    rm -rf "$WORK_DIR/llvm-mingw"
    mkdir -p "$WORK_DIR/llvm-mingw"
    tar -xf "$WORK_DIR/${LLVM_MINGW_TARBALL}" --strip-components=1 -C "$WORK_DIR/llvm-mingw"
    LLVM_MINGW_DIR="$WORK_DIR/llvm-mingw"
}

tag_slug() {
    echo "${FEX_REF#FEX-}" | tr '/: ' '___'
}

ec_dll_path() {
    echo "$OUT_DIR/libarm64ecfex-$(tag_slug)-a73.dll"
}

wow64_dll_path() {
    echo "$OUT_DIR/libwow64fex-$(tag_slug)-a73.dll"
}

validate_local_config() {
    local cfg_overlay="$REPO/overlay/etc/fex-emu/Config.json"
    local cfg_mirror="$REPO/out/device-config/etc-fex-emu/Config.json"
    if [ -f "$cfg_overlay" ] && [ -f "$cfg_mirror" ]; then
        python3 - "$cfg_overlay" "$cfg_mirror" <<'PY'
import json, sys
a = open(sys.argv[1], "rb").read()
b = open(sys.argv[2], "rb").read()
assert a == b, f"FEX Config.json mirror drift: {sys.argv[1]} != {sys.argv[2]}"
assert b"\r" not in a, "CRLF found in Config.json"
d = json.loads(a.decode("utf-8"))
assert "Config" in d and isinstance(d["Config"], dict), "Invalid Config.json root"
print("FEX Config.json syntax & mirror parity OK:", sorted(d["Config"].keys()))
PY
    fi
}

validate_dlls() {
    local ec_dll wow_dll
    ec_dll="$(ec_dll_path)"
    wow_dll="$(wow64_dll_path)"

    echo "=== Validating built FEX DLLs ==="
    for dll in "$ec_dll" "$wow_dll"; do
        if [ ! -f "$dll" ]; then
            echo "FAIL: missing built DLL: $dll (run without --validate-only to build)" >&2
            exit 1
        fi
        local sz
        sz="$(stat -c %s "$dll")"
        if [ "$sz" -lt 2000000 ]; then
            echo "FAIL: suspiciously small DLL ($sz bytes): $dll" >&2
            exit 1
        fi
    done

    local ec_file wow_file
    ec_file="$(file "$ec_dll")"
    wow_file="$(file "$wow_dll")"
    echo "  $ec_file"
    echo "  $wow_file"
    echo "$ec_file" | grep -q "PE32+ executable.*DLL" || { echo "FAIL: invalid PE32+ ARM64EC DLL" >&2; exit 1; }
    echo "$wow_file" | grep -q "PE32+ executable.*ARM64" || { echo "FAIL: invalid PE32+ WOW64 ARM64 DLL" >&2; exit 1; }
    sha256sum "$ec_dll" "$wow_dll"
    validate_local_config
}

build_fex() {
    for tool in cmake ninja git python3; do
        command -v "$tool" >/dev/null 2>&1 || {
            echo "ERROR: missing required build tool '$tool'" >&2
            exit 1
        }
    done

    resolve_llvm_mingw
    export PATH="$LLVM_MINGW_DIR/bin:$PATH"
    echo "=== Toolchain: $(arm64ec-w64-mingw32-clang++ --version | head -n 1) ==="

    local fex_src="$WORK_DIR/FEX"
    mkdir -p "$WORK_DIR" "$OUT_DIR"

    if [ ! -d "$fex_src/.git" ]; then
        echo "=== Cloning upstream FEX-Emu/FEX (${FEX_REF}) ==="
        git clone --depth 1 --branch "$FEX_REF" --recurse-submodules --shallow-submodules \
            https://github.com/FEX-Emu/FEX.git "$fex_src"
    else
        echo "=== Updating existing FEX checkout to ${FEX_REF} ==="
        git -C "$fex_src" fetch --depth 1 origin tag "$FEX_REF" 2>/dev/null || \
            git -C "$fex_src" fetch --depth 1 origin "$FEX_REF"
        git -C "$fex_src" checkout -f FETCH_HEAD 2>/dev/null || \
            git -C "$fex_src" checkout -f "$FEX_REF"
        git -C "$fex_src" submodule update --init --recursive --depth 1
    fi

    local commit_sha
    commit_sha="$(git -C "$fex_src" rev-parse --short=12 HEAD)"

    # Reset any previous local patch edits before applying repo patches/fex/*.patch
    git -C "$fex_src" checkout -- .
    local applied_patches=()
    if [ -d "$REPO/patches/fex" ]; then
        for p in "$REPO/patches/fex"/*.patch; do
            [ -f "$p" ] || continue
            echo "=== Applying patch: $(basename "$p") ==="
            git -C "$fex_src" apply "$p"
            applied_patches+=("$(basename "$p")")
        done
    fi

    echo "=== Building FEX ${FEX_REF} (${commit_sha}) for -mcpu=${TUNE_CPU} ==="

    local b_ec="$WORK_DIR/build-arm64ec-${TUNE_CPU}"
    rm -rf "$b_ec"
    cmake -S "$fex_src" -B "$b_ec" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$fex_src/Data/CMake/toolchain_mingw.cmake" \
        -DMINGW_TRIPLE=arm64ec-w64-mingw32 \
        -DTUNE_CPU="$TUNE_CPU" \
        -DENABLE_JEMALLOC_GLIBC_ALLOC=False \
        -DENABLE_ASSERTIONS=False \
        -DENABLE_LTO=False \
        -DBUILD_TESTING=False \
        -DBUILD_FEXCONFIG=False
    ninja -C "$b_ec" -j"$(nproc)" arm64ecfex
    arm64ec-w64-mingw32-strip --strip-unneeded -o "$(ec_dll_path)" "$b_ec/Bin/libarm64ecfex.dll"

    local b_wow="$WORK_DIR/build-wow64-${TUNE_CPU}"
    rm -rf "$b_wow"
    cmake -S "$fex_src" -B "$b_wow" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$fex_src/Data/CMake/toolchain_mingw.cmake" \
        -DMINGW_TRIPLE=aarch64-w64-mingw32 \
        -DTUNE_CPU="$TUNE_CPU" \
        -DENABLE_JEMALLOC_GLIBC_ALLOC=False \
        -DENABLE_ASSERTIONS=False \
        -DENABLE_LTO=False \
        -DBUILD_TESTING=False \
        -DBUILD_FEXCONFIG=False
    ninja -C "$b_wow" -j"$(nproc)" wow64fex
    aarch64-w64-mingw32-strip --strip-unneeded -o "$(wow64_dll_path)" "$b_wow/Bin/libwow64fex.dll"

    cat > "$OUT_DIR/BUILD_INFO.txt" <<EOF
ref=${FEX_REF}
commit=${commit_sha}
tune_cpu=${TUNE_CPU}
compiler=$(arm64ec-w64-mingw32-clang++ --version | head -n 1)
lto=False
patches=${applied_patches[*]:-none}
built_utc=$(date -u +%Y-%m-%dT%H:%M:%SZ)
EOF

    validate_dlls
    echo "=== Build complete: $OUT_DIR ==="
}

deploy_fex() {
    validate_dlls
    local ec_dll wow_dll ec_sha wow_sha
    ec_dll="$(ec_dll_path)"
    wow_dll="$(wow64_dll_path)"
    ec_sha="$(sha256sum "$ec_dll" | awk '{print $1}')"
    wow_sha="$(sha256sum "$wow_dll" | awk '{print $1}')"

    echo "=== Backing up original FEX DLLs on ${HOST} (if not already backed up) ==="
    ssh_cmd bash -s <<REMOTE
set -euo pipefail
mkdir -p "${BACKUP_DIR}"
for f in libarm64ecfex.dll libwow64fex.dll wowbox64.dll; do
    if [ ! -f "${BACKUP_DIR}/\$f" ] && [ -f "${TARGET_WINE_DIR}/\$f" ]; then
        cp -a "${TARGET_WINE_DIR}/\$f" "${BACKUP_DIR}/\$f"
    fi
done
ls -lh "${BACKUP_DIR}/"
REMOTE

    echo "=== Staging FEX ${FEX_REF} DLLs to ${HOST} ==="
    scp_cmd "$ec_dll" "${HOST}:${TARGET_WINE_DIR}/libarm64ecfex.dll.new"
    scp_cmd "$wow_dll" "${HOST}:${TARGET_WINE_DIR}/libwow64fex.dll.new"

    echo "=== Atomically activating & verifying SHA256 on ${HOST} ==="
    ssh_cmd bash -s <<REMOTE
set -euo pipefail
echo "${ec_sha}  ${TARGET_WINE_DIR}/libarm64ecfex.dll.new" | sha256sum -c -
echo "${wow_sha}  ${TARGET_WINE_DIR}/libwow64fex.dll.new" | sha256sum -c -
chmod 0755 "${TARGET_WINE_DIR}/libarm64ecfex.dll.new" "${TARGET_WINE_DIR}/libwow64fex.dll.new"
mv -f "${TARGET_WINE_DIR}/libarm64ecfex.dll.new" "${TARGET_WINE_DIR}/libarm64ecfex.dll"
mv -f "${TARGET_WINE_DIR}/libwow64fex.dll.new" "${TARGET_WINE_DIR}/libwow64fex.dll"
sha256sum "${TARGET_WINE_DIR}/libarm64ecfex.dll" "${TARGET_WINE_DIR}/libwow64fex.dll"
REMOTE

    local cfg_overlay="$REPO/overlay/etc/fex-emu/Config.json"
    if [ -f "$cfg_overlay" ]; then
        echo "=== Syncing /etc/fex-emu/Config.json (+ /usr/local/share/fex-emu/Config.json symlink) on ${HOST} ==="
        scp_cmd "$cfg_overlay" "${HOST}:/etc/fex-emu/Config.json.new"
        ssh_cmd "chmod 0644 /etc/fex-emu/Config.json.new && mv -f /etc/fex-emu/Config.json.new /etc/fex-emu/Config.json && mkdir -p /usr/local/share/fex-emu && ln -sfn /etc/fex-emu/Config.json /usr/local/share/fex-emu/Config.json"
    fi

    echo "=== Deploy complete (1-command rollback: $0 --rollback --host ${HOST}) ==="
}

rollback_fex() {
    echo "=== Atomically rolling back FEX DLLs on ${HOST} from ${BACKUP_DIR} ==="
    ssh_cmd bash -s <<REMOTE
set -euo pipefail
for f in libarm64ecfex.dll libwow64fex.dll; do
    if [ ! -f "${BACKUP_DIR}/\$f" ]; then
        echo "ERROR: backup missing: ${BACKUP_DIR}/\$f" >&2
        exit 1
    fi
    cp -a "${BACKUP_DIR}/\$f" "${TARGET_WINE_DIR}/\$f.rollback"
    chmod 0755 "${TARGET_WINE_DIR}/\$f.rollback"
    mv -f "${TARGET_WINE_DIR}/\$f.rollback" "${TARGET_WINE_DIR}/\$f"
done
sha256sum "${TARGET_WINE_DIR}/libarm64ecfex.dll" "${TARGET_WINE_DIR}/libwow64fex.dll" "${BACKUP_DIR}/libarm64ecfex.dll" "${BACKUP_DIR}/libwow64fex.dll"
REMOTE
    echo "=== Rollback complete ==="
}

status_fex() {
    ssh_cmd bash -s <<REMOTE
set -euo pipefail
echo "=== Active FEX/Box64 DLLs in ${TARGET_WINE_DIR} ==="
ls -lh "${TARGET_WINE_DIR}/libarm64ecfex.dll" "${TARGET_WINE_DIR}/libwow64fex.dll" "${TARGET_WINE_DIR}/wowbox64.dll"
sha256sum "${TARGET_WINE_DIR}/libarm64ecfex.dll" "${TARGET_WINE_DIR}/libwow64fex.dll" "${TARGET_WINE_DIR}/wowbox64.dll"
echo "=== Backup DLLs in ${BACKUP_DIR} ==="
ls -lh "${BACKUP_DIR}/" 2>/dev/null || echo "(no backup directory yet)"
sha256sum "${BACKUP_DIR}"/* 2>/dev/null || true
echo "=== /etc/fex-emu/Config.json ==="
cat /etc/fex-emu/Config.json 2>/dev/null || true
REMOTE
}

case "$MODE" in
    build)
        build_fex
        if [ "$DEPLOY_AFTER_BUILD" = "1" ]; then
            deploy_fex
        fi
        ;;
    deploy)
        deploy_fex
        ;;
    rollback)
        rollback_fex
        ;;
    status)
        status_fex
        ;;
    validate)
        validate_dlls
        ;;
esac
