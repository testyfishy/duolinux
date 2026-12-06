#!/usr/bin/env bash
# apply-global-defaults.sh: Idempotent validator and deployer for DuoLinux's
# SM6125 OS-wide GPU, Vulkan, allocator, Mesa drirc, FEX-Emu, THP/MGLRU MM,
# Global Fullscreen NightLight Guard, and duo-gamemode defaults.
#
# Deploys:
#   - /etc/environment.d/60-duo-gpu.conf                    (0644 root:root)
#   - /etc/profile.d/duo-gpu.sh                             (0644 root:root)
#   - /etc/drirc                                            (0644 root:root)
#   - /etc/fex-emu/Config.json                              (0644 root:root, plus /usr/share/fex-emu & /usr/local/share/fex-emu symlinks)
#   - /etc/box64.box64rc                                    (0644 root:root, Cortex-A73 global [*] profile + upstream overrides)
#   - /etc/udev/rules.d/99-duo-gpu-devfreq.rules            (0644 root:root + udevadm reload/trigger)
#   - /etc/tmpfiles.d/99-duo-mm-perf.conf                   (0644 root:root + systemd-tmpfiles --create)
#   - /etc/sysctl.d/99-duo-sched.conf                       (0644 root:root + sysctl -p)
#   - /etc/mpv/mpv.conf                                     (0644 root:root, Venus AR50 + Wayland)
#   - /usr/local/sbin/duo-irq-affinity                      (0755 root:root)
#   - /etc/systemd/system/duo-irq-affinity.service          (0644 root:root, enabled + restarted)
#   - /etc/systemd/system/system.slice.d/10-duo-a53-isolate.conf (0644 root:root, A53 OS isolation)
#   - /etc/systemd/system/syncthing@duo.service.d/10-duo-lowres.conf (0644 root:root, ultra-low-resource A53 Syncthing isolation)
#   - /etc/systemd/user/{background.slice,pipewire*,wireplumber,filter-chain,dbus,xdg-*,plasma-{kded6,ksmserver,plasmashell,krunner},mpris-proxy,gcr-ssh-agent,gnome-keyring-daemon,ssh-agent,duo-backkey,duo-touch-rclick}.d/*-duo-a53-isolate.conf (0644 root:root)
#   - /etc/xdg/autostart/kaccess.desktop & ~/.config/autostart/kaccess.desktop (Hidden=true, reclaims ~27 MiB PSS)
#   - /usr/share/kwin/scripts/duo-fullscreen-nightlight/{metadata.json,contents/code/main.js} (0644 root:root)
#   - /usr/share/dbus-1/services/org.duolinux.NightLightGuard.service (0644 root:root)
#   - /usr/local/bin/duo-fullscreen-nightlightd             (0755 root:root, when built ARM64 binary is present)
#   - /usr/local/bin/duo-gamemode                           (0755 root:root)
#   - /usr/local/sbin/duo-gamemode-ctl                      (0755 root:root)
#   - /usr/local/bin/duo-power-profile                      (0755 root:root)
#   - ~/.local/share/plasma/plasmoids/org.kde.plasma.battery/contents/ui/{DuoPerformanceSelector,PopupDialog,main}.qml
#   - /usr/local/bin/duo-fan & /usr/local/bin/duo-controller (when built ARM64 binaries are present)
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
BOX64RC_SRC="$REPO_ROOT/overlay/etc/box64.box64rc"
UDEV_GPU_SRC="$REPO_ROOT/overlay/etc/udev/rules.d/99-duo-gpu-devfreq.rules"
MM_PERF_SRC="$REPO_ROOT/overlay/etc/tmpfiles.d/99-duo-mm-perf.conf"
SYSCTL_SCHED_SRC="$REPO_ROOT/overlay/etc/sysctl.d/99-duo-sched.conf"
MPV_CONF_SRC="$REPO_ROOT/overlay/etc/mpv/mpv.conf"
IRQ_AFF_SRC="$REPO_ROOT/overlay/usr/local/sbin/duo-irq-affinity"
IRQ_SVC_SRC="$REPO_ROOT/overlay/etc/systemd/system/duo-irq-affinity.service"
UCLAMP_SRC="$REPO_ROOT/overlay/usr/local/sbin/duo-apply-uclamp"
UCLAMP_DROPIN_SRC="$REPO_ROOT/overlay/etc/systemd/system/user@1000.service.d/10-duo-uclamp.conf"
ZRAM_GEN_SRC="$REPO_ROOT/overlay/etc/systemd/zram-generator.conf"
ZRAM_RECOMP_SVC_SRC="$REPO_ROOT/overlay/etc/systemd/system/duo-zram-recomp.service"
ZRAM_RECOMP_TMR_SRC="$REPO_ROOT/overlay/etc/systemd/system/duo-zram-recomp.timer"
SYS_SLICE_A53_SRC="$REPO_ROOT/overlay/etc/systemd/system/system.slice.d/10-duo-a53-isolate.conf"
SYNCTHING_DROPIN_SRC="$REPO_ROOT/overlay/etc/systemd/system/syncthing@duo.service.d/10-duo-lowres.conf"
USER_A53_DROPINS=(
    "background.slice.d/10-duo-a53-isolate.conf"
    "pipewire.service.d/10-duo-a53-isolate.conf"
    "pipewire-pulse.service.d/10-duo-a53-isolate.conf"
    "wireplumber.service.d/10-duo-a53-isolate.conf"
    "filter-chain.service.d/10-duo-a53-isolate.conf"
    "dbus.service.d/10-duo-a53-isolate.conf"
    "xdg-desktop-portal.service.d/10-duo-a53-isolate.conf"
    "xdg-desktop-portal-kde.service.d/10-duo-a53-isolate.conf"
    "xdg-desktop-portal-gtk.service.d/10-duo-a53-isolate.conf"
    "xdg-document-portal.service.d/10-duo-a53-isolate.conf"
    "xdg-permission-store.service.d/10-duo-a53-isolate.conf"
    "plasma-kded6.service.d/10-duo-a53-isolate.conf"
    "plasma-ksmserver.service.d/10-duo-a53-isolate.conf"
    "plasma-plasmashell.service.d/20-duo-a53-isolate.conf"
    "plasma-krunner.service.d/20-duo-a53-isolate.conf"
    "mpris-proxy.service.d/10-duo-a53-isolate.conf"
    "gcr-ssh-agent.service.d/10-duo-a53-isolate.conf"
    "gnome-keyring-daemon.service.d/10-duo-a53-isolate.conf"
    "ssh-agent.service.d/10-duo-a53-isolate.conf"
    "duo-backkey.service.d/10-duo-a53-isolate.conf"
    "duo-touch-rclick.service.d/10-duo-a53-isolate.conf"
)
USER_TIMERSLACK_DROPINS=(
    "plasma-kwin_wayland.service.d/20-duo-timerslack.conf"
    "pipewire.service.d/20-duo-timerslack.conf"
    "pipewire-pulse.service.d/20-duo-timerslack.conf"
)
KACCESS_AUTOSTART_SRC="$REPO_ROOT/overlay/etc/xdg/autostart/kaccess.desktop"
KWIN_NL_META_SRC="$REPO_ROOT/overlay/usr/share/kwin/scripts/duo-fullscreen-nightlight/metadata.json"
KWIN_NL_JS_SRC="$REPO_ROOT/overlay/usr/share/kwin/scripts/duo-fullscreen-nightlight/contents/code/main.js"
DBUS_NL_SVC_SRC="$REPO_ROOT/overlay/usr/share/dbus-1/services/org.duolinux.NightLightGuard.service"
GAMEMODE_SRC="$REPO_ROOT/toolkit/gaming/duo-gamemode"
GAMEMODE_CTL_SRC="$REPO_ROOT/toolkit/gaming/duo-gamemode-ctl"
DDR_BOOST_SRC="$REPO_ROOT/toolkit/perf/duo-ddr-boost"
POWER_PROFILE_SRC="$REPO_ROOT/overlay/usr/local/bin/duo-power-profile"
DOLPHIN_DUO_SRC="$REPO_ROOT/overlay/usr/local/bin/dolphin-duo"
PS2_DUO_SRC="$REPO_ROOT/overlay/usr/local/bin/ps2-duo"
VITA3K_DUO_SRC="$REPO_ROOT/overlay/usr/local/bin/vita3k-duo"
QML_SELECTOR_SRC="$REPO_ROOT/out/device-config/home-duo-plasmoids/org.kde.plasma.battery/contents/ui/DuoPerformanceSelector.qml"
QML_POPUP_SRC="$REPO_ROOT/out/device-config/home-duo-plasmoids/org.kde.plasma.battery/contents/ui/PopupDialog.qml"
QML_MAIN_SRC="$REPO_ROOT/out/device-config/home-duo-plasmoids/org.kde.plasma.battery/contents/ui/main.qml"

