#!/usr/bin/env bash
# toolkit/gaming/build-hangover-ntsync.sh
# Reproducible ARM64 Unix-only cross-builder, atomic installer & rollback tool for
# Hangover Wine 11.16 (AndreRH/wine@3ea3a14941b6a122b892c84141ce9662c008081e) on
# Retroid Pocket Duo Lite (SM6125, Debian 13 Trixie arm64, kernel 7.2.11-nf /dev/ntsync).
#
# Builds ONLY the 3 ABI-compatible ARM64 Unix binaries (--enable-archs=none, ~60s):
#   - /usr/bin/wineserver                       (complete Linux 6.14+/7.2 /dev/ntsync UAPI)
#   - /usr/lib/wine/aarch64-unix/ntdll.so       (/dev/ntsync + 39-bit ARM64 VA EEXIST skip)
#   - /usr/lib/wine/aarch64-unix/winewayland.so (wl_output.transform rotation + WINE_WAYLAND_RENDER_SCALE)
#
# Usage:
#   # 1. Cross-build from exact upstream commit + patches (Docker duofin-cross-trixie:latest):
#   bash toolkit/gaming/build-hangover-ntsync.sh [--out-dir <dir>] [--deploy root@10.55.0.1]
#
#   # 2. Atomically install staged binaries from /opt/duosteam/wine-11.16-ntsync/full/ on device:
#   bash toolkit/gaming/build-hangover-ntsync.sh --install-staged                 # locally as root
#   bash toolkit/gaming/build-hangover-ntsync.sh --install-staged --deploy root@10.55.0.1
#
#   # 3. Deploy from a local prebuilt directory to device:
#   bash toolkit/gaming/build-hangover-ntsync.sh --from-dir <dir> --deploy root@10.55.0.1
#
#   # 4. Atomically restore original hangover-wine 11.16~trixie binaries from backup:
#   bash toolkit/gaming/build-hangover-ntsync.sh --rollback                       # locally as root
#   bash toolkit/gaming/build-hangover-ntsync.sh --rollback root@10.55.0.1
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PATCH_DIR="${PATCH_DIR:-${SCRIPT_DIR}/patches/hangover-11.16}"

WINE_REPO="${WINE_REPO:-https://github.com/AndreRH/wine.git}"
WINE_COMMIT="${WINE_COMMIT:-3ea3a14941b6a122b892c84141ce9662c008081e}"
CROSS_DOCKER_IMAGE="${CROSS_DOCKER_IMAGE:-duofin-cross-trixie:latest}"
SSH_KEY="${SSH_KEY:-/root/.ssh/duo_ssh_key}"
STAGED_DIR="${STAGED_DIR:-/opt/duosteam/wine-11.16-ntsync/full}"
BACKUP_DIR="${BACKUP_DIR:-/opt/duosteam/wine-11.16-orig-backup}"
OUT_DIR="${OUT_DIR:-${SCRIPT_DIR}/../../out/hangover-11.16-ntsync}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 8)}"

MODE="build"
DEPLOY_HOST=""
FROM_DIR=""

usage() {
    sed -n '2,28p' "$0"
}

while [ $# -gt 0 ]; do
    case "$1" in
        --install-staged)
            MODE="install-staged"
            shift
            ;;
        --deploy)
            DEPLOY_HOST="${2:-}"
            shift 2
            ;;
        --from-dir)
            MODE="deploy-dir"
            FROM_DIR="${2:-}"
            shift 2
            ;;
        --rollback)
            MODE="rollback"
            if [ $# -ge 2 ] && [[ "${2:-}" != --* ]]; then
                DEPLOY_HOST="$2"
                shift 2
            else
                shift
            fi
            ;;
        --out-dir)
            OUT_DIR="${2:-}"
            shift 2
            ;;
        --staged-dir)
            STAGED_DIR="${2:-}"
            shift 2
            ;;
        --backup-dir)
            BACKUP_DIR="${2:-}"
            shift 2
            ;;
        --patch-dir)
            PATCH_DIR="${2:-}"
            shift 2
            ;;
        --image)
            CROSS_DOCKER_IMAGE="${2:-}"
            shift 2
            ;;
        --ssh-key)
            SSH_KEY="${2:-}"
            shift 2
            ;;
        --jobs)
            JOBS="${2:-}"
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
    esac
done

ssh_opts=(-o BatchMode=yes -o StrictHostKeyChecking=no -o ConnectTimeout=10)
if [ -f "$SSH_KEY" ]; then
    ssh_opts+=(-i "$SSH_KEY")
fi

run_remote() {
    local host="$1"
    shift
    ssh "${ssh_opts[@]}" "$host" "$@"
}

