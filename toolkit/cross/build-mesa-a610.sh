#!/bin/bash
# Cross-build upstream Mesa (default: 26.3.2) with the Adreno 610 stock
# Android 14 context-init register & 8bpp UBWC fix
# (patches/mesa/0001-freedreno-a610-registers-<ver>.patch)
# into an isolated /opt/mesa-a610 prefix for ARM64 Debian 13 (trixie) and
# package ~/duo-build/mesa-a610-<ver>.tar.gz (+ mesa-a610.tar.gz symlink).
#
# Usage:
#   bash toolkit/cross/build-mesa-a610.sh [--version 26.3.2] [--opt O3|O2] [--compiler clang|gcc] \
#     [--pgo-gen /tmp/mesa-pgo | --pgo-use /path/to/mesa.profdata] [--tag suffix]
#
# Prerequisites on WSL2 Ubuntu host:
#   apt-get install meson ninja-build g++-aarch64-linux-gnu clang lld llvm python3-mako \
#     python3-yaml glslang-tools wayland-protocols libwayland-bin \
#     python3-packaging python3-pycparser python3-ply curl xz-utils binutils
#   bash toolkit/cross/setup-sysroot.sh \
#     libglvnd-dev libglvnd0 \
#     libdrm-dev libdrm2 libdrm-freedreno1 libelf-dev libelf1t64 \
#     zlib1g-dev zlib1g libzstd-dev libzstd1 libexpat1-dev libexpat1 \
#     libsensors-dev libsensors5 libdisplay-info-dev libdisplay-info2 \
#     libwayland-egl-backend-dev libwayland-egl1 \
#     libx11-dev libx11-6 libx11-xcb-dev libx11-xcb1 \
#     libxext-dev libxext6 libxdamage-dev libxdamage1 \
#     libxfixes-dev libxfixes3 libxrandr-dev libxrandr2 \
#     libxrender-dev libxrender1 libxcb-glx0-dev libxcb-glx0 \
#     libxcb-dri3-dev libxcb-dri3-0 libxcb-present-dev libxcb-present0 \
#     libxcb-shm0-dev libxcb-shm0 libxcb-xfixes0-dev libxcb-xfixes0 \
#     libxshmfence-dev libxshmfence1 libxxf86vm-dev libxxf86vm1 \
#     x11proto-dev libxml2-dev libxml2 libarchive-dev libarchive13t64 \
#     libvulkan-dev libvulkan1
#
# Output:
#   ~/duo-build/mesa-a610-<ver>.tar.gz (extract to /opt/ on Duo)
#   ~/duo-build/mesa-a610.tar.gz -> mesa-a610-<ver>.tar.gz
set -euo pipefail

VER="${MESA_VERSION:-26.3.2}"
OPT_LEVEL="${MESA_OPT_LEVEL:-O3}"
COMPILER="${MESA_COMPILER:-clang}"
PGO_GEN="${MESA_PGO_GEN:-}"
PGO_USE="${MESA_PGO_USE:-}"
TAG="${MESA_TAG:-}"
while [ $# -gt 0 ]; do
    case "$1" in
        --version)
            VER="$2"
            shift 2
            ;;
        --opt)
            OPT_LEVEL="$2"
            shift 2
            ;;
        --compiler)
            COMPILER="$2"
            shift 2
            ;;
        --pgo-gen)
            PGO_GEN="$2"
            shift 2
            ;;
        --pgo-use)
            PGO_USE="$2"
            shift 2
            ;;
        --tag)
            TAG="$2"
            shift 2
            ;;
        -h|--help)
            sed -n '2,32p' "$0"
            exit 0
            ;;
        *)
            echo "unknown argument: $1" >&2
            exit 2
            ;;
    esac
done

case "$OPT_LEVEL" in
    O2|O3) ;;
    *)
        echo "invalid --opt value '$OPT_LEVEL' (expected O2 or O3)" >&2
        exit 2
        ;;
esac
case "$COMPILER" in
    clang|gcc) ;;
    *)
        echo "invalid --compiler value '$COMPILER' (expected clang or gcc)" >&2
        exit 2
        ;;
esac
if [ -n "$PGO_GEN" ] && [ -n "$PGO_USE" ]; then
    echo "cannot combine --pgo-gen and --pgo-use" >&2
    exit 2
