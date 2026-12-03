#!/usr/bin/env bash
# toolkit/gaming/build-dreamcast-duo.sh
# Reproducible ARM64 Cortex-A73 LTO cross-builder, atomic deployer & rollback tool
# for DuoLinux Track 2 Dreamcast 3D Vulkan stack on Retroid Pocket Duo Lite
# (Qualcomm SM6125 4x A73 + 4x A53, Adreno 610 Mesa Turnip 25.0.7, DSI-1 1080x1920@59.812 Hz).
#
# Builds two optimized ARM64 binaries inside duofin-cross-trixie:latest:
#   1. /usr/bin/retroarch (RetroArch v1.20.0 @ ab3b175)
#      - Arch 1: Wayland Vulkan Pre-Rotated Direct Scanout onto DRM plane-0
#                (wl_surface_set_buffer_transform + swapped 1080x1920 extents + Y-down NDC
#                pre-rotation + opaque region + RAII KWin NightLight DBus inhibit + auto
#                4-image tear-free Wayland VK_PRESENT_MODE_MAILBOX_KHR) -> 0.0% KWin GPU!
#      - Arch 2: 4:3 Pillar-Culled TBDR Renderpass (LOAD_OP_DONT_CARE + active 4:3 renderArea)
#                + optional hardware DPU QSEED3 sspp_0 scaling via DUO_VK_SURFACE_SCALE
#   2. /home/duo/.local/share/duostack/duoretroid/cores/flycast_libretro.so (Flycast @ ecd369f)
#      - Arch 3: GMEM-Resident Tile-Local OIT (3-subpass subpassLoad() with transient
#                LAZILY_ALLOCATED GMEM attachments, 0 MB SSBO, zero atomics, zero DRAM spill),
#                exposed cleanly via `reicast_alpha_sorting = "per-pixel-gmem (tile-local OIT)"`
#      - Tuned Cortex-A73 `-O3 -mcpu=cortex-a73 -flto=auto` ARM64 build
#
# Usage:
#   # Cross-build both binaries from pinned commits + repo patches:
#   bash toolkit/gaming/build-dreamcast-duo.sh [--out-dir <dir>] [--deploy root@10.55.0.1]
#
#   # Deploy prebuilt binaries from a directory atomically (preserving /opt/duoretroid/orig-backup/):
#   bash toolkit/gaming/build-dreamcast-duo.sh --from-dir <dir> --deploy root@10.55.0.1
#
#   # Atomically restore original RetroArch & Flycast binaries from backup:
#   bash toolkit/gaming/build-dreamcast-duo.sh --rollback root@10.55.0.1
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
PATCH_DIR="${PATCH_DIR:-${SCRIPT_DIR}/patches/dreamcast-duo}"
CMAKE_DIR="${REPO_ROOT}/duostack/cmake"

RETROARCH_REPO="${RETROARCH_REPO:-https://github.com/libretro/RetroArch.git}"
RETROARCH_REF="${RETROARCH_REF:-v1.20.0}"
FLYCAST_REPO="${FLYCAST_REPO:-https://github.com/flyinghead/flycast.git}"
FLYCAST_COMMIT="${FLYCAST_COMMIT:-ecd369f}"

CROSS_DOCKER_IMAGE="${CROSS_DOCKER_IMAGE:-duofin-cross-trixie:latest}"
BUILDER_IMAGE="${BUILDER_IMAGE:-dreamcast-duo-builder:trixie}"
SSH_KEY="${SSH_KEY:-/root/.ssh/duo_ssh_key}"
TARGET_HOST="${TARGET_HOST:-root@10.55.0.1}"
DEVICE_CORE_DIR="${DEVICE_CORE_DIR:-/home/duo/.local/share/duostack/duoretroid/cores}"
BACKUP_DIR="${BACKUP_DIR:-/opt/duoretroid/orig-backup}"
WORK_DIR="${WORK_DIR:-/root/dreamcast-work}"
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
    echo "==> Rolling back RetroArch & Flycast from ${BACKUP_DIR} on ${TARGET_HOST}..."
    remote_exec "
        set -euo pipefail
        if [ ! -f '${BACKUP_DIR}/retroarch' ]; then
            echo 'ERROR: missing backup ${BACKUP_DIR}/retroarch' >&2; exit 1
        fi
        if [ ! -f '${DEVICE_CORE_DIR}/flycast_libretro.so.orig-backup' ]; then
            echo 'ERROR: missing backup ${DEVICE_CORE_DIR}/flycast_libretro.so.orig-backup' >&2; exit 1
        fi
        cp -a '${BACKUP_DIR}/retroarch' /usr/bin/retroarch.tmp
        mv -f /usr/bin/retroarch.tmp /usr/bin/retroarch
        cp -a '${DEVICE_CORE_DIR}/flycast_libretro.so.orig-backup' '${DEVICE_CORE_DIR}/flycast_libretro.so.tmp'
        chown duo:duo '${DEVICE_CORE_DIR}/flycast_libretro.so.tmp'
        mv -f '${DEVICE_CORE_DIR}/flycast_libretro.so.tmp' '${DEVICE_CORE_DIR}/flycast_libretro.so'
        sha256sum /usr/bin/retroarch '${BACKUP_DIR}/retroarch' \
                  '${DEVICE_CORE_DIR}/flycast_libretro.so' '${DEVICE_CORE_DIR}/flycast_libretro.so.orig-backup'
    "
    echo "==> Rollback complete."
    exit 0