atomic_install_local() {
    local src_dir="$1"
    if [ "$(id -u)" -ne 0 ]; then
        echo "ERROR: Local install requires root privileges." >&2
        exit 1
    fi
    for f in wineserver ntdll.so winewayland.so; do
        if [ ! -f "${src_dir}/${f}" ]; then
            echo "ERROR: Missing binary ${src_dir}/${f}" >&2
            exit 1
        fi
    done
    if ! grep -aqF '/dev/ntsync' "${src_dir}/wineserver"; then
        echo "ERROR: ${src_dir}/wineserver does not contain '/dev/ntsync'!" >&2
        exit 1
    fi
    if ! grep -aqF '/proc/self/maps' "${src_dir}/ntdll.so"; then
        echo "ERROR: ${src_dir}/ntdll.so does not contain '/proc/self/maps' (39-bit VA patch)!" >&2
        exit 1
    fi

    # 1. Preserve original hangover-wine 11.16~trixie binaries once (never overwrite!)
    mkdir -p "$BACKUP_DIR"
    if [ ! -f "${BACKUP_DIR}/wineserver" ]; then
        cp -a /usr/bin/wineserver "${BACKUP_DIR}/wineserver"
    fi
    if [ ! -f "${BACKUP_DIR}/ntdll.so" ]; then
        cp -a /usr/lib/wine/aarch64-unix/ntdll.so "${BACKUP_DIR}/ntdll.so"
    fi
    if [ ! -f "${BACKUP_DIR}/winewayland.so" ]; then
        cp -a /usr/lib/wine/aarch64-unix/winewayland.so "${BACKUP_DIR}/winewayland.so"
    fi

    # 2. Stop any lingering wineservers cleanly before atomic swap
    pkill -x wineserver 2>/dev/null || true
    sleep 0.2

    # 3. Atomic install (stage in same directory + mv -f)
    install -m 0755 "${src_dir}/wineserver" "/usr/bin/wineserver.new.$$"
    mv -f "/usr/bin/wineserver.new.$$" /usr/bin/wineserver

    install -m 0644 "${src_dir}/ntdll.so" "/usr/lib/wine/aarch64-unix/ntdll.so.new.$$"
    mv -f "/usr/lib/wine/aarch64-unix/ntdll.so.new.$$" /usr/lib/wine/aarch64-unix/ntdll.so

    install -m 0644 "${src_dir}/winewayland.so" "/usr/lib/wine/aarch64-unix/winewayland.so.new.$$"
    mv -f "/usr/lib/wine/aarch64-unix/winewayland.so.new.$$" /usr/lib/wine/aarch64-unix/winewayland.so

    # 4. Verify SHA-256 parity and /dev/ntsync strings
    for pair in \
        "${src_dir}/wineserver:/usr/bin/wineserver" \
        "${src_dir}/ntdll.so:/usr/lib/wine/aarch64-unix/ntdll.so" \
        "${src_dir}/winewayland.so:/usr/lib/wine/aarch64-unix/winewayland.so"; do
        local s="${pair%%:*}"
        local d="${pair#*:}"
        local sh_s sh_d
        sh_s="$(sha256sum "$s" | awk '{print $1}')"
        sh_d="$(sha256sum "$d" | awk '{print $1}')"
        if [ "$sh_s" != "$sh_d" ]; then
            echo "ERROR: SHA-256 mismatch on ${d} (${sh_d} != ${sh_s})" >&2
            exit 1
        fi
        echo "INSTALLED ${d} sha256=${sh_d}"
    done
    grep -aqF '/dev/ntsync' /usr/bin/wineserver
    grep -aqF '/proc/self/maps' /usr/lib/wine/aarch64-unix/ntdll.so
    grep -aqF 'WINE_WAYLAND_RENDER_SCALE' /usr/lib/wine/aarch64-unix/winewayland.so
    echo "VERIFY_OK: /dev/ntsync + WINE_WAYLAND_RENDER_SCALE active in installed Hangover 11.16 binaries."
}

