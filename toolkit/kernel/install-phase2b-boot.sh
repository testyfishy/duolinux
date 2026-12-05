#!/usr/bin/env bash
# toolkit/kernel/install-phase2b-boot.sh
#
# Safe Phase 2B Boot/DTB installer & rollback tool for Retroid Pocket Duo Lite
# (SM6125, Linux 7.2.11-nf-va48).
#
# Installs:
#   - Untouched original backups (created once, SHA-256 verified):
#       /mnt/boot/dtbs/qcom/sm6125-retroid-pocket-duo-lite-950mhz-ddrbw.dtb.orig
#       /mnt/boot/dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb.bak-pre-p2b
#       /mnt/boot/loader/entries/duolinux.conf.bak-pre-p2b
#   - Phase 2B DTB (C1-5 cache geometry + C2-5 bwmon DDR scaling):
#       /mnt/boot/dtbs/qcom/sm6125-retroid-pocket-duo-lite-phase2b.dtb
#       /mnt/boot/dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb
#   - Boot loader config & entries:
#       /mnt/boot/loader/loader.conf                    (default duolinux.conf)
#       /mnt/boot/loader/entries/duolinux.conf          (Phase 2B DTB + nospectre_v2)
#       /mnt/boot/loader/entries/duolinux-hardened.conf (Original DTB, NO nospectre_v2)
#
# Safety invariants:
#   - Validates DTB magic (d00dfeed) and SHA-256 before & after transfer.
#   - Brief rw remount for atomic temp-file swap + sync, immediate ro remount (with EXIT trap).
#   - NEVER runs kexec; always reboot cleanly with `sync && reboot`.
#
# Usage:
#   toolkit/kernel/install-phase2b-boot.sh --install [--dtb PATH] [--host root@10.55.0.1] [--key PATH]
#   toolkit/kernel/install-phase2b-boot.sh --rollback [--host root@10.55.0.1] [--key PATH]
#   toolkit/kernel/install-phase2b-boot.sh --status   [--host root@10.55.0.1] [--key PATH]
set -euo pipefail

MODE=""
DTB_SRC="${DUO_P2B_DTB:-/root/build-7211-va48/out/sm6125-retroid-pocket-duo-lite-phase2b.dtb}"
TARGET_HOST="${DUO_ROOT_HOST:-root@10.55.0.1}"
SSH_KEY="${DUO_KEY:-}"
BOOT_DEV="${DUO_BOOT_DEV:-/dev/mmcblk1p88}"
BOOT_MNT="/mnt/boot"

usage() {
    cat <<'EOF'
Usage: install-phase2b-boot.sh <--install|--rollback|--status> [options]

Actions (pick exactly one):
  --install          Safely install Phase 2B DTB, duolinux.conf (+nospectre_v2),
                     loader.conf, and duolinux-hardened.conf fallback
  --rollback         Restore pre-Phase-2B DTB & duolinux.conf backups
  --status           Inspect /mnt/boot (mounted ro) files and SHA-256 hashes

Options:
  --dtb PATH         Compiled Phase 2B DTB path
  --host USER@HOST   SSH target (default: root@10.55.0.1)
  --key PATH         SSH private key (auto-detected if omitted)
  -h, --help         Show this help message
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --install)  MODE="install"; shift ;;
        --rollback) MODE="rollback"; shift ;;
        --status)   MODE="status"; shift ;;
        --dtb)      DTB_SRC="${2:?--dtb requires a path}"; shift 2 ;;
        --host)     TARGET_HOST="${2:?--host requires USER@HOST}"; shift 2 ;;
        --key)      SSH_KEY="${2:?--key requires a path}"; shift 2 ;;
        -h|--help)  usage; exit 0 ;;
        *) echo "ERROR: Unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

[ -n "$MODE" ] || { echo "ERROR: Specify --install, --rollback, or --status" >&2; usage >&2; exit 2; }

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

if [ "$MODE" = "status" ]; then
    ssh "${SSH_OPTS[@]}" "$TARGET_HOST" "BOOT_DEV='${BOOT_DEV}' BOOT_MNT='${BOOT_MNT}' bash -s" <<'REMOTE_STATUS'
