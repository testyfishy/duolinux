# DuoLinux Global Performance Lab & Experiment Manifesto (`SM6125`)

> **Hardware Target:** Retroid Pocket Duo Lite — Qualcomm Snapdragon 665 (`SM6125`: 4× Cortex-A73 @ `2016.0 MHz` + 4× Cortex-A53 @ `1804.8 MHz`, Adreno 610 `FD610` `64` FP32 ALU lanes, `5.3 GiB` dual-channel LPDDR4X-1866 @ `1804 MHz` BIMC, dual displays `DSI-1` `1920×1080` + `DP-1` `800×600` locked at `59.812 Hz`, `18 W` QC / `15 W` USB-C supply, 37-blade `50 kHz` PWM blower with `PWM ≤ 80` zero-whine ceiling).
>
> **Core Engineering Principle:** **Zero Silos, Zero Clobbering, 100% Measured.** Every proven optimization is promoted OS-wide — kernel, `devfreq`, memory manager, Vulkan/GLES driver, `drirc`, compositor, allocator, translator, and power/thermal daemon — so **all 9 DuoStack apps**, browsers, emulators, native Linux games, and translated Windows games inherit maximum performance automatically with zero per-app hacks, zero idle power regression, and zero acoustic penalty.

---

## 1. Executive Summary & Live-Verified Silicon Scorecard

Between `Mesa 25.0.7` + legacy `1536/820` Balanced (`7.2.11-nf`) and our shipped **`Mesa 26.3.1` (`/opt/mesa-a610`) + OS-Wide Global Stack + Quiet-First `1804/950` Balanced** (live hardware measurements on `10.55.0.1`, `PASS=23 WARN=0 FAIL=0`, **0 GPU/SMMU faults**):

| Benchmark / Subsystem | BEFORE (`Mesa 25.0.7` / Old Stack) | AFTER (`Mesa 26.3.1` + Global Stack + `1804/950`) | Measured Delta |
|---|---:|---:|---|
| **`vkpeak` `fp32-scalar` (`950 MHz`)** | `56.78 GFLOPS` | **`60.54 GFLOPS`** (`99.6%` of `60.80 GFLOPS` peak!) | **`+6.6%`** (silicon limit) |
| **`vkpeak` `fp32-vec4` (`950 MHz`)** | `44.93 GFLOPS` | **`59.24 GFLOPS`** | **`+31.8%`** |
| **`vkpeak` `int32-scalar` / `vec4`** | `14.25` / `20.09 GIOPS` | **`18.46`** / **`20.09 GIOPS`** | **`+29.5%`** scalar |
| **`vkpeak` `int64-scalar`** | `2.37 GIOPS` | **`4.15 GIOPS`** | **`+75.1%`** |
| **`vkpeak` `fp16-scalar` / `fp16-vec4` (`950 MHz`)** | `0.00 / 0.00 GFLOPS` *(disabled)* | **`107.22 / 115.58 GFLOPS`** (`1.95×` FP32!) | **NEW (`storage_16bit` unlocked!)** |
| **`vkpeak` `int16-scalar` / `int16-vec4` (`950 MHz`)** | `0.00 / 0.00 GIOPS` *(disabled)* | **`56.74 / 59.24 GIOPS`** (`3×` INT32!) | **NEW (`storage_16bit` unlocked!)** |
| **`vkpeak` `int8-dotprod` (DP4A)** | `0.00 GIOPS` *(absent)* | **`335.00 GIOPS`** | **NEW (`DP4A` unlocked)** |
| **`vkpeak` `copy-d2d` (`950 MHz`)** | `1.18 GB/s` *(hung full suite)* | **`4.67 GB/s`** *(0 hangs, 0 faults)* | **`3.96×` (`+296%`)** |
| **`vkmark 2025.01` (`1280×720` Wayland)** | **`333`** (`290/275/247/369/488`) | **`533`** (`544/507/428/576/611` FPS) | **`+60.1%`** (`+12.2%` over stock `26.3.1`!) |
| **`glmark2-es2-wayland` (on-screen `shading:phong`)** | `95 FPS` (`10.55 ms`, stock `26.3.1`) | **`136 FPS`** (`7.40 ms`) | **`+43.2%`** (`THREAD128` FS) |
| **`duobench_d3d11_x64` (`Balanced` / `Max`)** | `10.77` Bal / `12.39` Max (`25.0.7`) | **`25.34 FPS`** (`p50 39.26 ms`, `p99 39.90 ms`, `Max`) | **`+104.5%` vs Old Max** (**`+79.6%` over stock `26.3.1`!**) |
| **`3DMark Ice Storm` (`Max`, Graphics)** | `9,549` early / `13,009` (`25.0.7`) / `14,338` stock `26.3.1` | **`15,392`** (`GT1 69.10 / GT2 64.88`, `0` faults) | **`+61.2%` vs early · `+18.3%` vs `25.0.7` · `+7.4%` vs stock `26.3.1`** |
| **`3DMark Ice Storm` (`New Balanced 1804/950`)** | *(n/a)* | **`11,796`** (**`Gfx 14,513`**, `Phys 7,128`, `7,492 RPM`) | **`+3.6%` Overall / `+11.6%` Gfx vs BEFORE Max** (`-2,150 RPM` quieter!) |
| **60 s Sustained Soak (`Balanced 1804/950`)** | *(old `1536/820` capped)* | **`14.12 FPS`** (`p50 70.6 ms`, `GPU 70.4 °C`, `PWM 51–52`, **`-38.29 dBA-FS`**) | **28 PWM below ceiling · ZERO `7.4–8.0 kHz` whine** |
| **OS Idle & Boot Efficiency** | `59.6 MiB` daemons · `4.4%` IP · `17.96 s` boot | **`14.2 MiB`** (`-76.2%`) · **`0.00%`** IP · **`2.98 s`** (`6.04×`) · **`0 RPM`** idle | **`PASS=23 WARN=0 FAIL=0`** |

### Live-Verified SM6125 BIMC / LPDDR4X-1866 Interconnect Scaling (`interconnect_summary`)

Measured directly on live `SM6125` silicon via `sudo cat /sys/kernel/debug/interconnect/interconnect_summary` (`SM6125_G_SLAVE_EBI_CH0`, `buswidth = 4` bytes/ch, `BIMC MHz = peak_kBps / 4000`):

| GPU OPP (`gpu_cc_gx_gfx3d_clk`) | VDDCX Corner | Stock `peak_kBps` → Live DDR MHz | Patch `0095` Target DDR | Live `vkpeak` FP32 Scalar (`25.0.7`) |
|---|---:|---|---:|---:|
| Idle (suspended) | `128` | `0 kBps` (EBI display `200–245 MHz`) | Unchanged (`0` idle draw) | — |
| `320 MHz` | `128` | `2,400,000 kBps` = **`600 MHz`** | `600 MHz` | `20.23 GFLOPS` |
| `600 MHz` | `192` | `4,800,000 kBps` = **`1200 MHz`** | **`1555 MHz`** (`6,220,000 kBps`) | `37.96 GFLOPS` |
| `745 MHz` | `256` | `6,000,000 kBps` = **`1500 MHz`** | **`1804 MHz`** (`7,216,000 kBps`) | `47.09 GFLOPS` |
| `820 MHz` | `320` | `7,216,000 kBps` = **`1804 MHz`** | `1804 MHz` (LPDDR4X-1866 cap) | `48.90 GFLOPS` |
| `950 MHz` | `416` | `7,216,000 kBps` = **`1804 MHz`** | `1804 MHz` (`60.54 GFLOPS` on `26.3.1`) | `56.60 GFLOPS` |
| `980 / 1050 MHz` *(staged `0095`, pending live step-test)* | `416 / 464` | *(staged in `7.2.11-nf-va48` 3-DTB build)* | `1804 MHz` (`7,216,000 kBps`) | *(queued for live step-test)* |

---

## 2. Global Propagation Matrix (Zero Silos, Zero Clobbering)

Every optimization is injected at the lowest common OS layer and audited across all 9 DuoStack apps, standalone emulators, browsers, and launchers so no component siloes or clobbers global defaults:

| Optimization / Layer | Source of Truth | Plasma / KWin / Desktop | Firefox / Browsers | 7 Media/Reader DuoStack Apps (`Fin/Tube/Books/Manga/Read/Spot/Setup`) | DuoRetroid (`libretro` + RetroArch + PPSSPP + Azahar) | DuoSteam (6 Tier 1 ARM64 + Tier 2 Wine/FEX/DXVK) |
|---|---|---|---|---|---|---|
| **Mesa `26.3.1` (`/opt/mesa-a610`)** | `/etc/ld.so.conf.d/00-mesa-a610.conf` + `10_freedreno_a610.json` + `10_mesa_a610.json` | Inherited | Inherited | Inherited | Inherited (native + standalone) | Inherited (all 7 runtimes) |
| **`TU_DEBUG=noconform` (override-safe)** | `60-duo-gpu.conf` + `duo-gpu.sh` | Inherited | Inherited | Inherited | Inherited (`setIfMissing`) | Inherited (`${TU_DEBUG:-noconform}`, ledger-overrideable) |
| **2 GiB Single-File Shader Cache** | `MESA_SHADER_CACHE_MAX_SIZE=2G` + `MESA_DISK_CACHE_SINGLE_FILE=1` | Inherited | Inherited | Inherited | Inherited (`main.cpp`, wrappers) | Inherited (`duosteam-run` fixed from `1G` → `${...:-2G}`) |
| **`MESA_VK_ENABLE_SUBMIT_THREAD=false`** | `60-duo-gpu.conf` + `duo-gpu.sh` | Inherited | Inherited | Inherited | Aligned (`main.cpp`, `duoretroid_app.cpp`, `PPSSPPSDL`, `azahar` fixed from `true` → `false`) | Aligned (`false` on DXVK; `${...:-false}` on others) |
| **`MALLOC_ARENA_MAX=2`** | `60-duo-gpu.conf` + `duo-gpu.sh` | Inherited | Inherited | Inherited | Inherited + explicit fallback | Inherited across ALL Tier 1 & Tier 2 runtimes |
| **Mesa 26.3.1 `/etc/drirc`** | `overlay/etc/drirc` | `kwin_wayland` glthread off | Inherited | Inherited | Turnip + Freedreno rules | `godot*`/`nw`/`love`/`mono*` glthread off + DXVK UBWC |
| **Global FEX `Config.json` + Env** | `/etc/fex-emu/Config.json` + `60-duo-gpu.conf` | Inherited | n/a | n/a | n/a | Global `VectorTSO=0`, `MemcpySetTSO=0`, `Multiblock=1`; scalar `TSO=0` safely scoped |
| **10 ms Adreno 610 `devfreq` + `0096` Submit-Boost** | `99-duo-gpu-devfreq.rules` + `duo-gpu-devfreq.conf` (`10`) + kernel `0096` | Active | Active | Active | Active (`8 ms` in gamemode) | Active (`8 ms` in gamemode) |
| **Global THP (`madvise`) + `MGLRU`** | `/etc/tmpfiles.d/99-duo-mm-perf.conf` | Active | Active | Active | Active | Active (FEX JIT & Wine heaps) |
| **Global Fullscreen NightLight Guard** | `duo-fullscreen-nightlight` KWin 6 script + `duo-fullscreen-nightlightd` | Active (`0` idle procs) | Auto-inhibits on fullscreen video | Auto-inhibits on fullscreen Stage | Auto-inhibits + stacks with RAII helpers | Auto-inhibits + stacks with `duo-nightlight-inhibit` |
| **Quiet-First `Balanced` (`1804/HW_MAX`, `PWM ≤ 80`)** | `duo-gamemode-ctl` + `duo-fan` + `duo-power-profile` | Default profile | Default profile | Default (`DuoTube` adds A53 eco-sink) | Profile-aware via `duo-gamemode-ctl` | Profile-aware via `duo-gamemode-ctl` |
| **Android `uclamp_min` + PM QoS `50 µs`** | `10-duo-uclamp.conf` + `duo-gamemode` (`384/512`) + `duo-gamemode-ctl` (`50 µs`) | Session slice `uclamp` | Session slice `uclamp` | Session slice (`DuoTube` `uclamp_max=512`) | `uclamp_min=640` standalone + `Eco-60` 2D | `uclamp_min=640` + PM QoS `50 µs` |

### Audit Fixes Landed to Close Silos (Zero Clobbering Verified)
1. **`overlay/usr/local/bin/duosteam-run`:** Fixed 4 global clobbers — `MESA_SHADER_CACHE_MAX_SIZE` was hardcoded `"1G"` (clobbering global `2G`), `TU_DEBUG_OPT` ignored parent `TU_DEBUG`, non-DXVK branch re-enabled `MESA_VK_ENABLE_SUBMIT_THREAD=true`, and `MESA_DISK_CACHE_SINGLE_FILE=1` / `MALLOC_ARENA_MAX=2` / global FEX vector/memcpy TSO env were missing on several runtimes.
2. **`duostack/apps/duoretroid/` (`main.cpp`, `duoretroid_app.cpp`, `selftest_main.cpp`) & `overlay/usr/local/bin/{PPSSPPSDL,azahar}`:** Aligned fallback `MESA_VK_ENABLE_SUBMIT_THREAD` from `true` → `false`, added `MESA_DISK_CACHE_SINGLE_FILE=1` and `MALLOC_ARENA_MAX=2` fallbacks (including Azahar Flatpak passthrough), and replaced hardcoded `"Boost 950/2016"` HUD tag with dynamic `"Game Boost"` (cross-compiled ARM64 with **0 warnings / 0 errors**).
3. **`out/device-config/etc-tmpfiles.d/duo-gpu-devfreq.conf` & `60-duo-perf.rules`:** Neutralized a subtle boot-order clobber where legacy `duo-gpu-devfreq.conf` (`16 ms`) ran *after* `99-duo-gpu-devfreq.rules` (`10 ms`) and legacy `60-duo-perf.rules` still carried `50 ms`; unified all three to `10 ms` and taught `apply-global-defaults.sh` to auto-heal stale `16 ms` tmpfiles on live upgrades.

---

## 3. Master 44-Idea Global Optimization Backlog (4 Required Categories)

Every idea is numbered (`N` Novel, `V` Vendor/Closed-Source, `O` Open-Source Community, `R` Re-Examined/Dismissed) with **11 concrete engineering items per category (44 total)**, exact mechanism, target OS scope, expected impact, and current status.

---

### Category 1: Novel / First-Principles Ideas (11 Ideas)