atomic_install_remote() {
    local host="$1"
    local src_mode="$2"   # "staged" or local dir path
    local remote_src="$STAGED_DIR"

    if [ "$src_mode" != "staged" ]; then
        for f in wineserver ntdll.so winewayland.so; do
            if [ ! -f "${src_mode}/${f}" ]; then
                echo "ERROR: Missing local binary ${src_mode}/${f}" >&2
                exit 1
            fi
        done
        echo "[deploy] Uploading freshly built Hangover 11.16 binaries to ${host}:${STAGED_DIR}..."
        run_remote "$host" "mkdir -p '${STAGED_DIR}'"
        scp "${ssh_opts[@]}" \
            "${src_mode}/wineserver" \
            "${src_mode}/ntdll.so" \
            "${src_mode}/winewayland.so" \
            "${host}:${STAGED_DIR}/"
    fi

    echo "[deploy] Atomically installing from ${host}:${remote_src} (backup: ${BACKUP_DIR})..."
    run_remote "$host" bash -s -- "$remote_src" "$BACKUP_DIR" <<'REMOTE_EOF'
set -euo pipefail
SRC_DIR="$1"
BAK_DIR="$2"

for f in wineserver ntdll.so winewayland.so; do
    if [ ! -f "${SRC_DIR}/${f}" ]; then
        echo "ERROR: Missing staged binary ${SRC_DIR}/${f}" >&2
        exit 1
    fi
done
grep -aqF '/dev/ntsync' "${SRC_DIR}/wineserver" || { echo "ERROR: wineserver missing /dev/ntsync" >&2; exit 1; }
grep -aqF '/proc/self/maps' "${SRC_DIR}/ntdll.so" || { echo "ERROR: ntdll.so missing /proc/self/maps" >&2; exit 1; }

mkdir -p "${BAK_DIR}"
[ ! -f "${BAK_DIR}/wineserver" ] && cp -a /usr/bin/wineserver "${BAK_DIR}/wineserver"
[ ! -f "${BAK_DIR}/ntdll.so" ] && cp -a /usr/lib/wine/aarch64-unix/ntdll.so "${BAK_DIR}/ntdll.so"
[ ! -f "${BAK_DIR}/winewayland.so" ] && cp -a /usr/lib/wine/aarch64-unix/winewayland.so "${BAK_DIR}/winewayland.so"

pkill -x wineserver 2>/dev/null || true
sleep 0.2

install -m 0755 "${SRC_DIR}/wineserver" "/usr/bin/wineserver.new.$$"
mv -f "/usr/bin/wineserver.new.$$" /usr/bin/wineserver

install -m 0644 "${SRC_DIR}/ntdll.so" "/usr/lib/wine/aarch64-unix/ntdll.so.new.$$"
mv -f "/usr/lib/wine/aarch64-unix/ntdll.so.new.$$" /usr/lib/wine/aarch64-unix/ntdll.so

install -m 0644 "${SRC_DIR}/winewayland.so" "/usr/lib/wine/aarch64-unix/winewayland.so.new.$$"
mv -f "/usr/lib/wine/aarch64-unix/winewayland.so.new.$$" /usr/lib/wine/aarch64-unix/winewayland.so

for pair in \
    "${SRC_DIR}/wineserver:/usr/bin/wineserver" \
    "${SRC_DIR}/ntdll.so:/usr/lib/wine/aarch64-unix/ntdll.so" \
    "${SRC_DIR}/winewayland.so:/usr/lib/wine/aarch64-unix/winewayland.so"; do
    s="${pair%%:*}"
    d="${pair#*:}"
    sh_s="$(sha256sum "$s" | awk '{print $1}')"
    sh_d="$(sha256sum "$d" | awk '{print $1}')"
    [ "$sh_s" = "$sh_d" ] || { echo "ERROR: SHA-256 mismatch on ${d}" >&2; exit 1; }
    echo "INSTALLED ${d} sha256=${sh_d}"
done
grep -aqF '/dev/ntsync' /usr/bin/wineserver
grep -aqF '/proc/self/maps' /usr/lib/wine/aarch64-unix/ntdll.so
grep -aqF 'WINE_WAYLAND_RENDER_SCALE' /usr/lib/wine/aarch64-unix/winewayland.so
echo "VERIFY_OK: /dev/ntsync + 39-bit VA skip + winewayland transform/scale installed."
REMOTE_EOF
}

