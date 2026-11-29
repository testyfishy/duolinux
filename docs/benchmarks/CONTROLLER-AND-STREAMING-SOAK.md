# Controller & Streaming Soak Verification

Baseline soak measurements collected live on the Retroid Pocket Duo Lite (`7.2.11-nf #11`, Debian 13 `trixie` arm64).

## 1. InputPlumber, L2/R2 Pass-Through & `duo-backkey` Soak (Priority 5)

- **Profile drift diagnosed & resolved (`duo-controller-apply.cpp` fixed & deployed):**
  - **Before (A — original binary with `/etc/duo/controller.json` `l2: none`, `r2: none`):** Running `/usr/local/bin/duo-controller-apply` stripped `Duo l2` (`LeftTrigger -> LeftTrigger`) and `Duo r2` (`RightTrigger -> RightTrigger`) from `/etc/inputplumber/profiles/gamepad.yaml` and injected `Duo right stick scroll` (`RightStick -> wheel`) into `gamepad.yaml`.
  - **Root-cause fix ([`duo-controller-apply.cpp`](../../tools/duo-daemons/duo-controller-apply.cpp)):** Guarded the empty trigger skip with `!withPassthrough` so `gamepad.yaml` always keeps analog `LeftTrigger`/`RightTrigger` pass-through even when desktop mouse mode sets `l2`/`r2` to `none`, and restricted `Duo right stick scroll` generation to `!withPassthrough` (`mouse-*.yaml` only).
  - **After (B — compiled natively on device with `g++ -O2 -std=c++20 -Wall -Wextra`, `0` warnings):** Re-running `/usr/local/bin/duo-controller-apply` (`rewrote 52 mappings across the profiles`) preserves `Duo l2` (`LeftTrigger -> LeftTrigger`) and `Duo r2` (`RightTrigger -> RightTrigger`) in `gamepad.yaml` with `0` wheel/scroll mappings, while retaining `Duo right stick scroll` in `mouse-left.yaml` and `mouse-right.yaml`. Synced live `/etc/inputplumber/profiles/*.yaml` into [`out/device-config/etc-inputplumber/profiles/`](../../out/device-config/etc-inputplumber/profiles/).
- **D-Bus `LoadProfilePath` stress test:**
  - `5x` consecutive `org.shadowblip.Input.CompositeDevice.LoadProfilePath` switches between `/etc/inputplumber/profiles/gamepad.yaml` and `/etc/inputplumber/profiles/mouse-right.yaml` (`-> gamepad.yaml` + `/usr/local/bin/duo-mouse-apply` restore): **all switches succeeded (`0` errors, `inputplumber` `NRestarts=0`)**.
- **Virtual gamepad capabilities (`evdev` ioctl check):**
  - Physical controller (`/dev/input/event5`, `Retroid Pocket Duo Lite Gamepad`): `EV_ABS = [0, 1, 3, 4]` (`ABS_X`, `ABS_Y`, `ABS_RX`, `ABS_RY`), triggers polled via `0003-needs-poll.patch`.
  - Virtual X360 pad (`/dev/input/event9`, `Microsoft X-Box 360 pad`): `EV_ABS = [0, 1, 2, 3, 4, 5, 16, 17]` (both sticks, both triggers `ABS_Z`/`ABS_RZ`, and D-pad hat axes) + `15` `EV_KEY` codes.
- **15-second idle soak & service footprint (`7.2.11-nf #11`):**
  - `inputplumber.service` (`system`): `active (running)`, `0.240 s` CPU in 15 s (**`1.60%`** of 1 core), `MemoryCurrent = 16,506,880 B` (`~15.7 MiB`), `NRestarts = 0`.
  - User service `duo-backkey.service` (`active (running)`, `0.07%` of 1 core over 15 s, `5.5 MiB` RSS, `NRestarts=0`) handles KWin `/component/kwin` `invokeShortcut` (`Window to Previous Screen`, `Window to Next Screen`, `Window Close`), bottom screen toggle (`kscreen-doctor` / `duo-bottom-backlight`), and `duo-on-screen keyboard`.

## 2. Tailscale, Wi-Fi, Firefox ESR & 90-Second Venus Streaming Soak (Priority 6)

