#!/usr/bin/env bash
# setup-syncthing.sh: Idempotent ultra-low-resource Syncthing installer & configurator
# for DuoLinux (SM6125 Retroid Pocket Duo Lite).
#
# Configures:
#   - Debian Trixie arm64 syncthing package (--no-install-recommends)
#   - /etc/systemd/system/syncthing@duo.service.d/10-duo-lowres.conf
#     (AllowedCPUs=0-3, CPUWeight=15, CPUQuota=100%, Nice=19, IOSchedulingClass=idle,
#      IOWeight=15, MemoryHigh=160M, MemoryMax=256M, GOMEMLIMIT=140MiB GOGC=40
#      GOMAXPROCS=2, cgroup cpu.uclamp.max=30%)
#   - /home/duo/.local/state/syncthing/config.xml
#     (GUI 0.0.0.0:8384 + insecureSkipHostcheck=true, LAN/Tailscale direct only,
#      relays/globalAnnounce/NAT/telemetry/autoUpgrade/crashReporting disabled,
#      low-I/O folder defaults, pre-configured DuoLibrary ROMs/BIOS/Saves folders)
#
# Usage:
#   toolkit/setup-syncthing.sh [--host root@10.55.0.1] [--key ~/.ssh/duo_key]
#   toolkit/setup-syncthing.sh --local
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
DROPIN_SRC="$REPO_ROOT/overlay/etc/systemd/system/syncthing@duo.service.d/10-duo-lowres.conf"

MODE="ssh"
TARGET_HOST="${DUO_ROOT_HOST:-root@10.55.0.1}"
SSH_KEY="${DUO_KEY:-}"

usage() {
    cat <<'EOF'
Usage: setup-syncthing.sh [options]

Options:
  --local            Install and configure Syncthing directly on the local device
  --host USER@HOST   SSH destination (default: root@10.55.0.1 or $DUO_ROOT_HOST)
  --key PATH         SSH private key (default: ~/.ssh/duo_key or ~/.ssh/duo_ssh_key)
  -h, --help         Show this help message
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --local)
            MODE="local"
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

[ -f "$DROPIN_SRC" ] || { echo "ERROR: Missing drop-in source: $DROPIN_SRC" >&2; exit 1; }

read -r -d '' DEVICE_SCRIPT <<'EOS' || true
#!/usr/bin/env bash
set -euo pipefail

SUDO=""
if [ "$(id -u)" -ne 0 ]; then
    SUDO="sudo"
fi

run_as_user() {
    local user="$1"
    shift
    if [ "$(id -un)" = "$user" ]; then
        "$@"
    else
        sudo -u "$user" "$@"
    fi
}

DROPIN_CONTENT="$1"
ST_USER="duo"
ST_HOME="/home/duo/.local/state/syncthing"
ST_CFG="${ST_HOME}/config.xml"

echo "==> Ensuring syncthing package is installed..."
if ! command -v syncthing >/dev/null 2>&1; then
    $SUDO env DEBIAN_FRONTEND=noninteractive apt-get update -qq
    $SUDO env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends syncthing
fi
syncthing --version

echo "==> Installing ultra-low-resource systemd drop-in..."
$SUDO install -d -o root -g root -m 0755 /etc/systemd/system/syncthing@duo.service.d
printf '%s\n' "$DROPIN_CONTENT" | $SUDO tee /etc/systemd/system/syncthing@duo.service.d/10-duo-lowres.conf >/dev/null
$SUDO chmod 0644 /etc/systemd/system/syncthing@duo.service.d/10-duo-lowres.conf

echo "==> Ensuring Syncthing keys and config exist for user ${ST_USER}..."
if [ ! -f "$ST_CFG" ]; then
    run_as_user "$ST_USER" syncthing generate --no-default-folder >/dev/null
fi

# Stop service cleanly before editing config.xml so Syncthing does not overwrite our edits
$SUDO systemctl stop syncthing@duo.service >/dev/null 2>&1 || true

echo "==> Ensuring DuoLibrary ROMs/BIOS/Saves directories & .stfolder markers..."
for d in \
    /home/duo/DuoLibrary/Games/ROMs \
    /home/duo/DuoLibrary/Games/BIOS \
    /home/duo/DuoLibrary/Games/Saves
