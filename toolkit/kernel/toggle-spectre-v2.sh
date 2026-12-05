#!/usr/bin/env bash
# toolkit/kernel/toggle-spectre-v2.sh
#
# One-command safe toggle for C4-1 (`nospectre_v2`) in
# /mnt/boot/loader/entries/duolinux.conf on Retroid Pocket Duo Lite (SM6125).
#
# Eliminates the 28.80 us Cortex-A73 EL3 TrustZone SMCCC_ARCH_WORKAROUND_1 SMC
# trap on every syscall when --off is set, or restores BTB hardening when --on
# is set. Safely mounts/remounts /mnt/boot (/dev/mmcblk1p88) rw ONLY for the
# atomic temp-file swap + sync, and immediately remounts ro (including on error).
#
# Usage:
#   toolkit/kernel/toggle-spectre-v2.sh --status [--local | --host root@10.55.0.1] [--key PATH]
#   toolkit/kernel/toggle-spectre-v2.sh --off    [--local | --host root@10.55.0.1] [--key PATH]
#   toolkit/kernel/toggle-spectre-v2.sh --on     [--local | --host root@10.55.0.1] [--key PATH]
set -euo pipefail

ACTION=""
MODE="ssh"
TARGET_HOST="${DUO_ROOT_HOST:-root@10.55.0.1}"
SSH_KEY="${DUO_KEY:-}"
BOOT_DEV="${DUO_BOOT_DEV:-/dev/mmcblk1p88}"
BOOT_MNT="/mnt/boot"
ENTRY_REL="loader/entries/duolinux.conf"

usage() {
    cat <<'EOF'
Usage: toggle-spectre-v2.sh <--status|--off|--on> [options]

Actions (pick exactly one):
  --status           Show live Spectre v2 mitigation state and boot entry setting
  --off              Append nospectre_v2 to duolinux.conf (fast syscalls on next reboot)
  --on               Remove nospectre_v2 from duolinux.conf (hardened BTB on next reboot)

Options:
  --local            Run directly on the Duo Lite device (uses sudo if non-root)
  --host USER@HOST   SSH target (default: root@10.55.0.1 or $DUO_ROOT_HOST)
  --key PATH         SSH private key (auto-detects /root/.ssh/duo_key or ~/.ssh/duo_key)
  --boot-dev DEV     Boot FAT32 partition (default: /dev/mmcblk1p88)
  -h, --help         Show this help message
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --status) ACTION="status"; shift ;;
        --off)    ACTION="off"; shift ;;
        --on)     ACTION="on"; shift ;;
        --local)  MODE="local"; shift ;;
        --host)   TARGET_HOST="${2:?--host requires USER@HOST}"; shift 2 ;;
        --key)    SSH_KEY="${2:?--key requires a path}"; shift 2 ;;
        --boot-dev) BOOT_DEV="${2:?--boot-dev requires a device}"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "ERROR: Unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

if [ -z "$ACTION" ]; then
    echo "ERROR: Specify one of --status, --off, or --on" >&2
    usage >&2
    exit 2
fi

