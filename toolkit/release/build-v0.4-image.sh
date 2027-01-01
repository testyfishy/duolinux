#!/usr/bin/env bash
set -euo pipefail

# Assemble a sanitized, flashable DuoLinux v0.4.0 microSD image (.img.xz)
# from a strictly read-only snapshot of a verified Retroid Pocket Duo Lite device.
# Never modifies any file on the live device.

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

VERSION="${DUO_RELEASE_VERSION:-v0.4.0}"
DUO_HOST="${DUO_HOST:-root@10.55.0.1}"
SSH_KEY="${DUO_SSH_KEY:-/root/.ssh/duo_key}"
STAGE="${DUO_STAGE_DIR:-/var/tmp/duolinux-${VERSION}-stage}"
OUT_DIR="$REPO_ROOT/out/release/${VERSION}"
IMG_NAME="duolinux-${VERSION}-duol-sd.img"
ACTIVE_KVER="7.3.11-nf-va48-a73"
ACTIVE_DTB_REL="dtbs/qcom/sm6125-retroid-pocket-duo-lite-phase2b.dtb"
CANON_DTB_REL="dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb"
SPLIT_THRESHOLD_BYTES=$((1850 * 1024 * 1024))

SSH_OPTS=(-o ConnectTimeout=10 -o BatchMode=yes -o StrictHostKeyChecking=no)
if [ -f "$SSH_KEY" ]; then
    SSH_OPTS+=(-i "$SSH_KEY")
fi

for cmd in ssh scp rsync sgdisk mkfs.vfat fsck.vfat mcopy mmd mkfs.ext4 e2fsck xz gunzip openssl sha256sum split python3; do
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
        dtbs/qcom/sm6125-retroid-pocket-duo-lite-phase2b.dtb \
        dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb \
        abl/abl_signed-SM6115.elf \
        abl/backup_abl.sh \
        abl/flash_abl.sh \
        abl/restore_backup_abl.sh \
        abl/README.txt
' | tar -C "$BOOT_DIR" -xf -
scp -q "${SSH_OPTS[@]}" "$DUO_HOST:/lib/firmware/edid/bottom-screen.bin" "$STAGE/bottom-screen.bin"

echo "==> Rewriting SD initrd.img duo-init to target LABEL=STORAGE (preserving/embedding EDID stream)..."
python3 - "$BOOT_DIR/initrd.img" "$STAGE/bottom-screen.bin" <<'PY'
import gzip, sys

initrd_path = sys.argv[1]
edid_path = sys.argv[2]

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

def make_cpio_entry(ino, mode, nlink, name, payload=b""):
    name_b = name.encode("ascii") + b"\x00"
    hdr = (
        f"070701{ino:08X}{mode:08X}{0:08X}{0:08X}{nlink:08X}{0:08X}"
        f"{len(payload):08X}{0:08X}{0:08X}{0:08X}{0:08X}{len(name_b):08X}{0:08X}"
    ).encode("ascii")
    entry = bytearray(hdr + name_b)
    while len(entry) % 4:
        entry += b"\x00"
    entry += payload
    while len(entry) % 4:
        entry += b"\x00"
    return bytes(entry)

def build_edid_stream(edid_bytes):
    assert len(edid_bytes) == 128, f"Expected 128-byte EDID, got {len(edid_bytes)}"
    s = bytearray()
    s += make_cpio_entry(1, 0o040755, 2, "lib")
    s += make_cpio_entry(2, 0o040755, 2, "lib/firmware")
    s += make_cpio_entry(3, 0o040755, 2, "lib/firmware/edid")
    s += make_cpio_entry(4, 0o100644, 1, "lib/firmware/edid/bottom-screen.bin", edid_bytes)
    s += make_cpio_entry(0, 0, 1, "TRAILER!!!")
    return bytes(s)

raw = gzip.decompress(open(initrd_path, "rb").read())
streams = parse_cpio_raw(raw)
assert len(streams) in (1, 2), f"Expected 1 or 2 CPIO streams in initrd.img, got {len(streams)}"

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

if len(streams) == 2:
    s2_start, s2_end, _ = streams[1]
    s2_raw = raw[s2_start:s2_end]
else:
    s2_raw = build_edid_stream(open(edid_path, "rb").read())

combined = bytes(out) + s2_raw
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

BOOT_OPTS_HARDENED="console=tty0 root=LABEL=STORAGE rw rootwait loglevel=7 panic=30 video=efifb:off gpt clk_ignore_unused rdinit=/duo-init boot=LABEL=ROCKNIX disk=LABEL=STORAGE allow_mismatched_32bit_el0 systemd.show_status=1 drm.edid_firmware=DP-1:edid/bottom-screen.bin"
BOOT_OPTS_DEFAULT="${BOOT_OPTS_HARDENED} nospectre_v2 ssbd=force-off"

cat > "$BOOT_DIR/loader/loader.conf" <<'EOF'
default duolinux.conf
timeout 0
EOF

cat > "$BOOT_DIR/loader/entries/duolinux.conf" <<EOF
title      DuoLinux ${VERSION}
linux      /KERNEL
initrd     /initrd.img
devicetree /${ACTIVE_DTB_REL}
options    ${BOOT_OPTS_DEFAULT}
EOF

cat > "$BOOT_DIR/loader/entries/duolinux-hardened.conf" <<EOF
title      DuoLinux ${VERSION} (Hardened)
linux      /KERNEL
initrd     /initrd.img
devicetree /${ACTIVE_DTB_REL}
options    ${BOOT_OPTS_HARDENED}
EOF

