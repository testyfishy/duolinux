#!/bin/bash
# Reproducible DuoLinux cross-build script for experimental upstream Wine 12.0 (ARM64EC + ARM64X + WOW64 i386)
# with native Linux /dev/ntsync support and all 4 DuoLinux patches (01..04-*-wine12.patch):
#   01: winewayland.drv DSI-1 transform fix + WINE_WAYLAND_RENDER_SCALE
#   02: ntdll/wow64 HODLL/HODLL64 env overrides + wine.inf FEX-2612.1 defaults
#   03: ARM64 CNTVCT_EL0 QPC fastpath + fast NtYieldExecution (0 getrusage)
#   04: ARM64EC/AArch64 Cortex-A73 NEON + DC ZVA memcpy/memmove/memset in msvcrt/ucrtbase/ntdll
#
# NOTE: System Hangover Wine 11.16 (/usr/bin/wine, patches/wine/03-ntdll-arm64-cntvct-qpc-and-fast-yield.patch)
#       remains the DuoLinux production default. Wine 12.0-rc2 is held opt-in pending upstream Wine 12.0 stable
#       fixing a 4/4 Unity 2019.4 (UnityPlayer.dll+0x13F2200) NULL-write crash in FFVI Pixel Remaster.
#
# Target hardware: Retroid Pocket Duo Lite (SM6125, Cortex-A73/A53 ARMv8.0-A, Debian Trixie GLIBC 2.41).
# Output: Isolated side-by-side relocatable tarball (/opt/wine-12.0/) that coexists safely with
#         system Hangover Wine 11.16 (/usr/bin/wine) for zero-risk A/B benchmarking.
#
# Usage:
#   bash build-wine-arm64ec.sh [--ref wine-12.0-rc2] [--prefix /opt/wine-12.0] [--jobs 5]
#                              [--work-dir /var/tmp/oss-wave3/work-wine12]
#                              [--out-dir /var/tmp/oss-wave3/userspace]
#                              [--llvm-mingw /root/fex2611_build/llvm-mingw]
#                              [--patch-dir patches/wine]
#
# Side-by-side FEX-2612.1 / Box64 DLL hookup on target device (after extracting tarball to /opt/):
#   ln -sf /usr/lib/wine/aarch64-windows/libarm64ecfex.dll /opt/wine-12.0/lib/wine/aarch64-windows/
#   ln -sf /usr/lib/wine/aarch64-windows/libwow64fex.dll   /opt/wine-12.0/lib/wine/aarch64-windows/
#   ln -sf /usr/lib/wine/aarch64-windows/box64ec.dll       /opt/wine-12.0/lib/wine/aarch64-windows/
#   ln -sf /usr/lib/wine/aarch64-windows/wowbox64.dll      /opt/wine-12.0/lib/wine/aarch64-windows/
#   # Then launch with: PATH="/opt/wine-12.0/bin:$PATH" WINE="/opt/wine-12.0/bin/wine" ...

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$SCRIPT_DIR/../.." && pwd)"
WINE_REF="${WINE_REF:-wine-12.0-rc2}"
PREFIX="${WINE_PREFIX_DIR:-/opt/wine-12.0}"
JOBS="${JOBS:-5}"
TUNE_CPU="${WINE_TUNE_CPU:-cortex-a73}"
WORK_DIR="${WORK_DIR:-/var/tmp/oss-wave3/work-wine12}"
OUT_DIR="${OUT_DIR:-/var/tmp/oss-wave3/userspace}"
LLVM_MINGW_DIR="${LLVM_MINGW_DIR:-}"
BUILDER_IMAGE="${BUILDER_IMAGE:-wine12-duo-builder:trixie}"
PATCH_DIR="${PATCH_DIR:-$REPO/patches/wine}"

while [ $# -gt 0 ]; do
    case "$1" in
        --ref)           WINE_REF="$2"; shift 2 ;;
        --prefix)        PREFIX="$2"; shift 2 ;;
        --jobs|-j)       JOBS="$2"; shift 2 ;;
        --cpu)           TUNE_CPU="$2"; shift 2 ;;
        --work-dir)      WORK_DIR="$2"; shift 2 ;;
        --out-dir)       OUT_DIR="$2"; shift 2 ;;
        --llvm-mingw)    LLVM_MINGW_DIR="$2"; shift 2 ;;
        --builder-image) BUILDER_IMAGE="$2"; shift 2 ;;
        --patch-dir)     PATCH_DIR="$2"; shift 2 ;;
        --patch)         PATCH_DIR="$(dirname "$2")"; shift 2 ;;
        -h|--help)       sed -n '2,31p' "$0"; exit 0 ;;
        *)               echo "ERROR: unknown argument: $1" >&2; exit 2 ;;
    esac