rollback_local() {
    if [ "$(id -u)" -ne 0 ]; then
        echo "ERROR: Local rollback requires root privileges." >&2
        exit 1
    fi
    for f in wineserver ntdll.so winewayland.so; do
        if [ ! -f "${BACKUP_DIR}/${f}" ]; then
            echo "ERROR: Backup missing ${BACKUP_DIR}/${f}" >&2
            exit 1
        fi
    done
    pkill -x wineserver 2>/dev/null || true
    sleep 0.2

    install -m 0755 "${BACKUP_DIR}/wineserver" "/usr/bin/wineserver.orig.$$"
    mv -f "/usr/bin/wineserver.orig.$$" /usr/bin/wineserver

    install -m 0644 "${BACKUP_DIR}/ntdll.so" "/usr/lib/wine/aarch64-unix/ntdll.so.orig.$$"
    mv -f "/usr/lib/wine/aarch64-unix/ntdll.so.orig.$$" /usr/lib/wine/aarch64-unix/ntdll.so

    install -m 0644 "${BACKUP_DIR}/winewayland.so" "/usr/lib/wine/aarch64-unix/winewayland.so.orig.$$"
    mv -f "/usr/lib/wine/aarch64-unix/winewayland.so.orig.$$" /usr/lib/wine/aarch64-unix/winewayland.so

    sha256sum /usr/bin/wineserver /usr/lib/wine/aarch64-unix/ntdll.so /usr/lib/wine/aarch64-unix/winewayland.so
    echo "ROLLBACK_OK: Restored original hangover-wine 11.16~trixie binaries from ${BACKUP_DIR}."
}

rollback_remote() {
    local host="$1"
    echo "[rollback] Atomically restoring original binaries on ${host} from ${BACKUP_DIR}..."
    run_remote "$host" bash -s -- "$BACKUP_DIR" <<'REMOTE_EOF'
set -euo pipefail
BAK_DIR="$1"
for f in wineserver ntdll.so winewayland.so; do
    [ -f "${BAK_DIR}/${f}" ] || { echo "ERROR: Missing backup ${BAK_DIR}/${f}" >&2; exit 1; }
done
pkill -x wineserver 2>/dev/null || true
sleep 0.2

install -m 0755 "${BAK_DIR}/wineserver" "/usr/bin/wineserver.orig.$$"
mv -f "/usr/bin/wineserver.orig.$$" /usr/bin/wineserver

install -m 0644 "${BAK_DIR}/ntdll.so" "/usr/lib/wine/aarch64-unix/ntdll.so.orig.$$"
mv -f "/usr/lib/wine/aarch64-unix/ntdll.so.orig.$$" /usr/lib/wine/aarch64-unix/ntdll.so

install -m 0644 "${BAK_DIR}/winewayland.so" "/usr/lib/wine/aarch64-unix/winewayland.so.orig.$$"
mv -f "/usr/lib/wine/aarch64-unix/winewayland.so.orig.$$" /usr/lib/wine/aarch64-unix/winewayland.so

for pair in \
    "${BAK_DIR}/wineserver:/usr/bin/wineserver" \
    "${BAK_DIR}/ntdll.so:/usr/lib/wine/aarch64-unix/ntdll.so" \
    "${BAK_DIR}/winewayland.so:/usr/lib/wine/aarch64-unix/winewayland.so"; do
    s="${pair%%:*}"
    d="${pair#*:}"
    sh_s="$(sha256sum "$s" | awk '{print $1}')"
    sh_d="$(sha256sum "$d" | awk '{print $1}')"
    [ "$sh_s" = "$sh_d" ] || { echo "ERROR: Rollback SHA-256 mismatch on ${d}" >&2; exit 1; }
    echo "RESTORED ${d} sha256=${sh_d}"
done
echo "ROLLBACK_OK: Original hangover-wine 11.16~trixie binaries restored."
REMOTE_EOF
}

