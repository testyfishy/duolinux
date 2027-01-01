#!/bin/bash
# Hardware, display, audio, input, and service regression gate for the Duo Lite.
# Exit non-zero if any dual-screen or subsystem invariant fails.
set -uo pipefail

DUO_USER_HOST="${DUO_USER_HOST:-duo@10.55.0.1}"
KEY="${DUO_KEY:-$HOME/.ssh/duo_key}"
while [ $# -gt 0 ]; do
    case "$1" in
        --host) DUO_USER_HOST="${2:?--host requires user@host}"; shift 2 ;;
        --key)  KEY="${2:?--key requires path}"; shift 2 ;;
        -h|--help) echo "Usage: $0 [--host user@host] [--key path]"; exit 0 ;;
        *)      DUO_USER_HOST="$1"; shift ;;
    esac
done
if [[ "$DUO_USER_HOST" != *@* ]]; then
    DUO_USER_HOST="duo@${DUO_USER_HOST}"
fi
if [ ! -f "$KEY" ] && [ -f "$HOME/.ssh/duo_ssh_key" ]; then
    KEY="$HOME/.ssh/duo_ssh_key"
fi

if [ ! -f "$KEY" ]; then
    echo "ERROR: SSH key not found ($KEY)" >&2
    exit 1
fi

REMOTE_SCRIPT=$(cat <<'EOF'
set -uo pipefail

export XDG_RUNTIME_DIR="/run/user/1000"
export WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-0}"
export DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/1000/bus"

PASS=0
FAIL=0
WARN=0

ok() {
    echo "[PASS] $1"
    PASS=$((PASS + 1))
}

fail() {
    echo "[FAIL] $1"
    FAIL=$((FAIL + 1))
}

warn() {
    echo "[WARN] $1"
    WARN=$((WARN + 1))
}

# 1. DRM connectors & backlights
for conn in card0-DSI-1 card0-DP-1; do
    dir="/sys/class/drm/$conn"
    st=$(cat "$dir/status" 2>/dev/null || echo missing)
    en=$(cat "$dir/enabled" 2>/dev/null || echo missing)
    dp=$(cat "$dir/dpms" 2>/dev/null || echo missing)
    if [ "$st" = "connected" ] && [ "$en" = "enabled" ] && [ "$dp" = "On" ]; then
        ok "DRM $conn connected/enabled/On"
    else
        fail "DRM $conn unexpected state: status=$st enabled=$en dpms=$dp"
    fi
done

for bl in backlight serial0-0; do
    dir="/sys/class/backlight/$bl"
    br=$(cat "$dir/brightness" 2>/dev/null || echo -1)
    pwr=$(cat "$dir/bl_power" 2>/dev/null || echo -1)
    if [ "$pwr" -eq 0 ] 2>/dev/null && [ "$br" -gt 0 ] 2>/dev/null; then
        ok "Backlight $bl active (brightness=$br bl_power=$pwr)"
    else
        fail "Backlight $bl off/invalid (brightness=$br bl_power=$pwr)"
    fi
done

# 2. KScreen layout, priority & anti-swap gate
KS_OUT=$(kscreen-doctor -o 2>&1 || true)
if python3 - "$KS_OUT" <<'PY'
import re, sys

text = re.sub(r'\x1b\[[0-9;]*[A-Za-z]', '', sys.argv[1])
blocks = {}
cur = None
for raw in text.splitlines():
    m = re.match(r'^Output:\s+\d+\s+(\S+)', raw.strip())
    if m:
        cur = m.group(1)
        blocks[cur] = [raw]
    elif cur:
        blocks[cur].append(raw)

errs = []
def check_out(name, prio, geom, scale, rot):
    if name not in blocks:
        errs.append(f"{name} missing from kscreen-doctor -o")
        return
    blk = "\n".join(blocks[name])
    if "enabled" not in blk.splitlines()[1]:
        if not any(line.strip() == "enabled" for line in blk.splitlines()):
            errs.append(f"{name} not enabled")
    if f"priority {prio}" not in blk:
        errs.append(f"{name} expected priority {prio}")
    if f"Geometry: {geom}" not in blk:
        errs.append(f"{name} expected Geometry: {geom}")
    if f"Scale: {scale}" not in blk:
        errs.append(f"{name} expected Scale: {scale}")
    if f"Rotation: {rot}" not in blk:
        errs.append(f"{name} expected Rotation: {rot}")

check_out("DSI-1", 1, "0,0 1200x675", "1.6", 2)
check_out("DP-1", 2, "0,675 800x600", "1.6", 1)

if errs:
    for e in errs:
        print("PYFAIL:" + e)
    sys.exit(1)
print("PYOK:DSI-1(p1,0,0,1200x675,1.6,rot2)+DP-1(p2,0,675,800x600,1.6,rot1)")
PY
then
    ok "Display layout & anti-swap priorities verified (DSI-1 primary above DP-1)"
else
    fail "Display layout or priority mismatch (check kscreen-doctor -o)"
fi

# 3. Touchscreen hardware & Plasma output bindings
if grep -qF 'Name="Himax Touchscreen"' /proc/bus/input/devices 2>/dev/null && \
   grep -qF 'Name="generic ft5x06 (a0)"' /proc/bus/input/devices 2>/dev/null; then
    ok "Both touch controllers present (Himax + ft5x06)"
else
    fail "Missing touchscreen controller in /proc/bus/input/devices"
fi

