#!/usr/bin/env bash
# toolkit/gaming/build-azahar-duo.sh
# Reproducible ARM64 Cortex-A73 LTO cross-builder, atomic deployer & rollback tool
# for DuoLinux Track 4 Azahar 3DS Standalone (v2126.2) on Retroid Pocket Duo Lite
# (Qualcomm SM6125 4x A73 + 4x A53, Adreno 610 Mesa Turnip 25.0.7, DSI-1 1080x1920@59.812 Hz + DP-1 1280x960@60 Hz).
#
# Builds native ARM64 /opt/azahar-duo/bin/azahar inside duofin-cross-trixie:latest
# (-O3 -mcpu=cortex-a73 -flto=auto), keeping Flatpak org.azahar_emu.Azahar untouched as fallback:
#   1. Arch 1 (01-azahar-wayland-dualscreen-and-dirty-dp1-gating.patch):
#      - Fixes fatal Wayland wp_linux_drm_syncobj_surface_v1 crash in SeparateWindows mode
#      - Adaptive Dirty-Frame DP-1 Bottom-Screen Gating (DUO_AZAHAR_DIRTY_DP1=1) using
#        ARMv8 hardware CRC32 + PICA200 GPU-write range tracking -> skips entire DP-1
#        Vulkan draw, submit, and vkQueuePresentKHR whenever bottom screen pixels are unchanged.
#      - Optional DSI-1 Wayland pre-rotated direct scanout (DUO_AZAHAR_PREROTATE).
#   2. Arch 2 (02-azahar-dynamic-resolution-scaling.patch):
#      - Frame-Time-Driven Dynamic Resolution Scaling (DUO_AZAHAR_DRS=1): rolling 30-frame p95
#        window with auto 60/30 Hz cadence detection, 2-window step-down recovery, and 4-window
#        hysteresis step-up (work_p95 < 0.72 * budget).
#   3. Arch 3 (03-azahar-strict-thread-isolation.patch):
#      - Strict 3DS Core0 (A73 #4) / Core1+DSP+ShaderWorkers (A73 #5) / PICA200-Vulkan+Turnip
#        (A73 #6-7) / Qt GUI+Wayland+Audio+DiskShaderCache+FS (A53 #0-3) isolation via
#        sched_setaffinity + uclamp_min.
#
# Usage:
#   # Cross-build native ARM64 Azahar 2126.2 from pinned tag + repo patches:
#   bash toolkit/gaming/build-azahar-duo.sh [--out-dir <dir>] [--deploy root@10.55.0.1]
#
#   # Deploy prebuilt azahar binary atomically to /opt/azahar-duo/bin/azahar:
#   bash toolkit/gaming/build-azahar-duo.sh --from-dir <dir> --deploy root@10.55.0.1
#
#   # Remove /opt/azahar-duo/bin/azahar to fall back cleanly to Flatpak org.azahar_emu.Azahar:
#   bash toolkit/gaming/build-azahar-duo.sh --rollback root@10.55.0.1
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
PATCH_DIR="${PATCH_DIR:-${SCRIPT_DIR}/patches/azahar-duo}"
CMAKE_DIR="${REPO_ROOT}/duostack/cmake"
LAUNCHER_SRC="${REPO_ROOT}/overlay/usr/local/bin/azahar"

AZAHAR_REPO="${AZAHAR_REPO:-https://github.com/azahar-emu/azahar.git}"
AZAHAR_REF="${AZAHAR_REF:-2126.2}"

CROSS_DOCKER_IMAGE="${CROSS_DOCKER_IMAGE:-duofin-cross-trixie:latest}"
BUILDER_IMAGE="${BUILDER_IMAGE:-azahar-duo-builder:trixie}"
SSH_KEY="${SSH_KEY:-/root/.ssh/duo_ssh_key}"
TARGET_HOST="${TARGET_HOST:-root@10.55.0.1}"
DEVICE_DIR="${DEVICE_DIR:-/opt/azahar-duo/bin}"
DEVICE_BIN="${DEVICE_BIN:-${DEVICE_DIR}/azahar}"
DEVICE_LAUNCHER="${DEVICE_LAUNCHER:-/usr/local/bin/azahar}"
WORK_DIR="${WORK_DIR:-/root/azahar-work}"
OUT_DIR="${OUT_DIR:-${WORK_DIR}/out}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 8)}"

MODE="build"
DO_DEPLOY=0
FROM_DIR=""

usage() {
    sed -n '2,32p' "$0"
}