fi
if { [ -n "$PGO_GEN" ] || [ -n "$PGO_USE" ]; } && [ "$COMPILER" != "clang" ]; then
    echo "--pgo-gen/--pgo-use require --compiler clang" >&2
    exit 2
fi
if [ -n "$PGO_USE" ] && [ ! -f "$PGO_USE" ]; then
    echo "missing PGO profile data: $PGO_USE" >&2
    exit 1
fi

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SYSROOT="${SYSROOT:-/srv/duo-arm64-sysroot}"
WORK="${WORK:-$HOME/duo-build}"
SRC="$WORK/mesa-$VER"
SUFFIX="${TAG:+-$TAG}"
BUILD="$WORK/mesa-$VER${SUFFIX}-build"
DEST="$WORK/mesa-$VER${SUFFIX}-dest"
TARBALL_SRC="$WORK/mesa-$VER.tar.xz"
PATCH="$REPO/patches/mesa/0001-freedreno-a610-registers-$VER.patch"

if [ ! -f "$SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig/libdrm_freedreno.pc" ]; then
    echo "missing Mesa arm64 sysroot deps; run toolkit/cross/setup-sysroot.sh with Mesa deps first" >&2
    exit 1
fi

if [ ! -f "$PATCH" ]; then
    echo "missing Adreno 610 patch for Mesa $VER: $PATCH" >&2
    exit 1
fi

mkdir -p "$WORK"
if [ ! -d "$SRC" ]; then
    if [ ! -f "$TARBALL_SRC" ]; then
        echo "Downloading upstream Mesa $VER from archive.mesa3d.org..."
        curl -fSL -o "$TARBALL_SRC.part" "https://archive.mesa3d.org/mesa-$VER.tar.xz"
        mv "$TARBALL_SRC.part" "$TARBALL_SRC"
    fi
    echo "Verifying $TARBALL_SRC integrity..."
    xz -t "$TARBALL_SRC"
    if [ "$VER" = "26.3.1" ]; then
        echo "4e4e438eac7b840a9383988cbb7c08dad8041da544b9319fc26d319fa7348961  $TARBALL_SRC" | sha256sum -c -
    elif [ "$VER" = "26.3.2" ]; then
        echo "a517285df253e605b5f5cb3ed600c2b2d44540e32ce46aa118d244bec89b103d  $TARBALL_SRC" | sha256sum -c -
    elif [ "$VER" = "26.3.3" ]; then
        echo "36d5dd6f96244ceb3ab27e93cd20da63c8c57800151d032955d4d7adc81df025  $TARBALL_SRC" | sha256sum -c -
    fi
    tar -C "$WORK" -xf "$TARBALL_SRC"
fi

cd "$SRC"
if ! grep -q 'a610_raw_magic_regs' src/freedreno/common/freedreno_devices.py; then
    echo "Applying $PATCH..."
    patch -p1 < "$PATCH"
fi
MV_PATCH="$REPO/patches/mesa/0002-turnip-a610-multiviewport-$VER.patch"
if [ -f "$MV_PATCH" ] && grep -q 'features->multiViewport = pdevice->info->props.has_hw_multiview;' src/freedreno/vulkan/tu_device.cc; then
    echo "Applying $MV_PATCH..."
    patch -p1 < "$MV_PATCH"
fi
CS_QUIRK_PATCH="$REPO/patches/mesa/0003-freedreno-a610-cs-wave-cntl-quirk-$VER.patch"
if [ -f "$CS_QUIRK_PATCH" ] && ! grep -q 'cs_threadsize_via_ps_wave_cntl' src/freedreno/common/freedreno_dev_info.h; then
    echo "Applying $CS_QUIRK_PATCH..."
    patch -p1 < "$CS_QUIRK_PATCH"
fi
WSI_PREROTATE_PATCH="$REPO/patches/mesa/0004-wsi-wayland-a6xx-2d-prerotate-direct-scanout-$VER.patch"
if [ -f "$WSI_PREROTATE_PATCH" ] && ! grep -q 'DUO_WSI_PREROTATE' src/vulkan/wsi/wsi_common_wayland.c; then
    echo "Applying $WSI_PREROTATE_PATCH..."
    patch -p1 < "$WSI_PREROTATE_PATCH"
