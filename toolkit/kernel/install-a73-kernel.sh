#!/usr/bin/env bash
# toolkit/kernel/install-a73-kernel.sh
#
# Merged-/usr safe installer, validator, and rollback tool for the custom lean
# SM6125 Cortex-A73/A53 Linux 7.2.11-nf-va48-a73 kernel on Retroid Pocket Duo Lite
# (Debian Trixie).
#
# Hard Safety Guards:
#   - Validates modules-7.2.11-nf-va48-a73.tgz strictly contains ONLY
#     usr/lib/modules/7.2.11-nf-va48-a73/... paths (ZERO top-level lib/ paths!).
#   - Verifies critical SM6125 modules (videocc-qcs615.ko, gcc-qcs615.ko, zram.ko,
#     venus-dec.ko, venus-core.ko, ath10k_snoc.ko, pwm-fan.ko, rsinput.ko,
#     himax_hx83112a.ko, himax_hx83112b.ko, aw86927.ko) are present in the tarball.
#   - Asserts [ -L /lib ] BEFORE and AFTER `tar --keep-directory-symlink -xzf ... -C /`.
#   - Preserves current 7.2.11-nf-va48 intact as /mnt/boot/KERNEL.7.2.11-nf-va48
#     (SHA-256 verified) AND creates a bootable fallback loader entry:
#     /mnt/boot/loader/entries/duolinux-prev-va48.conf (leaving Phase 2B DTB intact).
#   - Brief rw remount of /mnt/boot ONLY for atomic temp-file swap + sync,
#     with EXIT trap guaranteeing immediate ro remount.
#   - Runs `depmod -a 7.2.11-nf-va48-a73`.
#   - NEVER invokes kexec (clean `sync && reboot` only).
#
# Usage:
#   toolkit/kernel/install-a73-kernel.sh --validate-only [--out-dir /root/duo-build/kernel-a73/out-clang-thinlto]
#   toolkit/kernel/install-a73-kernel.sh --install       [--out-dir PATH] [--host root@10.55.0.1] [--key PATH]
#   toolkit/kernel/install-a73-kernel.sh --rollback      [--host root@10.55.0.1] [--key PATH]
#   toolkit/kernel/install-a73-kernel.sh --status        [--host root@10.55.0.1] [--key PATH]
set -euo pipefail

KREL="${DUO_A73_KREL:-7.2.11-nf-va48-a73}"
OUT_DIR="${DUO_A73_OUT_DIR:-/root/duo-build/kernel-a73/out-clang-thinlto}"
TARGET_HOST="${DUO_ROOT_HOST:-root@10.55.0.1}"
SSH_KEY="${DUO_KEY:-}"
BOOT_DEV="${DUO_BOOT_DEV:-/dev/mmcblk1p88}"
BOOT_MNT="/mnt/boot"
PREV_KERNEL_NAME="${DUO_PREV_KERNEL_NAME:-KERNEL.7.2.11-nf-va48}"
PREV_ENTRY_NAME="${DUO_PREV_ENTRY_NAME:-duolinux-prev-va48.conf}"

MODE=""

