# Phase A — Modern 2016–2026 GPU / UMA / Hardware Image Reconstruction & Global Scheduling Matrix (`SM6125`)

**Device:** Retroid Pocket Duo Lite (`10.55.0.1`) — Qualcomm SM6125 (`4× Cortex-A73 @ 2016 MHz + 4× Cortex-A53 @ 1804 MHz`, Adreno 610 `@ 950 MHz`: `60.51 GFLOPS` FP32 `99.5%` ceiling / **`115.47 GFLOPS` FP16** `2×`-rate ALU measured `vkpeak`, `128 KiB` on-chip GMEM, hardware UBWC, **hardware SDE/DPU QSEED3 upscaler**, `12.14–12.33 GB/s` shared LPDDR4X-1804 UMA bus).  
**OS / Stack:** DuoLinux Debian 13 (`trixie`), Lean `K1` kernel `7.2.11-nf-va48-a73-p2`, Clang IR PGO + ThinLTO **`Mesa 26.3.1` Turnip** (`0001..0007`), Clang 19.1.7 ThinLTO **`Dolphin 2503`** (`03` + `04`), unified **`libduo_sched.so`**, `duo-gamemode-ctl` (`P1-C` IRQ A53 isolation), **Balanced Mode (`PWM ≤ 80`)** — see matched `fd48507` **Balanced vs. Max Performance** pairs in [`docs/PERFORMANCE.md`](../PERFORMANCE.md#balanced-pwm--80-vs-max-performance-2016950-mhz-master-scorecard-fd48507--2026-12-10).  
**Date (UTC):** `2026-12-09`  
**Methodology:** Strict zero-title-screen real gameplay + official 3DMark Ice Storm Choros IPC runs under matched thermal start windows (`±2 °C`), zero-overhead Vulkan `vkQueuePresentKHR` frametime logging (`libduo_vk_ft.so`), DRM `fdinfo` per-process GPU% (App & KWin), DRM `plane-0` scanout verification, live `spectacle` Wayland Visual QA on every candidate (rejecting any visual corruption, ghosting, or haloing regardless of FPS), and `5/5` cold-launch stability + cross-system regression gates.

---

## 1. Executive Summary — Combined Phase A Breakthrough (`Before → After`)

| Workload / Real Gameplay Preset | Baseline (`Pre-Phase A`, Balanced `PWM ≤ 80`) | **Phase A Combined (Verified Production Stack)** | Delta & Visual QA |
|---|---|---|---|
| **3DMark Ice Storm** (`1280×720`, 2 consecutive matched runs) | **Overall `15,786`** · Gfx `17,010` (`GT1 72.63`, `GT2 75.34`) · Phys `12,611` (`40.04`) · wall `131.27 s` | **Run 1: `17,281` / Run 2: `17,290` (Mean `17,285.5`)** · **Gfx `19,348 / 19,335` (`19,341.5`)** · **`GT1 84.97 / 84.90`** · **`GT2 83.29 / 83.26`** · Phys `12,578 / 12,621` (`12,599.5`) · wall `127.69 s` · `PWM max 79` · `0` faults | **`+1,499.5` Overall (`+9.50%`)**, **`+2,331.5` Gfx (`+13.71%`)**, **`GT1 +17.0%`**, **`GT2 +10.6%`**, **GT1 & GT2 Visual QA PASS** |
| **GameCube — *Wind Waker* Full `2×` HD** (`--hd2x`, `1280×1056` EFB) | `18.53 avg / 18.60 med / 14.25 1% low` · `p50 53.77 ms` · `p99 67.97 ms` · `SD 1.80 ms` · `91.43%` GPU (🔴 Partial) | **`26.02 avg / 26.09 med / 24.38 1% low`** · **`p50 38.33 ms`** · **`p99 40.29 ms`** · **`SD 0.50 ms`** · `89.53%` GPU · `62.8 °C` · `PWM 47` · `XR24` QSEED3 `1280×720` (**🟡 Playable!**) | **`+40.4%` avg**, **`+71.1%` 1% low**, **`-27.7 ms` p99**, **`-72.2%` SD**, **Visual QA PASS** |
| **GameCube — *Wind Waker* `1.5×` HD QSEED3+RCAS** (`--hd15`, `960×792` → `1408×792` QSEED3 + FP16 RCAS) | *(Not possible at locked 30 FPS pre-Phase A)* | **LOCKED `29.89 avg / 29.92 med / 28.02 1% low`** · `p50 33.42 ms` · `p99 34.78 ms` · `SD 0.53 ms` · **`65.73% @ 931 MHz` GPU (`34.3%` headroom!)** · `63.5 °C` · `PWM 47` (**🟢 Locked HD!**) | **New 🟢 Locked HD preset!** Razor-sharp, zero ghosting/haloing, **Visual QA PASS** |
| **GameCube — *Wind Waker* `1×` Native** (zero-override default) | `29.91 avg / 29.90 med / 23.35 1% low` · `46.44% @ 843 MHz` GPU | **LOCKED `29.89 avg / 29.92 med / 27.45 1% low`** · `SD 0.59 ms` · **`36.66% @ 794 MHz` GPU (`0.00%` KWin)** · `63.2 °C` · `PWM 44` | **`-21.1%` rel GPU (`-25.6%` norm cycles)**, **`+17.6%` 1% low**, **Visual QA PASS** |
| **GameCube — *Twilight Princess* Full `2×` HD** (`--hd2x`, `1280×1056` EFB) | *(Sub-30 FPS pre-Phase A; only `1×` locked)* | **LOCKED `29.87 avg / 29.90 med / 24.98 1% low`** · `p50 33.45 ms` · `p99 34.85 ms` · `SD 1.34 ms` · `99.58%` GPU · `64.1 °C` · `PWM 55` (**🟢 Locked `2×` HD!**) | **Full `2×` HD LOCKED at 30 FPS (`99.6%`)**, **Visual QA PASS** |
| **GameCube — *Twilight Princess* `1.5×` HD QSEED3+RCAS** (`--hd15`) | *(New HD preset)* | **LOCKED `29.93 avg / 29.91 med / 23.02 1% low`** · `p50 33.43 ms` · **`66.89%` GPU (`33.1%` headroom!)** · `63.8 °C` · `PWM 55` (**🟢 Locked HD!**) | **`33.1%` GPU headroom in HD**, **Visual QA PASS** |
| **GameCube — *Twilight Princess* `1×` Native** (zero-override) | `29.92 avg / 29.92 med` · `48.8–52.5%` GPU | **LOCKED `29.93 avg / 29.92 med / 23.04 1% low`** · **`39.04%` GPU (`0.00%` KWin)** · `59.3 °C` · `PWM 34` | **`-22%` rel GPU saved**, whisper-quiet `PWM 34`, **Visual QA PASS** |
| **Wii — *Fire Emblem: Radiant Dawn* `1×`** (zero-override default) | `58.80 avg / 58.97 med / 49.99 1% low` · `SD 0.96 ms` · **`99.75% @ 950 MHz` GPU** (🔵 Near-Locked) | **LOCKED `59.78 avg / 59.89 med / 53.17 1% low`** · `p50 16.70 ms` · `p99 18.22 ms` · **`SD 0.54 ms`** · **`70.54% @ 950 MHz` GPU** · `XR24` QSEED3 `960×540` + RCAS (**🟢 Locked!**) | **`-29.21%` absolute GPU saved**, **`-43.8%` SD**, promoted **🔵 Near-Locked → 🟢 Locked**, **Visual QA PASS** |
| **Dolphin Stability Gate** | `5/5` cold launches | **`5/5` Cold-Launch Crash-Free PASS** (`3×` GC `--hd15` + `2×` Wii default, `0` faults, `refcount=0`) | **100% PASS** |
| **Cross-System Regression & Visual QA Gates** | `duobench_cpu_x64`, FF6, Slay the Spire, PS2 *Dark Cloud* | **`duobench_cpu_x64` bit-exact (`chk=a341c1f8_630eeb08_1089.728`)** · **FF6 `59.24 med` PASS** · **Slay the Spire `59.75 med` PASS** · **PS2 *Dark Cloud* `1×` `59.70 avg / 59.82 med`, `0.00%` KWin PASS** | **Zero regression across all subsystems (`0` GPU/SMMU faults)** |

---

## 2. Live Silicon & Engine Autopsy (`P1..P4`)

Instrumented on `10.55.0.1` via zero-overhead `LD_PRELOAD` Vulkan counter shim (`libduo_vk_ft.so`) + DRM `fdinfo` + `/proc` + `sysfs`:

1. **GameCube *Wind Waker* `2×` HD (`12.0` render passes/frame, `424.6` draws/frame, `4.0` `vkQueueSubmit`/frame, `3.0` `vkCmdCopyImageToBuffer` EFB2RAM readbacks = `117,248 px/frame`):**
   - **Fragment ALU bottleneck:** Dolphin generates 32-bit `int4` multi-stage TEV combiners across `1.35M` pixels (`1280×1056`) running at Adreno 610's half-rate FP32/INT32 ALU (`60.51 GFLOPS` `vkpeak`) instead of native `2×`-rate FP16 (`115.47 GFLOPS` `vkpeak`, half register footprint, higher wave occupancy).
   - **Scanout & present BW:** Full `1920×1080` GPU present blit consumes shared `12.21 GB/s` LPDDR4X UMA bandwidth despite SM6125's fixed-function SDE/DPU **QSEED3** hardware upscaler sitting idle on `plane-0`.
   - **Submission bubble:** `8.6%` GPU idle bubble from synchronous EFB2RAM readbacks and inline Vulkan submission on Dolphin's single `Video thread`.
2. **Wii *Fire Emblem: Radiant Dawn* `1×` (`11.0` render passes/frame, `267.5` draws/frame, `1.0` submit/frame, `0` readbacks):**
   - **`99.75–99.94%` pure fragment-ALU GPU-bound** at `950 MHz` — an ideal workload for native FP16 TEV + hardware QSEED3 present offload.
3. **3DMark Ice Storm (DXVK D3D9 → Vulkan on Mesa 26.3.1 Turnip):**
   - DXVK emits SPIR-V `float` without `RelaxedPrecision`, leaving Adreno 610's `115.47 GFLOPS` `2×`-rate FP16 ALU completely idle in fragment shaders, and defaults to Mesa's static `bandwidth` autotuner instead of hardware GPU-timestamp `profiled` GMEM/sysmem selection.
4. **OS / IRQ Topology:**
   - `/sys/fs/cgroup/system.slice/cpuset.cpus` was already `0-3`, but **31+ routable non-GPU GICv3 hardware IRQs** defaulted to `0-7` on boot, periodically preempting BIG Cortex-A73 cores (`4-7`).

---

## 3. Individual Single-Variable A/B Results (`P1..P4`) & Honest Rejections

### P1 — Shared UMA Bus Bandwidth & CPU↔GPU Communication (`12.21 GB/s` LPDDR4X + `128 KiB` GMEM)

| ID | Candidate & Mechanism | Dolphin WW `2×` HD (vs `18.53 / 18.60 / 14.25`) | Dolphin Wii FE `1×` (vs `58.80 / 58.97 / 49.99`) | 3DMark Ice Storm (vs `15,786 / 17,010 / 12,611`) | Verdict |
|---|---|---|---|---|---|
| **P1-A** | **Dolphin UMA Zero-Flush Coherent 2× Ring** (`DUO_P1A_UMA_RING=1`, `VKStreamBuffer.cpp` + `VKVertexManager.cpp`: `DEVICE_LOCAL\|HOST_VISIBLE\|HOST_COHERENT`, skip redundant `vmaFlushAllocation`) | `18.43 / 18.48`, **`1% low 15.30 (+7.4%)`**, **`p99 55.50 ms (-12.5 ms)`**, `SD 1.59 ms` | `58.75 / 59.04`, **`1% low 51.06 (+1.07)`** | N/A | **KEPT** (eliminates ring-wrap tail spikes) |
| **P1-B1** | **Transient Depth `STORE_OP_DONT_CARE`** (`ObjectCache.cpp`) | `18.49 / 18.54`, `1% low 15.07` | `58.66 / 58.76` | N/A | **PRUNED** (neutral in `sysmem` — no GMEM resolve to skip) |
| **P1-B2** | **Turnip `TU_DEBUG` GMEM / sysmem / LRZ Matrix** | `noconform`: `14.52 (-21.6%)`; `gmem`: `12.77 (-31.1%)`; `sysmem` (LRZ ON): `18.08 (-2.4%)` | `sysmem,nolrz`: `58.36 (-0.7%)` | Covered by `P2-C1` | **REJECTED** (existing GC `sysmem,nolrz` & Wii `sysmem` optimal) |
| **P1-C** | **OS Non-GPU IRQ A53 Isolation (`duo-gamemode-ctl`)** (pin writable non-GPU GICv3 IRQs to `0-3` during gaming; restore exact `smp_affinity_list` on exit) | `18.58 / 18.62`, **`1% low 15.22 (+6.8%)`**, **`p99 55.01 ms (-13.0 ms)`** | `58.94 / 59.04`, **`1% low 52.14 (+2.15)`** | `15,724`, **`wall 126.45 s (-4.82 s)`** | **KEPT** (global `duo-gamemode-ctl`) |

### P2 — Adreno 610 FP16 (`115.47 GFLOPS` `2×`-Rate) ALU/Occupancy, Software VRS & Mesa Turnip Compiler

| ID | Candidate & Mechanism | Dolphin WW `2×` HD | Dolphin Wii FE `1×` | 3DMark Ice Storm | Visual QA & Verdict |
|---|---|---|---|---|---|
| **P2-A1** | Dolphin Fragment `precision mediump float` + `highp` Depth/Fog Guard | `20.17 / 20.25 / 16.56` (`+8.9%`) | `60.21 / 60.08 / 53.18` | N/A | PASS — **SUPERSEDED by `P2-A2 v2`** (pruned from production patch) |
| **P2-A2 v1** | Dolphin FP16 TEV v1 (global `mediump` leaking into `WriteFog`) | `+35%` | Black-fog corruption (`16777216.0` FP16 overflow to `+inf`) | N/A | **FAIL (Visual QA caught black fog on Wii FE — fixed in v2!)** |
| **P2-A2 v2** | **Dolphin Native Adreno 610 FP16 TEV Combiner Engine** (`DUO_P2A_FP16_TEV=1`, `PixelShaderGen.cpp`: lowers TEV `int4` stages + `sampleTextureF16` to explicit `mediump float4`, keeps `zCoord`/depth/`WriteFog`/UVs/UBOs exact `highp` FP32, split `reg_clamped_c/a`) | **`25.00 / 25.09 / 21.01`** (**`+34.9%` avg, `+47.4%` 1% low**, `p99 -26.3 ms`); WW `1×` GPU `46.44% → 36.11%` | **`59.80 / 59.70 / 54.42`**, **`SD 0.54 ms (-44%)`**, **GPU `99.75% → 78.79% (-21.0%)`** | N/A | **PASS (100% pixel-perfect GC & Wii) — KEPT (FLAGSHIP DOLPHIN WIN!)** |
| **P2-B1** | Software VRS `2×2` Coarse Post-FX (`discard` every other pixel) | `18.16 / 18.41` (`-2.0%`) | — | N/A | **REJECTED & PRUNED** (`discard` disables Early-Z/LRZ; Adreno still launches `2×2` quads) |
| **P2-B2** | `Hacks.EFBScaledCopy=True` vs `False` | `18.43 / 18.47` (`-0.5%`) | — | N/A | **REJECTED** (keep `False` default) |
| **P2-C1** | **Mesa Turnip Hardware-Timestamp Autotune (`TU_AUTOTUNE_ALGO=profiled`)** | `17.78` under `noconform` (`+22.5%` vs `bandwidth`) | — | **Overall `16,029 (+243)`**, **Gfx `17,469 (+459 / +2.70%)`**, **`GT1 77.41 (+6.6%)`** | **PASS — KEPT (GLOBAL DXVK/3DMARK WIN!)** |
| **P2-C2 v2** | **Mesa Turnip Guarded FP16 Fragment ALU Auto-Promotion** (`patches/mesa/0007-spirv-turnip-a610-duo-fp16-fs-guarded-26.3.1.patch`, `DUO_TU_FP16_FS=1` in `vtn_alu.c` + `vtn_glsl450.c` with `load_const` `[1e-4, 512.0]` + `i2f32`/`u2f32` + `frag_coord.z` guards) | `18.72 / 18.78 / 15.53` (`+9.0%` 1% low on stock Dolphin) | — | **Overall `16,877 (+1,091 / +6.91%)`**, **Gfx `18,741 (+1,731 / +10.18%)`**, **`GT1 79.69`**, **`GT2 83.36`** | **PASS (100% pixel-perfect on 3DMark, FF6, Slay the Spire, Dolphin!) — KEPT (FLAGSHIP GLOBAL TURNIP WIN!)** |
| **P2-C3** | Mesa `ir3` `THREAD128 /2` Heuristic + FP16 Derivatives | — | `60.27 med`, `-2.1%` GPU | `15,738` (`-0.3%` neutral) | **REJECTED** (no 3DMark gain, higher register-spill risk) |

### P3 — Hardware-Level & Engine-Native Image Reconstruction (`2×` HD Clarity at Near-`1×` Cost)

| ID | Candidate & Mechanism | Dolphin WW HD | Dolphin Wii FE `1×` | DRM `plane-0` / KWin GPU% | Visual QA & Verdict |
|---|---|---|---|---|---|
| **P3-A1** | **Hardware SDE/DPU QSEED3 Direct Scanout @ Full `2×` HD** (`DUO_P3A_QSEED3=1280x720` via Qt6 `wp_viewport`) | **`19.15 / 19.21` (`+3.3%` free at full `2×` EFB)** | — | `src 720×1280 → crtc 1080×1920`, `XR24 UBWC` | **PASS — KEPT** |
| **P3-A2** | **Fractional `1.5×` (`960×792`) + Hardware QSEED3 (`1408×792`) + `<0.4 ms` FP16 RCAS** | **`29.12 / 29.19 / 22.47` (`+57.2%` even without FP16 TEV!; `29.89` locked @ `65.7%` GPU with FP16 TEV!)** | — | `src 792×1408 → crtc 1080×1920`, `XR24 UBWC` | **PASS (razor-sharp HD, zero ghosting/haloing) — KEPT (FLAGSHIP HD PRESET!)** |
| **P3-A3** | **Fractional `1.333×` (`852×704`) + Hardware QSEED3 (`1280×720`) + FP16 RCAS** | **LOCKED `29.94 / 29.93 / 23.39`**, `76.55%` GPU even without FP16 TEV | — | `src 720×1280 → crtc 1080×1920`, `XR24 UBWC` | **PASS — KEPT (`--hd133`)** |
| **P3-A4** | **Wii `1×` + Hardware QSEED3 (`960×540`) + FP16 RCAS** | — | **LOCKED `60.02 / 59.74 / 53.30`**, **`-5.4%` GPU alone (`-29.2%` combined with FP16 TEV!)** | `src 540×960 → crtc 1080×1920`, `XR24 UBWC` | **PASS (sharper cobblestone/roof texture!) — KEPT** |
| **P3-B** | Engine-Native 50% FP16 Checkerboard Rendering (CBR) | `18.16 / 18.22` (`-2.0%`) | — | `1080×1920` | **FAIL (REJECTED & PRUNED):** darkened sky + checkerboard moire; `discard` breaks Early-Z/LRZ |
| **P3-C** | Engine-Native Halton(2,3) 3D Jitter + FP16 YCoCg Variance-Clamped TAAU (`1.333×`) | `29.83 / 29.96` | — | `1080×1920` | **FAIL (REJECTED & PRUNED):** faint blue silhouette ghosting on Link's idle sway (no per-pixel motion vectors) + sky sharpen ringing |
| **P3-D** | Pure Isolated FP16 AMD FSR 1 (`EASU + RCAS`) @ `1.5×` (`1920×1080` swapchain) | `23.22 / 23.30` (`+25.3%`) | — | `1080×1920` | **PASS — PRUNED / SUPERSEDED by `P3-A2`** (`P3-A2` hardware QSEED3+RCAS is **`+5.90 FPS / +25.4%` faster** at identical `1.5×`!) |

### P4 — Global Heterogeneous Scheduler Unification (`libduo_sched.so`, Asymmetric `uclamp`, Vulkan Submit Thread)

| ID | Candidate & Mechanism | Dolphin WW `2×` HD | Dolphin Wii FE `1×` | 3DMark Ice Storm | Verdict |
|---|---|---|---|---|---|
| **P4-A v2** | **Unified `libduo_sched.so` (`toolkit/perf/duo_sched.c`)** — replaces fragmented `libduo_dolphin_opt.so` + `libduo_ps2_opt.so` + `libduo_winetopo.so`; universal A53 `0-3` audio/IO/shader offload + BIG-core `4-7` anti-collision on emulators + `g_big_pin=0` on Wine (fixed `g_is_wine` init ordering in Stage A2!) + `2 MiB` THP + `1 µs` timerslack + bit-exact `duobench_cpu_x64` (`chk=a341c1f8_630eeb08_1089.728`) | **`18.64 / 18.67`**, **`1% low 15.73 (+10.4%)`**, **`p99 -11.1 ms`**, **`SD -25%`**, **`PWM 35`** | **`59.04 / 59.28`**, **`1% low 51.94 (+1.95)`** | **`15,661`** (matches A-B-A mean `15,658` identically; `17,285.5` combined) | **KEPT (GLOBAL UNIFIED SHIM!)** |
| **P4-B** | Asymmetric `uclamp` (`uclamp_min=1024` hot A73 / `uclamp_max=256` A53 bg) | `18.56`, **`+3.1 °C`**, **`PWM 35 → 62`**, audio CPU `5.1% → 19.5%` | audio CPU `6.8% → 26.1%` | `15,601`, peak **`82.5 °C`** | **REJECTED** (burns thermal budget while starving A53 audio) |
| **P4-C** | **Turnip Vulkan Submit Thread (`MESA_VK_ENABLE_SUBMIT_THREAD=true`)** | **`18.71 / 18.74`**, **`1% low 15.55 (+9.1%)`**, **`p99 -13.2 ms`** | **`59.31 / 59.57`**, **`1% low 51.77`** | `15,700` (`-86 pts`, DXVK already has `dxvk-submit`) | **KEPT (SCOPED TO DOLPHIN ONLY; `false` on DXVK)** |

---

## 4. Production Artifacts Landed in Stage A2

- **Mesa `26.3.1` Turnip Guarded FP16 FS Patch:** [`patches/mesa/0007-spirv-turnip-a610-duo-fp16-fs-guarded-26.3.1.patch`](../../patches/mesa/0007-spirv-turnip-a610-duo-fp16-fs-guarded-26.3.1.patch), wired into [`toolkit/cross/build-mesa-a610.sh`](../../toolkit/cross/build-mesa-a610.sh) and deployed atomically to `/opt/mesa-a610` via `deploy-mesa-a610.sh`.
- **Dolphin Pruned Phase A Patch (Winners Only):** [`toolkit/gaming/patches/04-dolphin-phase-a-fp16-tev-qseed3-uma.patch`](../../toolkit/gaming/patches/04-dolphin-phase-a-fp16-tev-qseed3-uma.patch) (`7` files, `525+ / 75-`; all rejected VRS/CBR/TAAU/FSR1/transient-store/viewporter scaffolding cleanly removed), built with Clang 19.1.7 ThinLTO (`14 MiB` stripped `/opt/dolphin-duo/bin/dolphin-emu`).
- **Unified Scheduler Shim:** [`toolkit/perf/duo_sched.c`](../../toolkit/perf/duo_sched.c) → `/usr/local/lib/libduo_sched.so` (`71 KiB`, `GLIBC <= 2.38`), wired across `dolphin-duo`, `ps2-duo`, `vita3k-duo`, `duosteam-run`, and `duosteam-3dmark-runner` (with graceful fallback to legacy `libduo_*` if absent).
- **OS IRQ A53 Isolation (`P1-C`):** [`toolkit/gaming/duo-gamemode-ctl`](../../toolkit/gaming/duo-gamemode-ctl) pins writable non-GPU GICv3 IRQs to A53 `0-3` on `on` and restores exact saved `smp_affinity_list` masks on `off`.
- **Production Launchers:**
  - [`overlay/usr/local/bin/dolphin-duo`](../../overlay/usr/local/bin/dolphin-duo): enables `DUO_P2A_FP16_TEV=1`, `DUO_P1A_UMA_RING=1`, `MESA_VK_ENABLE_SUBMIT_THREAD=true` (explicitly overriding global `/etc/environment.d/60-duo-gpu.conf`), one-time `.phase_a_fp16_tev_v2` SPIR-V cache migration guard, QSEED3 defaults (`1280×720` on GC `2×` HD, `960×540` + RCAS on Wii `1×`), and `--hd15` / `--hd133` / `--hd2x` / `--native` presets.
  - [`overlay/usr/local/bin/duosteam-run`](../../overlay/usr/local/bin/duosteam-run) & [`toolkit/gaming/duosteam-3dmark-runner.py`](../../toolkit/gaming/duosteam-3dmark-runner.py): enable env-overridable `TU_AUTOTUNE_ALGO=profiled` + guarded `DUO_TU_FP16_FS=1` for DXVK/3DMark/Vulkan titles after passing cross-game Visual QA.

---

## 5. Phase B & Phase C Extrapolation Blueprint (Now Shipped!)

> [!NOTE]
> **Completed (`2026-12-09`–`2026-12-10`):** Both follow-up campaigns below are now shipped and verified in [`phase_b_emulators_fp16_qseed3_matrix.md`](phase_b_emulators_fp16_qseed3_matrix.md) and [`phase_c_global_steam_runtime_matrix.md`](phase_c_global_steam_runtime_matrix.md), with matched **Balanced vs. Max Performance** results in [`docs/PERFORMANCE.md`](../PERFORMANCE.md#balanced-pwm--80-vs-max-performance-2016950-mhz-master-scorecard-fd48507--2026-12-10).

### Phase B — All Emulators (`PS2 ARMSX2`, `3DS Azahar`, `PPSSPP`, `Vita3K`)
1. **PS2 (`ARMSX2 3.0.1`):**
   - **Native FP16 GS Fragment Shader Path (`P2-A2` port):** Port `mediump float4` color/fog/blend arithmetic (keeping `highp` UVs, Z24/Z32 depth, and CLUT indexing exact) into `GS/Renderers/Vulkan/VKShaderCache` / `TFX` fragment shader generator — targets **`+20–35%` GPU headroom** on `2×` HD *Dark Cloud* (`52.2 → ~60 FPS` locked!) and *Dirge of Cerberus* (`43.6 → ~52–58 FPS`!).
   - **Hardware SDE/DPU QSEED3 (`P3-A` port):** Present `1280×720` or `1408×792` Vulkan swapchains with `<0.4 ms` FP16 RCAS via Qt6 `wp_viewport` for zero-GPU-cost HD upscaling.
   - **A/B `MESA_VK_ENABLE_SUBMIT_THREAD=true` (`P4-C`):** Test scoped Turnip submit thread on `ARMSX2` GS thread (just like Dolphin's `Video thread`).
2. **3DS (`Azahar`):**
   - **Native FP16 PICA200 TEV (`P2-A2` port):** 3DS's PICA200 uses a 6-stage fixed-point TEV combiner structurally identical to GameCube/Wii TEV! Lowering PICA200 TEV stages to explicit `mediump` FP16 (with `highp` depth/shadow-map guard) directly targets ***Resident Evil Revelations* `2×` HD** (`20.67 → ~28–30 FPS` locked!).
   - **Dual-Screen QSEED3 + RCAS:** Pair `800×480` (`2×`) or `600×360` (`1.5×`) top-screen `wp_viewport` swapchain with `<0.4 ms` FP16 RCAS.
3. **PSP (`PPSSPP`) & PS Vita (`Vita3K`):**
   - **Guarded `DUO_TU_FP16_FS=1` + `TU_AUTOTUNE_ALGO=profiled` A/B:** Test Mesa's zero-code-change guarded FP16 FS promotion + `profiled` autotune on Vita3K's GXM→SPIR-V fragment shaders (`-15–25%` GPU on `2×` Vita3K!) and PPSSPP `4×` HD.
   - **Hardware QSEED3 + RCAS:** Offer `1.5×`/`2×` fractional swapchains on GPU-heavy Vita3K 3D titles.

### Phase C — Global Steam / DXVK / Windows Gaming (`duosteam-run`)
1. **Expand Guarded `DUO_TU_FP16_FS=1` + `TU_AUTOTUNE_ALGO=profiled` Validation Across GPU-Bound Steam Catalog:**
   - Benchmark GPU-bound Steam titles immediately benefiting from Adreno 610's `115.47 GFLOPS` `2×`-rate FP16 ALU + `profiled` autotune (e.g., ***FINAL FANTASY IX*** currently `98.1%` GPU-bound at `17.16 FPS`, *Cosmic Star Heroine* `45.09 FPS`, *Disgaea PC* `54.45 FPS`, *Hyperdimension Neptunia Re;Birth1*, *Battle Chasers: Nightwar*).
   - Add per-game `"tuFp16Fs": false` opt-out field in `hardware_compat_ledger.json` if any future DX9/DX11 title exhibits FP16 precision sensitivity.
2. **Wayland QSEED3 + Optional `<0.4 ms` FP16 RCAS Post-Pass for DXVK (`540p → 1080p`):**
   - `duosteam-run` already uses `WINE_WAYLAND_RENDER_SCALE=0.5` (`960×540` QSEED3 direct scanout on `plane-0`) for Unity/DXVK titles (`FF6`, `Cat Quest`, `Evoland 2`, `Cosmic Star Heroine`); adding an optional lightweight Vulkan layer or DXVK FP16 RCAS sharpen pass brings Dolphin `P3-A2`-grade crispness to every `540p`/`675p` Steam title at `<0.4 ms` cost.
3. **Global `libduo_sched.so` Expansion:**
   - Extend `libduo_sched.so` to Tier 1 native ARM64 runtimes (`Godot`, `OpenMW`, `GZDoom`, `DevilutionX`) and RetroArch cores (`SwanStation`, `melonDS DS`, `Flycast`) so every gaming workload on DuoLinux shares one zero-poll heterogeneous scheduler & THP engine.