do
    $SUDO install -d -o "$ST_USER" -g "$ST_USER" -m 0775 "$d"
    if [ ! -e "$d/.stfolder" ]; then
        $SUDO install -d -o "$ST_USER" -g "$ST_USER" -m 0755 "$d/.stfolder"
    fi
done

echo "==> Configuring ${ST_CFG} for LAN/Tailscale low-resource sync..."
$SUDO python3 - "$ST_CFG" <<'PY'
import os
import sys
import xml.etree.ElementTree as ET

cfg_path = sys.argv[1]
tree = ET.parse(cfg_path)
root = tree.getroot()

def ensure_sub(parent, tag, text=None, attrib=None):
    el = parent.find(tag)
    if el is None:
        el = ET.SubElement(parent, tag)
    if text is not None:
        el.text = text
    if attrib:
        for k, v in attrib.items():
            el.set(k, v)
    return el

# Determine local device ID from existing <device> or <defaults>
devices = root.findall("device")
if not devices:
    sys.exit("ERROR: No <device> entry found in config.xml")
local_dev_id = devices[0].attrib.get("id", "").strip()
if not local_dev_id:
    sys.exit("ERROR: Local device ID missing in config.xml")

# 1. GUI configuration: reachable via Tailscale/LAN/USB without host-check friction
gui = ensure_sub(root, "gui")
gui.set("enabled", "true")
gui.set("tls", "false")
gui.set("debugging", "false")
ensure_sub(gui, "address", "0.0.0.0:8384")
ensure_sub(gui, "insecureSkipHostcheck", "true")

# 2. Options: disable relays, global discovery, NAT, telemetry, auto-upgrade, crash reporting
opts = ensure_sub(root, "options")
opt_values = {
    "globalAnnounceEnabled": "false",
    "localAnnounceEnabled": "true",
    "relaysEnabled": "false",
    "natEnabled": "false",
    "startBrowser": "false",
    "urAccepted": "-1",
    "autoUpgradeIntervalH": "0",
    "crashReportingEnabled": "false",
    "setLowPriority": "true",
    "maxFolderConcurrency": "1",
    "databaseTuning": "small",
    "announceLANAddresses": "true",
}
for k, v in opt_values.items():
    ensure_sub(opts, k, v)

def apply_lowres_folder_settings(folder_el):
    folder_el.set("type", "sendreceive")
    folder_el.set("rescanIntervalS", "3600")
    folder_el.set("fsWatcherEnabled", "true")
    folder_el.set("fsWatcherDelayS", "5")
    folder_el.set("ignorePerms", "true")
    folder_el.set("autoNormalize", "true")
    ensure_sub(folder_el, "filesystemType", "basic")
    ensure_sub(folder_el, "minDiskFree", "1", {"unit": "%"})
    ensure_sub(folder_el, "copiers", "1")
    ensure_sub(folder_el, "pullerMaxPendingKiB", "16384")
    ensure_sub(folder_el, "hashers", "1")
    ensure_sub(folder_el, "maxConcurrentWrites", "1")
    ensure_sub(folder_el, "markerName", ".stfolder")

# 3. Low-I/O folder defaults for any future folders added via UI
defaults = ensure_sub(root, "defaults")
def_folder = ensure_sub(defaults, "folder")
apply_lowres_folder_settings(def_folder)

# 4. Remove useless default ~/Sync folder
for f in list(root.findall("folder")):
    fid = f.attrib.get("id", "")
    fpath = f.attrib.get("path", "")
    if fid == "default" or fpath in ("/home/duo/Sync", "~/Sync"):
        root.remove(f)

# 5. Upsert DuoLibrary ROMs, BIOS, Saves folders (preserving any paired remote devices)
duo_folders = [
    ("duo-roms",  "DuoLibrary ROMs",  "/home/duo/DuoLibrary/Games/ROMs"),
    ("duo-bios",  "DuoLibrary BIOS",  "/home/duo/DuoLibrary/Games/BIOS"),
    ("duo-saves", "DuoLibrary Saves", "/home/duo/DuoLibrary/Games/Saves"),
]

existing_by_id = {f.attrib.get("id", ""): f for f in root.findall("folder")}
insert_idx = 0
for fid, label, path in duo_folders:
    f = existing_by_id.get(fid)
    if f is None:
        f = ET.Element("folder")
        root.insert(insert_idx, f)
    insert_idx += 1
    f.set("id", fid)
    f.set("label", label)
    f.set("path", path)
    apply_lowres_folder_settings(f)
    # Ensure local device is attached to folder
    dev_ids = {d.attrib.get("id", "") for d in f.findall("device")}
    if local_dev_id not in dev_ids:
        d = ET.SubElement(f, "device", {"id": local_dev_id, "introducedBy": ""})
        ET.SubElement(d, "encryptionPassword")

