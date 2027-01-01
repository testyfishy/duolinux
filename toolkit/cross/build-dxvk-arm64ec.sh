#!/bin/bash
# Cross-build, validate, atomically deploy, and roll back native ARM64EC PE DLLs
# for DXVK (d3d8, d3d9, d3d10core, d3d11, dxgi) and vkd3d-proton (d3d12, d3d12core)
# tuned for Retroid Pocket Duo Lite (SM6125, Cortex-A73 ARMv8.0-A).
#
# Usage:
#   bash toolkit/cross/build-dxvk-arm64ec.sh [--dxvk-ref v3.2.1] [--vkd3d-ref v3.2] [--cpu cortex-a73]
#   bash toolkit/cross/build-dxvk-arm64ec.sh --validate-only
#   bash toolkit/cross/build-dxvk-arm64ec.sh --deploy [--host root@10.55.0.1] [--key /root/.ssh/duo_key]
#   bash toolkit/cross/build-dxvk-arm64ec.sh --rollback [--host root@10.55.0.1] [--key /root/.ssh/duo_key]
#   bash toolkit/cross/build-dxvk-arm64ec.sh --status [--host root@10.55.0.1] [--key /root/.ssh/duo_key]
#
# Notes:
#   - Uses official mstorsjo/llvm-mingw (LLVM 23.1.7+ UCRT) arm64ec-w64-mingw32
#     toolchain so 64-bit x86-64 Windows games call straight into native ARM64
#     D3D8/D3D9/D3D10/D3D11/DXGI/D3D12->Vulkan translators at 0% FEX overhead.
#   - Deploy preserves original /opt/duosteam/dxvk-2.7.1/arm64ec/ in
#     /opt/duosteam/dxvk-2.7.1/arm64ec.bak-orig/ (never overwritten if present)
#     and installs vkd3d-proton into /opt/duosteam/vkd3d-proton/arm64ec/.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
DXVK_REF="${DXVK_REF:-v3.2.1}"
VKD3D_REF="${VKD3D_REF:-v3.2}"
TUNE_CPU="${DXVK_TUNE_CPU:-cortex-a73}"
WORK_DIR="${DXVK_WORK_DIR:-/root/duo-build/dxvk-arm64ec-build}"
OUT_DIR="${DXVK_OUT_DIR:-$WORK_DIR/out}"
LLVM_MINGW_DIR="${LLVM_MINGW_DIR:-}"
LLVM_MINGW_RELEASE="${LLVM_MINGW_RELEASE:-20261202}"
LLVM_MINGW_TARBALL="llvm-mingw-${LLVM_MINGW_RELEASE}-ucrt-ubuntu-22.04-x86_64.tar.xz"
LLVM_MINGW_URL="https://github.com/mstorsjo/llvm-mingw/releases/download/${LLVM_MINGW_RELEASE}/${LLVM_MINGW_TARBALL}"

HOST="${DUO_HOST:-root@10.55.0.1}"
SSH_KEY="${DUO_KEY:-}"
MODE="build"
BUILD_DXVK="1"
BUILD_VKD3D="1"
DEPLOY_DXVK="1"
DEPLOY_VKD3D="1"

DXVK_VER="${DXVK_REF#v}"
TARGET_DXVK_DIR="/opt/duosteam/dxvk-${DXVK_VER}/arm64ec"
BACKUP_DXVK_DIR="/opt/duosteam/dxvk-${DXVK_VER}/arm64ec.bak-orig"
TARGET_DXVK_X32_DIR="/opt/duosteam/dxvk-${DXVK_VER}/x32"
BACKUP_DXVK_X32_DIR="/opt/duosteam/dxvk-${DXVK_VER}/x32.bak-orig"
TARGET_VKD3D_DIR="/opt/duosteam/vkd3d-proton/arm64ec"
TARGET_VKD3D_X32_DIR="/opt/duosteam/vkd3d-proton/x32"