MIRROR_ENV="$REPO_ROOT/out/device-config/etc-environment.d/60-duo-gpu.conf"
MIRROR_PROFILE="$REPO_ROOT/out/device-config/etc-profile.d/duo-gpu.sh"
MIRROR_DRIRC="$REPO_ROOT/out/device-config/etc-drirc"
MIRROR_FEX="$REPO_ROOT/out/device-config/etc-fex-emu/Config.json"
MIRROR_BOX64RC="$REPO_ROOT/out/device-config/etc-box64/box64.box64rc"
MIRROR_UDEV_GPU="$REPO_ROOT/out/device-config/etc-udev-rules-d/99-duo-gpu-devfreq.rules"
MIRROR_MM_PERF="$REPO_ROOT/out/device-config/etc-tmpfiles.d/99-duo-mm-perf.conf"
MIRROR_SYSCTL_SCHED="$REPO_ROOT/out/device-config/etc-sysctl.d/99-duo-sched.conf"
MIRROR_MPV_CONF="$REPO_ROOT/out/device-config/etc-mpv/mpv.conf"
MIRROR_IRQ_AFF="$REPO_ROOT/out/device-config/usr-local-sbin/duo-irq-affinity"
MIRROR_IRQ_SVC="$REPO_ROOT/out/device-config/etc-systemd/duo-irq-affinity.service"
MIRROR_UCLAMP="$REPO_ROOT/out/device-config/usr-local-sbin/duo-apply-uclamp"
MIRROR_UCLAMP_DROPIN="$REPO_ROOT/out/device-config/etc-systemd/user@1000.service.d/10-duo-uclamp.conf"
MIRROR_ZRAM_GEN="$REPO_ROOT/out/device-config/etc-systemd/zram-generator.conf/zram-generator.conf"
MIRROR_ZRAM_RECOMP_SVC="$REPO_ROOT/out/device-config/etc-systemd/duo-zram-recomp.service"
MIRROR_ZRAM_RECOMP_TMR="$REPO_ROOT/out/device-config/etc-systemd/duo-zram-recomp.timer"
MIRROR_SYS_SLICE_A53="$REPO_ROOT/out/device-config/etc-systemd/system.slice.d/10-duo-a53-isolate.conf"
MIRROR_SYNCTHING_DROPIN="$REPO_ROOT/out/device-config/etc-systemd/syncthing@duo.service.d/10-duo-lowres.conf"
MIRROR_KACCESS_AUTOSTART="$REPO_ROOT/out/device-config/autostart/kaccess.desktop"
MIRROR_KWIN_NL_META="$REPO_ROOT/out/device-config/usr-share-kwin-scripts/duo-fullscreen-nightlight/metadata.json"
MIRROR_KWIN_NL_JS="$REPO_ROOT/out/device-config/usr-share-kwin-scripts/duo-fullscreen-nightlight/contents/code/main.js"
MIRROR_DBUS_NL_SVC="$REPO_ROOT/out/device-config/usr-share-dbus-1-services/org.duolinux.NightLightGuard.service"

find_arm64_binary() {
    local cand best=""
    for cand in "$@"; do
        if [ -f "$cand" ] && [ -x "$cand" ]; then
            if command -v file >/dev/null 2>&1; then
                if ! file -b "$cand" 2>/dev/null | grep -qiE 'ELF 64-bit.*(ARM aarch64|aarch64)'; then
                    continue
                fi
            fi
            if [ -z "$best" ] || [ "$cand" -nt "$best" ]; then
                best="$cand"
            fi
        fi
    done
    if [ -n "$best" ]; then
        printf '%s\n' "$best"
        return 0
    fi
    return 1
}

DUO_FAN_BIN="$(find_arm64_binary \
    "$REPO_ROOT/tools/duo-daemons/build-arm64/duo-fan" \
    "/root/build-duo-daemons/duo-fan" \
    || true)"
DUO_CTRL_BIN="$(find_arm64_binary \
    "$REPO_ROOT/tools/duolite-control/build-arm64/duo-controller" \
    "/root/build-duolite-control/duo-controller" \
    || true)"
DUO_NL_GUARD_BIN="$(find_arm64_binary \
    "$REPO_ROOT/tools/duo-daemons/build-arm64/duo-fullscreen-nightlightd" \
    "/root/build-duo-daemons/duo-fullscreen-nightlightd" \
    || true)"

