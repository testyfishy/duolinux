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