while [ $# -gt 0 ]; do
    case "$1" in
        --dxvk-ref)
            DXVK_REF="$2"
            DXVK_VER="${DXVK_REF#v}"
            TARGET_DXVK_DIR="/opt/duosteam/dxvk-${DXVK_VER}/arm64ec"
            BACKUP_DXVK_DIR="/opt/duosteam/dxvk-${DXVK_VER}/arm64ec.bak-orig"
            TARGET_DXVK_X32_DIR="/opt/duosteam/dxvk-${DXVK_VER}/x32"
            BACKUP_DXVK_X32_DIR="/opt/duosteam/dxvk-${DXVK_VER}/x32.bak-orig"
            shift 2 ;;
        --vkd3d-ref)    VKD3D_REF="$2"; shift 2 ;;
        --cpu)          TUNE_CPU="$2"; shift 2 ;;
        --work-dir)     WORK_DIR="$2"; OUT_DIR="$WORK_DIR/out"; shift 2 ;;
        --out-dir)      OUT_DIR="$2"; shift 2 ;;
        --llvm-mingw)   LLVM_MINGW_DIR="$2"; shift 2 ;;
        --dxvk-only)    BUILD_VKD3D="0"; DEPLOY_VKD3D="0"; shift ;;
        --vkd3d-only)   BUILD_DXVK="0"; DEPLOY_DXVK="0"; shift ;;
        --host)         HOST="$2"; shift 2 ;;
        --key)          SSH_KEY="$2"; shift 2 ;;
        --deploy)       MODE="deploy"; shift ;;
        --rollback)     MODE="rollback"; shift ;;
        --status)       MODE="status"; shift ;;
        --validate-only) MODE="validate"; shift ;;
        -h|--help)      sed -n '2,22p' "$0"; exit 0 ;;
        *)              echo "ERROR: unknown argument: $1" >&2; exit 2 ;;
    esac
done

resolve_ssh_key() {
    if [ -n "$SSH_KEY" ]; then
        return 0
    fi
    for cand in /root/.ssh/duo_key "$HOME/.ssh/duo_key" "$HOME/.ssh/duo_ssh_key"; do
        if [ -f "$cand" ]; then
            SSH_KEY="$cand"
            return 0
        fi
    done
    echo "ERROR: SSH key not found (pass --key PATH)" >&2
    exit 1
}

ssh_cmd() {
    resolve_ssh_key
    ssh -i "$SSH_KEY" -o BatchMode=yes -o ConnectTimeout=10 "$HOST" "$@"
}

scp_cmd() {
    resolve_ssh_key
    scp -i "$SSH_KEY" -o BatchMode=yes -o ConnectTimeout=10 "$@"
}

resolve_llvm_mingw() {
    if [ -n "$LLVM_MINGW_DIR" ] && [ -x "$LLVM_MINGW_DIR/bin/arm64ec-w64-mingw32-clang++" ]; then
        return 0
    fi
    for cand in \
        "/root/fex2612_build/llvm-mingw" \
        "/root/fex2611_build/llvm-mingw" \
        "$WORK_DIR/llvm-mingw" \
        "/opt/llvm-mingw" \
        "$HOME/llvm-mingw"; do
        if [ -x "$cand/bin/arm64ec-w64-mingw32-clang++" ]; then
            LLVM_MINGW_DIR="$cand"
            return 0
        fi
    done

    echo "=== Downloading official llvm-mingw ${LLVM_MINGW_RELEASE} (UCRT) ==="
    mkdir -p "$WORK_DIR"
    local tmp_tar="$WORK_DIR/${LLVM_MINGW_TARBALL}.part"
    curl -fSL -o "$tmp_tar" "$LLVM_MINGW_URL"
    mv -f "$tmp_tar" "$WORK_DIR/${LLVM_MINGW_TARBALL}"
    rm -rf "$WORK_DIR/llvm-mingw"
    mkdir -p "$WORK_DIR/llvm-mingw"
    tar -xf "$WORK_DIR/${LLVM_MINGW_TARBALL}" --strip-components=1 -C "$WORK_DIR/llvm-mingw"
    LLVM_MINGW_DIR="$WORK_DIR/llvm-mingw"
}

write_cross_file() {
    local out_file="$1"
    local llvm_bin="$LLVM_MINGW_DIR/bin"
    # Note: ARM64EC PE DLLs compile native ARM64 instructions with x86-64 ABI thunks
    # (Machine=AMD64 + CHPE ARM64EC metadata). -mcpu=cortex-a73 schedules for SM6125 BIG cores.
    cat > "$out_file" <<EOF
[binaries]
c = '$llvm_bin/arm64ec-w64-mingw32-clang'
cpp = '$llvm_bin/arm64ec-w64-mingw32-clang++'
ar = '$llvm_bin/arm64ec-w64-mingw32-ar'
strip = '$llvm_bin/arm64ec-w64-mingw32-strip'
windres = '$llvm_bin/arm64ec-w64-mingw32-windres'
widl = '$llvm_bin/arm64ec-w64-mingw32-widl'
widl-mingw-tools-fallback = '$llvm_bin/arm64ec-w64-mingw32-widl'
dlltool = '$llvm_bin/arm64ec-w64-mingw32-dlltool'

[built-in options]
c_args = ['-O3', '-mcpu=${TUNE_CPU}', '-ffunction-sections', '-fdata-sections', '-Wno-unused-command-line-argument']
cpp_args = ['-O3', '-mcpu=${TUNE_CPU}', '-ffunction-sections', '-fdata-sections', '-Wno-unused-command-line-argument']
c_link_args = ['-static-libgcc', '-Wl,--gc-sections', '-Wl,--icf=safe', '-Wl,--file-alignment=4096']
cpp_link_args = ['-static-libgcc', '-static-libstdc++', '-Wl,--gc-sections', '-Wl,--icf=safe', '-Wl,--file-alignment=4096']

[properties]
needs_exe_wrapper = true

[host_machine]
system = 'windows'
cpu_family = 'aarch64'
cpu = 'arm64ec'
endian = 'little'
EOF
}

