#!/usr/bin/env bash
# toolkit/kernel/install-va48-kernel.sh
#
# Merged-/usr safe installer & rollback tool for the Linux 7.2.11-nf-va48
# (48-bit VA + 0095 Adreno 610 950/980/1050 MHz DTB + 0096 GPU devfreq boost)
# kernel, modules, and DTBs on Retroid Pocket Duo Lite (Debian Trixie).
#
# Hard Safety Guards:
#   - Validates modules-7.2.11-nf-va48.tgz strictly contains ONLY
#     usr/lib/modules/7.2.11-nf-va48/... paths (ZERO top-level lib/ paths!).
#   - Asserts [ -L /lib ] BEFORE and AFTER module extraction.
#   - Uses tar --keep-directory-symlink -xzf ... -C / so Debian Trixie's
#     /lib -> usr/lib symlink can NEVER be overwritten.
#   - Creates & SHA-256 verifies /mnt/boot/KERNEL.7.2.11-nf.bak and
#     /mnt/boot/sm6125-retroid-pocket-duo-lite.dtb.950mhz.bak if absent.
#   - Remounts /mnt/boot -o rw ONLY for atomic copy + SHA-256 verify + sync,
#     and ALWAYS remounts /mnt/boot -o ro immediately (including on trap/error).
#   - Runs depmod -a 7.2.11-nf-va48.
#   - NEVER invokes kexec (clean `sudo reboot` only).
#
# Usage:
#   toolkit/kernel/install-va48-kernel.sh --validate-only [--out-dir /root/build-7211-va48/out]
#   toolkit/kernel/install-va48-kernel.sh --stage <950|950-ddrbw|980|1050> [--host duo@10.55.0.1] [--key /root/.ssh/duo_key]
#   toolkit/kernel/install-va48-kernel.sh --rollback [--host duo@10.55.0.1] [--key /root/.ssh/duo_key]
set -euo pipefail

KREL="7.2.11-nf-va48"
OUT_DIR="${DUO_VA48_OUT_DIR:-/root/build-7211-va48/out}"
TARGET_HOST="${DUO_USER_HOST:-duo@10.55.0.1}"
SSH_KEY="${DUO_KEY:-}"
BOOT_DEV="${DUO_BOOT_DEV:-/dev/mmcblk1p88}"
BOOT_MNT="/mnt/boot"
DTB_TARGET_NAME="dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb"
KERNEL_BAK_NAME="KERNEL.7.2.11-nf.bak"
DTB_BAK_NAME="dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb.950mhz.bak"

MODE=""
STAGE_MHZ=""

usage() {
    cat <<'EOF'
Usage: install-va48-kernel.sh [options]

Actions (pick exactly one):
  --validate-only               Validate local kernel, DTBs, and merged-/usr modules tarball only
  --stage <950|950-ddrbw|980|1050>  Install 7.2.11-nf-va48 kernel + modules + selected stage DTB on target
  --rollback                    Restore /mnt/boot/KERNEL.7.2.11-nf.bak and 950 MHz DTB backup on target

Options:
  --host USER@HOST         SSH target (default: duo@10.55.0.1 or $DUO_USER_HOST)
  --key PATH               SSH private key (auto-detects /root/.ssh/duo_ssh_key or /root/.ssh/duo_key)
  --out-dir PATH           Directory containing staged 7.2.11-nf-va48 outputs
                           (default: /root/build-7211-va48/out)
  -h, --help               Show this help message
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --validate-only)
            MODE="validate"
            shift
            ;;
        --stage)
            [ $# -ge 2 ] || { echo "ERROR: --stage requires 950, 980, or 1050" >&2; exit 2; }
            MODE="stage"
            STAGE_MHZ="$2"
            shift 2
            ;;
        --rollback)
            MODE="rollback"
            shift
            ;;
        --host)
            [ $# -ge 2 ] || { echo "ERROR: --host requires USER@HOST" >&2; exit 2; }
            TARGET_HOST="$2"
            shift 2
            ;;
        --key)
            [ $# -ge 2 ] || { echo "ERROR: --key requires a file path" >&2; exit 2; }
            SSH_KEY="$2"
            shift 2
            ;;
        --out-dir)
            [ $# -ge 2 ] || { echo "ERROR: --out-dir requires a directory path" >&2; exit 2; }
            OUT_DIR="$2"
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

if [ -z "$MODE" ]; then
    echo "ERROR: Specify one of --validate-only, --stage <950|980|1050>, or --rollback" >&2
    usage >&2
    exit 2
fi

if [ "$MODE" = "stage" ]; then
    case "$STAGE_MHZ" in
        950|950-ddrbw|980|1050) ;;
        *)
            echo "ERROR: --stage must be one of: 950, 950-ddrbw, 980, 1050 (got: $STAGE_MHZ)" >&2
            exit 2
            ;;
    esac
