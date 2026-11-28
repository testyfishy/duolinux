# System Responsiveness & Stall Elimination (`0087` + Desktop Tuning)

**Target:** Retroid Pocket Duo Lite (`SM6125`, `4× Cortex-A53` + `4× Cortex-A73`, `5.3 GiB` LPDDR4X, Debian 13 trixie, KDE Plasma 6.3 Wayland)  
**Kernel:** `7.2.11-nf #7` with [`0087-...patch`](../../kernel/patches/7.2.11/0087-interconnect-qcom-sm6125-add-active-bus-clock-floor.patch) and [`0090-...patch`](../../kernel/patches/7.2.11/0090-arm64-dts-qcom-sm6125-wire-MDSS-and-GPU-interconnects.patch)

---

## 1. Root Causes Diagnosed on Live Hardware

1. **LPDDR4X (`BIMC`) & NoC clock collapse to `19.2 MHz` when Venus is idle:**
   - [`0084`](../../kernel/patches/7.2.11/0084-interconnect-qcom-add-SM6125-provider-and-videocc-DT-nodes.patch) wired `5a00000.video-codec` (Venus) onto `qnoc-sm6125` with `.keep_alive = true`, while `cpu_bwmon`, GPU, and DPU do not yet register interconnect votes.
   - Whenever Venus closed or idled (`bw = 0`), `qcom_icc_set()` in `drivers/interconnect/qcom/icc-rpm.c` clamped `active_rate` down to `ICC_BUS_CLK_MIN_RATE` (`19200 kHz`), pinning LPDDR4X (`bimc_clk`), `snoc`, and `cnoc` to their minimum `19.2 MHz` OPP (`420 MB/s` C `memcpy` and `2479 ms` Firefox WebRender `WaitFlushedEvent` stalls).
2. **Kernel `synchronize_rcu_normal` stalls from obsolete `duo-padhotkeys.service`:**
   - `/usr/local/bin/padhotkeys` (a Sway-era script superseded by `duo-backkey.service`) spun every `1.0 s` scanning `/dev/input/event*` for `"DualSense"`, triggering kernel evdev RCU teardown stalls (`D` state on `synchronize_rcu_normal`) and `2.4%` idle CPU usage.
3. **EAS + cgroupv2 parent `uclamp` clamping forcing Plasma & Firefox onto Cortex-A53 (`cap = 573` vs `A73 cap = 1024`):**
   - Linux `cpu_util_update_eff()` (`kernel/sched/core.c:9686`) caps child `cpu.uclamp.min` by the parent cgroup. Because `user.slice`, `user-1000.slice`, and `user@1000.service` still had `cpu.uclamp.min = 0.00`, setting `60.00` only on `session.slice`/`app.slice` was silently clamped to `0.00`.
   - With `kernel.sched_energy_aware = 1`, EAS packed `plasmashell`, `Xwayland`, and Firefox threads onto slow A53 cores: unpinned clean Firefox ESR took **`4,925 ms`** vs **`3,048 ms`** when pinned to `A73` (`-1.88 s` / **`-38%`**).
4. **Desktop startup bloat, AT-SPI bridges, `ksplash` timeout, & Firefox eMMC disk cache:**
   - `5900000.gpu/polling_interval = 50` ms waited ~3 frames at `60 Hz` before scaling above `320 MHz`.
   - `drkonqi-coredump-launcher.socket` triggered rate-limited retry warnings on every session spawn, and `org.kde.KSplash` (`plasma-ksplash.service`) hit a `WaitForName` timeout at login.
   - `DiscoverNotifier` (`68 MB` RSS + `packagekit.service`), `kde-baloo.service` (`325 ms`), AT-SPI bridges (`NO_AT_BRIDGE`), cold `libxul.so` (`164 MiB`) + `omni.ja` (`42 MiB`) eMMC page faults, and Firefox HTTP disk cache added multi-second startup drag.

---

## 2. Changes Implemented

- **Kernel (`0087`):** Added per-provider `min_active_rate` (kHz) in `icc-rpm.h` / `icc-rpm.c` (enforced in both `qnoc_probe()` and `qcom_icc_set()` for `QCOM_SMD_RPM_ACTIVE_STATE` while keeping `QCOM_SMD_RPM_SLEEP_STATE` unchanged for suspend power):
  - `sm6125_bimc`: `1804800 kHz`
  - `sm6125_snoc`: `200000 kHz`
  - `sm6125_cnoc`: `75000 kHz`