write_cross_file_x32() {
    local out_file="$1"
    local llvm_bin="$LLVM_MINGW_DIR/bin"
    cat > "$out_file" <<EOF
[binaries]
c = '$llvm_bin/i686-w64-mingw32-clang'
cpp = '$llvm_bin/i686-w64-mingw32-clang++'
ar = '$llvm_bin/i686-w64-mingw32-ar'
strip = '$llvm_bin/i686-w64-mingw32-strip'
windres = '$llvm_bin/i686-w64-mingw32-windres'
widl = '$llvm_bin/i686-w64-mingw32-widl'
widl-mingw-tools-fallback = '$llvm_bin/i686-w64-mingw32-widl'
dlltool = '$llvm_bin/i686-w64-mingw32-dlltool'

[built-in options]
c_args = ['-O2', '-msse2', '-mfpmath=sse', '-ffunction-sections', '-fdata-sections', '-Wno-unused-command-line-argument']
cpp_args = ['-O2', '-msse2', '-mfpmath=sse', '-ffunction-sections', '-fdata-sections', '-Wno-unused-command-line-argument']
c_link_args = ['-static-libgcc', '-Wl,--gc-sections']
cpp_link_args = ['-static-libgcc', '-static-libstdc++', '-Wl,--gc-sections']

[properties]
needs_exe_wrapper = true

[host_machine]
system = 'windows'
cpu_family = 'x86'
cpu = 'i686'
endian = 'little'
EOF
}

validate_pe_x32() {
    local dll="$1"
    local min_bytes="$2"
    if [ ! -f "$dll" ]; then
        echo "FAIL: missing x32 DLL: $dll" >&2
        exit 1
    fi
    local sz
    sz="$(stat -c %s "$dll")"
    if [ "$sz" -lt "$min_bytes" ]; then
        echo "FAIL: x32 DLL too small ($sz < $min_bytes): $dll" >&2
        exit 1
    fi
    local finfo
    finfo="$(file "$dll")"
    echo "  $finfo ($sz bytes)"
    echo "$finfo" | grep -q "PE32 executable.*DLL.*Intel" || { echo "FAIL: not a PE32 x86 DLL: $dll" >&2; exit 1; }
}

validate_pe_arm64ec() {
    local dll="$1"
    local min_bytes="$2"
    if [ ! -f "$dll" ]; then
        echo "FAIL: missing DLL: $dll" >&2
        exit 1
    fi
    local sz
    sz="$(stat -c %s "$dll")"
    if [ "$sz" -lt "$min_bytes" ]; then
        echo "FAIL: DLL too small ($sz < $min_bytes): $dll" >&2
        exit 1
    fi
    local finfo
    finfo="$(file "$dll")"
    echo "  $finfo ($sz bytes)"
    echo "$finfo" | grep -q "PE32+ executable.*DLL" || { echo "FAIL: not a PE32+ DLL: $dll" >&2; exit 1; }

    # Verify CHPE / ARM64EC hybrid metadata directory is present and non-zero
    local readobj=""
    if [ -n "$LLVM_MINGW_DIR" ] && [ -x "$LLVM_MINGW_DIR/bin/llvm-readobj" ]; then
        readobj="$LLVM_MINGW_DIR/bin/llvm-readobj"
    elif command -v llvm-readobj >/dev/null 2>&1; then
        readobj="$(command -v llvm-readobj)"
    fi
    if [ -n "$readobj" ]; then
        local lc
        lc="$("$readobj" --coff-load-config "$dll" 2>&1 || true)"
        if ! printf '%s\n' "$lc" | grep -qE 'CHPEMetadataPointer:\s*0x[1-9a-fA-F]'; then
            echo "FAIL: $dll lacks non-zero CHPEMetadataPointer (not a real ARM64EC DLL!)" >&2
            printf '%s\n' "$lc" | grep -E 'CHPE|Hybrid|Machine' || true
            exit 1
        fi
    fi
}