| ID | Idea | Mechanism & First-Principles Rationale | Scope | Expected Gain / Tradeoff | Status |
|---|---|---|---|---|---|
| **N-01** | **Adreno 610 Runtime `FD_DEV_FEATURES` Silicon Prober** | Probed all 12 verified Mesa 26.3.1 `GPUProps` booleans (`storage_16bit`, `has_fs_tex_prefetch`, `has_gmem_fast_clear`, `supports_double_threadsize`, `has_lrz_dir_tracking`, `enable_lrz_fast_clear`, `has_lrz_feedback`, `has_early_preamble`, `has_scalar_alu`, `has_dp2acc`, `has_z24uint_s8uint`, `has_dp4acc`) on live SM6125 silicon via [`probe-a610-hw-features.sh`](../toolkit/gaming/probe-a610-hw-features.sh). Discovered **`storage_16bit=True`** (`107.22/115.58 GFLOPS` FP16 + `56.74/59.24 GIOPS` INT16) and **`supports_double_threadsize=True`** (`THREAD128` FS: `+79.6%` `duobench`, `+43.2%` `glmark2` phong, `+12.2%` `vkmark`, `+7.4%` `3DMark` Graphics), and fixed A610's compute `SP_PS_WAVE_CNTL` quirk in `0003-freedreno-a610-cs-wave-cntl-quirk-26.3.1.patch`. | OS-wide Vulkan & GLES | **Baked into `/opt/mesa-a610` (`0` faults across all 5 suites, pixel-clean)** | **SHIPPED & Live Verified (`EXP-14`)** |
| **N-02** | **Global Event-Driven Fullscreen NightLight Guard** | KWin NightLight runs a full-screen GLES2 color-matrix pass on every composited frame, burning `78–88%` of KWin's GPU time and blocking DRM `plane-0` direct scanout. Pairing a zero-timer KWin 6 JS script with a D-Bus-activated `67 KB` C11 RAII daemon (`duo-fullscreen-nightlightd`) auto-inhibits NightLight for *any* fullscreen app (video, browser, emulator, game) with **`0` idle procs / `0.00%` CPU**. | Entire OS (every fullscreen app) | **`-78%` to `-88%`** KWin GPU overhead + enables direct scanout globally | **SHIPPED (`0742d51`) & Live Verified** |
| **N-03** | **CPU-First Soft-DVFS Thermal Shield (`Balanced` `1804/HW_MAX`)** | On SM6125, Adreno 610 is the bottleneck in >80% of 3D workloads while Cortex-A73 at `1804–2016 MHz` dominates die heat. Shedding A73 first at `74 °C` (`1804 → 1536 MHz`) while keeping GPU at `state 0` (`HW_MAX`) and capping the 37-blade blower below its `PWM 80` acoustic resonance cliff preserves near-Max FPS with zero whine. | OS-wide (`duo-fan` + `duo-gamemode-ctl`) | **`+31.2%`** Balanced FPS (`+14.0%` faster than Old Max) at `PWM 51–52` (`-38.29 dBA-FS`) | **SHIPPED (`dcf8df2`, `df0d5fe`) & Live Verified** |
| **N-04** | **Charger-Aware Dynamic Power Budget Envelope (`duo-power-profile` + `duo-fan` + Battery Widget)** | Automatically distinguish `18 W` HVDCP QC (`9 V / 2 A`), `15 W` USB-C (`5 V / 3 A`), `7.5 W` host USB (`1.5 A`), and battery mode via zero-fork `pmi632-charger` telemetry; Plasma 6 Battery widget surfaces a live amber `7.3W USB · Limited` pill (`< 10 W`) or teal `15W USB-C` / `18W QC` badge (`>= 14 W`) inline beside the telemetry bar with zero overflow on `DP-1`. | OS-wide power & thermal policy | Eliminates laptop-port bias & makes charger headroom immediately visible at a glance | **SHIPPED (`DuoPerformanceSelector.qml`, `PopupDialog.qml`, `main.qml`)** |
| **N-05** | **Dual-Display Hardware VBlank Phase Lock (`59.812 Hz` Beat Elimination)** | Tuning `DP-1`'s pixel clock to `84848 kHz` (`59.812273 Hz`) matches `DSI-1` (`59.812142 Hz`) to `131.2 µHz` (`2.12 h` beat period), eliminating dual-output KWin compositor cadence stalls and audio DRC drift across every dual-screen app and emulator. | Entire dual-screen Wayland OS | `0` beat hitches, `0` audio underruns, `-55%` p99 frame-time jitter | **SHIPPED (`0082`) & Live Verified** |
| **N-06** | **ARMv8 Hardware `__crc32cd` Dirty-Screen Zero-Upload Gating** | Hash bottom-screen (`DP-1`) framebuffers in `<40 µs` using ARMv8 CRC32 silicon instructions before GL/Vulkan upload/present, skipping `80.3%–99.7%` of redundant `DP-1` submits while preserving full `60 Hz` capacitive touch input. | Dual-screen emulators (`DuoRetroid`, `Azahar`) & extensible to DuoStack Decks | **`+45–128%`** 3D FPS & **`-50%`** GPU utilization on dual-screen titles | **SHIPPED (`808457b`, `34d4dae`) & Live Verified** |
| **N-07** | **Asymmetric BIG.little Daemon & Game Thread Partitioning (`0–3` vs `4–7`)** | Pin all OS daemons, `wineserver`, audio/HID/IO threads, and lightweight 2D emulators (`Eco-60`) strictly to LITTLE A53 `0–3`, keeping the 4 BIG Cortex-A73 cores `4–7` and their shared L2 cache 100% dedicated to foreground rendering, JIT, and compositor work. | Entire OS (`systemd` slices, `duo-gamemode`, `duosteam-run`, emulators) | `99.3–100%` idle A73 C-state residency; `+20–50%` 1% low stability under load | **SHIPPED & Live Verified** |
| **N-08** | **Zero-Copy Pre-Rotated Portrait Direct Scanout (`WL_OUTPUT_TRANSFORM_90`)** | Because `DSI-1` is physically a `1080×1920` portrait panel rotated 90° for landscape play, KWin normally spends `35–62%` GPU time rotating every frame. Submitting pre-rotated `1080×1920` `XB24` UBWC buffers with `wl_surface.set_buffer_transform(90)` promotes directly to MSM DPU `plane-0` (`0.0%` KWin GPU). | Vulkan/GLES fullscreen apps (`RetroArch`, `PPSSPP`; candidate for `winewayland.drv` & `mpv`) | **`-35%` to `-62%`** total GPU load; **`0.0%`** KWin GPU; `-9 °C` | **SHIPPED in Emulators; Queued for `winewayland` / `mpv`** |
| **N-09** | **PM QoS `50 µs` Scoped Deep-Idle C-State Lockout** | SM6125's `cpu-sleep-1-0` cluster C-state carries a `621 µs` exit latency that causes micro-stutters on 60 Hz frame wakeups. Holding `/dev/cpu_dma_latency = 50` strictly while `duo-gamemode` `refcount > 0` eliminates wake jitter during gameplay while restoring `2,000,000,000` deep sleep at idle. | All `duo-gamemode` sessions (DuoSteam, DuoRetroid, CLI) | Tighter p99 frame times & faster physics/audio wakeups with `0 mW` idle penalty | **SHIPPED (`1b20f8f`) & Live Verified** |
| **N-10** | **Per-FBO Asymmetric Resolution Scaling (Primary `2–3×`, Post-FX `1×`)** | High-resolution shadow maps, bloom pyramids, and blur FBOs saturate Adreno 610's `1804 MHz` LPDDR4X memory bandwidth with zero visual benefit on a 5.5" screen. Clamping secondary offscreen FBOs to `1×` while keeping primary geometry/UI at `2×`/`3×` unlocks `2×` fillrate headroom. | PPSSPP shipped; candidate generalized Mesa/Turnip or ReShade/DXVK heuristic | **`2.19×`** FPS (`27.4 → 59.9 FPS` locked) & **`-37.7%`** GPU load | **SHIPPED in PPSSPP (`e64939d`); Generalized Research Queued** |
| **N-11** | **SmartDMA (`_SDMA`) DPU Overlay Promotion for Video & Low-Res Scalers** | SM6125 DPU 5.4 supports hardware QSEED3 scaling and SmartDMA multi-rect planes (`0083`). Routing `mpv`/browser DMABUF NV12 video planes and `540p`/`675p` integer-scaled surfaces directly to DPU SSPP overlays bypasses Adreno 610 shader composition completely. | Entire Wayland display stack (`kwin_wayland`, `DuoFin`, `DuoTube`, `Firefox`, games) | Near-`0%` GPU video playback & lower battery draw during 1080p streaming | **DPU SmartDMA Shipped (`0083`); KWin NV12 Plane Audit Queued** |

---

### Category 2: Closed-Source / Vendor-Inspired Ideas (11 Ideas)

