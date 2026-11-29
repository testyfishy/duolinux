#!/usr/bin/env bash
set -euo pipefail

# Assemble a sanitized, flashable DuoLinux v0.1.0 microSD image (.img.xz)
# from a read-only snapshot of a verified Retroid Pocket Duo Lite device.
# Never modifies files on the live device.

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

VERSION="${DUO_RELEASE_VERSION:-v0.1.0}"
DUO_HOST="${DUO_HOST:-root@10.55.0.1}"
SSH_KEY="${DUO_SSH_KEY:-/root/.ssh/duo_key}"
STAGE="${DUO_STAGE_DIR:-/var/tmp/duolinux-${VERSION}-stage}"
OUT_DIR="$REPO_ROOT/out/release"
IMG_NAME="duolinux-${VERSION}-duol-sd.img"

SSH_OPTS=(-o ConnectTimeout=10 -o BatchMode=yes -o StrictHostKeyChecking=no)
if [ -f "$SSH_KEY" ]; then
    SSH_OPTS+=(-i "$SSH_KEY")
fi

for cmd in ssh scp rsync sgdisk mkfs.vfat fsck.vfat mcopy mmd mkfs.ext4 e2fsck xz openssl sha256sum; do
    command -v "$cmd" >/dev/null 2>&1 || { echo "Missing required tool: $cmd" >&2; exit 1; }
done

echo "==> Preparing staging directory: $STAGE"
if [ "${DUO_REUSE_STAGE:-0}" != "1" ]; then
    rm -rf "$STAGE"
fi
BOOT_DIR="$STAGE/boot"
ROOT="$STAGE/rootfs"
mkdir -p "$BOOT_DIR" "$ROOT" "$OUT_DIR"

cleanup() {
    rm -rf "$STAGE"
}
# Set DUO_KEEP_STAGE=1 for post-mortem debugging; normal runs clean up at end cleanly.

echo "==> Pulling read-only boot artifacts from /dev/mmcblk1p88 on $DUO_HOST..."
ssh -n "${SSH_OPTS[@]}" "$DUO_HOST" '
    set -euo pipefail
    mkdir -p /tmp/.relp88
    mount -o ro /dev/mmcblk1p88 /tmp/.relp88
    trap "umount /tmp/.relp88 2>/dev/null || true; rmdir /tmp/.relp88 2>/dev/null || true" EXIT
    tar -C /tmp/.relp88 -cf - \
        KERNEL \
        initrd.img \
        dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb \
        abl/abl_signed-SM6115.elf \
        abl/backup_abl.sh \
        abl/flash_abl.sh \
        abl/restore_backup_abl.sh \
        abl/README.txt
' | tar -C "$BOOT_DIR" -xf -

echo "==> Rewriting SD initrd.img duo-init to target LABEL=STORAGE (preserving EDID stream)..."
python3 - "$BOOT_DIR/initrd.img" <<'PY'
import gzip, sys

initrd_path = sys.argv[1]

def parse_cpio_raw(raw):
    pos = 0
    streams = []
    while pos < len(raw):
        while pos < len(raw) and raw[pos] == 0:
            pos += 1
        if pos + 6 > len(raw) or raw[pos:pos+6] != b"070701":
            break
        start = pos
        entries = []
        while pos + 110 <= len(raw) and raw[pos:pos+6] == b"070701":
            hdr = raw[pos:pos+110]
            nsize = int(hdr[94:102], 16)
            fsize = int(hdr[54:62], 16)
            name_end = (pos + 110 + nsize + 3) & ~3
            name_padded = raw[pos+110:name_end]
            fname = raw[pos+110:pos+110+nsize-1].decode("utf-8", "replace")
            data = raw[name_end:name_end+fsize]
            pos = (name_end + fsize + 3) & ~3
            entries.append((hdr, name_padded, fname, data))
            if fname == "TRAILER!!!":
                break
        streams.append((start, pos, entries))
    return streams

raw = gzip.decompress(open(initrd_path, "rb").read())
streams = parse_cpio_raw(raw)
assert len(streams) == 2, f"Expected 2 CPIO streams in initrd.img, got {len(streams)}"

