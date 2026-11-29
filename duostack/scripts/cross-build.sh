#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DUOFIN_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
IMAGE_NAME="${DUOFIN_CROSS_IMAGE:-duofin-cross-trixie}"
BUILD_DIR="$DUOFIN_DIR/build-arm64"

echo "==> Building cross-compile image ($IMAGE_NAME)..."
docker build -t "$IMAGE_NAME" -f "$DUOFIN_DIR/Dockerfile.cross" "$DUOFIN_DIR"

echo "==> Cross-compiling DuoStack (aarch64 Debian 13 trixie)..."
mkdir -p "$BUILD_DIR"
docker run --rm \
    -v "$DUOFIN_DIR:/src" \
    "$IMAGE_NAME" \
    bash -lc '
        set -euo pipefail
        cmake -S /src -B /src/build-arm64 -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE=/src/cmake/toolchain-aarch64-debian.cmake \
            -DCMAKE_BUILD_TYPE=Release
        cmake --build /src/build-arm64 -j"$(nproc)" --target \
            duofin duofin-selftest \
            duobooks duobooks-selftest \
            duomanga duomanga-selftest \
            duoread duoread-selftest \
            duotube duotube-selftest \
            duospot duospot-selftest \
            duosetup duosetup-selftest
        aarch64-linux-gnu-strip -s \
            /src/build-arm64/duofin \
            /src/build-arm64/apps/duobooks/duobooks \
            /src/build-arm64/apps/duomanga/duomanga \
            /src/build-arm64/apps/duoread/duoread \
            /src/build-arm64/apps/duotube/duotube \
            /src/build-arm64/apps/duospot/duospot \
            /src/build-arm64/apps/duosetup/duosetup
        file /src/build-arm64/duofin /src/build-arm64/duofin-selftest \
             /src/build-arm64/apps/duobooks/duobooks /src/build-arm64/apps/duobooks/duobooks-selftest \
             /src/build-arm64/apps/duomanga/duomanga /src/build-arm64/apps/duomanga/duomanga-selftest \
             /src/build-arm64/apps/duoread/duoread /src/build-arm64/apps/duoread/duoread-selftest \
             /src/build-arm64/apps/duotube/duotube /src/build-arm64/apps/duotube/duotube-selftest \
             /src/build-arm64/apps/duospot/duospot /src/build-arm64/apps/duospot/duospot-selftest \
             /src/build-arm64/apps/duosetup/duosetup /src/build-arm64/apps/duosetup/duosetup-selftest
        ls -lh /src/build-arm64/duofin /src/build-arm64/duofin-selftest \
               /src/build-arm64/apps/duobooks/duobooks /src/build-arm64/apps/duobooks/duobooks-selftest \
               /src/build-arm64/apps/duomanga/duomanga /src/build-arm64/apps/duomanga/duomanga-selftest \
               /src/build-arm64/apps/duoread/duoread /src/build-arm64/apps/duoread/duoread-selftest \
               /src/build-arm64/apps/duotube/duotube /src/build-arm64/apps/duotube/duotube-selftest \
               /src/build-arm64/apps/duospot/duospot /src/build-arm64/apps/duospot/duospot-selftest \
               /src/build-arm64/apps/duosetup/duosetup /src/build-arm64/apps/duosetup/duosetup-selftest
    '
