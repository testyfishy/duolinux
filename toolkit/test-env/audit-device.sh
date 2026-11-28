#!/bin/bash
# Read-only hardware, error-log, audio, and Tailscale audit for the Duo Lite.
# Privacy rule: never print Wi-Fi PSKs, Tailscale auth keys, or private credentials.
set -u

as_duo() {
  su - duo -c "XDG_RUNTIME_DIR=/run/user/1000 WAYLAND_DISPLAY=wayland-0 $*" 2>/dev/null
}

echo "============================================================"
echo "DUO LITE HARDWARE & SYSTEM AUDIT ($(date -u '+%Y-%m-%d %H:%M:%SZ'))"
echo "============================================================"

echo -e "\n=== 1. BOOT & STORAGE ==="
echo "uname: $(uname -a)"
echo "root_mount: $(findmnt -no SOURCE,FSTYPE,OPTIONS /)"
echo "cmdline: $(cat /proc/cmdline)"
echo "venus_dmesg_lines: $(dmesg | grep -ic venus || true)"
lsblk -o NAME,SIZE,FSTYPE,LABEL,MOUNTPOINTS 2>/dev/null || lsblk
df -h / 2>/dev/null

echo -e "\n=== 2. SYSTEMD FAILED UNITS & ERROR LOGS ==="
echo "--- failed system units ---"
systemctl --failed --no-pager --no-legend || true
echo "--- failed user units (duo) ---"
su - duo -c 'XDG_RUNTIME_DIR=/run/user/1000 systemctl --user --failed --no-pager --no-legend' 2>/dev/null || true
echo "--- journalctl err..emerg (last 60) ---"
journalctl -b -p err..emerg --no-pager -n 60 2>/dev/null || true
echo "--- dmesg err..emerg (last 60) ---"
dmesg --level=err,crit,alert,emerg 2>/dev/null | tail -n 60 || true

echo -e "\n=== 3. TAILSCALE DEEP DIAGNOSTIC ==="
echo "--- /etc/default/tailscaled ---"
cat /etc/default/tailscaled 2>/dev/null || echo "(missing)"
echo "--- tailscaled service ---"
systemctl status tailscaled --no-pager 2>/dev/null | head -n 20 || true
echo "--- netfilter & policy routing ---"
echo "nft: $(nft list ruleset >/dev/null 2>&1 && echo ok || echo FAIL)"
echo "iptables: $(iptables -L -n >/dev/null 2>&1 && echo ok || echo FAIL)"
echo "ip_rule_head:"
ip rule show 2>/dev/null | head -n 10
echo "tun_dev: $(ip -brief addr show tailscale0 2>/dev/null || echo 'no tailscale0')"
echo "--- tailscaled state & processes ---"
ls -la /var/lib/tailscale/ 2>/dev/null || true
ls -la /etc/duo/tailscale* 2>/dev/null || true
pgrep -af 'tailscale|duo-tailscale' 2>/dev/null || echo "(none running)"
echo "--- tailscale status summary (sanitized) ---"
python3 -c '
import json, subprocess
try:
    raw = subprocess.check_output(["tailscale", "status", "--json"], stderr=subprocess.STDOUT, text=True, timeout=5)
    d = json.loads(raw)
    s = d.get("Self") or {}
    print("BackendState:", d.get("BackendState"))
    print("AuthURL_present:", bool(d.get("AuthURL")))
    print("Self_Online:", s.get("Online"))
    print("Self_Relay:", s.get("Relay"))
    print("Health:", d.get("Health"))
    print("PeerCount:", len(d.get("Peer") or {}))
except Exception as e:
    print("tailscale status --json error:", e)
' 2>/dev/null
echo "--- tailscale netcheck / control reachability ---"
timeout 6 curl -s -o /dev/null -w "login.tailscale.com: %{http_code}\n" https://login.tailscale.com 2>/dev/null || echo "login.tailscale.com: unreachable"
timeout 6 curl -s -o /dev/null -w "controlplane.tailscale.com: %{http_code}\n" https://controlplane.tailscale.com 2>/dev/null || echo "controlplane.tailscale.com: unreachable"
echo "--- tailscaled journal (last 35) ---"
journalctl -u tailscaled -b --no-pager -n 35 2>/dev/null || true

echo -e "\n=== 4. DISPLAY & PLASMA ==="
for s in /sys/class/drm/card*-*/status; do
  [ -e "$s" ] && echo "  $(basename "$(dirname "$s")"): $(cat "$s")"