usage() {
    cat <<'EOF'
Usage: install-a73-kernel.sh <--validate-only|--install|--rollback|--status> [options]

Actions (pick exactly one):
  --validate-only          Validate local Image, KERNEL (gzip), and merged-/usr modules tarball
  --install                Install 7.2.11-nf-va48-a73 kernel + modules on target, keeping
                           7.2.11-nf-va48 as /mnt/boot/KERNEL.7.2.11-nf-va48 +
                           /mnt/boot/loader/entries/duolinux-prev-va48.conf fallback
  --rollback               Restore /mnt/boot/KERNEL.7.2.11-nf-va48 -> /mnt/boot/KERNEL
  --status                 Read-only inspection of target /mnt/boot kernels and loader entries

Options:
  --out-dir PATH           Directory containing build-a73-kernel.sh outputs
                           (default: /root/duo-build/kernel-a73/out-clang-thinlto)
  --krel STR               Kernel release string (default: 7.2.11-nf-va48-a73)
  --host USER@HOST         SSH target (default: root@10.55.0.1 or $DUO_ROOT_HOST)
  --key PATH               SSH private key (auto-detects /root/.ssh/duo_key or duo_ssh_key)
  -h, --help               Show this help message
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --validate-only) MODE="validate"; shift ;;
        --install)       MODE="install"; shift ;;
        --rollback)      MODE="rollback"; shift ;;
        --status)        MODE="status"; shift ;;
        --out-dir)       OUT_DIR="${2:?--out-dir requires a path}"; shift 2 ;;
        --krel)          KREL="${2:?--krel requires a string}"; shift 2 ;;
        --prev-kernel)   PREV_KERNEL_NAME="${2:?--prev-kernel requires a filename}"; shift 2 ;;
        --prev-entry)    PREV_ENTRY_NAME="${2:?--prev-entry requires a filename}"; shift 2 ;;
        --host)          TARGET_HOST="${2:?--host requires USER@HOST}"; shift 2 ;;
        --key)           SSH_KEY="${2:?--key requires a path}"; shift 2 ;;
        -h|--help)       usage; exit 0 ;;
        *)               echo "ERROR: Unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

[ -n "$MODE" ] || { echo "ERROR: Specify --validate-only, --install, --rollback, or --status" >&2; usage >&2; exit 2; }

KERNEL_SRC="$OUT_DIR/KERNEL-${KREL}"
IMAGE_SRC="$OUT_DIR/Image-${KREL}"
MODULES_SRC="$OUT_DIR/modules-${KREL}.tgz"

validate_local_artifacts() {
    echo "==> Validating ${KREL} artifacts in ${OUT_DIR}..."

    local f
    for f in "$KERNEL_SRC" "$IMAGE_SRC" "$MODULES_SRC"; do
        if [ ! -f "$f" ] || [ ! -s "$f" ]; then
            echo "ERROR: Missing or empty artifact: $f" >&2
            exit 1
        fi
    done

    # Verify KERNEL is gzip-compressed Image (magic 1f 8b)
    local k_magic
    k_magic="$(od -An -tx1 -N2 "$KERNEL_SRC" | tr -d ' \n')"
    if [ "$k_magic" != "1f8b" ]; then
        echo "ERROR: $KERNEL_SRC does not start with gzip magic 1f8b (got: $k_magic)" >&2
        exit 1
    fi

    # Verify uncompressed Image has ARM64 magic ("ARMd" at offset 0x38)
    local img_magic
    img_magic="$(dd if="$IMAGE_SRC" bs=1 skip=56 count=4 2>/dev/null | od -An -tx1 | tr -d ' \n')"
    if [ "$img_magic" != "41524d64" ]; then
        echo "ERROR: $IMAGE_SRC does not have ARM64 magic ARMd at 0x38 (got: $img_magic)" >&2
        exit 1
    fi

    # Verify kernel release string in Image
    local banne
    banner="$(strings "$IMAGE_SRC" | grep -m1 "^Linux version ${KREL}" || true)"
    if [ -z "$banner" ]; then
        echo "ERROR: Kernel banner 'Linux version ${KREL}' not found in $IMAGE_SRC" >&2
        exit 1
    fi

    # Strict merged-/usr tarball safety audit:
    # EVERY entry must start with usr/lib/modules/<KREL> and ZERO top-level lib/ paths!
    local tar_list bad_paths total_entries ko_count first_entry req_mod
    tar_list="$(tar -tzf "$MODULES_SRC")"
    bad_paths="$(printf '%s\n' "$tar_list" | grep -Ev "^usr/lib/modules/${KREL}(/|$)" || true)"
    if [ -n "$bad_paths" ]; then
        echo "ERROR: Unsafe non-merged-/usr paths detected in $MODULES_SRC:" >&2
        printf '%s\n' "$bad_paths" | head -n 10 | sed 's/^/  /' >&2
        echo "       Tarball MUST contain ONLY usr/lib/modules/${KREL}/... to protect /lib -> usr/lib!" >&2
        exit 1
    fi

    for req_mod in videocc-qcs615.ko gcc-qcs615.ko zram.ko ath10k_snoc.ko venus-dec.ko venus-core.ko pwm-fan.ko rsinput.ko himax_hx83112a.ko himax_hx83112b.ko aw86927.ko; do
        if ! printf '%s\n' "$tar_list" | grep -q "/${req_mod}$"; then
            echo "ERROR: Required SM6125 module missing from $MODULES_SRC: $req_mod" >&2
            exit 1
        fi
    done

    total_entries="$(printf '%s\n' "$tar_list" | wc -l | tr -d ' ')"
    ko_count="$(printf '%s\n' "$tar_list" | grep -c '\.ko$' || true)"
    first_entry="$(printf '%s\n' "$tar_list" | sed -n '1p')"
    if [ "${ko_count:-0}" -lt 200 ]; then
        echo "ERROR: $MODULES_SRC has suspiciously few .ko modules ($ko_count)" >&2
        exit 1
    fi

    echo "    banner          : ${banner}"
    echo "    modules tarball : PASS (${total_entries} entries, ${ko_count} .ko, first=${first_entry}, ZERO top-level lib/)"
    sha256sum "$IMAGE_SRC" "$KERNEL_SRC" "$MODULES_SRC"
    echo "==> Validation PASS: ${KREL} kernel and merged-/usr modules tarball verified."
}

