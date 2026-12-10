# Final-Pass Hardware, Efficiency & Cleanup Audit (Items 1–5 — Point-in-Time Snapshot, `2026-11-29`)

> [!NOTE]
> **Historical Point-in-Time Snapshot (`2026-11-29`):** Preserved for audit traceability. Subsequent milestones (`M0–M9` + Phases A–C, `fd48507`, `2026-12-10`) upgraded the stack to Lean `K1` **`7.2.11-nf-va48-a73-p2`** (`2.625 s` boot), **`Mesa 26.3.1` `0001..0007`**, **`10 ms` GPU polling**, **9-app DuoStack**, and **`52/52` Persistence + `23/23` Health (`PASS=23 WARN=0 FAIL=0`)** — see [`docs/STATE.md`](../STATE.md) and [`docs/PERFORMANCE.md`](../PERFORMANCE.md).

**Device:** Retroid Pocket Duo Lite (`Qualcomm SM6125`) · Debian 13 `trixie` (`aarch64`) · KDE Plasma `6.3.6` Wayland  
**Kernel:** `Linux duo 7.2.11-nf #12 SMP PREEMPT_DYNAMIC Sun Nov 29 01:28:15 MST 2026 aarch64`  
**Audit Date:** 2026-11-29  
**Regression Gate:** `toolkit/duo-health-check.sh` -> **`PASS=22 WARN=1 FAIL=0`** (post cold reboot)

---

## 1. Paired Before (A) vs After (B) Cold-Reboot A/B Benchmarks

All "After (B)" measurements were collected following a clean cold reboot (`systemctl reboot`) on the updated eMMC `initrd.img`, tightened systemd permissions, and `DP-1` `PreferAccuracy` color pipeline setting.

| Item | Metric | Before (A) | After (B, Cold Reboot) | Delta / Result |
|---|---|---:|---:|---|
| **Item 1** | `systemd[1]` permission warnings in `dmesg` | `7` (`2` world-writable + `5` executable) | **`0`** | **`-100%`** (persists across reboot via `/duo-init` overlay `chmod 0644`) |
| **Item 1** | World-writable (`0666`/`0777`) or executable (`0755`) unit files (system + user) | `8` files + `1` dir (`inputplumber*.service`, `10-rocknix.conf`, `qrtr-ns`/`rmtfs`/`tqftpserv` + drop-ins) | **`0`** | **`-100%`** (all `0644` files / `0755` dir) |
| **Item 2** | Boot `dmesg` DPU `LM_1, invalid DSPP_-1` error triples (lines) | `26` triples (`78` lines) | **`0` triples (`0` lines)** | **`-100%`** via `DP-1` `colorPowerTradeoff=PreferAccuracy` (Night Color stays enabled) |
| **Item 2** | Live `NightLight.preview(3500)` + `stopPreview` DPU `LM_1` delta | `+32` to `+36` triples (`+96` to `+108` lines) | **`0` triples (`0` lines)** | **`-100%`** (KWin shader Night Light avoids SM6125 `LM_1` lacking DSPP) |
| **Item 2** | Total `journalctl -b -p err` lines | `110` | **`29`** | **`-73.6%`** (`-81` error lines; remaining 29 are known benign Q6ASM/SoundWire/udev info logs) |
| **Item 3** | Kernel + initramfs boot time (`systemd-analyze`) | `17.957 s` | **`2.975 s`** | **`-14.982 s`** (**`6.04×`** faster; removed leftover `sleep 15` in `/duo-init`) |
| **Item 3** | Time to `graphical.target` (kernel + userspace) | `49.949 s` (`17.957 + 31.992 s`) | **`36.898 s`** (`2.975 + 33.923 s`) | **`-13.051 s`** (**`-26.1%`**) |
| **Item 3** | Total `systemd-analyze` startup | `80.261 s` (`1m 20.261s`) | **`67.156 s`** (`1m 7.156s`) | **`-13.105 s`** (**`-16.3%`**) |
| **Item 4** | Hall lid sensor (`gpio94` / `event3`) software & history check | `SW_LID=1` (`0` IRQs) | **Verified working** | `duo-lid` journal confirmed `open` on boots `-9..-6` (`Nov 28 13:41`–`Nov 29 00:55`), switched `closed` at `01:03`, and executed clean suspend at `01:14`; DTS `GPIO_ACTIVE_LOW` unchanged |
| **Item 4** | 3.5 mm `WCD9370` headset jack UCM2 control audit | Untested control chain | **`52/52` controls present** | `0` missing ALSA controls across all 7 WCD937x / RX-Macro / HiFi UCM2 files; `Headphone Jack` & `Mic Jack` present (awaits physical listening test) |
| **Item 5** | `60-duo-perf.rules` & `docs/STATE.md` GPU polling sync | `10 ms` stale in `STATE.md` & `etc-udev/` vs `50 ms` live | **Synced (`50 ms`)** | `5900000.gpu` `polling_interval = 50 ms` consistent across live device, `out/device-config/`, and docs |
| **System** | Quiet 5 s idle CPU busy (8 cores) | `2.00%` (`0.16` cores) | **`1.50%`** (`0.12` cores) | Both clusters (`cpu0–3`, `cpu4–7`) settle to `300 MHz`; GPU settles to `320 MHz` |
| **System** | All-`hwmon` read latency / DPU underruns / Failed units | `26.2 ms` / `0` / `0` | **`24.7 ms` / `0` / `0`** | `0094` intact, `TX_DEC0 Volume = 120` persisted, `PASS=22 WARN=1 FAIL=0` |