done
for b in /sys/class/backlight/*; do
  [ -e "$b" ] && echo "  backlight $(basename "$b"): $(cat "$b/brightness")/$(cat "$b/max_brightness")"
done
echo "--- kscreen-doctor ---"
as_duo kscreen-doctor -o | grep -E "^Output|^\s+Enabled|^\s+Geometry|^\s+Scale" | head -n 30 || true
echo "--- plasma user services ---"
for u in plasma-plasmashell.service duo-backkey.service; do
  echo "  $u: $(su - duo -c "XDG_RUNTIME_DIR=/run/user/1000 systemctl --user is-active $u" 2>/dev/null || echo unknown)"
done
stat -c '%y %n' /home/duo/.cache/ksycoca6_* 2>/dev/null || true

echo -e "\n=== 5. INPUT & SYSTEM DAEMONS ==="
for svc in inputplumber duo-mouse duo-fan duo-lid duo-pad-node duo-brightness-guard duo-bottom-detect duo-usb-gadget duo-sshfix ssh tailscaled NetworkManager; do
  printf "  %-22s %s\n" "$svc" "$(systemctl is-active "$svc" 2>/dev/null || echo missing)"
done
echo "--- listeners on 22 / 2222 ---"
ss -ltnp 2>/dev/null | grep -E ':22 |:2222 ' || echo "(none)"
echo "--- InputPlumber ProfilePath ---"
busctl call org.shadowblip.InputPlumber /org/shadowblip/InputPlumber/CompositeDevice0 org.freedesktop.DBus.Properties Get ss org.shadowblip.Input.CompositeDevice ProfilePath 2>/dev/null || echo "(unavailable)"
echo "--- input devices ---"
for f in /sys/class/input/event*/device/name; do
  [ -r "$f" ] && echo "  $(basename "$(dirname "$(dirname "$f")")"): $(cat "$f")"
done

echo -e "\n=== 6. AUDIO, VOLUME SLIDER & PIPEWIRE ==="
aplay -l 2>/dev/null || true
arecord -l 2>/dev/null || true
echo "--- wpctl status ---"
as_duo wpctl status | sed -n '1,40p' || true
echo "--- amixer controls count & test ---"
amixer -c 0 controls 2>&1 | wc -l
echo "  numid=1:"
amixer -c 0 cget numid=1 2>&1 | head -n 6 || true
echo "  numid=2:"
amixer -c 0 cget numid=2 2>&1 | head -n 6 || true
echo "--- AW88166 regmap (0x34 / 0x35 regs 01, 05) ---"
for addr in 0-0034 0-0035; do
  if [ -r "/sys/kernel/debug/regmap/$addr/registers" ]; then
    echo "  $addr: $(grep -E '^(01|05):' "/sys/kernel/debug/regmap/$addr/registers" | tr '\n' ' ')"
  else
    echo "  $addr: regmap unreadable"
  fi
done
echo "--- PipeWire filter-graph / LV2 plugins ---"
ls -la /usr/lib/aarch64-linux-gnu/spa-0.2/filter-graph/ 2>/dev/null || echo "(no filter-graph dir)"
dpkg-query -W -f='${Package}\t${Version}\t${Status}\n' '*pipewire*' '*spa-0.2*' '*lilv*' '*lsp-plugins*' 2>/dev/null | grep 'install ok' || true

echo -e "\n=== 7. POWER, THERMAL & REMOTEPROC ==="
for r in /sys/class/remoteproc/*; do
  [ -e "$r" ] && echo "  $(basename "$r"): $(cat "$r/state" 2>/dev/null)"
done
for p in /sys/class/power_supply/*; do
  [ -e "$p" ] || continue
  n=$(basename "$p")
  st=$(cat "$p/status" 2>/dev/null || true)
  cap=$(cat "$p/capacity" 2>/dev/null || true)
  cur=$(cat "$p/current_now" 2>/dev/null || true)
  vol=$(cat "$p/voltage_now" 2>/dev/null || true)
  echo "  $n: status=$st cap=$cap% cur=$cur uA vol=$vol uV"
done
for z in /sys/class/thermal/thermal_zone*; do
  [ -e "$z" ] && echo "  $(basename "$z") ($(cat "$z/type" 2>/dev/null)): $(cat "$z/temp" 2>/dev/null)"
done

echo -e "\n=== 8. NETWORK & WIRELESS (SANITIZED) ==="
nmcli -t -f DEVICE,TYPE,STATE dev 2>/dev/null || true
ip -br addr 2>/dev/null || true
rfkill list 2>/dev/null || true
iw dev wlan0 link 2>/dev/null | grep -E 'freq:|RX:|TX:|signal:' || echo "(wlan0 not linked)"