fi
IR3_TILE_PATCH="$REPO/patches/mesa/0005-freedreno-a610-ir3-thread128-and-tile-hoist-$VER.patch"
if [ -f "$IR3_TILE_PATCH" ] && ! grep -q 'tracks_tile_ts' src/freedreno/vulkan/tu_autotune.h; then
    echo "Applying $IR3_TILE_PATCH..."
    patch -p1 < "$IR3_TILE_PATCH"
fi
LRZ_PATCH="$REPO/patches/mesa/0006-freedreno-a610-lrz-fast-clear-feedback-dir-tracking-$VER.patch"
if [ -f "$LRZ_PATCH" ] && ! grep -A 20 'GPUId(610)' src/freedreno/common/freedreno_devices.py | grep -q 'enable_lrz_fast_clear = True'; then
    echo "Applying $LRZ_PATCH..."
    patch -p1 < "$LRZ_PATCH"
fi
FP16_FS_PATCH="$REPO/patches/mesa/0007-spirv-turnip-a610-duo-fp16-fs-guarded-$VER.patch"
if [ -f "$FP16_FS_PATCH" ] && ! grep -qE 'duo_tu_fp16_fs_enabled|vtn_duo_fp16_fs_mode' src/compiler/spirv/vtn_alu.c; then
    echo "Applying $FP16_FS_PATCH..."
    patch -p1 < "$FP16_FS_PATCH"
fi
UNMAP_CACHED_PATCH="$REPO/patches/mesa/0008-turnip-a610-unmap-cached-bo-after-initial-sync-$VER.patch"
if [ -f "$UNMAP_CACHED_PATCH" ] && ! grep -A 2 'TU_MEM_SYNC_CACHE_TO_GPU' src/freedreno/vulkan/tu_knl_drm_msm.cc | grep -q 'tu_bo_unmap'; then
    echo "Applying $UNMAP_CACHED_PATCH..."
    patch -p1 < "$UNMAP_CACHED_PATCH"
fi
UPSTREAM_ROLLUP_PATCH="$REPO/patches/mesa/0009-turnip-a610-upstream-hang-fixes-and-ir3-opts-$VER.patch"
if [ -f "$UPSTREAM_ROLLUP_PATCH" ] && ! grep -q 'DUO_TU_MAX_SAMPLER_PRELOAD' src/freedreno/vulkan/tu_pipeline.cc; then
    echo "Applying $UPSTREAM_ROLLUP_PATCH..."
    patch -p1 < "$UPSTREAM_ROLLUP_PATCH"
fi
WAVE4_PATCH="$REPO/patches/mesa/0010-turnip-a610-wave4-silicon-frontier-$VER.patch"
if [ -f "$WAVE4_PATCH" ] && ! grep -q 'DUO_TU_FP16_MIN_WAVES' src/freedreno/ir3/ir3.c; then
    echo "Applying $WAVE4_PATCH..."
    patch -p1 < "$WAVE4_PATCH"
fi
WAVE5_PATCH="$REPO/patches/mesa/0011-turnip-a610-wave5-sam-f16-and-ir3.patch"
if [ -f "$WAVE5_PATCH" ] && ! grep -q 'DUO_TU_IR3_SCHED_PRESSURE' src/freedreno/ir3/ir3_sched.c; then
    echo "Applying $WAVE5_PATCH..."
    patch -p1 < "$WAVE5_PATCH"
fi
WAVE8_PATCH="$REPO/patches/mesa/0012-turnip-a610-wave8-hw-unlock-and-autotune.patch"
if [ -f "$WAVE8_PATCH" ] && ! grep -q 'DUO_TU_AUTOTUNE_FAST_LOCK' src/freedreno/vulkan/tu_autotune.cc; then
    echo "Applying $WAVE8_PATCH..."
    patch -p1 < "$WAVE8_PATCH"
fi
WSI_5BUF_PATCH="$REPO/patches/mesa/0013-wsi-wayland-direct-scanout-5buf-and-present-mode-override-$VER.patch"
if [ -f "$WSI_5BUF_PATCH" ] && ! grep -q 'max_alloc_images' src/vulkan/wsi/wsi_common_wayland.c; then
    echo "Applying $WSI_5BUF_PATCH..."
    patch -p1 < "$WSI_5BUF_PATCH"