cross_build_hangover() {
    for req in ntsync.h 01-ntdll-39bit-va-skip.patch 02-winewayland-transform-and-render-scale.patch; do
        if [ ! -f "${PATCH_DIR}/${req}" ]; then
            echo "ERROR: Missing patch file ${PATCH_DIR}/${req}" >&2
            exit 1
        fi
    done

    if ! command -v docker >/dev/null 2>&1; then
        echo "ERROR: docker is required for reproducible ARM64 cross-build." >&2
        exit 1
    fi

    mkdir -p "$OUT_DIR"
    local abs_out abs_patches
    abs_out="$(cd "$OUT_DIR" && pwd)"
    abs_patches="$(cd "$PATCH_DIR" && pwd)"

    echo "[build] Cross-compiling Hangover Wine 11.16 (${WINE_COMMIT}) inside ${CROSS_DOCKER_IMAGE}..."
    docker run --rm \
        -e WINE_REPO="$WINE_REPO" \
        -e WINE_COMMIT="$WINE_COMMIT" \
        -e JOBS="$JOBS" \
        -v "${abs_patches}:/patches:ro" \
        -v "${abs_out}:/out" \
        "$CROSS_DOCKER_IMAGE" \
        bash -euo pipefail -c '
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    git flex bison gettext pkg-config ca-certificates \
    libxkbregistry-dev:arm64 libvulkan-dev:arm64 libunwind-dev:arm64 \
    libfreetype-dev:arm64 libfontconfig1-dev:arm64 libx11-dev:arm64 \
    libwayland-dev:arm64 libegl-dev:arm64 libxkbcommon-dev:arm64 >/dev/null

# Install complete Linux 6.14+/7.2 ntsync UAPI header (replaces partial Debian 6.12 header)
install -m 0644 /patches/ntsync.h /usr/include/linux/ntsync.h
if [ -d /usr/aarch64-linux-gnu/include/linux ]; then
    install -m 0644 /patches/ntsync.h /usr/aarch64-linux-gnu/include/linux/ntsync.h
fi
if [ -d /usr/include/aarch64-linux-gnu/linux ]; then
    install -m 0644 /patches/ntsync.h /usr/include/aarch64-linux-gnu/linux/ntsync.h
fi

mkdir -p /work/wine
cd /work/wine
git init -q
git remote add origin "$WINE_REPO"
git fetch -q --depth 1 origin "$WINE_COMMIT"
git checkout -q FETCH_HEAD

git apply /patches/01-ntdll-39bit-va-skip.patch
git apply /patches/02-winewayland-transform-and-render-scale.patch

# 1. Host build tools (~15s)
mkdir -p /work/build-tools
cd /work/build-tools
/work/wine/configure --enable-win64 --without-x --without-freetype --without-mingw --disable-tests >/dev/null
make -j"$JOBS" __tooldeps__ >/dev/null

# 2. Pure ARM64 Unix cross-build (--enable-archs=none skips PE/MinGW completely, ~45s)
mkdir -p /work/build-arm64
cd /work/build-arm64
/work/wine/configure \
    --prefix=/usr \
    --enable-win64 \
    --enable-archs=none \
    --disable-tests \
    --host=aarch64-linux-gnu \
    --with-wine-tools=/work/build-tools \
    CC=aarch64-linux-gnu-gcc \
    PKG_CONFIG=/usr/bin/aarch64-linux-gnu-pkg-config \
    CFLAGS="-O2 -g0" >/dev/null

grep -q "^#define HAVE_LINUX_NTSYNC_H 1" include/config.h || { echo "ERROR: HAVE_LINUX_NTSYNC_H != 1" >&2; exit 1; }
grep -q "^#define HAVE_LIBWAYLAND_EGL 1" include/config.h || { echo "ERROR: HAVE_LIBWAYLAND_EGL != 1" >&2; exit 1; }

make -j"$JOBS" server/wineserver dlls/ntdll/ntdll.so dlls/winewayland.drv/winewayland.so
aarch64-linux-gnu-strip --strip-unneeded server/wineserver dlls/ntdll/ntdll.so dlls/winewayland.drv/winewayland.so

grep -aqF "/dev/ntsync" server/wineserver || { echo "ERROR: wineserver missing /dev/ntsync" >&2; exit 1; }
grep -aqF "/proc/self/maps" dlls/ntdll/ntdll.so || { echo "ERROR: ntdll.so missing /proc/self/maps" >&2; exit 1; }
grep -aqF "WINE_WAYLAND_RENDER_SCALE" dlls/winewayland.drv/winewayland.so || { echo "ERROR: winewayland.so missing WINE_WAYLAND_RENDER_SCALE" >&2; exit 1; }

install -m 0755 server/wineserver /out/wineserver
install -m 0644 dlls/ntdll/ntdll.so /out/ntdll.so
install -m 0644 dlls/winewayland.drv/winewayland.so /out/winewayland.so
sha256sum /out/wineserver /out/ntdll.so /out/winewayland.so
'
    echo "[build] Cross-build complete in ${abs_out}"
}

case "$MODE" in
    install-staged)
        if [ -n "$DEPLOY_HOST" ]; then
            atomic_install_remote "$DEPLOY_HOST" "staged"
        else
            atomic_install_local "$STAGED_DIR"
        fi
        ;;
    deploy-dir)
        if [ -z "$FROM_DIR" ] || [ ! -d "$FROM_DIR" ]; then
            echo "ERROR: --from-dir directory does not exist: ${FROM_DIR}" >&2
            exit 1
        fi
        if [ -n "$DEPLOY_HOST" ]; then
            atomic_install_remote "$DEPLOY_HOST" "$FROM_DIR"
        else
            atomic_install_local "$FROM_DIR"
        fi
        ;;
    rollback)
        if [ -n "$DEPLOY_HOST" ]; then
            rollback_remote "$DEPLOY_HOST"
        else
            rollback_local
        fi
        ;;
    build)
        cross_build_hangover
        if [ -n "$DEPLOY_HOST" ]; then
            atomic_install_remote "$DEPLOY_HOST" "$OUT_DIR"
        fi
        ;;
esac