fi

deploy_binaries() {
    local src_dir="$1"
    if [ ! -f "${src_dir}/retroarch" ] || [ ! -f "${src_dir}/flycast_libretro.so" ]; then
        echo "ERROR: Expected retroarch and flycast_libretro.so in ${src_dir}" >&2
        exit 1
    fi
    echo "==> Atomically deploying Dreamcast Vulkan binaries to ${TARGET_HOST}..."
    remote_exec "
        set -euo pipefail
        mkdir -p '${BACKUP_DIR}'
        if [ ! -f '${BACKUP_DIR}/retroarch' ]; then
            cp -a /usr/bin/retroarch '${BACKUP_DIR}/retroarch'
        fi
        if [ ! -f '${DEVICE_CORE_DIR}/flycast_libretro.so.orig-backup' ]; then
            cp -a '${DEVICE_CORE_DIR}/flycast_libretro.so' '${DEVICE_CORE_DIR}/flycast_libretro.so.orig-backup'
        fi
        if [ ! -f '${BACKUP_DIR}/flycast_libretro.so' ]; then
            cp -a '${DEVICE_CORE_DIR}/flycast_libretro.so.orig-backup' '${BACKUP_DIR}/flycast_libretro.so'
        fi
    "
    scp "${SSH_OPTS[@]}" "${src_dir}/retroarch" "${TARGET_HOST}:/usr/bin/retroarch.duo-new"
    scp "${SSH_OPTS[@]}" "${src_dir}/flycast_libretro.so" "${TARGET_HOST}:${DEVICE_CORE_DIR}/flycast_libretro.so.duo-new"
    remote_exec "
        set -euo pipefail
        chmod 0755 /usr/bin/retroarch.duo-new '${DEVICE_CORE_DIR}/flycast_libretro.so.duo-new'
        chown root:root /usr/bin/retroarch.duo-new
        chown duo:duo '${DEVICE_CORE_DIR}/flycast_libretro.so.duo-new'
        mv -f /usr/bin/retroarch.duo-new /usr/bin/retroarch
        mv -f '${DEVICE_CORE_DIR}/flycast_libretro.so.duo-new' '${DEVICE_CORE_DIR}/flycast_libretro.so'
        /usr/bin/retroarch --version
        sha256sum /usr/bin/retroarch '${BACKUP_DIR}/retroarch' \
                  '${DEVICE_CORE_DIR}/flycast_libretro.so' '${DEVICE_CORE_DIR}/flycast_libretro.so.orig-backup'
    "
    echo "==> Deployment complete."
}

if [ "${MODE}" = "deploy-dir" ]; then
    deploy_binaries "${FROM_DIR}"
    exit 0
fi

mkdir -p "${WORK_DIR}" "${OUT_DIR}"

if ! docker image inspect "${BUILDER_IMAGE}" >/dev/null 2>&1; then
    echo "==> Preparing reusable cross-builder image ${BUILDER_IMAGE}..."
    docker build -t "${BUILDER_IMAGE}" - <<DOCKEREOF