fi

KERNEL_SRC="$OUT_DIR/KERNEL-${KREL}"
MODULES_SRC="$OUT_DIR/modules-${KREL}.tgz"
DTB_950_SRC="$OUT_DIR/sm6125-retroid-pocket-duo-lite-950mhz-stock.dtb"
DTB_950_DDRBW_SRC="$OUT_DIR/sm6125-retroid-pocket-duo-lite-950mhz-ddrbw.dtb"
DTB_980_SRC="$OUT_DIR/sm6125-retroid-pocket-duo-lite-980mhz.dtb"
DTB_1050_SRC="$OUT_DIR/sm6125-retroid-pocket-duo-lite-1050mhz.dtb"

resolve_dtb_for_stage() {
    case "$1" in
        950)       printf '%s\n' "$DTB_950_SRC" ;;
        950-ddrbw) printf '%s\n' "$DTB_950_DDRBW_SRC" ;;
        980)       printf '%s\n' "$DTB_980_SRC" ;;
        1050)      printf '%s\n' "$DTB_1050_SRC" ;;
        *)         return 1 ;;
    esac
}

validate_local_artifacts() {
    echo "==> Validating ${KREL} artifacts in ${OUT_DIR}..."

    local f
    for f in "$KERNEL_SRC" "$MODULES_SRC" "$DTB_950_SRC" "$DTB_950_DDRBW_SRC" "$DTB_980_SRC" "$DTB_1050_SRC"; do
        if [ ! -f "$f" ] || [ ! -s "$f" ]; then
            echo "ERROR: Missing or empty artifact: $f" >&2
            exit 1
        fi
    done

    # Verify KERNEL is gzip-compressed Image (magic 1f 8b) or ARM64 Image
    local k_magic
    k_magic="$(od -An -tx1 -N2 "$KERNEL_SRC" | tr -d ' \n')"
    if [ "$k_magic" != "1f8b" ]; then
        echo "ERROR: $KERNEL_SRC does not start with gzip magic 1f8b (got: $k_magic)" >&2
        exit 1
    fi

    # Verify all 4 DTBs have valid flattened device tree magic (d0 0d fe ed)
    local d d_magic
    for d in "$DTB_950_SRC" "$DTB_950_DDRBW_SRC" "$DTB_980_SRC" "$DTB_1050_SRC"; do
        d_magic="$(od -An -tx1 -N4 "$d" | tr -d ' \n')"
        if [ "$d_magic" != "d00dfeed" ]; then
            echo "ERROR: $d is not a valid FDT DTB (magic=$d_magic, expected d00dfeed)" >&2
            exit 1
        fi
    done

    # Strict merged-/usr tarball safety audit:
    # EVERY entry must start with usr/lib/modules/7.2.11-nf-va48 and ZERO top-level lib/ paths allowed!
    local tar_list bad_paths total_entries first_entry
    tar_list="$(tar -tzf "$MODULES_SRC")"
    bad_paths="$(printf '%s\n' "$tar_list" | grep -Ev "^usr/lib/modules/${KREL}(/|$)" || true)"
    if [ -n "$bad_paths" ]; then
        echo "ERROR: Unsafe non-merged-/usr paths detected in $MODULES_SRC:" >&2
        printf '%s\n' "$bad_paths" | head -n 10 | sed 's/^/  /' >&2
        echo "       Tarball MUST contain ONLY usr/lib/modules/${KREL}/... to protect /lib -> usr/lib!" >&2
        exit 1
    fi

    total_entries="$(printf '%s\n' "$tar_list" | wc -l | tr -d ' ')"
    first_entry="$(printf '%s\n' "$tar_list" | sed -n '1p')"
    if [ "${total_entries:-0}" -lt 50 ]; then
        echo "ERROR: $MODULES_SRC has suspiciously few entries ($total_entries)" >&2
        exit 1
    fi

    echo "    modules tarball : PASS (${total_entries} entries, first=${first_entry}, ZERO top-level lib/)"
    sha256sum "$KERNEL_SRC" "$MODULES_SRC" "$DTB_950_SRC" "$DTB_950_DDRBW_SRC" "$DTB_980_SRC" "$DTB_1050_SRC"
    echo "==> Validation PASS: ${KREL} kernel, 4 DTBs (950/950-ddrbw/980/1050 MHz), and merged-/usr modules tarball verified."
}

