#!/usr/bin/env bash
# toolkit/gaming/build-melondsds-pgo.sh
# Reproducible 3-pass LTO + PGO ARM64 cross-builder & atomic deployer for
# melonDS DS (melondsds_libretro.so v1.4.0) tuned for Retroid Pocket Duo Lite
# (Qualcomm SM6125 Cortex-A73, ARM64 JIT + fastmem + threaded 3D software rasterizer).
#
# Passes:
#   Pass 1 (Profile Generate): Cross-compile in duofin-cross-trixie:latest with
#          -O3 -mcpu=cortex-a73 -fprofile-generate=/tmp/melondsds-pgo -fprofile-correction
#   Pass 2 (Live 3D NDS Training Run): Execute instrumented core on 10.55.0.1 for ~30s
#          on real 3D NDS workload(s) to collect authentic SM6125 .gcda profiles.
#   Pass 3 (Profile Use + LTO): Rebuild in the exact same build path with
#          -O3 -mcpu=cortex-a73 -flto=auto -fprofile-use=/tmp/melondsds-pgo -fprofile-correction
#
# Usage:
#   bash toolkit/gaming/build-melondsds-pgo.sh \
#       --train-rom /tmp/duo_track1_roms/nds_delve.nds \
#       [--train-rom2 /tmp/duo_track1_roms/nds_rtt.nds] \
#       [--deploy root@10.55.0.1]
#
#   bash toolkit/gaming/build-melondsds-pgo.sh --rollback root@10.55.0.1
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
TOOLCHAIN_DIR="${REPO_ROOT}/duostack/cmake"

MELONDSDS_REPO="${MELONDSDS_REPO:-https://github.com/JesseTG/melonds-ds.git}"
MELONDSDS_TAG="${MELONDSDS_TAG:-v1.4.0}"
CROSS_DOCKER_IMAGE="${CROSS_DOCKER_IMAGE:-duofin-cross-trixie:latest}"
SSH_KEY="${SSH_KEY:-/root/.ssh/duo_ssh_key}"
TARGET_HOST="${TARGET_HOST:-root@10.55.0.1}"
DEVICE_CORE_DIR="${DEVICE_CORE_DIR:-/home/duo/.local/share/duostack/duoretroid/cores}"
WORK_DIR="${WORK_DIR:-/tmp/melondsds-work}"
OUT_DIR="${OUT_DIR:-${WORK_DIR}/out}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 8)}"
TRAIN_ROM=""
TRAIN_ROM2=""
TRAIN_MS="${TRAIN_MS:-22000}"
TRAIN_MS2="${TRAIN_MS2:-10000}"
DO_DEPLOY=0
MODE="build"

while [ $# -gt 0 ]; do
    case "$1" in
        --train-rom)  TRAIN_ROM="${2:-}"; shift 2 ;;
        --train-rom2) TRAIN_ROM2="${2:-}"; shift 2 ;;
        --train-ms)   TRAIN_MS="${2:-22000}"; shift 2 ;;
        --train-ms2)  TRAIN_MS2="${2:-10000}"; shift 2 ;;
        --target)     TARGET_HOST="${2:-}"; shift 2 ;;
        --deploy)     DO_DEPLOY=1; if [ $# -ge 2 ] && [[ "${2:-}" != --* ]]; then TARGET_HOST="$2"; shift 2; else shift; fi ;;
        --rollback)   MODE="rollback"; if [ $# -ge 2 ] && [[ "${2:-}" != --* ]]; then TARGET_HOST="$2"; shift 2; else shift; fi ;;
        --work-dir)   WORK_DIR="${2:-}"; shift 2 ;;
        --out-dir)    OUT_DIR="${2:-}"; shift 2 ;;
        -h|--help)    sed -n '2,23p' "$0"; exit 0 ;;
        *)            echo "Unknown argument: $1" >&2; exit 2 ;;
    esac
done

SSH_OPTS=(-i "${SSH_KEY}" -o StrictHostKeyChecking=no -o ConnectTimeout=10)
remote_exec() {
    ssh "${SSH_OPTS[@]}" "${TARGET_HOST}" "$@"
}