cat > "$BOOT_DIR/extlinux/extlinux.conf" <<EOF
DEFAULT DuoLinux
TIMEOUT 10
LABEL DuoLinux
  LINUX /KERNEL
  FDT /${ACTIVE_DTB_REL}
  INITRD /initrd.img
  APPEND ${BOOT_OPTS_DEFAULT}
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
    --exclude='/ENABLE' \
    --exclude='/etc/NetworkManager/system-connections/*' \
    --exclude='/var/lib/NetworkManager/*.lease' \
    --exclude='/var/lib/tailscale/*' \
    --exclude='/var/lib/bluetooth/*' \
    --exclude='/etc/duo/tailscale.authkey' \
    --exclude='/etc/ssh/ssh_host_*' \
    --exclude='/etc/machine-id' \
    --exclude='/etc/.resolv.conf*' \
    --exclude='/root/*' \
    --exclude='/root/.[!.]*' \
    --exclude='/home/duo/.ssh/*' \
    --exclude='/home/duo/.bash_history' \
    --exclude='/home/duo/.*_history' \
    --exclude='/home/duo/.sudo_as_admin_successful' \
    --exclude='/home/duo/.mozilla' \
    --exclude='/home/duo/.cache/*' \
    --exclude='/home/duo/.var/*' \
    --exclude='/home/duo/DuoLibrary' \
    --exclude='/home/duo/DuoLibrary/*' \
    --exclude='/home/duo/OpenMobileGuac' \
    --exclude='/home/duo/Ports*' \
    --exclude='/home/duo/Games*' \
    --exclude='/home/duo/_bench_tmp*' \
    --exclude='/home/duo/3dmark*' \
    --exclude='/home/duo/Downloads/*' \
    --exclude='/home/duo/.config/duostack*' \
    --exclude='/home/duo/.config/duofin*' \
    --exclude='/home/duo/.config/duoread*' \
    --exclude='/home/duo/.config/duomanga*' \
    --exclude='/home/duo/.config/duotube*' \
    --exclude='/home/duo/.config/duobooks*' \
    --exclude='/home/duo/.config/duospot*' \
    --exclude='/home/duo/.config/duosetup*' \
    --exclude='/home/duo/.config/duoretroid*' \
    --exclude='/home/duo/.config/duosteam*' \
    --exclude='/home/duo/.config/DuoGuac*' \
    --exclude='/home/duo/.config/Nextcloud*' \
    --exclude='/home/duo/.config/syncthing*' \
    --exclude='/home/duo/.config/libaccounts-glib*' \
    --exclude='/home/duo/.config/appletsrc.broken' \
    --exclude='/home/duo/.config/spectaclerc' \
    --exclude='/home/duo/.config/kactivitymanagerd-statsrc' \
    --exclude='/home/duo/.config/kwinrulesrc*.bak*' \
    --exclude='/home/duo/.config/pulse/*-cookie' \
    --exclude='/home/duo/.config/CrossCode*' \
    --exclude='/home/duo/.config/zdoom*' \
    --exclude='/home/duo/.config/gzdoom*' \
    --exclude='/home/duo/.config/uzdoom*' \
    --exclude='/home/duo/.config/EasyRPG*' \
    --exclude='/home/duo/.config/scummvm*' \
    --exclude='/home/duo/.config/retroarch/system' \
    --exclude='/home/duo/.config/retroarch/system/*' \
    --exclude='/home/duo/.config/retroarch/saves/*' \
    --exclude='/home/duo/.config/retroarch/states/*' \
    --exclude='/home/duo/.config/retroarch/logs/*' \
    --exclude='/home/duo/.config/retroarch/playlists/*' \
    --exclude='/home/duo/.config/retroarch/screenshots/*' \
    --exclude='/home/duo/.config/retroarch/downloads/*' \
    --exclude='/home/duo/.config/retroarch/thumbnails/*' \
    --exclude='/home/duo/.config/retroarch/records/*' \
    --exclude='/home/duo/.config/retroarch/content_*history.lpl' \
    --exclude='/home/duo/.config/retroarch/RetroArch-recovery-*' \
    --exclude='/home/duo/.config/retroarch/config/*/*.bak*' \
    --exclude='/home/duo/.config/ppsspp/PSP/SAVEDATA/*' \
    --exclude='/home/duo/.config/ppsspp/PSP/PPSSPP_STATE/*' \
    --exclude='/home/duo/.config/ppsspp/PSP/SYSTEM/CACHE/*' \
    --exclude='/home/duo/.config/ppsspp/PSP/SYSTEM/*.bak*' \
    --exclude='/home/duo/.config/ppsspp/PSP/NAND/*' \
    --exclude='/home/duo/.config/ppsspp/PSP/GAME/*' \
    --exclude='/home/duo/.config/ARMSX2/bios/*' \
    --exclude='/home/duo/.config/ARMSX2/cache/*' \
    --exclude='/home/duo/.config/ARMSX2/covers/*' \
    --exclude='/home/duo/.config/ARMSX2/gamesettings/*' \
    --exclude='/home/duo/.config/ARMSX2/logs/*' \
    --exclude='/home/duo/.config/ARMSX2/memcards/*' \
    --exclude='/home/duo/.config/ARMSX2/memcard-backups/*' \
    --exclude='/home/duo/.config/ARMSX2/snaps/*' \
    --exclude='/home/duo/.config/ARMSX2/sstates/*' \
    --exclude='/home/duo/.config/ARMSX2/textures/*' \
    --exclude='/home/duo/.config/ARMSX2/inis/playtime.dat' \
    --exclude='/home/duo/.config/ARMSX2/inis/*.bak*' \
    --exclude='/home/duo/.config/dolphin-emu.pre-*' \
    --exclude='/home/duo/.config/dolphin-emu/*.bak*' \
    --exclude='/home/duo/.config/dolphin-emu/TimePlayed.ini' \
    --exclude='/home/duo/.config/azahar-emu/*.bak*' \
    --exclude='/home/duo/.config/Vita3K/gui-configs/apps-cache.xml' \
    --exclude='/home/duo/.ICEauthority*' \
    --exclude='/home/duo/.Xauthority*' \
    --exclude='/home/duo/.xsession-errors*' \
    --exclude='/home/duo/.local/share/ARMSX2*' \
    --exclude='/home/duo/.local/share/dolphin-emu/*' \
    --exclude='/home/duo/.local/share/azahar-emu/*' \
    --exclude='/home/duo/.local/share/Vita3K/*' \
    --exclude='/home/duo/.local/share/Play Data Files.pre-*' \
    --exclude='/home/duo/.local/share/Play Data Files/bootables.db' \
    --exclude='/home/duo/.local/share/Play Data Files/states/*' \
    --exclude='/home/duo/.local/share/Play Data Files/covers/*' \
    --exclude='/home/duo/.local/share/Play Data Files/arcaderoms/*' \
    --exclude='/home/duo/.local/share/Play Data Files/vfs/*' \
    --exclude='/home/duo/.local/share/Play Data Files/*.bak*' \
    --exclude='/home/duo/.local/share/duoretroid*' \
    --exclude='/home/duo/.local/share/duoread*' \
    --exclude='/home/duo/.local/share/duomanga*' \
    --exclude='/home/duo/.local/share/duobooks*' \
    --exclude='/home/duo/.local/share/duosteam*' \
    --exclude='/home/duo/.local/share/duostack*' \
    --exclude='/home/duo/.local/share/DuoGuac*' \
    --exclude='/home/duo/.local/share/Brotato*' \
    --exclude='/home/duo/.local/share/godot*' \
    --exclude='/home/duo/.local/share/ags*' \
    --exclude='/home/duo/.local/share/scummvm*' \
    --exclude='/home/duo/.local/share/pki*' \
    --exclude='/home/duo/.local/share/IsolatedStorage*' \
    --exclude='/home/duo/.local/share/Nextcloud*' \
    --exclude='/home/duo/.local/share/syncthing*' \
    --exclude='/home/duo/.local/share/kwalletd*' \
    --exclude='/home/duo/.local/share/keyrings/*' \
    --exclude='/home/duo/.local/share/RecentDocuments*' \
    --exclude='/home/duo/.local/share/recently-used.xbel*' \
    --exclude='/home/duo/.local/share/klipper*' \
    --exclude='/home/duo/.local/share/dolphin' \
    --exclude='/home/duo/.local/share/kate' \
    --exclude='/home/duo/.local/share/konsole' \
    --exclude='/home/duo/.local/share/kactivitymanagerd*' \
    --exclude='/home/duo/.local/share/Trash*' \
    --exclude='/home/duo/.local/share/drkonqi*' \
    --exclude='/home/duo/.local/share/baloo*' \
    --exclude='/home/duo/.local/share/applications/wine-extension-*.desktop' \
    --exclude='/home/duo/.local/share/applications/discord-*.desktop' \
    --exclude='/home/duo/.local/state/*' \
    --exclude='/usr/bin/retroarch.bak*' \
    --exclude='/usr/bin/retroarch.pre-*' \
    --exclude='/usr/local/bin/duo-rescue-shell' \
    --exclude='/usr/local/bin/*.bak*' \
    --exclude='/usr/local/bin/*-selftest*' \
    --exclude='/usr/local/lib/*.bak*' \
    --exclude='/usr/lib/wine/aarch64-windows/*.bak*' \
    --exclude='/var/lib/systemd/random-seed' \
    --exclude='/var/lib/dbus/machine-id' \
    --exclude='/var/lib/duo/firstboot.done' \
    --exclude='/var/lib/duo/lastclock' \
    --exclude='/var/log/*' \
    --exclude='/var/cache/apt/archives/*.deb' \
    --exclude='/var/cache/apt/archives/partial/*' \
    --exclude='/var/tmp/*' \
    --exclude='/opt/duo-stt' \
    --exclude='/opt/wine-12.0*' \
    --exclude='/opt/duo-imu/vendor-sensors/*' \
    --exclude='/opt/duo-imu/hexagonfs/*' \
    --exclude='/opt/3dmark*' \
    --exclude='/opt/nfsu2*' \
    --exclude='/opt/*.bak*' \
    --exclude='/opt/*/*.bak*' \
    --exclude='/opt/*/*/*.bak*' \
    --exclude='/opt/*/*/*/*.bak*' \
    --exclude='/opt/duoretroid/orig-backup' \
    --exclude='/opt/duosteam/dxvk-3.2.1' \
    --exclude='/opt/duosteam/*-backup' \
    --exclude='/opt/duosteam/benchmarks' \
    --exclude='/lib/modules/7.2.0*' \
    --exclude='/lib/modules/7.2.11*' \
    --exclude='/lib/modules/7.3.5*' \
    --exclude='/usr/lib/modules/7.2.0*' \
    --exclude='/usr/lib/modules/7.2.11*' \
    --exclude='/usr/lib/modules/7.3.5*' \
    "$DUO_HOST:/" "$ROOT/"

