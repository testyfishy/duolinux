# Performance and resource use

Measurements taken on the device (SM6125, Debian 13, Plasma 6.3.6, 5.3 GiB RAM).

## Current Measured Baseline (Goals 11–13, 2026-11-29)

Subsequent C++20 rewrites, idle polling elimination, fan-curve tuning, and A53 core isolation superseded the early Python baseline below (full paired A/B reports in [CPP-DAEMONS-AND-EFFICIENCY.md](benchmarks/CPP-DAEMONS-AND-EFFICIENCY.md), [FINAL-QUALITY-AUDIT.md](benchmarks/FINAL-QUALITY-AUDIT.md), and [IDLE-EFFICIENCY-AND-THERMALS.md](benchmarks/IDLE-EFFICIENCY-AND-THERMALS.md)):

| Metric | Early Python Baseline | Current Measured (`7.2.11-nf #12`) | Delta |
|---|---:|---:|---|
| **Always-on Duo daemons RSS** | `59.6 MiB` (Python 3) | **`14.2 MiB`** (C++20, `0` idle Python procs) | **`-76.2%`** (`-45.4 MiB`) |
| **`InputPlumber 0.85.0` settled idle** | `~4.4%` 1-core / `451.2 ctx/s` | **`0.00%` CPU / `0.00 ctx/s`** (all 8 threads) | **`-100%`** (`0004-zero-idle-poll.patch`) |
| **`pwmfan` (`duo-fan` `quiet`) at idle** | `4,516 RPM` / `162.8` GPIO IRQs/s | **`0 RPM` (`pwm1=0`) / `0.0` IRQs/s** (`60 °C / 54 °C`) | **Silent idle**; ramps to `7,852 RPM` at `70–74 °C` load |
| **`IRQ 11` (`arch_timer`) quiet idle** | `452.9 /s` | **`151.7 /s`** *(before final `dbus0` `-125/s` cut)* | **`-66.5%+`** |
| **Background daemon CPU placement** | Mixed `0-7` | **All pinned to A53 `0-3`** (`cpu4`–`cpu7` `99.3–100%` `cpu-sleep-1-0`) | Zero big-core housekeeping wakeups |
| **Kernel + initrd boot / Health Gate** | `17.957 s` | **`2.975 s`** (`6.04×`) · **`PASS=23 WARN=0 FAIL=0`** | `0` DPU errors, `0` failed units |

---

## Thermal, Acoustic & USB-C Power Calibration (2026-12-02)

Live DMIC2 Welch PSD acoustic sweeps (`PipeWire` node `56`, `48 kHz`, IEC 61672 A-weighted `dBA-FS`) and calibrated `PMI632` VADC USB-C power profiling (`iio:device1/in_voltage_usb_in_i_uv_input × 2.5 A/V × VBUS`) established the exact physical limits of the Retroid Pocket Duo Lite (`SM6125`):

- **37-Blade Blower Physics & Acoustic Cliff (`50 kHz` `pwm-clk`):**
  - Strictly monotonic **`~65.5 RPM / +1 PWM`** with zero hardware bucketing; cold spin-up threshold `PWM 18` (`3,049 RPM`), stall `PWM 16`, saturation `PWM 230` (`15,644 RPM` vs `15,703 RPM` at `255`).
  - Ambient `0 RPM` floor: `-49.68 dBA-FS`. Quiet ceiling `PWM 60` (`7,470 RPM`, `-36.95 dBA-FS`, `~80 mW`); Balanced smooth-airflow ceiling `PWM 75–80` (`8,498–8,832 RPM`, `-31.63` to `-30.25 dBA-FS`, `~150–220 mW`), strictly below the **`PWM 90–140` acoustic cliff** (`7.4–8.0 kHz` exhaust cavity resonance peaking at `-16.85 dBA-FS` / `+32.8 dBA` at `PWM 160` while drawing `~0.8–1.6 W` blower power).
