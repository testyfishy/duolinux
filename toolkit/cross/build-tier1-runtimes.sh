#!/usr/bin/env bash
# toolkit/cross/build-tier1-runtimes.sh
# Reproducible builder/installer for DuoSteam Tier 1 Native ARM64 Runtimes:
#   1. /opt/duosteam/arm64-renpy/    (Ren'Py 8.6.2 official ARM64 Python 3.12 + SDL2 + GL/GLES2)
#   2. /opt/duosteam/arm64-electron/ (Electron v35.7.5 official linux-arm64 Ozone Wayland)
#   3. /opt/duosteam/arm64-hashlink/ (HashLink 1.16+ AArch64 IR-JIT VM + standard HDLLs, Cortex-A73 tuned)
#
# Usage (from WSL root):
#   bash toolkit/cross/build-tier1-runtimes.sh [--stage-only] [--deploy] [--only renpy|electron|hashlink]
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

HASHLINK_REPO="https://github.com/bmdhacks/hashlink.git"
HASHLINK_BRANCH="aarch64-ir"
HASHLINK_COMMIT="36847555a56ed65a04f33c317f5d7587391795e7"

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
  "hashlinkBaseVersion": "1.16",
  "upstreamRef": "HaxeFoundation/hashlink PR #932 (bmdhacks/hashlink@${actual_commit})",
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

want renpy    && build_renpy
want electron && build_electron
want hashlink && build_hashlink

# ---------------------------------------------------------------------------
# 4. Deploy to 10.55.0.1:/opt/duosteam/ & Verify ldd (ZERO missing libs!)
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

    want renpy    && deploy_one arm64-renpy
    want electron && deploy_one arm64-electron
    want hashlink && deploy_one arm64-hashlink

    echo "=== Verifying ldd & versions on ${DUO_HOST} ==="
    ssh "${SSH_OPTS[@]}" "$DUO_HOST" '
set -euo pipefail
echo "--- Disk sizes ---"
du -sh /opt/duosteam/arm64-renpy /opt/duosteam/arm64-electron /opt/duosteam/arm64-hashlink 2>/dev/null || true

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
'
fi
echo "=== DONE ==="
