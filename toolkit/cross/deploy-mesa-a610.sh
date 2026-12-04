#!/bin/bash
# Safe, idempotent, atomic, reversible deployer for DuoLinux /opt/mesa-a610
# (Turnip Vulkan + Freedreno GL/GLES/EGL/GBM) on Retroid Pocket Duo Lite (SM6125).
#
# Usage:
#   bash toolkit/cross/deploy-mesa-a610.sh [--host duo@10.55.0.1] [--key ~/.ssh/duo_ssh_key] [--tarball PATH]
#   bash toolkit/cross/deploy-mesa-a610.sh --validate-only [--tarball PATH]
#   bash toolkit/cross/deploy-mesa-a610.sh --rollback [--host duo@10.55.0.1] [--key ~/.ssh/duo_ssh_key]
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
DEFAULT_VER="${MESA_VERSION:-26.3.1}"
HOST="${DUO_HOST:-duo@10.55.0.1}"
SSH_KEY="${DUO_KEY:-}"
MODE="deploy"
TARBALL=""

while [ $# -gt 0 ]; do
    case "$1" in
        --host)
            HOST="$2"
            shift 2
            ;;
        --key)
            SSH_KEY="$2"
            shift 2
            ;;
        --tarball)
            TARBALL="$2"
            shift 2
            ;;
        --validate-only)
            MODE="validate"
            shift
            ;;
        --rollback)
            MODE="rollback"
            shift
            ;;
        -h|--help)
            sed -n '2,10p' "$0"
            exit 0
            ;;
        *)
            echo "unknown argument: $1" >&2
            exit 2
            ;;
    esac
done

if [ -z "$TARBALL" ]; then
    for cand in \
        "/root/duo-build/mesa-a610-${DEFAULT_VER}.tar.gz" \
        "$HOME/duo-build/mesa-a610-${DEFAULT_VER}.tar.gz" \
        "/root/duo-build/mesa-a610.tar.gz" \
        "$HOME/duo-build/mesa-a610.tar.gz"; do
        if [ -f "$cand" ]; then
            TARBALL="$cand"
            break
        fi
    done
fi

ICD_JSON="$REPO/out/device-config/vulkan/10_freedreno_a610.json"
EGL_JSON="$REPO/out/device-config/glvnd/10_mesa_a610.json"
LD_CONF="$REPO/out/device-config/etc-ld-so-conf-d/00-mesa-a610.conf"
DRIRC_OVERLAY="$REPO/overlay/etc/drirc"
DRIRC_MIRROR="$REPO/out/device-config/etc-drirc"

validate_local() {
    echo "=== Local pre-flight validation ==="
    for f in "$ICD_JSON" "$EGL_JSON" "$LD_CONF" "$DRIRC_OVERLAY" "$DRIRC_MIRROR"; do
        if [ ! -f "$f" ]; then
            echo "FAIL: missing config file: $f" >&2
            exit 1
        fi
    done

    python3 - "$ICD_JSON" "$EGL_JSON" <<'PY'
import json, sys
for p in sys.argv[1:]:
    with open(p, "r", encoding="utf-8") as fh:
        data = json.load(fh)
    assert "ICD" in data and "library_path" in data["ICD"], f"invalid ICD JSON: {p}"
print("JSON validation OK")
PY

    python3 - "$DRIRC_OVERLAY" "$DRIRC_MIRROR" <<'PY'
import sys, xml.etree.ElementTree as ET
a = open(sys.argv[1], "rb").read()
b = open(sys.argv[2], "rb").read()
assert a == b, f"drirc mirror drift: {sys.argv[1]} != {sys.argv[2]}"
assert b"\r" not in a, "CRLF found in drirc"
ET.fromstring(a)
print("drirc XML & mirror parity OK")
PY

    if [ -z "$TARBALL" ] || [ ! -f "$TARBALL" ]; then
        echo "FAIL: Mesa tarball not found (pass --tarball PATH or run toolkit/cross/build-mesa-a610.sh)" >&2
        exit 1
    fi

    echo "Checking tarball: $TARBALL ($(du -h "$TARBALL" | awk '{print $1}'))"
    local listing
    listing="$(tar -tzf "$TARBALL")"
    for req in \
        "mesa-a610/lib/aarch64-linux-gnu/libEGL_mesa.so.0" \
        "mesa-a610/lib/aarch64-linux-gnu/libGLX_mesa.so.0" \
        "mesa-a610/lib/aarch64-linux-gnu/libgbm.so.1" \
        "mesa-a610/lib/aarch64-linux-gnu/gbm/dri_gbm.so" \
        "mesa-a610/lib/aarch64-linux-gnu/libvulkan_freedreno.so"; do
        if ! printf '%s\n' "$listing" | grep -qx "$req"; then
            echo "FAIL: tarball missing required entry: $req" >&2
            exit 1
        fi
    done
    if ! printf '%s\n' "$listing" | grep -qE '^mesa-a610/lib/aarch64-linux-gnu/libgallium-[0-9]+\.[0-9]+\.[0-9]+\.so$'; then
        echo "FAIL: tarball missing libgallium-<ver>.so" >&2
        exit 1
    fi
    if printf '%s\n' "$listing" | grep -qE 'lib(xml2|archive)\.so'; then
        echo "FAIL: tarball contains unexpected bundled libxml2/libarchive" >&2
        exit 1
    fi

    local icd_api tar_icd tar_api
    icd_api="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["ICD"]["api_version"])' "$ICD_JSON")"
    tar_icd="$(printf '%s\n' "$listing" | grep -E '^mesa-a610/share/vulkan/icd\.d/freedreno_icd\.[^/]+\.json$' | head -n 1 || true)"
    if [ -n "$tar_icd" ]; then
        tar_api="$(tar -xOzf "$TARBALL" "$tar_icd" | python3 -c 'import json,sys; print(json.load(sys.stdin)["ICD"]["api_version"])')"
        if [ "$icd_api" != "$tar_api" ]; then
            echo "FAIL: 10_freedreno_a610.json api_version ($icd_api) != tarball ICD ($tar_api)" >&2
            exit 1
        fi
        echo "Vulkan ICD api_version parity OK ($icd_api via $tar_icd)"
    fi

    echo "PASS: all offline validation checks succeeded"
}

