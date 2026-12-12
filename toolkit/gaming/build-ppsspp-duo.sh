#!/usr/bin/env bash
# toolkit/gaming/build-ppsspp-duo.sh
# Reproducible ARM64 Cortex-A73 LTO cross-builder, atomic deployer & rollback tool
# for DuoLinux Track 3 PPSSPP Standalone (PPSSPPSDL v2.0 / 4106f78a3cd6) on Retroid Pocket Duo Lite
# (Qualcomm SM6125 4x A73 + 4x A53, Adreno 610 Mesa Turnip 26.3.2, DSI-1 1080x1920@59.812 Hz).
#
# Builds optimized ARM64 PPSSPPSDL inside duofin-cross-trixie:latest (-O3 -mcpu=cortex-a73 -flto=auto):
#   1. Arch 1 (01-ppsspp-asymmetric-fbo-scaling.patch):
#      Per-FBO Asymmetric Resolution Scaling (DUO_PPSSPP_ASYM_FBO=1) — keeps primary display &
#      main geometry/UI FBOs at full 2x (960x544) while clamping secondary post-FX, bloom,
#      shadow-map, and smaller offscreen FBOs to 1x native PSP resolution.
#   2. Arch 2 (02-ppsspp-big-little-thread-partition.patch):
#      Asymmetric Big/LITTLE Thread Partitioning (DUO_PPSSPP_THREAD_PARTITION=1) — pins
#      EmuThread, VulkanRenderMan, PresentWait, Main & compute pool to BIG A73 (4-7) while
#      offloading IO, SAS, PoolW IO, ShaderCompile, FlushMemInfo, PulseAudio/SDLAudio to LITTLE A53 (0-3).
#   3. Arch 3 (03-ppsspp-refresh-lock-and-prerotate.patch):
#      Exact 59.812 Hz Panel-Clock Lock (DUO_PPSSPP_REFRESH_HZ=59.812) eliminating the 59.940 vs
#      59.812 Hz periodic beat hitch + Wayland Vulkan Pre-Rotated Direct Scanout
#      (DUO_PPSSPP_PREROTATE=1 + RAII KWin NightLight inhibit -> 0.0% KWin GPU overhead).
#
# Usage:
#   # Cross-build PPSSPPSDL from pinned v2.0 + Adreno 6xx fixes (4106f78a3cd6) + repo patches:
#   bash toolkit/gaming/build-ppsspp-duo.sh [--out-dir <dir>] [--deploy root@10.55.0.1]
#
#   # Deploy prebuilt PPSSPPSDL from a directory atomically (preserving /opt/duoretroid/orig-backup/PPSSPPSDL.orig):
#   bash toolkit/gaming/build-ppsspp-duo.sh --from-dir <dir> --deploy root@10.55.0.1
#
#   # Atomically restore original PPSSPPSDL binary from backup:
#   bash toolkit/gaming/build-ppsspp-duo.sh --rollback root@10.55.0.1
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
PATCH_DIR="${PATCH_DIR:-${SCRIPT_DIR}/patches/ppsspp-duo}"
CMAKE_DIR="${REPO_ROOT}/duostack/cmake"
LAUNCHER_SRC="${REPO_ROOT}/overlay/usr/local/bin/PPSSPPSDL"

PPSSPP_REPO="${PPSSPP_REPO:-https://github.com/hrydgard/ppsspp.git}"
PPSSPP_REF="${PPSSPP_REF:-4106f78a3cd6282015f82bf5681515517c147de0}"

CROSS_DOCKER_IMAGE="${CROSS_DOCKER_IMAGE:-duofin-cross-trixie:latest}"
BUILDER_IMAGE="${BUILDER_IMAGE:-ppsspp-duo-builder:trixie}"
SSH_KEY="${SSH_KEY:-/root/.ssh/duo_ssh_key}"
TARGET_HOST="${TARGET_HOST:-root@10.55.0.1}"
DEVICE_BIN="${DEVICE_BIN:-/opt/ppsspp/AppDir/shared/bin/PPSSPPSDL}"
DEVICE_LAUNCHER="${DEVICE_LAUNCHER:-/usr/local/bin/PPSSPPSDL}"
BACKUP_DIR="${BACKUP_DIR:-/opt/duoretroid/orig-backup}"
BACKUP_BIN="${BACKUP_BIN:-${BACKUP_DIR}/PPSSPPSDL.orig}"
WORK_DIR="${WORK_DIR:-/root/ppsspp-work}"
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
    echo "==> Rolling back PPSSPPSDL from ${BACKUP_BIN} on ${TARGET_HOST}..."
    remote_exec "
        set -euo pipefail
        if [ ! -f '${BACKUP_BIN}' ]; then
            echo 'ERROR: missing backup ${BACKUP_BIN}' >&2; exit 1
        fi
        cp -a '${BACKUP_BIN}' '${DEVICE_BIN}.tmp'
        chmod 0755 '${DEVICE_BIN}.tmp'
        chown root:root '${DEVICE_BIN}.tmp'
        mv -f '${DEVICE_BIN}.tmp' '${DEVICE_BIN}'
        /opt/ppsspp/AppDir/AppRun --version
        sha256sum '${DEVICE_BIN}' '${BACKUP_BIN}'
    "
    echo "==> Rollback complete."
    exit 0
fi