out = bytearray()
for hdr, name_padded, fname, data in streams[0][2]:
    h = bytearray(hdr)
    payload = data
    if fname == "duo-init":
        payload = data.replace(b"LABEL=LINUXROOT", b"LABEL=STORAGE").replace(b"grep -i LINUXROOT", b"grep -i STORAGE")
        assert b"LABEL=STORAGE" in payload and b"LINUXROOT" not in payload, "Failed to rewrite duo-init labels"
        h[54:62] = f"{len(payload):08X}".encode("ascii")
    out += h
    out += name_padded
    out += payload
    if len(out) % 4:
        out += b"\x00" * (4 - (len(out) % 4))

if len(out) % 512:
    out += b"\x00" * (512 - (len(out) % 512))

s2_start, s2_end, _ = streams[1]
combined = bytes(out) + raw[s2_start:s2_end]
if len(combined) % 512:
    combined += b"\x00" * (512 - (len(combined) % 512))

with open(initrd_path, "wb") as f:
    f.write(gzip.compress(combined, compresslevel=9, mtime=0))

verify_streams = parse_cpio_raw(gzip.decompress(open(initrd_path, "rb").read()))
assert len(verify_streams) == 2, f"Expected 2 verified CPIO streams, got {len(verify_streams)}"
s1_map = {fname: data for _, _, fname, data in verify_streams[0][2]}
s2_map = {fname: data for _, _, fname, data in verify_streams[1][2]}
assert b"LABEL=STORAGE" in s1_map["duo-init"] and b"LINUXROOT" not in s1_map["duo-init"]
assert "bin/busybox" in s1_map and "dev/console" in s1_map
assert len(s2_map.get("lib/firmware/edid/bottom-screen.bin", b"")) == 128
print(f"SD initrd.img verified cleanly ({len(s1_map)} s1 entries, EDID 128B)")
PY
gunzip -t "$BOOT_DIR/initrd.img"

mkdir -p "$BOOT_DIR/loader/entries" "$BOOT_DIR/extlinux"

BOOT_OPTS="console=tty0 root=LABEL=STORAGE rw rootwait loglevel=7 panic=30 video=efifb:off gpt clk_ignore_unused rdinit=/duo-init boot=LABEL=ROCKNIX disk=LABEL=STORAGE allow_mismatched_32bit_el0 systemd.show_status=1 drm.edid_firmware=DP-1:edid/bottom-screen.bin"

cat > "$BOOT_DIR/loader/entries/duolinux.conf" <<EOF
title      DuoLinux ${VERSION}
linux      /KERNEL
initrd     /initrd.img
options    ${BOOT_OPTS}
EOF

cat > "$BOOT_DIR/extlinux/extlinux.conf" <<EOF
DEFAULT DuoLinux
TIMEOUT 10
LABEL DuoLinux
  LINUX /KERNEL
  FDT /dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb
  INITRD /initrd.img
  APPEND ${BOOT_OPTS}
EOF