resolve_ssh_opts() {
    if [ -z "$SSH_KEY" ]; then
        for cand in \
            "/root/.ssh/duo_ssh_key" \
            "/root/.ssh/duo_key" \
            "${HOME:-/root}/.ssh/duo_ssh_key" \
            "${HOME:-/root}/.ssh/duo_key"
        do
            if [ -f "$cand" ]; then
                SSH_KEY="$cand"
                break
            fi
        done
    fi

    SSH_OPTS=(-o ConnectTimeout=5 -o BatchMode=yes)
    if [ -n "$SSH_KEY" ]; then
        if [ ! -f "$SSH_KEY" ]; then
            echo "ERROR: SSH key not found: $SSH_KEY" >&2
            exit 1
        fi
        SSH_OPTS+=(-i "$SSH_KEY")
    fi
}

if [ "$MODE" = "validate" ]; then
    validate_local_artifacts
    exit 0
fi

resolve_ssh_opts

if [ "$MODE" = "rollback" ]; then
    echo "==> Rolling back ${TARGET_HOST} to /mnt/boot/${KERNEL_BAK_NAME} + ${DTB_BAK_NAME}..."
    ssh "${SSH_OPTS[@]}" "$TARGET_HOST" \
        "BOOT_DEV='${BOOT_DEV}' BOOT_MNT='${BOOT_MNT}' DTB_TARGET_NAME='${DTB_TARGET_NAME}' KERNEL_BAK_NAME='${KERNEL_BAK_NAME}' DTB_BAK_NAME='${DTB_BAK_NAME}' bash -s" <<'REMOTE_ROLLBACK'
set -euo pipefail

SUDO=""
if [ "$(id -u)" -ne 0 ]; then
    SUDO="sudo"
fi

if [ ! -L /lib ]; then
    echo "ERROR: /lib is NOT a symlink! Refusing to proceed until merged-/usr is healthy." >&2
    exit 1
fi

BOOT_WAS_RW=0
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

if [ ! -s "${BOOT_MNT}/${KERNEL_BAK_NAME}" ]; then
    echo "ERROR: Missing kernel backup ${BOOT_MNT}/${KERNEL_BAK_NAME}" >&2
    exit 1
fi
if [ ! -s "${BOOT_MNT}/${DTB_BAK_NAME}" ]; then
    echo "ERROR: Missing DTB backup ${BOOT_MNT}/${DTB_BAK_NAME}" >&2
    exit 1
fi

BAK_K_SHA="$(sha256sum "${BOOT_MNT}/${KERNEL_BAK_NAME}" | awk '{print $1}')"
BAK_D_SHA="$(sha256sum "${BOOT_MNT}/${DTB_BAK_NAME}" | awk '{print $1}')"

$SUDO mount -o remount,rw "$BOOT_MNT"
BOOT_WAS_RW=1
$SUDO cp -f "${BOOT_MNT}/${KERNEL_BAK_NAME}" "${BOOT_MNT}/KERNEL.rollback.tmp"
$SUDO cp -f "${BOOT_MNT}/${DTB_BAK_NAME}" "${BOOT_MNT}/${DTB_TARGET_NAME}.rollback.tmp"
$SUDO mv -f "${BOOT_MNT}/KERNEL.rollback.tmp" "${BOOT_MNT}/KERNEL"
$SUDO mv -f "${BOOT_MNT}/${DTB_TARGET_NAME}.rollback.tmp" "${BOOT_MNT}/${DTB_TARGET_NAME}"
sync
$SUDO mount -o remount,ro "$BOOT_MNT"
BOOT_WAS_RW=0