---

## 2. Quiet-Idle CPU, Wakeup & IRQ Efficiency Profile

> [!NOTE]
> **Follow-up ([Goal 13 — IDLE-EFFICIENCY-AND-THERMALS.md](IDLE-EFFICIENCY-AND-THERMALS.md)):** The two largest idle wakeup sources identified in this audit — `inputplumber` (`415.8–451.2 ctx/s`) and `IRQ 141` (`pwmfan` `141.5–162.8 IRQs/s`) — were subsequently eliminated to **`0.00 ctx/s`** (`0.00%` CPU across all 8 threads via [`0004-zero-idle-poll.patch`](../../out/inputplumber-fork/0004-zero-idle-poll.patch)) and **`0.0 IRQs/s` (`0 RPM`)** via the `60 °C / 54 °C` `duo-fan` quiet curve, with all remaining `duo-*` daemons pinned to Cortex-A53 (`AllowedCPUs=0-3`) and `duo-health-check.sh` at **`PASS=23 WARN=0 FAIL=0`**.

Measured across clean idle windows (no active foreground workload, `kwin_wayland` + `plasmashell` pinned to A73 `4-7`, background daemons pinned to A53 `0-3`):

| Process / IRQ | Idle CPU (% of 1 core) | Context Switches / Rate | Notes |
|---|---:|---:|---|
| `inputplumber` (`v0.85.0`, A53 `0-3`) | `3.37%` | `415.8 ctx/s` | Largest idle consumer (`~0.42%` of 8 cores): processes continuous 125 Hz gamepad UART frames (`171` + `128 ctx/s`) plus two `60.7 Hz` `hrtimer_nanosleep` timers (`TID 572/594`). |
| `kworker` (`ttyHS-qcom_geni_uart`) / `IRQ 122` | `1.31%` | `62.1 ctx/s` / `125.0 IRQs/s` | Hardware `rsinput` gamepad MCU UART streaming at 125 Hz. |
| `IRQ 141` (`msmgpio 0 Edge fan`) | — | `141.5 IRQs/s` | Fan tachometer (`4,235 RPM / 60 × 2 pulses/rev = 141.2 Hz`) at `pwm1=27` holding idle SoC at `50.6–54.1 °C`. |
| `duo-backkey` (user service, 2 threads) | `0.37%` | `8.0 ctx/s` | `4 Hz` (`250 ms`) poll per thread. |
| `tailscaled` (A53 `0-3`) | `0.19%` | `15.9 ctx/s` | TUN mode active, `Online: True`, `Health: []`. |
| `duo-lid` / `duo-fan` / `duo-brightness-guard` | `0.09–0.19%` | `0.5–3.9 ctx/s` | Negligible CPU overhead. |
| `duo-kbd` / `duo-input-boost` | `0.00%` | `0.0 ctx/s` | Purely event-driven; `7.9 MB` / `1.2 MB` RSS. |
| `kwin_wayland` / `plasmashell` / `pipewire` | `0.00%` | `0–1.7 ctx/s` | All PipeWire nodes cleanly suspended (`S`) at idle, `0` XRUNs/ERRs. |