echo "==> Syncing sanitized rootfs snapshot from $DUO_HOST..."
rsync -aHAXS --numeric-ids --one-file-system --delete-excluded \
    -e "ssh ${SSH_OPTS[*]}" \
    --exclude='/proc/*' \
    --exclude='/sys/*' \
    --exclude='/dev/*' \
    --exclude='/run/*' \
    --exclude='/tmp/*' \
    --exclude='/mnt/*' \
    --exclude='/media/*' \
    --exclude='/lost+found/*' \
    --exclude='/Android/*' \
    --exclude='/etc/NetworkManager/system-connections/*' \
    --exclude='/var/lib/NetworkManager/*.lease' \
    --exclude='/var/lib/tailscale/*' \
    --exclude='/etc/duo/tailscale.authkey' \
    --exclude='/etc/ssh/ssh_host_*' \
    --exclude='/etc/machine-id' \
    --exclude='/root/*' \
    --exclude='/root/.[!.]*' \
    --exclude='/home/duo/.ssh/*' \
    --exclude='/home/duo/.bash_history' \
    --exclude='/home/duo/.mozilla' \
    --exclude='/home/duo/.cache/*' \
    --exclude='/home/duo/OpenMobileGuac' \
    --exclude='/home/duo/Downloads/*' \
    --exclude='/home/duo/Desktop/*' \
    --exclude='/home/duo/.config/duofin/*' \
    --exclude='/home/duo/.config/kwinrulesrc.bak*' \
    --exclude='/home/duo/.config/pulse/*-cookie' \
    --exclude='/home/duo/.ICEauthority*' \
    --exclude='/home/duo/.Xauthority*' \
    --exclude='/home/duo/.xsession-errors*' \
    --exclude='/home/duo/.local/share/kwalletd' \
    --exclude='/home/duo/.local/share/RecentDocuments' \
    --exclude='/home/duo/.local/share/klipper' \
    --exclude='/home/duo/.local/share/dolphin' \
    --exclude='/home/duo/.local/share/kate' \
    --exclude='/home/duo/.local/share/konsole' \
    --exclude='/home/duo/.local/state/*' \
    --exclude='/usr/local/bin/duo-rescue-shell' \
    --exclude='/usr/local/bin/*.bak*' \
    --exclude='/var/lib/systemd/random-seed' \
    --exclude='/var/lib/dbus/machine-id' \
    --exclude='/var/lib/duo/firstboot.done' \
    --exclude='/var/lib/duo/lastclock' \
    --exclude='/var/log/*' \
    --exclude='/var/cache/apt/archives/*.deb' \
    --exclude='/var/cache/apt/archives/partial/*' \
    --exclude='/var/tmp/*' \
    --exclude='/opt/duo-stt' \
    --exclude='/lib/modules/7.2.0' \
    --exclude='/lib/modules/7.2.0-nf' \
    --exclude='/lib/modules/7.3.5-nf' \
    --exclude='/usr/lib/modules/7.2.0' \
    --exclude='/usr/lib/modules/7.2.0-nf' \
    --exclude='/usr/lib/modules/7.3.5-nf' \
    "$DUO_HOST:/" "$ROOT/"

echo "==> Sanitizing staged rootfs..."
rm -rf \
    "$ROOT/usr/lib/modules/7.2.0" \
    "$ROOT/usr/lib/modules/7.2.0-nf" \
    "$ROOT/usr/lib/modules/7.3.5-nf"
mkdir -p \
    "$ROOT/proc" "$ROOT/sys" "$ROOT/dev" "$ROOT/run" "$ROOT/tmp" \
    "$ROOT/mnt" "$ROOT/media" "$ROOT/boot" \
    "$ROOT/var/log/journal" "$ROOT/var/tmp" "$ROOT/var/cache/apt/archives/partial" \
    "$ROOT/etc/NetworkManager/system-connections" \
    "$ROOT/var/lib/tailscale" "$ROOT/root/.ssh" "$ROOT/home/duo/.ssh"
chmod 1777 "$ROOT/tmp" "$ROOT/var/tmp"
chmod 0700 "$ROOT/root" "$ROOT/root/.ssh" "$ROOT/var/lib/tailscale" "$ROOT/home/duo/.ssh"
chown 1000:1000 "$ROOT/home/duo/.ssh"

: > "$ROOT/etc/machine-id"
chmod 0444 "$ROOT/etc/machine-id"

cat > "$ROOT/etc/fstab" <<'EOF'
LABEL=STORAGE / ext4 defaults,noatime 0 1
tmpfs /tmp tmpfs defaults,nosuid,nodev,size=512M 0 0
EOF

# Install scrubbed duo-dictate without private server IP
install -m 0755 "$REPO_ROOT/out/remote/duo-dictate" "$ROOT/usr/local/bin/duo-dictate"

# Strip legacy duo-rescue-shell invocation from duo-sshfix
if [ -f "$ROOT/usr/local/bin/duo-sshfix" ]; then
    python3 - "$ROOT/usr/local/bin/duo-sshfix" <<'PY'
