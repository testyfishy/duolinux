#!/usr/bin/env bash
# toolkit/cross/build-tier1-runtimes.sh
# Reproducible builder/installer for DuoSteam Tier 1 Native ARM64 Runtimes (9 newly added engines,
# bringing DuoSteam from 7 -> 16 Tier 1 native ARM64 engine families with 0% x86 translation):
#   1. /opt/duosteam/arm64-renpy/       (Ren'Py 8.6.2 official ARM64 Python 3.12 + SDL2 + GL/GLES2)
#   2. /opt/duosteam/arm64-electron/    (Electron v35.7.5 official linux-arm64 Ozone Wayland)
#   3. /opt/duosteam/arm64-hashlink/    (HashLink 2.0.0 upstream PR #932 AArch64 IR-JIT VM + standard HDLLs, Cortex-A73 tuned)
#   4. /opt/duosteam/arm64-easyrpg/     (EasyRPG Player 0.8.1.1 + static liblcf 0.8.1, Cortex-A73 tuned, SDL2 Wayland)
#   5. /opt/duosteam/arm64-scummvm/     (ScummVM 2.9.0 Debian 13 Trixie arm64 + scummvm-data + bundled non-base libs)
#   6. /opt/duosteam/arm64-ags/         (Adventure Game Studio v3.6.3.17, Cortex-A73 tuned, SDL2 + OGL + builtin plugins)
#   7. /opt/duosteam/arm64-openmw/      (OpenMW 0.51.0 TES3 engine, Cortex-A73 tuned, SDL2 Wayland + OSG + resources)
#   8. /opt/duosteam/arm64-devilutionx/ (DevilutionX 1.5.5 Diablo 1/Hellfire, Cortex-A73 tuned, SDL2 Wayland + MPQ)
#   9. /opt/duosteam/arm64-uzdoom/      (UZDoom 5.0.3 idTech1/DOOM/Heretic/Hexen/Strife/ipk3, Cortex-A73 LTO, Vulkan+GLES2+GL + in-tree ZMusic, + arm64-gzdoom compat symlink)
#
# Usage (from WSL root):
#   bash toolkit/cross/build-tier1-runtimes.sh [--stage-only] [--deploy] [--only renpy|electron|hashlink|easyrpg|scummvm|ags|openmw|devilutionx|uzdoom|gzdoom]
#
# Environment overrides:
#   BUILD_DIR   Work/cache directory (default: /root/tier1-runtimes-build)
#   DUO_HOST    Target SSH host (default: root@10.55.0.1)
#   DUO_SSH_KEY SSH key path (default: /root/.ssh/duo_key)
set -euo pipefail

BUILD_DIR="${BUILD_DIR:-/root/tier1-runtimes-build}"
STAGE_DIR="${BUILD_DIR}/stage"
DUO_HOST="${DUO_HOST:-root@10.55.0.1}"
DUO_SSH_KEY="${DUO_SSH_KEY:-/root/.ssh/duo_key}"

RENPY_VERSION="8.6.2"
RENPY_TAG="8.6.2.26112614"
RENPY_TARBALL="renpy-${RENPY_VERSION}-sdkarm.tar.bz2"
RENPY_URL="https://github.com/renpy/renpy/releases/download/${RENPY_TAG}/${RENPY_TARBALL}"

ELECTRON_VERSION="v35.7.5"
ELECTRON_ZIP="electron-${ELECTRON_VERSION}-linux-arm64.zip"
ELECTRON_URL="https://github.com/electron/electron/releases/download/${ELECTRON_VERSION}/${ELECTRON_ZIP}"

HASHLINK_REPO="https://github.com/HaxeFoundation/hashlink.git"
HASHLINK_BRANCH="master"
HASHLINK_COMMIT="fafde6443e0a"

LIBLCF_VERSION="0.8.1"
EASYRPG_VERSION="0.8.1.1"
AGS_VERSION="v3.6.3.17"
OPENMW_VERSION="0.52.0"
OPENMW_TAG="openmw-${OPENMW_VERSION}"
OPENMW_COMMIT=""
DEVILUTIONX_VERSION="1.5.6"
DEVILUTIONX_TARBALL="devilutionx-${DEVILUTIONX_VERSION}-src-fully-vendored.tar.xz"
DEVILUTIONX_URL="https://github.com/diasurgical/devilutionX/releases/download/${DEVILUTIONX_VERSION}/devilutionx-src-fully-vendored.tar.xz"
UZDOOM_REPO="https://github.com/UZDoom/UZDoom.git"
UZDOOM_VERSION="5.0.3"
UZDOOM_TAG="${UZDOOM_VERSION}"
UZDOOM_COMMIT="7910df710203"

DO_DEPLOY=1
ONLY=""

while [ $# -gt 0 ]; do
    case "$1" in
        --stage-only) DO_DEPLOY=0; shift ;;
        --deploy)     DO_DEPLOY=1; shift ;;
        --only)       ONLY="${2:-}"; shift 2 ;;
        -h|--help)
            sed -n '1,18p' "$0"
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option: $1" >&2
            exit 2
            ;;
    esac
done

want() {
    [ -z "$ONLY" ] || [ "$ONLY" = "$1" ]
}

mkdir -p "$BUILD_DIR" "$STAGE_DIR"

# ---------------------------------------------------------------------------
# 1. Ren'Py 8.x Native ARM64 Runtime
# ---------------------------------------------------------------------------
build_renpy() {
    echo "=== [1/3] Staging Ren'Py ${RENPY_VERSION} Native ARM64 ==="
    local tarball="${BUILD_DIR}/${RENPY_TARBALL}"
    if [ ! -f "$tarball" ]; then
        curl -fL --retry 3 -o "${tarball}.tmp" "$RENPY_URL"
        mv -f "${tarball}.tmp" "$tarball"
    fi

    local out="${STAGE_DIR}/arm64-renpy"
    rm -rf "$out"
    mkdir -p "$out"

    local top="renpy-${RENPY_VERSION}-sdkarm"
    # Extract ONLY ARM64 Linux runtime + Python 3.12 stdlib + Ren'Py core (strip x86_64/mac/windows/docs/samples)
    tar -xjf "$tarball" -C "$out" --strip-components=1 \
        "${top}/LICENSE.txt" \
        "${top}/renpy" \
        "${top}/renpy.py" \
        "${top}/renpy.sh" \
        "${top}/lib/py3-linux-aarch64" \
        "${top}/lib/python3.12"

    # Strip any accidental __pycache__ or .pyc bloat if desired? Keep renpy/ clean and fast.
    chmod 755 "${out}/renpy.sh" "${out}/lib/py3-linux-aarch64/renpy" "${out}/lib/py3-linux-aarch64/python" 2>/dev/null || true

    local sha256
    sha256="$(sha256sum "$tarball" | awk '{print $1}')"
    cat > "${out}/runtime-info.json" <<EOF
{
  "runtime": "native-arm64-renpy",
  "renpyVersion": "${RENPY_VERSION}",
  "releaseTag": "${RENPY_TAG}",
  "pythonVersion": "3.12",
  "arch": "aarch64",
  "binary": "/opt/duosteam/arm64-renpy/lib/py3-linux-aarch64/renpy",
  "launcher": "/opt/duosteam/arm64-renpy/renpy.sh",
  "sourceArchive": "${RENPY_TARBALL}",
  "sha256": "${sha256}",
  "installedAt": "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
}
EOF
    echo "  Staged Ren'Py: $(du -sh "$out" | awk '{print $1}')"
    file "${out}/lib/py3-linux-aarch64/renpy"
}

# ---------------------------------------------------------------------------
# 2. Electron Native ARM64 Runtime
# ---------------------------------------------------------------------------
build_electron() {
    echo "=== [2/3] Staging Electron ${ELECTRON_VERSION} Native ARM64 ==="
    local zfile="${BUILD_DIR}/${ELECTRON_ZIP}"
    if [ ! -f "$zfile" ]; then
        curl -fL --retry 3 -o "${zfile}.tmp" "$ELECTRON_URL"
        mv -f "${zfile}.tmp" "$zfile"
    fi

    local out="${STAGE_DIR}/arm64-electron"
    rm -rf "$out"
    mkdir -p "$out"

    unzip -q -o "$zfile" -d "$out"
    chmod 755 "${out}/electron" "${out}/chrome_crashpad_handler" 2>/dev/null || true
    # chrome-sandbox requires setuid root; Electron launches cleanly with --no-sandbox / unprivileged userns
    rm -f "${out}/chrome-sandbox"

    local sha256
    sha256="$(sha256sum "$zfile" | awk '{print $1}')"
    cat > "${out}/runtime-info.json" <<EOF
{
  "runtime": "native-arm64-electron",
  "electronVersion": "${ELECTRON_VERSION}",
  "arch": "aarch64",
  "binary": "/opt/duosteam/arm64-electron/electron",
  "gpuBackend": "angle-gles-freedreno-ozone-wayland",
  "sourceArchive": "${ELECTRON_ZIP}",
  "sha256": "${sha256}",
  "installedAt": "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
}
EOF
    echo "  Staged Electron: $(du -sh "$out" | awk '{print $1}')"
    file "${out}/electron"
}