set -euo pipefail
mkdir -p "$BOOT_MNT"
if ! mountpoint -q "$BOOT_MNT"; then
    mount -o ro "$BOOT_DEV" "$BOOT_MNT"
fi
echo "=== /mnt/boot mount ==="
awk -v m="$BOOT_MNT" '$2 == m { print }' /proc/mounts
echo "=== loader.conf ==="
cat "$BOOT_MNT/loader/loader.conf" 2>/dev/null || echo "(absent)"
echo "=== loader/entries ==="
for f in "$BOOT_MNT"/loader/entries/*; do
    [ -f "$f" ] || continue
    echo "--- $f ---"
    cat "$f"
done
echo "=== Phase 2B DTBs ==="
sha256sum "$BOOT_MNT"/dtbs/qcom/sm6125-retroid-pocket-duo-lite*.dtb* 2>/dev/null | grep -E 'duo-lite\.dtb$|phase2b|orig|bak-pre-p2b' || true
REMOTE_STATUS
    exit 0
fi

if [ "$MODE" = "rollback" ]; then
    ssh "${SSH_OPTS[@]}" "$TARGET_HOST" "BOOT_DEV='${BOOT_DEV}' BOOT_MNT='${BOOT_MNT}' bash -s" <<'REMOTE_ROLLBACK'
set -euo pipefail
remount_ro() {
    if mountpoint -q "$BOOT_MNT" 2>/dev/null; then
        sync || true
        mount -o remount,ro "$BOOT_MNT" 2>/dev/null || true
    fi
}
trap remount_ro EXIT

mkdir -p "$BOOT_MNT"
if ! mountpoint -q "$BOOT_MNT"; then
    mount -o ro "$BOOT_DEV" "$BOOT_MNT"
fi

DTB_BAK="$BOOT_MNT/dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb.bak-pre-p2b"
CONF_BAK="$BOOT_MNT/loader/entries/duolinux.conf.bak-pre-p2b"
[ -s "$DTB_BAK" ] || { echo "ERROR: Missing $DTB_BAK" >&2; exit 1; }
[ -s "$CONF_BAK" ] || { echo "ERROR: Missing $CONF_BAK" >&2; exit 1; }

BAK_D_SHA="$(sha256sum "$DTB_BAK" | awk '{print $1}')"
BAK_C_SHA="$(sha256sum "$CONF_BAK" | awk '{print $1}')"

mount -o remount,rw "$BOOT_MNT"
cp -f "$DTB_BAK" "$BOOT_MNT/dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb.rb.tmp"
mv -f "$BOOT_MNT/dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb.rb.tmp" "$BOOT_MNT/dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb"
cp -f "$CONF_BAK" "$BOOT_MNT/loader/entries/duolinux.conf.rb.tmp"
mv -f "$BOOT_MNT/loader/entries/duolinux.conf.rb.tmp" "$BOOT_MNT/loader/entries/duolinux.conf"
sync
mount -o remount,ro "$BOOT_MNT"

[ "$(sha256sum "$BOOT_MNT/dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb" | awk '{print $1}')" = "$BAK_D_SHA" ]
[ "$(sha256sum "$BOOT_MNT/loader/entries/duolinux.conf" | awk '{print $1}')" = "$BAK_C_SHA" ]
echo "==> Rollback verified (DTB=$BAK_D_SHA, duolinux.conf=$BAK_C_SHA, /mnt/boot ro)."
REMOTE_ROLLBACK
    exit 0
fi

# --install mode
[ -s "$DTB_SRC" ] || { echo "ERROR: Phase 2B DTB missing: $DTB_SRC" >&2; exit 1; }
DTB_MAGIC="$(od -An -tx1 -N4 "$DTB_SRC" | tr -d ' \n')"
[ "$DTB_MAGIC" = "d00dfeed" ] || { echo "ERROR: Invalid FDT magic in $DTB_SRC: $DTB_MAGIC" >&2; exit 1; }
DTB_SHA="$(sha256sum "$DTB_SRC" | awk '{print $1}')"

echo "==> Staging Phase 2B DTB ($DTB_SHA) to $TARGET_HOST"
REMOTE_STAGE="$(ssh "${SSH_OPTS[@]}" "$TARGET_HOST" 'mktemp -d /tmp/duo-p2b-install.XXXXXX')"
scp "${SSH_OPTS[@]}" "$DTB_SRC" "${TARGET_HOST}:${REMOTE_STAGE}/phase2b.dtb"

ssh "${SSH_OPTS[@]}" "$TARGET_HOST" \
    "STAGE='${REMOTE_STAGE}' DTB_SHA='${DTB_SHA}' BOOT_DEV='${BOOT_DEV}' BOOT_MNT='${BOOT_MNT}' bash -s" <<'REMOTE_INSTALL'
set -euo pipefail

cleanup() {
    if mountpoint -q "$BOOT_MNT" 2>/dev/null; then
        sync || true
        mount -o remount,ro "$BOOT_MNT" 2>/dev/null || true
    fi
    rm -rf "$STAGE"
}
trap cleanup EXIT

GOT_SHA="$(sha256sum "$STAGE/phase2b.dtb" | awk '{print $1}')"
if [ "$GOT_SHA" != "$DTB_SHA" ]; then
    echo "ERROR: Transfer SHA-256 mismatch ($GOT_SHA != $DTB_SHA)" >&2
    exit 1
fi

mkdir -p "$BOOT_MNT"
if ! mountpoint -q "$BOOT_MNT"; then
    mount -o ro "$BOOT_DEV" "$BOOT_MNT"
fi

DTB_DIR="$BOOT_MNT/dtbs/qcom"
DTB_ACTIVE="$DTB_DIR/sm6125-retroid-pocket-duo-lite.dtb"
DTB_ORIG="$DTB_DIR/sm6125-retroid-pocket-duo-lite-950mhz-ddrbw.dtb.orig"
DTB_BAK="$DTB_DIR/sm6125-retroid-pocket-duo-lite.dtb.bak-pre-p2b"
DTB_P2B="$DTB_DIR/sm6125-retroid-pocket-duo-lite-phase2b.dtb"

ENTRIES_DIR="$BOOT_MNT/loader/entries"
CONF_MAIN="$ENTRIES_DIR/duolinux.conf"
CONF_BAK="$ENTRIES_DIR/duolinux.conf.bak-pre-p2b"
CONF_HARD="$ENTRIES_DIR/duolinux-hardened.conf"
LOADER_CONF="$BOOT_MNT/loader/loader.conf"

[ -s "$DTB_ACTIVE" ] || { echo "ERROR: Missing active DTB $DTB_ACTIVE" >&2; exit 1; }
[ -s "$CONF_MAIN" ] || { echo "ERROR: Missing $CONF_MAIN" >&2; exit 1; }

NEED_DTB_BAK=0
NEED_CONF_BAK=0
[ -s "$DTB_BAK" ] || NEED_DTB_BAK=1
[ -s "$CONF_BAK" ] || NEED_CONF_BAK=1

ORIG_DTB_SHA=""
ORIG_CONF_SHA=""
if [ "$NEED_DTB_BAK" = "1" ]; then
    ORIG_DTB_SHA="$(sha256sum "$DTB_ACTIVE" | awk '{print $1}')"
else
    ORIG_DTB_SHA="$(sha256sum "$DTB_BAK" | awk '{print $1}')"
fi
if [ "$NEED_CONF_BAK" = "1" ]; then
    ORIG_CONF_SHA="$(sha256sum "$CONF_MAIN" | awk '{print $1}')"
else
    ORIG_CONF_SHA="$(sha256sum "$CONF_BAK" | awk '{print $1}')"
fi

# Extract clean base kernel options from untouched original duolinux.conf (stripped of nospectre_v2 / ssbd=force-off)
BASE_CONF_SRC="$CONF_MAIN"
[ -s "$CONF_BAK" ] && BASE_CONF_SRC="$CONF_BAK"
BASE_OPTS="$(awk '/^options[[:space:]]+/ { $1=""; sub(/^[[:space:]]+/, ""); print; exit }' "$BASE_CONF_SRC" | sed -E 's/(^|[[:space:]])(nospectre_v2|ssbd=force-off)([[:space:]]|$)/ /g; s/(^|[[:space:]])(nospectre_v2|ssbd=force-off)([[:space:]]|$)/ /g; s/[[:space:]]+/ /g; s/^ //; s/ $//')"
if [ -z "$BASE_OPTS" ]; then
    echo "ERROR: Could not parse base options from $BASE_CONF_SRC" >&2
    exit 1
fi

cat > "$STAGE/loader.conf" <<'EOF'
default duolinux.conf
timeout 0
EOF

cat > "$STAGE/duolinux.conf" <<EOF
title      DuoLinux
linux      /KERNEL
initrd     /initrd.img
devicetree /dtbs/qcom/sm6125-retroid-pocket-duo-lite-phase2b.dtb
options    ${BASE_OPTS} nospectre_v2 ssbd=force-off
EOF

cat > "$STAGE/duolinux-hardened.conf" <<EOF
title      DuoLinux (Hardened / Original DTB)
linux      /KERNEL
initrd     /initrd.img
devicetree /dtbs/qcom/sm6125-retroid-pocket-duo-lite-950mhz-ddrbw.dtb.orig
options    ${BASE_OPTS}
EOF

# Brief rw remount -> backups + atomic installs -> sync -> immediate ro remount
mount -o remount,rw "$BOOT_MNT"

if [ "$NEED_DTB_BAK" = "1" ]; then
    cp -p "$DTB_ACTIVE" "$DTB_BAK"
fi
if [ ! -s "$DTB_ORIG" ]; then
    cp -p "$DTB_BAK" "$DTB_ORIG"
fi
if [ "$NEED_CONF_BAK" = "1" ]; then
    cp -p "$CONF_MAIN" "$CONF_BAK"
fi

cp "$STAGE/phase2b.dtb" "${DTB_P2B}.tmp"
mv -f "${DTB_P2B}.tmp" "$DTB_P2B"

cp "$STAGE/phase2b.dtb" "${DTB_ACTIVE}.tmp"
mv -f "${DTB_ACTIVE}.tmp" "$DTB_ACTIVE"

cp "$STAGE/loader.conf" "${LOADER_CONF}.tmp"
mv -f "${LOADER_CONF}.tmp" "$LOADER_CONF"

cp "$STAGE/duolinux.conf" "${CONF_MAIN}.tmp"
mv -f "${CONF_MAIN}.tmp" "$CONF_MAIN"

cp "$STAGE/duolinux-hardened.conf" "${CONF_HARD}.tmp"
mv -f "${CONF_HARD}.tmp" "$CONF_HARD"

sync
mount -o remount,ro "$BOOT_MNT"

# Post-install verification (while mounted ro)
[ "$(sha256sum "$DTB_BAK" | awk '{print $1}')" = "$ORIG_DTB_SHA" ]
[ "$(sha256sum "$DTB_ORIG" | awk '{print $1}')" = "$ORIG_DTB_SHA" ]
[ "$(sha256sum "$CONF_BAK" | awk '{print $1}')" = "$ORIG_CONF_SHA" ]
[ "$(sha256sum "$DTB_P2B" | awk '{print $1}')" = "$DTB_SHA" ]
[ "$(sha256sum "$DTB_ACTIVE" | awk '{print $1}')" = "$DTB_SHA" ]

MNT_OPTS="$(awk -v m="$BOOT_MNT" '$2 == m { print $4; exit }' /proc/mounts)"
echo "==> Phase 2B /mnt/boot install VERIFIED (${MNT_OPTS}):"
echo "    orig/bak DTB SHA-256 : ${ORIG_DTB_SHA}"
echo "    orig conf SHA-256    : ${ORIG_CONF_SHA}"
echo "    Phase 2B DTB SHA-256 : ${DTB_SHA}"
echo "    loader.conf          : $(tr '\n' ' ' < "$LOADER_CONF")"
echo "    duolinux.conf        : $(grep -E '^(title|devicetree|options)' "$CONF_MAIN" | tr '\n' ' ')"
echo "    duolinux-hardened    : $(grep -E '^(title|devicetree|options)' "$CONF_HARD" | tr '\n' ' ')"
REMOTE_INSTALL