- **Memory / Swap / Storage:** `1,219 MiB` used / `4,253 MiB` available of `5,473 MiB` RAM; `2.7 GiB` `zstd` `zram0` swap (`4 KB` used); eMMC `/` (`mmcblk1p89`) `9.6G / 69G` (`14%`).

---

## 3. Itemized Hardware, Driver & Firmware Verification Checklist

| Subsystem | Component | Driver / Firmware | Status | Notes |
|---|---|---|---|---|
| **SoC** | SM6125 8-core CPU (4×A53 + 4×A73) | `cpufreq-dt`, `schedutil`, PSCI v1.0 | **Pass** | Scales `300–1804.8 MHz` / `300–2016 MHz`; clean `300 MHz` idle. |
| **SoC** | Interconnects & DDR BWMON | `qnoc-sm6125` + `qcom-bwmon` (`1b8e200.pmu`) | **Pass** | `0` deferred probes; dynamic `1,804,000 kBps` vote + `1,270,761 kBps` RT MDSS vote active. |
| **SoC** | ADSP / Modem Remoteprocs | `qcom_q6v5_pas` (`adsp.mbn`, `modem.mbn`) | **Pass** | Both `running`; APR `4:3/4/7/8` & QRTR services active. |
| **SoC** | Hardware TRNG | `qcom_hwrng` (`0091`) | **Pass** | Active (`rng_current = qcom_hwrng`). |
| **Display** | Top Panel (`DSI-1`) & Bottom Panel (`DP-1`) | `msm_dpu` (`0082`/`0083`) + `edid/bottom-screen.bin` | **Pass** | `DSI-1` primary (`0,0 1200x675`, `rot 2`, `1.6`), `DP-1` secondary (`0,675 800x600`, `rot 1`, `1.6`), `0` underruns, `0` `LM_1 / DSPP_-1` errors (`PreferAccuracy`). |
| **Display** | Top & Bottom Backlights | `pwm_bl` (`0092`, `platform`) + `serial0-0` (`raw`) | **Pass** | Isolated cleanly, both `bl_power=0`, active brightness sliders. |
| **GPU / Video** | Adreno 610 + Venus AR50 | `msm` (`a630_sqe.fw`) + Mesa `25.0.7` (`/opt/mesa-a610`) + `qcom-venus` (`venus.mdt`) | **Pass** | OpenGL `4.6` / GLES `3.2` (`FD610`), Vulkan `Turnip Adreno 610`, `320–950 MHz` devfreq (`poll=50 ms`), `/dev/video0` & `/dev/video1` active. |
| **Audio** | Stereo Speakers (`0-0034`/`0-0035`) | `aw88166` (`0089`) + `q6asm` (`0080`) + `aw883xx_acf.bin` (`0x8001`) | **Pass** | `0` `pa stop check` errors, `effect_input.speaker_loudness` active, `0` XRUNs/ERRs. |
| **Audio** | Built-in MEMS Mic (`DMIC2`) | `lpass-tx-macro` (`0081`/`0091`) + UCM `TX_DEC0=120` + `52-duo-mic-s16.conf` | **Pass** | `+36 dB` persisted across reboot, true 16-bit `S16LE`, full-duplex verified. |
| **Audio** | 3.5 mm Headset Jack (`WCD9370`) | `wcd937x_codec` (`sdw:2`/`sdw:3`) | **Ready** | `52/52` UCM2 controls + `Headphone Jack`/`Mic Jack` verified present; awaits physical plug-in test. |
| **Haptics** | LRA Motor (`0-005a`) | `aw86927-haptics` (`event4`) | **Pass** | Bound with `EV_FF` capabilities `107030000 0`. |
| **Input** | Dual Touchscreens + Gamepad + Keys | `Himax` (`DSI-1`), `ft5x06` (`DP-1`), `rsinput` + `InputPlumber v0.85.0`, `pm8941`/`gpio-keys` | **Pass** | Exact touch-to-output bindings, `mouse-left.yaml` active, unit perms hardened to `0644`. |
| **Sensors** | Lid Hall Sensor (`gpio94`) & PMIC ADCs | `gpio-keys-lid` (`event3`) + `duo-lid`, `iio:device0/1` | **Pass** | Historical `open`/`closed`/suspend cycle verified; IMU is SSC-only (known platform limit). |
| **Wireless** | Wi-Fi (WCN3990) + Bluetooth + USB-C + Tailscale | `ath10k_snoc` (`0094`), `hci_uart` QCA (`cmbtfw13.tlv`/`cmnv13.bin`), `dwc3`/`tcpm`, `tailscaled` | **Pass** | 5 GHz 80 MHz VHT up, BT `Powered: yes`, `usb0` UP, Tailscale `Running / Online / []`. |
| **Power / Thermal** | Battery, USB-PD, Fan, Thermals, RTC | `qcom_smbx` (`0088`), `qcom-tsens`, `pwmfan`, `duo-clock-restore` | **Pass** | `0 uA` passthrough, `80/85%` thresholds writable, `24.7 ms` `hwmon` read, `4,235 RPM` fan; PMIC RTC read-only workaround active (`NTP synced`). |
| **Storage** | eMMC (`mmcblk1`), microSD (`mmcblk0`), ZRAM | `sdhci_msm`, `zram` (`zstd`) | **Pass** | eMMC `HS400 enhanced strobe` (`192 MHz` 8-bit, `[none]`, `ra=256`), microSD `SDR104` (`100 MHz` 4-bit), `2.7 GiB` swap. |
| **Userland** | Plasma 6, `duo-kbd` + `whisper-cli`, `DuoLite Control`, 7-app `DuoStack` | Native C++20/Qt6/Wayland binaries | **Pass** | `0` failed system or user units, `duo-kbd` `0.0%` idle CPU, all 3 Whisper models & 7 DuoStack apps deployed. |