REMOTE_BODY=$(cat <<'REMOTE_EOF'
set -euo pipefail

SUDO=""
if [ "$(id -u)" -ne 0 ]; then
    SUDO="sudo"
fi

remount_ro_guard() {
    if mountpoint -q "$BOOT_MNT" 2>/dev/null; then
        sync || true
        $SUDO mount -o remount,ro "$BOOT_MNT" 2>/dev/null || true
    fi
}
trap remount_ro_guard EXIT

$SUDO mkdir -p "$BOOT_MNT"
if ! mountpoint -q "$BOOT_MNT"; then
    $SUDO mount -o ro "$BOOT_DEV" "$BOOT_MNT"
fi

ENTRY="${BOOT_MNT}/${ENTRY_REL}"
if [ ! -f "$ENTRY" ]; then
    echo "ERROR: Boot entry not found: $ENTRY" >&2
    exit 1
fi

show_status() {
    local live_v2 live_v4 live_cmd boot_opts boot_state mnt_opts
    live_v2="$(cat /sys/devices/system/cpu/vulnerabilities/spectre_v2 2>/dev/null || echo unknown)"
    live_v4="$(cat /sys/devices/system/cpu/vulnerabilities/spec_store_bypass 2>/dev/null || echo unknown)"
    live_cmd="$(cat /proc/cmdline 2>/dev/null || echo unknown)"
    boot_opts="$(grep -m1 '^options[[:space:]]' "$ENTRY" || true)"
    if printf '%s\n' "$boot_opts" | grep -Eq '(^|[[:space:]])nospectre_v2([[:space:]]|$)' && \
       printf '%s\n' "$boot_opts" | grep -Eq '(^|[[:space:]])ssbd=force-off([[:space:]]|$)'; then
        boot_state="OFF (nospectre_v2 + ssbd=force-off present in ${ENTRY_REL})"
    elif printf '%s\n' "$boot_opts" | grep -Eq '(^|[[:space:]])nospectre_v2([[:space:]]|$)'; then
        boot_state="PARTIAL (nospectre_v2 only — ssbd=force-off absent in ${ENTRY_REL})"
    else
        boot_state="ON (hardened — nospectre_v2 & ssbd=force-off absent in ${ENTRY_REL})"
    fi
    mnt_opts="$(awk -v m="$BOOT_MNT" '$2 == m { print $4; exit }' /proc/mounts)"
    echo "=== Spectre v2 / v4 (EL3 SMC) Status ==="
    echo "  Live spectre_v2        : ${live_v2}"
    echo "  Live spec_store_bypass : ${live_v4}"
    if printf '%s\n' "$live_cmd" | grep -Eq '(^|[[:space:]])nospectre_v2([[:space:]]|$)' && \
       printf '%s\n' "$live_cmd" | grep -Eq '(^|[[:space:]])ssbd=force-off([[:space:]]|$)'; then
        echo "  Live /proc/cmdline     : nospectre_v2 + ssbd=force-off ACTIVE (0 EL3 SMC traps)"
    else
        echo "  Live /proc/cmdline     : hardened or partial"
    fi
    echo "  Persisted boot entry   : ${boot_state}"
    echo "  /mnt/boot mount        : ${mnt_opts}"
}

if [ "$ACTION" = "status" ]; then
    show_status
    exit 0
fi

TMP_CONF="$(mktemp /tmp/duolinux-spectre.XXXXXX)"
trap 'rm -f "$TMP_CONF"; remount_ro_guard' EXIT

python3 - "$ENTRY" "$TMP_CONF" "$ACTION" <<'PY'
import re, sys

src, dst, action = sys.argv[1], sys.argv[2], sys.argv[3]
lines = open(src, "r", encoding="utf-8").read().splitlines()
out = []
found = False
for ln in lines:
    if re.match(r'^options\s+', ln):
        found = True
        prefix, rest = re.match(r'^(options\s+)(.*)$', ln).groups()
        tokens = [t for t in rest.split() if t not in ("nospectre_v2", "ssbd=force-off")]
        if action == "off":
            tokens.extend(["nospectre_v2", "ssbd=force-off"])
        out.append(prefix + " ".join(tokens))
    else:
        out.append(ln)

if not found:
    raise SystemExit(f"ERROR: No 'options' line found in {src}")

open(dst, "w", encoding="utf-8", newline="\n").write("\n".join(out) + "\n")
PY

NEW_SHA="$(sha256sum "$TMP_CONF" | awk '{print $1}')"

$SUDO mount -o remount,rw "$BOOT_MNT"
$SUDO cp "$TMP_CONF" "${ENTRY}.tmp"
$SUDO mv -f "${ENTRY}.tmp" "$ENTRY"
sync
$SUDO mount -o remount,ro "$BOOT_MNT"

GOT_SHA="$(sha256sum "$ENTRY" | awk '{print $1}')"
if [ "$GOT_SHA" != "$NEW_SHA" ]; then
    echo "ERROR: Post-write SHA-256 mismatch on $ENTRY!" >&2
    exit 1
fi

echo "==> Updated ${ENTRY} (action=--${ACTION}, sha256=${GOT_SHA})"
show_status
echo "==> Clean reboot ('sudo reboot') required for change to take effect."
REMOTE_EOF
)

if [ "$MODE" = "local" ]; then
    ACTION="$ACTION" BOOT_DEV="$BOOT_DEV" BOOT_MNT="$BOOT_MNT" ENTRY_REL="$ENTRY_REL" \
        bash -c "$REMOTE_BODY"
    exit $?
fi

if [ -z "$SSH_KEY" ]; then
    for cand in /root/.ssh/duo_key "$HOME/.ssh/duo_key" /root/.ssh/duo_ssh_key "$HOME/.ssh/duo_ssh_key"; do
        if [ -f "$cand" ]; then
            SSH_KEY="$cand"
            break
        fi
    done
fi

SSH_OPTS=(-o ConnectTimeout=5 -o BatchMode=yes)
if [ -n "$SSH_KEY" ]; then
    [ -f "$SSH_KEY" ] || { echo "ERROR: SSH key not found: $SSH_KEY" >&2; exit 1; }
    SSH_OPTS+=(-i "$SSH_KEY")
fi

B64="$(printf '%s\n' "$REMOTE_BODY" | base64 -w0)"
ssh "${SSH_OPTS[@]}" "$TARGET_HOST" \
    "ACTION='${ACTION}' BOOT_DEV='${BOOT_DEV}' BOOT_MNT='${BOOT_MNT}' ENTRY_REL='${ENTRY_REL}' bash -c \"\$(echo '${B64}' | base64 -d)\""
