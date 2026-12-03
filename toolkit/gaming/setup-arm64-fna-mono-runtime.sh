#!/usr/bin/env bash
# toolkit/gaming/setup-arm64-fna-mono-runtime.sh
# Reproducible installer/builder for DuoSteam's Native ARM64 Mono / FNA Runtime
# on Retroid Pocket Duo Lite (Debian 13 Trixie aarch64, SM6125 Cortex-A73/A53 + Adreno 610).
#
# Installs into /opt/duosteam/arm64-fna-mono/:
#   - APT packages: mono-runtime (6.12), libfaudio0 (25.05), libsdl2-2.0-0 / libsdl2-dev (2.32.4)
#   - /opt/duosteam/arm64-fna-mono/lib/libFNA3D.so.0.25.01 (+ libFNA3D.so.0 & libFNA3D.so symlinks)
#       Natively compiled FNA-XNA/FNA3D pinned to tag 25.01 (SDL2 + MojoShader backend,
#       matching Debian Trixie SDL2 2.32.4 + libfaudio0 25.05)
#   - /opt/duosteam/arm64-fna-mono/lib/libsteam_api_stub.so
#       Native ARM64 offline Steamworks C ABI stub (SteamAPI_Init/Shutdown/RunCallbacks/
#       RestartAppIfNecessary/IsSteamRunning)
#   - /opt/duosteam/arm64-fna-mono/FNA.dll.config (Mono P/Invoke dllmap)
#   - /opt/duosteam/arm64-fna-mono/runtime-info.json
#
# Usage:
#   On-device (native aarch64 Debian 13 Trixie, as root):
#     sudo bash toolkit/gaming/setup-arm64-fna-mono-runtime.sh [--force]
#   Deploy & run on remote device:
#     bash toolkit/gaming/setup-arm64-fna-mono-runtime.sh --deploy root@10.55.0.1
set -euo pipefail

OUT_DIR="${OUT_DIR:-/opt/duosteam/arm64-fna-mono}"
FNA3D_REPO="${FNA3D_REPO:-https://github.com/FNA-XNA/FNA3D.git}"
FNA3D_TAG="${FNA3D_TAG:-25.01}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"
SSH_KEY="${SSH_KEY:-/root/.ssh/duo_ssh_key}"
FORCE_REBUILD=0
DEPLOY_HOST=""

while [ $# -gt 0 ]; do
    case "$1" in
        --force)   FORCE_REBUILD=1; shift ;;
        --out-dir) OUT_DIR="${2:-}"; shift 2 ;;
        --deploy)  DEPLOY_HOST="${2:-}"; shift 2 ;;
        --tag)     FNA3D_TAG="${2:-}"; shift 2 ;;
        --jobs)    JOBS="${2:-}"; shift 2 ;;
        -h|--help)
            sed -n '2,22p' "$0"
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option: $1" >&2
            exit 2
            ;;
    esac
done

if [ -n "$DEPLOY_HOST" ]; then
    echo "[deploy] Running setup-arm64-fna-mono-runtime.sh on ${DEPLOY_HOST}..."
    REMOTE_FLAGS=""
    [ "$FORCE_REBUILD" = "1" ] && REMOTE_FLAGS="--force"
    ssh -i "$SSH_KEY" -o StrictHostKeyChecking=no "$DEPLOY_HOST" \
        "bash -s -- --out-dir '${OUT_DIR}' --tag '${FNA3D_TAG}' ${REMOTE_FLAGS}" < "$0"
    exit 0
fi