if [ "${MODE}" = "rollback" ]; then
    echo "==> Rolling back melondsds_libretro.so from .orig-backup on ${TARGET_HOST}..."
    remote_exec "
        set -euo pipefail
        if [ ! -f '${DEVICE_CORE_DIR}/melondsds_libretro.so.orig-backup' ]; then
            echo 'ERROR: backup not found at ${DEVICE_CORE_DIR}/melondsds_libretro.so.orig-backup' >&2
            exit 1
        fi
        cp -a '${DEVICE_CORE_DIR}/melondsds_libretro.so.orig-backup' '${DEVICE_CORE_DIR}/melondsds_libretro.so.tmp'
        chown duo:duo '${DEVICE_CORE_DIR}/melondsds_libretro.so.tmp'
        mv -f '${DEVICE_CORE_DIR}/melondsds_libretro.so.tmp' '${DEVICE_CORE_DIR}/melondsds_libretro.so'
        sha256sum '${DEVICE_CORE_DIR}/melondsds_libretro.so' '${DEVICE_CORE_DIR}/melondsds_libretro.so.orig-backup'
    "
    echo "==> Rollback complete."
    exit 0
fi

if [ -z "${TRAIN_ROM}" ]; then
    echo "ERROR: --train-rom <remote_3d_nds_rom_path_on_device> is required for Pass 2 PGO training." >&2
    exit 2
fi

mkdir -p "${WORK_DIR}/deps" "${WORK_DIR}/pgo-data" "${OUT_DIR}"

if [ ! -d "${WORK_DIR}/src/.git" ]; then
    echo "==> Cloning ${MELONDSDS_REPO} (${MELONDSDS_TAG})..."
    git clone --depth 1 --branch "${MELONDSDS_TAG}" --recurse-submodules --shallow-submodules \
        "${MELONDSDS_REPO}" "${WORK_DIR}/src"
else
    echo "==> Reusing existing source checkout at ${WORK_DIR}/src"
fi

# Build reusable builder container layer with git + ca-certificates once (so Pass 1 & Pass 3 are instant)
BUILDER_IMAGE="melondsds-pgo-builder:trixie"
if ! docker image inspect "${BUILDER_IMAGE}" >/dev/null 2>&1; then
    echo "==> Preparing cross-builder image ${BUILDER_IMAGE} (adding git + ca-certificates over ${CROSS_DOCKER_IMAGE})..."
    docker build -t "${BUILDER_IMAGE}" - <<DOCKEREOF
