# Benchmark Report — Goal 11: C++20 Stack Rewrite, DuoLite Control, & System Efficiency

**Status:** Verified Live on Hardware (`7.2.11-nf`)  
**Commits:** [`7d4aa7d`](https://github.com/testyfishy/duolinux/commit/7d4aa7d) (C++20/Qt6 DuoLite Control), [`9be89a5`](https://github.com/testyfishy/duolinux/commit/9be89a5) (Tier 1 & 2 C++20 daemons/helpers), [`2e2b6a1`](https://github.com/testyfishy/duolinux/commit/2e2b6a1) (`duo-bottom-bar` & `duo-controller-apply`), [`0b976c1`](https://github.com/testyfishy/duolinux/commit/0b976c1) (CPU/GPU/audio/RAM tuning)  
**Primary Sources:** [`tools/duolite-control/`](../../tools/duolite-control/main.cpp) · [`tools/duo-daemons/`](../../tools/duo-daemons/CMakeLists.txt) · [`duo-input-boost.c`](../../out/remote/duo-input-boost.c) · [`60-duo-perf.rules`](../../out/device-config/etc-udev-rules-d/60-duo-perf.rules) · [`10-duo-quantum.conf`](../../out/device-config/home-duo-pipewire/10-duo-quantum.conf) · [`10-duo-pulse-quantum.conf`](../../out/device-config/home-duo-pipewire/10-duo-pulse-quantum.conf)

---

## 1. Design Justification (Why Rewrite the Python Stack in C++20?)

Three specific inefficiencies showed up once the core kernel bring-up ([Goal 9](SYSTEM-RESPONSIVENESS.md), [Goal 10](HARDWARE-AND-PLASMA-POLISH.md)) was complete:

1. **Permanent CPython / PyGObject memory overhead (`~60 MiB` 24/7):** Four always-on user/root hardware daemons (`duo-backkey`, `duo-fan`, `duo-lid`, `duo-brightness-guard`) were tiny sysfs/evdev loops (`1.8–23 KB` of source code each), yet each resident Python interpreter carried **`10.7–27.3 MiB`** of `VmRSS` (~`27.3 MiB` for `duo-backkey` because of PyGObject/Gio D-Bus bindings), compared to **`1.2–1.3 MiB`** for the already-native C `duo-input-boost` daemon.
2. **Synchronous CLI process forking on interactive paths:** The original Python + GTK 3 control panel shelled out synchronously ~12 times during startup (`powerprofilesctl get` alone forked a second Python interpreter taking **`524 ms`**, `kscreen-doctor -o` **`189 ms`**, `wpctl` **`75 ms`**, `qdbus6` ~`51 ms × 3`, `systemctl` ~`29 ms × 5` — **`868 ms+`** of pure CLI blocking before the window rendered). Brightness sliders and on-demand root helpers (`duo-sys-set`, `duo-bottom-backlight`, `duo-bottom-bar`) similarly forked Python or `qdbus6` on every tap or drag.
3. **Avoidable background wakeups and over-boosting:** PipeWire running at `512` frames with an active LSP speaker filter-chain generated **`264.5 wakeups/s`** on `pipewire-pulse` (`265.0/s` `qcom_apr_rx`), GPU devfreq polled every **`10 ms`** (`100 Hz`), `duo-input-boost` pinned A73/A53/GPU at high floors for **`1200 ms`** per tap, and four invisible KDE/tray services occupied **`~143.5 MiB`** of RAM with zero user-facing benefit on the handheld layout.

### Scope Boundary (What Was Converted vs. Kept)
- **Converted to C++20:** All 4 always-on daemons (`duo-backkey`, `duo-fan`, `duo-lid`, `duo-brightness-guard`), the 4 active on-demand helpers (`duo-sys-set`, `duo-bottom-backlight`, `duo-bottom-bar`, `duo-controller-apply`), and the **DuoLite Control** GUI (`Qt6::Widgets` + `Qt6::DBus`).
- **Removed:** **`14 MB`** of obsolete Sway-era scripts, disabled units (`duo-inputd.service`, `duo-padhotkeys.service`), superseded `fuzzel` settings wrappers, old `.bak` binaries (`inputplumber.bak`, `wvkbd-mobintl.bak-cross`), and `/usr/local/bin/__pycache__`.
- **Left as Python (0 MB idle):** Rare / emergency-only tools (`duo-dictate`, `duo-rescue-shell`, unstarted `duo-tailscale`) where native rewrites add maintenance complexity for near-zero runtime gain.

---

## 2. Measured Results vs. Engineering Estimates

> [!NOTE]
> Resident daemon RSS, GUI startup latency, PipeWire wakeup rates, and pre-stop Plasma daemon RSS were **directly measured** on the live Duo Lite (`SM6125`). Helper CLI cold-start deltas and idle battery-power savings below are explicitly flagged as **engineering estimates** because no isolated A/B battery-rundown or per-helper timing harness was executed.

### A. Always-On Background Daemons (`VmRSS`, Directly Measured)

| Daemon | Purpose | Before (Python 3) | After (C++20) | Reduction | Transport / Key Change |
|---|---|---:|---:|---:|---|
| `duo-backkey.service` ([source](../../tools/duo-daemons/duo-backkey.cpp)) | Evdev pad hotkeys, 3s bottom toggle, scroll, brightness sync | `27,284 kB` | **`4,532 kB`** | **`-83.4%`** (`-22.2 MiB`) | Replaced PyGObject `Gio` + `qdbus6` forks with native `sd-bus` & `<linux/uinput.h>` |
| `duo-fan.service` ([source](../../tools/duo-daemons/duo-fan.cpp)) | `lm-sensors`-style SM6125 thermal fan curve (`pwmfan`) | `11,820 kB` | **`3,636 kB`** | **`-69.2%`** (`-8.0 MiB`) | Exact `FanController` control law + `pread()` sysfs fds |
| `duo-lid.service` ([source](../../tools/duo-daemons/duo-lid.cpp)) | `SW_LID` 2s dwell suspend debounce | `11,200 kB` | **`3,128 kB`** | **`-72.1%`** (`-7.9 MiB`) | Direct `poll()` + `EVIOCGSW` ioctl |
| `duo-brightness-guard.service` ([source](../../tools/duo-daemons/duo-brightness-guard.cpp)) | Dual-backlight `12%` sysfs floor guard | `10,716 kB` | **`3,256 kB`** | **`-69.6%`** (`-7.3 MiB`) | Zero-allocation `2 s` `poll()` sysfs loop |
| `duo-input-boost.service` ([source](../../out/remote/duo-input-boost.c)) | Touch/gamepad/key `epoll` OPP boost (already C) | `1,288 kB` | **`1,232 kB`** | *(tuned boost)* | Shorter hold + lower boost floors |
| **4-daemon Python→C++ subtotal** | | **`61,020 kB`** (`59.6 MiB`) | **`14,552 kB`** (`14.2 MiB`) | **`-46,468 kB` (`-45.4 MiB`, `-76.2%`)** | **`ZERO_PYTHON_PROCESSES`** at idle |

### B. DuoLite Control GUI (`duo-controller`, Measured Startup & Probes)

| Metric / Component | Legacy Python + GTK 3 | Native C++20 + Qt6 ([`main.cpp`](../../tools/duolite-control/main.cpp)) | Notes |
|---|---:|---:|---|
| Startup CLI probes (`powerprofilesctl`, `kscreen-doctor`, `qdbus6`, `wpctl`, `systemctl`) | **`868 ms`** measured (`powerprofilesctl` `524 ms` alone) | **`0 ms` blocking on startup** | Native `QtDBus` for PowerProfiles, ScreenBrightness, systemd1 + lazy tab init + async `QProcess` |
| Cold startup to shown window (`--bench-startup`, Wayland) | `~1,000–1,200 ms` *(estimated from `868 ms` CLI probes + Python/GTK init)* | **`162–170 ms`** *(measured)* | Builds **Buttons** tab only at launch; tabs 1–4 built on first click |
| Process `VmRSS` | Not separately measured *(~`45 MiB` est. for PyGObject GTK3)* | **`36,024 kB`** (`35.2 MiB`, measured) | Native Qt6 dark stylesheet + touch `QScroller` |

### C. On-Demand C++ CLI Helpers (Unmeasured Estimates)

| Binary | Before (Python 3) | After (C++20) | Estimated Per-Call Latency Saving *(not A/B benchmarked)* |
|---|---|---|---|
| `duo-bottom-backlight` ([source](../../tools/duo-daemons/duo-bottom-backlight.cpp)) | CPython sysfs helper | Compiled ELF (`75 KB`) | **Est. `~60–90 ms` → `~1–2 ms`**; invoked on every Bottom Screen brightness slider change via `duo-backkey` |
| `duo-sys-set` ([source](../../tools/duo-daemons/duo-sys-set.cpp)) | CPython root setter | Compiled ELF (`251 KB`) | **Est. `~70–100 ms` → `~2–5 ms`**; zero-Python root setter for charge limits, fan profile, mouse speed, lid/boost toggles |
| `duo-bottom-bar` ([source](../../tools/duo-daemons/duo-bottom-bar.cpp)) | CPython + `qdbus6` fork | Compiled ELF + `sd-bus` (`79 KB`) | **Est. `~120–150 ms` → `~5–15 ms`**; replaces Python + `qdbus6` fork with direct `sd-bus` `evaluateScript` |
| `duo-controller-apply` ([source](../../tools/duo-daemons/duo-controller-apply.cpp)) | CPython + `PyYAML` | Compiled ELF + `yaml-cpp` (`160 KB`) | **Est. `~120–200 ms` YAML rewrite saved** (dominated downstream by `systemctl restart inputplumber` + `sleep 3`) |

---

## 3. System-Wide CPU, GPU, Audio & RAM Optimizations

| Optimization | Before | After | Observed Impact / Estimate |
|---|---|---|---|
| **Disabled unused tray/a11y daemons** | `tailscale systray` (`25.9 MiB`), `plasma-xembedsniproxy` (`~25.0 MiB`), `plasma-gmenudbusmenuproxy` (`~25.8 MiB`), `plasma-kaccess` (`66.8 MiB`) running | `Hidden=true` autostart + `systemctl --user mask --now` | **`~143.5 MiB`** permanent idle RAM reclaimed *(based on pre-stop `VmRSS`; combined with C++ daemons ≈ **`~189 MiB`** total RAM saved)* |
| **PipeWire audio clock quantum** ([pipewire](../../out/device-config/home-duo-pipewire/10-duo-quantum.conf), [pulse](../../out/device-config/home-duo-pipewire/10-duo-pulse-quantum.conf)) | `QUANT=512` (`900` on Firefox) @ `48 kHz`; `pipewire-pulse` **`264.5 wakeups/s`** | **`QUANT=1024`** (`48 kHz`, `min-quantum=512`); `pipewire-pulse` **`91.5 wakeups/s`** | **`-65.4%`** `pipewire-pulse` wakeups measured live with `0` xruns (`pw-top ERR=0`, `Speakers` default sink verified) |
| **Adreno 610 devfreq polling** ([`60-duo-perf.rules`](../../out/device-config/etc-udev-rules-d/60-duo-perf.rules)) | `polling_interval = 10` (`100 Hz`, `kworker/u34:1-devfreq_wq` in top CPU processes) | **`polling_interval = 50`** (`20 Hz`) | **`5×`** fewer GPU `devfreq_wq` polling wakeups; `devfreq_wq` dropped out of the top-15 CPU/wakeup table |
| **`duo-input-boost` tuning** ([`duo-input-boost.c`](../../out/remote/duo-input-boost.c)) | Tap `1200 ms` / Move `350 ms`; floors `2016 / 1305.6 / 600 MHz` | Tap **`450 ms`** / Move **`200 ms`**; floors **`1536 / 1017.6 / 465 MHz`** | **Est. ~`2–3×` shorter max-clock dwell** during casual touch/button taps while `schedutil` still bursts to `2.016 GHz` under heavy sustained load |
| **KWin latency & rootfs hygiene** | `LatencyPolicy=Low`; obsolete Sway scripts & `.bak` files | **`LatencyPolicy=Medium`**; deleted 19 legacy files/`__pycache__` | Relaxed frame scheduling without compositing effects; **`14 MB`** `/usr/local/bin` space reclaimed; **`0`** failed units |

---

## 4. Real Foreground Cycle Attribution & Caveats
- **Foreground browser workload dominates active power:** Live 5-second profiling (`t0 → t0 + 5s`) with Firefox ESR open showed `firefox-esr` + `Isolated Web Co` + `Utility Process` consuming **~37–60% combined CPU across cores** and keeping Adreno 610 runtime residency at **`36.8%–41.0%`**, whereas the entire Duo background daemon stack (`duo-backkey`, `duo-fan`, `duo-lid`, `duo-brightness-guard`, `duo-input-boost`) accounted for **`< 1%` CPU** combined.
- **What wasn't measured in isolation:** No multi-hour A/B battery discharge comparison (old Python stack vs new C++ + tuned boost/PipeWire stack) was run, so battery-life improvement can only be inferred qualitatively from `~189 MiB` lower memory pressure, zero background Python interpreters, `-65%` audio wakeups, `5×` slower GPU polling, and `450 ms` vs `1200 ms` input-boost dwell.