fi
EGL_PREROTATE_PATCH="$REPO/patches/mesa/0014-egl-wayland-a6xx-2d-prerotate-direct-scanout-$VER.patch"
if [ -f "$EGL_PREROTATE_PATCH" ] && ! grep -q '__BLIT_FLAG_DUO_ROTATE_90' include/GL/internal/dri_interface.h; then
    echo "Applying $EGL_PREROTATE_PATCH..."
    patch -p1 < "$EGL_PREROTATE_PATCH"
fi
NIR_FP16_FS_PATCH="$REPO/patches/mesa/0015-turnip-a610-nir-guarded-fp16-fs-$VER.patch"
if [ -f "$NIR_FP16_FS_PATCH" ] && ! grep -q 'ir3_nir_duo_opt_fp16_fs' src/freedreno/ir3/ir3_nir.c; then
    echo "Applying $NIR_FP16_FS_PATCH..."
    patch -p1 < "$NIR_FP16_FS_PATCH"
fi

# Mesa 26.3+ requires newer build-time wayland-protocols XML definitions than
# Debian 13 trixie (1.44). wayland-protocols is pure build-time XML compiled by
# wayland-scanner (zero runtime library dependency). Stage ONLY its SHA256-verified
# XML tree + a build-time pkg-config file so --wrap-mode=nodownload stays strict,
# no unused wayland-protocols files get installed into /opt/mesa-a610, and host
# wayland-scanner 1.24 doesn't choke on wayland-protocols' own strict enum-header.
WP_PC_DIR=""
WP_WRAP="$SRC/subprojects/wayland-protocols.wrap"
if [ -f "$WP_WRAP" ]; then
    WP_DIR_NAME="$(awk -F' = ' '$1=="directory"{print $2}' "$WP_WRAP")"
    WP_URL="$(awk -F' = ' '$1=="source_url"{print $2}' "$WP_WRAP")"
    WP_FILE="$(awk -F' = ' '$1=="source_filename"{print $2}' "$WP_WRAP")"
    WP_HASH="$(awk -F' = ' '$1=="source_hash"{print $2}' "$WP_WRAP")"
    WP_VER="${WP_DIR_NAME#wayland-protocols-}"
    WP_TAR="$WORK/$WP_FILE"
    WP_SRC="$WORK/$WP_DIR_NAME"
    WP_PC_DIR="$WORK/wayland-protocols-pc"
    if [ ! -f "$WP_TAR" ]; then
        echo "Downloading build-time XML wrap $WP_FILE..."
        curl -fSL -o "$WP_TAR.part" "$WP_URL"
        mv "$WP_TAR.part" "$WP_TAR"
    fi
    echo "$WP_HASH  $WP_TAR" | sha256sum -c -
    if [ ! -d "$WP_SRC" ]; then
        tar -C "$WORK" -xf "$WP_TAR"
    fi
    mkdir -p "$WP_PC_DIR"
    cat > "$WP_PC_DIR/wayland-protocols.pc" <<EOF
prefix=$WP_SRC
datarootdir=\${prefix}
pkgdatadir=\${datarootdir}

Name: Wayland Protocols
Description: Wayland protocol files (build-time XML only)
Version: $WP_VER
EOF
    # Remove any unpacked subproject dir so Meson resolves wayland-protocols cleanly via pkg-config
    rm -rf "$SRC/subprojects/$WP_DIR_NAME" "$SRC/subprojects/packagecache"
fi

PKG_LIBDIR="$SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig:$SYSROOT/usr/share/pkgconfig"
if [ -n "$WP_PC_DIR" ]; then
    PKG_LIBDIR="$WP_PC_DIR:$PKG_LIBDIR"
fi

cat > /tmp/aarch64-pkg-config <<EOF
#!/bin/sh
export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
export PKG_CONFIG_LIBDIR="$PKG_LIBDIR"
export PKG_CONFIG_PATH=""
# wayland-protocols is pure build-time XML located outside SYSROOT
for arg in "\$@"; do
    if [ "\$arg" = "wayland-protocols" ]; then
        unset PKG_CONFIG_SYSROOT_DIR
        break
    fi
done
exec /usr/bin/pkg-config "\$@"
EOF
chmod +x /tmp/aarch64-pkg-config