while [ $# -gt 0 ]; do
    case "$1" in
        --deploy)
            DO_DEPLOY=1
            if [ $# -ge 2 ] && [[ "${2:-}" != --* ]]; then
                TARGET_HOST="$2"; shift 2
            else
                shift
            fi
            ;;
        --from-dir)
            MODE="deploy-dir"
            FROM_DIR="${2:-}"; shift 2
            ;;
        --rollback)
            MODE="rollback"
            if [ $# -ge 2 ] && [[ "${2:-}" != --* ]]; then
                TARGET_HOST="$2"; shift 2
            else
                shift
            fi
            ;;
        --work-dir)  WORK_DIR="${2:-}"; shift 2 ;;
        --out-dir)   OUT_DIR="${2:-}"; shift 2 ;;
        --patch-dir) PATCH_DIR="${2:-}"; shift 2 ;;
        --ssh-key)   SSH_KEY="${2:-}"; shift 2 ;;
        --jobs)      JOBS="${2:-}"; shift 2 ;;
        -h|--help)   usage; exit 0 ;;
        *)           echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

SSH_OPTS=(-o BatchMode=yes -o StrictHostKeyChecking=no -o ConnectTimeout=10)
if [ -f "${SSH_KEY}" ]; then
    SSH_OPTS+=(-i "${SSH_KEY}")
fi

remote_exec() {
    ssh "${SSH_OPTS[@]}" "${TARGET_HOST}" "$@"
}

if [ "${MODE}" = "rollback" ]; then
    echo "==> Rolling back native ${DEVICE_BIN} on ${TARGET_HOST} (Flatpak org.azahar_emu.Azahar fallback remains active)..."
    remote_exec "
        set -euo pipefail
        rm -f '${DEVICE_BIN}'
        flatpak info org.azahar_emu.Azahar | head -12
    "
    echo "==> Rollback complete."
    exit 0
fi

deploy_binary() {
    local src_dir="$1"
    if [ ! -f "${src_dir}/azahar" ]; then
        echo "ERROR: Expected azahar binary in ${src_dir}" >&2
        exit 1
    fi
    echo "==> Atomically deploying native ARM64 Azahar to ${TARGET_HOST}:${DEVICE_BIN} (ext4, avoiding /tmp tmpfs)..."
    remote_exec "
        set -euo pipefail
        mkdir -p '${DEVICE_DIR}'
    "
    scp "${SSH_OPTS[@]}" "${src_dir}/azahar" "${TARGET_HOST}:${DEVICE_BIN}.duo-new"
    if [ -f "${LAUNCHER_SRC}" ]; then
        scp "${SSH_OPTS[@]}" "${LAUNCHER_SRC}" "${TARGET_HOST}:${DEVICE_LAUNCHER}.duo-new"
    fi
    remote_exec "
        set -euo pipefail
        chmod 0755 '${DEVICE_BIN}.duo-new'
        chown root:root '${DEVICE_BIN}.duo-new'
        mv -f '${DEVICE_BIN}.duo-new' '${DEVICE_BIN}'
        if [ -f '${DEVICE_LAUNCHER}.duo-new' ]; then
            chmod 0755 '${DEVICE_LAUNCHER}.duo-new'
            chown root:root '${DEVICE_LAUNCHER}.duo-new'
            mv -f '${DEVICE_LAUNCHER}.duo-new' '${DEVICE_LAUNCHER}'
        fi
        ldd '${DEVICE_BIN}' | grep 'not found' && { echo 'ERROR: missing shared library!'; exit 1; } || true
        sha256sum '${DEVICE_BIN}' '${DEVICE_LAUNCHER}'
    "
    echo "==> Deployment complete."
}

if [ "${MODE}" = "deploy-dir" ]; then
    deploy_binary "${FROM_DIR}"
    exit 0
fi

mkdir -p "${WORK_DIR}" "${OUT_DIR}"

if ! docker image inspect "${BUILDER_IMAGE}" >/dev/null 2>&1; then
    echo "==> Preparing reusable cross-builder image ${BUILDER_IMAGE}..."
    docker build -t "${BUILDER_IMAGE}" - <<DOCKEREOF