# ---------------------------------------------------------------------------
# 3. HashLink AArch64 IR-JIT VM + Standard HDLLs (Cross-compiled on Debian Trixie)
# ---------------------------------------------------------------------------
build_hashlink() {
    echo "=== [3/3] Cross-Compiling HashLink AArch64 IR-JIT (Cortex-A73 tuned, Trixie glibc <= 2.41) ==="
    local src="${BUILD_DIR}/hashlink-aarch64"
    if [ ! -d "$src/.git" ]; then
        git clone --depth 15 --branch "$HASHLINK_BRANCH" "$HASHLINK_REPO" "$src"
    fi
    (
        cd "$src"
        git fetch --depth 15 origin "$HASHLINK_BRANCH" >/dev/null 2>&1 || true
        git checkout -f "$HASHLINK_COMMIT" >/dev/null 2>&1 || git checkout -f "origin/${HASHLINK_BRANCH}"
    )

    local actual_commit
    actual_commit="$(git -C "$src" rev-parse --short=12 HEAD)"
    local out="${STAGE_DIR}/arm64-hashlink"
    rm -rf "$out"
    mkdir -p "$out"

    docker run --rm \
        -v "${src}:/src:ro" \
        -v "${out}:/out" \
        debian:trixie bash -euo pipefail -c '
export DEBIAN_FRONTEND=noninteractive
dpkg --add-architecture arm64
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    build-essential pkg-config gcc-aarch64-linux-gnu g++-aarch64-linux-gnu \
    libsdl3-dev:arm64 libopenal-dev:arm64 libuv1-dev:arm64 libmbedtls-dev:arm64 \
    libturbojpeg0-dev:arm64 libpng-dev:arm64 libvorbis-dev:arm64 libgl-dev:arm64 \
    libsqlite3-dev:arm64 zlib1g-dev:arm64 ca-certificates

cp -a /src /tmp/hl-build
cd /tmp/hl-build
make clean >/dev/null 2>&1 || true

export PKG_CONFIG_PATH=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig
export PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig

HL_CFLAGS="-Wall -O3 -mcpu=cortex-a73.cortex-a53 -std=c11 -fvisibility=hidden -fPIC -pthread -fno-omit-frame-pointer"

make -j"$(nproc)" \
    CC=aarch64-linux-gnu-gcc \
    CXX=aarch64-linux-gnu-g++ \
    ARCH=aarch64 \
    CFLAGS="$HL_CFLAGS" \
    LIBS="fmt.hdll sdl.hdll ssl.hdll openal.hdll ui.hdll uv.hdll sqlite.hdll heaps.hdll" \
    libhl.so libs hl

cp -a hl libhl.so fmt.hdll sdl.hdll ssl.hdll openal.hdll ui.hdll uv.hdll sqlite.hdll heaps.hdll /out/

# Bundle libSDL3.so.0 & libturbojpeg.so.0 (not in base DuoLinux rootfs) next to hl/hdlls ($ORIGIN rpath)
cp -L /usr/lib/aarch64-linux-gnu/libSDL3.so.0 /out/libSDL3.so.0
cp -L /usr/lib/aarch64-linux-gnu/libturbojpeg.so.0 /out/libturbojpeg.so.0

aarch64-linux-gnu-strip --strip-unneeded /out/hl /out/libhl.so /out/*.hdll
chmod 755 /out/hl /out/libhl.so /out/*.hdll /out/libSDL3.so.0 /out/libturbojpeg.so.0
'

    cat > "${out}/runtime-info.json" <<EOF
{
  "runtime": "native-arm64-hashlink",
  "hashlinkBaseVersion": "2.0.0",
  "upstreamRef": "HaxeFoundation/hashlink@${actual_commit} (upstream PR #932 AArch64 IR-JIT)",
  "jitBackend": "aarch64-ir",
  "cpuTuning": "cortex-a73.cortex-a53",
  "arch": "aarch64",
  "binary": "/opt/duosteam/arm64-hashlink/hl",
  "libhl": "/opt/duosteam/arm64-hashlink/libhl.so",
  "standardHdlls": ["fmt.hdll", "sdl.hdll", "ssl.hdll", "openal.hdll", "ui.hdll", "uv.hdll", "sqlite.hdll", "heaps.hdll"],
  "bundledLibs": ["libSDL3.so.0", "libturbojpeg.so.0"],
  "installedAt": "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
}
EOF
    echo "  Staged HashLink: $(du -sh "$out" | awk '{print $1}')"
    file "${out}/hl" "${out}/libhl.so" "${out}/sdl.hdll"
}

# ---------------------------------------------------------------------------
# 4. EasyRPG Player 0.8.1.1 + static liblcf 0.8.1 (Cross-compiled on Debian Trixie)
# ---------------------------------------------------------------------------
build_easyrpg() {
    echo "=== [4/6] Cross-Compiling EasyRPG Player ${EASYRPG_VERSION} + liblcf ${LIBLCF_VERSION} (Cortex-A73 tuned) ==="
    local src_lcf="${BUILD_DIR}/src/liblcf"
    local src_player="${BUILD_DIR}/src/Player"
    mkdir -p "${BUILD_DIR}/src"
    if [ ! -d "$src_lcf/.git" ]; then
        git clone --depth 1 --branch "$LIBLCF_VERSION" https://github.com/EasyRPG/liblcf.git "$src_lcf"
    fi
    if [ ! -d "$src_player/.git" ]; then
        git clone --depth 1 --branch "$EASYRPG_VERSION" https://github.com/EasyRPG/Player.git "$src_player"
    fi

    local out="${STAGE_DIR}/arm64-easyrpg"
    rm -rf "$out"
    mkdir -p "$out/lib"

    docker run --rm \
        -v "${src_lcf}:/src/liblcf:ro" \
        -v "${src_player}:/src/Player:ro" \
        -v "${out}:/out" \
        debian:trixie bash -euo pipefail -c '
export DEBIAN_FRONTEND=noninteractive
dpkg --add-architecture arm64
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    build-essential cmake ninja-build pkg-config ca-certificates python3 patchelf \
    gcc-aarch64-linux-gnu g++-aarch64-linux-gnu binutils-aarch64-linux-gnu \
    libsdl2-dev:arm64 libpng-dev:arm64 zlib1g-dev:arm64 libfreetype-dev:arm64 \
    libharfbuzz-dev:arm64 libpixman-1-dev:arm64 libicu-dev:arm64 libexpat1-dev:arm64 \
    libfmt-dev:arm64 nlohmann-json3-dev liblhasa-dev:arm64 libmpg123-dev:arm64 \
    libsndfile1-dev:arm64 libvorbis-dev:arm64 libogg-dev:arm64 libopusfile-dev:arm64 \
    libxmp-dev:arm64 libspeexdsp-dev:arm64 libinih-dev:arm64

cat > /tmp/tc-arm64.cmake <<EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
set(CMAKE_FIND_ROOT_PATH /usr/aarch64-linux-gnu /usr/lib/aarch64-linux-gnu)
set(CMAKE_PREFIX_PATH /usr/lib/aarch64-linux-gnu/cmake /usr/local/arm64)
set(CMAKE_LIBRARY_ARCHITECTURE aarch64-linux-gnu)
set(ENV{PKG_CONFIG_LIBDIR} "/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig:/usr/local/arm64/lib/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "/usr/local/arm64/lib/pkgconfig")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
EOF

export PKG_CONFIG_LIBDIR="/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig:/usr/local/arm64/lib/pkgconfig"
export PKG_CONFIG_PATH="/usr/local/arm64/lib/pkgconfig"
OPT_FLAGS="-O3 -mcpu=cortex-a73.cortex-a53 -pipe"

cmake -S /src/liblcf -B /tmp/build-liblcf -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=/tmp/tc-arm64.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr/local/arm64 \
    -DBUILD_SHARED_LIBS=OFF \
    -DLIBLCF_ENABLE_TESTS=OFF \
    -DLIBLCF_ENABLE_TOOLS=OFF \
    -DCMAKE_C_FLAGS="$OPT_FLAGS" \
    -DCMAKE_CXX_FLAGS="$OPT_FLAGS"
cmake --build /tmp/build-liblcf -j"$(nproc)"
cmake --install /tmp/build-liblcf

cmake -S /src/Player -B /tmp/build-player -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=/tmp/tc-arm64.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DPLAYER_TARGET_PLATFORM=SDL2 \
    -DPLAYER_ENABLE_TESTS=OFF \
    -DPLAYER_WITH_FLUIDSYNTH=OFF \
    -DPLAYER_WITH_WILDMIDI=OFF \
    -DPLAYER_ENABLE_FMMIDI=ON \
    -DCMAKE_CXX_FLAGS="$OPT_FLAGS" \
    -DCMAKE_EXE_LINKER_FLAGS="-Wl,--as-needed -Wl,-rpath,\$ORIGIN:\$ORIGIN/lib"
cmake --build /tmp/build-player -j"$(nproc)"

cp -f /tmp/build-player/easyrpg-player /out/easyrpg-player
aarch64-linux-gnu-strip --strip-unneeded /out/easyrpg-player
patchelf --set-rpath "\$ORIGIN:\$ORIGIN/lib" /out/easyrpg-player
chmod 755 /out/easyrpg-player

python3 - /out/easyrpg-player /out/lib <<'\''PYEOF'\''
import os, re, shutil, subprocess, sys
bin_path, libdir = sys.argv[1], sys.argv[2]
os.makedirs(libdir, exist_ok=True)
SEARCH = ["/usr/lib/aarch64-linux-gnu", "/lib/aarch64-linux-gnu"]
SKIP = (
    "ld-linux", "libc.so", "libm.so", "libdl.so", "libpthread.so", "librt.so",
    "libgcc_s.so", "libstdc++.so", "libz.so", "libpng16.so", "libfreetype.so",
    "libharfbuzz.so", "libexpat.so", "libSDL2-2.0.so", "libGL", "libEGL", "libGLES",
    "libwayland", "libdrm", "libX", "libxcb", "libxkbcommon", "libasound", "libpulse",
    "libpipewire", "libdbus", "libudev", "libsystemd", "libglib-2.0", "libgobject-2.0",
    "libfontconfig", "libogg.so", "libvorbis", "libbz2", "liblzma", "libzstd",
    "libpcre2", "libbrotli", "libgraphite2", "libffi", "libmount", "libblkid",
    "libselinux", "libcap", "libgomp", "libatomic", "libresolv", "libmvec", "libgbm", "libdecor"
)
def needed(path):
    out = subprocess.check_output(["aarch64-linux-gnu-readelf", "-d", path], text=True, stderr=subprocess.DEVNULL)
    return re.findall(r"Shared library: \[([^\]]+)\]", out)
def find_lib(name):
    for d in SEARCH:
        p = os.path.join(d, name)
        if os.path.exists(p):
            return os.path.realpath(p)
    return None
seen, q = set(), list(needed(bin_path))
while q:
    lib = q.pop(0)
    if lib in seen: continue
    seen.add(lib)
    if lib.startswith(SKIP): continue
    real = find_lib(lib)
    if not real: continue
    dst = os.path.join(libdir, lib)
    if not os.path.exists(dst):
        shutil.copy2(real, dst)
        os.chmod(dst, 0o755)
        q.extend(needed(dst))
PYEOF
'

    cat > "${out}/runtime-info.json" <<EOF
{
  "runtime": "native-arm64-easyrpg",
  "easyrpgVersion": "${EASYRPG_VERSION}",
  "liblcfVersion": "${LIBLCF_VERSION}",
  "cpuTuning": "cortex-a73.cortex-a53",
  "arch": "aarch64",
  "binary": "/opt/duosteam/arm64-easyrpg/easyrpg-player",
  "videoBackend": "sdl2-wayland",
  "installedAt": "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
}
EOF
    echo "  Staged EasyRPG: $(du -sh "$out" | awk '{print $1}')"
    file "${out}/easyrpg-player"
}

# ---------------------------------------------------------------------------
# 5. ScummVM 2.9.0 Native ARM64 Runtime (Debian 13 Trixie arm64 + scummvm-data)
# ---------------------------------------------------------------------------
build_scummvm() {
    echo "=== [5/6] Staging ScummVM Debian 13 Trixie ARM64 + scummvm-data ==="
    local out="${STAGE_DIR}/arm64-scummvm"
    rm -rf "$out"
    mkdir -p "$out/lib" "$out/data"

    local pkg_ver
    pkg_ver="$(docker run --rm \
        -v "${out}:/out" \
        debian:trixie bash -euo pipefail -c '
export DEBIAN_FRONTEND=noninteractive
dpkg --add-architecture arm64
apt-get update -qq >/dev/null
apt-get install -y -qq --no-install-recommends \
    binutils-aarch64-linux-gnu patchelf python3 scummvm:arm64 scummvm-data >/dev/null

cp -f /usr/games/scummvm /out/scummvm
patchelf --set-rpath "\$ORIGIN:\$ORIGIN/lib" /out/scummvm
chmod 755 /out/scummvm
rm -rf /out/data
cp -a /usr/share/scummvm /out/data

python3 - /out/scummvm /out/lib <<'\''PYEOF'\''
import os, re, shutil, subprocess, sys
bin_path, libdir = sys.argv[1], sys.argv[2]
os.makedirs(libdir, exist_ok=True)
SEARCH = ["/usr/lib/aarch64-linux-gnu", "/lib/aarch64-linux-gnu"]
SKIP = (
    "ld-linux", "libc.so", "libm.so", "libdl.so", "libpthread.so", "librt.so",
    "libgcc_s.so", "libstdc++.so", "libz.so", "libpng16.so", "libfreetype.so",
    "libharfbuzz.so", "libexpat.so", "libSDL2-2.0.so", "libGL", "libEGL", "libGLES",
    "libwayland", "libdrm", "libX", "libxcb", "libxkbcommon", "libasound", "libpulse",
    "libpipewire", "libdbus", "libudev", "libsystemd", "libglib-2.0", "libgobject-2.0",
    "libgio-2.0", "libgmodule-2.0", "libfontconfig", "libogg.so", "libvorbis",
    "libbz2", "liblzma", "libzstd", "libpcre2", "libbrotli", "libgraphite2",
    "libffi", "libmount", "libblkid", "libselinux", "libcap", "libgomp",
    "libatomic", "libresolv", "libmvec", "libgbm", "libdecor", "libjpeg.so",
    "libpixman", "libpng", "libssl", "libcrypto", "libgnutls", "libnettle",
    "libhogweed", "libgmp", "libp11-kit", "libtasn1", "libidn2", "libunistring",
    "libkrb5", "libk5crypto", "libcom_err", "libgssapi_krb5", "libkeyutils"
)
def needed(path):
    out = subprocess.check_output(["aarch64-linux-gnu-readelf", "-d", path], text=True, stderr=subprocess.DEVNULL)
    return re.findall(r"Shared library: \[([^\]]+)\]", out)
def find_lib(name):
    for d in SEARCH:
        p = os.path.join(d, name)
        if os.path.exists(p):
            return os.path.realpath(p)
    return None
seen, q = set(), list(needed(bin_path))
while q:
    lib = q.pop(0)
    if lib in seen: continue
    seen.add(lib)
    if lib.startswith(SKIP): continue
    real = find_lib(lib)
    if not real: continue
    dst = os.path.join(libdir, lib)
    if not os.path.exists(dst):
        shutil.copy2(real, dst)
        os.chmod(dst, 0o755)
        subprocess.run(["patchelf", "--set-rpath", "$ORIGIN", dst], stderr=subprocess.DEVNULL)
        q.extend(needed(dst))
PYEOF

dpkg-query -W -f="\${Version}" scummvm:arm64
')"

    cat > "${out}/runtime-info.json" <<EOF
{
  "runtime": "native-arm64-scummvm",
  "scummvmVersion": "${pkg_ver}",
  "source": "debian-trixie-arm64",
  "arch": "aarch64",
  "binary": "/opt/duosteam/arm64-scummvm/scummvm",
  "dataDir": "/opt/duosteam/arm64-scummvm/data",
  "videoBackend": "sdl2-wayland-opengl",
  "installedAt": "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
}
EOF
    echo "  Staged ScummVM (${pkg_ver}): $(du -sh "$out" | awk '{print $1}')"
    file "${out}/scummvm"
}

# ---------------------------------------------------------------------------
# 6. Adventure Game Studio (AGS v3.6.3.17, Cross-compiled on Debian Trixie)
# ---------------------------------------------------------------------------
build_ags() {
    echo "=== [6/6] Cross-Compiling AGS ${AGS_VERSION} (Cortex-A73 tuned, SDL2 + OGL + Builtin Plugins) ==="
    local src="${BUILD_DIR}/src/ags"
    mkdir -p "${BUILD_DIR}/src"
    if [ ! -d "$src/.git" ]; then
        git clone --depth 1 --branch "$AGS_VERSION" https://github.com/adventuregamestudio/ags.git "$src"
    fi

    local out="${STAGE_DIR}/arm64-ags"
    rm -rf "$out"
    mkdir -p "$out/lib"

    docker run --rm \
        -v "${src}:/src/ags:ro" \
        -v "${out}:/out" \
        debian:trixie bash -euo pipefail -c '
export DEBIAN_FRONTEND=noninteractive
dpkg --add-architecture arm64
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    build-essential cmake ninja-build pkg-config ca-certificates git python3 patchelf \
    gcc-aarch64-linux-gnu g++-aarch64-linux-gnu binutils-aarch64-linux-gnu \
    libsdl2-dev:arm64 libogg-dev:arm64 libvorbis-dev:arm64 libtheora-dev:arm64 \
    libgl-dev:arm64 libgles-dev:arm64 libegl-dev:arm64 libglm-dev \
    libtinyxml2-dev:arm64 zlib1g-dev:arm64 libfreetype-dev:arm64

cat > /tmp/tc-arm64.cmake <<EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
set(CMAKE_FIND_ROOT_PATH /usr/aarch64-linux-gnu /usr/lib/aarch64-linux-gnu)
set(CMAKE_PREFIX_PATH /usr/lib/aarch64-linux-gnu/cmake)
set(CMAKE_LIBRARY_ARCHITECTURE aarch64-linux-gnu)
set(ENV{PKG_CONFIG_LIBDIR} "/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
EOF

export PKG_CONFIG_LIBDIR="/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig"
OPT_FLAGS="-O3 -mcpu=cortex-a73.cortex-a53 -pipe"

cmake -S /src/ags -B /tmp/build-ags -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=/tmp/tc-arm64.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DAGS_BUILD_ENGINE=ON \
    -DAGS_BUILD_TOOLS=OFF \
    -DAGS_BUILD_COMPILER=OFF \
    -DAGS_TESTS=OFF \
    -DAGS_BUILTIN_PLUGINS=ON \
    -DAGS_USE_LOCAL_SDL2=ON \
    -DAGS_USE_LOCAL_SDL2_SOUND=OFF \
    -DAGS_USE_LOCAL_MINIZ=OFF \
    -DAGS_USE_LOCAL_OGG=ON \
    -DAGS_USE_LOCAL_VORBIS=ON \
    -DAGS_USE_LOCAL_THEORA=ON \
    -DAGS_USE_LOCAL_GLM=ON \
    -DAGS_USE_LOCAL_TINYXML2=ON \
    -DALLEGRO_USE_CONSTRUCTOR_EXITCODE=0 \
    -DALLEGRO_USE_CONSTRUCTOR_EXITCODE__TRYRUN_OUTPUT="" \
    -DCMAKE_C_FLAGS="$OPT_FLAGS" \
    -DCMAKE_CXX_FLAGS="$OPT_FLAGS" \
    -DCMAKE_EXE_LINKER_FLAGS="-Wl,--as-needed -Wl,-rpath,\$ORIGIN:\$ORIGIN/lib"
cmake --build /tmp/build-ags -j"$(nproc)"

cp -f /tmp/build-ags/ags /out/ags
aarch64-linux-gnu-strip --strip-unneeded /out/ags
patchelf --set-rpath "\$ORIGIN:\$ORIGIN/lib" /out/ags
chmod 755 /out/ags

python3 - /out/ags /out/lib <<'\''PYEOF'\''
import os, re, shutil, subprocess, sys
bin_path, libdir = sys.argv[1], sys.argv[2]
os.makedirs(libdir, exist_ok=True)
SEARCH = ["/usr/lib/aarch64-linux-gnu", "/lib/aarch64-linux-gnu"]
SKIP = (
    "ld-linux", "libc.so", "libm.so", "libdl.so", "libpthread.so", "librt.so",
    "libgcc_s.so", "libstdc++.so", "libz.so", "libpng16.so", "libfreetype.so",
    "libharfbuzz.so", "libexpat.so", "libSDL2-2.0.so", "libGL", "libEGL", "libGLES",
    "libwayland", "libdrm", "libX", "libxcb", "libxkbcommon", "libasound", "libpulse",
    "libpipewire", "libdbus", "libudev", "libsystemd", "libglib-2.0", "libgobject-2.0",
    "libfontconfig", "libogg.so", "libvorbis", "libbz2", "liblzma", "libzstd",
    "libpcre2", "libbrotli", "libgraphite2", "libffi", "libmount", "libblkid",
    "libselinux", "libcap", "libgomp", "libatomic", "libresolv", "libmvec", "libgbm", "libdecor"
)
def needed(path):
    out = subprocess.check_output(["aarch64-linux-gnu-readelf", "-d", path], text=True, stderr=subprocess.DEVNULL)
    return re.findall(r"Shared library: \[([^\]]+)\]", out)
def find_lib(name):
    for d in SEARCH:
        p = os.path.join(d, name)
        if os.path.exists(p):
            return os.path.realpath(p)
    return None
seen, q = set(), list(needed(bin_path))
while q:
    lib = q.pop(0)
    if lib in seen: continue
    seen.add(lib)
    if lib.startswith(SKIP): continue
    real = find_lib(lib)
    if not real: continue
    dst = os.path.join(libdir, lib)
    if not os.path.exists(dst):
        shutil.copy2(real, dst)
        os.chmod(dst, 0o755)
        q.extend(needed(dst))
PYEOF
'

    cat > "${out}/runtime-info.json" <<EOF
{
  "runtime": "native-arm64-ags",
  "agsVersion": "${AGS_VERSION}",
  "cpuTuning": "cortex-a73.cortex-a53",
  "builtinPlugins": ["agsflashlight", "agsblend", "ags_snowrain", "ags_parallax", "agspalrender", "agsspritefont"],
  "arch": "aarch64",
  "binary": "/opt/duosteam/arm64-ags/ags",
  "videoBackend": "sdl2-wayland-opengl",
  "installedAt": "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
}
EOF
    echo "  Staged AGS: $(du -sh "$out" | awk '{print $1}')"
    file "${out}/ags"
}

# ---------------------------------------------------------------------------
# 7. OpenMW 0.51.0 Native ARM64 Runtime (TES3: Morrowind, Cortex-A73 tuned)
# ---------------------------------------------------------------------------
build_openmw() {
    echo "=== [7/9] Cross-Compiling OpenMW ${OPENMW_VERSION} (${OPENMW_COMMIT}, Cortex-A73 tuned, SDL2 Wayland + OSG + Resources) ==="
    local src="${BUILD_DIR}/src/${OPENMW_TAG}"
    mkdir -p "${BUILD_DIR}/src"
    if [ ! -d "$src/.git" ]; then
        git clone --depth 1 --branch "$OPENMW_TAG" https://github.com/OpenMW/openmw.git "$src"
    fi

    local out="${STAGE_DIR}/arm64-openmw"
    rm -rf "$out"
    mkdir -p "$out/lib"

    local bullet_dir="${BUILD_DIR}/src/bullet-3.24"
    if [ ! -d "$bullet_dir" ]; then
        local bullet_tar="${BUILD_DIR}/bullet_3.24+dfsg.orig.tar.xz"
        if [ ! -f "$bullet_tar" ]; then
            curl -fL --retry 3 -o "${bullet_tar}.tmp" "https://deb.debian.org/debian/pool/main/b/bullet/bullet_3.24+dfsg.orig.tar.xz"
            mv -f "${bullet_tar}.tmp" "$bullet_tar"
        fi
        mkdir -p "$bullet_dir"
        tar -xJf "$bullet_tar" -C "$bullet_dir" --strip-components=1
    fi

    docker run --rm \
        -v "${src}:/src/openmw:ro" \
        -v "${bullet_dir}:/src/bullet:ro" \
        -v "${out}:/out" \
        debian:trixie bash -euo pipefail -c '
export DEBIAN_FRONTEND=noninteractive
dpkg --add-architecture arm64
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    build-essential cmake ninja-build pkg-config ca-certificates git python3 patchelf \
    gcc-aarch64-linux-gnu g++-aarch64-linux-gnu binutils-aarch64-linux-gnu \
    libopenscenegraph-dev:arm64 libopenal-dev:arm64 libsdl2-dev:arm64 \
    libavcodec-dev:arm64 libavformat-dev:arm64 libavutil-dev:arm64 \
    libswscale-dev:arm64 libswresample-dev:arm64 \
    libboost-filesystem-dev:arm64 libboost-program-options-dev:arm64 \
    libboost-iostreams-dev:arm64 libboost-system-dev:arm64 \
    libluajit-5.1-dev:arm64 libsqlite3-dev:arm64 \
    libyaml-cpp-dev:arm64 liblz4-dev:arm64 libicu-dev:arm64 \
    libgl-dev:arm64 libgles-dev:arm64 libegl-dev:arm64 libfreetype-dev:arm64 \
    libtinyxml-dev:arm64 zlib1g-dev:arm64

cat > /tmp/tc-arm64.cmake <<EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
set(CMAKE_FIND_ROOT_PATH /usr/aarch64-linux-gnu /usr/lib/aarch64-linux-gnu)
set(CMAKE_PREFIX_PATH /usr/lib/aarch64-linux-gnu/cmake)
set(CMAKE_LIBRARY_ARCHITECTURE aarch64-linux-gnu)
set(ENV{PKG_CONFIG_LIBDIR} "/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
EOF

export PKG_CONFIG_LIBDIR="/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig"
OPT_FLAGS="-O3 -mcpu=cortex-a73.cortex-a53 -pipe"

cmake -S /src/openmw -B /tmp/build-openmw -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=/tmp/tc-arm64.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/opt/duosteam/arm64-openmw \
    -DFETCHCONTENT_SOURCE_DIR_BULLET=/src/bullet \
    -DBUILD_OPENMW=ON \
    -DBUILD_OPENCS=OFF \
    -DBUILD_LAUNCHER=OFF \
    -DBUILD_WIZARD=OFF \
    -DBUILD_ESMTOOL=OFF \
    -DBUILD_BSATOOL=OFF \
    -DBUILD_NIFTEST=OFF \
    -DBUILD_MWINIIMPORTER=OFF \
    -DBUILD_ESSIMPORTER=OFF \
    -DBUILD_NAVMESHTOOL=OFF \
    -DBUILD_BULLETOBJECTTOOL=OFF \
    -DBUILD_UNITTESTS=OFF \
    -DBUILD_BENCHMARKS=OFF \
    -DOPENMW_USE_SYSTEM_OSG=ON \
    -DOPENMW_USE_SYSTEM_BULLET=OFF \
    -DOPENMW_USE_SYSTEM_MYGUI=OFF \
    -DOPENMW_USE_SYSTEM_RECASTNAVIGATION=OFF \
    -DOPENMW_USE_SYSTEM_SQLITE3=ON \
    -DOPENMW_USE_SYSTEM_YAML_CPP=ON \
    -DOPENMW_USE_SYSTEM_ICU=ON \
    -DRUN_RESULT_VAR=0 \
    -DRUN_RESULT_VAR__TRYRUN_OUTPUT="" \
    -DCMAKE_C_FLAGS="$OPT_FLAGS" \
    -DCMAKE_CXX_FLAGS="$OPT_FLAGS" \
    -DCMAKE_EXE_LINKER_FLAGS="-Wl,--as-needed -Wl,-rpath,\$ORIGIN:\$ORIGIN/lib"
cmake --build /tmp/build-openmw -j"$(nproc)" --target openmw

cp -f /tmp/build-openmw/openmw /out/openmw
cp -a /tmp/build-openmw/resources /out/resources
cp -f /tmp/build-openmw/defaults.bin /out/defaults.bin 2>/dev/null || true
cp -f /tmp/build-openmw/gamecontrollerdb.txt /out/gamecontrollerdb.txt 2>/dev/null || true
cp -f /tmp/build-openmw/settings-default.cfg /out/settings-default.cfg 2>/dev/null || true
grep -vE "^(data|data-local|config|resources|user-data)=" /src/openmw/files/openmw.cfg > /out/openmw.cfg
echo 'resources="/opt/duosteam/arm64-openmw/resources"' >> /out/openmw.cfg
aarch64-linux-gnu-strip --strip-unneeded /out/openmw
patchelf --set-rpath "\$ORIGIN:\$ORIGIN/lib" /out/openmw
chmod 755 /out/openmw

OSG_PLUG_DIR="$(find /usr/lib/aarch64-linux-gnu -maxdepth 1 -type d -name "osgPlugins-*" | head -n 1 || true)"
if [ -n "$OSG_PLUG_DIR" ]; then
    OSG_PLUG_NAME="$(basename "$OSG_PLUG_DIR")"
    mkdir -p "/out/lib/${OSG_PLUG_NAME}"
    for plug in osgdb_dds.so osgdb_png.so osgdb_jpeg.so osgdb_tga.so osgdb_bmp.so osgdb_freetype.so osgdb_osg.so osgdb_rgb.so osgdb_dae.so osgdb_serializers_osg.so; do
        if [ -f "${OSG_PLUG_DIR}/${plug}" ]; then
            cp -L "${OSG_PLUG_DIR}/${plug}" "/out/lib/${OSG_PLUG_NAME}/${plug}"
            chmod 755 "/out/lib/${OSG_PLUG_NAME}/${plug}"
            patchelf --set-rpath "\$ORIGIN:\$ORIGIN/.." "/out/lib/${OSG_PLUG_NAME}/${plug}"
        fi
    done
fi

python3 - /out/openmw /out/lib <<'\''PYEOF'\''
import glob, os, re, shutil, subprocess, sys
bin_path, libdir = sys.argv[1], sys.argv[2]
os.makedirs(libdir, exist_ok=True)
SEARCH = ["/usr/lib/aarch64-linux-gnu", "/lib/aarch64-linux-gnu"]
SKIP = (
    "ld-linux", "libc.so", "libm.so", "libdl.so", "libpthread.so", "librt.so",
    "libgcc_s.so", "libstdc++.so", "libz.so", "libpng16.so", "libfreetype.so",
    "libharfbuzz.so", "libexpat.so", "libSDL2-2.0.so", "libGL", "libEGL", "libGLES",
    "libwayland", "libdrm", "libX", "libxcb", "libxkbcommon", "libasound", "libpulse",
    "libpipewire", "libdbus", "libudev", "libsystemd", "libglib-2.0", "libgobject-2.0",
    "libgio-2.0", "libgmodule-2.0", "libfontconfig", "libogg.so", "libvorbis",
    "libbz2", "liblzma", "libzstd", "libpcre2", "libbrotli", "libgraphite2",
    "libffi", "libmount", "libblkid", "libselinux", "libcap", "libgomp",
    "libatomic", "libresolv", "libmvec", "libgbm", "libdecor", "libjpeg.so",
    "libssl", "libcrypto", "libgnutls", "libnettle", "libhogweed", "libgmp",
    "libp11-kit", "libtasn1", "libidn2", "libunistring", "libkrb5", "libk5crypto",
    "libcom_err", "libgssapi_krb5", "libkeyutils", "libsqlite3"
)
def needed(path):
    out = subprocess.check_output(["aarch64-linux-gnu-readelf", "-d", path], text=True, stderr=subprocess.DEVNULL)
    return re.findall(r"Shared library: \[([^\]]+)\]", out)
def find_lib(name):
    for d in SEARCH:
        p = os.path.join(d, name)
        if os.path.exists(p):
            return os.path.realpath(p)
    return None
q = list(needed(bin_path))
for plug in glob.glob(os.path.join(libdir, "osgPlugins-*", "*.so")):
    q.extend(needed(plug))
seen = set()
while q:
    lib = q.pop(0)
    if lib in seen: continue
    seen.add(lib)
    if lib.startswith(SKIP): continue
    real = find_lib(lib)
    if not real: continue
    dst = os.path.join(libdir, lib)
    if not os.path.exists(dst):
        shutil.copy2(real, dst)
        os.chmod(dst, 0o755)
        subprocess.run(["patchelf", "--set-rpath", "$ORIGIN", dst], stderr=subprocess.DEVNULL)
        q.extend(needed(dst))
PYEOF
'

    cat > "${out}/runtime-info.json" <<EOF
{
  "runtime": "native-arm64-openmw",
  "openmwVersion": "${OPENMW_VERSION}",
  "upstreamRef": "OpenMW/openmw@${OPENMW_TAG} (${OPENMW_COMMIT})",
  "cpuTuning": "cortex-a73.cortex-a53",
  "arch": "aarch64",
  "binary": "/opt/duosteam/arm64-openmw/openmw",
  "resourcesDir": "/opt/duosteam/arm64-openmw/resources",
  "videoBackend": "sdl2-wayland-opengl",
  "installedAt": "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
}
EOF
    echo "  Staged OpenMW: $(du -sh "$out" | awk '{print $1}')"
    file "${out}/openmw"
}

# ---------------------------------------------------------------------------
# 8. DevilutionX 1.5.5 Native ARM64 Runtime (Diablo 1 / Hellfire, Cortex-A73 tuned)
# ---------------------------------------------------------------------------
build_devilutionx() {
    echo "=== [8/9] Cross-Compiling DevilutionX ${DEVILUTIONX_VERSION} (Cortex-A73 tuned, SDL2 Wayland) ==="
    local tarball="${BUILD_DIR}/${DEVILUTIONX_TARBALL}"
    if [ ! -f "$tarball" ]; then
        curl -fL --retry 3 -o "${tarball}.tmp" "$DEVILUTIONX_URL"
        mv -f "${tarball}.tmp" "$tarball"
    fi
    local src="${BUILD_DIR}/src/devilutionx-${DEVILUTIONX_VERSION}"
    mkdir -p "${BUILD_DIR}/src"
    if [ ! -d "$src" ]; then
        mkdir -p "$src"
        tar -xJf "$tarball" -C "$src" --strip-components=1
    fi

    local out="${STAGE_DIR}/arm64-devilutionx"
    rm -rf "$out"
    mkdir -p "$out/lib" "$out/share/diasurgical/devilutionx"

    docker run --rm \
        -v "${src}:/src/devx:ro" \
        -v "${out}:/out" \
        debian:trixie bash -euo pipefail -c '
export DEBIAN_FRONTEND=noninteractive
dpkg --add-architecture arm64
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    build-essential cmake ninja-build pkg-config ca-certificates python3 patchelf gettext \
    gcc-aarch64-linux-gnu g++-aarch64-linux-gnu binutils-aarch64-linux-gnu \
    libsdl2-dev:arm64 libsdl2-image-dev:arm64 libsodium-dev:arm64 \
    libbz2-dev:arm64 zlib1g-dev:arm64 libpng-dev:arm64

cat > /tmp/tc-arm64.cmake <<EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
set(CMAKE_FIND_ROOT_PATH /usr/aarch64-linux-gnu /usr/lib/aarch64-linux-gnu)
set(CMAKE_PREFIX_PATH /usr/lib/aarch64-linux-gnu/cmake)
set(CMAKE_LIBRARY_ARCHITECTURE aarch64-linux-gnu)
set(ENV{PKG_CONFIG_LIBDIR} "/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
EOF

export PKG_CONFIG_LIBDIR="/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig"
OPT_FLAGS="-O3 -mcpu=cortex-a73.cortex-a53 -pipe"

cmake -S /src/devx -B /tmp/build-devx -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=/tmp/tc-arm64.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DVERSION_NUM=1.5.6 \
    -DBUILD_TESTING=OFF \
    -DDEVILUTIONX_SYSTEM_LIBFMT=OFF \
    -DDEVILUTIONX_SYSTEM_BZIP2=ON \
    -DDEVILUTIONX_SYSTEM_ZLIB=ON \
    -DDEVILUTIONX_SYSTEM_LIBPNG=ON \
    -DDEVILUTIONX_SYSTEM_SDL2=ON \
    -DDEVILUTIONX_SYSTEM_SDL_IMAGE=ON \
    -DDEVILUTIONX_SYSTEM_LIBSODIUM=ON \
    -DPIE=ON \
    -DCMAKE_C_FLAGS="$OPT_FLAGS" \
    -DCMAKE_CXX_FLAGS="$OPT_FLAGS" \
    -DCMAKE_EXE_LINKER_FLAGS="-Wl,--as-needed -Wl,-rpath,\$ORIGIN:\$ORIGIN/lib"
cmake --build /tmp/build-devx -j"$(nproc)"

cp -f /tmp/build-devx/devilutionx /out/devilutionx
MPQ_SRC="$(find /tmp/build-devx /src/devx -name devilutionx.mpq -print -quit)"
cp -f "$MPQ_SRC" /out/devilutionx.mpq
ln -sf ../../../devilutionx.mpq /out/share/diasurgical/devilutionx/devilutionx.mpq
aarch64-linux-gnu-strip --strip-unneeded /out/devilutionx
patchelf --set-rpath "\$ORIGIN:\$ORIGIN/lib" /out/devilutionx
chmod 755 /out/devilutionx

python3 - /out/devilutionx /out/lib <<'\''PYEOF'\''
import os, re, shutil, subprocess, sys
bin_path, libdir = sys.argv[1], sys.argv[2]
os.makedirs(libdir, exist_ok=True)
SEARCH = ["/usr/lib/aarch64-linux-gnu", "/lib/aarch64-linux-gnu"]
SKIP = (
    "ld-linux", "libc.so", "libm.so", "libdl.so", "libpthread.so", "librt.so",
    "libgcc_s.so", "libstdc++.so", "libz.so", "libpng16.so", "libfreetype.so",
    "libharfbuzz.so", "libexpat.so", "libSDL2-2.0.so", "libGL", "libEGL", "libGLES",
    "libwayland", "libdrm", "libX", "libxcb", "libxkbcommon", "libasound", "libpulse",
    "libpipewire", "libdbus", "libudev", "libsystemd", "libglib-2.0", "libgobject-2.0",
    "libfontconfig", "libogg.so", "libvorbis", "libbz2", "liblzma", "libzstd",
    "libpcre2", "libbrotli", "libgraphite2", "libffi", "libmount", "libblkid",
    "libselinux", "libcap", "libgomp", "libatomic", "libresolv", "libmvec", "libgbm", "libdecor"
)
def needed(path):
    out = subprocess.check_output(["aarch64-linux-gnu-readelf", "-d", path], text=True, stderr=subprocess.DEVNULL)
    return re.findall(r"Shared library: \[([^\]]+)\]", out)
def find_lib(name):
    for d in SEARCH:
        p = os.path.join(d, name)
        if os.path.exists(p):
            return os.path.realpath(p)
    return None
seen, q = set(), list(needed(bin_path))
while q:
    lib = q.pop(0)
    if lib in seen: continue
    seen.add(lib)
    if lib.startswith(SKIP): continue
    real = find_lib(lib)
    if not real: continue
    dst = os.path.join(libdir, lib)
    if not os.path.exists(dst):
        shutil.copy2(real, dst)
        os.chmod(dst, 0o755)
        subprocess.run(["patchelf", "--set-rpath", "$ORIGIN", dst], stderr=subprocess.DEVNULL)
        q.extend(needed(dst))
PYEOF
'

    cat > "${out}/runtime-info.json" <<EOF
{
  "runtime": "native-arm64-devilutionx",
  "devilutionxVersion": "${DEVILUTIONX_VERSION}",
  "cpuTuning": "cortex-a73.cortex-a53",
  "arch": "aarch64",
  "binary": "/opt/duosteam/arm64-devilutionx/devilutionx",
  "assetsArchive": "/opt/duosteam/arm64-devilutionx/devilutionx.mpq",
  "videoBackend": "sdl2-wayland",
  "installedAt": "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
}
EOF
    echo "  Staged DevilutionX: $(du -sh "$out" | awk '{print $1}')"
    file "${out}/devilutionx"
}

# ---------------------------------------------------------------------------
# 9. UZDoom 5.0.3 Native ARM64 Runtime (Vulkan + GLES2 + OpenGL + in-tree ZMusic)
#    Replaces stalled GZDoom 4.14.2; provides gzdoom -> uzdoom & arm64-gzdoom compat symlinks.
# ---------------------------------------------------------------------------
build_uzdoom() {
    echo "=== [9/9] Cross-Compiling UZDoom ${UZDOOM_VERSION} (${UZDOOM_COMMIT}, Cortex-A73 LTO, Vulkan + GLES2 + OpenGL + ZMusic) ==="
    local src="${BUILD_DIR}/src/uzdoom-${UZDOOM_VERSION}"
    mkdir -p "${BUILD_DIR}/src"
    if [ ! -d "$src/.git" ]; then
        git clone --depth 1 --branch "$UZDOOM_TAG" "$UZDOOM_REPO" "$src"
    fi

    local out="${STAGE_DIR}/arm64-uzdoom"
    rm -rf "$out"
    mkdir -p "$out/lib"

    docker run --rm \
        -v "${src}:/src/uzdoom:ro" \
        -v "${out}:/out" \
        debian:trixie bash -euo pipefail -c '
export DEBIAN_FRONTEND=noninteractive
dpkg --add-architecture arm64
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    build-essential cmake ninja-build pkg-config ca-certificates git python3 patchelf \
    gcc-aarch64-linux-gnu g++-aarch64-linux-gnu binutils-aarch64-linux-gnu \
    libsdl2-dev:arm64 libopenal-dev:arm64 libvpx-dev:arm64 libwebp-dev:arm64 \
    libbz2-dev:arm64 zlib1g-dev:arm64 libjpeg-dev:arm64 libgl-dev:arm64 \
    libgles-dev:arm64 libegl-dev:arm64 libvulkan-dev:arm64

# Build native host tools (zipdir, lemon, re2c, etc.) first for cross-compilation
cmake -S /src/uzdoom -B /tmp/build-uzdoom-tools -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DTOOLS_ONLY=ON
cmake --build /tmp/build-uzdoom-tools -j"$(nproc)"

cat > /tmp/tc-arm64.cmake <<EOF
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
set(CMAKE_FIND_ROOT_PATH /usr/aarch64-linux-gnu /usr/lib/aarch64-linux-gnu)
set(CMAKE_PREFIX_PATH /usr/lib/aarch64-linux-gnu/cmake)
set(CMAKE_LIBRARY_ARCHITECTURE aarch64-linux-gnu)
set(ENV{PKG_CONFIG_LIBDIR} "/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
EOF

export PKG_CONFIG_LIBDIR="/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig"
OPT_FLAGS="-O3 -mcpu=cortex-a73.cortex-a53 -flto=auto -pipe"

cmake -S /src/uzdoom -B /tmp/build-uzdoom -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=/tmp/tc-arm64.cmake \
    -DIMPORT_EXECUTABLES=/tmp/build-uzdoom-tools/ImportExecutables.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DHAVE_VULKAN=ON \
    -DHAVE_GLES2=ON \
    -DNO_GTK=ON \
    -DFORCE_INTERNAL_ZMUSIC=ON \
    -DCMAKE_C_FLAGS="$OPT_FLAGS" \
    -DCMAKE_CXX_FLAGS="$OPT_FLAGS" \
    -DCMAKE_EXE_LINKER_FLAGS="-flto=auto -Wl,--as-needed -Wl,-rpath,\$ORIGIN:\$ORIGIN/lib"
cmake --build /tmp/build-uzdoom -j"$(nproc)"

cp -f /tmp/build-uzdoom/uzdoom /out/uzdoom
cp -f /tmp/build-uzdoom/*.pk3 /out/
[ -d /tmp/build-uzdoom/soundfonts ] && cp -a /tmp/build-uzdoom/soundfonts /out/soundfonts
[ -d /tmp/build-uzdoom/fm_banks ]   && cp -a /tmp/build-uzdoom/fm_banks /out/fm_banks
aarch64-linux-gnu-strip --strip-unneeded /out/uzdoom
patchelf --set-rpath "\$ORIGIN:\$ORIGIN/lib" /out/uzdoom
chmod 755 /out/uzdoom
ln -sf uzdoom /out/gzdoom

python3 - /out/uzdoom /out/lib <<'\''PYEOF'\''
import os, re, shutil, subprocess, sys
bin_path, libdir = sys.argv[1], sys.argv[2]
os.makedirs(libdir, exist_ok=True)
SEARCH = ["/usr/lib/aarch64-linux-gnu", "/lib/aarch64-linux-gnu"]
SKIP = (
    "ld-linux", "libc.so", "libm.so", "libdl.so", "libpthread.so", "librt.so",
    "libgcc_s.so", "libstdc++.so", "libz.so", "libpng16.so", "libfreetype.so",
    "libharfbuzz.so", "libexpat.so", "libSDL2-2.0.so", "libGL", "libEGL", "libGLES",
    "libwayland", "libdrm", "libX", "libxcb", "libxkbcommon", "libasound", "libpulse",
    "libpipewire", "libdbus", "libudev", "libsystemd", "libglib-2.0", "libgobject-2.0",
    "libfontconfig", "libogg.so", "libvorbis", "libbz2", "liblzma", "libzstd",
    "libpcre2", "libbrotli", "libgraphite2", "libffi", "libmount", "libblkid",
    "libselinux", "libcap", "libgomp", "libatomic", "libresolv", "libmvec", "libgbm", "libdecor"
)
def needed(path):
    out = subprocess.check_output(["aarch64-linux-gnu-readelf", "-d", path], text=True, stderr=subprocess.DEVNULL)
    return re.findall(r"Shared library: \[([^\]]+)\]", out)
def find_lib(name):
    for d in SEARCH:
        p = os.path.join(d, name)
        if os.path.exists(p):
            return os.path.realpath(p)
    return None
q = list(needed(bin_path)) + ["libopenal.so.1", "libvpx.so.9"]
seen = set()
while q:
    lib = q.pop(0)
    if lib in seen: continue
    seen.add(lib)
    if lib.startswith(SKIP): continue
    real = find_lib(lib)
    if not real: continue
    dst = os.path.join(libdir, lib)
    if not os.path.exists(dst):
        shutil.copy2(real, dst)
        os.chmod(dst, 0o755)
        subprocess.run(["patchelf", "--set-rpath", "$ORIGIN", dst], stderr=subprocess.DEVNULL)
        q.extend(needed(dst))
PYEOF
'

    cat > "${out}/runtime-info.json" <<EOF
{
  "runtime": "native-arm64-uzdoom",
  "uzdoomVersion": "${UZDOOM_VERSION}",
  "upstreamRef": "UZDoom/UZDoom@${UZDOOM_TAG} (${UZDOOM_COMMIT})",
  "cpuTuning": "cortex-a73.cortex-a53",
  "arch": "aarch64",
  "binary": "/opt/duosteam/arm64-uzdoom/uzdoom",
  "compatSymlink": "/opt/duosteam/arm64-gzdoom -> /opt/duosteam/arm64-uzdoom",
  "videoBackends": ["vulkan", "gles2", "opengl"],
  "installedAt": "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
}
EOF
    echo "  Staged UZDoom: $(du -sh "$out" | awk '{print $1}')"
    file "${out}/uzdoom"
}

want renpy       && build_renpy
want electron    && build_electron
want hashlink    && build_hashlink
want easyrpg     && build_easyrpg
want scummvm     && build_scummvm
want ags         && build_ags
want openmw      && build_openmw
want devilutionx && build_devilutionx
if want uzdoom || want gzdoom; then build_uzdoom; fi

# ---------------------------------------------------------------------------
# 7. Deploy to 10.55.0.1:/opt/duosteam/ & Verify ldd (ZERO missing libs!)
# ---------------------------------------------------------------------------
if [ "$DO_DEPLOY" = "1" ]; then
    echo "=== Deploying staged Tier 1 ARM64 runtimes to ${DUO_HOST}:/opt/duosteam/ ==="
    SSH_OPTS=(-i "$DUO_SSH_KEY" -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10)

    deploy_one() {
        local name="$1"
        local local_dir="${STAGE_DIR}/${name}"
        [ -d "$local_dir" ] || return 0
        echo "  -> Deploying /opt/duosteam/${name}..."
        ssh "${SSH_OPTS[@]}" "$DUO_HOST" "mkdir -p /opt/duosteam && rm -rf /opt/duosteam/${name}.new && mkdir -p /opt/duosteam/${name}.new"
        tar -C "$local_dir" -cf - . | ssh "${SSH_OPTS[@]}" "$DUO_HOST" "tar -C /opt/duosteam/${name}.new -xf - && rm -rf /opt/duosteam/${name} && mv /opt/duosteam/${name}.new /opt/duosteam/${name} && chown -R root:root /opt/duosteam/${name}"
    }

    want renpy       && deploy_one arm64-renpy
    want electron    && deploy_one arm64-electron
    want hashlink    && deploy_one arm64-hashlink
    want easyrpg     && deploy_one arm64-easyrpg
    want scummvm     && deploy_one arm64-scummvm
    want ags         && deploy_one arm64-ags
    want openmw      && deploy_one arm64-openmw
    want devilutionx && deploy_one arm64-devilutionx
    if want uzdoom || want gzdoom; then
        deploy_one arm64-uzdoom
        ssh "${SSH_OPTS[@]}" "$DUO_HOST" "ln -sfn /opt/duosteam/arm64-uzdoom /opt/duosteam/arm64-gzdoom"
    fi

    echo "=== Verifying ldd & versions on ${DUO_HOST} ==="
    ssh "${SSH_OPTS[@]}" "$DUO_HOST" '
set -euo pipefail
echo "--- Disk sizes ---"
du -sh /opt/duosteam/arm64-renpy /opt/duosteam/arm64-electron /opt/duosteam/arm64-hashlink /opt/duosteam/arm64-easyrpg /opt/duosteam/arm64-scummvm /opt/duosteam/arm64-ags /opt/duosteam/arm64-openmw /opt/duosteam/arm64-devilutionx /opt/duosteam/arm64-uzdoom 2>/dev/null || true

if [ -x /opt/duosteam/arm64-renpy/lib/py3-linux-aarch64/renpy ]; then
    echo "--- RenPy ldd check ---"
    MISSING=$(LD_LIBRARY_PATH=/opt/duosteam/arm64-renpy/lib/py3-linux-aarch64 ldd /opt/duosteam/arm64-renpy/lib/py3-linux-aarch64/renpy /opt/duosteam/arm64-renpy/lib/py3-linux-aarch64/python 2>&1 | grep "not found" || true)
    if [ -n "$MISSING" ]; then echo "RENPY MISSING LIBS:"; echo "$MISSING"; exit 1; fi
    echo "RenPy ldd: OK (0 missing)"
    LD_LIBRARY_PATH=/opt/duosteam/arm64-renpy/lib/py3-linux-aarch64 /opt/duosteam/arm64-renpy/lib/py3-linux-aarch64/python --version
fi

if [ -x /opt/duosteam/arm64-electron/electron ]; then
    echo "--- Electron ldd check ---"
    MISSING=$(LD_LIBRARY_PATH=/opt/duosteam/arm64-electron ldd /opt/duosteam/arm64-electron/electron 2>&1 | grep "not found" || true)
    if [ -n "$MISSING" ]; then echo "ELECTRON MISSING LIBS:"; echo "$MISSING"; exit 1; fi
    echo "Electron ldd: OK (0 missing)"
    /opt/duosteam/arm64-electron/electron --no-sandbox --version || true
fi

if [ -x /opt/duosteam/arm64-hashlink/hl ]; then
    echo "--- HashLink ldd check ---"
    MISSING=$(LD_LIBRARY_PATH=/opt/duosteam/arm64-hashlink ldd /opt/duosteam/arm64-hashlink/hl /opt/duosteam/arm64-hashlink/libhl.so /opt/duosteam/arm64-hashlink/*.hdll /opt/duosteam/arm64-hashlink/libSDL3.so.0 /opt/duosteam/arm64-hashlink/libturbojpeg.so.0 2>&1 | grep "not found" || true)
    if [ -n "$MISSING" ]; then echo "HASHLINK MISSING LIBS:"; echo "$MISSING"; exit 1; fi
    echo "HashLink ldd: OK (0 missing)"
    LD_LIBRARY_PATH=/opt/duosteam/arm64-hashlink /opt/duosteam/arm64-hashlink/hl --version
fi

if [ -x /opt/duosteam/arm64-easyrpg/easyrpg-player ]; then
    echo "--- EasyRPG ldd check ---"
    MISSING=$(LD_LIBRARY_PATH=/opt/duosteam/arm64-easyrpg/lib ldd /opt/duosteam/arm64-easyrpg/easyrpg-player 2>&1 | grep "not found" || true)
    if [ -n "$MISSING" ]; then echo "EASYRPG MISSING LIBS:"; echo "$MISSING"; exit 1; fi
    echo "EasyRPG ldd: OK (0 missing)"
    LD_LIBRARY_PATH=/opt/duosteam/arm64-easyrpg/lib /opt/duosteam/arm64-easyrpg/easyrpg-player --version
fi

if [ -x /opt/duosteam/arm64-scummvm/scummvm ]; then
    echo "--- ScummVM ldd check ---"
    MISSING=$(LD_LIBRARY_PATH=/opt/duosteam/arm64-scummvm/lib ldd /opt/duosteam/arm64-scummvm/scummvm 2>&1 | grep "not found" || true)
    if [ -n "$MISSING" ]; then echo "SCUMMVM MISSING LIBS:"; echo "$MISSING"; exit 1; fi
    echo "ScummVM ldd: OK (0 missing)"
    LD_LIBRARY_PATH=/opt/duosteam/arm64-scummvm/lib /opt/duosteam/arm64-scummvm/scummvm --version
fi

if [ -x /opt/duosteam/arm64-ags/ags ]; then
    echo "--- AGS ldd check ---"
    MISSING=$(LD_LIBRARY_PATH=/opt/duosteam/arm64-ags/lib ldd /opt/duosteam/arm64-ags/ags 2>&1 | grep "not found" || true)
    if [ -n "$MISSING" ]; then echo "AGS MISSING LIBS:"; echo "$MISSING"; exit 1; fi
    echo "AGS ldd: OK (0 missing)"
    LD_LIBRARY_PATH=/opt/duosteam/arm64-ags/lib /opt/duosteam/arm64-ags/ags --version
fi

if [ -x /opt/duosteam/arm64-openmw/openmw ]; then
    echo "--- OpenMW ldd check ---"
    MISSING=$(LD_LIBRARY_PATH=/opt/duosteam/arm64-openmw/lib ldd /opt/duosteam/arm64-openmw/openmw /opt/duosteam/arm64-openmw/lib/osgPlugins-*/*.so 2>&1 | grep "not found" || true)
    if [ -n "$MISSING" ]; then echo "OPENMW MISSING LIBS:"; echo "$MISSING"; exit 1; fi
    echo "OpenMW ldd: OK (0 missing)"
    LD_LIBRARY_PATH=/opt/duosteam/arm64-openmw/lib /opt/duosteam/arm64-openmw/openmw --version