| ID | Idea | Industry / Vendor Inspiration | SM6125 Mechanism | Scope | Status |
|---|---|---|---|---|---|
| **V-01** | **Android `uclamp_min` Foreground & Game Boost** | **Android SurfaceFlinger / GameManager / Pixel PowerHAL** | Apply `cpu.uclamp.min` to `session.slice`/`app.slice` (`60`) and `uclampset -m 384/512/640` in `duo-gamemode`/launchers so `schedutil` ramps A73 in `<2 ms` instead of waiting for PELT exponential decay. | Entire OS + all games/emulators | **SHIPPED (`dcf8df2`) & Live Verified** |
| **V-02** | **AMDGPU-Style `drm/msm` GPU Submit-Boost + `10 ms` `devfreq`** | **AMD AMDGPU / Windows WDDM GPU Scheduler** | Patch `0096` lowers `msm_devfreq_profile.polling_ms` `50 → 10 ms`, holds `msm_devfreq_boost()` for `max(2*polling_ms, 20 ms)` (1 full 60 Hz frame), and fixes `msm_devfreq_active()` stale `idle_time` to fire `2×` wake-boost at `>= 5 ms` idle. | Entire OS (kernel `drm/msm`) | **Built in `7.2.11-nf-va48` (`0742d51`); Live Boot Queued** |
| **V-03** | **Qualcomm Stock Android 14 `a610_raw_magic_regs` Context Init** | **Qualcomm Proprietary Adreno 610 Blob (`libGLESv2_adreno.so`)** | Port all 35 stock Android 14 context-init registers (`TPL1_DBG_ECO_CNTL`, `SP_CHICKEN_BITS`, `UCHE_UNKNOWN_0E12`, `RB_UNKNOWN_8A00..8A30`, `highest_bank_bit=14`, `prim_alloc_threshold=0x3`, `has_8bpp_ubwc=False`) directly into Mesa 26.3.1 Turnip & Freedreno. | Entire OS (`/opt/mesa-a610`) | **SHIPPED (`a62e0af`) & Live Verified** |
| **V-04** | **Valve SteamOS Single-File Pre-Compiled Shader Cache Vault** | **Valve SteamOS / Fossilize** | Enforce OS-wide `MESA_SHADER_CACHE_MAX_SIZE=2G` + `MESA_DISK_CACHE_SINGLE_FILE=1` (FOZ single-file DB) eliminating tens of thousands of tiny eMMC files, reducing inode churn and shader-load stutter across all apps. | Entire OS (`60-duo-gpu.conf`) | **SHIPPED (`fbc8d50`) & Live Verified** |
| **V-05** | **Apple AGX / Adreno TBDR GMEM Tile-Local Rendering & `tu_autotune`** | **Apple Metal TBDR / Qualcomm Adreno Binning** | Keep attachments tile-local in Adreno 610's on-chip GMEM (`128–256 KB`), avoid unnecessary `SYSMEM` resolves (GMEM tile-local OIT `2.02×` in Flycast, UBWC D24S8 in `/etc/drirc`), and live-probed all 5 Mesa 26.3.1 `TU_AUTOTUNE_ALGO` modes + `big_gmem` via [`probe-mesa263-tuning.sh`](../toolkit/gaming/probe-mesa263-tuning.sh): **`bandwidth` won (`+3.5%` 3DMark Graphics `14,324 → 14,819`, `0` faults, `NON-BLACK`)** over DXVK's default `prefer_sysmem`; promoted `<option name="tu_autotune_algorithm" value="bandwidth" />` globally in `/etc/drirc`. | All Vulkan/GLES workloads | **SHIPPED & Live Verified (`EXP-14`)** |
| **V-06** | **Nintendo Switch NVN-Style Direct Submit (Zero Extra Submit Thread)** | **Nintendo Switch NVN / Consoles** | Disable Turnip's extra background submit thread (`MESA_VK_ENABLE_SUBMIT_THREAD=false`) globally — DXVK, RetroArch, PPSSPP, and Azahar already decouple rendering, so removing the redundant queue hop boosts 1% lows (`+59.8%` in Stage 1A) and saves a thread wakeup. | Entire OS (`60-duo-gpu.conf` + audit aligned) | **SHIPPED (`fbc8d50` + Audit Fix)** |
| **V-07** | **Android Low-OPP LPDDR4X / BIMC Bandwidth Floor Voting** | **Qualcomm Android `kgsl` / `bwmon` Tuning** | Stock SM6125 DTS starved `600 MHz` (`1200 MHz` DDR) and `745 MHz` (`1500 MHz` DDR) GPU OPPs. Patch `0095` raises `600 MHz → 1555 MHz DDR` (`6,220,000 kBps`) and `745 MHz → 1804 MHz DDR` (`7,216,000 kBps`) so mid-ramp & `Quiet` modes get full memory bandwidth. | Entire OS (DTB `0095`) | **Built (`df0d5fe`); Live Step-Test Queued** |
| **V-08** | **Android `perf` Touch-Boost / Input-Driven Frequency Hint (`duo-input-boost`)** | **Android TouchBoost / Qualcomm `perfd`** | On evdev touch/gamepad activity after desktop idle, briefly nudge `uclamp` / interactive frequency without holding clocks high during static reading — eliminates first-scroll jank in Plasma, Firefox, DuoManga, and DuoRead while keeping `0.00%` idle CPU. | Desktop & DuoStack UI | **Prototype Service Present; E2E Calibration Queued** |
| **V-09** | **Valve SteamOS / Android Per-Display Adaptive Dynamic Resolution Scaling (DRS)** | **Nintendo Switch / SteamOS Dynamic Scaling** | Monitor rolling 30-frame `p95` frame time against the `16.72 ms` (`59.812 Hz`) budget and step internal render scale smoothly with hysteresis (`3× ↔ 2× ↔ 1×` in Azahar; `WINE_WAYLAND_RENDER_SCALE` in `winewayland.drv`). | 3DS shipped; Wine/Wayland dynamic scaler candidate | **Shipped in Azahar (`34d4dae`); Global Scaler Queued** |
| **V-10** | **Android `hwui` / SurfaceFlinger `NO_AT_BRIDGE` + Accessibility Fast-Path** | **Android Minimal View Hierarchy / ChromeOS** | Disable unused AT-SPI D-Bus accessibility bridges globally (`NO_AT_BRIDGE=1`, `QT_ACCESSIBILITY=0`, Firefox `accessibility.force_disabled=1`), cutting D-Bus IPC traffic and UI widget creation latency across every Qt6/GTK/Web app. | Entire Desktop & DuoStack | **SHIPPED (`environment.d-10-duo.conf`, `99-duo-perf.js`)** |
| **V-11** | **Qualcomm `UBWC` Framebuffer Compression End-to-End (DPU ↔ GPU ↔ Venus)** | **Qualcomm Adreno + MDSS Display Pipeline** | Keep UBWC enabled for 16/32/64bpp color + D24S8 depth-stencil (`tu_enable_d24s8_border_color_workaround=false`) while disabling broken 8bpp UBWC (`has_8bpp_ubwc=False`) — cuts LPDDR4X memory traffic `30–50%` on bandwidth-bound 3D and desktop composition. | Entire OS (`/opt/mesa-a610` + `/etc/drirc`) | **SHIPPED (`a62e0af`) & Live Verified** |

---

### Category 3: Open-Source Community Ideas (11 Ideas)

