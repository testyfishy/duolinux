#!/usr/bin/env bash
# apply-global-defaults.sh: Idempotent validator and deployer for DuoLinux's
# SM6125 OS-wide GPU, Vulkan, allocator, Mesa drirc, FEX-Emu, and duo-gamemode defaults.
#
# Deploys:
#   - /etc/environment.d/60-duo-gpu.conf  (0644 root:root)
#   - /etc/profile.d/duo-gpu.sh           (0644 root:root)
#   - /etc/drirc                          (0644 root:root)
#   - /etc/fex-emu/Config.json            (0644 root:root, plus /usr/share/fex-emu symlink if absent)
#   - /usr/local/bin/duo-gamemode         (0755 root:root)
#
# Usage:
#   toolkit/apply-global-defaults.sh [--host duo@10.55.0.1] [--key ~/.ssh/duo_key]
#   toolkit/apply-global-defaults.sh --local
#   toolkit/apply-global-defaults.sh --validate-only
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

MODE="ssh"
TARGET_HOST="${DUO_USER_HOST:-duo@10.55.0.1}"
SSH_KEY="${DUO_KEY:-}"

usage() {
    cat <<'EOF'
Usage: apply-global-defaults.sh [options]

Options:
  --local            Install directly on the local device (uses sudo if non-root)
  --host USER@HOST   SSH destination (default: duo@10.55.0.1 or $DUO_USER_HOST)
  --key PATH         SSH private key (default: ~/.ssh/duo_key or ~/.ssh/duo_ssh_key if present)
  --validate-only    Validate all config/script sources locally and exit without deploying
  -h, --help         Show this help message
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --local)
            MODE="local"
            shift
            ;;
        --validate-only)
            MODE="validate"
            shift
            ;;
        --host)
            [ $# -ge 2 ] || { echo "ERROR: --host requires an argument" >&2; exit 2; }
            TARGET_HOST="$2"
            shift 2
            ;;
        --key)
            [ $# -ge 2 ] || { echo "ERROR: --key requires an argument" >&2; exit 2; }
            SSH_KEY="$2"
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "ERROR: Unknown argument: $1" >&2
            usage >&2
            exit 2
            ;;
    esac
done

ENV_CONF_SRC="$REPO_ROOT/overlay/etc/environment.d/60-duo-gpu.conf"
PROFILE_SH_SRC="$REPO_ROOT/overlay/etc/profile.d/duo-gpu.sh"
DRIRC_SRC="$REPO_ROOT/overlay/etc/drirc"
FEX_JSON_SRC="$REPO_ROOT/overlay/etc/fex-emu/Config.json"
GAMEMODE_SRC="$REPO_ROOT/toolkit/gaming/duo-gamemode"

MIRROR_ENV="$REPO_ROOT/out/device-config/etc-environment.d/60-duo-gpu.conf"
MIRROR_PROFILE="$REPO_ROOT/out/device-config/etc-profile.d/duo-gpu.sh"
MIRROR_DRIRC="$REPO_ROOT/out/device-config/etc-drirc"
MIRROR_FEX="$REPO_ROOT/out/device-config/etc-fex-emu/Config.json"

validate_local_sources() {
    echo "==> Validating DuoLinux global default sources..."

    local f
    for f in "$ENV_CONF_SRC" "$PROFILE_SH_SRC" "$DRIRC_SRC" "$FEX_JSON_SRC" "$GAMEMODE_SRC"; do
        if [ ! -f "$f" ]; then
            echo "ERROR: Missing source file: $f" >&2
            exit 1
        fi
    done

    # Verify overlay/ and out/device-config/ mirrors are byte-for-byte identical
    local pair a b
    for pair in \
        "$ENV_CONF_SRC|$MIRROR_ENV" \
        "$PROFILE_SH_SRC|$MIRROR_PROFILE" \
        "$DRIRC_SRC|$MIRROR_DRIRC" \
        "$FEX_JSON_SRC|$MIRROR_FEX"
    do
        a="${pair%%|*}"
        b="${pair#*|}"
        if [ -f "$b" ] && ! cmp -s "$a" "$b"; then
            echo "ERROR: Mirror mismatch between $a and $b" >&2
            exit 1
        fi
    done

    # Shell syntax validation
    sh -n "$PROFILE_SH_SRC"
    bash -n "$PROFILE_SH_SRC"
    bash -n "$GAMEMODE_SRC"
    bash -n "${BASH_SOURCE[0]}"

    # Python validation: zero CRLF, environment.d(5) syntax, XML drirc schema, FEX Config.json schema
    python3 - "$ENV_CONF_SRC" "$PROFILE_SH_SRC" "$DRIRC_SRC" "$FEX_JSON_SRC" "$GAMEMODE_SRC" <<'PY'
import json
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

env_p, prof_p, drirc_p, fex_p, gm_p = [Path(p) for p in sys.argv[1:6]]

# 1. Zero CRLF check across all files
for p in (env_p, prof_p, drirc_p, fex_p, gm_p):
    raw = p.read_bytes()
    if b"\r" in raw:
        sys.exit(f"ERROR: CRLF byte found in {p}")
    if not raw.endswith(b"\n"):
        sys.exit(f"ERROR: Missing trailing newline in {p}")

# 2. environment.d(5) strict KEY=VALUE validation
expected_env = {
    "TU_DEBUG": "noconform",
    "MESA_SHADER_CACHE_MAX_SIZE": "2G",
    "MESA_DISK_CACHE_SINGLE_FILE": "1",
    "MESA_VK_ENABLE_SUBMIT_THREAD": "false",
    "MALLOC_ARENA_MAX": "2",
    "FEX_VECTORTSOENABLED": "0",
    "FEX_MEMCPYSETTSOENABLED": "0",
    "FEX_MULTIBLOCK": "1",
    "FEX_SILENTLOG": "1",
    "FEX_DISABLETELEMETRY": "1",
}
parsed_env = {}
for lineno, line in enumerate(env_p.read_text(encoding="utf-8").splitlines(), 1):
    s = line.strip()
    if not s or s.startswith("#"):
        continue
    m = re.match(r"^([A-Z_][A-Z0-9_]*)=([^\s#]+)$", s)
    if not m:
        sys.exit(f"ERROR: Invalid environment.d line {lineno} in {env_p}: {line!r}")
    parsed_env[m.group(1)] = m.group(2)

for k, v in expected_env.items():
    if parsed_env.get(k) != v:
        sys.exit(f"ERROR: {env_p} expected {k}={v!r}, got {parsed_env.get(k)!r}")
if "FEX_TSOENABLED" in parsed_env:
    sys.exit("ERROR: FEX_TSOENABLED must not be forced globally in 60-duo-gpu.conf")

# 3. drirc strict XML + Mesa 25.0 option allowlist validation
allowed_msm = {
    "mesa_glthread_app_profile",
    "mesa_glthread_driver",
    "disable_conservative_lrz",
    "disable_throttling",
    "dual_color_blend_by_location",
}
allowed_turnip = {
    "vk_x11_override_min_image_count",
    "vk_khr_present_wait",
    "vk_x11_strict_image_count",
    "vk_x11_ensure_min_image_count",
    "vk_xwayland_wait_ready",
    "vk_wsi_force_bgra8_unorm_first",
    "vk_wsi_force_swapchain_to_current_extent",
    "vk_x11_ignore_suboptimal",
    "vk_dont_care_as_load",
    "disable_conservative_lrz",
    "tu_dont_reserve_descriptor_set",
    "tu_allow_oob_indirect_ubo_loads",
    "tu_disable_d24s8_border_color_workaround",
}
tree = ET.parse(drirc_p)
root = tree.getroot()
if root.tag != "driconf" or root.attrib:
    sys.exit(f"ERROR: {drirc_p} root must be bare <driconf>")
for dev in root:
    if dev.tag != "device":
        sys.exit(f"ERROR: Unexpected element <{dev.tag}> under <driconf>")
    drv = dev.attrib.get("driver", "")
    allow = allowed_msm if drv == "msm" else allowed_turnip if drv == "turnip" else None
    if allow is None:
        sys.exit(f"ERROR: Unexpected driver={drv!r} in {drirc_p}")
    for child in dev:
        if child.tag not in ("application", "engine"):
            sys.exit(f"ERROR: Unexpected element <{child.tag}> under <device>")
        if child.tag == "application" and "name" not in child.attrib:
            sys.exit("ERROR: <application> missing required name attribute")
        for opt in child:
            if opt.tag != "option":
                sys.exit(f"ERROR: Unexpected element <{opt.tag}> under <{child.tag}>")
            oname = opt.attrib.get("name")
            oval = opt.attrib.get("value")
            if not oname or oval is None:
                sys.exit(f"ERROR: <option> missing name/value in {drirc_p}")
            if oname not in allow:
                sys.exit(f"ERROR: Option {oname!r} not in Mesa 25.0 verified set for driver={drv!r}")

# 4. FEX Config.json validation
fex_data = json.loads(fex_p.read_text(encoding="utf-8"))
cfg = fex_data.get("Config")
if not isinstance(cfg, dict):
    sys.exit(f"ERROR: {fex_p} must contain a top-level 'Config' object")
if "TSOEnabled" in cfg:
    sys.exit("ERROR: TSOEnabled must not be set globally in Config.json")
expected_fex = {
    "VectorTSOEnabled": "0",
    "MemcpySetTSOEnabled": "0",
    "Multiblock": "1",
    "SilentLog": "1",
    "DisableTelemetry": "1",
}
for k, v in expected_fex.items():
    if cfg.get(k) != v:
        sys.exit(f"ERROR: {fex_p} expected Config.{k}={v!r}, got {cfg.get(k)!r}")

print("Validation PASS: zero CRLF, environment.d(5) OK, drirc Mesa 25.0 XML OK, FEX Config.json OK, mirrors match")
PY
}

install_from_staging() {
    local stage_dir="$1"
    local sudo_cmd=()
    if [ "$(id -u)" -ne 0 ]; then
        sudo_cmd=(sudo)
    fi

    "${sudo_cmd[@]}" install -d -o root -g root -m 0755 \
        /etc/environment.d \
        /etc/profile.d \
        /etc/fex-emu \
        /usr/local/bin

    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/60-duo-gpu.conf" /etc/environment.d/60-duo-gpu.conf
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/duo-gpu.sh" /etc/profile.d/duo-gpu.sh
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/drirc" /etc/drirc
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/Config.json" /etc/fex-emu/Config.json
    "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/duo-gamemode" /usr/local/bin/duo-gamemode

    # Mirror /etc/fex-emu/Config.json into FEX's compiled GLOBAL_DATA_DIRECTORY (/usr/share/fex-emu)
    # when that directory exists and no non-symlink package config occupies it.
    if [ -d /usr/share/fex-emu ] && { [ ! -e /usr/share/fex-emu/Config.json ] || [ -L /usr/share/fex-emu/Config.json ]; }; then
        "${sudo_cmd[@]}" ln -sfn /etc/fex-emu/Config.json /usr/share/fex-emu/Config.json
    fi

    echo "==> Installed global defaults:"
    sha256sum \
        /etc/environment.d/60-duo-gpu.conf \
        /etc/profile.d/duo-gpu.sh \
        /etc/drirc \
        /etc/fex-emu/Config.json \
        /usr/local/bin/duo-gamemode

    echo "==> Verifying fresh login shell environment:"
    env -i PATH=/usr/local/bin:/usr/bin:/bin HOME="${HOME:-/root}" bash -lc '
        printf "TU_DEBUG=%s MESA_SHADER_CACHE_MAX_SIZE=%s MESA_DISK_CACHE_SINGLE_FILE=%s MESA_VK_ENABLE_SUBMIT_THREAD=%s MALLOC_ARENA_MAX=%s FEX_VECTORTSOENABLED=%s FEX_MEMCPYSETTSOENABLED=%s FEX_MULTIBLOCK=%s FEX_SILENTLOG=%s FEX_DISABLETELEMETRY=%s\n" \
            "${TU_DEBUG:-unset}" "${MESA_SHADER_CACHE_MAX_SIZE:-unset}" "${MESA_DISK_CACHE_SINGLE_FILE:-unset}" \
            "${MESA_VK_ENABLE_SUBMIT_THREAD:-unset}" "${MALLOC_ARENA_MAX:-unset}" "${FEX_VECTORTSOENABLED:-unset}" \
            "${FEX_MEMCPYSETTSOENABLED:-unset}" "${FEX_MULTIBLOCK:-unset}" "${FEX_SILENTLOG:-unset}" "${FEX_DISABLETELEMETRY:-unset}"
    '
}

validate_local_sources

if [ "$MODE" = "validate" ]; then
    exit 0
fi

LOCAL_STAGE="$(mktemp -d)"
trap 'rm -rf "$LOCAL_STAGE"' EXIT
cp "$ENV_CONF_SRC" "$LOCAL_STAGE/60-duo-gpu.conf"
cp "$PROFILE_SH_SRC" "$LOCAL_STAGE/duo-gpu.sh"
cp "$DRIRC_SRC" "$LOCAL_STAGE/drirc"
cp "$FEX_JSON_SRC" "$LOCAL_STAGE/Config.json"
cp "$GAMEMODE_SRC" "$LOCAL_STAGE/duo-gamemode"

if [ "$MODE" = "local" ]; then
    echo "==> Deploying global defaults locally..."
    install_from_staging "$LOCAL_STAGE"
    echo "==> Done (local)."
    exit 0
fi

# SSH deployment mode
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

echo "==> Deploying global defaults to $TARGET_HOST..."
tar -C "$LOCAL_STAGE" -cf - \
    60-duo-gpu.conf \
    duo-gpu.sh \
    drirc \
    Config.json \
    duo-gamemode \
| ssh "${SSH_OPTS[@]}" "$TARGET_HOST" '
set -euo pipefail
STAGE="$(mktemp -d)"
trap "rm -rf \"$STAGE\"" EXIT
tar -C "$STAGE" -xf -

SUDO=""
if [ "$(id -u)" -ne 0 ]; then
    SUDO="sudo"
fi

$SUDO install -d -o root -g root -m 0755 \
    /etc/environment.d \
    /etc/profile.d \
    /etc/fex-emu \
    /usr/local/bin

$SUDO install -o root -g root -m 0644 "$STAGE/60-duo-gpu.conf" /etc/environment.d/60-duo-gpu.conf
$SUDO install -o root -g root -m 0644 "$STAGE/duo-gpu.sh" /etc/profile.d/duo-gpu.sh
$SUDO install -o root -g root -m 0644 "$STAGE/drirc" /etc/drirc
$SUDO install -o root -g root -m 0644 "$STAGE/Config.json" /etc/fex-emu/Config.json
$SUDO install -o root -g root -m 0755 "$STAGE/duo-gamemode" /usr/local/bin/duo-gamemode

if [ -d /usr/share/fex-emu ] && { [ ! -e /usr/share/fex-emu/Config.json ] || [ -L /usr/share/fex-emu/Config.json ]; }; then
    $SUDO ln -sfn /etc/fex-emu/Config.json /usr/share/fex-emu/Config.json
fi

echo "==> Installed global defaults on $(hostname):"
sha256sum \
    /etc/environment.d/60-duo-gpu.conf \
    /etc/profile.d/duo-gpu.sh \
    /etc/drirc \
    /etc/fex-emu/Config.json \
    /usr/local/bin/duo-gamemode

echo "==> Verifying fresh login shell environment:"
env -i PATH=/usr/local/bin:/usr/bin:/bin HOME="${HOME:-/home/duo}" bash -lc '\''
    printf "TU_DEBUG=%s MESA_SHADER_CACHE_MAX_SIZE=%s MESA_DISK_CACHE_SINGLE_FILE=%s MESA_VK_ENABLE_SUBMIT_THREAD=%s MALLOC_ARENA_MAX=%s FEX_VECTORTSOENABLED=%s FEX_MEMCPYSETTSOENABLED=%s FEX_MULTIBLOCK=%s FEX_SILENTLOG=%s FEX_DISABLETELEMETRY=%s\n" \
        "${TU_DEBUG:-unset}" "${MESA_SHADER_CACHE_MAX_SIZE:-unset}" "${MESA_DISK_CACHE_SINGLE_FILE:-unset}" \
        "${MESA_VK_ENABLE_SUBMIT_THREAD:-unset}" "${MALLOC_ARENA_MAX:-unset}" "${FEX_VECTORTSOENABLED:-unset}" \
        "${FEX_MEMCPYSETTSOENABLED:-unset}" "${FEX_MULTIBLOCK:-unset}" "${FEX_SILENTLOG:-unset}" "${FEX_DISABLETELEMETRY:-unset}"
'\''
'
echo "==> Done ($TARGET_HOST)."