fi

if [ -x /opt/duosteam/arm64-devilutionx/devilutionx ]; then
    echo "--- DevilutionX ldd check ---"
    MISSING=$(LD_LIBRARY_PATH=/opt/duosteam/arm64-devilutionx/lib ldd /opt/duosteam/arm64-devilutionx/devilutionx 2>&1 | grep "not found" || true)
    if [ -n "$MISSING" ]; then echo "DEVILUTIONX MISSING LIBS:"; echo "$MISSING"; exit 1; fi
    echo "DevilutionX ldd: OK (0 missing)"
    LD_LIBRARY_PATH=/opt/duosteam/arm64-devilutionx/lib /opt/duosteam/arm64-devilutionx/devilutionx --version
fi

if [ -x /opt/duosteam/arm64-uzdoom/uzdoom ]; then
    echo "--- UZDoom ldd check ---"
    MISSING=$(LD_LIBRARY_PATH=/opt/duosteam/arm64-uzdoom/lib ldd /opt/duosteam/arm64-uzdoom/uzdoom /opt/duosteam/arm64-uzdoom/lib/*.so* 2>&1 | grep "not found" || true)
    if [ -n "$MISSING" ]; then echo "UZDOOM MISSING LIBS:"; echo "$MISSING"; exit 1; fi
    echo "UZDoom ldd: OK (0 missing)"
    LD_LIBRARY_PATH=/opt/duosteam/arm64-uzdoom/lib /opt/duosteam/arm64-uzdoom/uzdoom -version || true
fi
'
fi
echo "=== DONE ==="