deploy_binary() {
    local src_dir="$1"
    if [ ! -f "${src_dir}/PPSSPPSDL" ]; then
        echo "ERROR: Expected PPSSPPSDL in ${src_dir}" >&2
        exit 1
    fi
    echo "==> Atomically deploying PPSSPPSDL to ${TARGET_HOST}..."
    remote_exec "
        set -euo pipefail
        mkdir -p '${BACKUP_DIR}'
        if [ ! -f '${BACKUP_BIN}' ]; then
            cp -a '${DEVICE_BIN}' '${BACKUP_BIN}'
        fi
    "
    scp "${SSH_OPTS[@]}" "${src_dir}/PPSSPPSDL" "${TARGET_HOST}:${DEVICE_BIN}.duo-new"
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
        /opt/ppsspp/AppDir/AppRun --version
        sha256sum '${DEVICE_BIN}' '${BACKUP_BIN}' '${DEVICE_LAUNCHER}'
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
    libsdl3-dev:arm64 libsdl3-ttf-dev:arm64 libfribidi-dev:arm64 libfontconfig1-dev:arm64 \
    libwayland-dev:arm64 wayland-protocols libwayland-bin \
    libx11-dev:arm64 libxext-dev:arm64 \
    libgl-dev:arm64 libgles-dev:arm64 libegl-dev:arm64 \
    libpng-dev:arm64 zlib1g-dev:arm64 \
    && rm -rf /var/lib/apt/lists/*
DOCKEREOF
fi

if [ ! -d "${WORK_DIR}/ppsspp/.git" ]; then
    echo "==> Cloning PPSSPP (${PPSSPP_REF}) with submodules..."
    git clone --depth 1 "${PPSSPP_REPO}" "${WORK_DIR}/ppsspp"
    git -C "${WORK_DIR}/ppsspp" fetch --depth 1 origin "${PPSSPP_REF}" || true
    git -C "${WORK_DIR}/ppsspp" checkout -f "${PPSSPP_REF}"
    git -C "${WORK_DIR}/ppsspp" submodule update --init --recursive --depth 1
fi

echo "==> Applying DuoLinux Track 3 patches cleanly to PPSSPP ${PPSSPP_REF}..."
git -C "${WORK_DIR}/ppsspp" checkout -- .
for patch_file in \
    "01-ppsspp-asymmetric-fbo-scaling.patch" \
    "02-ppsspp-big-little-thread-partition.patch" \
    "03-ppsspp-refresh-lock-and-prerotate.patch"; do
    git -C "${WORK_DIR}/ppsspp" apply --check "${PATCH_DIR}/${patch_file}"
    git -C "${WORK_DIR}/ppsspp" apply "${PATCH_DIR}/${patch_file}"
    echo "    applied: ${patch_file}"
done

echo "==> Cross-compiling PPSSPPSDL v2.0 (${PPSSPP_REF}, ARM64 Cortex-A73 LTO)..."
docker run --rm \
    -v "${WORK_DIR}:/work" \
    -v "${CMAKE_DIR}:/cmake:ro" \
    "${BUILDER_IMAGE}" \
    bash -c "
        set -euo pipefail
        mkdir -p /work/build-ppsspp
        cd /work/build-ppsspp
        cmake /work/ppsspp -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE=/cmake/toolchain-aarch64-debian.cmake \
            -DCMAKE_BUILD_TYPE=Release \
            -DARM64=ON \
            -DUSING_GLES2=ON \
            -DUSING_EGL=ON \
            -DUSE_WAYLAND_WSI=ON \
            -DUSING_X11_VULKAN=ON \
            -DHEADLESS=OFF \
            -DUNITTEST=OFF \
            -DUSING_QT_UI=OFF \
            -DUSE_DISCORD=OFF \
            -DUSE_SYSTEM_LIBSDL3=ON \
            -DUSE_SYSTEM_LIBPNG=ON \
            -DUSE_SYSTEM_FFMPEG=OFF \
            -DUSE_SYSTEM_ZSTD=OFF \
            -DUSE_SYSTEM_LIBZIP=OFF \
            -DUSE_SYSTEM_SNAPPY=OFF \
            -DUSE_SYSTEM_MINIUPNPC=OFF \
            -DUSE_SYSTEM_LIBCHDR=OFF \
            -DCMAKE_C_FLAGS='-O3 -mcpu=cortex-a73 -flto=auto -DNDEBUG' \
            -DCMAKE_CXX_FLAGS='-O3 -mcpu=cortex-a73 -flto=auto -DNDEBUG' \
            -DCMAKE_EXE_LINKER_FLAGS='-O3 -mcpu=cortex-a73 -flto=auto'
        ninja -j${JOBS} PPSSPPSDL
        aarch64-linux-gnu-strip -s PPSSPPSDL -o /work/out/PPSSPPSDL
    "

if [ "${OUT_DIR}" != "${WORK_DIR}/out" ]; then
    mkdir -p "${OUT_DIR}"
    cp -a "${WORK_DIR}/out/PPSSPPSDL" "${OUT_DIR}/PPSSPPSDL"
fi

ls -lh "${OUT_DIR}/PPSSPPSDL"
file "${OUT_DIR}/PPSSPPSDL"
sha256sum "${OUT_DIR}/PPSSPPSDL"

if [ "${DO_DEPLOY}" -eq 1 ]; then
    deploy_binary "${OUT_DIR}"
fi