echo "==> Sanitizing staged rootfs..."
rm -rf \
    "$ROOT/usr/lib/modules/7.2.0"* \
    "$ROOT/usr/lib/modules/7.2.11"* \
    "$ROOT/usr/lib/modules/7.3.5"* \
    "$ROOT/opt/duo-imu/vendor-sensors/"* \
    "$ROOT/opt/duo-imu/hexagonfs/"* \
    "$ROOT/opt/wine-12.0"* \
    "$ROOT/usr/bin/retroarch.bak"* \
    "$ROOT/usr/bin/retroarch.pre-"* \
    "$ROOT/home/duo/DuoLibrary" \
    "$ROOT/home/duo/.config/duostack"* \
    "$ROOT/home/duo/.config/duofin"* \
    "$ROOT/home/duo/.config/duoread"* \
    "$ROOT/home/duo/.config/duomanga"* \
    "$ROOT/home/duo/.config/duotube"* \
    "$ROOT/home/duo/.config/duobooks"* \
    "$ROOT/home/duo/.config/duospot"* \
    "$ROOT/home/duo/.config/duosetup"* \
    "$ROOT/home/duo/.config/duoretroid"* \
    "$ROOT/home/duo/.config/duosteam"* \
    "$ROOT/home/duo/.config/DuoGuac"* \
    "$ROOT/home/duo/.config/Nextcloud"* \
    "$ROOT/home/duo/.config/syncthing"* \
    "$ROOT/home/duo/.config/libaccounts-glib"* \
    "$ROOT/home/duo/.config/retroarch/system" \
    "$ROOT/home/duo/.local/share/duoretroid"* \
    "$ROOT/home/duo/.local/share/duoread"* \
    "$ROOT/home/duo/.local/share/duomanga"* \
    "$ROOT/home/duo/.local/share/duobooks"* \
    "$ROOT/home/duo/.local/share/duosteam"* \
    "$ROOT/home/duo/.local/share/duostack"* \
    "$ROOT/home/duo/.local/share/DuoGuac"* \
    "$ROOT/home/duo/.local/share/IsolatedStorage"* \
    "$ROOT/home/duo/.local/share/Nextcloud"* \
    "$ROOT/home/duo/.local/share/syncthing"* \
    "$ROOT/home/duo/.local/share/pki"* \
    "$ROOT/home/duo/.local/state/"* \
    "$ROOT/home/duo/.cache/"* \
    "$ROOT/home/duo/.var/"* \
    "$ROOT/home/duo/.bash_history" \
    "$ROOT/home/duo/".*_history \
    "$ROOT/root/.bash_history" \
    "$ROOT/root/".*_history \
    "$ROOT/etc/.resolv.conf"* \
    "$ROOT/etc/systemd/system/multi-user.target.wants/syncthing"*