- **Power Supply Envelope (`18 W` QC / `15 W` USB-C vs `7.5 W` Host USB):**
  - `pmi632-charger` (`qcom_smbx.c`) supports autonomous HVDCP QC2/QC3 **`9 V / 2 A` (`18 W`)** (`qcom,hvdcp-input-current-microamp = <2000000>`) and Type-C Rp **`5 V / 3 A` (`15 W`)** wall adapters, while host/SDP `1.5 A` ports cap at `6.75–6.96 W` (`1.49 A` @ `4.675 V` droop). `duo-power-profile status` reads `pmi632-charger/current_max`, `usb_type`, and VBUS in zero-fork bash to report `usb_limit_w` and supply labels (`18W QC`, `15W USB-C`, `7.5W USB`).
- **Quiet-First `Balanced` Envelope (`A73 1804.8 MHz + A53 1612.8 MHz + GPU 950 MHz`):**
  - On `15–18 W` wall/battery play, unlocking Adreno 610 to `950 MHz` (`simple_ondemand`, `600..950 MHz`, `poll=8 ms`) and A73 to `1804.8 MHz` (`schedutil`, `902.4..1804.8 MHz`) buys back near-Max FPS while keeping the blower strictly below the `PWM ≤ 80` acoustic cliff (zero `7.4–8.0 kHz` whine). If sustained load pushes EMA temperature to `74 °C`, a **CPU-first Soft-DVFS thermal shield** gently steps A73 down to `1536 MHz` (`cpufreq-cpu4` state 2) first while leaving the GPU unlocked at `950 MHz`.

### Unified Thermal, Fan & Gaming Profiles (`duo-fan` + `duo-gamemode-ctl`)

`duo-fan` (`tools/duo-daemons/duo-fan.cpp`) runs a **`0.5 s` active loop** (`3.0 s` deep idle at `0 RPM`), continuous EMA temperature filter (`τ = 8.0 s`), soft spin-up kick (`PWM 32/34/40` for `0.6 s`), `15 s` stop dwell down to `minstop = 20 → 0`, piecewise-linear feedforward + bounded PI trim (`Kp = 0.6`, `Ki = 0.08`, `I ∈ [-6, +10]`), asymmetric floating-point slew-rate limiting (rounded only at sysfs write → **`max |ΔPWM| = 1`** / `~65 RPM` increments), glitch-free `SIGHUP` reload (`duo-sys-set` + `duo-gamemode-ctl refresh`), and a 3-step **Soft-DVFS shedding ladder** (`cooling_device2` `cpufreq-cpu4` + `cooling_device3` `devfreq-5900000.gpu`, `4 °C` hysteresis, `6 s` dwell) active in `Quiet` and `Balanced`:

| Profile (`/etc/duo/fan-profile`) | Fan Start / Stop | Acoustic Cap / Slew (`PWM/s`) | `duo-gamemode` Clocks (`A73` / `A53` / `GPU` / `uclamp_min`) | Soft-DVFS Ladder (`L1 / L2 / L3`) | Live Verified Gaming Behavior |
|---|---|---|---|---|---|
| **`quiet`** (*Quiet*) | `63 °C / 56 °C` | `PWM 60` · `+1.5 / -1.0` | `652.8–1401.6` / `≤1305.6` / `320–600 MHz` (`poll=12`, no `uclamp`) | `75°C (1056)` / `79°C (GPU 465)` / `82°C` | `<64 °C`, `0 mA` USB drain, whisper quiet |
| **`balanced`** (*Balanced*, Default) | `61 °C / 54 °C` | `PWM 80` · `+2.0 / -1.0` | `902.4–1804.8` / `≤1612.8` / `600–950 MHz` (`poll=8`, `uclamp=384`) | `74°C (CPU 1536, GPU 950)` / `78°C (1401/820)` / `82°C (1056/600)` | Quiet-First `15–18 W` default: `PWM ≤ 80` zero-whine cap (`-28.4` to `-29.8 dBA` quieter vs `PWM 140–160`), CPU-first `74 °C` shield |
| **`performance`** (*Max Override*, alias `max`) | `57 °C / 50 °C` | `PWM 140` (overdrive `230` at `92–94 °C`) · `+5.0 / -2.0` | `2016` (`perf`) / `≤1804.8` / `950 MHz` (`perf`, `poll=8`, `uclamp=512`) | Disabled (`>=95/98/101 °C` emergency failsafe only) | Uncapped max FPS; opt-in via UI or `duo-gamemode --max` |

