# System Responsiveness & Stall Elimination (`0087` + Desktop Tuning)

**Target:** Retroid Pocket Duo Lite (`SM6125`, `4× Cortex-A53` + `4× Cortex-A73`, `5.3 GiB` LPDDR4X, Debian 13 trixie, KDE Plasma 6.3 Wayland)  
**Kernel:** `7.2.11-nf #5` with [`0087-interconnect-qcom-sm6125-add-active-bus-clock-floor.patch`](../../kernel/patches/7.2.11/0087-interconnect-qcom-sm6125-add-active-bus-clock-floor.patch)

---

## 1. Root Causes Diagnosed on Live Hardware

1. **LPDDR4X (`BIMC`) & NoC clock collapse to `19.2 MHz` when Venus is idle:**
   - [`0084`](../../kernel/patches/7.2.11/0084-interconnect-qcom-add-SM6125-provider-and-videocc-DT-nodes.patch) wired `5a00000.video-codec` (Venus) onto `qnoc-sm6125` with `.keep_alive = true`, while `cpu_bwmon`, GPU, and DPU do not yet register interconnect votes.
   - Whenever Venus closed or idled (`bw = 0`), `qcom_icc_set()` in `drivers/interconnect/qcom/icc-rpm.c` clamped `active_rate` down to `ICC_BUS_CLK_MIN_RATE` (`19200 kHz`), pinning LPDDR4X (`bimc_clk`), `snoc`, and `cnoc` to their minimum `19.2 MHz` OPP (`420 MB/s` C `memcpy` and `2479 ms` Firefox WebRender `WaitFlushedEvent` stalls).
2. **Kernel `synchronize_rcu_normal` stalls from obsolete `duo-padhotkeys.service`:**
   - `/usr/local/bin/padhotkeys` (a Sway-era script superseded by `duo-backkey.service`) spun every `1.0 s` scanning `/dev/input/event*` for `"DualSense"`, triggering kernel evdev RCU teardown stalls (`D` state on `synchronize_rcu_normal`) and `2.4%` idle CPU usage.
3. **EAS placing Plasma & interactive apps on Cortex-A53 (`cap = 573` vs `A73 cap = 1024`):**
   - With `cpu.uclamp.min = 0.00` on `session.slice` and `app.slice`, newly launched apps landed on A53 cores (`konsole` launched ~`+40–74%` slower than when scheduled on A73).
4. **Slow GPU `devfreq` polling (`50 ms`), `mq-deadline` on eMMC, and DrKonqi socket spin-loops:**
   - `5900000.gpu/polling_interval = 50` ms waited ~3 frames at `60 Hz` before scaling above `320 MHz`.
   - `drkonqi-coredump-launcher.socket` triggered rate-limited retry warnings on every session spawn and timed out `drkonqi-coredump-pickup.service`.
   - `DiscoverNotifier` (`68 MB` RSS + `packagekit.service` activation) and `ksplash` (`3.9 s` CPU / `151.5 MB` peak during login) added desktop startup drag.

---

## 2. Changes Implemented

- **Kernel (`0087`):** Added per-provider `min_active_rate` (kHz) in `icc-rpm.h` / `icc-rpm.c` (enforced in both `qnoc_probe()` and `qcom_icc_set()` for `QCOM_SMD_RPM_ACTIVE_STATE` while keeping `QCOM_SMD_RPM_SLEEP_STATE` unchanged for suspend power):
  - `sm6125_bimc`: `1804800 kHz`
  - `sm6125_snoc`: `200000 kHz`
  - `sm6125_cnoc`: `75000 kHz`
- **Services & crash handlers:** Disabled `duo-padhotkeys.service`; masked `/etc/systemd/user/drkonqi-coredump-launcher.socket` and `drkonqi-coredump-pickup.service`.
- **GPU & eMMC (`out/device-config/etc-udev/60-duo-perf.rules`):** Set `5900000.gpu` `polling_interval = 10` ms and `mmcblk1` `scheduler = none` with `read_ahead_kb = 256`.
- **EAS `uclamp` (`user@1000.service.d`, `session.slice.d`, `app.slice.d`, `duo-apply-uclamp`):** Applied `CPUWeight=200` and `cpu.uclamp.min = 60.00` (`614 > 573`, steering active desktop & app threads onto `2.02 GHz` Cortex-A73 cores cleanly).
- **Plasma & Firefox (`ksplashrc`, `kwinrc`, `99-duo-perf.js`):** Disabled `ksplash` and `DiscoverNotifier` autostart, enabled `LatencyPolicy=Low` in `kwinrc`, and enabled `gfx.webrender.all` + `widget.dmabuf.force-enabled` + `browser.sessionstore.interval = 60000` in `/etc/firefox-esr/99-duo-perf.js`.

---

## 3. Before vs After Quantitative Benchmarks (Live Hardware)

### DRAM Bandwidth (`64 MiB` on Cortex-A73 `taskset -c 4`, GCC `-O2`)

| Metric | Baseline (`19.2 MHz` BIMC floor) | After `0087` (`1804.8 MHz` active floor) | Post-Venus Decode Idle Check | Speedup |
|---|---:|---:|---:|---:|
| **`memcpy` `64 MiB`** (`5` runs) | `124.1–153.6 ms` (**`417–516 MB/s`**) | `14.2–14.7 ms` (**`4,359–4,493 MB/s`**) | `14.3–15.2 ms` (**`4,207–4,485 MB/s`**) | **`10.6×`** |
| **Stride-64 `read` `64 MiB`** | `60.8–66.7 ms` (**`960–1,053 MB/s`**) | `6.1–6.4 ms` (**`10,061–10,416 MB/s`**) | `5.9–6.2 ms` (**`10,266–10,760 MB/s`**) | **`10.1×`** |

### Application Startup Latency (Wayland Session, `duo` User)

| Workload | Baseline (`7.2.11-nf #4`) | After `0087` + Tuning (`#5`) | Improvement |
|---|---:|---:|---:|
| **`konsole --nofork -e /bin/true`** (`3` runs) | `2,016–2,487 ms` | `1,228–1,624 ms` (`1,228 ms` warm) | **`-35%` to `-51%`** |
| **`footclient /bin/true`** | `280 ms` | `122–163 ms` | **`1.7×–2.3×` faster** |
| **`kdialog --version`** | `537 ms` | `252–287 ms` | **`1.9×–2.1×` faster** |
| **`python3` (`gi.repository.Gtk 3.0`)** | `1,587 ms` | `745–1,047 ms` | **`1.5×–2.1×` faster** |

---

## 4. Qualitative & Regression Checks

- **Post-reboot systemd health:** `0` failed system units, `0` failed `duo` user units, `duo-padhotkeys.service` `inactive`, zero `drkonqi` timeout/retry failures.
- **Persistent sysfs / cgroup state after reboot:** `5900000.gpu/polling_interval = 10`, `mmcblk1/queue/scheduler = [none]`, `read_ahead_kb = 256`, `session.slice` & `app.slice` `cpu.uclamp.min = 60.00` (`CPUWeight = 200`), with `kwin_wayland` (`PSR=7`) and `plasmashell` (`PSR=4`) scheduled on A73 big cores.
- **Subsystem parity:** Venus `h264_v4l2m2m` `720p30` `2 s` decode completed cleanly (`0.448 s` `rtime`, `4.5×`), returning `memcpy` to `4,485 MB/s` afterward; DPU hardware cursor (`plane-2`), PipeWire speaker EQ + DMIC, and `5745 MHz` VHT 80 MHz Wi-Fi (`433.3 Mbit/s` RX) remained healthy with zero new kernel errors.