FROM ${CROSS_DOCKER_IMAGE}
RUN apt-get update && apt-get install -y --no-install-recommends git ca-certificates && rm -rf /var/lib/apt/lists/*
DOCKEREOF
fi

run_cross_pass() {
    local pass_name="$1"
    local cflags="$2"
    local ldflags="$3"
    local out_so="$4"
    local mount_pgo="$5"

    echo "==> [${pass_name}] Cross-compiling melondsds_libretro.so (Cortex-A73 ARM64 JIT + Threaded SW)..."
    rm -rf "${WORK_DIR}/build"
    mkdir -p "${WORK_DIR}/build"

    local docker_args=(
        --rm
        -v "${WORK_DIR}:/work"
        -v "${TOOLCHAIN_DIR}:/toolchain:ro"
    )
    if [ "${mount_pgo}" = "1" ]; then
        docker_args+=(-v "${WORK_DIR}/pgo-data:/tmp/melondsds-pgo:ro")
    fi

    docker run "${docker_args[@]}" "${BUILDER_IMAGE}" bash -lc "
        set -euo pipefail
        git config --global --add safe.directory '*'
        cmake -S /work/src -B /work/build -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE=/toolchain/toolchain-aarch64-debian.cmake \
            -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
            -DCMAKE_BUILD_TYPE=Release \
            -DFETCHCONTENT_BASE_DIR=/work/deps \
            -DENABLE_JIT=ON \
            -DENABLE_THREADED_RENDERER=ON \
            -DENABLE_OPENGL=OFF \
            -DENABLE_COMPUTE_RENDERER=OFF \
            -DBUILD_TESTING=OFF \
            -DCMAKE_C_FLAGS_RELEASE='${cflags} -DNDEBUG' \
            -DCMAKE_CXX_FLAGS_RELEASE='${cflags} -DNDEBUG' \
            -DCMAKE_SHARED_LINKER_FLAGS='${ldflags}' \
            -DCMAKE_MODULE_LINKER_FLAGS='${ldflags}'
        cmake --build /work/build -j ${JOBS} --target melondsds_libretro
        SO_PATH=\$(find /work/build -name 'melondsds_libretro.so' | head -n 1)
        if [ -z \"\${SO_PATH}\" ]; then
            echo 'ERROR: melondsds_libretro.so not produced!' >&2
            exit 1
        fi
        cp -f \"\${SO_PATH}\" '/work/out/${out_so}'
        ls -lh '/work/out/${out_so}'
        file '/work/out/${out_so}'
    "
}

# ---------------------------------------------------------------------------
# PASS 1: Profile Generate (-O3 -mcpu=cortex-a73 -fprofile-generate)
# ---------------------------------------------------------------------------
PASS1_FLAGS="-O3 -mcpu=cortex-a73 -fprofile-generate=/tmp/melondsds-pgo -fprofile-correction"
PASS1_LDFLAGS="-fprofile-generate=/tmp/melondsds-pgo"
run_cross_pass "PASS 1: PGO Generate" "${PASS1_FLAGS}" "${PASS1_LDFLAGS}" "melondsds_libretro.pgo-gen.so" "0"

# ---------------------------------------------------------------------------
# PASS 2: Live 3D NDS Training Run on 10.55.0.1 (~30s real SM6125 gameplay!)
# ---------------------------------------------------------------------------
echo "==> [PASS 2: Live 3D NDS Training Run] Deploying instrumented core to ${TARGET_HOST}:/tmp/melondsds-pgo-train/..."
remote_exec "rm -rf /tmp/melondsds-pgo /tmp/melondsds-pgo-train && mkdir -p /tmp/melondsds-pgo /tmp/melondsds-pgo-train && chmod 1777 /tmp/melondsds-pgo && chown duo:duo /tmp/melondsds-pgo-train"
scp "${SSH_OPTS[@]}" "${WORK_DIR}/out/melondsds_libretro.pgo-gen.so" "${TARGET_HOST}:/tmp/melondsds-pgo-train/melondsds_libretro.so"

echo "==> Running instrumented melondsds_libretro.so on ${TRAIN_ROM} (${TRAIN_MS} ms)..."
remote_exec "
    set -euo pipefail
    chown duo:duo /tmp/melondsds-pgo-train/melondsds_libretro.so
    chmod 0755 /tmp/melondsds-pgo-train/melondsds_libretro.so
    su - duo -c 'XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-0 QT_QPA_PLATFORM=wayland DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus /usr/local/bin/duoretroid --bench-core /tmp/melondsds-pgo-train/melondsds_libretro.so --bench-rom ${TRAIN_ROM} --bench-sys nds --bench-ms ${TRAIN_MS}'
"
if [ -n "${TRAIN_ROM2}" ]; then
    echo "==> Running second 3D NDS training workload on ${TRAIN_ROM2} (${TRAIN_MS2} ms)..."
    remote_exec "
        set -euo pipefail
        su - duo -c 'XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-0 QT_QPA_PLATFORM=wayland DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus /usr/local/bin/duoretroid --bench-core /tmp/melondsds-pgo-train/melondsds_libretro.so --bench-rom ${TRAIN_ROM2} --bench-sys nds --bench-ms ${TRAIN_MS2}'
    "
fi

echo "==> Pulling .gcda execution profiles from ${TARGET_HOST}:/tmp/melondsds-pgo..."
rm -rf "${WORK_DIR}/pgo-data"
mkdir -p "${WORK_DIR}/pgo-data"
remote_exec "tar -C /tmp/melondsds-pgo -cf - ." | tar -C "${WORK_DIR}/pgo-data" -xf -
GCDA_COUNT=$(find "${WORK_DIR}/pgo-data" -name '*.gcda' | wc -l)
echo "==> Collected ${GCDA_COUNT} authentic SM6125 .gcda profile files!"
if [ "${GCDA_COUNT}" -lt 10 ]; then
    echo "ERROR: Expected >= 10 .gcda files from Pass 2 training run, got ${GCDA_COUNT}!" >&2
    exit 1
fi
remote_exec "rm -rf /tmp/melondsds-pgo /tmp/melondsds-pgo-train"

# ---------------------------------------------------------------------------
# PASS 3: Profile Use + LTO (-O3 -mcpu=cortex-a73 -flto=auto -fprofile-use)
# ---------------------------------------------------------------------------
PASS3_FLAGS="-O3 -mcpu=cortex-a73 -flto=auto -fprofile-use=/tmp/melondsds-pgo -fprofile-correction -Wno-missing-profile"
PASS3_LDFLAGS="-O3 -mcpu=cortex-a73 -flto=auto -fprofile-use=/tmp/melondsds-pgo -fprofile-correction"
run_cross_pass "PASS 3: PGO Use + LTO" "${PASS3_FLAGS}" "${PASS3_LDFLAGS}" "melondsds_libretro.pgo-lto.so" "1"

echo "==> Stripping and verifying final LTO+PGO binary..."
docker run --rm -v "${WORK_DIR}:/work" "${BUILDER_IMAGE}" bash -lc "
    set -euo pipefail
    cp -f /work/out/melondsds_libretro.pgo-lto.so /work/out/melondsds_libretro.so
    aarch64-linux-gnu-strip --strip-unneeded /work/out/melondsds_libretro.so
    ls -lh /work/out/melondsds_libretro.so
    aarch64-linux-gnu-readelf -d /work/out/melondsds_libretro.so | grep NEEDED
"
cp -f "${WORK_DIR}/out/melondsds_libretro.so" "${OUT_DIR}/melondsds_libretro.so" 2>/dev/null || true
sha256sum "${OUT_DIR}/melondsds_libretro.so"

if [ "${DO_DEPLOY}" -eq 1 ]; then
    echo "==> Deploying LTO+PGO melondsds_libretro.so atomically to ${TARGET_HOST}:${DEVICE_CORE_DIR}/..."
    remote_exec "
        set -euo pipefail
        if [ ! -f '${DEVICE_CORE_DIR}/melondsds_libretro.so.orig-backup' ]; then
            cp -a '${DEVICE_CORE_DIR}/melondsds_libretro.so' '${DEVICE_CORE_DIR}/melondsds_libretro.so.orig-backup'
            chown duo:duo '${DEVICE_CORE_DIR}/melondsds_libretro.so.orig-backup'
        fi
    "
    scp "${SSH_OPTS[@]}" "${OUT_DIR}/melondsds_libretro.so" "${TARGET_HOST}:${DEVICE_CORE_DIR}/melondsds_libretro.so.new"
    remote_exec "
        set -euo pipefail
        chown duo:duo '${DEVICE_CORE_DIR}/melondsds_libretro.so.new'
        chmod 0755 '${DEVICE_CORE_DIR}/melondsds_libretro.so.new'
        mv -f '${DEVICE_CORE_DIR}/melondsds_libretro.so.new' '${DEVICE_CORE_DIR}/melondsds_libretro.so'
        ls -lh '${DEVICE_CORE_DIR}/melondsds_libretro.so' '${DEVICE_CORE_DIR}/melondsds_libretro.so.orig-backup'
        sha256sum '${DEVICE_CORE_DIR}/melondsds_libretro.so' '${DEVICE_CORE_DIR}/melondsds_libretro.so.orig-backup'
    "
    echo "==> Deployed LTO+PGO melondsds_libretro.so cleanly!"
fi