validate_local_sources() {
    echo "==> Validating DuoLinux global default sources..."

    local f rel
    for f in \
        "$ENV_CONF_SRC" "$PROFILE_SH_SRC" "$DRIRC_SRC" "$FEX_JSON_SRC" "$BOX64RC_SRC" "$UDEV_GPU_SRC" \
        "$MM_PERF_SRC" "$SYSCTL_SCHED_SRC" "$MPV_CONF_SRC" "$IRQ_AFF_SRC" "$IRQ_SVC_SRC" \
        "$UCLAMP_SRC" "$UCLAMP_DROPIN_SRC" "$ZRAM_GEN_SRC" "$ZRAM_RECOMP_SVC_SRC" "$ZRAM_RECOMP_TMR_SRC" \
        "$SYS_SLICE_A53_SRC" "$SYNCTHING_DROPIN_SRC" \
        "$KACCESS_AUTOSTART_SRC" "$KWIN_NL_META_SRC" "$KWIN_NL_JS_SRC" "$DBUS_NL_SVC_SRC" \
        "$GAMEMODE_SRC" "$GAMEMODE_CTL_SRC" "$DDR_BOOST_SRC" "$POWER_PROFILE_SRC" \
        "$DOLPHIN_DUO_SRC" "$PS2_DUO_SRC" "$VITA3K_DUO_SRC" \
        "$QML_SELECTOR_SRC" "$QML_POPUP_SRC" "$QML_MAIN_SRC"
    do
        if [ ! -f "$f" ]; then
            echo "ERROR: Missing source file: $f" >&2
            exit 1
        fi
    done

    local a53_user_srcs=()
    for rel in "${USER_A53_DROPINS[@]}"; do
        local src="$REPO_ROOT/overlay/etc/systemd/user/$rel"
        local mir="$REPO_ROOT/out/device-config/etc-systemd-user/$rel"
        if [ ! -f "$src" ]; then
            echo "ERROR: Missing source file: $src" >&2
            exit 1
        fi
        if [ ! -f "$mir" ] || ! cmp -s "$src" "$mir"; then
            echo "ERROR: Mirror missing or mismatch between $src and $mir" >&2
            exit 1
        fi
        a53_user_srcs+=("$src")
    done

    local timerslack_user_srcs=()
    for rel in "${USER_TIMERSLACK_DROPINS[@]}"; do
        local src="$REPO_ROOT/overlay/etc/systemd/user/$rel"
        local mir="$REPO_ROOT/out/device-config/etc-systemd-user/$rel"
        if [ ! -f "$src" ]; then
            echo "ERROR: Missing source file: $src" >&2
            exit 1
        fi
        if [ ! -f "$mir" ] || ! cmp -s "$src" "$mir"; then
            echo "ERROR: Mirror missing or mismatch between $src and $mir" >&2
            exit 1
        fi
        timerslack_user_srcs+=("$src")
    done

    # Verify overlay/ and out/device-config/ mirrors are byte-for-byte identical
    local pair a b
    for pair in \
        "$ENV_CONF_SRC|$MIRROR_ENV" \
        "$PROFILE_SH_SRC|$MIRROR_PROFILE" \
        "$DRIRC_SRC|$MIRROR_DRIRC" \
        "$FEX_JSON_SRC|$MIRROR_FEX" \
        "$BOX64RC_SRC|$MIRROR_BOX64RC" \
        "$UDEV_GPU_SRC|$MIRROR_UDEV_GPU" \
        "$MM_PERF_SRC|$MIRROR_MM_PERF" \
        "$SYSCTL_SCHED_SRC|$MIRROR_SYSCTL_SCHED" \
        "$MPV_CONF_SRC|$MIRROR_MPV_CONF" \
        "$IRQ_AFF_SRC|$MIRROR_IRQ_AFF" \
        "$IRQ_SVC_SRC|$MIRROR_IRQ_SVC" \
        "$UCLAMP_SRC|$MIRROR_UCLAMP" \
        "$UCLAMP_DROPIN_SRC|$MIRROR_UCLAMP_DROPIN" \
        "$ZRAM_GEN_SRC|$MIRROR_ZRAM_GEN" \
        "$ZRAM_RECOMP_SVC_SRC|$MIRROR_ZRAM_RECOMP_SVC" \
        "$ZRAM_RECOMP_TMR_SRC|$MIRROR_ZRAM_RECOMP_TMR" \
        "$SYS_SLICE_A53_SRC|$MIRROR_SYS_SLICE_A53" \
        "$SYNCTHING_DROPIN_SRC|$MIRROR_SYNCTHING_DROPIN" \
        "$KACCESS_AUTOSTART_SRC|$MIRROR_KACCESS_AUTOSTART" \
        "$KWIN_NL_META_SRC|$MIRROR_KWIN_NL_META" \
        "$KWIN_NL_JS_SRC|$MIRROR_KWIN_NL_JS" \
        "$DBUS_NL_SVC_SRC|$MIRROR_DBUS_NL_SVC"
    do
        a="${pair%%|*}"
        b="${pair#*|}"
        if [ ! -f "$b" ] || ! cmp -s "$a" "$b"; then
            echo "ERROR: Mirror missing or mismatch between $a and $b" >&2
            exit 1
        fi
    done

    # Shell syntax validation
    sh -n "$PROFILE_SH_SRC"
    bash -n "$PROFILE_SH_SRC"
    bash -n "$IRQ_AFF_SRC"
    bash -n "$UCLAMP_SRC"
    bash -n "$GAMEMODE_SRC"
    bash -n "$GAMEMODE_CTL_SRC"
    bash -n "$DDR_BOOST_SRC"
    bash -n "$POWER_PROFILE_SRC"
    bash -n "$DOLPHIN_DUO_SRC"
    bash -n "$PS2_DUO_SRC"
    bash -n "$VITA3K_DUO_SRC"
    bash -n "${BASH_SOURCE[0]}"

    # Optional systemd-tmpfiles dry-run parse check
    if command -v systemd-tmpfiles >/dev/null 2>&1; then
        systemd-tmpfiles --dry-run --create "$MM_PERF_SRC" >/dev/null
    fi

    # Optional Node.js syntax check for KWin 6 JS script
    if command -v node >/dev/null 2>&1; then
        node --check "$KWIN_NL_JS_SRC"
    fi

    # Python validation: zero CRLF, environment.d(5) + GLIBC_TUNABLES, box64.box64rc, XML drirc, FEX Config.json, udev, tmpfiles.d, sysctl, mpv, irq-affinity, A53 systemd drop-ins, emulator uclamp, autostart, KWin JS/JSON, D-Bus service, QML
    python3 - \
        "$ENV_CONF_SRC" "$PROFILE_SH_SRC" "$DRIRC_SRC" "$FEX_JSON_SRC" "$UDEV_GPU_SRC" \
        "$MM_PERF_SRC" "$SYSCTL_SCHED_SRC" "$MPV_CONF_SRC" "$IRQ_AFF_SRC" "$IRQ_SVC_SRC" \
        "$KACCESS_AUTOSTART_SRC" "$KWIN_NL_META_SRC" "$KWIN_NL_JS_SRC" "$DBUS_NL_SVC_SRC" \
        "$GAMEMODE_SRC" "$GAMEMODE_CTL_SRC" "$POWER_PROFILE_SRC" "$QML_SELECTOR_SRC" "$QML_POPUP_SRC" "$QML_MAIN_SRC" \
        "$UCLAMP_SRC" "$UCLAMP_DROPIN_SRC" "$ZRAM_GEN_SRC" "$ZRAM_RECOMP_SVC_SRC" "$ZRAM_RECOMP_TMR_SRC" \
        "$BOX64RC_SRC" "$DOLPHIN_DUO_SRC" "$PS2_DUO_SRC" "$VITA3K_DUO_SRC" \
        "${#timerslack_user_srcs[@]}" "${timerslack_user_srcs[@]}" \
        "$SYS_SLICE_A53_SRC" "$SYNCTHING_DROPIN_SRC" "${a53_user_srcs[@]}" <<'PY'
import json
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

(
    env_p, prof_p, drirc_p, fex_p, udev_p,
    mm_p, sysctl_p, mpv_p, irq_aff_p, irq_svc_p,
    kaccess_p, kwin_meta_p, kwin_js_p, dbus_svc_p,
    gm_p, gmctl_p, pprof_p, qml_sel_p, qml_pop_p, qml_main_p,
    uclamp_p, uclamp_dropin_p, zram_gen_p, zram_svc_p, zram_tmr_p,
    box64rc_p, dolphin_p, ps2_p, vita3k_p
) = [Path(p) for p in sys.argv[1:30]]
n_ts = int(sys.argv[30])
timerslack_dropins = [Path(p) for p in sys.argv[31:31 + n_ts]]
a53_dropins = [Path(p) for p in sys.argv[31 + n_ts:]]

all_files = (
    env_p, prof_p, drirc_p, fex_p, udev_p,
    mm_p, sysctl_p, mpv_p, irq_aff_p, irq_svc_p,
    kaccess_p, kwin_meta_p, kwin_js_p, dbus_svc_p,
    gm_p, gmctl_p, pprof_p, qml_sel_p, qml_pop_p, qml_main_p,
    uclamp_p, uclamp_dropin_p, zram_gen_p, zram_svc_p, zram_tmr_p,
    box64rc_p, dolphin_p, ps2_p, vita3k_p,
    *timerslack_dropins,
    *a53_dropins,
)

# 1. Zero CRLF check across all text files
for p in all_files:
    raw = p.read_bytes()
    if b"\r" in raw:
        sys.exit(f"ERROR: CRLF byte found in {p}")
    if not raw.endswith(b"\n"):
        sys.exit(f"ERROR: Missing trailing newline in {p}")

# 2. environment.d(5) strict KEY=VALUE validation (+ profile.d GLIBC_TUNABLES symmetry)
expected_glibc_tunables = (
    "glibc.malloc.arena_max=4:glibc.malloc.tcache_count=64:"
    "glibc.malloc.mmap_threshold=524288:glibc.malloc.trim_threshold=1048576:"
    "glibc.malloc.top_pad=262144:glibc.malloc.hugetlb=1:"
    "glibc.pthread.stack_cache_size=8388608"
)
expected_env = {
    "TU_DEBUG": "noconform",
    "MESA_SHADER_CACHE_MAX_SIZE": "2G",
    "MESA_DISK_CACHE_SINGLE_FILE": "1",
    "MESA_VK_ENABLE_SUBMIT_THREAD": "false",
    "MALLOC_ARENA_MAX": "2",
    "GLIBC_TUNABLES": expected_glibc_tunables,
    "FEX_VECTORTSOENABLED": "0",
    "FEX_MEMCPYSETTSOENABLED": "0",
    "FEX_MULTIBLOCK": "1",
    "FEX_MAXINST": "500",
    "FEX_DYNAMICL1CACHE": "0",
    "FEX_SMCCHECKS": "mtrack",
    "FEX_VOLATILEMETADATA": "1",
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

prof_txt = prof_p.read_text(encoding="utf-8")
expected_prof_line = f'export GLIBC_TUNABLES="${{GLIBC_TUNABLES:-{expected_glibc_tunables}}}"'
if expected_prof_line not in prof_txt.splitlines():
    sys.exit(f"ERROR: {prof_p} missing symmetric GLIBC_TUNABLES export: {expected_prof_line!r}")

# 2b. /etc/box64.box64rc Cortex-A73 [*] section validation (must precede [*setup*])
b64_lines = box64rc_p.read_text(encoding="utf-8").splitlines()
try:
    star_idx = b64_lines.index("[*]")
    setup_idx = b64_lines.index("[*setup*]")
except ValueError as exc:
    sys.exit(f"ERROR: {box64rc_p} missing required section header: {exc}")
if star_idx >= setup_idx:
    sys.exit(f"ERROR: {box64rc_p} global [*] section must precede [*setup*] overrides")
star_kv = {}
for ln in b64_lines[star_idx + 1:]:
    s = ln.strip()
    if s.startswith("["):
        break
    if not s or s.startswith("#"):
        continue
    if "=" in s:
        k, v = s.split("=", 1)
        star_kv[k.strip()] = v.split("#", 1)[0].strip()
expected_b64 = {
    "BOX64_DYNAREC_BIGBLOCK": "2",
    "BOX64_DYNAREC_STRONGMEM": "0",
    "BOX64_DYNAREC_WEAKBARRIER": "2",
    "BOX64_DYNAREC_FASTNAN": "1",
    "BOX64_DYNAREC_FASTROUND": "1",
    "BOX64_DYNAREC_SAFEFLAGS": "0",
    "BOX64_DYNAREC_NATIVEFLAGS": "1",
    "BOX64_DYNAREC_DF": "0",
    "BOX64_DYNAREC_FORWARD": "512",
    "BOX64_DYNAREC_WAIT": "1",
    "BOX64_DYNAREC_ALIGNED_ATOMICS": "0",
    "BOX64_NOBANNER": "1",
}
for k, v in expected_b64.items():
    if star_kv.get(k) != v:
        sys.exit(f"ERROR: {box64rc_p} [*] expected {k}={v!r}, got {star_kv.get(k)!r}")
if star_kv.get("BOX64_DYNAREC_CALLRET") in ("1", "2"):
    sys.exit(f"ERROR: {box64rc_p} [*] must not enable CALLRET=1/2 (regressed A73 int/fp32 -8..-9%)")

# 2c. Standalone emulator wrapper uclamp_min=640 symmetry (C6-4)
for emu_p in (dolphin_p, ps2_p, vita3k_p):
    emu_txt = emu_p.read_text(encoding="utf-8")
    if "uclampset -m 640" not in emu_txt:
        sys.exit(f"ERROR: {emu_p} missing unified uclampset -m 640")
    if "uclampset -m 384" in emu_txt:
        sys.exit(f"ERROR: {emu_p} still contains stale uclampset -m 384")

# 3. drirc strict XML + Mesa 26.3 option allowlist validation
allowed_msm = {
    "mesa_glthread_app_profile",
    "mesa_glthread_driver",
    "disable_conservative_lrz",
    "disable_explicit_sync_heuristic",
    "disable_throttling",
    "dual_color_blend_by_location",
    "heap_memory_percent",
}
allowed_turnip = {
    "disable_conservative_lrz",
    "force_vk_devicename",
    "force_vk_vendor",
    "heap_memory_percent",
    "tu_allow_concurrent_binning",
    "tu_allow_oob_indirect_ubo_loads",
    "tu_autotune_algorithm",
    "tu_dont_care_as_load",
    "tu_dont_reserve_descriptor_set",
    "tu_emulate_alpha_to_coverage",
    "tu_enable_d24s8_border_color_workaround",
    "tu_enable_fast_border_color_for_undefined_formats",
    "tu_enable_softfloat32",
    "tu_ignore_frag_depth_direction",
    "tu_use_tex_coord_round_nearest_even_mode",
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
                sys.exit(f"ERROR: Option {oname!r} not in Mesa 26.3 verified set for driver={drv!r}")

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
    "MaxInst": "500",
    "DynamicL1Cache": "0",
    "SMCChecks": "mtrack",
    "VolatileMetadata": "1",
    "SilentLog": "1",
    "DisableTelemetry": "1",
}
for k, v in expected_fex.items():
    if cfg.get(k) != v:
        sys.exit(f"ERROR: {fex_p} expected Config.{k}={v!r}, got {cfg.get(k)!r}")

# 5. udev 99-duo-gpu-devfreq.rules validation
udev_lines = [l.strip() for l in udev_p.read_text(encoding="utf-8").splitlines() if l.strip() and not l.strip().startswith("#")]
if not any('KERNEL=="5900000.gpu"' in l and 'ATTR{polling_interval}="10"' in l for l in udev_lines):
    sys.exit(f"ERROR: {udev_p} missing expected 5900000.gpu polling_interval=10 rule")

# 6. tmpfiles.d 99-duo-mm-perf.conf validation (THP/mTHP + MGLRU + schedutil + cpuidle + PREEMPT_LAZY + EEVDF)
expected_mm = {
    "/sys/kernel/mm/transparent_hugepage/enabled": "madvise",
    "/sys/kernel/mm/transparent_hugepage/defrag": "defer+madvise",
    "/sys/kernel/mm/transparent_hugepage/shmem_enabled": "within_size",
    "/sys/kernel/mm/transparent_hugepage/hugepages-2048kB/enabled": "always",
    "/sys/kernel/mm/transparent_hugepage/hugepages-512kB/enabled": "always",
    "/sys/kernel/mm/transparent_hugepage/hugepages-64kB/enabled": "always",
    "/sys/kernel/mm/transparent_hugepage/hugepages-16kB/enabled": "madvise",
    "/sys/kernel/mm/transparent_hugepage/khugepaged/scan_sleep_millisecs": "60000",
    "/sys/kernel/mm/transparent_hugepage/khugepaged/alloc_sleep_millisecs": "60000",
    "/sys/kernel/mm/lru_gen/enabled": "7",
    "/sys/kernel/mm/lru_gen/min_ttl_ms": "1000",
    "/sys/devices/system/cpu/cpufreq/policy0/schedutil/rate_limit_us": "500",
    "/sys/devices/system/cpu/cpufreq/policy4/schedutil/rate_limit_us": "500",
    "/sys/devices/system/cpu/cpuidle/current_governor": "teo",
    "/sys/kernel/debug/sched/preempt": "lazy",
    "/sys/kernel/debug/sched/base_slice_ns": "3000000",
    "/sys/kernel/debug/sched/migration_cost_ns": "1000000",
    "/sys/kernel/debug/sched/features": "NO_PLACE_LAG",
}
parsed_mm = {}
for lineno, line in enumerate(mm_p.read_text(encoding="utf-8").splitlines(), 1):
    s = line.strip()
    if not s or s.startswith("#"):
        continue
    parts = s.split()
    if len(parts) != 7 or parts[0] != "w-" or parts[2:6] != ["-", "-", "-", "-"]:
        sys.exit(f"ERROR: Invalid tmpfiles.d line {lineno} in {mm_p}: {line!r}")
    parsed_mm[parts[1]] = parts[6]
for k, v in expected_mm.items():
    if parsed_mm.get(k) != v:
        sys.exit(f"ERROR: {mm_p} expected {k}={v!r}, got {parsed_mm.get(k)!r}")
for forbidden_knob in ("up_rate_limit_us", "down_rate_limit_us"):
    if any(forbidden_knob in k for k in parsed_mm):
        sys.exit(f"ERROR: {mm_p} must not reference non-existent mainline 7.2.11 knob {forbidden_knob!r}")

# 6a. sysctl 99-duo-sched.conf + zram-generator.conf + timerslack drop-ins validation
expected_sysctl = {
    "kernel.sched_energy_aware": "0",
    "kernel.sched_autogroup_enabled": "0",
    "vm.vfs_cache_pressure": "50",
    "vm.dirty_background_bytes": "33554432",
    "vm.dirty_bytes": "134217728",
    "vm.compaction_proactiveness": "0",
    "vm.extfrag_threshold": "750",
    "vm.max_map_count": "1048576",
    "vm.stat_interval": "15",
    "vm.min_free_kbytes": "65536",
    "vm.watermark_boost_factor": "0",
    "vm.watermark_scale_factor": "125",
}
parsed_sysctl = {}
for line in sysctl_p.read_text(encoding="utf-8").splitlines():
    s = line.strip()
    if not s or s.startswith("#"):
        continue
    if "=" not in s:
        sys.exit(f"ERROR: Invalid sysctl line in {sysctl_p}: {line!r}")
    k, v = [x.strip() for x in s.split("=", 1)]
    parsed_sysctl[k] = v
for k, v in expected_sysctl.items():
    if parsed_sysctl.get(k) != v:
        sys.exit(f"ERROR: {sysctl_p} expected {k}={v!r}, got {parsed_sysctl.get(k)!r}")

zram_txt = zram_gen_p.read_text(encoding="utf-8")
if "compression-algorithm = lz4 zstd" not in zram_txt:
    sys.exit(f"ERROR: {zram_gen_p} missing 'compression-algorithm = lz4 zstd'")

uclamp_txt = uclamp_p.read_text(encoding="utf-8")
for required_tok in ("duo-uclamp-late", "--late", "background.slice", "NO_PLACE_LAG", "cpuidle/current_governor"):
    if required_tok not in uclamp_txt:
        sys.exit(f"ERROR: {uclamp_p} missing cold-boot persistence guard {required_tok!r}")
uclamp_dropin_lines = [l.strip() for l in uclamp_dropin_p.read_text(encoding="utf-8").splitlines() if l.strip() and not l.strip().startswith("#")]
if "ExecStartPost=+/usr/local/sbin/duo-apply-uclamp" not in uclamp_dropin_lines:
    sys.exit(f"ERROR: {uclamp_dropin_p} missing ExecStartPost=+/usr/local/sbin/duo-apply-uclamp")

for tp in timerslack_dropins:
    tlines = [l.strip() for l in tp.read_text(encoding="utf-8").splitlines() if l.strip() and not l.strip().startswith("#")]
    if tlines != ["[Service]", "TimerSlackNSec=1us"]:
        sys.exit(f"ERROR: Unexpected timerslack drop-in content in {tp}: {tlines!r}")

# 6b. kaccess.desktop autostart gate validation (R-11: -27 MiB PSS)
kaccess_lines = [l.strip() for l in kaccess_p.read_text(encoding="utf-8").splitlines() if l.strip()]
if kaccess_lines != ["[Desktop Entry]", "Hidden=true"]:
    sys.exit(f"ERROR: Unexpected kaccess.desktop content in {kaccess_p}: {kaccess_lines!r}")

# 7. Global Fullscreen NightLight Guard (KWin 6 metadata.json, main.js, D-Bus service)
kmeta = json.loads(kwin_meta_p.read_text(encoding="utf-8"))
if kmeta.get("KPackageStructure") != "KWin/Script" or kmeta.get("X-Plasma-API") != "javascript":
    sys.exit(f"ERROR: Invalid KWin script metadata in {kwin_meta_p}")
if kmeta.get("KPlugin", {}).get("Id") != "duo-fullscreen-nightlight":
    sys.exit(f"ERROR: Unexpected KPlugin.Id in {kwin_meta_p}")

kjs = kwin_js_p.read_text(encoding="utf-8")
if kjs.count("{") != kjs.count("}") or kjs.count("(") != kjs.count(")") or kjs.count("[") != kjs.count("]"):
    sys.exit(f"ERROR: Unbalanced delimiters in {kwin_js_p}")
for required_tok in ("workspace.windowAdded", "fullScreenChanged", "minimizedChanged", "closed", "org.duolinux.NightLightGuard", "SetFullscreen"):
    if required_tok not in kjs:
        sys.exit(f"ERROR: Missing required token {required_tok!r} in {kwin_js_p}")
for forbidden_tok in ("setInterval", "setTimeout"):
    if forbidden_tok in kjs:
        sys.exit(f"ERROR: Forbidden polling call {forbidden_tok!r} in {kwin_js_p}")

dbus_txt = dbus_svc_p.read_text(encoding="utf-8")
for required_line in ("[D-BUS Service]", "Name=org.duolinux.NightLightGuard", "Exec=/usr/local/bin/duo-fullscreen-nightlightd"):
    if required_line not in dbus_txt.splitlines():
        sys.exit(f"ERROR: Missing {required_line!r} in {dbus_svc_p}")

# 8. QML balanced brace sanity check
for qp in (qml_sel_p, qml_pop_p, qml_main_p):
    qt = qp.read_text(encoding="utf-8")
    if qt.count("{") != qt.count("}") or qt.count("[") != qt.count("]"):
        sys.exit(f"ERROR: Unbalanced brackets/braces in {qp}")

# 9. Systemd A53 CPU isolation drop-ins validation
for dp in a53_dropins:
    parent = dp.parent.name
    if parent in ("plasma-kwin_wayland.service.d", "app.slice.d", "session.slice.d"):
        sys.exit(f"ERROR: Forbidden A53 restriction on {parent}: {dp}")
    lines = [l.strip() for l in dp.read_text(encoding="utf-8").splitlines() if l.strip() and not l.strip().startswith("#")]
    expected_hdr = "[Slice]" if parent.endswith(".slice.d") else "[Service]"
    if not lines or lines[0] != expected_hdr:
        sys.exit(f"ERROR: {dp} must start with {expected_hdr}")
    if "AllowedCPUs=0-3" not in lines:
        sys.exit(f"ERROR: {dp} missing AllowedCPUs=0-3")
    if parent in ("plasma-plasmashell.service.d", "plasma-krunner.service.d"):
        if "AllowedCPUs=" not in lines:
            sys.exit(f"ERROR: {dp} must reset AllowedCPUs= before AllowedCPUs=0-3 to override 10-duo-a73.conf")
    if parent == "syncthing@duo.service.d":
        txt = dp.read_text(encoding="utf-8")
        for req in (
            "AllowedCPUs=0-3",
            "CPUWeight=15",
            "CPUQuota=100%",
            "Nice=19",
            "IOSchedulingClass=idle",
            "IOWeight=15",
            "MemoryHigh=160M",
            "MemoryMax=256M",
            "GOMEMLIMIT=140MiB",
            "GOGC=40",
            "GOMAXPROCS=2",
            "cpu.uclamp.max",
        ):
            if req not in txt:
                sys.exit(f"ERROR: {dp} missing required Syncthing low-resource setting {req!r}")

print(f"Validation PASS: zero CRLF, environment.d(5)+GLIBC_TUNABLES OK, box64.box64rc OK, drirc Mesa 26.3 XML OK, FEX Config.json OK, udev 10ms OK, THP/MGLRU/TEO/LAZY tmpfiles OK, {len(a53_dropins)} A53 isolation + {len(timerslack_dropins)} timerslack drop-ins OK, emulator uclamp=640 OK, KWin NightLight Guard OK, QML OK, mirrors match")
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
        /etc/udev/rules.d \
        /etc/tmpfiles.d \
        /etc/sysctl.d \
        /etc/mpv \
        /etc/systemd/system \
        /etc/xdg/autostart \
        /usr/share/kwin/scripts/duo-fullscreen-nightlight/contents/code \
        /usr/share/dbus-1/services \
        /usr/local/bin \
        /usr/local/sbin

    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/60-duo-gpu.conf" /etc/environment.d/60-duo-gpu.conf
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/duo-gpu.sh" /etc/profile.d/duo-gpu.sh
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/drirc" /etc/drirc
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/Config.json" /etc/fex-emu/Config.json
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/box64.box64rc" /etc/box64.box64rc
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/99-duo-gpu-devfreq.rules" /etc/udev/rules.d/99-duo-gpu-devfreq.rules
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/99-duo-mm-perf.conf" /etc/tmpfiles.d/99-duo-mm-perf.conf
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/99-duo-sched.conf" /etc/sysctl.d/99-duo-sched.conf
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/mpv.conf" /etc/mpv/mpv.conf
    "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/duo-irq-affinity" /usr/local/sbin/duo-irq-affinity
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/duo-irq-affinity.service" /etc/systemd/system/duo-irq-affinity.service
    "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/duo-apply-uclamp" /usr/local/sbin/duo-apply-uclamp
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/zram-generator.conf" /etc/systemd/zram-generator.conf
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/duo-zram-recomp.service" /etc/systemd/system/duo-zram-recomp.service
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/duo-zram-recomp.timer" /etc/systemd/system/duo-zram-recomp.timer
    "${sudo_cmd[@]}" install -d -o root -g root -m 0755 /etc/systemd/system/system.slice.d
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/systemd-system/system.slice.d/10-duo-a53-isolate.conf" /etc/systemd/system/system.slice.d/10-duo-a53-isolate.conf
    "${sudo_cmd[@]}" install -d -o root -g root -m 0755 /etc/systemd/system/user@1000.service.d
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/systemd-system/user@1000.service.d/10-duo-uclamp.conf" /etc/systemd/system/user@1000.service.d/10-duo-uclamp.conf
    "${sudo_cmd[@]}" install -d -o root -g root -m 0755 /etc/systemd/system/syncthing@duo.service.d
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/systemd-system/syncthing@duo.service.d/10-duo-lowres.conf" /etc/systemd/system/syncthing@duo.service.d/10-duo-lowres.conf
    if [ -d "$stage_dir/systemd-user" ]; then
        local _drop_dir _drop_file _rel_dir _base
        for _drop_dir in "$stage_dir"/systemd-user/*.d; do
            [ -d "$_drop_dir" ] || continue
            _rel_dir="$(basename "$_drop_dir")"
            "${sudo_cmd[@]}" install -d -o root -g root -m 0755 "/etc/systemd/user/$_rel_dir"
            for _drop_file in "$_drop_dir"/*.conf; do
                [ -f "$_drop_file" ] || continue
                _base="$(basename "$_drop_file")"
                "${sudo_cmd[@]}" install -o root -g root -m 0644 "$_drop_file" "/etc/systemd/user/$_rel_dir/$_base"
            done
        done
    fi
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/kaccess.desktop" /etc/xdg/autostart/kaccess.desktop
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/duo-fullscreen-nightlight.metadata.json" /usr/share/kwin/scripts/duo-fullscreen-nightlight/metadata.json
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/duo-fullscreen-nightlight.main.js" /usr/share/kwin/scripts/duo-fullscreen-nightlight/contents/code/main.js
    "${sudo_cmd[@]}" install -o root -g root -m 0644 "$stage_dir/org.duolinux.NightLightGuard.service" /usr/share/dbus-1/services/org.duolinux.NightLightGuard.service
    "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/duo-gamemode" /usr/local/bin/duo-gamemode
    "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/duo-gamemode-ctl" /usr/local/sbin/duo-gamemode-ctl
    "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/duo-ddr-boost" /usr/local/bin/duo-ddr-boost
    "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/duo-power-profile" /usr/local/bin/duo-power-profile
    "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/dolphin-duo" /usr/local/bin/dolphin-duo
    "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/ps2-duo" /usr/local/bin/ps2-duo
    "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/vita3k-duo" /usr/local/bin/vita3k-duo

    # Mirror /etc/fex-emu/Config.json into FEX's compiled GLOBAL_DATA_DIRECTORY
    # (/usr/share/fex-emu and /usr/local/share/fex-emu for Wine/Hangover FEX DLLs)
    # when no non-symlink package config occupies those paths.
    if [ -d /usr/share/fex-emu ] && { [ ! -e /usr/share/fex-emu/Config.json ] || [ -L /usr/share/fex-emu/Config.json ]; }; then
        "${sudo_cmd[@]}" ln -sfn /etc/fex-emu/Config.json /usr/share/fex-emu/Config.json
    fi
    "${sudo_cmd[@]}" install -d -o root -g root -m 0755 /usr/local/share/fex-emu
    if [ ! -e /usr/local/share/fex-emu/Config.json ] || [ -L /usr/local/share/fex-emu/Config.json ]; then
        "${sudo_cmd[@]}" ln -sfn /etc/fex-emu/Config.json /usr/local/share/fex-emu/Config.json
    fi

    # Reload udev rules and apply 10 ms Adreno 610 polling immediately when not in an active gamemode boost
    if command -v udevadm >/dev/null 2>&1; then
        "${sudo_cmd[@]}" udevadm control --reload-rules >/dev/null 2>&1 || true
        if [ "$(cat /run/duo-gamemode/refcount 2>/dev/null || echo 0)" = "0" ]; then
            "${sudo_cmd[@]}" udevadm trigger --subsystem-match=devfreq --sysname-match=5900000.gpu >/dev/null 2>&1 || true
        fi
    fi

    # Apply global THP + MGLRU sysfs defaults immediately, neutralize any stale 16 ms tmpfile,
    # and remove legacy duplicate /etc/tmpfiles.d/mglru.conf (now owned by 99-duo-mm-perf.conf).
    if [ -f /etc/tmpfiles.d/duo-gpu-devfreq.conf ] && grep -q 'polling_interval.*16$' /etc/tmpfiles.d/duo-gpu-devfreq.conf 2>/dev/null; then
        "${sudo_cmd[@]}" sed -i 's/polling_interval - - - - 16$/polling_interval - - - - 10/' /etc/tmpfiles.d/duo-gpu-devfreq.conf || true
    fi
    if [ -f /etc/tmpfiles.d/mglru.conf ]; then
        "${sudo_cmd[@]}" rm -f /etc/tmpfiles.d/mglru.conf
    fi
    if command -v systemd-tmpfiles >/dev/null 2>&1; then
        "${sudo_cmd[@]}" systemd-tmpfiles --create /etc/tmpfiles.d/99-duo-mm-perf.conf >/dev/null 2>&1 || true
    fi
    if command -v sysctl >/dev/null 2>&1; then
        "${sudo_cmd[@]}" sysctl -q -p /etc/sysctl.d/99-duo-sched.conf >/dev/null 2>&1 || true
    fi
    if command -v systemctl >/dev/null 2>&1; then
        "${sudo_cmd[@]}" systemctl daemon-reload >/dev/null 2>&1 || true
        "${sudo_cmd[@]}" systemctl set-property --runtime system.slice AllowedCPUs=0-3 >/dev/null 2>&1 || true
        "${sudo_cmd[@]}" systemctl enable duo-irq-affinity.service >/dev/null 2>&1 || true
        "${sudo_cmd[@]}" systemctl restart duo-irq-affinity.service >/dev/null 2>&1 || true
        "${sudo_cmd[@]}" systemctl enable --now duo-zram-recomp.timer >/dev/null 2>&1 || true
    fi
    if [ -x /usr/local/sbin/duo-apply-uclamp ]; then
        "${sudo_cmd[@]}" /usr/local/sbin/duo-apply-uclamp >/dev/null 2>&1 || true
    fi

    # Gate kaccess autostart for user duo too (~27 MiB PSS reclaim, persists across plasma-desktop upgrades)
    if id duo >/dev/null 2>&1 && [ -d /home/duo/.config ]; then
        "${sudo_cmd[@]}" install -d -o duo -g duo -m 0755 /home/duo/.config/autostart
        "${sudo_cmd[@]}" install -o duo -g duo -m 0644 "$stage_dir/kaccess.desktop" /home/duo/.config/autostart/kaccess.desktop
    fi

    # Update Plasma 6 battery plasmoid selector QML if installed for user duo
    local plasmoid_ui="/home/duo/.local/share/plasma/plasmoids/org.kde.plasma.battery/contents/ui"
    if [ -d "$plasmoid_ui" ]; then
        "${sudo_cmd[@]}" install -o duo -g duo -m 0644 "$stage_dir/DuoPerformanceSelector.qml" "$plasmoid_ui/DuoPerformanceSelector.qml"
        "${sudo_cmd[@]}" install -o duo -g duo -m 0644 "$stage_dir/PopupDialog.qml" "$plasmoid_ui/PopupDialog.qml"
        "${sudo_cmd[@]}" install -o duo -g duo -m 0644 "$stage_dir/main.qml" "$plasmoid_ui/main.qml"
    fi

    # Optional ARM64 binaries when staged
    if [ -f "$stage_dir/duo-fan" ]; then
        "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/duo-fan" /usr/local/bin/duo-fan
        "${sudo_cmd[@]}" systemctl try-restart duo-fan >/dev/null 2>&1 || true
    fi
    if [ -f "$stage_dir/duo-controller" ]; then
        "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/duo-controller" /usr/local/bin/duo-controller
    fi
    if [ -f "$stage_dir/duo-fullscreen-nightlightd" ]; then
        "${sudo_cmd[@]}" install -o root -g root -m 0755 "$stage_dir/duo-fullscreen-nightlightd" /usr/local/bin/duo-fullscreen-nightlightd
        pkill -TERM -x duo-fullscreen-nightlightd >/dev/null 2>&1 || true
    fi

    # Enable Global Fullscreen NightLight Guard KWin 6 script cleanly for user duo
    if id duo >/dev/null 2>&1 && [ -d /home/duo/.config ]; then
        local duo_uid duo_bus
        duo_uid="$(id -u duo)"
        duo_bus="unix:path=/run/user/${duo_uid}/bus"
        if command -v kwriteconfig6 >/dev/null 2>&1; then
            if [ "$(id -un)" = "duo" ]; then
                kwriteconfig6 --file /home/duo/.config/kwinrc --group Plugins --key duo-fullscreen-nightlightEnabled true
            else
                sudo -u duo kwriteconfig6 --file /home/duo/.config/kwinrc --group Plugins --key duo-fullscreen-nightlightEnabled true
            fi
        fi
        if [ -S "/run/user/${duo_uid}/bus" ]; then
            local _u_units=(
                background.slice pipewire.service pipewire-pulse.service wireplumber.service
                filter-chain.service dbus.service xdg-desktop-portal.service
                xdg-desktop-portal-kde.service xdg-desktop-portal-gtk.service
                xdg-document-portal.service xdg-permission-store.service
                plasma-kded6.service plasma-ksmserver.service plasma-plasmashell.service
                plasma-krunner.service mpris-proxy.service gcr-ssh-agent.service
                gnome-keyring-daemon.service ssh-agent.service duo-backkey.service
                duo-touch-rclick.service
            )
            local _u_unit
            if [ "$(id -un)" = "duo" ]; then
                DBUS_SESSION_BUS_ADDRESS="$duo_bus" XDG_RUNTIME_DIR="/run/user/${duo_uid}" systemctl --user daemon-reload >/dev/null 2>&1 || true
                for _u_unit in "${_u_units[@]}"; do
                    DBUS_SESSION_BUS_ADDRESS="$duo_bus" XDG_RUNTIME_DIR="/run/user/${duo_uid}" systemctl --user set-property --runtime "$_u_unit" AllowedCPUs=0-3 >/dev/null 2>&1 || true
                done
                DBUS_SESSION_BUS_ADDRESS="$duo_bus" qdbus6 org.kde.KWin /KWin reconfigure >/dev/null 2>&1 || \
                    DBUS_SESSION_BUS_ADDRESS="$duo_bus" busctl --user call org.kde.KWin /KWin org.kde.KWin reconfigure >/dev/null 2>&1 || true
            else
                sudo -u duo env DBUS_SESSION_BUS_ADDRESS="$duo_bus" XDG_RUNTIME_DIR="/run/user/${duo_uid}" systemctl --user daemon-reload >/dev/null 2>&1 || true
                for _u_unit in "${_u_units[@]}"; do
                    sudo -u duo env DBUS_SESSION_BUS_ADDRESS="$duo_bus" XDG_RUNTIME_DIR="/run/user/${duo_uid}" systemctl --user set-property --runtime "$_u_unit" AllowedCPUs=0-3 >/dev/null 2>&1 || true
                done
                sudo -u duo env DBUS_SESSION_BUS_ADDRESS="$duo_bus" XDG_RUNTIME_DIR="/run/user/${duo_uid}" qdbus6 org.kde.KWin /KWin reconfigure >/dev/null 2>&1 || \
                    sudo -u duo env DBUS_SESSION_BUS_ADDRESS="$duo_bus" XDG_RUNTIME_DIR="/run/user/${duo_uid}" busctl --user call org.kde.KWin /KWin org.kde.KWin reconfigure >/dev/null 2>&1 || true
            fi
        fi
    fi

    echo "==> Installed global defaults:"
    sha256sum \
        /etc/environment.d/60-duo-gpu.conf \
        /etc/profile.d/duo-gpu.sh \
        /etc/drirc \
        /etc/fex-emu/Config.json \
        /etc/box64.box64rc \
        /etc/udev/rules.d/99-duo-gpu-devfreq.rules \
        /etc/tmpfiles.d/99-duo-mm-perf.conf \
        /etc/xdg/autostart/kaccess.desktop \
        /usr/share/kwin/scripts/duo-fullscreen-nightlight/metadata.json \
        /usr/share/kwin/scripts/duo-fullscreen-nightlight/contents/code/main.js \
        /usr/share/dbus-1/services/org.duolinux.NightLightGuard.service \
        /usr/local/bin/duo-gamemode \
        /usr/local/sbin/duo-gamemode-ctl \
        /usr/local/bin/duo-power-profile \
        /usr/local/bin/dolphin-duo \
        /usr/local/bin/ps2-duo \
        /usr/local/bin/vita3k-duo

    echo "==> Verifying fresh login shell environment:"
    env -i PATH=/usr/local/bin:/usr/bin:/bin HOME="${HOME:-/root}" bash -lc '
        printf "TU_DEBUG=%s MESA_SHADER_CACHE_MAX_SIZE=%s MESA_DISK_CACHE_SINGLE_FILE=%s MESA_VK_ENABLE_SUBMIT_THREAD=%s MALLOC_ARENA_MAX=%s GLIBC_TUNABLES=%s FEX_VECTORTSOENABLED=%s FEX_MEMCPYSETTSOENABLED=%s FEX_MULTIBLOCK=%s FEX_MAXINST=%s FEX_DYNAMICL1CACHE=%s FEX_SILENTLOG=%s FEX_DISABLETELEMETRY=%s\n" \
            "${TU_DEBUG:-unset}" "${MESA_SHADER_CACHE_MAX_SIZE:-unset}" "${MESA_DISK_CACHE_SINGLE_FILE:-unset}" \
            "${MESA_VK_ENABLE_SUBMIT_THREAD:-unset}" "${MALLOC_ARENA_MAX:-unset}" "${GLIBC_TUNABLES:-unset}" "${FEX_VECTORTSOENABLED:-unset}" \
            "${FEX_MEMCPYSETTSOENABLED:-unset}" "${FEX_MULTIBLOCK:-unset}" "${FEX_MAXINST:-unset}" "${FEX_DYNAMICL1CACHE:-unset}" "${FEX_SILENTLOG:-unset}" "${FEX_DISABLETELEMETRY:-unset}"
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
cp "$BOX64RC_SRC" "$LOCAL_STAGE/box64.box64rc"
cp "$UDEV_GPU_SRC" "$LOCAL_STAGE/99-duo-gpu-devfreq.rules"
cp "$MM_PERF_SRC" "$LOCAL_STAGE/99-duo-mm-perf.conf"
cp "$SYSCTL_SCHED_SRC" "$LOCAL_STAGE/99-duo-sched.conf"
cp "$MPV_CONF_SRC" "$LOCAL_STAGE/mpv.conf"
cp "$IRQ_AFF_SRC" "$LOCAL_STAGE/duo-irq-affinity"
cp "$IRQ_SVC_SRC" "$LOCAL_STAGE/duo-irq-affinity.service"
cp "$UCLAMP_SRC" "$LOCAL_STAGE/duo-apply-uclamp"
cp "$ZRAM_GEN_SRC" "$LOCAL_STAGE/zram-generator.conf"
cp "$ZRAM_RECOMP_SVC_SRC" "$LOCAL_STAGE/duo-zram-recomp.service"
cp "$ZRAM_RECOMP_TMR_SRC" "$LOCAL_STAGE/duo-zram-recomp.timer"
mkdir -p "$LOCAL_STAGE/systemd-system/system.slice.d"
cp "$SYS_SLICE_A53_SRC" "$LOCAL_STAGE/systemd-system/system.slice.d/10-duo-a53-isolate.conf"
mkdir -p "$LOCAL_STAGE/systemd-system/user@1000.service.d"
cp "$UCLAMP_DROPIN_SRC" "$LOCAL_STAGE/systemd-system/user@1000.service.d/10-duo-uclamp.conf"
mkdir -p "$LOCAL_STAGE/systemd-system/syncthing@duo.service.d"
cp "$SYNCTHING_DROPIN_SRC" "$LOCAL_STAGE/systemd-system/syncthing@duo.service.d/10-duo-lowres.conf"
for _rel in "${USER_A53_DROPINS[@]}" "${USER_TIMERSLACK_DROPINS[@]}"; do
    mkdir -p "$LOCAL_STAGE/systemd-user/$(dirname "$_rel")"
    cp "$REPO_ROOT/overlay/etc/systemd/user/$_rel" "$LOCAL_STAGE/systemd-user/$_rel"
done
cp "$KACCESS_AUTOSTART_SRC" "$LOCAL_STAGE/kaccess.desktop"
cp "$KWIN_NL_META_SRC" "$LOCAL_STAGE/duo-fullscreen-nightlight.metadata.json"
cp "$KWIN_NL_JS_SRC" "$LOCAL_STAGE/duo-fullscreen-nightlight.main.js"
cp "$DBUS_NL_SVC_SRC" "$LOCAL_STAGE/org.duolinux.NightLightGuard.service"
cp "$GAMEMODE_SRC" "$LOCAL_STAGE/duo-gamemode"
cp "$GAMEMODE_CTL_SRC" "$LOCAL_STAGE/duo-gamemode-ctl"
cp "$DDR_BOOST_SRC" "$LOCAL_STAGE/duo-ddr-boost"
cp "$POWER_PROFILE_SRC" "$LOCAL_STAGE/duo-power-profile"
cp "$DOLPHIN_DUO_SRC" "$LOCAL_STAGE/dolphin-duo"
cp "$PS2_DUO_SRC" "$LOCAL_STAGE/ps2-duo"
cp "$VITA3K_DUO_SRC" "$LOCAL_STAGE/vita3k-duo"
cp "$QML_SELECTOR_SRC" "$LOCAL_STAGE/DuoPerformanceSelector.qml"
cp "$QML_POPUP_SRC" "$LOCAL_STAGE/PopupDialog.qml"
cp "$QML_MAIN_SRC" "$LOCAL_STAGE/main.qml"

STAGE_FILES=(
    60-duo-gpu.conf
    duo-gpu.sh
    drirc
    Config.json
    box64.box64rc
    99-duo-gpu-devfreq.rules
    99-duo-mm-perf.conf
    99-duo-sched.conf
    mpv.conf
    duo-irq-affinity
    duo-irq-affinity.service
    duo-apply-uclamp
    zram-generator.conf
    duo-zram-recomp.service
    duo-zram-recomp.timer
    systemd-system
    systemd-user
    kaccess.desktop
    duo-fullscreen-nightlight.metadata.json
    duo-fullscreen-nightlight.main.js
    org.duolinux.NightLightGuard.service
    duo-gamemode
    duo-gamemode-ctl
    duo-ddr-boost
    duo-power-profile
    dolphin-duo
    ps2-duo
    vita3k-duo
    DuoPerformanceSelector.qml
    PopupDialog.qml
    main.qml
)
if [ -n "$DUO_FAN_BIN" ]; then
    cp "$DUO_FAN_BIN" "$LOCAL_STAGE/duo-fan"
    STAGE_FILES+=(duo-fan)
fi
if [ -n "$DUO_CTRL_BIN" ]; then
    cp "$DUO_CTRL_BIN" "$LOCAL_STAGE/duo-controller"
    STAGE_FILES+=(duo-controller)
fi
if [ -n "$DUO_NL_GUARD_BIN" ]; then
    cp "$DUO_NL_GUARD_BIN" "$LOCAL_STAGE/duo-fullscreen-nightlightd"
    STAGE_FILES+=(duo-fullscreen-nightlightd)
fi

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

echo "==> Deploying global defaults to $TARGET_HOST (${#STAGE_FILES[@]} items)..."
tar -C "$LOCAL_STAGE" -cf - "${STAGE_FILES[@]}" \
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
    /etc/udev/rules.d \
    /etc/tmpfiles.d \
    /etc/sysctl.d \
    /etc/mpv \
    /etc/systemd/system \
    /etc/xdg/autostart \
    /usr/share/kwin/scripts/duo-fullscreen-nightlight/contents/code \
    /usr/share/dbus-1/services \
    /usr/local/bin \
    /usr/local/sbin

$SUDO install -o root -g root -m 0644 "$STAGE/60-duo-gpu.conf" /etc/environment.d/60-duo-gpu.conf
$SUDO install -o root -g root -m 0644 "$STAGE/duo-gpu.sh" /etc/profile.d/duo-gpu.sh
$SUDO install -o root -g root -m 0644 "$STAGE/drirc" /etc/drirc
$SUDO install -o root -g root -m 0644 "$STAGE/Config.json" /etc/fex-emu/Config.json
$SUDO install -o root -g root -m 0644 "$STAGE/box64.box64rc" /etc/box64.box64rc
$SUDO install -o root -g root -m 0644 "$STAGE/99-duo-gpu-devfreq.rules" /etc/udev/rules.d/99-duo-gpu-devfreq.rules
$SUDO install -o root -g root -m 0644 "$STAGE/99-duo-mm-perf.conf" /etc/tmpfiles.d/99-duo-mm-perf.conf
$SUDO install -o root -g root -m 0644 "$STAGE/99-duo-sched.conf" /etc/sysctl.d/99-duo-sched.conf
$SUDO install -o root -g root -m 0644 "$STAGE/mpv.conf" /etc/mpv/mpv.conf
$SUDO install -o root -g root -m 0755 "$STAGE/duo-irq-affinity" /usr/local/sbin/duo-irq-affinity
$SUDO install -o root -g root -m 0644 "$STAGE/duo-irq-affinity.service" /etc/systemd/system/duo-irq-affinity.service
$SUDO install -o root -g root -m 0755 "$STAGE/duo-apply-uclamp" /usr/local/sbin/duo-apply-uclamp
$SUDO install -o root -g root -m 0644 "$STAGE/zram-generator.conf" /etc/systemd/zram-generator.conf
$SUDO install -o root -g root -m 0644 "$STAGE/duo-zram-recomp.service" /etc/systemd/system/duo-zram-recomp.service
$SUDO install -o root -g root -m 0644 "$STAGE/duo-zram-recomp.timer" /etc/systemd/system/duo-zram-recomp.timer
$SUDO install -d -o root -g root -m 0755 /etc/systemd/system/system.slice.d
$SUDO install -o root -g root -m 0644 "$STAGE/systemd-system/system.slice.d/10-duo-a53-isolate.conf" /etc/systemd/system/system.slice.d/10-duo-a53-isolate.conf
$SUDO install -d -o root -g root -m 0755 /etc/systemd/system/user@1000.service.d
$SUDO install -o root -g root -m 0644 "$STAGE/systemd-system/user@1000.service.d/10-duo-uclamp.conf" /etc/systemd/system/user@1000.service.d/10-duo-uclamp.conf
$SUDO install -d -o root -g root -m 0755 /etc/systemd/system/syncthing@duo.service.d
$SUDO install -o root -g root -m 0644 "$STAGE/systemd-system/syncthing@duo.service.d/10-duo-lowres.conf" /etc/systemd/system/syncthing@duo.service.d/10-duo-lowres.conf
if [ -d "$STAGE/systemd-user" ]; then
    for _drop_dir in "$STAGE"/systemd-user/*.d; do
        [ -d "$_drop_dir" ] || continue
        _rel_dir="$(basename "$_drop_dir")"
        $SUDO install -d -o root -g root -m 0755 "/etc/systemd/user/$_rel_dir"
        for _drop_file in "$_drop_dir"/*.conf; do
            [ -f "$_drop_file" ] || continue
            _base="$(basename "$_drop_file")"
            $SUDO install -o root -g root -m 0644 "$_drop_file" "/etc/systemd/user/$_rel_dir/$_base"
        done
    done
fi
$SUDO install -o root -g root -m 0644 "$STAGE/kaccess.desktop" /etc/xdg/autostart/kaccess.desktop
$SUDO install -o root -g root -m 0644 "$STAGE/duo-fullscreen-nightlight.metadata.json" /usr/share/kwin/scripts/duo-fullscreen-nightlight/metadata.json
$SUDO install -o root -g root -m 0644 "$STAGE/duo-fullscreen-nightlight.main.js" /usr/share/kwin/scripts/duo-fullscreen-nightlight/contents/code/main.js
$SUDO install -o root -g root -m 0644 "$STAGE/org.duolinux.NightLightGuard.service" /usr/share/dbus-1/services/org.duolinux.NightLightGuard.service
$SUDO install -o root -g root -m 0755 "$STAGE/duo-gamemode" /usr/local/bin/duo-gamemode
$SUDO install -o root -g root -m 0755 "$STAGE/duo-gamemode-ctl" /usr/local/sbin/duo-gamemode-ctl
$SUDO install -o root -g root -m 0755 "$STAGE/duo-ddr-boost" /usr/local/bin/duo-ddr-boost
$SUDO install -o root -g root -m 0755 "$STAGE/duo-power-profile" /usr/local/bin/duo-power-profile
$SUDO install -o root -g root -m 0755 "$STAGE/dolphin-duo" /usr/local/bin/dolphin-duo
$SUDO install -o root -g root -m 0755 "$STAGE/ps2-duo" /usr/local/bin/ps2-duo
$SUDO install -o root -g root -m 0755 "$STAGE/vita3k-duo" /usr/local/bin/vita3k-duo

if [ -d /usr/share/fex-emu ] && { [ ! -e /usr/share/fex-emu/Config.json ] || [ -L /usr/share/fex-emu/Config.json ]; }; then
    $SUDO ln -sfn /etc/fex-emu/Config.json /usr/share/fex-emu/Config.json
fi
$SUDO install -d -o root -g root -m 0755 /usr/local/share/fex-emu
if [ ! -e /usr/local/share/fex-emu/Config.json ] || [ -L /usr/local/share/fex-emu/Config.json ]; then
    $SUDO ln -sfn /etc/fex-emu/Config.json /usr/local/share/fex-emu/Config.json
fi

if command -v udevadm >/dev/null 2>&1; then
    $SUDO udevadm control --reload-rules >/dev/null 2>&1 || true
    if [ "$(cat /run/duo-gamemode/refcount 2>/dev/null || echo 0)" = "0" ]; then
        $SUDO udevadm trigger --subsystem-match=devfreq --sysname-match=5900000.gpu >/dev/null 2>&1 || true
    fi
fi

if [ -f /etc/tmpfiles.d/duo-gpu-devfreq.conf ] && grep -q "polling_interval.*16$" /etc/tmpfiles.d/duo-gpu-devfreq.conf 2>/dev/null; then
    $SUDO sed -i "s/polling_interval - - - - 16$/polling_interval - - - - 10/" /etc/tmpfiles.d/duo-gpu-devfreq.conf || true
fi
if [ -f /etc/tmpfiles.d/mglru.conf ]; then
    $SUDO rm -f /etc/tmpfiles.d/mglru.conf
fi
if command -v systemd-tmpfiles >/dev/null 2>&1; then
    $SUDO systemd-tmpfiles --create /etc/tmpfiles.d/99-duo-mm-perf.conf >/dev/null 2>&1 || true
fi
if command -v sysctl >/dev/null 2>&1; then
    $SUDO sysctl -q -p /etc/sysctl.d/99-duo-sched.conf >/dev/null 2>&1 || true
fi
if command -v systemctl >/dev/null 2>&1; then
    $SUDO systemctl daemon-reload >/dev/null 2>&1 || true
    $SUDO systemctl set-property --runtime system.slice AllowedCPUs=0-3 >/dev/null 2>&1 || true
    $SUDO systemctl enable duo-irq-affinity.service >/dev/null 2>&1 || true
    $SUDO systemctl restart duo-irq-affinity.service >/dev/null 2>&1 || true
    $SUDO systemctl enable --now duo-zram-recomp.timer >/dev/null 2>&1 || true
fi
if [ -x /usr/local/sbin/duo-apply-uclamp ]; then
    $SUDO /usr/local/sbin/duo-apply-uclamp >/dev/null 2>&1 || true
fi

if id duo >/dev/null 2>&1 && [ -d /home/duo/.config ]; then
    $SUDO install -d -o duo -g duo -m 0755 /home/duo/.config/autostart
    $SUDO install -o duo -g duo -m 0644 "$STAGE/kaccess.desktop" /home/duo/.config/autostart/kaccess.desktop
fi

PLASMOID_UI="/home/duo/.local/share/plasma/plasmoids/org.kde.plasma.battery/contents/ui"
if [ -d "$PLASMOID_UI" ]; then
    $SUDO install -o duo -g duo -m 0644 "$STAGE/DuoPerformanceSelector.qml" "$PLASMOID_UI/DuoPerformanceSelector.qml"
    $SUDO install -o duo -g duo -m 0644 "$STAGE/PopupDialog.qml" "$PLASMOID_UI/PopupDialog.qml"
    $SUDO install -o duo -g duo -m 0644 "$STAGE/main.qml" "$PLASMOID_UI/main.qml"
fi

if [ -f "$STAGE/duo-fan" ]; then
    $SUDO install -o root -g root -m 0755 "$STAGE/duo-fan" /usr/local/bin/duo-fan
    $SUDO systemctl try-restart duo-fan >/dev/null 2>&1 || true
fi
if [ -f "$STAGE/duo-controller" ]; then
    $SUDO install -o root -g root -m 0755 "$STAGE/duo-controller" /usr/local/bin/duo-controller
fi
if [ -f "$STAGE/duo-fullscreen-nightlightd" ]; then
    $SUDO install -o root -g root -m 0755 "$STAGE/duo-fullscreen-nightlightd" /usr/local/bin/duo-fullscreen-nightlightd
    pkill -TERM -x duo-fullscreen-nightlightd >/dev/null 2>&1 || true
fi

if id duo >/dev/null 2>&1 && [ -d /home/duo/.config ]; then
    DUO_UID="$(id -u duo)"
    DUO_BUS="unix:path=/run/user/${DUO_UID}/bus"
    if command -v kwriteconfig6 >/dev/null 2>&1; then
        if [ "$(id -un)" = "duo" ]; then
            kwriteconfig6 --file /home/duo/.config/kwinrc --group Plugins --key duo-fullscreen-nightlightEnabled true
        else
            sudo -u duo kwriteconfig6 --file /home/duo/.config/kwinrc --group Plugins --key duo-fullscreen-nightlightEnabled true
        fi
    fi
    if [ -S "/run/user/${DUO_UID}/bus" ]; then
        _U_UNITS="background.slice pipewire.service pipewire-pulse.service wireplumber.service filter-chain.service dbus.service xdg-desktop-portal.service xdg-desktop-portal-kde.service xdg-desktop-portal-gtk.service xdg-document-portal.service xdg-permission-store.service plasma-kded6.service plasma-ksmserver.service plasma-plasmashell.service plasma-krunner.service mpris-proxy.service gcr-ssh-agent.service gnome-keyring-daemon.service ssh-agent.service duo-backkey.service duo-touch-rclick.service"
        if [ "$(id -un)" = "duo" ]; then
            DBUS_SESSION_BUS_ADDRESS="$DUO_BUS" XDG_RUNTIME_DIR="/run/user/${DUO_UID}" systemctl --user daemon-reload >/dev/null 2>&1 || true
            for _u_unit in $_U_UNITS; do
                DBUS_SESSION_BUS_ADDRESS="$DUO_BUS" XDG_RUNTIME_DIR="/run/user/${DUO_UID}" systemctl --user set-property --runtime "$_u_unit" AllowedCPUs=0-3 >/dev/null 2>&1 || true
            done
            DBUS_SESSION_BUS_ADDRESS="$DUO_BUS" qdbus6 org.kde.KWin /KWin reconfigure >/dev/null 2>&1 || \
                DBUS_SESSION_BUS_ADDRESS="$DUO_BUS" busctl --user call org.kde.KWin /KWin org.kde.KWin reconfigure >/dev/null 2>&1 || true
        else
            sudo -u duo env DBUS_SESSION_BUS_ADDRESS="$DUO_BUS" XDG_RUNTIME_DIR="/run/user/${DUO_UID}" systemctl --user daemon-reload >/dev/null 2>&1 || true
            for _u_unit in $_U_UNITS; do
                sudo -u duo env DBUS_SESSION_BUS_ADDRESS="$DUO_BUS" XDG_RUNTIME_DIR="/run/user/${DUO_UID}" systemctl --user set-property --runtime "$_u_unit" AllowedCPUs=0-3 >/dev/null 2>&1 || true
            done
            sudo -u duo env DBUS_SESSION_BUS_ADDRESS="$DUO_BUS" XDG_RUNTIME_DIR="/run/user/${DUO_UID}" qdbus6 org.kde.KWin /KWin reconfigure >/dev/null 2>&1 || \
                sudo -u duo env DBUS_SESSION_BUS_ADDRESS="$DUO_BUS" XDG_RUNTIME_DIR="/run/user/${DUO_UID}" busctl --user call org.kde.KWin /KWin org.kde.KWin reconfigure >/dev/null 2>&1 || true
        fi
    fi
fi

echo "==> Installed global defaults on $(hostname):"
sha256sum \
    /etc/environment.d/60-duo-gpu.conf \
    /etc/profile.d/duo-gpu.sh \
    /etc/drirc \
    /etc/fex-emu/Config.json \
    /etc/box64.box64rc \
    /etc/udev/rules.d/99-duo-gpu-devfreq.rules \
    /etc/tmpfiles.d/99-duo-mm-perf.conf \
    /etc/xdg/autostart/kaccess.desktop \
    /usr/share/kwin/scripts/duo-fullscreen-nightlight/metadata.json \
    /usr/share/kwin/scripts/duo-fullscreen-nightlight/contents/code/main.js \
    /usr/share/dbus-1/services/org.duolinux.NightLightGuard.service \
    /usr/local/bin/duo-gamemode \
    /usr/local/sbin/duo-gamemode-ctl \
    /usr/local/bin/duo-power-profile \
    /usr/local/bin/dolphin-duo \
    /usr/local/bin/ps2-duo \
    /usr/local/bin/vita3k-duo

echo "==> Verifying fresh login shell environment:"
env -i PATH=/usr/local/bin:/usr/bin:/bin HOME="${HOME:-/home/duo}" bash -lc '\''
    printf "TU_DEBUG=%s MESA_SHADER_CACHE_MAX_SIZE=%s MESA_DISK_CACHE_SINGLE_FILE=%s MESA_VK_ENABLE_SUBMIT_THREAD=%s MALLOC_ARENA_MAX=%s GLIBC_TUNABLES=%s FEX_VECTORTSOENABLED=%s FEX_MEMCPYSETTSOENABLED=%s FEX_MULTIBLOCK=%s FEX_MAXINST=%s FEX_DYNAMICL1CACHE=%s FEX_SILENTLOG=%s FEX_DISABLETELEMETRY=%s\n" \
        "${TU_DEBUG:-unset}" "${MESA_SHADER_CACHE_MAX_SIZE:-unset}" "${MESA_DISK_CACHE_SINGLE_FILE:-unset}" \
        "${MESA_VK_ENABLE_SUBMIT_THREAD:-unset}" "${MALLOC_ARENA_MAX:-unset}" "${GLIBC_TUNABLES:-unset}" "${FEX_VECTORTSOENABLED:-unset}" \
        "${FEX_MEMCPYSETTSOENABLED:-unset}" "${FEX_MULTIBLOCK:-unset}" "${FEX_MAXINST:-unset}" "${FEX_DYNAMICL1CACHE:-unset}" "${FEX_SILENTLOG:-unset}" "${FEX_DISABLETELEMETRY:-unset}"
'\''
'
echo "==> Done ($TARGET_HOST)."