- **Scheduler, EEVDF slice & full cgroupv2 `uclamp` propagation ([`99-duo-sched.conf`](../../out/device-config/etc-sysctl.d/99-duo-sched.conf), [`duo-apply-uclamp`](../../out/device-config/usr-local-sbin/duo-apply-uclamp), [`10-duo-a53.conf`](../../out/device-config/etc-systemd/10-duo-a53.conf)):**
  - Set `kernel.sched_energy_aware = 0` and `vm.vfs_cache_pressure = 50` in `/etc/sysctl.d/99-duo-sched.conf`.
  - Updated `/usr/local/sbin/duo-apply-uclamp` to apply `cpu.uclamp.min = 60.00` across the entire hierarchy (`user.slice` → `user-1000.slice` → `user@1000.service` → `session.slice` / `app.slice` + active services) with `CPUWeight=200`, and tighten EEVDF `base_slice_ns = 1500000` (`1.5 ms`, down from `2.8 ms`).
  - Android-style background `cpuset` isolation (`AllowedCPUs=0-3`): pinned 11 background daemons (`syncthing`, `tailscaled`, `NetworkManager`, `udisks2`, `upower`, `chrony`, `systemd-journald`, `systemd-udevd`, `bluetooth`, `accounts-daemon`, `inputplumber`) plus `duo-preload.service` strictly to Cortex-A53 cores `0-3` so A73 cores `4-7` remain clear for Plasma, KWin, and foreground apps.
- **Android-style PowerHAL input boost ([`duo-input-boost.c`](../../out/remote/duo-input-boost.c), [`duo-input-boost.service`](../../out/device-config/etc-systemd/duo-input-boost.service)):**
  - `epoll` + `inotify` C daemon (`SCHED_FIFO` prio 10 on `0-3`, `0.0%` idle CPU) watching touchscreens (`Himax Touchscreen`, `ft5x06`) plus InputPlumber/gamepad/OSK virtual nodes; immediately raises `policy4/scaling_min_freq` to `2016000` (`2.02 GHz`), `policy0` to `1305600` (`1.31 GHz`), and `5900000.gpu` to `600000000` (`600 MHz`) for `1200 ms` on tap/click release or `350 ms` on motion, then cleanly restores idle floors (`300000` / `300000` / `320000000`).
- **Services, crash handlers & page-cache pre-warm ([`duo-preload.service`](../../out/device-config/etc-systemd/duo-preload.service), [`duo-preload`](../../out/device-config/usr-local-sbin/duo-preload)):**
  - Disabled `duo-padhotkeys.service`; masked `drkonqi-coredump-launcher.socket`, `drkonqi-coredump-pickup.service`, `plasma-ksplash.service`, and `kde-baloo.service`.
  - Added low-priority post-boot sequential pre-warm (`Nice=19`, `IOSchedulingClass=idle`) for `libxul.so`, `omni.ja`, and `libQt6*.so`.
- **GPU & eMMC (`out/device-config/etc-udev/60-duo-perf.rules`):** Set `5900000.gpu` `polling_interval = 10` ms and `mmcblk1` `scheduler = none` with `read_ahead_kb = 256`.
- **Plasma & KWin popup latency ([`environment.d-10-duo.conf`](../../out/device-config/etc-xdg/environment.d-10-duo.conf), [`kwinrc`](../../out/device-config/etc-xdg/kwinrc), [`plasma-kwin_wayland`](../../out/device-config/etc-systemd-user/plasma-kwin_wayland.service.d/10-duo-a73.conf), [`plasma-plasmashell`](../../out/device-config/etc-systemd-user/plasma-plasmashell.service.d/10-duo-a73.conf)):**
  - Enabled `Delegate=cpu cpuset io memory pids` on `user@1000.service` and pinned `plasma-kwin_wayland.service` & `plasma-plasmashell.service` to `AllowedCPUs=4-7` (`A73` big cores).
  - Removed bogus `InputMethod=/usr/bin/maliit-keyboard` from `kwinrc` (which caused `KConfigIni` to parse the ELF binary, logging 1,466+ errors at session start).
  - Set `QSG_RENDER_LOOP=basic` (eliminating `eglSwapBuffers failed with 0x300d` Wayland surface stalls on popups) and `PLASMA_PRELOAD_POLICY=aggressive` (`Applet preload policy set to 2`, preloading Kickoff/panel popups at login).
  - Disabled `ksplash`, `DiscoverNotifier`, and AT-SPI bridges (`NO_AT_BRIDGE=1`, `QT_ACCESSIBILITY=0`); set `LatencyPolicy=Low` in `kwinrc`.
- **Firefox ESR ([`99-duo-perf.js`](../../out/device-config/usr-lib-firefox-esr/99-duo-perf.js), [`user.js`](../../out/device-config/home-duo-firefox/user.js)):** Moved system defaults to `/usr/lib/firefox-esr/browser/defaults/preferences/99-duo-perf.js` (where Debian Firefox ESR loads them, replacing ignored `/etc/firefox-esr/99-duo-perf.js`) and mirrored into `efylxz33.default-esr/user.js` (WebRender, DMA-BUF, `accessibility.force_disabled = 1`, zero initial paint delay, `256 MiB` memory cache with `browser.cache.disk.enable = false`, quicksuggest disabled).

---

## 3. Before vs After Quantitative Benchmarks (Live Hardware)

### DRAM Bandwidth (`64 MiB` on Cortex-A73 `taskset -c 4`, GCC `-O2`)