resolve_ssh_opts() {
    if [ -z "$SSH_KEY" ]; then
        for cand in \
            "/root/.ssh/duo_key" \
            "/root/.ssh/duo_ssh_key" \
            "${HOME:-/root}/.ssh/duo_key" \
            "${HOME:-/root}/.ssh/duo_ssh_key"
        do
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
}

if [ "$MODE" = "validate" ]; then
    validate_local_artifacts
    exit 0
fi

resolve_ssh_opts

if [ "$MODE" = "status" ]; then
    ssh "${SSH_OPTS[@]}" "$TARGET_HOST" \
        "BOOT_DEV='${BOOT_DEV}' BOOT_MNT='${BOOT_MNT}' PREV_KERNEL_NAME='${PREV_KERNEL_NAME}' PREV_ENTRY_NAME='${PREV_ENTRY_NAME}' bash -s" <<'REMOTE_STATUS'
set -euo pipefail
SUDO=""
[ "$(id -u)" -eq 0 ] || SUDO="sudo"
echo "=== Running kernel ==="
uname -a
cat /proc/cmdline
echo "=== /lib merged-/usr check ==="
ls -ld /lib
$SUDO mkdir -p "$BOOT_MNT"
if ! mountpoint -q "$BOOT_MNT"; then
    $SUDO mount -o ro "$BOOT_DEV" "$BOOT_MNT"