from pathlib import Path
import re, sys
p = Path(sys.argv[1])
txt = p.read_text(encoding="utf-8")
txt = re.sub(
    r"\n\s*if ! \(ss -ltn .*?duo-rescue-shell.*?\n\s*fi\n",
    "\n",
    txt,
    flags=re.S,
)
p.write_text(txt, encoding="utf-8")
PY
    chmod 0755 "$ROOT/usr/local/bin/duo-sshfix"
fi

# Enable first-boot password SSH login for `duo` (keeping PermitRootLogin no + AllowUsers duo)
cat > "$ROOT/etc/ssh/sshd_config.d/duo.conf" <<'EOF'
PasswordAuthentication yes
KbdInteractiveAuthentication no
PermitRootLogin no
AllowUsers duo
EOF
chmod 0644 "$ROOT/etc/ssh/sshd_config.d/duo.conf"

# Reset `duo` and `root` passwords to default `duo` in staged /etc/shadow
DEFAULT_HASH="$(openssl passwd -6 duo)"
python3 - "$ROOT/etc/shadow" "$DEFAULT_HASH" <<'PY'
from pathlib import Path
import sys
p = Path(sys.argv[1])
h = sys.argv[2]
lines = []
for line in p.read_text(encoding="utf-8").splitlines():
    parts = line.split(":")
    if len(parts) >= 2 and parts[0] in ("root", "duo"):
        parts[1] = h
        line = ":".join(parts)
    lines.append(line)
p.write_text("\n".join(lines) + "\n", encoding="utf-8")
PY
chmod 0640 "$ROOT/etc/shadow"

echo "==> Running automated privacy & integrity audit on staged tree..."
MUST_NOT_EXIST=(
    "$BOOT_DIR/abl/abl_a.img"
    "$BOOT_DIR/abl/abl_b.img"
    "$BOOT_DIR/duolinux-overlay"
    "$ROOT/usr/local/bin/duo-rescue-shell"
    "$ROOT/var/lib/duo/firstboot.done"
    "$ROOT/etc/duo/tailscale.authkey"
    "$ROOT/home/duo/.mozilla"
    "$ROOT/home/duo/OpenMobileGuac"
    "$ROOT/home/duo/.config/duofin/config.json"
    "$ROOT/opt/duo-stt"
)
for p in "${MUST_NOT_EXIST[@]}"; do
    if [ -e "$p" ]; then
        echo "AUDIT FAIL: sensitive/excluded path still exists: $p" >&2
        exit 1
    fi
done

for d in \
    "$ROOT/etc/NetworkManager/system-connections" \
    "$ROOT/var/lib/tailscale" \
    "$ROOT/root/.ssh" \
    "$ROOT/home/duo/.ssh"; do
    if [ -n "$(find "$d" -mindepth 1 -maxdepth 1 2>/dev/null)" ]; then
        echo "AUDIT FAIL: directory is not empty: $d" >&2
        exit 1
    fi
done

if [ -n "$(find "$ROOT/etc/ssh" -maxdepth 1 -name 'ssh_host_*' 2>/dev/null)" ]; then
    echo "AUDIT FAIL: SSH host keys present in staged rootfs" >&2
    exit 1
fi

if [ -s "$ROOT/etc/machine-id" ]; then
    echo "AUDIT FAIL: /etc/machine-id is non-empty" >&2
    exit 1
fi

MOD_DIRS="$(find "$ROOT/lib/modules" -mindepth 1 -maxdepth 1 -printf '%f\n' | sort)"
if [ "$MOD_DIRS" != "7.2.11-nf" ]; then
    echo "AUDIT FAIL: unexpected /lib/modules contents: $MOD_DIRS" >&2
    exit 1
fi

if grep -rnE 'PrivateA|100\.64\.0\.10|192\.168\.1\.33|192\.168\.1\.10|BEGIN OPENSSH PRIVATE KEY|ssh-ed25519|duo-rescue-shell' \
    "$ROOT/etc" "$ROOT/home/duo/.config" "$ROOT/usr/local/bin" "$BOOT_DIR" \
    --exclude-dir=udev 2>/dev/null | grep -v 'tailscale\.authkey\.example'; then
    echo "AUDIT FAIL: sensitive pattern found in staged filesystem" >&2
    exit 1