| Metric | Baseline (`19.2 MHz` BIMC floor) | After `0087` (`1804.8 MHz` active floor) | Post-Venus Decode Idle Check | Speedup |
|---|---:|---:|---:|---:|
| **`memcpy` `64 MiB`** (`5` runs) | `124.1–153.6 ms` (**`417–516 MB/s`**) | `13.9–14.7 ms` (**`4,359–4,612 MB/s`**) | `14.3–15.2 ms` (**`4,207–4,485 MB/s`**) | **`10.6×`** |
| **Stride-64 `read` `64 MiB`** | `60.8–66.7 ms` (**`960–1,053 MB/s`**) | `6.1–6.4 ms` (**`10,061–10,416 MB/s`**) | `5.9–6.2 ms` (**`10,266–10,760 MB/s`**) | **`10.1×`** |

### Application Startup Latency (Wayland Session, `duo` User, Unpinned)

| Workload | Baseline | Current Measured Result | Notes / Gain |
|---|---:|---:|---|
| **Firefox ESR — real Wayland GUI (`efylxz33.default-esr`, 4 extensions)** | — | **`4,849 ms`** to first `wl_surface.commit` | Cold GUI (`122 MiB` storage + 4 extensions) |
| **Firefox ESR — real Wayland GUI (`--safe-mode`, no extensions)** | — | **`2,974 ms`** to first `wl_surface.commit` | **`-1.88 s`** vs 4-extension cold start |
| **Firefox ESR — resident `--new-window` (Wayland GUI)** | — | **`681 ms`** | Opening a new window while resident in RAM |
| **Firefox ESR** (`--headless --screenshot about:blank`, warm profile) | `4,925 ms` | **`2,863–3,222 ms`** (`2,610 ms` real profile w/ `user.js`) | **`-35%` to `-42%`** (headless init) |
| **`konsole --nofork -e /bin/true`** (`3` runs) | `2,016–2,487 ms` | **`1,168–1,476 ms`** (`1,182 ms` w/ boost) | **`-42%` to `-53%`** |
| **`footclient /bin/true`** | `280 ms` | **`130–177 ms`** | **`1.6×–2.2×` faster** |
| **`kdialog --version`** | `537 ms` | **`260–287 ms`** | **`1.9×–2.1×` faster** |
| **`python3` (`gi.repository.Gtk 3.0`)** | `1,587 ms` | **`742–1,043 ms`** | **`1.5×–2.1×` faster** |

---

## 4. Qualitative & Regression Checks

- **Post-reboot systemd health:** `0` failed system units, `0` failed `duo` user units, `duo-padhotkeys.service` `inactive`, `0` `maliit-keyboard` `KConfigIni` parse errors, `0` `drkonqi` timeout/retry failures.
- **Persistent sysfs / cgroup state after reboot:** `5900000.gpu/polling_interval = 10`, `mmcblk1/queue/scheduler = [none]`, `read_ahead_kb = 256`, `/sys/kernel/debug/sched/base_slice_ns = 1500000`, `session.slice` & `app.slice` `cpu.uclamp.min = 60.00` (`CPUWeight = 200`), background daemons (`syncthing`, `tailscaled`, `inputplumber`, `systemd-udevd`, `NetworkManager`) isolated to `Cpus_allowed_list=0-3` (`PSR=2..3`), while `kwin_wayland` (`PSR=4`) and `plasmashell` (`PSR=5`) run exclusively on `Cpus_allowed_list=4-7` with `PLASMA_PRELOAD_POLICY=aggressive` (`Applet preload policy set to 2`) and `QSG_RENDER_LOOP=basic`.
- **Kickoff popup test:** Toggling Kickoff via `qdbus6 org.kde.plasmashell /PlasmaShell org.kde.PlasmaShell.activateLauncherMenu` logged **zero** `eglSwapBuffers failed with 0x300d` errors.
- **Live PowerHAL input boost (`duo-input-boost`):** Verified all 7 input devices (`Himax`, `ft5x06`, `InputPlumber Mouse/Keyboard`, `X-Box 360 pad`, `Retroid Gamepad`, `duo-on-screen keyboard`) attached via `epoll`+`inotify`; non-zero input event raised floors from `('300000', '300000', '320000000')` to `('2016000', '1305600', '600000000')` and cleanly restored them after expiry (`0.0%` idle CPU, settled idle thermals `51–53 °C`).
- **Subsystem parity & `0090` ICC consumers:** `5e00000.display-subsystem` (`mdp0-mem`/`cpu-cfg`: `1,270,761 avg` / `800,000 peak kBps`) and `5900000.gpu` (`gfx-mem`: `4,800,000 peak kBps` active at `600 MHz` during `vkcube --wsi wayland`) now vote onto built-in `qnoc-sm6125`; DCE-proof `64 MiB memcpy` measured **`4,650.0 MB/s`** idle and **`4,580.7 MB/s`** after Venus `h264_v4l2m2m` `720p30` decode; [`0089`](../../kernel/patches/7.2.11/0089-ASoC-codecs-aw88166-check-fault-bits-on-stop.patch) eliminated `pa stop check fail:0x0330` (`0` hits post-`pw-play`), DMIC2 capture, DPU hardware cursor (`plane-2`), and `5745 MHz` VHT 80 MHz Wi-Fi (`433.3 Mbit/s` RX) remained healthy with zero new kernel errors.