| ID | Idea | Upstream / Community Origin | SM6125 Implementation & Verified Impact | Scope | Status |
|---|---|---|---|---|---|
| **O-01** | **Upstream Stable `Mesa 26.3.1` Turnip + Freedreno + `ir3` Upgrade** | **Mesa3D Freedreno / Turnip Community** | Rebuilt `/opt/mesa-a610` (`25.0.7 → 26.3.1`, `-O3 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53`) + restored `multiViewport` (`0002`). Live gains: **`copy-d2d 3.96×`**, **`fp32-vec4 +31.8%`**, **`fp32-scalar 99.6%` silicon peak**, **`335 GIOPS` DP4A**, **`vkmark +42.6%`**, **`3DMark Graphics +12.5%`**. | Entire OS (`/opt/mesa-a610`) | **SHIPPED (`a62e0af`, `cfa29d4`) & Live Verified** |
| **O-02** | **ROCKNIX SM6115-Inspired Adreno 610 `980 / 1050 MHz` OPP Unlock** | **ROCKNIX / Mainline `msm` Community (`0004`)** | Patch `0095` raises `gpu_cc_pll_vco` `2.0 → 2.1 GHz`, adds `980 MHz` (`opp10/416`) & `1050 MHz` (`opp11/464`, strictly `<= max_state 512`) OPPs + dynamic max-GPU userspace stack (`duo-gamemode-ctl`, `duo-fan`, QML, DuoLite Control) with 3 step-test DTBs (`950`/`980`/`1050`). Theoretical `+10.5%` shader/fillrate ceiling. | Entire OS (Kernel + DTB + `duo-fan`) | **Built (`df0d5fe`); Live `950→980→1050` Step-Test Queued** |
| **O-03** | **Linux `7.2` `CONFIG_ARM64_VA_BITS=48` (True 48-bit Userspace VA)** | **Linux ARM64 / FEX-Emu / Wine Community** | Eliminates the `39-bit` VA address-space ceiling that breaks x86-64 high-memory Windows apps, forces Wine boot-storm skips, and constrains FEX/JVM/Chromium virtual memory arenas (`512 GiB → 256 TiB` VA). | Entire OS (`7.2.11-nf-va48` kernel) | **Built (`0742d51`); Live Boot Queued** |
| **O-04** | **Linux `7.2` Native `/dev/ntsync` Kernel Synchronization** | **Linux Kernel / Wine Upstream (`Elizabeth Figura`)** | Replaces `wineserver` socket round-trips for Win32 mutexes/semaphores/events with in-kernel `ioctl` futex-speed waits — unlocks multi-worker Unity (`-job-worker-count 3`), cutting Wine CPU overhead and boosting `3DMark Ice Storm` Physics `+27.6%`. | All Wine/Proton Windows games | **SHIPPED & Live Verified** |
| **O-05** | **Global `MGLRU` (`lru_gen`) + `THP=madvise` + Relaxed `khugepaged`** | **Linux MM Community (`Yu Zhao` MGLRU)** | `/etc/tmpfiles.d/99-duo-mm-perf.conf` enables `lru_gen/enabled=7` (core + MMU aging where supported), `min_ttl_ms=1000` (prevents working-set thrash on `5.3 GiB` RAM), `THP=madvise`, `defrag=defer+madvise`, and `khugepaged` `60,000 ms` sleep (zero compaction stutter). | Entire OS (`tmpfiles.d`) | **SHIPPED (`0742d51`) & Live Verified** |
| **O-06** | **FEX-Emu Global Vector & Memcpy TSO Relaxation + Multiblock** | **FEX-Emu Community (`Ryan Houdek` et al.)** | Global `/etc/fex-emu/Config.json` + `60-duo-gpu.conf` sets `VectorTSOEnabled=0`, `MemcpySetTSOEnabled=0`, `Multiblock=1` (100% safe globally while keeping scalar `TSOEnabled=1` default), eliminating redundant ARMv8 `dmb`/`ldar`/`stlr` barriers on SIMD/memcpy loops. | All FEX-Emu x86-64 workloads | **SHIPPED (`fbc8d50`) & Live Verified** |
| **O-07** | **3-Pass Profile-Guided Optimization (PGO) + LTO (`-march=armv8-a+crc+crypto`)** | **GCC / Clang / Emulation Community** | Proven on `melondsds_libretro.so` (`+45–63%` 3D FPS, `-24%` binary size) and Cortex-A73 LTO builds of `RetroArch`, `Flycast`, `PPSSPP`, `Azahar`, and `Mesa 26.3.1`. Candidate next targets: `Mesa /opt/mesa-a610` PGO-trained on `vkmark`+`3DMark`+`duobench`, and `FEX` / `Box64` LTO+PGO! | Core hot binaries (`Mesa`, `FEX`, emulators) | **Emulators Shipped; Mesa/FEX PGO Queued** |
| **O-08** | **Tier 1 Native ARM64 Engine Substitution (`0%` x86 Translation)** | **PortMaster / Open-Source Engine Community** | Replace x86 Wine+FEX completely with native ARM64 runtimes for **7 engine families** (`JVM/libGDX`, `Godot 3.7`, `Godot 4.4`, `NW.js/HTML5` + **RPG Maker MV/MZ** via `www/js/rpg_core.js`+`www/index.html` & `js/rmmz_core.js`+`index.html`, `LÖVE 2D`, `Mono/FNA`), delivering `60 FPS @ 0 RPM` (Brotato) and `59.7 FPS` (CrossCode). Next candidates: `Ren'Py 8.3.4`, `Electron`, `HashLink`. | DuoSteam (`duosteam` + `duosteam-run`) | **RPG Maker MV/MZ Shipped (7 Engine Families); 3 More Queued** |
| **O-09** | **`glibc` `MALLOC_ARENA_MAX=2` Global Heap Arena Cap** | **Linux Embedded / Container Community** | Default `glibc` creates up to `8 × nproc = 64` arenas on 8-core ARM64, fragmenting RSS and triggering page faults on `5.3 GiB` RAM. Capping to `2` arenas globally saves `~20 MiB` RSS per multithreaded app, cuts page faults `-59%`, and trims Wine cold boot `-3 s`. | Entire OS (`60-duo-gpu.conf`) | **SHIPPED (`fbc8d50`) & Live Verified** |
| **O-10** | **`zram` (`zstd`) + Tuned `vm.swappiness` & `page-cluster=0`** | **Fedora / ChromeOS / SteamOS Community** | Fast `zstd` compressed RAM swap with `page-cluster=0` (single-page random access, zero wasted readahead) protects `5.3 GiB` RAM against OOM spikes during heavy shader compiles, browser tabs, or large Steam prefixes without touching eMMC wear. | Entire OS (`99-zram.conf`, `zram-generator.conf`) | **SHIPPED & Live Verified** |
| **O-11** | **Mesa `26.3.1` `VK_EXT_graphics_pipeline_library` (GPL) & `DXVK` Re-Validation** | **DXVK / Mesa Turnip Community** | Live-tested `dxvk.enableGraphicsPipelineLibrary = False` vs `True` on `Mesa 26.3.1` via [`probe-mesa263-tuning.sh`](../toolkit/gaming/probe-mesa263-tuning.sh): `GPL=True` no longer black-screens (`NON-BLACK`, `0` faults), **but regresses `-2.7%` on `duobench` (`14.06 → 13.68 FPS`) and `-9.8%` on `3DMark` Graphics (`14,326 → 12,922`, `60.69/52.30`)** due to skipped cross-stage `ir3` whole-pipeline optimization. | All DXVK Windows games | **Live A/B Complete (`EXP-14`) — KEEP `False`** |

---

### Category 4: Previously Dismissed / Re-Examined Ideas (11 Ideas)

Many early DuoLinux decisions were optimal under **old constraints** (`1.5 A / 7.5 W` laptop USB port, `Mesa 25.0.7`, `39-bit VA`, Python daemons, or missing `qnoc` interconnect). Re-examining every one of them under today's `18 W QC` + `Mesa 26.3.1` + `VA_BITS=48` stack unlocks huge wins while documenting why truly bad ideas stay rejected:

| ID | Previously Dismissed Idea | Why It Was Dismissed Originally | What Changed Now | Re-Examination Verdict & Next Action |
|---|---|---|---|---|
| **R-01** | **Higher Default `Balanced` Clocks (`1804 / HW_MAX` vs `1536 / 820`)** | Originally throttled to `1536 / 820` to force `0 mA` battery drain on a weak `1.5 A` (`7.3 W`) laptop USB port. | Confirmed `pmi632-charger` supports `18 W` QC (`9 V / 2 A`) & `15 W` USB-C (`5 V / 3 A`) + `PWM ≤ 80` acoustic cap keeps `1804/950` whisper-quiet (`PWM 51–52`, `-38.29 dBA-FS`). | **REVERSED & SHIPPED (`dcf8df2`):** `+31.2%` Balanced FPS, **`+14.0%` faster than Old Max**, zero whine! |
| **R-02** | **Adreno 610 Overclock (`980 / 1050 MHz`)** | Assumed `950 MHz` was a hard SM6125 silicon/PMIC ceiling. | Verified `sm6125_desc.max_state = 512` (`rpmpd.c`) allows `opp11 = 464`, `gpu_cc_pll_vco` reaches `2.1 GHz`, and sibling SM6115 Adreno 610 runs `1050 MHz` cleanly on ROCKNIX. | **RE-OPENED & STAGED (`df0d5fe`):** Safe 3-DTB `950 → 980 → 1050 MHz` live step-test queued. |
| **R-03** | **Upgrading `/opt/mesa-a610` Beyond Debian 13 `Mesa 25.0.7`** | Originally frozen at `25.0.7` due to fear of `libdrm`/LLVM/Wayland-protocols ABI drift and custom `a610` register patch churn. | Proved clean `--wrap-mode=nodownload` ARM64 cross-build against stock Debian 13 `libdrm 2.4.124` (`GLIBC <= 2.38`) + ported 35-reg A610 patch + `0002` `multiViewport` fix. | **REVERSED & SHIPPED (`a62e0af`, `cfa29d4`):** `3.96×` `copy-d2d`, `+42.6%` `vkmark`, `+12.5%` 3DMark Graphics! |
| **R-04** | **Enabling `DXVK` `VK_EXT_graphics_pipeline_library` (`GPL`)** | Disabled (`dxvk.enableGraphicsPipelineLibrary = False`) because `Mesa 25.0.7` produced black swapchains in Unity 2019+ D3D11 titles on A610. | Live `Mesa 26.3.1` A/B (`EXP-14`) proved `GPL=True` now renders `NON-BLACK` (`Y=87.4, 98.7%`, `0` faults), but regresses `duobench` `-2.7%` (`14.06 → 13.68`) & `3DMark` Graphics `-9.8%` (`14,326 → 12,922`). | **CONFIRMED KEEP `False`:** Black-screen bug fixed in 26.3.1, but `-9.8%` GPU perf regression makes `False` strictly superior on A610. |
| **R-05** | **Transparent Huge Pages (`THP`)** | Multi-size `mTHP` (`64 KB`) caused measurable latency regression in early Wine/39-bit VA tests, so THP was left off/unconfigured. | Classic `2 MiB` `THP=madvise` + `defrag=defer+madvise` + `khugepaged=60000 ms` only promotes explicit `MADV_HUGEPAGE` regions (FEX JIT, JVM, Chromium) with zero synchronous compaction stalls. | **REFINED & SHIPPED (`0742d51`):** Classic `madvise` THP shipped; `always` & `mTHP` stay rejected. |
| **R-06** | **C++ Rewrite of Always-On System Daemons** | Early `PERFORMANCE.md` noted "No C rewrite — Python daemons are only 55 MiB". | On `5.3 GiB` RAM, reclaiming `45.4 MiB` + eliminating Python GC/timer wakeups cut daemon RSS **`59.6 → 14.2 MiB` (`-76.2%`)** and IRQ wakeups `-66.5%+`. | **REVERSED & SHIPPED (Goal 11):** All always-on Duo daemons are now native C++20/C11 (`0` idle Python). |
| **R-07** | **`FEX` CodeCache (`FEX_MULTIBLOCK` / Disk CodeCache)** | Early `FEX` disk CodeCache testing under `39-bit VA` (`FEX 2608` / `2611.1`) caused address-layout invalidation and regression. | Under `CONFIG_ARM64_VA_BITS=48` (`7.2.11-nf-va48`), 48-bit VA eliminates FEX memory-map collisions; worth a fresh A/B on `7.2.11-nf-va48` once booted. | **RE-OPENED POST-`VA48`:** Keep disabled until paired `VA_BITS=48` A/B proves faster cold boot & zero crashes. |
| **R-08** | **`jemalloc` / `mimalloc` Global `LD_PRELOAD`** | Tested in Stage 1 and rejected globally because `MALLOC_ARENA_MAX=2` gave cleaner wins without breaking Wine/FEX/Chromium custom allocators. | `glibc` with `MALLOC_ARENA_MAX=2` avoids allocator double-wrapping (`PartitionAlloc`, `Wine HeapAlloc`, `FEX jemalloc`) and has zero ABI/crash risk. | **STAY REJECTED GLOBALLY:** Keep `MALLOC_ARENA_MAX=2`; only ever consider per-app if profiled. |
| **R-09** | **Global `MESA_VK_ENABLE_SUBMIT_THREAD=true`** | Early emulator scripts (`duoretroid`, `PPSSPPSDL`, `azahar`, non-DXVK `duosteam-run`) defaulted to `true` assuming Turnip needed an extra thread. | Stage 1A A/B proved `false` gained `+59.8%` 1% low on DXVK by eliminating the redundant double queue hop, and `Mesa 26.3.1` + `60-duo-gpu.conf` standardized on `false`. | **REVERSED & ALIGNED (Audit):** All launchers & `duoretroid` now default to `false` (still per-app overrideable). |
| **R-10** | **Linux `BFQ` / `mq-deadline` I/O Scheduler on eMMC `mmcblk1`** | Desktop Linux tuning guides often recommend `bfq` or `mq-deadline`. | SM6125 eMMC uses `sdhci_msm` HS400ES with hardware Command Queue Engine (`CQE`); `none` + `read_ahead_kb=256` (`60-duo-perf.rules`) avoids double-queuing overhead (`294 MB/s` direct read). | **CONFIRMED KEEP `none`:** Verified `60-duo-perf.rules` retains `scheduler=none` while fixing its stale `polling_interval=50 → 10`. |
| **R-11** | **Aggressive `Discover` Notifier & `kaccess` Removal vs Autostart Gating** | Left "on the table" in early `PERFORMANCE.md` (`31 MiB` + `27 MiB` = `58 MiB` PSS) for fear of breaking user updates/shortcuts. | `org.kde.discover.notifier.desktop` AND `kaccess.desktop` (`Hidden=true`) are now cleanly gated in `overlay/etc/xdg/autostart/` + `out/device-config/autostart/` and wired into `apply-global-defaults.sh` (OSK does not need StickyKeys/SlowKeys; 1-line reversible; reclaims `~58 MiB` total PSS). | **SHIPPED (`kaccess.desktop` + `apply-global-defaults.sh`):** Full `~58 MiB` PSS reclaim (`31 + 27 MiB`). |

---

## 4. Chronological Experiment & A/B Decision Log

Every major performance experiment is recorded below with exact commit SHA, hypothesis, measured BEFORE → AFTER numbers, Keep/Reject/Queued verdict, and exact rollback path:

| Exp ID | Date | Commit SHA | Hypothesis | Exact BEFORE → AFTER Result | Verdict | Rollback Path |
|---|---|---|---|---|---|---|
| **EXP-01** | 2026-11-27 | Goals 4–8 | Sync `DP-1` pixel clock (`84848 kHz`), enable DPU SmartDMA cursor (`0083`), bring up `qnoc-sm6125` + `BIMC` floor (`0087`) | `131.2 µHz` dual-display lock (`0` underruns), `10.6×` active DRAM BW, `512×512` HW cursor | **KEEP** | Revert kernel patches `0082`–`0087` |
| **EXP-02** | 2026-11-29 | Goals 11–13 | Rewrite 5 Python daemons in C++20, eliminate `InputPlumber` idle poll, pin daemons to A53 `0–3`, silent `0 RPM` fan curve | Daemons `59.6 → 14.2 MiB` (`-76.2%`), `InputPlumber` `4.4% → 0.00%`, boot `17.96 → 2.98 s` (`6.04×`), `0 RPM` idle | **KEEP** | Re-enable Python services / stock InputPlumber |
| **EXP-03** | 2026-12-01 | `808457b`–`34d4dae` | Ship 14 SM6125 retro emulation architectures (HW CRC32 dirty `DP-1`, 3-pass PGO+LTO `melonDS`, pre-rotated direct scanout, GMEM tile-local OIT, asym FBO, Azahar DRS) | Azahar `26 → 59.9 FPS` (`+128%`, `99.7%` skip); Dreamcast OIT `2.02×` + `0.0%` KWin GPU; PPSSPP `3×` `2.19×` (`-57.7%` GPU, `0 RPM`); `melonDS` `+45–63%` 3D | **KEEP** | Per-feature env toggles (`DUO_*=0`) or stock Flatpak/AppImage backups |
| **EXP-04** | 2026-12-02 | `1b20f8f` | Translation-layer umbrella: Wine `11.16` `/dev/ntsync`, RAII NightLight inhibit, PM QoS `50 µs`, `MESA_VK_ENABLE_SUBMIT_THREAD=false`, DXVK 3-frame pipeline, `MALLOC_ARENA_MAX=2`, FEX `VectorTSO`/`MemcpySetTSO=0` | `3DMark Ice Storm` `8,755 → 10,098` (`+15.3%`, Physics `+27.6%`); FF6 Title `6.52 → 59.4 FPS` (`9.1×`), Narshe `1.90 → 40.8 FPS` (`21.5×`) | **KEEP** | Override via `duosteam-run --env` or revert `1b20f8f` |
| **EXP-05** | 2026-12-02 | `1b20f8f` *(tested)* | Evaluate `mTHP 64 KB`, `FEX CodeCache`, `FEX-2611.1`, static 1-core pinning, global `jemalloc`, Godot 4 `forward_plus` | Regressed frame times, caused allocator/cache crashes, or failed compute shaders on A610 | **REJECT** | Never shipped (documented in `ARCHITECTURE_PHILOSOPHY.md`) |
| **EXP-06** | 2026-12-03 | `4c5b066` | Expand Tier 1 native ARM64 runtimes to 6 engines + CrossCode Wayland Ozone (`--ozone-platform=wayland`) | CrossCode `46.20 → 59.71 FPS` (`-84%` KWin GPU, `P50/P95/P99 = 16.7/16.8/16.8 ms`); Brotato `60 FPS @ 0 RPM`; Mono/FNA `59.85 FPS` (`28.2 MiB` PSS) | **KEEP** | `DUOSTEAM_NWJS_OZONE=x11` or `--runtime wine` |
| **EXP-07** | 2026-12-04 | `fbc8d50` | Promote proven GPU/Vulkan/allocator/`drirc`/FEX defaults OS-wide (`60-duo-gpu.conf`, `duo-gpu.sh`, `/etc/drirc`, `/etc/fex-emu/Config.json`) | Inherited cleanly across systemd sessions, shells, and all apps with zero stderr warnings | **KEEP** | Remove `/etc/environment.d/60-duo-gpu.conf`, `/etc/profile.d/duo-gpu.sh`, `/etc/drirc` |
| **EXP-08** | 2026-12-04 | `dcf8df2` | Calibrate `Balanced` to `15–18 W` Quiet-First (`1804/HW_MAX`, `PWM ≤ 80`, `74 °C` CPU-first Soft-DVFS), add `uclamp_min` (`384/512`) & `10 ms` GPU `devfreq` udev | Paired with `Mesa 26.3.1`: `duobench` Balanced `10.77 → 14.13 FPS` (`+31.2%`, `+14.0%` vs Old Max); 60 s soak `PWM 51–52`, `-38.29 dBA-FS`, zero whine | **KEEP** | Switch profile via Plasma Battery widget / `duo-power-profile set quiet` |
| **EXP-09** | 2026-12-04 | `a62e0af`, `cfa29d4` | Upgrade `/opt/mesa-a610` `25.0.7 → 26.3.1` (35-reg A610 patch + `0002` `multiViewport` DXVK fix + 26.3 `/etc/drirc`) | `vkpeak` `copy-d2d` **`3.96×`**, `fp32-vec4` **`+31.8%`**, `fp32-scalar` **`60.54/60.80 GFLOPS`** (`99.6%`), `335 GIOPS` DP4A; `vkmark` **`333 → 475`** (`+42.6%`); `3DMark` **`11,388 → 12,561`** (`Graphics 13,009 → 14,637`, `+12.5%`); `0` GPU faults | **KEEP** | `toolkit/cross/deploy-mesa-a610.sh --rollback` (restores `/opt/mesa-a610.bak-prev` `25.0.7`) |
| **EXP-10** | 2026-12-04 | `0742d51` | Ship global `THP=madvise` + `MGLRU` (`99-duo-mm-perf.conf`), `drm/msm` `0096` submit-boost, and zero-idle-CPU Global Fullscreen NightLight Guard | `99-duo-mm-perf.conf` & NightLight Guard live verified (`0` idle procs, auto-inhibit/uninhibit on fullscreen); `0096` built into `7.2.11-nf-va48` | **KEEP** (`0096` boot queued) | Disable KWin script in `kwinrc`; remove `99-duo-mm-perf.conf` |
| **EXP-11** | 2026-12-04 | `df0d5fe` | Kernel `7.2.11-nf-va48` (`VA_BITS=48`) + `0095` Adreno 610 `980 / 1050 MHz` OPPs & lower-OPP DDR BW boost (`600→1555`, `745→1804 MHz`) | Built & `dtc`-verified (3 step-test DTBs: `950`/`980`/`1050 MHz`, `duo-fan` dynamic cooling states unit-tested) | **QUEUED (Live Step-Test)** | Restore `/mnt/boot/KERNEL.7.2.11-nf.bak` & `dtb.950mhz.bak` |
| **EXP-12** | 2026-12-04 | `cda5448` | Close all cross-app env/config silos (`duosteam-run`, `duoretroid`, `PPSSPPSDL`, `azahar`, `duo-gpu-devfreq.conf`, `60-duo-perf.rules`) & add runtime `FD_DEV_FEATURES` prober | 0 conflicting overrides across all 9 DuoStack apps & system configs; `duoretroid` + `duoretroid-selftest` ARM64 clean (0 warnings); 12 Mesa 26.3.1 `FD610` props verified | **KEEP** (Probe Queued) | `git revert` or per-app env override |
| **EXP-13** | 2026-12-04 | `57448f6` | Ship merged-`/usr` safe `install-va48-kernel.sh` + repacked `usr/lib/modules/` tarball, `schedutil` `rate_limit_us=500` (verified in 7.2.11 `cpufreq_schedutil.c`), `kaccess.desktop` (`-27 MiB` PSS, `R-11`), Battery Widget live charger-headroom pill (`N-04`), Tier 1 RPG Maker MV/MZ native NW.js detection (`O-08`), and Mesa 26.3.1 `tu_autotune` + DXVK GPL A/B prober (`V-05`, `O-11`/`R-04`) | Live-deployed to `10.55.0.1` + removed stale `/etc/tmpfiles.d/mglru.conf` (`0` duplicate tmpfiles boot warnings; `schedutil/rate_limit_us=500`, `gpu_poll=10`, `DUORETROID_SELFTEST_PASS`, `PASS=23 WARN=0 FAIL=0`) | **KEEP** | `install-va48-kernel.sh --rollback`; remove `kaccess.desktop` / `rate_limit_us` lines |
| **EXP-14** | 2026-12-04 | *(live-probes-mesa263)* | Run full 12-feature Adreno 610 `FD_DEV_FEATURES` silicon prober + Mesa 26.3.1 `tu_autotune` (`V-05`) & DXVK GPL (`O-11`/`R-04`) A/B; bake fault-free visually verified wins into `/opt/mesa-a610` (`0001` + `0003` CS wave-cntl quirk) & `/etc/drirc` (`tu_autotune_algorithm="bandwidth"`) | **Baked zero-override live results (`0` faults across all 5 suites, pixel-clean PNGs):** `vkpeak` FP16 **`0 → 107.22/115.58 GFLOPS`**, INT16 **`0 → 56.74/59.24 GIOPS`**, `copy-d2d 4.67 GB/s`; `vkmark` **`475 → 533 (+12.2%)`**; `glmark2` on-screen phong **`95 → 136 FPS (+43.2%)`**; `duobench_d3d11_x64` **`14.11 → 25.34 FPS (+79.6%)`**; `3DMark` Graphics **`14,338 → 15,392 (+7.4%, GT2 58.69 → 64.88 +10.5%)`**. `tu_autotune`: `bandwidth` **`14,819 (+3.5%)`** beat `prefer_sysmem` (`14,324`), `profiled` (`14,757`), `profiled_imm` (`14,610`), `prefer_gmem` (`14,023`), `bandwidth+big_gmem` (`14,658`). `DXVK GPL=True`: `NON-BLACK` (`0` faults) but regressed `-2.7%` `duobench` / `-9.8%` `3DMark` -> kept `False`. | **KEEP** | `toolkit/cross/deploy-mesa-a610.sh --rollback` or remove `tu_autotune_algorithm` in `/etc/drirc` |

---

## 4b. Live Silicon Probe Data (`EXP-14` on `10.55.0.1`, `7.2.11-nf #12`, `950 MHz`)

### A. 12-Feature Adreno 610 `FD_DEV_FEATURES` Runtime Silicon Probe (`probe-a610-hw-features.sh`)