CUR_K_SHA="$(sha256sum "${BOOT_MNT}/KERNEL" | awk '{print $1}')"
CUR_D_SHA="$(sha256sum "${BOOT_MNT}/${DTB_TARGET_NAME}" | awk '{print $1}')"
if [ "$CUR_K_SHA" != "$BAK_K_SHA" ] || [ "$CUR_D_SHA" != "$BAK_D_SHA" ]; then
    echo "ERROR: Post-rollback SHA-256 mismatch!" >&2
    exit 1
fi

echo "==> Rollback verified (SHA-256 exact match, /mnt/boot remounted ro):"
echo "    KERNEL : ${CUR_K_SHA}"
echo "    DTB    : ${CUR_D_SHA}"
echo "    /lib   : $(readlink /lib)"
echo "==> Run 'sudo reboot' on target to boot the restored 7.2.11-nf (950 MHz) kernel."
REMOTE_ROLLBACK
    exit 0
fi

# --stage <950|980|1050> mode
validate_local_artifacts

DTB_SRC="$(resolve_dtb_for_stage "$STAGE_MHZ")"
KERNEL_SHA="$(sha256sum "$KERNEL_SRC" | awk '{print $1}')"
MODULES_SHA="$(sha256sum "$MODULES_SRC" | awk '{print $1}')"
DTB_SHA="$(sha256sum "$DTB_SRC" | awk '{print $1}')"

echo "==> Installing ${KREL} (stage=${STAGE_MHZ} MHz DTB) to ${TARGET_HOST}..."
echo "    KERNEL  : ${KERNEL_SRC} (${KERNEL_SHA})"
echo "    DTB     : ${DTB_SRC} (${DTB_SHA})"
echo "    MODULES : ${MODULES_SRC} (${MODULES_SHA})"

LOCAL_STAGE="$(mktemp -d)"
trap 'rm -rf "$LOCAL_STAGE"' EXIT
cp "$KERNEL_SRC" "$LOCAL_STAGE/KERNEL.new"
cp "$DTB_SRC" "$LOCAL_STAGE/dtb.new"
cp "$MODULES_SRC" "$LOCAL_STAGE/modules.tgz"

REMOTE_STAGE="$(ssh "${SSH_OPTS[@]}" "$TARGET_HOST" 'mktemp -d /tmp/va48-install.XXXXXX')"
scp "${SSH_OPTS[@]}" \
    "$LOCAL_STAGE/KERNEL.new" \
    "$LOCAL_STAGE/dtb.new" \
    "$LOCAL_STAGE/modules.tgz" \
    "${TARGET_HOST}:${REMOTE_STAGE}/"

ssh "${SSH_OPTS[@]}" "$TARGET_HOST" \
    "STAGE='${REMOTE_STAGE}' KREL='${KREL}' STAGE_MHZ='${STAGE_MHZ}' BOOT_DEV='${BOOT_DEV}' BOOT_MNT='${BOOT_MNT}' DTB_TARGET_NAME='${DTB_TARGET_NAME}' KERNEL_BAK_NAME='${KERNEL_BAK_NAME}' DTB_BAK_NAME='${DTB_BAK_NAME}' KERNEL_SHA='${KERNEL_SHA}' MODULES_SHA='${MODULES_SHA}' DTB_SHA='${DTB_SHA}' bash -s" <<'REMOTE_INSTALL'
set -euo pipefail

SUDO=""
if [ "$(id -u)" -ne 0 ]; then
    SUDO="sudo"
fi

cleanup_remote() {
    if mountpoint -q "$BOOT_MNT" 2>/dev/null; then
        sync || true
        $SUDO mount -o remount,ro "$BOOT_MNT" 2>/dev/null || true
    fi
    rm -rf "$STAGE"
}
trap cleanup_remote EXIT