mkdir -p \
    "$ROOT/proc" "$ROOT/sys" "$ROOT/dev" "$ROOT/run" "$ROOT/tmp" \
    "$ROOT/mnt" "$ROOT/media" "$ROOT/boot" \
    "$ROOT/var/log/journal" "$ROOT/var/tmp" "$ROOT/var/cache/apt/archives/partial" \
    "$ROOT/etc/NetworkManager/system-connections" \
    "$ROOT/var/lib/tailscale" "$ROOT/var/lib/bluetooth" \
    "$ROOT/opt/duo-imu/vendor-sensors" "$ROOT/opt/duo-imu/hexagonfs" \
    "$ROOT/root/.ssh" "$ROOT/home/duo/.ssh" \
    "$ROOT/home/duo/.cache" "$ROOT/home/duo/.local/state" \
    "$ROOT/home/duo/.config/retroarch/system" \
    "$ROOT/home/duo/.config/ARMSX2/bios" \
    "$ROOT/home/duo/.config/ARMSX2/memcards" \
    "$ROOT/home/duo/.config/ARMSX2/sstates" \
    "$ROOT/home/duo/.config/ARMSX2/cache" \
    "$ROOT/home/duo/.config/ARMSX2/logs"
chmod 1777 "$ROOT/tmp" "$ROOT/var/tmp"
chmod 0700 "$ROOT/root" "$ROOT/root/.ssh" "$ROOT/var/lib/tailscale" "$ROOT/var/lib/bluetooth" "$ROOT/home/duo/.ssh" "$ROOT/home/duo/.cache"
chown 1000:1000 \
    "$ROOT/home/duo/.ssh" "$ROOT/home/duo/.cache" "$ROOT/home/duo/.local/state" \
    "$ROOT/home/duo/.config/retroarch/system" \
    "$ROOT/home/duo/.config/ARMSX2/bios" \
    "$ROOT/home/duo/.config/ARMSX2/memcards" \
    "$ROOT/home/duo/.config/ARMSX2/sstates" \
    "$ROOT/home/duo/.config/ARMSX2/cache" \
    "$ROOT/home/duo/.config/ARMSX2/logs"

# Install repo duo-hexagonfs-prepare.sh so fresh flashes extract vendor_a senso
# configs strictly read-only from the user's own Android super partition on first boot.
if [ -f "$REPO_ROOT/toolkit/imu/duo-hexagonfs-prepare.sh" ]; then
    install -m 0755 "$REPO_ROOT/toolkit/imu/duo-hexagonfs-prepare.sh" "$ROOT/opt/duo-imu/bin/duo-hexagonfs-prepare.sh"
fi

# Scrub personal ROM/BIOS/WebDAV/recent paths and device IDs from retained emulator configs
python3 - "$ROOT" <<'PY'
from pathlib import Path
import re, sys

root = Path(sys.argv[1])

# 1. RetroArch: point system_directory at clean default & scrub any WebDAV credentials
ra_cfg = root / "home/duo/.config/retroarch/retroarch.cfg"
if ra_cfg.exists():
    txt = ra_cfg.read_text(encoding="utf-8")
    txt = re.sub(
        r'^system_directory\s*=.*$',
        'system_directory = "~/.config/retroarch/system"',
        txt,
        flags=re.M,
    )
    txt = re.sub(r'^cloud_sync_enable\s*=.*$', 'cloud_sync_enable = "false"', txt, flags=re.M)
    txt = re.sub(r'^cloud_sync_driver\s*=.*$', 'cloud_sync_driver = "null"', txt, flags=re.M)
    txt = re.sub(r'^webdav_url\s*=.*$', 'webdav_url = ""', txt, flags=re.M)
    txt = re.sub(r'^webdav_username\s*=.*$', 'webdav_username = ""', txt, flags=re.M)
    txt = re.sub(r'^webdav_password\s*=.*$', 'webdav_password = ""', txt, flags=re.M)
    ra_cfg.write_text(txt, encoding="utf-8")

# 2. PPSSPP: strip [Recent] FileName* history and last savestate game ID
ppsspp_ini = root / "home/duo/.config/ppsspp/PSP/SYSTEM/ppsspp.ini"
if ppsspp_ini.exists():
    lines = []
    in_recent = False
    for line in ppsspp_ini.read_text(encoding="utf-8").splitlines():
        stripped = line.strip()
        if stripped.startswith("[") and stripped.endswith("]"):
            in_recent = (stripped == "[Recent]")
        if in_recent and re.match(r"^FileName\d+\s*=", stripped):
            continue
        if stripped.startswith("StateUndoLastSaveGame"):
            line = "StateUndoLastSaveGame = NA"
        lines.append(line)
    ppsspp_ini.write_text("\n".join(lines) + "\n", encoding="utf-8")

# 3. ARMSX2: strip personal DuoLibrary BIOS path & specific BIOS filename
pcsx2_ini = root / "home/duo/.config/ARMSX2/inis/PCSX2.ini"
if pcsx2_ini.exists():
    txt = pcsx2_ini.read_text(encoding="utf-8")
    txt = re.sub(r'^Bios\s*=.*$', 'Bios = bios', txt, flags=re.M)
    txt = re.sub(r'^BIOS\s*=.*$', 'BIOS = ', txt, flags=re.M)
    pcsx2_ini.write_text(txt, encoding="utf-8")

# 4. Azahar: strip recentFiles personal ROM / benchmark paths
azahar_ini = root / "home/duo/.config/azahar-emu/qt-config.ini"
if azahar_ini.exists():
    txt = azahar_ini.read_text(encoding="utf-8")
    txt = re.sub(r'^Paths\\recentFiles=.*$', r'Paths\\recentFiles=', txt, flags=re.M)
    azahar_ini.write_text(txt, encoding="utf-8")

# 5. Dolphin: strip unique analytics ID and generated WirelessMac so each fresh flash generates its own
dolphin_ini = root / "home/duo/.config/dolphin-emu/Dolphin.ini"
if dolphin_ini.exists():
    lines = [
        line for line in dolphin_ini.read_text(encoding="utf-8").splitlines()
        if not re.match(r"^(ID|WirelessMac)\s*=", line.strip())
    ]
    dolphin_ini.write_text("\n".join(lines) + "\n", encoding="utf-8")
PY

# Write clean /etc/duo/version so duo-game-report reports v0.4.0 on fresh flashes
printf '%s\n' "$VERSION" > "$ROOT/etc/duo/version"
chmod 0644 "$ROOT/etc/duo/version"

# Enforce clean balanced fan profile and Plasma 6 powerdevilrc defaults
printf 'balanced\n' > "$ROOT/etc/duo/fan-profile"
chmod 0644 "$ROOT/etc/duo/fan-profile"
if [ -f "$REPO_ROOT/out/device-config/powerdevilrc" ]; then
    install -m 0600 "$REPO_ROOT/out/device-config/powerdevilrc" "$ROOT/home/duo/.config/powerdevilrc"
    chown 1000:1000 "$ROOT/home/duo/.config/powerdevilrc"