- **Tailscale (`1.104.7-tfb3b9b296-g0651cc45e`):** `tailscaled` active, `tailscale0` `UP,LOWER_UP` (`POINTOPOINT`), `BackendState = Running`, `TUN = True`, `Self.Online = True`, `Health = []` (`0` warnings), `6/11` peers online.
- **Firefox ESR (`efylxz33.default-esr`):** Verified user-installed add-ons in `extensions.json` contain only `uBlock Origin` and `Bitwarden Password Manager` (zero `PopUpOFF` / `Privacy Badger` bloat).
- **Wi-Fi (`wlan0`):** Connected on `5745.0 MHz` (`5 GHz`), `-68` to `-69 dBm`, `97.6–130.0 MBit/s` VHT (`MCS 2–3`, `80 MHz`, `VHT-NSS 1`).
- **90-second continuous `1080p30` H.264 (`8 Mbit/s`) HTTP -> Venus hardware decode soak:**
  - Pipeline: local HTTP server -> `gst-launch-1.0 souphttpsrc ! qtdemux ! h264parse ! v4l2h264dec ! fakesink sync=true` (`6` sequential 15 s passes = `93.51 s` total wall-clock runtime; single-pass unthrottled baseline `8.760 s` for 15 s = `~1.71x` realtime).
  - Result: **`6/6` passes exited `0`**, pass durations `15.520–15.595 s`, **`0` new `dmesg` lines** (no Venus/IOMMU/DPU/Wi-Fi faults), `tailscale0` remained `Running` / `online=True` / `0` health warnings throughout.
  - 10-second telemetry envelope across the 90 s run:
    - System CPU: **`9.0%–9.9%`** total across all 8 cores
    - RAM used: **`1,489–1,513 / 5,473 MB`** (stable, no growth)
    - Peak thermal (`pm6125-thermal`): **`51.1 °C–51.8 °C`** (stable/cooling slightly during run)
    - Fan speed: **`4,085–4,147 RPM`**

### Paired 60-Second `1080p30` (`8 Mbps`) Streaming A/B Soak (SW `ffmpeg` vs HW Venus)

Served from an in-process HTTP server (`127.0.0.1:18999`, `clip_60s.mp4`, `57.80 MiB`, `H.264 High`, `-bf 0`) back-to-back with a `10 s` cooldown between runs:

| Metric | Run A: CPU SW (`ffmpeg -re -c:v h264 -f null -`) | Run B: HW Venus (`gst-launch-1.0 souphttpsrc ! ... ! v4l2h264dec ! fakesink sync=true`) |
|---|---|---|
| Exit Code & `dmesg` Delta | `rc = 0`, `0` new `dmesg` lines | `rc = 0`, `0` new `dmesg` lines |
| Wall-Clock Duration (`60 s` stream) | `80.75 s` (`+20.75 s` behind realtime under thermal saturation) | **`60.80 s`** (**`1.00×` realtime**) |
| Decoder Process CPU (`user + sys`) | `527.77 s` (`653.6%` of 1 core) | **`30.65 s` (`-94.2%` / `17.2×` less)** (`50.4%` of 1 core) |
| System CPU (8-core median / peak) | `89.9%` median / `94.9%` peak | **`11.3%` median / `11.7%` peak** |
| Peak Thermal Zone Temp | `84.1 °C` (climbed from `81.9 °C`) | **`53.6 °C` peak** (cooled monotonically `53.6 -> 50.6 °C`, **`-30.5 °C`**) |
| Fan Speed Envelope | `6,796 -> 10,605 RPM` | **`9,509 -> 5,449 RPM`** (spindle-down from SW cooldown) |
| Working RAM Used / Avail | `1,888–1,913 / 5,473 MB` (`3,560–3,585 MB` avail) | **`1,262–1,282 / 5,473 MB`** (`4,191–4,211 MB` avail, **`-626 MB`**) |
| Battery Draw During Soak (USB connected) | `4.450–4.459 V`, spikes up to `-326 mA` | **`4.463–4.465 V`, `0 mA`** throughout |
| `tailscale0` & `wlan0` (sampled every 10 s) | `Running`, `Online=True`, `Health=[]`; `5745 MHz`, `-68..-70 dBm`, `rx=433.3 Mbps` | `Running`, `Online=True`, `Health=[]`; `5745 MHz`, `-68..-69 dBm`, `rx=433.3 Mbps` |