---

## 4. Exact Changes Applied

1. **Systemd unit permissions (Item 1):** Fixed world-writable (`0666`/`0777`) permissions on `inputplumber.service`, `inputplumber-suspend.service`, `inputplumber.service.d/`, and `10-rocknix.conf` (`0644`/`0755`), and fixed executable (`0755` → `0644`) permissions on `qrtr-ns.service`, `rmtfs.service`, `tqftpserv.service`, their `10-order.conf` drop-ins, and `99-usb0.conf` — both live and inside `/duo-init` so the FAT32 `duolinux-overlay` never resets them on reboot.
2. **DPU `LM_1 / DSPP_-1` elimination (Item 2):** Set `DP-1` `colorPowerTradeoff` to `"PreferAccuracy"` via `kscreen-doctor output.DP-1.colorPowerTradeoff.preferAccuracy` and synced [`out/device-config/kwinoutputconfig.json`](../../out/device-config/kwinoutputconfig.json).
3. **15-second boot pause removal (Item 3):** Removed the leftover `sleep 15` (`pausing 15s so the screen can be photographed`) from eMMC `/dev/mmcblk1p88/initrd.img` `/duo-init` (keeping `initrd.img.pre-item3.bak` backup and leaving microSD rescue `mmcblk0p1` untouched) and synced [`toolkit/build_boot2.py`](../../toolkit/build_boot2.py).
4. **Docs & config sync (Items 4–5):** Verified Hall sensor history and all `52/52` `WCD9370` UCM2 controls, synced [`out/device-config/etc-udev/60-duo-perf.rules`](../../out/device-config/etc-udev/60-duo-perf.rules) (`polling_interval="50"`), and updated [`docs/STATE.md`](../STATE.md), [`docs/PLASMA.md`](../PLASMA.md), [`docs/benchmarks/README.md`](README.md), and [`CHANGELOG.md`](../../CHANGELOG.md).