fi

: > "$ROOT/etc/machine-id"
chmod 0444 "$ROOT/etc/machine-id"

cat > "$ROOT/etc/fstab" <<'EOF'
LABEL=STORAGE / ext4 defaults,noatime 0 1
tmpfs /tmp tmpfs defaults,nosuid,nodev,size=512M 0 0
EOF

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

echo "==> Running strict automated privacy, copyright & integrity audit on staged tree..."
MUST_NOT_EXIST=(
    "$BOOT_DIR/abl/abl_a.img"
    "$BOOT_DIR/abl/abl_b.img"
    "$BOOT_DIR/duolinux-overlay"
    "$BOOT_DIR/duo-boot.log"
    "$BOOT_DIR/duo-ssh.log"
    "$BOOT_DIR/duo-diag.txt"
    "$ROOT/ENABLE"
    "$ROOT/usr/local/bin/duo-rescue-shell"
    "$ROOT/var/lib/duo/firstboot.done"
    "$ROOT/var/lib/duo/lastclock"
    "$ROOT/etc/duo/tailscale.authkey"
    "$ROOT/etc/.resolv.conf.systemd-resolved.bak"
    "$ROOT/home/duo/.mozilla"
    "$ROOT/home/duo/OpenMobileGuac"
    "$ROOT/home/duo/DuoLibrary"
    "$ROOT/home/duo/.config/duostack"
    "$ROOT/home/duo/.config/duofin"
    "$ROOT/home/duo/.config/duoread"
    "$ROOT/home/duo/.config/duomanga"
    "$ROOT/home/duo/.config/duotube"
    "$ROOT/home/duo/.config/duobooks"
    "$ROOT/home/duo/.config/duospot"
    "$ROOT/home/duo/.config/duosetup"
    "$ROOT/home/duo/.config/duoretroid"
    "$ROOT/home/duo/.config/duosteam"
    "$ROOT/home/duo/.config/DuoGuac"
    "$ROOT/home/duo/.config/Nextcloud"
    "$ROOT/home/duo/.config/syncthing"
    "$ROOT/home/duo/.config/libaccounts-glib"
    "$ROOT/home/duo/.config/CrossCode"
    "$ROOT/home/duo/.config/Vita3K/gui-configs/apps-cache.xml"
    "$ROOT/home/duo/.local/share/duoretroid"
    "$ROOT/home/duo/.local/share/duosteam"
    "$ROOT/home/duo/.local/share/duostack"
    "$ROOT/home/duo/.local/share/DuoGuac"
    "$ROOT/home/duo/.local/share/IsolatedStorage"
    "$ROOT/home/duo/.local/share/Nextcloud"
    "$ROOT/home/duo/.local/share/syncthing"
    "$ROOT/home/duo/.local/share/Brotato"
    "$ROOT/home/duo/.local/share/godot"
    "$ROOT/home/duo/.local/share/pki"
    "$ROOT/home/duo/.local/state/syncthing"
    "$ROOT/home/duo/.bash_history"
    "$ROOT/root/.bash_history"
    "$ROOT/opt/duo-stt"
    "$ROOT/opt/wine-12.0"
    "$ROOT/opt/duosteam/dxvk-3.2.1"
    "$ROOT/opt/duosteam/benchmarks"
    "$ROOT/opt/duoretroid/orig-backup"
)
for p in "${MUST_NOT_EXIST[@]}"; do
    if [ -e "$p" ] || [ -L "$p" ]; then
        echo "AUDIT FAIL: sensitive/excluded path still exists: $p" >&2
        exit 1
    fi
done

# Ensure zero leftover .bak* / *-backup bloat in /opt, /usr/local/bin, /usr/local/lib, /usr/lib/wine, /usr/bin/retroarch*, or boot
BLOAT_HITS="$(
    {
        find "$BOOT_DIR" "$ROOT/opt" \
            \( -name '*.bak' -o -name '*.bak-*' -o -name '*-backup' \) 2>/dev/null || true
        find "$ROOT/usr/local/bin" "$ROOT/usr/local/lib" "$ROOT/usr/lib/wine/aarch64-windows" \
            -maxdepth 2 \( -name '*.bak' -o -name '*.bak-*' -o -name '*-selftest*' \) 2>/dev/null || true
        find "$ROOT/usr/bin" -maxdepth 1 \( -name 'retroarch.bak*' -o -name 'retroarch.pre-*' \) 2>/dev/null || true
    } | sort -u
)"
if [ -n "$BLOAT_HITS" ]; then
    echo "AUDIT FAIL: leftover backup/selftest bloat found: $BLOAT_HITS" >&2
    exit 1
fi

for d in \
    "$ROOT/etc/NetworkManager/system-connections" \
    "$ROOT/var/lib/tailscale" \
    "$ROOT/var/lib/bluetooth" \
    "$ROOT/opt/duo-imu/vendor-sensors" \
    "$ROOT/opt/duo-imu/hexagonfs" \
    "$ROOT/root/.ssh" \
    "$ROOT/home/duo/.ssh" \
    "$ROOT/home/duo/.cache" \
    "$ROOT/home/duo/.local/state" \
    "$ROOT/home/duo/.config/retroarch/system" \
    "$ROOT/home/duo/.config/ARMSX2/bios" \
    "$ROOT/home/duo/.config/ARMSX2/memcards" \
    "$ROOT/home/duo/.config/ARMSX2/sstates" \
    "$ROOT/home/duo/.config/ARMSX2/cache" \
    "$ROOT/home/duo/.local/share/dolphin-emu" \
    "$ROOT/home/duo/.local/share/azahar-emu" \
    "$ROOT/home/duo/.local/share/Vita3K" \
    "$ROOT/tmp" \
    "$ROOT/var/tmp"; do
    if [ -d "$d" ] && [ -n "$(find "$d" -mindepth 1 -maxdepth 1 2>/dev/null)" ]; then
        echo "AUDIT FAIL: directory is not empty: $d" >&2
        exit 1
    fi
done

if [ -L "$ROOT/home/duo/.config/retroarch/system" ]; then
    echo "AUDIT FAIL: /home/duo/.config/retroarch/system must be a clean directory, not a symlink" >&2
    exit 1
fi

if [ -n "$(find "$ROOT/home/duo/.local/share" -maxdepth 1 \( -name 'duoread*' -o -name 'duomanga*' -o -name 'duobooks*' -o -name 'duoretroid*' -o -name 'duosteam*' \) 2>/dev/null)" ]; then
    echo "AUDIT FAIL: leftover DuoStack user share files in /home/duo/.local/share" >&2
    exit 1
