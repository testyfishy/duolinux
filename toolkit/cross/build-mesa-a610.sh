#!/bin/bash
# Cross-build Debian trixie Mesa 25.0.7 with the Adreno 610 stock register &
# 8bpp UBWC fix (patches/mesa/0001-freedreno-a610-registers-25.0.7.patch)
# into an isolated /opt/mesa-a610 prefix and package mesa-a610.tar.gz.
#
# Prerequisites on WSL2 Ubuntu 26.04 host:
#   apt-get install meson ninja-build g++-aarch64-linux-gnu python3-mako \
#     glslang-tools wayland-protocols libwayland-bin python3-packaging \
#     python3-pycparser python3-ply dpkg-dev
#   bash toolkit/cross/setup-sysroot.sh \
#     libdrm-dev libdrm2 libdrm-freedreno1 libelf-dev libelf1t64 \
#     zlib1g-dev zlib1g libzstd-dev libzstd1 libexpat1-dev libexpat1 \
#     libsensors-dev libsensors5 libdisplay-info-dev libdisplay-info2 \
#     libwayland-egl-backend-dev libwayland-egl1 wayland-protocols
#
# Output: ~/duo-build/mesa-a610.tar.gz (extract to /opt/ on Duo)
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SYSROOT="${SYSROOT:-/srv/duo-arm64-sysroot}"
WORK="${WORK:-$HOME/duo-build}"
SRC="$WORK/mesa-25.0.7"
BUILD="$WORK/mesa-25.0.7-build"
DEST="$WORK/mesa-a610-dest"
PATCH="$REPO/patches/mesa/0001-freedreno-a610-registers-25.0.7.patch"

if [ ! -f "$SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig/libdrm_freedreno.pc" ]; then
    echo "missing Mesa arm64 sysroot deps; run toolkit/cross/setup-sysroot.sh with Mesa deps first" >&2
    exit 1
fi

mkdir -p "$WORK/mesa-deb"
if [ ! -d "$SRC" ]; then
    cd "$WORK/mesa-deb"
    cat > /tmp/duo-deb-src.list <<'EOF'
deb-src [trusted=yes] http://deb.debian.org/debian trixie main
deb-src [trusted=yes] http://deb.debian.org/debian trixie-updates main
EOF
    apt_src=(
        -o "Dir::Etc::sourcelist=/tmp/duo-deb-src.list"
        -o "Dir::Etc::sourceparts=/dev/null"
        -o "Dir::State::status=/dev/null"
    )
    apt-get "${apt_src[@]}" update -qq
    apt-get "${apt_src[@]}" source mesa
    SRC_DIR="$(find . -maxdepth 1 -type d -name 'mesa-*' | head -n 1)"
    mv "$SRC_DIR" "$SRC"
fi

cd "$SRC"
if ! grep -q 'a610_raw_magic_regs' src/freedreno/common/freedreno_devices.py; then
    patch -p1 < "$PATCH"
fi

cat > /tmp/aarch64-pkg-config <<EOF
#!/bin/sh
export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
export PKG_CONFIG_LIBDIR="$SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig:$SYSROOT/usr/share/pkgconfig"
export PKG_CONFIG_PATH=""
exec /usr/bin/pkg-config "\$@"
EOF
chmod +x /tmp/aarch64-pkg-config

# Put Debian trixie sysroot C headers ahead of Ubuntu's cross-libc headers so
# glibc <= 2.41 types/symbols match Duo, while letting g++ find libstdc++ headers.
cat > /tmp/meson-aarch64-duo.txt <<EOF
[binaries]
c = 'aarch64-linux-gnu-gcc'
cpp = 'aarch64-linux-gnu-g++'
ar = 'aarch64-linux-gnu-ar'
strip = 'aarch64-linux-gnu-strip'
pkg-config = '/tmp/aarch64-pkg-config'
wayland-scanner = '/usr/bin/wayland-scanner'

[built-in options]
c_args = ['--sysroot=$SYSROOT', '-isystem', '$SYSROOT/usr/include/aarch64-linux-gnu', '-isystem', '$SYSROOT/usr/include', '-O2']
c_link_args = ['--sysroot=$SYSROOT', '-L$SYSROOT/lib/aarch64-linux-gnu', '-L$SYSROOT/usr/lib/aarch64-linux-gnu']
cpp_args = ['--sysroot=$SYSROOT', '-O2']
cpp_link_args = ['--sysroot=$SYSROOT', '-L$SYSROOT/lib/aarch64-linux-gnu', '-L$SYSROOT/usr/lib/aarch64-linux-gnu']

[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'cortex-a53'
endian = 'little'

[properties]
sys_root = '$SYSROOT'
pkg_config_libdir = '$SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig:$SYSROOT/usr/share/pkgconfig'
EOF

rm -rf "$BUILD" "$DEST"
meson setup "$BUILD" "$SRC" \
    --cross-file /tmp/meson-aarch64-duo.txt \
    --prefix=/opt/mesa-a610 \
    --libdir=lib/aarch64-linux-gnu \
    --buildtype=release \
    -Dc_std=gnu17 \
    -Dplatforms=wayland \
    -Dgallium-drivers=freedreno \
    -Dvulkan-drivers=freedreno \
    -Dgles1=disabled \
    -Dgles2=enabled \
    -Dopengl=true \
    -Degl=enabled \
    -Dgbm=enabled \
    -Dglx=disabled \
    -Dllvm=disabled \
    -Dshared-glapi=enabled \
    -Dxmlconfig=enabled \
    -Dzstd=enabled \
    -Dvalgrind=disabled \
    -Dlibunwind=disabled \
    -Dlmsensors=disabled \
    -Dmicrosoft-clc=disabled \
    -Dtools=[] \
    -Dbuild-tests=false

ninja -C "$BUILD" -j"$(nproc)"
DESTDIR="$DEST" ninja -C "$BUILD" install

mkdir -p "$WORK"
tar -C "$DEST/opt" -czf "$WORK/mesa-a610.tar.gz" mesa-a610
echo "Built $WORK/mesa-a610.tar.gz"