ET.indent(tree, space="    ")
tmp_path = cfg_path + ".tmp"
tree.write(tmp_path, encoding="utf-8", xml_declaration=False)
with open(tmp_path, "ab") as fh:
    fh.write(b"\n")
os.chmod(tmp_path, 0o600)
os.replace(tmp_path, cfg_path)
print(f"Configured config.xml cleanly (Device ID: {local_dev_id})")
PY

$SUDO chown "$ST_USER:$ST_USER" "$ST_CFG"
$SUDO chmod 0600 "$ST_CFG"

echo "==> Enabling and starting syncthing@duo.service..."
$SUDO systemctl daemon-reload
$SUDO systemctl enable --now syncthing@duo.service
$SUDO systemctl restart syncthing@duo.service

# Wait up to 10s for REST API to respond
for _ in $(seq 1 20); do
    if curl -fsS -m 1 http://127.0.0.1:8384/rest/noauth/health >/dev/null 2>&1; then
        break
    fi
    sleep 0.5
done

echo "==> Live Syncthing status:"
DEV_ID="$(run_as_user "$ST_USER" syncthing --device-id)"
MAIN_PID="$(systemctl show -p MainPID --value syncthing@duo.service)"
CG_REL="$(systemctl show -p ControlGroup --value syncthing@duo.service)"
CG_CPUS="$(cat "/sys/fs/cgroup${CG_REL}/cpuset.cpus.effective" 2>/dev/null || echo unknown)"
CG_UMAX="$(cat "/sys/fs/cgroup${CG_REL}/cpu.uclamp.max" 2>/dev/null || echo unknown)"
USB_IP="$(ip -4 -o addr show dev usb0 2>/dev/null | awk '{print $4}' | cut -d/ -f1 || echo 10.55.0.1)"
LAN_IP="$(ip -4 -o addr show dev wlan0 2>/dev/null | awk '{print $4}' | cut -d/ -f1 || echo unavailable)"
TS_IP="$(tailscale ip -4 2>/dev/null | head -n 1 || echo unavailable)"

echo "  Device ID : $DEV_ID"
echo "  MainPID   : $MAIN_PID"
echo "  AllowedCPU: $CG_CPUS"
echo "  uclamp.max: $CG_UMAX"
echo "  Web UI USB: http://${USB_IP}:8384"
echo "  Web UI LAN: http://${LAN_IP}:8384"
echo "  Web UI TS : http://${TS_IP}:8384"
EOS

DROPIN_TEXT="$(cat "$DROPIN_SRC")"

if [ "$MODE" = "local" ]; then
    bash -c "$DEVICE_SCRIPT" -- "$DROPIN_TEXT"
    exit 0
fi

if [ -z "$SSH_KEY" ]; then
    if [ -f "$HOME/.ssh/duo_key" ]; then
        SSH_KEY="$HOME/.ssh/duo_key"
    elif [ -f "$HOME/.ssh/duo_ssh_key" ]; then
        SSH_KEY="$HOME/.ssh/duo_ssh_key"
    fi
fi

SSH_OPTS=(-o ConnectTimeout=5 -o BatchMode=yes)
if [ -n "$SSH_KEY" ]; then
    [ -f "$SSH_KEY" ] || { echo "ERROR: SSH key not found: $SSH_KEY" >&2; exit 1; }
    SSH_OPTS+=(-i "$SSH_KEY")
fi

B64_SCRIPT="$(printf '%s\n' "$DEVICE_SCRIPT" | base64 -w0)"
B64_DROPIN="$(printf '%s\n' "$DROPIN_TEXT" | base64 -w0)"
ssh "${SSH_OPTS[@]}" "$TARGET_HOST" \
    "echo '$B64_SCRIPT' | base64 -d > /tmp/setup-syncthing-remote.sh && bash /tmp/setup-syncthing-remote.sh \"\$(echo '$B64_DROPIN' | base64 -d)\"; rc=\$?; rm -f /tmp/setup-syncthing-remote.sh; exit \$rc"