### Global OS GPU, Vulkan, Allocator, `devfreq` & FEX Defaults

DuoLinux promotes its A/B-proven SM6125 defaults OS-wide so desktop Plasma/KWin, interactive SSH/login shells, retro emulators, and native/translated games inherit the same safe baseline automatically while preserving per-command overrides (`${VAR:-default}`):

| File (`overlay/` & `out/device-config/`) | Target Path | Purpose & Key Defaults |
|---|---|---|
| `etc/environment.d/60-duo-gpu.conf` | `/etc/environment.d/60-duo-gpu.conf` | Systemd user session defaults: `TU_DEBUG=noconform`, `MESA_SHADER_CACHE_MAX_SIZE=2G`, `MESA_DISK_CACHE_SINGLE_FILE=1`, `MESA_VK_ENABLE_SUBMIT_THREAD=false`, `MALLOC_ARENA_MAX=2`, `FEX_VECTORTSOENABLED=0`, `FEX_MEMCPYSETTSOENABLED=0`, `FEX_MULTIBLOCK=1`, `FEX_SILENTLOG=1`, `FEX_DISABLETELEMETRY=1` |
| `etc/profile.d/duo-gpu.sh` | `/etc/profile.d/duo-gpu.sh` | POSIX `export VAR="${VAR:-default}"` mirror for login shells, SSH, and non-systemd launches |
| `etc/drirc` | `/etc/drirc` | Mesa 25.0-verified `<driconf>`: disables `mesa_glthread_app_profile` (`0`) on `msm` for `kwin_wayland`, `godot*`, `nw`, `love`, `mono`/`mono-sgen`, and enables `tu_disable_d24s8_border_color_workaround=true` (`DXVK\|vkd3d`) + non-blocking `vk_xwayland_wait_ready=false` on `turnip` |
| `etc/fex-emu/Config.json` | `/etc/fex-emu/Config.json` | Global FEX-Emu defaults (`VectorTSOEnabled=0`, `MemcpySetTSOEnabled=0`, `Multiblock=1`, `SilentLog=1`, `DisableTelemetry=1`); scalar `TSOEnabled` remains `1` globally for multithreaded safety |
| `etc/udev/rules.d/99-duo-gpu-devfreq.rules` | `/etc/udev/rules.d/99-duo-gpu-devfreq.rules` | Sets Adreno 610 (`5900000.gpu`) global `polling_interval=10` ms at boot (`5×` faster clock ramp vs kernel `50 ms` default for unwrapped Wayland/desktop/browser/emulator apps) |
| `toolkit/gaming/duo-gamemode` | `/usr/local/bin/duo-gamemode` | Exports the same `${VAR:-default}` fallbacks, applies Android-style `uclamp_min` (`384` Balanced / `512` Max, skipped for Quiet, safe fallback if `uclampset` unavailable) for `<2 ms` `schedutil` big-core ramp, and prints global state in `--status` |
| `toolkit/gaming/duo-gamemode-ctl` | `/usr/local/sbin/duo-gamemode-ctl` | Profile-aware clocks (`1804.8/1612.8/950` Balanced) + PM QoS `/dev/cpu_dma_latency=50 µs` deep-idle lockout |
| `overlay/usr/local/bin/duo-power-profile` | `/usr/local/bin/duo-power-profile` | Zero-fork JSON telemetry (`usb_w`, `usb_limit_w`, `usb_supply`, `usb_type`, `bat_net_w`, fan RPM/PWM, temps) & atomic profile switching |

### SM6125 BIMC / LPDDR4X-1866 Interconnect Bandwidth Math Audit

Auditing `arch/arm64/boot/dts/qcom/sm6125.dtsi` (`cpu_bwmon_opp_table`), `sm6125-retroid-pocket-duo-lite.dts` (`gpu_opp_table`), and `drivers/interconnect/qcom/sm6125.c` (`ebi` node `SM6125_G_SLAVE_EBI_CH0`, `channels = 2`, `buswidth = 4` bytes/channel):