# 1. Hard pre-check: Debian Trixie merged-/usr /lib symlink MUST be intact BEFORE touching anything!
if [ ! -L /lib ]; then
    echo "ERROR: Pre-check FAILED — /lib is NOT a symlink! Aborting safely." >&2
    exit 1
fi
LIB_TARGET_BEFORE="$(readlink /lib)"
echo "==> [1/6] Pre-check PASS: /lib -> ${LIB_TARGET_BEFORE}"

# 2. Verify SHA-256 of staged files on device
GOT_K_SHA="$(sha256sum "$STAGE/KERNEL.new" | awk '{print $1}')"
GOT_D_SHA="$(sha256sum "$STAGE/dtb.new" | awk '{print $1}')"
GOT_M_SHA="$(sha256sum "$STAGE/modules.tgz" | awk '{print $1}')"
if [ "$GOT_K_SHA" != "$KERNEL_SHA" ] || [ "$GOT_D_SHA" != "$DTB_SHA" ] || [ "$GOT_M_SHA" != "$MODULES_SHA" ]; then
    echo "ERROR: Transfer SHA-256 mismatch on target! Aborting before touching rootfs or /mnt/boot." >&2
    exit 1
fi
TAR_LIST_REMOTE="$(tar -tzf "$STAGE/modules.tgz")"
BAD_REMOTE="$(printf '%s\n' "$TAR_LIST_REMOTE" | grep -Ev "^usr/lib/modules/${KREL}(/|$)" || true)"
if [ -n "$BAD_REMOTE" ]; then
    echo "ERROR: Refusing unsafe modules tarball with non-usr/lib/modules paths: $(printf '%s\n' "$BAD_REMOTE" | sed -n '1,5p')" >&2
    exit 1
fi
echo "==> [2/6] Staged artifact SHA-256 + merged-/usr tarball paths verified on target."

# 3. Extract modules safely with --keep-directory-symlink + assert [ -L /lib ] AFTER
$SUDO tar --keep-directory-symlink -xzf "$STAGE/modules.tgz" -C /
if [ ! -L /lib ]; then
    echo "CRITICAL ERROR: /lib is no longer a symlink after tar extraction!" >&2
    exit 1
fi
LIB_TARGET_AFTER="$(readlink /lib)"
if [ "$LIB_TARGET_AFTER" != "$LIB_TARGET_BEFORE" ]; then
    echo "CRITICAL ERROR: /lib symlink target changed (${LIB_TARGET_BEFORE} -> ${LIB_TARGET_AFTER})!" >&2
    exit 1
fi
if [ ! -d "/usr/lib/modules/${KREL}" ]; then
    echo "ERROR: /usr/lib/modules/${KREL} not found after extraction!" >&2
    exit 1
fi
echo "==> [3/6] Modules extracted safely; post-check PASS: /lib -> ${LIB_TARGET_AFTER}"

# 4. Build module dependencies for 7.2.11-nf-va48
$SUDO depmod -a "$KREL"
echo "==> [4/6] depmod -a ${KREL} complete."

# 5. Mount /mnt/boot ro -> create backups if absent -> atomic install under brief rw -> immediate ro remount
$SUDO mkdir -p "$BOOT_MNT"
if ! mountpoint -q "$BOOT_MNT"; then
    $SUDO mount -o ro "$BOOT_DEV" "$BOOT_MNT"
fi

NEED_K_BAK=0
NEED_D_BAK=0
[ -s "${BOOT_MNT}/${KERNEL_BAK_NAME}" ] || NEED_K_BAK=1
[ -s "${BOOT_MNT}/${DTB_BAK_NAME}" ] || NEED_D_BAK=1

ORIG_K_SHA=""
ORIG_D_SHA=""
if [ "$NEED_K_BAK" = "1" ]; then
    [ -s "${BOOT_MNT}/KERNEL" ] || { echo "ERROR: Missing existing ${BOOT_MNT}/KERNEL for backup" >&2; exit 1; }
    ORIG_K_SHA="$(sha256sum "${BOOT_MNT}/KERNEL" | awk '{print $1}')"