if [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: setup-arm64-fna-mono-runtime.sh must run as root (installs apt deps and writes ${OUT_DIR})." >&2
    exit 1
fi

ARCH="$(uname -m)"
if [ "$ARCH" != "aarch64" ] && [ "$ARCH" != "arm64" ]; then
    echo "ERROR: Expected aarch64/arm64 host, got '${ARCH}'." >&2
    exit 1
fi

echo "[1/5] Installing Debian Trixie ARM64 Mono, FAudio, SDL2 & build dependencies..."
export DEBIAN_FRONTEND=noninteractive
if ! dpkg -s mono-runtime libfaudio0 libsdl2-dev cmake git gcc >/dev/null 2>&1; then
    apt-get update -qq
    apt-get install -y --no-install-recommends \
        mono-runtime libfaudio0 libsdl2-2.0-0 libsdl2-dev \
        build-essential cmake git pkg-config ca-certificates
fi

mkdir -p "${OUT_DIR}/lib"

if [ "$FORCE_REBUILD" = "0" ] && [ -f "${OUT_DIR}/lib/libFNA3D.so.0.${FNA3D_TAG}" ]; then
    echo "[2/5] Existing libFNA3D.so.0.${FNA3D_TAG} detected in ${OUT_DIR}/lib; skipping rebuild (pass --force to rebuild)."
else
    echo "[2/5] Building FNA3D tag ${FNA3D_TAG} (SDL2 + MojoShader, -j${JOBS}) on ext4..."
    BUILD_WORK="${OUT_DIR}/.fna3d-build.$$"
    rm -rf "$BUILD_WORK"
    mkdir -p "$BUILD_WORK"
    trap 'rm -rf "$BUILD_WORK"' EXIT

    git clone --depth 1 --branch "$FNA3D_TAG" --recursive "$FNA3D_REPO" "${BUILD_WORK}/FNA3D"
    cmake -S "${BUILD_WORK}/FNA3D" -B "${BUILD_WORK}/build" \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_SHARED_LIBS=ON \
        -DCMAKE_C_FLAGS="-O3 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53"
    cmake --build "${BUILD_WORK}/build" -j"$JOBS"

    BUILT_SO="$(find "${BUILD_WORK}/build" -maxdepth 2 -type f -name 'libFNA3D.so*' | sort | tail -n1 || true)"
    if [ -z "$BUILT_SO" ] || [ ! -f "$BUILT_SO" ]; then
        echo "ERROR: FNA3D build succeeded but libFNA3D.so not found." >&2
        exit 1
    fi

    install -m 0755 "$BUILT_SO" "${OUT_DIR}/lib/libFNA3D.so.0.${FNA3D_TAG}.tmp"
    strip --strip-unneeded "${OUT_DIR}/lib/libFNA3D.so.0.${FNA3D_TAG}.tmp" 2>/dev/null || true
    mv -f "${OUT_DIR}/lib/libFNA3D.so.0.${FNA3D_TAG}.tmp" "${OUT_DIR}/lib/libFNA3D.so.0.${FNA3D_TAG}"
    ln -sfn "libFNA3D.so.0.${FNA3D_TAG}" "${OUT_DIR}/lib/libFNA3D.so.0"
    ln -sfn "libFNA3D.so.0" "${OUT_DIR}/lib/libFNA3D.so"

    rm -rf "$BUILD_WORK"
    trap - EXIT
fi

# Verify FNA3D links cleanly
MISSING_FNA="$(ldd "${OUT_DIR}/lib/libFNA3D.so.0" 2>&1 | grep 'not found' || true)"
if [ -n "$MISSING_FNA" ]; then
    echo "ERROR: Missing shared libraries for libFNA3D.so.0:" >&2
    echo "$MISSING_FNA" >&2
    exit 1
fi

echo "[3/5] Compiling native ARM64 offline libsteam_api_stub.so..."
STUB_SRC="${OUT_DIR}/.steam_stub.$$.c"
STUB_TMP="${OUT_DIR}/lib/libsteam_api_stub.so.tmp.$$"
trap 'rm -f "$STUB_SRC" "$STUB_TMP"' EXIT

cat > "$STUB_SRC" <<'C'
#include <stdbool.h>
#include <stdint.h>

bool SteamAPI_Init(void) {
    return true;
}

void SteamAPI_Shutdown(void) {
}

void SteamAPI_RunCallbacks(void) {
}

bool SteamAPI_RestartAppIfNecessary(uint32_t unOwnAppID) {
    (void)unOwnAppID;
    return false;
}

bool SteamAPI_IsSteamRunning(void) {
    return true;
}
C

gcc -O2 -Wall -Wextra -Wpedantic -shared -fPIC "$STUB_SRC" -o "$STUB_TMP"
strip --strip-unneeded "$STUB_TMP" 2>/dev/null || true
chmod 0755 "$STUB_TMP"
mv -f "$STUB_TMP" "${OUT_DIR}/lib/libsteam_api_stub.so"
rm -f "$STUB_SRC"
trap - EXIT

echo "[4/5] Writing ${OUT_DIR}/FNA.dll.config and merged ${OUT_DIR}/mono.config..."
cat > "${OUT_DIR}/FNA.dll.config" <<XML
<configuration>
  <dllmap dll="SDL2.dll" target="libSDL2-2.0.so.0"/>
  <dllmap dll="FNA3D.dll" target="${OUT_DIR}/lib/libFNA3D.so.0"/>
  <dllmap dll="FAudio.dll" target="libFAudio.so.0"/>
  <dllmap dll="libtheorafile.dll" target="libtheorafile.so"/>
  <dllmap dll="steam_api64.dll" target="${OUT_DIR}/lib/libsteam_api_stub.so"/>
  <dllmap dll="steam_api.dll" target="${OUT_DIR}/lib/libsteam_api_stub.so"/>
</configuration>
XML
chmod 0644 "${OUT_DIR}/FNA.dll.config"

# Merge system /etc/mono/config with FNA dllmaps so MONO_CONFIG preserves System.Native/libc/msvcrt
python3 - "/etc/mono/config" "${OUT_DIR}/FNA.dll.config" "${OUT_DIR}/mono.config" <<'PY'
import os, sys
sys_cfg, fna_cfg, out_cfg = sys.argv[1], sys.argv[2], sys.argv[3]
fna_lines = [
    ln for ln in open(fna_cfg, "r", encoding="utf-8").read().splitlines()
    if "<dllmap " in ln
]
if os.path.isfile(sys_cfg):
    base = open(sys_cfg, "r", encoding="utf-8").read()
    idx = base.rfind("</configuration>")
    if idx != -1:
        merged = base[:idx] + "\n  <!-- DuoSteam FNA/Mono ARM64 dllmaps -->\n" + "\n".join(fna_lines) + "\n" + base[idx:]
    else:
        merged = open(fna_cfg, "r", encoding="utf-8").read()
else:
    merged = open(fna_cfg, "r", encoding="utf-8").read()
with open(out_cfg, "w", encoding="utf-8") as f:
    f.write(merged)
PY
chmod 0644 "${OUT_DIR}/mono.config"

echo "[5/5] Writing ${OUT_DIR}/runtime-info.json..."
MONO_VER="$(dpkg-query -W -f='${Version}' mono-runtime 2>/dev/null || echo '6.12')"
FAUDIO_VER="$(dpkg-query -W -f='${Version}' libfaudio0 2>/dev/null || echo '25.05')"
SDL2_VER="$(dpkg-query -W -f='${Version}' libsdl2-2.0-0 2>/dev/null || echo '2.32.4')"
cat > "${OUT_DIR}/runtime-info.json" <<JSON
{
  "runtime": "native-arm64-fna-mono",
  "monoVersion": "${MONO_VER}",
  "fna3dVersion": "${FNA3D_TAG}",
  "faudioVersion": "${FAUDIO_VER}",
  "sdl2Version": "${SDL2_VER}",
  "fna3dLib": "${OUT_DIR}/lib/libFNA3D.so.0",
  "steamStub": "${OUT_DIR}/lib/libsteam_api_stub.so",
  "dllmap": "${OUT_DIR}/FNA.dll.config",
  "arch": "aarch64"
}
JSON

echo "OK: DuoSteam Native ARM64 Mono/FNA runtime ready in ${OUT_DIR} (Mono ${MONO_VER}, FNA3D ${FNA3D_TAG})"