if [ -z "$SSH_KEY" ]; then
    if [ -f "$HOME/.ssh/duo_key" ]; then
        SSH_KEY="$HOME/.ssh/duo_key"
    elif [ -f "$HOME/.ssh/duo_ssh_key" ]; then
        SSH_KEY="$HOME/.ssh/duo_ssh_key"
    fi
fi

SSH_OPTS=(-o ConnectTimeout=5 -o BatchMode=yes)
if [ -n "$SSH_KEY" ]; then
    if [ ! -f "$SSH_KEY" ]; then
        echo "ERROR: SSH key not found: $SSH_KEY" >&2
        exit 1
    fi
    SSH_OPTS+=(-i "$SSH_KEY")
fi

check_ssh() {
    if ! ssh "${SSH_OPTS[@]}" "$HOST" "true" 2>/dev/null; then
        echo "ERROR: $HOST is unreachable (SSH_EXIT=255)" >&2
        exit 255
    fi
}

verify_remote() {
    echo "=== Remote live verification on $HOST ==="
    ssh "${SSH_OPTS[@]}" "$HOST" bash -s <<'REMOTE_VERIFY'
set -euo pipefail
echo "--- ldconfig ---"
ldconfig -p | grep -E 'libEGL_mesa|libGLX_mesa|libgbm' | head -n 10 || true

echo "--- vulkaninfo --summary ---"
if command -v vulkaninfo >/dev/null 2>&1; then
    vulkaninfo --summary 2>&1 | grep -E 'apiVersion|driverVersion|driverName|driverInfo|deviceName' || true
else
    echo "vulkaninfo not installed on device"
fi

echo "--- eglinfo -B ---"
if command -v eglinfo >/dev/null 2>&1; then
    eglinfo -B 2>&1 | grep -E 'OpenGL|Mesa|FD610|Freedreno' | head -n 20 || true
else
    echo "eglinfo not installed on device"
fi

echo "--- GPU/SMMU fault check ---"
faults="$(sudo -n dmesg 2>/dev/null | grep -iE 'adreno.*fault|a6xx.*fault|arm-smmu.*fault|msm.*hangcheck|gpu fault' | wc -l || echo 0)"
echo "GPU/SMMU fault lines in dmesg: $faults"
if [ "${faults:-0}" -ne 0 ]; then
    sudo -n dmesg | grep -iE 'adreno.*fault|a6xx.*fault|arm-smmu.*fault|msm.*hangcheck|gpu fault' | tail -n 10
    exit 1
fi
REMOTE_VERIFY
}

if [ "$MODE" = "validate" ]; then
    validate_local
    exit 0
fi

if [ "$MODE" = "rollback" ]; then
    check_ssh
    echo "=== Rolling back /opt/mesa-a610 on $HOST ==="
    ssh "${SSH_OPTS[@]}" "$HOST" bash -s <<'REMOTE_ROLLBACK'
set -euo pipefail
if [ ! -d /opt/mesa-a610.bak-prev ]; then
    echo "ERROR: /opt/mesa-a610.bak-prev does not exist on device" >&2
    exit 1
fi
sudo rm -rf /opt/mesa-a610.failed
if [ -d /opt/mesa-a610 ]; then
    sudo mv /opt/mesa-a610 /opt/mesa-a610.failed
fi
sudo mv /opt/mesa-a610.bak-prev /opt/mesa-a610
sudo rm -rf /opt/mesa-a610.failed