- Top CPU BWMON OPP (`opp-peak-kBps = <7216000>`) and top GPU OPPs (`820 / 900 / 950 MHz`, each `opp-peak-kBps = <7216000>`) divide by `ebi.buswidth = 4`:
  `7,216,000 kBps ÷ 4 bytes = 1,804,000 kHz = 1804 MHz` — exact full-speed dual-channel (`2 × 16-bit`) **LPDDR4X-1866** (`1804.8 MHz` RPM BIMC ceiling).
- No artificial DRAM cap exists on `820–950 MHz` GPU or `1804.8 MHz` CPU operation; both vote full `1804 MHz` LPDDR4X throughput automatically via `qnoc-sm6125` + `qcom-bwmon`.

Deploy or verify everything idempotently with `toolkit/apply-global-defaults.sh` (SSH default `duo@10.55.0.1`, `--local` on-device, or `--validate-only` offline).

---

## Historical Early Baseline (Pre-C++20 Rewrite)

### Where the memory actually is

Unique memory (PSS), so shared pages are not double counted:

| Process | PSS |
|---|---|
| plasmashell | 296 MiB |
| kwin_wayland | 84 MiB |
| kded6 | 38 MiB |
| Xwayland | 35 MiB |
| tailscaled | 34 MiB |
| Discover notifier | 31 MiB |
| polkit agent | 27 MiB |
| kaccess | 27 MiB |
| **all five Python daemons** | **55 MiB** |

System total 5.3 GiB, 1.4 GiB used, 4.0 GiB available, swap untouched.
The device is **98.2 % idle**; the busiest process is `inputplumber` at ~4.4 % of
one core.

## duo-fan: the one real waste

The daemon polled every 2 s forever, logged on every poll (~43k journal lines a
day), wrote `pwm1`/`pwm1_enable` on every tick even when unchanged, and re-globbed
every thermal zone each time.

The control law was not touched. What changed:

- the averaging window is **time-based** (16 s), so a slower poll cannot silently
  stretch it and change the control behaviour;
- polling adapts: **2 s** while the fan runs or the hottest zone is within 10 C of
  the start point, **5 s** otherwise - never slower, because a burst can heat this
  SoC by several degrees per second;
- sysfs is written only on change, and re-read every 45 s and re-asserted if
  something reset it (resume from suspend clears `pwm1_enable`);
- the journal gets a line only when state or pwm meaningfully changes, plus a
  15 minute heartbeat;
- thermal zones are opened once and re-read with `pread`.

| | before | after |
|---|---|---|
| CPU | 0.50-0.63 % of one core | **0.124 %** |
| journal lines | ~30/min | ~3/min while ramping, ~1 per 15 min steady |
| PSS | 6.2 MiB | 6.2 MiB |

Behaviour was verified by replaying a synthetic warm-up/plateau/cool-down trace
through both implementations (`toolkit/kernel/test-fan-replay.py`): same start
time (210 s), same peak pwm (90), worst difference while running 3 pwm across 345
compared ticks.

## Decisions taken

- **No consolidation of the daemons.** Merging backkey, fan, lid and
  brightness-guard saves roughly 12-15 MiB (0.3 % of RAM, because the interpreter
  and library pages are already shared) and costs coupling: a bug in a shared loop
  would stall input, and one crash would take down lid suspend. If it is ever
  merged, it should be one `selectors` event loop, not threads, and the fan should
  stay in its own process.
- **No C rewrite.** Nothing measured justifies it: the daemons are 55 MiB and
  ~1 % of one core in total. The interpreter baseline is ~5-6 MiB each; the tray's
  cost was GTK, not Python.
- **Tailscale tray is upstream's now.** Tailscale ships `tailscale systray`
  (Go, ~25 MiB); our GTK client was 32 MiB. The installer prefers the upstream
  binary and keeps ours only as a fallback for releases without the subcommand.
- **Kernel is separate.** The custom 7.2.11-nf kernel and its module tree are
  unaffected by any of this.

## Still on the table (not done)

- **Discover notifier** - 31 MiB PSS for an update badge. Disable with a
  `~/.config/autostart` override (`Hidden=true`) if updates are checked manually.
- **kaccess** - 27 MiB for accessibility shortcuts. Only worth removing if those
  features are unused; the on-screen keyboard does not need it.

These are the two biggest cheap wins left, and neither is ours to break.