fi
echo "=== /mnt/boot mount & free space ==="
awk -v m="$BOOT_MNT" '$2 == m { print }' /proc/mounts
df -h "$BOOT_MNT"
echo "=== Kernels on /mnt/boot ==="
sha256sum "$BOOT_MNT/KERNEL" "$BOOT_MNT/$PREV_KERNEL_NAME" 2>/dev/null || true
echo "=== loader/entries ==="
for f in "$BOOT_MNT"/loader/loader.conf "$BOOT_MNT"/loader/entries/*.conf; do
    [ -f "$f" ] || continue
    echo "--- $f ---"
    cat "$f"
done
echo "=== Installed /usr/lib/modules ==="
ls -la /usr/lib/modules
REMOTE_STATUS
    exit 0
fi

if [ "$MODE" = "rollback" ]; then
    echo "==> Rolling back ${TARGET_HOST} to /mnt/boot/${PREV_KERNEL_NAME}..."
    ssh "${SSH_OPTS[@]}" "$TARGET_HOST" \
        "BOOT_DEV='${BOOT_DEV}' BOOT_MNT='${BOOT_MNT}' PREV_KERNEL_NAME='${PREV_KERNEL_NAME}' bash -s" <<'REMOTE_ROLLBACK'
set -euo pipefail
SUDO=""
[ "$(id -u)" -eq 0 ] || SUDO="sudo"

if [ ! -L /lib ]; then
    echo "ERROR: /lib is NOT a symlink! Refusing to proceed." >&2
    exit 1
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

if [ ! -s "${BOOT_MNT}/${PREV_KERNEL_NAME}" ]; then
    echo "ERROR: Missing backup kernel ${BOOT_MNT}/${PREV_KERNEL_NAME}" >&2
    exit 1
fi

BAK_SHA="$(sha256sum "${BOOT_MNT}/${PREV_KERNEL_NAME}" | awk '{print $1}')"
$SUDO mount -o remount,rw "$BOOT_MNT"
$SUDO cp -f "${BOOT_MNT}/${PREV_KERNEL_NAME}" "${BOOT_MNT}/KERNEL.rollback.tmp"
$SUDO mv -f "${BOOT_MNT}/KERNEL.rollback.tmp" "${BOOT_MNT}/KERNEL"
sync
$SUDO mount -o remount,ro "$BOOT_MNT"

CUR_SHA="$(sha256sum "${BOOT_MNT}/KERNEL" | awk '{print $1}')"
[ "$CUR_SHA" = "$BAK_SHA" ] || { echo "ERROR: Post-rollback SHA-256 mismatch!" >&2; exit 1; }

echo "==> Rollback verified (SHA-256 exact match, /mnt/boot remounted ro):"
echo "    KERNEL : ${CUR_SHA}"
echo "    /lib   : $(readlink /lib)"
echo "==> Run 'sync && reboot' on target to boot restored 7.2.11-nf-va48."
REMOTE_ROLLBACK
    exit 0
fi

# --install mode
validate_local_artifacts

KERNEL_SHA="$(sha256sum "$KERNEL_SRC" | awk '{print $1}')"
MODULES_SHA="$(sha256sum "$MODULES_SRC" | awk '{print $1}')"

echo "==> Installing ${KREL} to ${TARGET_HOST}..."
echo "    KERNEL  : ${KERNEL_SRC} (${KERNEL_SHA})"
echo "    MODULES : ${MODULES_SRC} (${MODULES_SHA})"

REMOTE_STAGE="$(ssh "${SSH_OPTS[@]}" "$TARGET_HOST" 'mktemp -d /tmp/a73-install.XXXXXX')"
scp "${SSH_OPTS[@]}" \
    "$KERNEL_SRC" \
    "$MODULES_SRC" \
    "${TARGET_HOST}:${REMOTE_STAGE}/"

ssh "${SSH_OPTS[@]}" "$TARGET_HOST" \
    "STAGE='${REMOTE_STAGE}' KREL='${KREL}' BOOT_DEV='${BOOT_DEV}' BOOT_MNT='${BOOT_MNT}' PREV_KERNEL_NAME='${PREV_KERNEL_NAME}' PREV_ENTRY_NAME='${PREV_ENTRY_NAME}' KERNEL_SHA='${KERNEL_SHA}' MODULES_SHA='${MODULES_SHA}' bash -s" <<'REMOTE_INSTALL'
set -euo pipefail

SUDO=""
[ "$(id -u)" -eq 0 ] || SUDO="sudo"

cleanup_remote() {
    if mountpoint -q "$BOOT_MNT" 2>/dev/null; then
        sync || true
        $SUDO mount -o remount,ro "$BOOT_MNT" 2>/dev/null || true
    fi
    rm -rf "$STAGE"
}
trap cleanup_remote EXIT

# 1. Hard pre-check: Debian Trixie merged-/usr /lib symlink MUST be intact!
if [ ! -L /lib ]; then
    echo "ERROR: Pre-check FAILED — /lib is NOT a symlink! Aborting safely." >&2
    exit 1
fi
LIB_TARGET_BEFORE="$(readlink /lib)"
echo "==> [1/6] Pre-check PASS: /lib -> ${LIB_TARGET_BEFORE}"

# 2. Verify SHA-256 and merged-/usr tarball paths on target
GOT_K_SHA="$(sha256sum "$STAGE/KERNEL-${KREL}" | awk '{print $1}')"
GOT_M_SHA="$(sha256sum "$STAGE/modules-${KREL}.tgz" | awk '{print $1}')"
if [ "$GOT_K_SHA" != "$KERNEL_SHA" ] || [ "$GOT_M_SHA" != "$MODULES_SHA" ]; then
    echo "ERROR: Transfer SHA-256 mismatch on target! Aborting." >&2
    exit 1
fi
TAR_LIST_REMOTE="$(tar -tzf "$STAGE/modules-${KREL}.tgz")"
BAD_REMOTE="$(printf '%s\n' "$TAR_LIST_REMOTE" | grep -Ev "^usr/lib/modules/${KREL}(/|$)" || true)"
if [ -n "$BAD_REMOTE" ]; then
    echo "ERROR: Refusing unsafe modules tarball with non-usr/lib/modules paths!" >&2
    exit 1
fi
echo "==> [2/6] Staged artifact SHA-256 + merged-/usr paths verified on target."

# 3. Extract modules safely with --keep-directory-symlink + assert [ -L /lib ] AFTER
$SUDO tar --keep-directory-symlink -xzf "$STAGE/modules-${KREL}.tgz" -C /
if [ ! -L /lib ]; then
    echo "CRITICAL ERROR: /lib is no longer a symlink after tar extraction!" >&2
    exit 1
fi
LIB_TARGET_AFTER="$(readlink /lib)"
if [ "$LIB_TARGET_AFTER" != "$LIB_TARGET_BEFORE" ]; then
    echo "CRITICAL ERROR: /lib symlink target changed (${LIB_TARGET_BEFORE} -> ${LIB_TARGET_AFTER})!" >&2
    exit 1
fi
[ -d "/usr/lib/modules/${KREL}" ] || { echo "ERROR: /usr/lib/modules/${KREL} missing after extraction!" >&2; exit 1; }
echo "==> [3/6] Modules extracted safely; post-check PASS: /lib -> ${LIB_TARGET_AFTER}"

# 4. Run depmod for new kernel release
$SUDO depmod -a "$KREL"
echo "==> [4/6] depmod -a ${KREL} complete."

# 5. Mount /mnt/boot ro -> preserve 7.2.11-nf-va48 backup + fallback boot entry -> atomic KERNEL install -> immediate ro remount
$SUDO mkdir -p "$BOOT_MNT"
if ! mountpoint -q "$BOOT_MNT"; then
    $SUDO mount -o ro "$BOOT_DEV" "$BOOT_MNT"
fi

NEED_BAK=0
ORIG_K_SHA=""
if [ ! -s "${BOOT_MNT}/${PREV_KERNEL_NAME}" ]; then
    NEED_BAK=1
    [ -s "${BOOT_MNT}/KERNEL" ] || { echo "ERROR: Missing existing ${BOOT_MNT}/KERNEL for backup!" >&2; exit 1; }
    ORIG_K_SHA="$(sha256sum "${BOOT_MNT}/KERNEL" | awk '{print $1}')"
fi

# Build fallback loader entry from current duolinux.conf (preserving exact Phase 2B DTB + cmdline)
PREV_LABEL="${PREV_KERNEL_NAME#KERNEL.}"
FALLBACK_ENTRY_TMP="$STAGE/${PREV_ENTRY_NAME}"
if [ -f "${BOOT_MNT}/loader/entries/duolinux.conf" ]; then
    sed \
        -e "s|^title[[:space:]].*|title      DuoLinux (Fallback ${PREV_LABEL})|" \
        -e "s|^linux[[:space:]].*|linux      /${PREV_KERNEL_NAME}|" \
        "${BOOT_MNT}/loader/entries/duolinux.conf" > "$FALLBACK_ENTRY_TMP"
else
    cat > "$FALLBACK_ENTRY_TMP" <<FALLBACK_EOF
title      DuoLinux (Fallback ${PREV_LABEL})
linux      /${PREV_KERNEL_NAME}
initrd     /initrd.img
devicetree /dtbs/qcom/sm6125-retroid-pocket-duo-lite-phase2b.dtb
options    console=tty0 root=LABEL=STORAGE rw rootwait loglevel=7 panic=30 video=efifb:off gpt clk_ignore_unused rdinit=/duo-init boot=LABEL=ROCKNIX disk=LABEL=STORAGE allow_mismatched_32bit_el0 systemd.show_status=1 drm.edid_firmware=DP-1:edid/bottom-screen.bin nospectre_v2 ssbd=force-off
FALLBACK_EOF
fi

$SUDO mount -o remount,rw "$BOOT_MNT"

if [ "$NEED_BAK" = "1" ]; then
    $SUDO cp -p "${BOOT_MNT}/KERNEL" "${BOOT_MNT}/${PREV_KERNEL_NAME}.tmp"
    $SUDO mv -f "${BOOT_MNT}/${PREV_KERNEL_NAME}.tmp" "${BOOT_MNT}/${PREV_KERNEL_NAME}"
fi

$SUDO mkdir -p "${BOOT_MNT}/loader/entries"
$SUDO cp "$FALLBACK_ENTRY_TMP" "${BOOT_MNT}/loader/entries/${PREV_ENTRY_NAME}.tmp"
$SUDO mv -f "${BOOT_MNT}/loader/entries/${PREV_ENTRY_NAME}.tmp" "${BOOT_MNT}/loader/entries/${PREV_ENTRY_NAME}"

$SUDO cp "$STAGE/KERNEL-${KREL}" "${BOOT_MNT}/KERNEL.a73.tmp"
$SUDO mv -f "${BOOT_MNT}/KERNEL.a73.tmp" "${BOOT_MNT}/KERNEL"
sync
$SUDO mount -o remount,ro "$BOOT_MNT"

# 6. Verify backup, fallback entry, installed SHA-256, and ro mount flag
if [ "$NEED_BAK" = "1" ]; then
    BAK_GOT="$(sha256sum "${BOOT_MNT}/${PREV_KERNEL_NAME}" | awk '{print $1}')"
    [ "$BAK_GOT" = "$ORIG_K_SHA" ] || { echo "ERROR: Backup ${PREV_KERNEL_NAME} SHA-256 mismatch!" >&2; exit 1; }
fi
[ -s "${BOOT_MNT}/${PREV_KERNEL_NAME}" ] || { echo "ERROR: Missing ${PREV_KERNEL_NAME}!" >&2; exit 1; }
[ -s "${BOOT_MNT}/loader/entries/${PREV_ENTRY_NAME}" ] || { echo "ERROR: Missing ${PREV_ENTRY_NAME}!" >&2; exit 1; }

INST_K_SHA="$(sha256sum "${BOOT_MNT}/KERNEL" | awk '{print $1}')"
[ "$INST_K_SHA" = "$KERNEL_SHA" ] || { echo "ERROR: Installed /mnt/boot/KERNEL SHA-256 mismatch!" >&2; exit 1; }

MNT_OPTS="$(awk -v m="$BOOT_MNT" '$2 == m { print $4; exit }' /proc/mounts)"
echo "==> [5/6] /mnt/boot installed, SHA-256 verified, and remounted (${MNT_OPTS}):"
echo "    KERNEL (${KREL})       : ${INST_K_SHA}"
echo "    Backup (${PREV_KERNEL_NAME}) : $(sha256sum "${BOOT_MNT}/${PREV_KERNEL_NAME}" | awk '{print $1}')"
echo "    Fallback entry         : /mnt/boot/loader/entries/${PREV_ENTRY_NAME}"
echo "==> [6/6] Ready! Perform a clean reboot via 'sync && reboot' (NEVER use kexec)."
REMOTE_INSTALL