if [ -f /usr/share/vulkan/icd.d/10_freedreno_a610.json.bak-prev ]; then
    sudo mv /usr/share/vulkan/icd.d/10_freedreno_a610.json.bak-prev /usr/share/vulkan/icd.d/10_freedreno_a610.json
fi
if [ -f /etc/drirc.bak-prev ]; then
    sudo mv /etc/drirc.bak-prev /etc/drirc
fi
sudo ldconfig
echo "Rollback complete: restored /opt/mesa-a610 from /opt/mesa-a610.bak-prev"
REMOTE_ROLLBACK
    verify_remote
    exit 0
fi

# Normal deploy mode
validate_local
check_ssh

echo "=== Staging tarball and configs to $HOST ==="
scp "${SSH_OPTS[@]}" \
    "$TARBALL" \
    "$ICD_JSON" \
    "$EGL_JSON" \
    "$LD_CONF" \
    "$DRIRC_OVERLAY" \
    "$HOST:/tmp/"

TAR_BASE="$(basename "$TARBALL")"
ssh "${SSH_OPTS[@]}" "$HOST" bash -s -- "$TAR_BASE" <<'REMOTE_DEPLOY'
set -euo pipefail
TAR_BASE="$1"
STAGE="/tmp/mesa-a610-stage"
sudo rm -rf "$STAGE" /opt/mesa-a610.new
mkdir -p "$STAGE"
tar -C "$STAGE" -xzf "/tmp/$TAR_BASE"

if [ ! -d "$STAGE/mesa-a610/lib/aarch64-linux-gnu" ]; then
    echo "ERROR: extracted tarball missing mesa-a610/lib/aarch64-linux-gnu" >&2
    exit 1
fi
for req in libEGL_mesa.so.0 libGLX_mesa.so.0 libgbm.so.1 gbm/dri_gbm.so libvulkan_freedreno.so; do
    if [ ! -e "$STAGE/mesa-a610/lib/aarch64-linux-gnu/$req" ]; then
        echo "ERROR: staged Mesa missing $req" >&2
        exit 1
    fi
done

sudo mv "$STAGE/mesa-a610" /opt/mesa-a610.new
sudo chown -R root:root /opt/mesa-a610.new

# Atomic backup + swap of /opt/mesa-a610
sudo rm -rf /opt/mesa-a610.bak-prev
if [ -d /opt/mesa-a610 ]; then
    sudo mv /opt/mesa-a610 /opt/mesa-a610.bak-prev
fi
sudo mv /opt/mesa-a610.new /opt/mesa-a610

# Preserve reversible backups of Vulkan ICD JSON & /etc/drirc
if [ -f /usr/share/vulkan/icd.d/10_freedreno_a610.json ]; then
    sudo cp -a /usr/share/vulkan/icd.d/10_freedreno_a610.json /usr/share/vulkan/icd.d/10_freedreno_a610.json.bak-prev
fi
if [ -f /etc/drirc ]; then
    sudo cp -a /etc/drirc /etc/drirc.bak-prev
fi

# Ensure stock Debian JSONs remain cleanly diverted (idempotent)
if ! dpkg-divert --list /usr/share/glvnd/egl_vendor.d/50_mesa.json | grep -q '50_mesa.json'; then
    sudo dpkg-divert --add --rename --divert /usr/share/glvnd/egl_vendor.d/50_mesa.json.distrib /usr/share/glvnd/egl_vendor.d/50_mesa.json || true
fi
if ! dpkg-divert --list /usr/share/vulkan/icd.d/freedreno_icd.json | grep -q 'freedreno_icd.json'; then
    sudo dpkg-divert --add --rename --divert /usr/share/vulkan/icd.d/freedreno_icd.json.distrib /usr/share/vulkan/icd.d/freedreno_icd.json || true
fi

sudo install -m 0644 -o root -g root /tmp/00-mesa-a610.conf /etc/ld.so.conf.d/00-mesa-a610.conf
sudo install -m 0644 -o root -g root /tmp/10_mesa_a610.json /usr/share/glvnd/egl_vendor.d/10_mesa_a610.json
sudo install -m 0644 -o root -g root /tmp/10_freedreno_a610.json /usr/share/vulkan/icd.d/10_freedreno_a610.json
sudo install -m 0644 -o root -g root /tmp/drirc /etc/drirc

sudo ldconfig
rm -rf "$STAGE" "/tmp/$TAR_BASE" /tmp/00-mesa-a610.conf /tmp/10_mesa_a610.json /tmp/10_freedreno_a610.json /tmp/drirc
echo "Atomic swap complete (/opt/mesa-a610 updated; backup at /opt/mesa-a610.bak-prev)"
REMOTE_DEPLOY

verify_remote
echo "Deploy succeeded! To revert atomically: bash toolkit/cross/deploy-mesa-a610.sh --rollback --host $HOST"