validate_outputs() {
    resolve_llvm_mingw
    echo "=== Validating built ARM64EC & x32 PE DLLs ==="
    if [ "$BUILD_DXVK" = "1" ]; then
        for f in d3d8.dll d3d9.dll d3d10core.dll d3d11.dll dxgi.dll; do
            validate_pe_arm64ec "$OUT_DIR/dxvk-arm64ec/$f" 100000
        done
        if [ -d "$OUT_DIR/dxvk-x32" ]; then
            for f in d3d8.dll d3d9.dll d3d10core.dll d3d11.dll dxgi.dll; do
                validate_pe_x32 "$OUT_DIR/dxvk-x32/$f" 100000
            done
        fi
    fi
    if [ "$BUILD_VKD3D" = "1" ]; then
        for f in d3d12.dll d3d12core.dll; do
            validate_pe_arm64ec "$OUT_DIR/vkd3d-proton-arm64ec/$f" 50000
        done
        if [ -d "$OUT_DIR/vkd3d-proton-x32" ]; then
            for f in d3d12.dll d3d12core.dll; do
                validate_pe_x32 "$OUT_DIR/vkd3d-proton-x32/$f" 50000
            done
        fi
    fi
    echo "=== SHA-256 checksums ==="
    sha256sum "$OUT_DIR"/dxvk-arm64ec/*.dll "$OUT_DIR"/dxvk-x32/*.dll "$OUT_DIR"/vkd3d-proton-arm64ec/*.dll "$OUT_DIR"/vkd3d-proton-x32/*.dll 2>/dev/null || true
    echo "PASS: all DXVK/vkd3d PE DLLs validated"
}

build_all() {
    for tool in meson ninja git glslangValidator; do
        command -v "$tool" >/dev/null 2>&1 || {
            echo "ERROR: missing required build tool '$tool'" >&2
            exit 1
        }
    done
    resolve_llvm_mingw
    export PATH="$LLVM_MINGW_DIR/bin:$PATH"
    echo "=== Toolchain: $(arm64ec-w64-mingw32-clang++ --version | head -n 1) ==="

    mkdir -p "$WORK_DIR" "$OUT_DIR/dxvk-arm64ec" "$OUT_DIR/dxvk-x32" "$OUT_DIR/vkd3d-proton-arm64ec" "$OUT_DIR/vkd3d-proton-x32"
    local cross_file="$WORK_DIR/meson-arm64ec-${TUNE_CPU}.txt"
    local cross_file_x32="$WORK_DIR/meson-x32-i686.txt"
    write_cross_file "$cross_file"
    write_cross_file_x32 "$cross_file_x32"

    if [ "$BUILD_DXVK" = "1" ]; then
        local dxvk_src="$WORK_DIR/dxvk"
        if [ ! -d "$dxvk_src/.git" ]; then
            echo "=== Cloning doitsujin/dxvk (${DXVK_REF}) ==="
            git clone --depth 1 --branch "$DXVK_REF" --recurse-submodules --shallow-submodules \
                https://github.com/doitsujin/dxvk.git "$dxvk_src"
        fi
        # Ensure nested submodules (e.g. dxbc-spirv/subprojects/spirv_headers in v3.2.1+) are present
        (cd "$dxvk_src" && git submodule update --init --recursive --depth 1)
        # Apply versioned DuoLinux patch series (patches/dxvk-<ver>/ if present, else legacy patches/dxvk/):
        if [ -d "$REPO/patches/dxvk-${DXVK_VER}" ]; then
            echo "=== Applying DuoLinux DXVK ${DXVK_VER} patch series ==="
            for dp in "$REPO"/patches/dxvk-"${DXVK_VER}"/*.patch; do
                [ -f "$dp" ] || continue
                if (cd "$dxvk_src" && git apply --check "$dp" >/dev/null 2>&1); then
                    echo "Applying $(basename "$dp")..."
                    (cd "$dxvk_src" && git apply "$dp")
                fi
            done
        else
            local p1="$REPO/patches/dxvk/0001-util-env-dynamic-buffer-fix-260-char-truncation.patch"
            if [ -f "$p1" ] && grep -q 'result.resize(MAX_PATH + 1)' "$dxvk_src/src/util/util_env.cpp"; then
                echo "Applying $(basename "$p1")..."
                (cd "$dxvk_src" && patch -p1 < "$p1")
            fi
            local p2="$REPO/patches/dxvk/0002-d3d11-non-coherent-host-cached-staging-textures.patch"
            if [ -f "$p2" ] && ! grep -q 'hasNonCoherentCachedOnly' "$dxvk_src/src/dxvk/dxvk_memory.h"; then
                echo "Applying $(basename "$p2")..."
                (cd "$dxvk_src" && patch -p1 < "$p2")
            fi
            local p3="$REPO/patches/dxvk/0003-d3d11-staging-readonly-image-mirror-elision.patch"
            if [ -f "$p3" ] && ! grep -q 'MirrorElideEnabled' "$dxvk_src/src/d3d11/d3d11_texture.h"; then
                echo "Applying $(basename "$p3")..."
                (cd "$dxvk_src" && patch -p1 < "$p3")
            fi
            local p4="$REPO/patches/dxvk/0004-d3d9-xwayland-fullscreen-scale.patch"
            if [ -f "$p4" ] && ! grep -q 'getDuoD3D9MaxHeight' "$dxvk_src/src/d3d9/d3d9_adapter.cpp"; then
                echo "Applying $(basename "$p4")..."
                (cd "$dxvk_src" && patch -p1 < "$p4")
            fi
            local p5="$REPO/patches/dxvk/0005-d3d11-ubwc-typeless-and-sdr-rt.patch"
            if [ -f "$p5" ] && ! grep -q 'DuoUbwcTypelessEnabled' "$dxvk_src/src/d3d11/d3d11_texture.cpp"; then
                echo "Applying $(basename "$p5")..."
                (cd "$dxvk_src" && patch -p1 < "$p5")
            fi
            local p6="$REPO/patches/dxvk/0006-dxgi-xwayland-fullscreen-scale.patch"
            if [ -f "$p6" ] && ! grep -q 'getDuoDxgiMaxHeight' "$dxvk_src/src/dxgi/dxgi_output.cpp"; then
                echo "Applying $(basename "$p6")..."
                (cd "$dxvk_src" && patch -p1 < "$p6")
            fi
            local p8="$REPO/patches/dxvk/0008-d3d11-adaptive-drs-gpu-feedback.patch"
            if [ -f "$p8" ] && [ ! -f "$dxvk_src/src/d3d11/d3d11_duo_drs.h" ]; then
                echo "Applying $(basename "$p8")..."
                (cd "$dxvk_src" && patch -p1 < "$p8")
            fi
            local p9="$REPO/patches/dxvk/0009-d3d11-pass-profiler-and-a610-opt.patch"
            if [ -f "$p9" ] && [ ! -f "$dxvk_src/src/dxvk/dxvk_duo_pass_profiler.h" ]; then
                echo "Applying $(basename "$p9")..."
                (cd "$dxvk_src" && patch -p1 < "$p9")
            fi
        fi
        # LLVM 23 libc++ compatibility fixes:
        # 1) tightened transitive <algorithm> includes (std::transform)
        if ! grep -q '#include <algorithm>' "$dxvk_src/src/util/config/config.cpp"; then
            sed -i '1i #include <algorithm>' "$dxvk_src/src/util/config/config.cpp"
        fi
        # 2) std::piecewise_construct with empty std::tuple() triggers libc++ 23 __try_key_extraction OOB tuple_element<0>
        if grep -q 'std::tuple(),' "$dxvk_src/src/dxvk/dxvk_pipemanager.cpp"; then
            sed -i 's/std::tuple(),/std::tuple(key),/g' "$dxvk_src/src/dxvk/dxvk_pipemanager.cpp"
        fi
        local dxvk_build="$WORK_DIR/build-dxvk-arm64ec-${TUNE_CPU}"
        local dxvk_stage="$WORK_DIR/stage-dxvk-arm64ec"
        rm -rf "$dxvk_build" "$dxvk_stage"
        echo "=== Building DXVK ${DXVK_REF} ARM64EC (-O3 -mcpu=${TUNE_CPU}) ==="
        meson setup "$dxvk_build" "$dxvk_src" \
            --cross-file "$cross_file" \
            --buildtype=release \
            --prefix="$dxvk_stage" \
            --bindir=bin \
            --libdir=lib \
            --strip \
            -Denable_d3d8=true \
            -Denable_d3d9=true \
            -Denable_d3d10=true \
            -Denable_d3d11=true \
            -Denable_dxgi=true \
            -Db_ndebug=if-release
        ninja -C "$dxvk_build" -j"${JOBS:-$(nproc)}" install
        for f in d3d8.dll d3d9.dll d3d10core.dll d3d11.dll dxgi.dll; do
            cp -f "$dxvk_stage/bin/$f" "$OUT_DIR/dxvk-arm64ec/$f"
        done

        local dxvk_x32_build="$WORK_DIR/build-dxvk-x32-i686"
        local dxvk_x32_stage="$WORK_DIR/stage-dxvk-x32"
        rm -rf "$dxvk_x32_build" "$dxvk_x32_stage"
        echo "=== Building DXVK ${DXVK_REF} x32 (-O2 -msse2 -mfpmath=sse) ==="
        meson setup "$dxvk_x32_build" "$dxvk_src" \
            --cross-file "$cross_file_x32" \
            --buildtype=release \
            --prefix="$dxvk_x32_stage" \
            --bindir=bin \
            --libdir=lib \
            --strip \
            -Denable_d3d8=true \
            -Denable_d3d9=true \
            -Denable_d3d10=true \
            -Denable_d3d11=true \
            -Denable_dxgi=true \
            -Db_ndebug=if-release
        ninja -C "$dxvk_x32_build" -j"${JOBS:-$(nproc)}" install
        for f in d3d8.dll d3d9.dll d3d10core.dll d3d11.dll dxgi.dll; do
            cp -f "$dxvk_x32_stage/bin/$f" "$OUT_DIR/dxvk-x32/$f"
        done
    fi

    if [ "$BUILD_VKD3D" = "1" ]; then
        local vkd3d_src="$WORK_DIR/vkd3d-proton"
        if [ ! -d "$vkd3d_src/.git" ]; then
            echo "=== Cloning HansKristian-Work/vkd3d-proton (${VKD3D_REF}) ==="
            git clone --depth 1 --branch "$VKD3D_REF" --recurse-submodules --shallow-submodules \
                https://github.com/HansKristian-Work/vkd3d-proton.git "$vkd3d_src"
        fi
        # Apply DuoLinux vkd3d-proton patches idempotently (e.g. non-coherent HOST_CACHED WRITE_BACK):
        if [ -d "$REPO/patches/vkd3d-proton" ]; then
            for vp in "$REPO"/patches/vkd3d-proton/*.patch; do
                [ -f "$vp" ] || continue
                if (cd "$vkd3d_src" && git apply --check "$vp" >/dev/null 2>&1); then
                    echo "Applying $(basename "$vp")..."
                    (cd "$vkd3d_src" && git apply "$vp")
                fi
            done
        fi
        # LLVM 23 libc++ tightened transitive <exception> includes (std::terminate)
        if [ -f "$vkd3d_src/subprojects/dxil-spirv/scratch_pool.hpp" ] && \
           ! grep -q '#include <exception>' "$vkd3d_src/subprojects/dxil-spirv/scratch_pool.hpp"; then
            sed -i '1i #include <exception>' "$vkd3d_src/subprojects/dxil-spirv/scratch_pool.hpp"
        fi
        local vkd3d_build="$WORK_DIR/build-vkd3d-arm64ec-${TUNE_CPU}"
        local vkd3d_stage="$WORK_DIR/stage-vkd3d-arm64ec"
        rm -rf "$vkd3d_build" "$vkd3d_stage"
        echo "=== Building vkd3d-proton ${VKD3D_REF} ARM64EC (-O3 -mcpu=${TUNE_CPU}) ==="
        meson setup "$vkd3d_build" "$vkd3d_src" \
            --cross-file "$cross_file" \
            --buildtype=release \
            --prefix="$vkd3d_stage" \
            --bindir=bin \
            --libdir=lib \
            --strip \
            -Denable_tests=false \
            -Denable_extras=false \
            -Denable_renderdoc=false \
            -Denable_profiling=false \
            -Db_ndebug=if-release
        ninja -C "$vkd3d_build" -j"${JOBS:-$(nproc)}" install
        for f in d3d12.dll d3d12core.dll; do
            if [ -f "$vkd3d_stage/bin/$f" ]; then
                cp -f "$vkd3d_stage/bin/$f" "$OUT_DIR/vkd3d-proton-arm64ec/$f"
            else
                find "$vkd3d_build" -name "$f" -exec cp -f {} "$OUT_DIR/vkd3d-proton-arm64ec/$f" \;
            fi
        done

        local vkd3d_x32_build="$WORK_DIR/build-vkd3d-x32-i686"
        local vkd3d_x32_stage="$WORK_DIR/stage-vkd3d-x32"
        rm -rf "$vkd3d_x32_build" "$vkd3d_x32_stage"
        echo "=== Building vkd3d-proton ${VKD3D_REF} x32 (-O2 -msse2 -mfpmath=sse) ==="
        meson setup "$vkd3d_x32_build" "$vkd3d_src" \
            --cross-file "$cross_file_x32" \
            --buildtype=release \
            --prefix="$vkd3d_x32_stage" \
            --bindir=bin \
            --libdir=lib \
            --strip \
            -Denable_tests=false \
            -Denable_extras=false \
            -Denable_renderdoc=false \
            -Denable_profiling=false \
            -Db_ndebug=if-release
        ninja -C "$vkd3d_x32_build" -j"${JOBS:-$(nproc)}" install
        for f in d3d12.dll d3d12core.dll; do
            if [ -f "$vkd3d_x32_stage/bin/$f" ]; then
                cp -f "$vkd3d_x32_stage/bin/$f" "$OUT_DIR/vkd3d-proton-x32/$f"
            else
                find "$vkd3d_x32_build" -name "$f" -exec cp -f {} "$OUT_DIR/vkd3d-proton-x32/$f" \;
            fi
        done
    fi

    cat > "$OUT_DIR/BUILD_INFO.txt" <<EOF
dxvk_ref=${DXVK_REF}
vkd3d_ref=${VKD3D_REF}
tune_cpu=${TUNE_CPU}
compiler=$(arm64ec-w64-mingw32-clang++ --version | head -n 1)
built_utc=$(date -u +%Y-%m-%dT%H:%M:%SZ)
EOF

    validate_outputs
}

deploy_all() {
    validate_outputs
    if [ "$DEPLOY_DXVK" = "1" ]; then
        echo "=== Backing up & deploying DXVK ARM64EC + x32 to ${HOST} ==="
        ssh_cmd bash -s <<REMOTE
set -euo pipefail
mkdir -p "${TARGET_DXVK_DIR}" "${TARGET_DXVK_X32_DIR}"
if [ ! -d "${BACKUP_DXVK_DIR}" ] && [ -d "${TARGET_DXVK_DIR}" ] && [ -n "\$(ls -A "${TARGET_DXVK_DIR}" 2>/dev/null || true)" ]; then
    cp -a "${TARGET_DXVK_DIR}" "${BACKUP_DXVK_DIR}"
fi
if [ ! -d "${BACKUP_DXVK_X32_DIR}" ] && [ -d "${TARGET_DXVK_X32_DIR}" ] && [ -n "\$(ls -A "${TARGET_DXVK_X32_DIR}" 2>/dev/null || true)" ]; then
    cp -a "${TARGET_DXVK_X32_DIR}" "${BACKUP_DXVK_X32_DIR}"
fi
REMOTE
        for f in d3d8.dll d3d9.dll d3d10core.dll d3d11.dll dxgi.dll; do
            local sha
            sha="$(sha256sum "$OUT_DIR/dxvk-arm64ec/$f" | awk '{print $1}')"
            scp_cmd "$OUT_DIR/dxvk-arm64ec/$f" "${HOST}:${TARGET_DXVK_DIR}/${f}.new"
            ssh_cmd "echo '${sha}  ${TARGET_DXVK_DIR}/${f}.new' | sha256sum -c - && chmod 0755 '${TARGET_DXVK_DIR}/${f}.new' && mv -f '${TARGET_DXVK_DIR}/${f}.new' '${TARGET_DXVK_DIR}/${f}'"
        done
        if [ -d "$OUT_DIR/dxvk-x32" ]; then
            for f in d3d8.dll d3d9.dll d3d10core.dll d3d11.dll dxgi.dll; do
                local sha32
                sha32="$(sha256sum "$OUT_DIR/dxvk-x32/$f" | awk '{print $1}')"
                scp_cmd "$OUT_DIR/dxvk-x32/$f" "${HOST}:${TARGET_DXVK_X32_DIR}/${f}.new"
                ssh_cmd "echo '${sha32}  ${TARGET_DXVK_X32_DIR}/${f}.new' | sha256sum -c - && chmod 0755 '${TARGET_DXVK_X32_DIR}/${f}.new' && mv -f '${TARGET_DXVK_X32_DIR}/${f}.new' '${TARGET_DXVK_X32_DIR}/${f}'"
            done
        fi
    fi

    if [ "$DEPLOY_VKD3D" = "1" ]; then
        echo "=== Deploying vkd3d-proton ARM64EC + x32 to ${HOST}:${TARGET_VKD3D_DIR} ==="
        ssh_cmd "mkdir -p '${TARGET_VKD3D_DIR}' '${TARGET_VKD3D_X32_DIR}'"
        for f in d3d12.dll d3d12core.dll; do
            local sha
            sha="$(sha256sum "$OUT_DIR/vkd3d-proton-arm64ec/$f" | awk '{print $1}')"
            scp_cmd "$OUT_DIR/vkd3d-proton-arm64ec/$f" "${HOST}:${TARGET_VKD3D_DIR}/${f}.new"
            ssh_cmd "echo '${sha}  ${TARGET_VKD3D_DIR}/${f}.new' | sha256sum -c - && chmod 0755 '${TARGET_VKD3D_DIR}/${f}.new' && mv -f '${TARGET_VKD3D_DIR}/${f}.new' '${TARGET_VKD3D_DIR}/${f}'"
        done
        if [ -d "$OUT_DIR/vkd3d-proton-x32" ]; then
            for f in d3d12.dll d3d12core.dll; do
                local sha32
                sha32="$(sha256sum "$OUT_DIR/vkd3d-proton-x32/$f" | awk '{print $1}')"
                scp_cmd "$OUT_DIR/vkd3d-proton-x32/$f" "${HOST}:${TARGET_VKD3D_X32_DIR}/${f}.new"
                ssh_cmd "echo '${sha32}  ${TARGET_VKD3D_X32_DIR}/${f}.new' | sha256sum -c - && chmod 0755 '${TARGET_VKD3D_X32_DIR}/${f}.new' && mv -f '${TARGET_VKD3D_X32_DIR}/${f}.new' '${TARGET_VKD3D_X32_DIR}/${f}'"
            done
        fi
    fi
    echo "=== Deploy complete ==="
}

rollback_all() {
    echo "=== Rolling back DXVK ARM64EC on ${HOST} ==="
    ssh_cmd bash -s <<REMOTE
set -euo pipefail
if [ ! -d "${BACKUP_DXVK_DIR}" ]; then
    echo "ERROR: backup missing: ${BACKUP_DXVK_DIR}" >&2
    exit 1
fi
    for f in d3d8.dll d3d9.dll d3d10core.dll d3d11.dll dxgi.dll; do
        if [ -f "${BACKUP_DXVK_DIR}/\$f" ]; then
            cp -a "${BACKUP_DXVK_DIR}/\$f" "${TARGET_DXVK_DIR}/\$f.rollback"
            mv -f "${TARGET_DXVK_DIR}/\$f.rollback" "${TARGET_DXVK_DIR}/\$f"
        fi
        if [ -d "${BACKUP_DXVK_X32_DIR}" ] && [ -f "${BACKUP_DXVK_X32_DIR}/\$f" ]; then
            cp -a "${BACKUP_DXVK_X32_DIR}/\$f" "${TARGET_DXVK_X32_DIR}/\$f.rollback"
            mv -f "${TARGET_DXVK_X32_DIR}/\$f.rollback" "${TARGET_DXVK_X32_DIR}/\$f"
        fi
    done
    ls -lh "${TARGET_DXVK_DIR}/" "${TARGET_DXVK_X32_DIR}/"
REMOTE
}

status_all() {
    ssh_cmd bash -s <<REMOTE
set -euo pipefail
echo "=== ${TARGET_DXVK_DIR} ==="
ls -lh "${TARGET_DXVK_DIR}/" 2>/dev/null || echo "(missing)"
sha256sum "${TARGET_DXVK_DIR}"/*.dll 2>/dev/null || true
echo "=== ${BACKUP_DXVK_DIR} ==="
ls -lh "${BACKUP_DXVK_DIR}/" 2>/dev/null || echo "(no backup)"
echo "=== ${TARGET_VKD3D_DIR} ==="
ls -lh "${TARGET_VKD3D_DIR}/" 2>/dev/null || echo "(missing)"
sha256sum "${TARGET_VKD3D_DIR}"/*.dll 2>/dev/null || true
echo "=== ${TARGET_VKD3D_X32_DIR} ==="
ls -lh "${TARGET_VKD3D_X32_DIR}/" 2>/dev/null || echo "(missing)"
sha256sum "${TARGET_VKD3D_X32_DIR}"/*.dll 2>/dev/null || true
REMOTE
}

case "$MODE" in
    build)    build_all ;;
    validate) validate_outputs ;;
    deploy)   deploy_all ;;
    rollback) rollback_all ;;
    status)   status_all ;;
esac
