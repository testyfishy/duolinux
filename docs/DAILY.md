# Daily use — Duo Lite

> [!NOTE]
> **Updated `2026-12-10`:** DuoLinux runs **KDE Plasma 6 Wayland** (`kwin_wayland` over `/opt/mesa-a610` Mesa `26.3.1`) with the 9-app **DuoStack** C++20/Qt6 suite (`DuoLaunch`, `DuoSteam`, `DuoRetroid`, `DuoFin`, `DuoApps`, `DuoStore`, `DuoNet`, `DuoMedia`, `DuoSettings`), **`DuoLite Control`**, **`duo-kbd`** on-screen keyboard, and **`InputPlumber v0.85.0`** (`Select +` shortcuts & mouse/gamepad profiles). Early Sway/cockpit notes have been replaced with current daily workflows.

## First five minutes

The image ships with user `duo` and password `duo`.

```sh
passwd
duo-keys                   # copy the device public key to your server
sudo tailscale up --ssh    # join your tailnet (native TUN mode works on 7.2.11-nf-va48-a73-p2)
```

## Dual-Screen Desktop & DuoStack

- **Top screen (`DSI-1`, 5.5" `1920×1080` @ 60 Hz):** Full-screen gaming (DuoSteam, DuoRetroid, native Linux/Wine ports), video (`DuoFin` with Venus `AR50` HW decode), browsers, and desktop apps — running with `0.00%` KWin direct-scanout overhead.
- **Bottom screen (`DP-1`, 4.2" `1280×960` @ 60 Hz):** `DuoLaunch` home launcher, **`DuoLite Control`** (fan/power profiles: Quiet / Balanced `PWM ≤ 80` / Max Performance, Wi-Fi, Bluetooth, brightness, audio, controller mode), `duo-kbd` touch keyboard, or secondary emulator screen (NDS / 3DS dual-screen play).

### On-Screen Keyboard & Touch

Touch works on both `DSI-1` (Himax HX83112A) and `DP-1` (Focaltech FT5452). The built-in **`duo-kbd`** Qt/Wayland on-screen keyboard replaces the early `wvkbd` prototype and toggles from `DuoLite Control` or via `duo-backkey.service`.

## SSH and tmux

```sh
ssh server
tmux new -As main
```

`mosh` is installed for links that drop:

```sh
mosh server -- tmux new -As main
```

## Tailscale

**Fully working in native TUN mode** on `7.2.11-nf-va48-a73-p2` (`CONFIG_NF_TABLES`, `iptables`, and policy routing `CONFIG_IP_MULTIPLE_TABLES` enabled since the `7.2.11-nf` kernel rebase; see [TAILSCALE.md](TAILSCALE.md) for historical `7.2.0` context).

```sh
tailscale status
tailscale netcheck
sudo tailscale up --ssh --accept-routes
```

Unattended provisioning: put a reusable auth key in `/etc/duo/tailscale.authkey` before first boot.
The file is mode 0600 and is read once by `duo-firstboot`. Delete it afterwards if you do not want the
key on the device.

Tailscale SSH (`--ssh`) is the easy way in from your laptop. Plain OpenSSH is also running; password
auth is off. Add keys with `duo-keys add`.

## Wi-Fi

```sh
nmtui
# or
nmcli device wifi list
nmcli device wifi connect "SSID" password "..."
```

WCN3990 is 2.4/5 GHz Wi-Fi 5. `NetworkManager` is the only network manager (with `DuoNet` / KDE Plasma NM applet on the desktop); `systemd-resolved` handles DNS.

## Files and USB drives

Dolphin (KDE file manager) and `nnn` are installed. `udisks2` mounts USB drives under `/media`. exFAT is supported; install `ntfs-3g` if you need NTFS writes.

## Power, Fan Profiles & Suspend

```sh
/usr/local/bin/duo-power-profile status          # quiet | balanced (default, PWM <= 80) | max
cat /sys/class/thermal/thermal_zone*/temp
cat /sys/class/hwmon/hwmon*/fan1_input 2>/dev/null
```

- **Balanced Mode (default):** `schedutil` + `simple_ondemand` + fan cap `PWM ≤ 80` (~40% fan speed, quiet daily gaming; `98–100%` of Max Performance on most workloads).
- **Max Performance:** `duo-power-profile max` (or toggle in `DuoLite Control`) pins Cortex-A73 `2016 MHz` + Adreno 610 `950 MHz` + high cooling (`PWM 140`) for CPU/GPU-heavy PS2 `2×` HD, 3DS, and synthetic benchmarks.
- **Lid Suspend:** Verified working with `s2idle` / hall-sensor lid close & wake, clean Wi-Fi/BT/audio/display resume (`2.625 s` cold boot is also available). See [SUSPEND.md](SUSPEND.md).

## Updates

```sh
sudo apt update
sudo apt full-upgrade
sudo reboot
```

Custom kernel (`7.2.11-nf-va48-a73-p2`), `/opt/mesa-a610`, `/opt/fex-2612`, and DuoStack packages are deployed from this repository rather than Debian's archive; see [BUILD.md](BUILD.md) and [KERNEL.md](KERNEL.md).

Back up:

```sh
sudo tar -C / -czf /home/duo/duo-backup.tgz etc/duo home/duo/.ssh var/lib/tailscale
```

## Troubleshooting

| Symptom | Check |
|---|---|
| Health / persistence audit | `sudo /usr/local/bin/duo-health-check.sh` (`PASS=23 WARN=0 FAIL=0`) |
| Desktop / compositor issue | `journalctl --user -u plasma-kwin_wayland.service -b`, `kscreen-doctor -o` |
| One screen black | `kscreen-doctor -o`, `dmesg \| grep -i -E 'panel\|hx83112\|wl818'` |
| Power / fan profile check | `/usr/local/bin/duo-power-profile status` (check `refcount` and `pwm1`) |
| No Wi-Fi | `dmesg \| grep -i ath10k`, `ath10k/WCN3990/hw1.0/retroid-duolite/` |
| No Bluetooth | `dmesg \| grep -i wcn3950`, `retroid-duolite/cmnv13.bin` |
| No audio / mic | `wpctl status`, `amixer -D hw:0 controls`, see [SPEAKERS-NEXT.md](SPEAKERS-NEXT.md) & [MICROPHONE.md](MICROPHONE.md) |
| Tailscale stuck | `journalctl -u tailscaled`, `tailscale netcheck` |
| Boots ROCKNIX instead of Debian | ABL ignored the external initrd; see [BOOT.md](BOOT.md) |

## Controller profiles, `Select +` window actions & soak checks

- Three InputPlumber profiles live under [`out/device-config/etc-inputplumber/profiles/`](../out/device-config/etc-inputplumber/profiles/) and `/etc/inputplumber/profiles/`:
  - `mouse-left.yaml` (default active profile): left stick points (`speed_pps: 900`), right stick scrolls, `Select` emits `KeyF15`, `Start` emits `KeyF14`.
  - `mouse-right.yaml`: right stick points (`speed_pps: 900`), right stick scroll fallback, `Select -> KeyF15`, `Start -> KeyF14`.
  - `gamepad.yaml`: full pass-through for face buttons, bumpers, sticks, D-pad, `Duo select`/`Duo start`, and **`Duo l2` (`LeftTrigger`) / `Duo r2` (`RightTrigger`)**, with no wheel mapping stealing `RightStick`.
- User service `duo-backkey.service` watches `Retroid Pocket Duo Lite Gamepad`, `InputPlumber Keyboard`, and `duo-on-screen keyboard` at `~0.07%` CPU (`5.5 MiB` RSS) to dispatch KWin shortcuts (`Window to Previous Screen`, `Window to Next Screen`, `Window Close`), bottom-screen toggle (3s hold), and OSK toggles.
- See [`CONTROLLER-AND-STREAMING-SOAK.md`](benchmarks/CONTROLLER-AND-STREAMING-SOAK.md) for the `5x` `LoadProfilePath` switch test and CPU/capability measurements.