fi

if [ -n "$(find "$ROOT/home/duo/.var" -mindepth 1 2>/dev/null)" ]; then
    echo "AUDIT FAIL: leftover Flatpak user profile data in /home/duo/.var" >&2
    exit 1
fi

# Hard-fail if ANY session.vault, romm_auth.json, user *.db/*.sqlite*, DuoLibrary, BIOS dumps, proprietary vendor-sensors, or SSH keys exist
VAULT_HITS="$(find "$ROOT" -name 'session.vault' 2>/dev/null || true)"
if [ -n "$VAULT_HITS" ]; then
    echo "AUDIT FAIL: session.vault found in staged rootfs: $VAULT_HITS" >&2
    exit 1
fi

ROMM_AUTH_HITS="$(find "$ROOT" -name 'romm_auth.json' 2>/dev/null || true)"
if [ -n "$ROMM_AUTH_HITS" ]; then
    echo "AUDIT FAIL: romm_auth.json found in staged rootfs: $ROMM_AUTH_HITS" >&2
    exit 1
fi

VENDOR_SNS_HITS="$(find "$ROOT/opt/duo-imu/vendor-sensors" -mindepth 1 2>/dev/null || true)"
if [ -n "$VENDOR_SNS_HITS" ]; then
    echo "AUDIT FAIL: proprietary vendor_a sensor JSON files present in staged rootfs: $VENDOR_SNS_HITS" >&2
    exit 1
fi

DB_HITS="$(find "$ROOT/home" "$ROOT/root" "$ROOT/var/lib/tailscale" "$ROOT/etc/NetworkManager" \
    \( -name '*.db' -o -name '*.db-wal' -o -name '*.db-shm' -o -name '*.sqlite' -o -name '*.sqlite3' \) 2>/dev/null || true)"
if [ -n "$DB_HITS" ]; then
    echo "AUDIT FAIL: user database found in staged rootfs: $DB_HITS" >&2
    exit 1
fi

DUOLIB_HITS="$(find "$ROOT/home" "$ROOT/root" -name 'DuoLibrary' 2>/dev/null || true)"
if [ -n "$DUOLIB_HITS" ]; then
    echo "AUDIT FAIL: DuoLibrary found in staged rootfs: $DUOLIB_HITS" >&2
    exit 1
fi

BIOS_HITS="$(find "$ROOT/home" "$ROOT/root" \
    \( -iname '*bios*.bin' -o -iname 'scph*' -o -iname 'ps2*' -o -iname 'psx*' -o -iname 'firmware.bin' -o -iname 'aes_keys.txt' -o -iname 'prod.keys' \) 2>/dev/null || true)"
if [ -n "$BIOS_HITS" ]; then
    echo "AUDIT FAIL: BIOS/key dump found in staged rootfs: $BIOS_HITS" >&2
    exit 1
fi

SSH_KEY_HITS="$(find "$ROOT/home" "$ROOT/root" "$ROOT/etc/ssh" \
    \( -name 'ssh_host_*' -o -name 'id_rsa' -o -name 'id_ed25519' -o -name 'id_ecdsa' -o -name 'id_dsa' -o -name '*.pem' \) 2>/dev/null || true)"
if [ -n "$SSH_KEY_HITS" ]; then
    echo "AUDIT FAIL: SSH key material present in staged rootfs: $SSH_KEY_HITS" >&2
    exit 1
fi

if [ -s "$ROOT/etc/machine-id" ]; then
    echo "AUDIT FAIL: /etc/machine-id is non-empty" >&2
    exit 1
fi

MOD_DIRS="$(find "$ROOT/lib/modules" -mindepth 1 -maxdepth 1 -printf '%f\n' | sort)"
if [ "$MOD_DIRS" != "$ACTIVE_KVER" ]; then
    echo "AUDIT FAIL: unexpected /lib/modules contents: '$MOD_DIRS' (expected '$ACTIVE_KVER')" >&2
    exit 1
fi

# Hard-fail on personal/private strings or credentials in staged filesystem
# (Allows documented tailscale.authkey.example and duo-game-report's synthetic self-test redaction fixtures;
#  operators may optionally pass DUO_AUDIT_EXTRA_REGEX for extra local hostnames/usernames to reject.)
AUDIT_REGEX='rmm_[0-9a-f]{16,}|[a-z0-9-]+\.ts\.net|100\.(6[4-9]|[7-9][0-9]|1[0-1][0-9]|12[0-7])\.[0-9]{1,3}\.[0-9]{1,3}|BEGIN .* PRIVATE KEY|ssh-ed25519|duo-rescue-shell|^[[:space:]]*psk='
if [ -n "${DUO_AUDIT_EXTRA_REGEX:-}" ]; then
    AUDIT_REGEX="${AUDIT_REGEX}|${DUO_AUDIT_EXTRA_REGEX}"
fi
if grep -rnIE "$AUDIT_REGEX" \
    "$ROOT/etc" "$ROOT/home/duo" "$ROOT/usr/local/bin" "$ROOT/usr/local/libexec" "$ROOT/usr/share/duosteam" "$BOOT_DIR" \
    --exclude-dir=udev 2>/dev/null \
    | grep -v 'tailscale\.authkey\.example' \
    | grep -vE 'duo-game-report:.*(rmm_0123456789abcdefdeadbeef|tail9f8e7d\.ts\.net|100\.101\.202\.55|MockPublicKeyMaterialForSelfTestOnly|b3BlbnNzaC1rZXktdjEAAAAABG5vbmU=|ecdsa-sha2-nistp)'; then
    echo "AUDIT FAIL: sensitive pattern found in staged filesystem" >&2
    exit 1
fi

if grep -rnI 'DuoLibrary' "$ROOT/etc" "$ROOT/home/duo" "$BOOT_DIR" --exclude-dir=udev 2>/dev/null; then
    echo "AUDIT FAIL: personal DuoLibrary path reference found in staged config/home/boot" >&2
    exit 1
fi

echo "==> Verifying boot partition entries & production v0.4.0 binaries..."
REQUIRED_BOOT=(
    "$BOOT_DIR/KERNEL"
    "$BOOT_DIR/initrd.img"
    "$BOOT_DIR/${ACTIVE_DTB_REL}"
    "$BOOT_DIR/${CANON_DTB_REL}"
    "$BOOT_DIR/loader/loader.conf"
    "$BOOT_DIR/loader/entries/duolinux.conf"
    "$BOOT_DIR/loader/entries/duolinux-hardened.conf"
    "$BOOT_DIR/extlinux/extlinux.conf"
    "$BOOT_DIR/abl/abl_signed-SM6115.elf"
    "$BOOT_DIR/abl/backup_abl.sh"
    "$BOOT_DIR/abl/flash_abl.sh"
    "$BOOT_DIR/abl/restore_backup_abl.sh"
    "$BOOT_DIR/abl/README.txt"
)
for req in "${REQUIRED_BOOT[@]}"; do
    if [ ! -f "$req" ]; then
        echo "AUDIT FAIL: required boot artifact missing: $req" >&2
        exit 1
    fi