## Measured hardware baseline & larger optimization targets (2026-11-26)

Live checks confirmed the core SoC drivers are real hardware drivers, not generic software fallbacks:

- **CPU (`qcom-cpufreq-hw`, `schedutil`):** 4× little up to `1.80 GHz`, 4× big up to `2.02 GHz`, `56–58 °C` (no thermal throttling).
- **GPU (`freedreno FD610`, `simple_ondemand`):** up to `950 MHz`, `OpenGL 4.6` / `EGL 1.5` (`Mesa 25.0.7`); active in both KWin and Firefox (`/dev/dri/renderD128`).
- **eMMC (`sdhci_msm`):** `HS400 Enhanced Strobe` @ `192 MHz`, 8-bit, CQE (`294 MB/s` direct read).

Remaining system bottlenecks identified for follow-up work:

- **SM6125 interconnect scaling (`Goal 6 provider-first verified 2026-11-27`):** `0084-...patch` brings up `qnoc-sm6125.ko` (`bimc`, `cnoc`, `snoc`, `mmrt-virt`, `mmnrt-virt` voting verified SMD RPM bus clocks with zero unverified QoS writes) and `videocc@5b00000` (`videocc-qcs615`). `/sys/kernel/debug/interconnect/interconnect_summary` now populates all 18 fabric nodes across reboot, unblocking Venus and future GPU/display consumer `interconnects` votes.
- **Older Mesa (`25.0.7`):** Misses ROCKNIX `Mesa 26.2.0` Freedreno improvements and `0001-freedreno-a610-registers-from-the-stock-blob.patch` (Android 14 context init regs, `prim_alloc_threshold = 0x3`, `highest_bank_bit = 14`, 8bpp UBWC fix).
- **Dual-screen compositor & cursor (Goal 4 & Goal 8a verified 2026-11-27):** `0082-drm-panel-duolite-bottom-sync-refresh-clock.patch` aligns `DP-1` to `84848 kHz` (`59.812273 Hz` via `DRM_IOCTL_WAIT_VBLANK`), matching `DSI-1`'s physical hardware cadence (`59.812142 Hz` at `134547000 Hz`, **`131.2 µHz` delta / `2.12 h` beat period**, `0` underruns). `0083-drm-msm-dpu-sm6125-enable-SmartDMA-and-cursor-plane.patch` enables DPU SmartDMA (`_SDMA`) on all 3 SSPPs and `BIT(DPU_SSPP_CURSOR)` on `sspp_9` (`2 Primary + 1 Cursor`), with `/sys/kernel/debug/dri/0/state` confirming `kwin_wayland` scans a `512x512 AR30` cursor framebuffer on `plane-2` with zero underruns across reboot. See [benchmarks/DISPLAY-SYNC-AND-DPU.md](benchmarks/DISPLAY-SYNC-AND-DPU.md). Remaining compositor tuning: Plasma panels at `y = 675` and `1.6×` fractional scaling.
- **Software-only video decode (`CONFIG_VIDEO_QCOM_VENUS` off):** Browser/media streams decode on CPU until `AR50` + `videocc-sm6125` Venus bring-up works safely; `media.av1.enabled = false` in Firefox `user.js` avoids worst-case AV1 CPU load.
- **2.4 GHz Wi-Fi cap & browser extension stack:** `wlan0` is pinned to `band=bg` (~23 Mbps) without `regulatory.db` or WCN3990 5 GHz fixes; Firefox simultaneously ran four extensions (`uBlock Origin`, `Privacy Badger`, `PopUpOFF`, `Bitwarden`).

## How to reproduce the numbers

| Script | What it reports |
|---|---|
| `toolkit/kernel/cpu-profile.py` | system busy/idle and per-process CPU over a window |
| `toolkit/kernel/pss-probe.sh` | unique memory per process |
| `toolkit/kernel/python-cost-probe.sh` | the Python daemons specifically |
| `toolkit/kernel/measure-fan-opt.sh` | fan CPU, journal rate, PSS over 3 minutes |
| `toolkit/kernel/test-fan-replay.py` | old vs new control law on a temperature trace |
| `toolkit/kernel/audit-daemons.sh` | journal rate and lifetime CPU per daemon |