done

resolve_llvm_mingw() {
    if [ -n "$LLVM_MINGW_DIR" ] && [ -x "$LLVM_MINGW_DIR/bin/arm64ec-w64-mingw32-clang" ]; then
        return 0
    fi
    for cand in \
        "/root/fex2611_build/llvm-mingw" \
        "/root/fex2612_build/llvm-mingw" \
        "/opt/llvm-mingw" \
        "$HOME/llvm-mingw"; do
        if [ -x "$cand/bin/arm64ec-w64-mingw32-clang" ]; then
            LLVM_MINGW_DIR="$cand"
            return 0
        fi
    done
    echo "ERROR: llvm-mingw (with arm64ec-w64-mingw32-clang) not found; pass --llvm-mingw PATH" >&2
    exit 1
}

ensure_builder_image() {
    if docker image inspect "$BUILDER_IMAGE" >/dev/null 2>&1; then
        return 0
    fi
    echo "=== Building Debian Trixie (GLIBC 2.41) ARM64 Wine builder image: $BUILDER_IMAGE ==="
    local ctx="$WORK_DIR/docker-ctx"
    mkdir -p "$ctx"
    if [ -f /usr/include/linux/ntsync.h ] && grep -q 'NTSYNC_IOC_WAIT_ANY' /usr/include/linux/ntsync.h; then
        cp -f /usr/include/linux/ntsync.h "$ctx/ntsync.h"
    else
        echo "ERROR: full Linux 6.14+ /usr/include/linux/ntsync.h required for ntsync UAPI" >&2
        exit 1
    fi
    cat > "$ctx/Dockerfile" <<'DOCKER'
FROM wine-ntsync-builder:trixie
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    libgnutls28-dev:arm64 \
    libxcomposite-dev:arm64 \
    libusb-1.0-0-dev:arm64 \
    libkrb5-dev:arm64 \
    libgstreamer1.0-dev:arm64 \
    libgstreamer-plugins-base1.0-dev:arm64 \
    libfreetype-dev \
    && rm -rf /var/lib/apt/lists/*
COPY ntsync.h /usr/include/linux/ntsync.h
COPY ntsync.h /usr/aarch64-linux-gnu/include/linux/ntsync.h
DOCKER
    docker build -t "$BUILDER_IMAGE" "$ctx"
}

resolve_llvm_mingw
ensure_builder_image
mkdir -p "$WORK_DIR" "$OUT_DIR"

WINE_SRC="$WORK_DIR/wine-12.0"
if [ ! -d "$WINE_SRC/.git" ]; then
    echo "=== Cloning wine-mirror/wine (${WINE_REF}) ==="
    git clone --depth 1 --branch "$WINE_REF" https://github.com/wine-mirror/wine.git "$WINE_SRC"
fi

for p in "$PATCH_DIR"/0[1-5]-*-wine12.patch; do
    [ -f "$p" ] || continue
    if (cd "$WINE_SRC" && git apply --reverse --check "$p" >/dev/null 2>&1); then
        echo "=== Already applied: $(basename "$p") ==="
    else
        echo "=== Applying DuoLinux patch: $(basename "$p") ==="
        (cd "$WINE_SRC" && git apply "$p")
    fi
done

mkdir -p "$WORK_DIR/build-wine-tools" "$WORK_DIR/build-wine-arm64ec"
STAGE_DIR="$WORK_DIR/stage-wine-12.0"
rm -rf "$STAGE_DIR"

echo "=== Stage 1: Building native x86_64 Wine host tools (-j${JOBS}) ==="
docker run --rm \
    -v "$WORK_DIR:/work" \
    -w /work/build-wine-tools \
    "$BUILDER_IMAGE" \
    bash -c "
        set -euo pipefail
        if [ ! -f Makefile ]; then
            /work/wine-12.0/configure --enable-win64 --without-x --without-wayland \
                --without-fontconfig --without-mingw --disable-tests
        fi
        make -j${JOBS} __tooldeps__ nls/all
    "

echo "=== Stage 2: Cross-building Wine ${WINE_REF} (aarch64-linux-gnu + arm64ec,aarch64,i386 PE, -j${JOBS}) ==="
docker run --rm \
    -v "$WORK_DIR:/work" \
    -v "$LLVM_MINGW_DIR:/opt/llvm-mingw:ro" \
    -w /work/build-wine-arm64ec \
    "$BUILDER_IMAGE" \
    bash -c "
        set -euo pipefail
        export PATH=\"/opt/llvm-mingw/bin:\$PATH\"
        /work/wine-12.0/configure \
            --prefix='${PREFIX}' \
            --host=aarch64-linux-gnu \
            --with-wine-tools=/work/build-wine-tools \
            --enable-archs=arm64ec,aarch64,i386 \
            --with-mingw=clang \
            --disable-tests \
            --without-capi \
            --without-cups \
            --without-gphoto \
            --without-netapi \
            --without-opencl \
            --without-oss \
            --without-pcap \
            --without-pcsclite \
            --without-sane \
            --without-v4l2 \
            --with-wayland \
            --with-x \
            --with-vulkan \
            --with-opengl \
            --with-pulse \
            --with-alsa \
            --with-gnutls \
            --with-freetype \
            --with-fontconfig \
            --with-udev \
            --with-dbus \
            --with-usb \
            --with-krb5 \
            --with-gstreamer \
            --with-sdl \
            CC=aarch64-linux-gnu-gcc \
            PKG_CONFIG=/usr/bin/aarch64-linux-gnu-pkg-config \
            CFLAGS='-O3 -mcpu=${TUNE_CPU} -g0' \
            arm64ec_CFLAGS='-O3 -mcpu=${TUNE_CPU} -g0' \
            aarch64_CFLAGS='-O3 -mcpu=${TUNE_CPU} -g0' \
            i386_CFLAGS='-O2 -msse2 -g0'
        grep -q '#define HAVE_LINUX_NTSYNC_H 1' include/config.h || { echo 'FAIL: HAVE_LINUX_NTSYNC_H missing!' >&2; exit 1; }
        make -j${JOBS}
        make install DESTDIR=/work/stage-wine-12.0
        find '/work/stage-wine-12.0${PREFIX}/bin' '/work/stage-wine-12.0${PREFIX}/lib/wine/aarch64-unix' -type f ! -name '*.a' | while read -r f; do
            if file \"\$f\" | grep -q 'ELF.*aarch64'; then
                aarch64-linux-gnu-strip --strip-unneeded \"\$f\" 2>/dev/null || true
            fi
        done
    "

PREFIX_PARENT="$(dirname "$PREFIX")"
PREFIX_BASE="$(basename "$PREFIX")"
TARBALL="$OUT_DIR/wine-12.0-arm64ec.tar.gz"
tar -C "${STAGE_DIR}${PREFIX_PARENT}" -czf "${TARBALL}.part" "$PREFIX_BASE"
mv -f "${TARBALL}.part" "$TARBALL"

echo "=== Validating ELF GLIBC <= 2.41, ntsync, drivers, and ARM64X/CHPE + i386 PE DLLs ==="
ROOT="${STAGE_DIR}${PREFIX}"
for f in \
    "$ROOT/bin/wine" \
    "$ROOT/bin/wineserver" \
    "$ROOT/lib/wine/aarch64-unix/ntdll.so" \
    "$ROOT/lib/wine/aarch64-unix/winewayland.so" \
    "$ROOT/lib/wine/aarch64-unix/winex11.so" \
    "$ROOT/lib/wine/aarch64-unix/winevulkan.so" \
    "$ROOT/lib/wine/aarch64-unix/winepulse.so" \
    "$ROOT/lib/wine/aarch64-unix/winealsa.so"; do
    [ -f "$f" ] || { echo "FAIL: missing $f" >&2; exit 1; }
    bad_glibc="$(readelf -V "$f" 2>/dev/null | grep -oE 'GLIBC_[0-9]+\.[0-9]+' | sort -Vu | awk -F_ '$2+0 > 2.41' || true)"
    if [ -n "$bad_glibc" ]; then
        echo "FAIL: $f requires GLIBC > 2.41: $bad_glibc" >&2
        exit 1
    fi
done
strings "$ROOT/bin/wineserver" "$ROOT/lib/wine/aarch64-unix/ntdll.so" | grep -q '/dev/ntsync' || { echo "FAIL: wine lacks /dev/ntsync" >&2; exit 1; }
for dll in ntdll.dll kernel32.dll kernelbase.dll winewayland.drv winex11.drv; do
    "$LLVM_MINGW_DIR/bin/llvm-readobj" --coff-load-config "$ROOT/lib/wine/aarch64-windows/$dll" | grep -qE 'CHPEMetadataPointer:\s*0x[1-9a-fA-F]' || {
        echo "FAIL: $dll lacks ARM64EC/ARM64X CHPE metadata" >&2
        exit 1
    }
done
file "$ROOT/lib/wine/i386-windows/ntdll.dll" | grep -q 'PE32 executable.*Intel' || { echo "FAIL: i386 ntdll.dll invalid" >&2; exit 1; }
sha256sum "$TARBALL"
echo "PASS: Wine ${WINE_REF} ARM64EC/ARM64X/WOW64 tarball validated: $TARBALL"