KCM=$(cat /home/duo/.config/kcminputrc 2>/dev/null || true)
if printf '%s\n' "$KCM" | grep -A2 'Himax Touchscreen' | grep -q 'OutputName=DSI-1' && \
   printf '%s\n' "$KCM" | grep -A2 'generic ft5x06' | grep -q 'OutputName=DP-1'; then
    ok "Touch output mapping intact (Himax->DSI-1, ft5x06->DP-1)"
else
    fail "Touchscreen OutputName mapping invalid in ~/.config/kcminputrc"
fi

# 4. Lid Hall sensor diagnostic (warn if SW_LID=1 while awake)
LID_OUT=$(python3 - <<'PY'
import fcntl, os, sys
ev = "/dev/input/event3"
if not os.path.exists(ev):
    print("MISSING")
    sys.exit(0)
fd = os.open(ev, os.O_RDONLY)
buf = bytearray(8)
fcntl.ioctl(fd, 0x8008451b, buf)
os.close(fd)
print(buf[0] & 1)
PY
)
HALL_IRQS=$(awk '/Hall Sensor/ {s=0; for(i=2;i<=9;i++) s+=$i; print s}' /proc/interrupts 2>/dev/null || echo "?")
if [ "$LID_OUT" = "0" ]; then
    ok "Lid Hall sensor SW_LID=0 open (irqs=$HALL_IRQS)"
elif [ "$LID_OUT" = "1" ]; then
    warn "Lid Hall sensor reads SW_LID=1 (closed) while awake (irqs=$HALL_IRQS) — check for nearby magnet or cycle lid"
else
    fail "Unable to read /dev/input/event3 SW_LID ($LID_OUT)"
fi

# 5. Audio (PipeWire/WirePlumber/speaker_loudness) & Venus video nodes
if systemctl --user is-active --quiet pipewire pipewire-pulse wireplumber; then
    ok "PipeWire user stack active"
else
    fail "PipeWire/PipeWire-Pulse/WirePlumber inactive"
fi

SINK_INFO=$(wpctl inspect @DEFAULT_AUDIO_SINK@ 2>/dev/null || true)
VOL_LINE=$(wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null || true)
if printf '%s\n' "$SINK_INFO" | grep -q 'effect_input.speaker_loudness' && \
   printf '%s\n' "$VOL_LINE" | grep -q '^Volume:' && \
   ! printf '%s\n' "$VOL_LINE" | grep -q 'MUTED'; then
    ok "Default sink effect_input.speaker_loudness active and unmuted ($VOL_LINE)"
else
    fail "Unexpected default sink or muted state ($VOL_LINE)"
fi

if [ -c /dev/video0 ] && [ -c /dev/video1 ]; then
    ok "Venus V4L2 nodes present (/dev/video0, /dev/video1)"
else
    fail "Missing /dev/video0 or /dev/video1"
fi

# 6. System & user services, InputPlumber, haptics
SYS_FAIL=$(systemctl list-units --state=failed --no-legend --plain 2>/dev/null | grep -Ev '^session-[a-z0-9]+\.scope[[:space:]]' | wc -l)
USR_FAIL=$(systemctl --user list-units --state=failed --no-legend --plain 2>/dev/null | wc -l)
if [ "$SYS_FAIL" -eq 0 ] && [ "$USR_FAIL" -eq 0 ]; then
    ok "Zero failed systemd system or user units"
else
    fail "Failed units detected (system=$SYS_FAIL user=$USR_FAIL)"
fi

for svc in inputplumber duo-fan duo-lid duo-input-boost duo-clock-restore tailscaled; do
    if systemctl is-active --quiet "$svc"; then
        ok "System service $svc active"
    else
        fail "System service $svc NOT active"
    fi
done

if systemctl --user is-active --quiet duo-backkey; then
    ok "User service duo-backkey active"
else
    fail "User service duo-backkey NOT active"
fi

PROF=$(busctl get-property org.shadowblip.InputPlumber /org/shadowblip/InputPlumber/CompositeDevice0 org.shadowblip.Input.CompositeDevice ProfilePath 2>/dev/null || true)
if printf '%s\n' "$PROF" | grep -qE '"[^"]+"'; then
    ok "InputPlumber ProfilePath active ($PROF)"
else
    fail "InputPlumber ProfilePath empty ($PROF)"
fi

if grep -qF 'Name="aw86927-haptics"' /proc/bus/input/devices 2>/dev/null; then
    ok "aw86927-haptics input device present"
else
    fail "aw86927-haptics missing from /proc/bus/input/devices"
fi

# 7. Network connectivity
if nmcli -t -f DEVICE,STATE dev status 2>/dev/null | grep -q '^wlan0:connected$' && \
   ip link show tailscale0 >/dev/null 2>&1; then
    ok "wlan0 connected and tailscale0 interface present"
else
    fail "Network check failed (wlan0 or tailscale0 missing)"
fi

# 8. Duo OSK (duo-kbd)
if [ -x /usr/local/bin/duo-kbd ] && [ -x /usr/local/bin/duo-osk ] && pgrep -x duo-kbd >/dev/null; then
    ok "duo-kbd & duo-osk installed and duo-kbd daemon running"
else
    fail "duo-kbd / duo-osk missing or daemon not running"
fi

echo "=== SUMMARY: PASS=$PASS WARN=$WARN FAIL=$FAIL ==="
[ "$FAIL" -eq 0 ]
EOF
)

B64=$(printf '%s' "$REMOTE_SCRIPT" | base64 -w0)
ssh -i "$KEY" -o ConnectTimeout=5 -o BatchMode=yes "$DUO_USER_HOST" \
    "echo '$B64' | base64 -d > /tmp/duo-health-check.sh && bash /tmp/duo-health-check.sh; rc=\$?; rm -f /tmp/duo-health-check.sh; exit \$rc"