# Put Debian trixie sysroot C headers ahead of Ubuntu's cross-libc headers so
# glibc <= 2.41 types/symbols match Duo, while linking strictly against Debian 13's
# libstdc++.so.6.0.33 in $SYSROOT.
# SM6125 (Snapdragon 665) is 4x Cortex-A73 + 4x Cortex-A53 (ARMv8.0-A + CRC + Crypto).
# Default (--compiler clang): Clang + LLD ThinLTO + -mcpu=cortex-a73 + safe ICF +
# glibc-compatible DT_RELR (-Wl,-z,pack-relative-relocs, cutting .rela.dyn by -94.5%).
EXTRA_MESON_ARGS=()
if [ "$COMPILER" = "clang" ]; then
    GCC_CROSS_VER="$(ls -1 /usr/lib/gcc-cross/aarch64-linux-gnu 2>/dev/null | sort -V | tail -n 1)"
    if [ -z "$GCC_CROSS_VER" ]; then
        echo "missing /usr/lib/gcc-cross/aarch64-linux-gnu/<ver>; install g++-aarch64-linux-gnu" >&2
        exit 1
    fi
    PGO_COMPILE_ARGS=""
    PGO_LINK_ARGS=""
    if [ -n "$PGO_GEN" ]; then
        CLANG_RES_DIR="$(clang -print-resource-dir)"
        if [ ! -f "$CLANG_RES_DIR/lib/linux/libclang_rt.profile-aarch64.a" ]; then
            echo "missing $CLANG_RES_DIR/lib/linux/libclang_rt.profile-aarch64.a (extract from libclang-rt-<ver>-dev:arm64)" >&2
            exit 1
        fi
        PGO_COMPILE_ARGS=", '-fprofile-generate=$PGO_GEN', '-fprofile-update=atomic'"
        PGO_LINK_ARGS=", '-fprofile-generate=$PGO_GEN'"
    elif [ -n "$PGO_USE" ]; then
        PGO_COMPILE_ARGS=", '-fprofile-use=$PGO_USE', '-Wno-profile-instr-unprofiled', '-Wno-profile-instr-out-of-date'"
        PGO_LINK_ARGS=", '-fprofile-use=$PGO_USE'"
    fi
    cat > /tmp/meson-aarch64-duo.txt <<EOF
[binaries]
c = 'clang'
cpp = 'clang++'
ar = 'llvm-ar'
nm = 'llvm-nm'
strip = 'llvm-strip'
pkg-config = '/tmp/aarch64-pkg-config'
wayland-scanner = '/usr/bin/wayland-scanner'

[built-in options]
c_args = ['--target=aarch64-linux-gnu', '--sysroot=$SYSROOT', '-B/usr/lib/gcc-cross/aarch64-linux-gnu/$GCC_CROSS_VER', '-isystem', '$SYSROOT/usr/include/aarch64-linux-gnu', '-isystem', '$SYSROOT/usr/include', '-$OPT_LEVEL', '-mcpu=cortex-a73', '-ffunction-sections', '-fdata-sections', '-fno-semantic-interposition', '-Wno-unused-command-line-argument'$PGO_COMPILE_ARGS]
c_link_args = ['--target=aarch64-linux-gnu', '--sysroot=$SYSROOT', '-fuse-ld=lld', '-B/usr/lib/gcc-cross/aarch64-linux-gnu/$GCC_CROSS_VER', '-L/usr/lib/gcc-cross/aarch64-linux-gnu/$GCC_CROSS_VER', '-L$SYSROOT/lib/aarch64-linux-gnu', '-L$SYSROOT/usr/lib/aarch64-linux-gnu', '-Wl,--gc-sections', '-Wl,--icf=safe', '-Wl,-z,pack-relative-relocs', '-Wl,-mllvm,-enable-ext-tsp-block-placement=1', '-Wno-unused-command-line-argument'$PGO_LINK_ARGS]
cpp_args = ['--target=aarch64-linux-gnu', '--sysroot=$SYSROOT', '-B/usr/lib/gcc-cross/aarch64-linux-gnu/$GCC_CROSS_VER', '-isystem', '/usr/aarch64-linux-gnu/include/c++/$GCC_CROSS_VER', '-isystem', '/usr/aarch64-linux-gnu/include/c++/$GCC_CROSS_VER/aarch64-linux-gnu', '-isystem', '$SYSROOT/usr/include/aarch64-linux-gnu', '-isystem', '$SYSROOT/usr/include', '-$OPT_LEVEL', '-mcpu=cortex-a73', '-ffunction-sections', '-fdata-sections', '-fno-semantic-interposition', '-Wno-unused-command-line-argument'$PGO_COMPILE_ARGS]
cpp_link_args = ['--target=aarch64-linux-gnu', '--sysroot=$SYSROOT', '-fuse-ld=lld', '-B/usr/lib/gcc-cross/aarch64-linux-gnu/$GCC_CROSS_VER', '-L/usr/lib/gcc-cross/aarch64-linux-gnu/$GCC_CROSS_VER', '-L$SYSROOT/lib/aarch64-linux-gnu', '-L$SYSROOT/usr/lib/aarch64-linux-gnu', '-Wl,--gc-sections', '-Wl,--icf=safe', '-Wl,-z,pack-relative-relocs', '-Wl,-mllvm,-enable-ext-tsp-block-placement=1', '-Wno-unused-command-line-argument'$PGO_LINK_ARGS]