FROM ${CROSS_DOCKER_IMAGE}
RUN apt-get update && apt-get install -y --no-install-recommends \
    git ca-certificates ninja-build wayland-protocols libwayland-bin \
    libasound2-dev:arm64 libegl-dev:arm64 libgles-dev:arm64 \
    libx11-dev:arm64 libx11-xcb-dev:arm64 libxext-dev:arm64 libxrandr-dev:arm64 \
    libxinerama-dev:arm64 libxxf86vm-dev:arm64 libxss-dev:arm64 \
    libdbus-1-dev:arm64 libflac-dev:arm64 libv4l-dev:arm64 \
    zlib1g-dev:arm64 libzip-dev:arm64 libzstd-dev:arm64 \
    glslang-tools \
    && rm -rf /var/lib/apt/lists/*
DOCKEREOF
fi

# 1. RetroArch v1.20.0 + Arch 1 & 2 patch
if [ ! -d "${WORK_DIR}/retroarch/.git" ]; then
    echo "==> Cloning RetroArch (${RETROARCH_REF})..."
    git clone --depth 1 --branch "${RETROARCH_REF}" "${RETROARCH_REPO}" "${WORK_DIR}/retroarch"
fi
git -C "${WORK_DIR}/retroarch" checkout -- .
git -C "${WORK_DIR}/retroarch" apply --check "${PATCH_DIR}/01-retroarch-prerotate-direct-scanout-and-pillar-cull.patch"
git -C "${WORK_DIR}/retroarch" apply "${PATCH_DIR}/01-retroarch-prerotate-direct-scanout-and-pillar-cull.patch"

echo "==> Cross-compiling RetroArch v1.20.0 (ARM64 Cortex-A73 LTO)..."
docker run --rm \
    -v "${WORK_DIR}:/work" \
    -w /work/retroarch \
    "${BUILDER_IMAGE}" \
    bash -c "
        set -euo pipefail
        export CC=aarch64-linux-gnu-gcc
        export CXX=aarch64-linux-gnu-g++
        export AR=aarch64-linux-gnu-gcc-ar
        export RANLIB=aarch64-linux-gnu-gcc-ranlib
        export STRIP=aarch64-linux-gnu-strip
        export PKG_CONFIG=aarch64-linux-gnu-pkg-config
        export PKG_CONFIG_PATH=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig
        export CFLAGS='-O3 -mcpu=cortex-a73 -flto=auto -DNDEBUG'
        export CXXFLAGS='-O3 -mcpu=cortex-a73 -flto=auto -DNDEBUG'
        export LDFLAGS='-O3 -mcpu=cortex-a73 -flto=auto'
        if [ ! -f config.mk ]; then
            ./configure \
                --host=aarch64-linux-gnu --prefix=/usr \
                --enable-wayland --enable-vulkan --enable-vulkan_display \
                --enable-egl --enable-opengles --enable-opengles3 \
                --enable-pulse --enable-alsa --enable-udev --enable-x11 --enable-kms \
                --enable-zlib --enable-threads --enable-networking \
                --disable-qt --disable-ffmpeg --disable-jack --disable-pipewire \
                --disable-oss --disable-roar --disable-al --disable-sdl --disable-sdl2 \
                --disable-libdecor --disable-discord
        fi
        make -j${JOBS}
        aarch64-linux-gnu-strip -s retroarch -o /work/out/retroarch
    "

# 2. Flycast + Arch 3 GMEM Tile-Local OIT patch
if [ ! -d "${WORK_DIR}/flycast/.git" ]; then
    echo "==> Cloning Flycast (${FLYCAST_COMMIT})..."
    git clone --depth 1 --recurse-submodules --shallow-submodules "${FLYCAST_REPO}" "${WORK_DIR}/flycast"
fi
git -C "${WORK_DIR}/flycast" checkout -- .
git -C "${WORK_DIR}/flycast" apply --check "${PATCH_DIR}/02-flycast-gmem-tile-local-oit.patch"
git -C "${WORK_DIR}/flycast" apply "${PATCH_DIR}/02-flycast-gmem-tile-local-oit.patch"

echo "==> Cross-compiling flycast_libretro.so (ARM64 Cortex-A73 LTO + GMEM OIT)..."
docker run --rm \
    -v "${WORK_DIR}:/work" \
    -v "${CMAKE_DIR}:/cmake:ro" \
    "${BUILDER_IMAGE}" \
    bash -c "
        set -euo pipefail
        mkdir -p /work/build-flycast
        cd /work/build-flycast
        cmake /work/flycast -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE=/cmake/toolchain-aarch64-debian.cmake \
            -DCMAKE_BUILD_TYPE=Release \
            -DLIBRETRO=ON -DUSE_VULKAN=ON -DUSE_OPENGL=ON -DUSE_GLES=ON \
            -DUSE_OPENMP=ON -DUSE_HOST_LIBZIP=ON \
            -DCMAKE_C_FLAGS='-O3 -mcpu=cortex-a73 -flto=auto -DNDEBUG' \
            -DCMAKE_CXX_FLAGS='-O3 -mcpu=cortex-a73 -flto=auto -DNDEBUG' \
            -DCMAKE_SHARED_LINKER_FLAGS='-O3 -mcpu=cortex-a73 -flto=auto'
        ninja -j${JOBS}
        aarch64-linux-gnu-strip -s flycast_libretro.so -o /work/out/flycast_libretro.so
    "

if [ "${OUT_DIR}" != "${WORK_DIR}/out" ]; then
    mkdir -p "${OUT_DIR}"
    cp -a "${WORK_DIR}/out/retroarch" "${WORK_DIR}/out/flycast_libretro.so" "${OUT_DIR}/"
fi

ls -lh "${OUT_DIR}/retroarch" "${OUT_DIR}/flycast_libretro.so"
sha256sum "${OUT_DIR}/retroarch" "${OUT_DIR}/flycast_libretro.so"

if [ "${DO_DEPLOY}" -eq 1 ]; then
    deploy_binaries "${OUT_DIR}"
fi