done

grep -q "^devicetree /${ACTIVE_DTB_REL}$" "$BOOT_DIR/loader/entries/duolinux.conf" \
    || { echo "AUDIT FAIL: duolinux.conf missing active devicetree line" >&2; exit 1; }
grep -q "nospectre_v2 ssbd=force-off" "$BOOT_DIR/loader/entries/duolinux.conf" \
    || { echo "AUDIT FAIL: duolinux.conf missing nospectre_v2 ssbd=force-off" >&2; exit 1; }
grep -q "^devicetree /${ACTIVE_DTB_REL}$" "$BOOT_DIR/loader/entries/duolinux-hardened.conf" \
    || { echo "AUDIT FAIL: duolinux-hardened.conf missing active devicetree line" >&2; exit 1; }
if grep -qE 'nospectre_v2|ssbd=force-off' "$BOOT_DIR/loader/entries/duolinux-hardened.conf"; then
    echo "AUDIT FAIL: duolinux-hardened.conf must NOT disable Spectre v2/v4 mitigations" >&2
    exit 1
fi

REQUIRED_FILES=(
    # v0.4.0 graphics, Wine/FEX/Box64, DXVK 2.7.1, vkd3d-proton v3.2, sched/RCAS, telemetry, launchers
    "$ROOT/opt/mesa-a610/lib/aarch64-linux-gnu/libvulkan_freedreno.so"
    "$ROOT/opt/duosteam/dxvk-2.7.1/arm64ec/d3d8.dll"
    "$ROOT/opt/duosteam/dxvk-2.7.1/arm64ec/d3d9.dll"
    "$ROOT/opt/duosteam/dxvk-2.7.1/arm64ec/d3d10core.dll"
    "$ROOT/opt/duosteam/dxvk-2.7.1/arm64ec/d3d11.dll"
    "$ROOT/opt/duosteam/dxvk-2.7.1/arm64ec/dxgi.dll"
    "$ROOT/opt/duosteam/dxvk-2.7.1/x32/d3d8.dll"
    "$ROOT/opt/duosteam/dxvk-2.7.1/x32/d3d9.dll"
    "$ROOT/opt/duosteam/dxvk-2.7.1/x32/d3d10core.dll"
    "$ROOT/opt/duosteam/dxvk-2.7.1/x32/d3d11.dll"
    "$ROOT/opt/duosteam/dxvk-2.7.1/x32/dxgi.dll"
    "$ROOT/opt/duosteam/vkd3d-proton/arm64ec/d3d12.dll"
    "$ROOT/opt/duosteam/vkd3d-proton/arm64ec/d3d12core.dll"
    "$ROOT/opt/duosteam/vkd3d-proton/x32/d3d12.dll"
    "$ROOT/opt/duosteam/vkd3d-proton/x32/d3d12core.dll"
    "$ROOT/usr/lib/wine/aarch64-windows/libarm64ecfex.dll"
    "$ROOT/usr/lib/wine/aarch64-windows/libwow64fex.dll"
    "$ROOT/usr/lib/wine/aarch64-windows/wowbox64.dll"
    "$ROOT/usr/local/bin/box64"
    "$ROOT/usr/local/lib/libduo_sched.so"
    "$ROOT/usr/local/lib/libVkLayer_duo_rcas.so"
    "$ROOT/usr/local/libexec/duosteam-real-ctl"
    "$ROOT/usr/share/duosteam/hardware_compat_ledger.json"
    "$ROOT/usr/local/bin/duo-power-profile"
    "$ROOT/usr/local/bin/duo-game-report"
    # Wave 2/3/Batch A: FFmpeg Venus DRM-PRIME, 9-axis IMU + HexagonRPC, InputPlumber v0.86.0
    "$ROOT/usr/local/bin/duo-venus-env"
    "$ROOT/opt/ffmpeg-venus/lib/libavcodec.so.61"
    "$ROOT/etc/mpv/mpv.conf"
    "$ROOT/opt/duo-imu/bin/duo-imu-probe"
    "$ROOT/opt/duo-imu/bin/duo-imu-bridge"
    "$ROOT/opt/duo-imu/bin/ssccli"
    "$ROOT/opt/duo-imu/bin/hexagonrpcd"
    "$ROOT/opt/duo-imu/bin/duo-hexagonfs-prepare.sh"
    "$ROOT/etc/systemd/system/hexagonrpcd-adsp-sensors.service"
    "$ROOT/etc/systemd/system/duo-imu-bridge.service"
    # Emulators & Tier-1 ARM64 engines
    "$ROOT/usr/local/bin/ps2-duo"
    "$ROOT/usr/local/bin/dolphin-duo"
    "$ROOT/usr/local/bin/azahar"
    "$ROOT/usr/local/bin/PPSSPPSDL"
    "$ROOT/usr/local/bin/vita3k-duo"
    "$ROOT/usr/bin/retroarch"
    "$ROOT/opt/duosteam/arm64-hashlink/hl"
    "$ROOT/opt/duosteam/arm64-uzdoom/uzdoom"
    "$ROOT/opt/duosteam/arm64-openmw/openmw"
    # DuoStack 9 apps + helpers + daemons
    "$ROOT/usr/local/bin/duofin"
    "$ROOT/usr/local/bin/duoread"
    "$ROOT/usr/local/bin/duomanga"
    "$ROOT/usr/local/bin/duobooks"
    "$ROOT/usr/local/bin/duotube"
    "$ROOT/usr/local/bin/duospot"
    "$ROOT/usr/local/bin/duosetup"
    "$ROOT/usr/local/bin/duoretroid"
    "$ROOT/usr/local/bin/duosteam"
    "$ROOT/usr/local/bin/duosteam-run"
    "$ROOT/usr/local/bin/DepotDownloader"
    "$ROOT/usr/local/bin/duo-controller"
    "$ROOT/usr/local/bin/duo-kbd"
    "$ROOT/usr/local/bin/duo-fan"
    "$ROOT/usr/local/bin/duo-bottom-backlight"
    "$ROOT/opt/dolphin-duo/lib/libSDL3.so.0"
    "$ROOT/usr/local/bin/duo-brightness-guard"
    "$ROOT/usr/local/bin/duo-backkey"
    "$ROOT/usr/local/bin/duo-lid"
    "$ROOT/usr/local/bin/duo-hold-overlay"
    "$ROOT/usr/local/bin/duo-gamemode"
    "$ROOT/usr/local/bin/inputplumber"
    "$ROOT/usr/local/lib/duotube/duotube-backend-worker.py"
    # Desktop files
    "$ROOT/home/duo/Desktop/duofin.desktop"
    "$ROOT/home/duo/Desktop/duoread.desktop"
    "$ROOT/home/duo/Desktop/duomanga.desktop"
    "$ROOT/home/duo/Desktop/duobooks.desktop"
    "$ROOT/home/duo/Desktop/duotube.desktop"
    "$ROOT/home/duo/Desktop/duospot.desktop"
    "$ROOT/home/duo/Desktop/duosetup.desktop"
    "$ROOT/home/duo/Desktop/duoretroid.desktop"
    "$ROOT/home/duo/Desktop/duosteam.desktop"
    "$ROOT/home/duo/Desktop/duo-controller.desktop"
)
for req in "${REQUIRED_FILES[@]}"; do
    if [ ! -f "$req" ]; then
        echo "AUDIT FAIL: required production binary/asset missing: $req" >&2
        exit 1
    fi