fi
if [ "$NEED_D_BAK" = "1" ]; then
    [ -s "${BOOT_MNT}/${DTB_TARGET_NAME}" ] || { echo "ERROR: Missing existing ${BOOT_MNT}/${DTB_TARGET_NAME} for backup" >&2; exit 1; }
    ORIG_D_SHA="$(sha256sum "${BOOT_MNT}/${DTB_TARGET_NAME}" | awk '{print $1}')"
fi

$SUDO mount -o remount,rw "$BOOT_MNT"

if [ "$NEED_K_BAK" = "1" ]; then
    $SUDO cp -p "${BOOT_MNT}/KERNEL" "${BOOT_MNT}/${KERNEL_BAK_NAME}"
fi
if [ "$NEED_D_BAK" = "1" ]; then
    $SUDO cp -p "${BOOT_MNT}/${DTB_TARGET_NAME}" "${BOOT_MNT}/${DTB_BAK_NAME}"
fi

$SUDO cp "$STAGE/KERNEL.new" "${BOOT_MNT}/KERNEL.va48.tmp"
$SUDO cp "$STAGE/dtb.new" "${BOOT_MNT}/${DTB_TARGET_NAME}.va48.tmp"
$SUDO mv -f "${BOOT_MNT}/KERNEL.va48.tmp" "${BOOT_MNT}/KERNEL"
$SUDO mv -f "${BOOT_MNT}/${DTB_TARGET_NAME}.va48.tmp" "${BOOT_MNT}/${DTB_TARGET_NAME}"
sync
$SUDO mount -o remount,ro "$BOOT_MNT"

# 6. Verify backups, installed SHA-256, and ro mount flag
if [ "$NEED_K_BAK" = "1" ]; then
    BAK_K_GOT="$(sha256sum "${BOOT_MNT}/${KERNEL_BAK_NAME}" | awk '{print $1}')"
    [ "$BAK_K_GOT" = "$ORIG_K_SHA" ] || { echo "ERROR: Kernel backup SHA-256 mismatch!" >&2; exit 1; }
fi
if [ "$NEED_D_BAK" = "1" ]; then
    BAK_D_GOT="$(sha256sum "${BOOT_MNT}/${DTB_BAK_NAME}" | awk '{print $1}')"
    [ "$BAK_D_GOT" = "$ORIG_D_SHA" ] || { echo "ERROR: DTB backup SHA-256 mismatch!" >&2; exit 1; }
fi
[ -s "${BOOT_MNT}/${KERNEL_BAK_NAME}" ] || { echo "ERROR: Kernel backup missing!" >&2; exit 1; }
[ -s "${BOOT_MNT}/${DTB_BAK_NAME}" ] || { echo "ERROR: DTB backup missing!" >&2; exit 1; }

INST_K_SHA="$(sha256sum "${BOOT_MNT}/KERNEL" | awk '{print $1}')"
INST_D_SHA="$(sha256sum "${BOOT_MNT}/${DTB_TARGET_NAME}" | awk '{print $1}')"
if [ "$INST_K_SHA" != "$KERNEL_SHA" ] || [ "$INST_D_SHA" != "$DTB_SHA" ]; then
    echo "ERROR: Installed /mnt/boot SHA-256 verification FAILED!" >&2
    exit 1
fi

MNT_OPTS="$(awk -v m="$BOOT_MNT" '$2 == m { print $4; exit }' /proc/mounts)"
echo "==> [5/6] /mnt/boot installed, SHA-256 verified, and remounted (${MNT_OPTS}):"
echo "    KERNEL (${KREL})       : ${INST_K_SHA}"
echo "    DTB (${STAGE_MHZ} MHz)         : ${INST_D_SHA}"
echo "    Backup KERNEL              : $(sha256sum "${BOOT_MNT}/${KERNEL_BAK_NAME}" | awk '{print $1}')"
echo "    Backup DTB (950 MHz)       : $(sha256sum "${BOOT_MNT}/${DTB_BAK_NAME}" | awk '{print $1}')"
echo "==> [6/6] Ready! Perform a clean reboot via 'sudo reboot' (NEVER use kexec)."
REMOTE_INSTALL
