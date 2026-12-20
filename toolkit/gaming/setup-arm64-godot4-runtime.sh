#!/usr/bin/env bash
# toolkit/gaming/setup-arm64-godot4-runtime.sh
# Reproducible installer for DuoSteam's Native ARM64 Godot 4.x Runtime
# on Retroid Pocket Duo Lite (Debian 13 Trixie aarch64, SM6125 Cortex-A73/A53 + Adreno 610).
#
# Installs into /opt/duosteam/arm64-godot4/:
#   - Official upstream Godot_v4.4.1-stable_linux.arm64 (SHA-256 verified)
#     Downloaded & extracted directly on ext4 staging (NEVER in 512 MiB /tmp tmpfs!)
#   - /opt/duosteam/arm64-godot4/godot4-runner
#   - /opt/duosteam/arm64-godot4/gamecontrollerdb.txt (Retroid Pocket Duo Lite SDL mapping)
#   - /opt/duosteam/arm64-godot4/runtime-info.json
#
# Adreno 610 Driver Rule (Empirically Verified):
#   - Default: --rendering-driver opengl3 --display-driver x11 (mesa_glthread=false)
#   - Opt-in 3D Vulkan (DUOSTEAM_GODOT4_DRIVER=vulkan):
#     --rendering-driver vulkan --rendering-method mobile --display-driver x11
#     + VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/10_freedreno_a610.json + TU_DEBUG=noconform
#   - NEVER use forward_plus on Adreno 610 (compute shader pipeline creation fails).
#
# Usage:
#   On-device (native aarch64 Debian 13 Trixie, as root):
#     sudo bash toolkit/gaming/setup-arm64-godot4-runtime.sh [--force]
#   Deploy & run on remote device:
#     bash toolkit/gaming/setup-arm64-godot4-runtime.sh --deploy root@10.55.0.1
set -euo pipefail

OUT_DIR="${OUT_DIR:-/opt/duosteam/arm64-godot4}"
GODOT4_VERSION="${GODOT4_VERSION:-4.4.1-stable}"
GODOT4_ZIP_NAME="Godot_v${GODOT4_VERSION}_linux.arm64.zip"
GODOT4_URL="${GODOT4_URL:-https://github.com/godotengine/godot/releases/download/${GODOT4_VERSION}/${GODOT4_ZIP_NAME}}"
GODOT4_SHA256="${GODOT4_SHA256:-07e170b208f91a5bd663fae40f2731fdba1ee3380e4fea90a0d0131e0d3522df}"
SSH_KEY="${SSH_KEY:-/root/.ssh/duo_ssh_key}"
FORCE_DOWNLOAD=0
DEPLOY_HOST=""

while [ $# -gt 0 ]; do
    case "$1" in
        --force)   FORCE_DOWNLOAD=1; shift ;;
        --out-dir) OUT_DIR="${2:-}"; shift 2 ;;
        --deploy)  DEPLOY_HOST="${2:-}"; shift 2 ;;
        --version) GODOT4_VERSION="${2:-}"; shift 2 ;;
        -h|--help)
            sed -n '2,25p' "$0"
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option: $1" >&2
            exit 2
            ;;
    esac
done

if [ -n "$DEPLOY_HOST" ]; then
    echo "[deploy] Running setup-arm64-godot4-runtime.sh on ${DEPLOY_HOST}..."
    REMOTE_FLAGS=""
    [ "$FORCE_DOWNLOAD" = "1" ] && REMOTE_FLAGS="--force"
    ssh -i "$SSH_KEY" -o StrictHostKeyChecking=no "$DEPLOY_HOST" \
        "bash -s -- --out-dir '${OUT_DIR}' ${REMOTE_FLAGS}" < "$0"
    exit 0
fi

if [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: setup-arm64-godot4-runtime.sh must run as root (writes ${OUT_DIR})." >&2
    exit 1
fi

ARCH="$(uname -m)"
if [ "$ARCH" != "aarch64" ] && [ "$ARCH" != "arm64" ]; then
    echo "ERROR: Expected aarch64/arm64 host, got '${ARCH}'." >&2
    exit 1
fi

mkdir -p "$OUT_DIR"

NEED_DOWNLOAD=1
if [ "$FORCE_DOWNLOAD" = "0" ] && [ -x "${OUT_DIR}/godot4-runner" ]; then
    CUR_VER="$("${OUT_DIR}/godot4-runner" --version 2>/dev/null | head -n1 || true)"
    if [ -n "$CUR_VER" ]; then
        echo "[1/4] Existing Godot 4 binary detected in ${OUT_DIR} (${CUR_VER}); skipping re-download (pass --force to refresh)."
        NEED_DOWNLOAD=0
    fi
fi

if [ "$NEED_DOWNLOAD" = "1" ]; then
    echo "[1/4] Downloading & SHA-256 verifying ${GODOT4_ZIP_NAME} directly on ext4..."
    STAGING_DIR="${OUT_DIR}/.staging.$$"
    ZIP_PATH="${STAGING_DIR}/${GODOT4_ZIP_NAME}"
    rm -rf "$STAGING_DIR"
    mkdir -p "$STAGING_DIR"
    trap 'rm -rf "$STAGING_DIR"' EXIT

    curl -fSL --retry 3 --retry-delay 2 -o "$ZIP_PATH" "$GODOT4_URL"

    ACTUAL_SHA="$(sha256sum "$ZIP_PATH" | awk '{print $1}')"
    if [ "$ACTUAL_SHA" != "$GODOT4_SHA256" ]; then
        echo "ERROR: SHA-256 mismatch for ${GODOT4_ZIP_NAME}!" >&2
        echo "  Expected: ${GODOT4_SHA256}" >&2
        echo "  Actual:   ${ACTUAL_SHA}" >&2
        exit 1
    fi
    echo "      SHA-256 verified: ${ACTUAL_SHA}"

    if command -v unzip >/dev/null 2>&1; then
        unzip -qo "$ZIP_PATH" -d "$STAGING_DIR"
    else
        python3 - "$ZIP_PATH" "$STAGING_DIR" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], "r") as z:
    z.extractall(sys.argv[2])