| Candidate (`FD_DEV_FEATURES`) | `vkpeak` Status | Faults | `fp32-s / v4` (GFLOPS) | `fp16-s / v4` (GFLOPS) | `int8-dp` (GIOPS) | `copy-d2d` (GB/s) | `vkmark` (2-scene / 5-scene) | `duobench` FPS | `glmark2` (off / on-phong) | Verdict |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| **baseline (stock FD610)** | `PASS` | `0` | `60.55 / 59.25` | `0.00 / 0.00` | `335.00` | `4.46` | `449` / `522` | `14.11` | `352` / `95` | Baseline |
| **`storage_16bit=true`** | `PASS` | `0` | `60.54 / 59.24` | **`107.21 / 115.56`** | `335.00` | `4.46` | `449` / `537` | `14.11` | `353` / `96` | **BAKED (`0001`) — Unlocks native FP16 & INT16 (`56.7/59.2 GIOPS`)** |
| **`supports_double_threadsize=true`** | `PASS` | `0` | `60.53 / 59.24` | `0.00 / 0.00` | `334.97` | `4.47` | **`461` / `541`** | **`25.35` (`+79.7%`)** | **`391` / `122` (`+28.4%`)** | **BAKED (`0001`+`0003`) — `3DMark Gfx 14,338 → 15,377 (+7.2%)`, pixel-clean** |
| `has_fs_tex_prefetch=true` | `PASS` | `0` | `60.54 / 59.24` | `0.00 / 0.00` | `335.03` | `4.52` | `448` / `538` | `14.11` | `358` / — | Neutral on 3D/DXVK — not baked |
| `has_gmem_fast_clear=true` | `PASS` | `0` | `60.55 / 59.25` | `0.00 / 0.00` | `334.99` | `4.43` | `451` / `535` | `14.11` | `358` / — | Neutral on 3D/DXVK — not baked |
| `has_lrz_dir_tracking=true` | `PASS` | `0` | `60.54 / 59.24` | `0.00 / 0.00` | `335.00` | `4.48` | `454` / `538` | `14.11` | `359` / — | Gen3+ feature, neutral on A610 — not baked |
| `enable_lrz_fast_clear=true` | `PASS` | `0` | `60.54 / 59.24` | `0.00 / 0.00` | `335.00` | `4.50` | `454` / `540` | `14.11` | `360` / — | Gen3+ feature, neutral on A610 — not baked |
| `has_lrz_feedback=true` | `PASS` | `0` | `60.55 / 59.25` | `0.00 / 0.00` | `334.99` | `4.50` | `450` / `535` | `14.11` | `357` / — | Gen3+ feature, neutral on A610 — not baked |
| `has_early_preamble=true` | `PASS` | `0` | `60.54 / 59.24` | `0.00 / 0.00` | `335.00` | `4.45` | `450` / — | — | — | Gen3+ feature, neutral on A610 — not baked |
| `has_scalar_alu=true` | `PASS` | `0` | `60.54 / 59.24` | `0.00 / 0.00` | `334.99` | `4.45` | `450` / — | — | — | Gen3+ feature, neutral on A610 — not baked |
| `has_dp2acc=true` | `PASS` | `0` | `60.54 / 59.24` | `0.00 / 0.00` | `335.00` | `4.50` | `448` / — | — | — | Gen3+ feature, neutral on A610 — not baked |
| `has_z24uint_s8uint=true` | `PASS` | `0` | `60.54 / 59.23` | `0.00 / 0.00` | `335.00` | `4.42` | `450` / — | — | — | Gen2+ feature, neutral on A610 — not baked |
| `has_dp4acc=true` | `PASS` | `0` | `60.54 / 59.24` | `0.00 / 0.00` | `334.99` | `4.44` | `449` / — | — | — | Gen4 feature, neutral on A610 — not baked |
| *raw `storage_16bit` + `supports_double_threadsize` (unpatched)* | `FAIL` | `+2` | — | — | — | — | — | — | — | **`a6xx_irq status 00E41005`** — root-caused to A610 CS `SP_PS_WAVE_CNTL` quirk; **100% cured by `0003`!** |

> **Root-Cause Discovery (`0003-freedreno-a610-cs-wave-cntl-quirk-26.3.1.patch`):** Upstream Mesa overloaded `!info->props.supports_double_threadsize` as the guard for A610's compute hardware quirk (`SP_CS_CNTL_0` & `SP_CS_WGE_CNTL` must stay `THREAD128` while `SP_PS_WAVE_CNTL` supplies compute wave size). Separating this into an explicit `cs_threadsize_via_ps_wave_cntl = True` property preserves 100% stock A610 compute stability (unlocking `107.22 / 115.58 GFLOPS` FP16 + `56.74 / 59.24 GIOPS` INT16 with **0 faults**) while enabling native `THREAD128` (`double_threadsize`) on A610 fragment shaders (**`+79.6%` `duobench`**, **`+43.2%` `glmark2` phong**, **`+12.2%` `vkmark`**, **`+7.4%` `3DMark` Graphics**).

### B. Mesa `26.3.1` `TU_AUTOTUNE_ALGO` (`V-05`) & `DXVK GPL` (`O-11 / R-04`) A/B Matrix (`probe-mesa263-tuning.sh`)

| Mode / Knob | `duobench` FPS (Delta) | `3DMark` Gfx Score (Delta) | `GT1 / GT2` FPS | Faults | Frame Capture | Verdict |
|---|---:|---:|---|---:|---|---|
| `TU_AUTOTUNE_ALGO=prefer_sysmem` *(DXVK default)* | `14.06` (`0.0%`) | `14,324` (`0.0%`) | `66.05 / 58.92` | `0` | `NON-BLACK(Y=87.4,99.1%)` | Baseline |
| **`TU_AUTOTUNE_ALGO=bandwidth`** | **`14.06`** (`0.0%`) | **`14,819` (`+3.5%`)** | **`69.34 / 60.17`** | **`0`** | **`NON-BLACK(Y=88.2,99.3%)`** | **WINNER — Promoted to `/etc/drirc`!** |
| `TU_AUTOTUNE_ALGO=profiled` | `14.07` (`+0.1%`) | `14,757` (`+3.0%`) | `69.27 / 59.75` | `0` | `NON-BLACK(Y=87.4,99.1%)` | Runner-up |
| `TU_AUTOTUNE_ALGO=profiled_imm` | `14.06` (`0.0%`) | `14,610` (`+2.0%`) | `68.11 / 59.52` | `0` | `NON-BLACK(Y=87.5,99.0%)` | Pass |
| `TU_AUTOTUNE_ALGO=bandwidth` + `big_gmem` | `14.06` (`0.0%`) | `14,658` (`+2.3%`) | `68.08 / 59.91` | `0` | `NON-BLACK(Y=87.8,99.2%)` | Slower than clean `bandwidth` |
| `TU_AUTOTUNE_ALGO=prefer_gmem` | `14.07` (`+0.1%`) | `14,023` (`-2.1%`) | `65.02 / 57.40` | `0` | `NON-BLACK(Y=87.4,99.1%)` | Regresses |
| `dxvk.enableGraphicsPipelineLibrary = False` | `14.06` (baseline) | `14,326` (baseline) | `66.24 / 58.78` | `0` | `NON-BLACK(Y=87.2,99.0%)` | **KEEP `False`** |
| `dxvk.enableGraphicsPipelineLibrary = True` | `13.68` (`-2.7%`) | `12,922` (`-9.8%`) | `60.69 / 52.30` | `0` | `NON-BLACK(Y=87.4,98.7%)` | Visually fixed, but `-9.8%` regression — rejected |

---

## 5. Reproducing & Running Next Queued Experiments

1. **Deploy all OS-wide defaults & verify locally (zero-risk offline gate):**
   ```bash
   toolkit/apply-global-defaults.sh --validate-only
   toolkit/apply-global-defaults.sh                 # deploys to duo@10.55.0.1
   ```
2. **Deploy or roll back `/opt/mesa-a610` (`Mesa 26.3.1` ↔ `25.0.7`):**
   ```bash
   toolkit/cross/deploy-mesa-a610.sh --validate-only
   toolkit/cross/deploy-mesa-a610.sh                # atomic swap preserving /opt/mesa-a610.bak-prev
   toolkit/cross/deploy-mesa-a610.sh --rollback     # instant rollback to Mesa 25.0.7
   ```
3. **Run the Safe Adreno 610 `FD_DEV_FEATURES` & Mesa 26.3.1 `tu_autotune` / DXVK GPL Probers on `10.55.0.1`:**
   ```bash
   toolkit/gaming/probe-a610-hw-features.sh --list  # verify all 12 Mesa 26.3.1 FD610 props
   toolkit/gaming/probe-a610-hw-features.sh         # writes report to /home/duo/.cache/s665-bench/a610_hw_feature_probe.txt
   toolkit/gaming/probe-mesa263-tuning.sh --list    # verify Mesa 26.3.1 TU_AUTOTUNE_ALGO & DXVK GPL modes
   toolkit/gaming/probe-mesa263-tuning.sh           # writes report to /home/duo/.cache/s665-bench/mesa263_tuning_probe.txt
   ```
4. **Install or roll back the `7.2.11-nf-va48` kernel safely (merged-`/usr` protected, zero `kexec`):**
   ```bash
   toolkit/kernel/install-va48-kernel.sh --validate-only
   toolkit/kernel/install-va48-kernel.sh --stage 950 # safe 950 -> 980 -> 1050 step-test; reboot via sudo reboot
   toolkit/kernel/install-va48-kernel.sh --rollback  # restore KERNEL.7.2.11-nf.bak + 950 MHz DTB
   ```
5. **Always finish every live experiment with the 23-check Hardware Health Gate:**
   ```bash
   toolkit/duo-health-check.sh                      # must report PASS=23 WARN=0 FAIL=0
   ```