[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'cortex-a73'
endian = 'little'

[properties]
sys_root = '$SYSROOT'
pkg_config_libdir = '$PKG_LIBDIR'
EOF
    EXTRA_MESON_ARGS+=(-Db_lto=true -Db_lto_mode=thin -Dallow-broken-lto=true)
else
    cat > /tmp/meson-aarch64-duo.txt <<EOF
[binaries]
c = 'aarch64-linux-gnu-gcc'
cpp = 'aarch64-linux-gnu-g++'
ar = 'aarch64-linux-gnu-ar'
strip = 'aarch64-linux-gnu-strip'
pkg-config = '/tmp/aarch64-pkg-config'
wayland-scanner = '/usr/bin/wayland-scanner'

[built-in options]
c_args = ['--sysroot=$SYSROOT', '-isystem', '$SYSROOT/usr/include/aarch64-linux-gnu', '-isystem', '$SYSROOT/usr/include', '-$OPT_LEVEL', '-march=armv8-a+crc+crypto', '-mtune=cortex-a73.cortex-a53']
c_link_args = ['--sysroot=$SYSROOT', '-L$SYSROOT/lib/aarch64-linux-gnu', '-L$SYSROOT/usr/lib/aarch64-linux-gnu']
cpp_args = ['--sysroot=$SYSROOT', '-$OPT_LEVEL', '-march=armv8-a+crc+crypto', '-mtune=cortex-a73.cortex-a53']
cpp_link_args = ['--sysroot=$SYSROOT', '-L$SYSROOT/lib/aarch64-linux-gnu', '-L$SYSROOT/usr/lib/aarch64-linux-gnu']

[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'cortex-a53'
endian = 'little'

[properties]
sys_root = '$SYSROOT'
pkg_config_libdir = '$PKG_LIBDIR'
EOF
fi

if grep -q "'gallium-rusticl'" "$SRC/meson.options" 2>/dev/null || grep -q "'gallium-rusticl'" "$SRC/meson_options.txt" 2>/dev/null; then
    EXTRA_MESON_ARGS+=(-Dgallium-rusticl=false)
fi

rm -rf "$BUILD" "$DEST"
meson setup "$BUILD" "$SRC" \
    --cross-file /tmp/meson-aarch64-duo.txt \
    --wrap-mode=nodownload \
    --prefix=/opt/mesa-a610 \
    --libdir=lib/aarch64-linux-gnu \
    --buildtype=release \
    -Dc_std=gnu17 \
    -Dplatforms=x11,wayland \
    -Dglx=dri \
    -Dglvnd=enabled \
    -Dgallium-drivers=freedreno \
    -Dvulkan-drivers=freedreno \
    -Dgles1=disabled \
    -Dgles2=enabled \
    -Dopengl=true \
    -Degl=enabled \
    -Dgbm=enabled \
    -Dllvm=disabled \
    -Dxmlconfig=enabled \
    -Dzstd=enabled \
    -Dvalgrind=disabled \
    -Dlibunwind=disabled \
    -Dlmsensors=disabled \
    -Dmicrosoft-clc=disabled \
    -Dtools=[] \
    -Dbuild-tests=false \
    "${EXTRA_MESON_ARGS[@]}"

ninja -C "$BUILD" -j"$(nproc)"
DESTDIR="$DEST" ninja -C "$BUILD" install

LIBDIR="$DEST/opt/mesa-a610/lib/aarch64-linux-gnu"
for req in libEGL_mesa.so.0 libGLX_mesa.so.0 "libgallium-$VER.so" libgbm.so.1 libvulkan_freedreno.so gbm/dri_gbm.so; do
    if [ ! -e "$LIBDIR/$req" ]; then
        echo "missing expected Mesa library: $LIBDIR/$req" >&2
        exit 1
    fi
done
if find "$LIBDIR" -maxdepth 2 \( -name 'libxml2*' -o -name 'libarchive*' \) | grep -q .; then
    echo "unexpected bundled subproject library in $LIBDIR" >&2
    find "$LIBDIR" -maxdepth 2 \( -name 'libxml2*' -o -name 'libarchive*' \) >&2
    exit 1
fi

echo "=== Verifying ARM64 ELF & Debian 13 (trixie) ABI compatibility ==="
MAX_GLIBC="2.41"
MAX_GLIBCXX="3.4.33"
MAX_CXXABI="1.3.15"

ver_gt() {
    # Returns 0 (true) if $1 > $2 using sort -V
    [ "$1" != "$2" ] && [ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | tail -n 1)" = "$1" ]
}

while IFS= read -r -d '' so; do
    file_out="$(file -L "$so")"
    if ! printf '%s\n' "$file_out" | grep -q 'ELF 64-bit LSB shared object, ARM aarch64'; then
        echo "FAIL: non-aarch64 ELF: $file_out" >&2
        exit 1
    fi

    # Verify every NEEDED library exists in either $LIBDIR or $SYSROOT
    while IFS= read -r needed; do
        [ -z "$needed" ] && continue
        if [ ! -e "$LIBDIR/$needed" ] && \
           [ ! -e "$SYSROOT/lib/aarch64-linux-gnu/$needed" ] && \
           [ ! -e "$SYSROOT/usr/lib/aarch64-linux-gnu/$needed" ]; then
            echo "FAIL: $so requires $needed which is missing from sysroot and /opt/mesa-a610" >&2
            exit 1
        fi
    done < <(readelf -d "$so" | awk -F'[][]' '/\(NEEDED\)/{print $2}')

    # Verify GLIBC <= 2.41, GLIBCXX <= 3.4.33, CXXABI <= 1.3.15
    for v in $(readelf -V "$so" | grep -oE 'GLIBC_[0-9]+\.[0-9]+(\.[0-9]+)?' | sort -Vu); do
        num="${v#GLIBC_}"
        if ver_gt "$num" "$MAX_GLIBC"; then
            echo "FAIL: $so requires $v (> GLIBC_$MAX_GLIBC)" >&2
            exit 1
        fi
    done
    for v in $(readelf -V "$so" | grep -oE 'GLIBCXX_[0-9]+\.[0-9]+(\.[0-9]+)?' | sort -Vu); do
        num="${v#GLIBCXX_}"
        if ver_gt "$num" "$MAX_GLIBCXX"; then
            echo "FAIL: $so requires $v (> GLIBCXX_$MAX_GLIBCXX)" >&2
            exit 1
        fi
    done
    for v in $(readelf -V "$so" | grep -oE 'CXXABI_[0-9]+\.[0-9]+(\.[0-9]+)?' | sort -Vu); do
        num="${v#CXXABI_}"
        if ver_gt "$num" "$MAX_CXXABI"; then
            echo "FAIL: $so requires $v (> CXXABI_$MAX_CXXABI)" >&2
            exit 1
        fi
    done
done < <(find "$LIBDIR" -type f -name '*.so*' -print0)

ICD_JSON="$(find "$DEST/opt/mesa-a610/share/vulkan/icd.d" -maxdepth 1 -name 'freedreno_icd.*.json' | head -n 1 || true)"
if [ -n "$ICD_JSON" ] && [ -f "$ICD_JSON" ]; then
    echo "Generated Vulkan ICD JSON ($ICD_JSON):"
    cat "$ICD_JSON"
fi

OUT_TAR="$WORK/mesa-a610-$VER${SUFFIX}.tar.gz"
tar -C "$DEST/opt" -czf "$OUT_TAR" mesa-a610
if [ -z "$PGO_GEN" ] && [ -z "$TAG" ]; then
    ln -sfn "mesa-a610-$VER${SUFFIX}.tar.gz" "$WORK/mesa-a610.tar.gz"
    echo "Updated symlink $WORK/mesa-a610.tar.gz -> mesa-a610-$VER${SUFFIX}.tar.gz"
fi
echo "Built $OUT_TAR ($(du -h "$OUT_TAR" | awk '{print $1}'))"