FROM ${CROSS_DOCKER_IMAGE}
RUN apt-get update && apt-get install -y --no-install-recommends \
    git ca-certificates ninja-build cmake pkg-config python3 \
    qt6-base-dev:arm64 qt6-base-private-dev:arm64 qt6-multimedia-dev:arm64 \
    qt6-base-dev-tools qt6-tools-dev-tools qt6-l10n-tools \
    libwayland-dev:arm64 wayland-protocols libwayland-bin \
    libsdl2-dev:arm64 libusb-1.0-0-dev:arm64 libudev-dev:arm64 \
    libx11-dev:arm64 libxext-dev:arm64 libxkbcommon-dev:arm64 \
    libgl-dev:arm64 libegl-dev:arm64 libgles-dev:arm64 \
    libdbus-1-dev:arm64 libssl-dev:arm64 zlib1g-dev:arm64 \
    libopenal-dev:arm64 libboost-dev:arm64 libzstd-dev:arm64 \
    glslang-tools \
    && rm -rf /var/lib/apt/lists/*
DOCKEREOF
fi

if [ ! -d "${WORK_DIR}/azahar/.git" ]; then
    echo "==> Cloning Azahar (${AZAHAR_REF}) with submodules..."
    git clone --depth 1 --branch "${AZAHAR_REF}" "${AZAHAR_REPO}" "${WORK_DIR}/azahar"
    git -C "${WORK_DIR}/azahar" submodule update --init --recursive --depth 1 --jobs "${JOBS}"
fi

echo "==> Applying DuoLinux Track 4 patches cleanly to Azahar ${AZAHAR_REF}..."
git -C "${WORK_DIR}/azahar" checkout -- .
git -C "${WORK_DIR}/azahar" checkout "${AZAHAR_REF}"
for patch_file in \
    "01-azahar-wayland-dualscreen-and-dirty-dp1-gating.patch" \
    "02-azahar-dynamic-resolution-scaling.patch" \
    "03-azahar-strict-thread-isolation.patch"; do
    git -C "${WORK_DIR}/azahar" apply --check "${PATCH_DIR}/${patch_file}"
    git -C "${WORK_DIR}/azahar" apply "${PATCH_DIR}/${patch_file}"
    echo "    applied: ${patch_file}"
done

echo "==> Cross-compiling native ARM64 Azahar ${AZAHAR_REF} (Cortex-A73 LTO)..."
docker run --rm \
    -v "${WORK_DIR}:/work" \
    -v "${CMAKE_DIR}:/cmake:ro" \
    "${BUILDER_IMAGE}" \
    bash -c "
        set -euo pipefail
        mkdir -p /work/build /work/out
        cd /work/build
        cmake /work/azahar -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE=/cmake/toolchain-aarch64-debian.cmake \
            -DCMAKE_BUILD_TYPE=Release \
            -DENABLE_QT=ON \
            -DUSE_SYSTEM_QT=ON \
            -DENABLE_QT_TRANSLATION=OFF \
            -DENABLE_SDL2=ON \
            -DUSE_SYSTEM_SDL2=ON \
            -DENABLE_VULKAN=ON \
            -DENABLE_OPENGL=ON \
            -DENABLE_SOFTWARE_RENDERER=ON \
            -DENABLE_CUBEB=ON \
            -DENABLE_OPENAL=OFF \
            -DENABLE_TESTS=OFF \
            -DENABLE_ROOM=ON \
            -DENABLE_ROOM_STANDALONE=OFF \
            -DENABLE_WEB_SERVICE=OFF \
            -DENABLE_DISCORD_RPC=OFF \
            -DENABLE_LIBUSB=OFF \
            -DENABLE_LTO=OFF \
            -DCITRA_WARNINGS_AS_ERRORS=OFF \
            -DCITRA_USE_PRECOMPILED_HEADERS=ON \
            -DCMAKE_C_FLAGS='-O3 -mcpu=cortex-a73 -flto=auto -DNDEBUG' \
            -DCMAKE_CXX_FLAGS='-O3 -mcpu=cortex-a73 -flto=auto -DNDEBUG' \
            -DCMAKE_EXE_LINKER_FLAGS='-O3 -mcpu=cortex-a73 -flto=auto'
        ninja -j${JOBS} azahar
        aarch64-linux-gnu-strip -s bin/Release/azahar -o /work/out/azahar
    "

if [ "${OUT_DIR}" != "${WORK_DIR}/out" ]; then
    mkdir -p "${OUT_DIR}"
    cp -a "${WORK_DIR}/out/azahar" "${OUT_DIR}/azahar"
fi

ls -lh "${OUT_DIR}/azahar"
file "${OUT_DIR}/azahar"
sha256sum "${OUT_DIR}/azahar"

if [ "${DO_DEPLOY}" -eq 1 ]; then
    deploy_binary "${OUT_DIR}"
fi