fi
echo "==> Staged privacy & integrity audit PASSED cleanly."

echo "==> Building FAT32 ROCKNIX boot image (512 MiB)..."
BOOT_IMG="$STAGE/boot.fat"
truncate -s 512M "$BOOT_IMG"
mkfs.vfat -F 32 -n ROCKNIX "$BOOT_IMG" >/dev/null
mcopy -i "$BOOT_IMG" -s "$BOOT_DIR/"* ::/
fsck.vfat -n "$BOOT_IMG"

USED_MB="$(du -sm "$ROOT" | awk '{print $1}')"
ROOT_MB=$(( ((USED_MB + 768 + 63) / 64) * 64 ))
echo "==> Staged rootfs is ${USED_MB} MiB -> creating ${ROOT_MB} MiB ext4 STORAGE image..."
EXT4_IMG="$STAGE/rootfs.ext4"
truncate -s "${ROOT_MB}M" "$EXT4_IMG"
mkfs.ext4 -F -q -L STORAGE -O ^orphan_file -m 0 -d "$ROOT" "$EXT4_IMG"
e2fsck -fn "$EXT4_IMG"

BOOT_SECTORS=$(( 512 * 1024 * 2 ))
ROOT_SECTORS=$(( ROOT_MB * 1024 * 2 ))
START_P1=2048
START_P2=$(( START_P1 + BOOT_SECTORS ))
TOTAL_SECTORS=$(( START_P2 + ROOT_SECTORS + 2048 ))
TOTAL_BYTES=$(( TOTAL_SECTORS * 512 ))

RAW_IMG="$STAGE/$IMG_NAME"
echo "==> Assembling GPT microSD image ($(( TOTAL_BYTES / 1024 / 1024 )) MiB uncompressed)..."
truncate -s "$TOTAL_BYTES" "$RAW_IMG"
sgdisk -o \
    -n "1:${START_P1}:+${BOOT_SECTORS}" -t 1:0700 -c 1:ROCKNIX \
    -n "2:${START_P2}:+${ROOT_SECTORS}" -t 2:8300 -c 2:STORAGE \
    -A 1:set:2 \
    "$RAW_IMG" >/dev/null
sgdisk -v "$RAW_IMG"

dd if="$BOOT_IMG" of="$RAW_IMG" bs=512 seek="$START_P1" conv=notrunc status=none
dd if="$EXT4_IMG" of="$RAW_IMG" bs=512 seek="$START_P2" conv=notrunc status=none

rm -f "$BOOT_IMG" "$EXT4_IMG"

echo "==> Calculating uncompressed SHA-256 and compressing ${IMG_NAME}.xz..."
RAW_SHA="$(sha256sum "$RAW_IMG" | awk '{print $1}')"
RAW_BYTES="$(stat -c %s "$RAW_IMG")"

OUT_XZ="$OUT_DIR/${IMG_NAME}.xz"
xz -T0 -6 -c "$RAW_IMG" > "$OUT_XZ"
XZ_SHA="$(sha256sum "$OUT_XZ" | awk '{print $1}')"
XZ_BYTES="$(stat -c %s "$OUT_XZ")"

(
    cd "$OUT_DIR"
    printf "%s  %s\n" "$XZ_SHA" "${IMG_NAME}.xz" > SHA256SUMS
    printf "# Uncompressed %s (%s bytes): sha256 %s\n" "$IMG_NAME" "$RAW_BYTES" "$RAW_SHA" >> SHA256SUMS
)

echo "=== RELEASE IMAGE COMPLETE ==="
ls -lh "$OUT_XZ" "$OUT_DIR/SHA256SUMS"
cat "$OUT_DIR/SHA256SUMS"
echo "COMPRESSED_BYTES=$XZ_BYTES"

if [ "${DUO_KEEP_STAGE:-0}" != "1" ]; then
    cleanup
fi