PY
    fi

    EXTRACTED_BIN="$(find "$STAGING_DIR" -maxdepth 2 -type f -name 'Godot_v*_linux.arm64' | head -n1 || true)"
    if [ -z "$EXTRACTED_BIN" ] || [ ! -f "$EXTRACTED_BIN" ]; then
        echo "ERROR: Extracted archive missing Godot_v*_linux.arm64 binary." >&2
        exit 1
    fi

    chmod 0755 "$EXTRACTED_BIN"
    mv -f "$EXTRACTED_BIN" "${OUT_DIR}/godot4-runner"
    rm -rf "$STAGING_DIR"
    trap - EXIT
fi

echo "[2/4] Verifying shared library dependencies (ldd)..."
MISSING_LIBS="$(ldd "${OUT_DIR}/godot4-runner" 2>&1 | grep 'not found' || true)"
if [ -n "$MISSING_LIBS" ]; then
    echo "ERROR: Missing shared libraries for ${OUT_DIR}/godot4-runner:" >&2
    echo "$MISSING_LIBS" >&2
    exit 1
fi
echo "      ALL_SHARED_LIBS_FOUND"

echo "[3/4] Installing Retroid Pocket Duo Lite gamecontrollerdb.txt..."
if [ -f /opt/duosteam/arm64-godot3/gamecontrollerdb.txt ]; then
    cp -f /opt/duosteam/arm64-godot3/gamecontrollerdb.txt "${OUT_DIR}/gamecontrollerdb.txt"
else
    cat > "${OUT_DIR}/gamecontrollerdb.txt" <<'EOF'
# InputPlumber virtual Xbox 360 target (overrides inverted built-in D-pad hat mapping for Ver=0001)
030000005e0400008e02000001000000,Microsoft X-Box 360 pad,a:b0,b:b1,x:b2,y:b3,back:b6,guide:b8,start:b7,leftstick:b9,rightstick:b10,leftshoulder:b4,rightshoulder:b5,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,leftx:a0,lefty:a1,rightx:a3,righty:a4,lefttrigger:a2,righttrigger:a5,platform:Linux,
030081b85e0400008e02000001000000,Microsoft X-Box 360 pad,a:b0,b:b1,x:b2,y:b3,back:b6,guide:b8,start:b7,leftstick:b9,rightstick:b10,leftshoulder:b4,rightshoulder:b5,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,leftx:a0,lefty:a1,rightx:a3,righty:a4,lefttrigger:a2,righttrigger:a5,platform:Linux,
# Retroid Pocket Duo Lite built-in gamepad (Linux evdev Bus=0003 Vendor=2f24 Product=0001 Version=0001)
03000000242f00000100000001000000,Retroid Pocket Duo Lite Gamepad,a:b0,b:b1,x:b3,y:b2,leftshoulder:b4,rightshoulder:b5,lefttrigger:b6,righttrigger:b7,back:b8,start:b9,guide:b10,leftstick:b11,rightstick:b12,dpup:b13,dpdown:b14,dpleft:b15,dpright:b16,leftx:a0,lefty:a1,rightx:a2,righty:a3,platform:Linux,
EOF
fi
chmod 0644 "${OUT_DIR}/gamecontrollerdb.txt"

echo "[4/4] Writing ${OUT_DIR}/runtime-info.json..."
BIN_VER="$("${OUT_DIR}/godot4-runner" --version 2>/dev/null | head -n1 || echo "${GODOT4_VERSION}")"
cat > "${OUT_DIR}/runtime-info.json" <<JSON
{
  "runtime": "native-arm64-godot4",
  "godotVersion": "${GODOT4_VERSION}",
  "binaryVersion": "${BIN_VER}",
  "sha256Zip": "${GODOT4_SHA256}",
  "arch": "aarch64",
  "binary": "${OUT_DIR}/godot4-runner",
  "recommendedDriver": "opengl3",
  "recommendedDisplay": "x11",
  "vulkanMethod": "mobile"
}
JSON

echo "OK: DuoSteam Native ARM64 Godot 4 runtime ready in ${OUT_DIR} (${BIN_VER})"