done

# Verify scoped Venus libavcodec symlink (may be an absolute target inside $ROOT)
if [ ! -L "$ROOT/opt/ffmpeg-venus/lib-codec/libavcodec.so.61" ] && [ ! -f "$ROOT/opt/ffmpeg-venus/lib-codec/libavcodec.so.61" ]; then
    echo "AUDIT FAIL: missing /opt/ffmpeg-venus/lib-codec/libavcodec.so.61" >&2
    exit 1
fi

# Verify Mesa 26.3.3 Turnip/Gallium & Debian trixie-security apt repo
if [ ! -f "$ROOT/opt/mesa-a610/lib/aarch64-linux-gnu/libgallium-26.3.3.so" ]; then
    echo "AUDIT FAIL: missing /opt/mesa-a610/lib/aarch64-linux-gnu/libgallium-26.3.3.so" >&2
    exit 1
fi
if ! grep -q "trixie-security" "$ROOT/etc/apt/sources.list" 2>/dev/null; then
    echo "AUDIT FAIL: /etc/apt/sources.list missing trixie-security" >&2
    exit 1
fi

REQUIRED_DIRS=(
    "$ROOT/opt/armsx2"
    "$ROOT/opt/dolphin-duo"
    "$ROOT/opt/azahar-duo"
    "$ROOT/opt/ppsspp"
    "$ROOT/opt/vita3k"
    "$ROOT/opt/ffmpeg-venus"
    "$ROOT/opt/duo-imu"
)
for reqd in "${REQUIRED_DIRS[@]}"; do
    if [ ! -d "$reqd" ] || [ -z "$(find "$reqd" -mindepth 1 -maxdepth 1 2>/dev/null)" ]; then
        echo "AUDIT FAIL: required runtime directory missing or empty: $reqd" >&2
        exit 1
    fi
done

if [ "$(tr -d '\r\n ' < "$ROOT/etc/duo/version" 2>/dev/null || true)" != "$VERSION" ]; then
    echo "AUDIT FAIL: /etc/duo/version is not '$VERSION'" >&2
    exit 1
fi

if [ "$(tr -d '\r\n ' < "$ROOT/etc/duo/fan-profile" 2>/dev/null || true)" != "balanced" ]; then
    echo "AUDIT FAIL: /etc/duo/fan-profile is not 'balanced'" >&2
    exit 1
fi

if ! grep -q '^DimDisplayWhenIdle=false$' "$ROOT/home/duo/.config/powerdevilrc" \
   || ! grep -q '^TurnOffDisplayWhenIdle=false$' "$ROOT/home/duo/.config/powerdevilrc"; then
    echo "AUDIT FAIL: /home/duo/.config/powerdevilrc missing Plasma 6 idle-dimming disables" >&2
    exit 1
fi
echo "==> Staged privacy, copyright & integrity audit PASSED cleanly."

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

rm -f "$OUT_DIR/${IMG_NAME}.xz" "$OUT_DIR/${IMG_NAME}.xz.part"* "$OUT_DIR/SHA256SUMS"
OUT_XZ="$OUT_DIR/${IMG_NAME}.xz"
xz -T0 -6 -c "$RAW_IMG" > "$OUT_XZ"
xz -t "$OUT_XZ"
XZ_SHA="$(sha256sum "$OUT_XZ" | awk '{print $1}')"
XZ_BYTES="$(stat -c %s "$OUT_XZ")"

if [ "$XZ_BYTES" -gt "$SPLIT_THRESHOLD_BYTES" ]; then
    echo "==> ${IMG_NAME}.xz is ${XZ_BYTES} bytes (> 1850 MiB) -> splitting into 1800 MiB parts..."
    split -b 1800M "$OUT_XZ" "${OUT_XZ}.part"
    REJOIN_SHA="$(cat "${OUT_XZ}.part"* | sha256sum | awk '{print $1}')"
    if [ "$REJOIN_SHA" != "$XZ_SHA" ]; then
        echo "VERIFY FAIL: reassembled split SHA-256 ($REJOIN_SHA) != full .img.xz ($XZ_SHA)" >&2
        exit 1
    fi
    cat "${OUT_XZ}.part"* | xz -t
    echo "==> Split parts verified cleanly against full .img.xz and xz -t."
fi

(
    cd "$OUT_DIR"
    : > SHA256SUMS
    if ls "${IMG_NAME}.xz.part"* >/dev/null 2>&1; then
        sha256sum "${IMG_NAME}.xz.part"* >> SHA256SUMS
    fi
    printf "%s  %s\n" "$XZ_SHA" "${IMG_NAME}.xz" >> SHA256SUMS
    printf "# Uncompressed %s (%s bytes): sha256 %s\n" "$IMG_NAME" "$RAW_BYTES" "$RAW_SHA" >> SHA256SUMS
)

echo "=== RELEASE IMAGE COMPLETE ==="
ls -lh "$OUT_DIR"
cat "$OUT_DIR/SHA256SUMS"
echo "UNCOMPRESSED_BYTES=$RAW_BYTES"
echo "COMPRESSED_BYTES=$XZ_BYTES"

if [ "${DUO_KEEP_STAGE:-0}" != "1" ]; then
    cleanup
fi
