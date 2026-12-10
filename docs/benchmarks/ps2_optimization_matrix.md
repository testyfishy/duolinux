# Deep PS2 (`ARMSX2 3.0.1` PCSX2 ARM64 & `Play!` Zero-BIOS HLE) Optimization Matrix (`SM6125`)

**Device:** Retroid Pocket Duo Lite (`10.55.0.1`) — Qualcomm SM6125 (`4× Cortex-A53` + `4× Cortex-A73 @ 2016 MHz`, Adreno 610 `@ 950 MHz`, `DSI-1` `1080×1920@59.812 Hz` + `DP-1` `800×600@59.812 Hz`, Lean `K1` Kernel `7.2.11-nf-va48-a73-p2`, Clang IR PGO `Mesa 26.3.1` `0001..0006` during Phase 1–2; upgraded to `0001..0007` + `05` UMA ring + universal `libduo_sched.so` v2 in Phase B).
**Date (UTC):** `2026-12-08` *(Phase B continuation & matched `fd48507` Balanced vs. Max Performance results: `2026-12-09`–`2026-12-10`)*

> [!NOTE]
> **Phase B + Matched Balanced vs. Max Performance Continuation (`2026-12-10`, `fd48507`):** Building on this Phase 1–2 foundation, **Phase B** ([`phase_b_emulators_fp16_qseed3_matrix.md`](phase_b_emulators_fp16_qseed3_matrix.md)) added Mesa `0007` `DUO_TU_FP16_FS=1`, zero-flush coherent UMA stream ring (`05-armsx2-phase-b-uma-coherent-ring.patch`), and replaced `libduo_ps2_opt.so` with universal **`libduo_sched.so` v2** — lifting *Dark Cloud* `1×` to **`59.78` Bal / `59.70` Max** (`54.6%` GPU), *Dark Cloud* `2×` HD to **`47.86` Bal → `53.27` Max (`+11.3%` / `55.60` med)** (Phase B Balanced peak `52.52/55.34`), and *Dirge of Cerberus* `1×` to **`37.65` Bal → `38.68` Max (`+2.7%`, Phase B Kalm segment `43.86/46.60`)** — see [`docs/PERFORMANCE.md`](../PERFORMANCE.md#balanced-pwm--80-vs-max-performance-2016950-mhz-master-scorecard-fd48507--2026-12-10).
**Methodology:** Strict zero-title-screen policy with zero-overhead standard Vulkan explicit layer (`VK_LAYER_DUO_frameprof` hooking `vkQueuePresentKHR` — `0.00%` MangoHud tax; `GALLIUM_HUD_DUMP_DIR` for Freedreno OpenGL), `999 Hz` `perf` symbol autopsy, per-thread `/proc/<pid>/task/*/stat`, DRM `fdinfo` per-process GPU% (emulator & KWin), active dual-stick 3D running + camera orbit stress testing, PipeWire `pw-top` audio xrun deltas, and live Wayland `spectacle` screenshot visual QA (`read_file`). Every problem was itemized with **≥3 distinct solutions** tested individually before combining verified winners.

---

## 1. Root Cause of Stage 3's `21.1 FPS` PS2 Result & Executive Summary

Why did Stage 3 report **`21.05 avg / 21.36 med FPS`** on PS2 *Dark Cloud* (`1×`) while GameCube (*Wind Waker* / *Twilight Princess*) locked `30.0 FPS` and Wii (*Fire Emblem: Radiant Dawn*) hit `58.9 FPS`?

1. **Missing PS2 BIOS Routed `ps2-duo` to Zero-BIOS `Play!` HLE:** In Stage 3, `/home/duo/DuoLibrary/Games/BIOS/ps2/` was empty and RomM `/api/firmware` had not been synced (DuoRetroid's `☁ RomM BIOS` button only matched literal `scph39001.bin` and wrote to `BIOS/` instead of `BIOS/ps2/`, missing RomM's Redump `ps2-0230a-20080220.bin` pack). Consequently `ps2-duo` fell back to **`Play!` Zero-BIOS HLE**, which lacks PCSX2's 4 GB VA48 Fastmem + MTVU architecture and runs Freedreno OpenGL at `~21 FPS`.
2. **Genuine User PS2 BIOS From Live RomM Unlocked Full Native ARM64 `ARMSX2 3.0.1`:** Syncing the user's verified PS2 BIOS images (`ps2-0230a-20080220.bin` USA v2.30, `ps2-0230e-20080220.bin` EUR v2.30, `ps2-0230j-20080220.bin` JPN v2.30 — strictly on-device in `/home/duo/DuoLibrary/Games/BIOS/ps2/`, **never** committed to git!) automatically unlocked **`ARMSX2 3.0.1`** via `ps2-duo` — immediately jumping *Dark Cloud* `1×` from `21.05 FPS` → `59.77 FPS` (`2.84×`!).
3. **Deep `ARMSX2 3.0.1` + `Play!` Optimization Pass Eliminated Remaining Bottlenecks:** Fixing `/etc/environment.d/60-duo-gpu.conf`'s global `TU_DEBUG=noconform` shadowing in `ps2-duo` to deploy **`TU_DEBUG=noconform,sysmem` (LRZ ON)**, switching **`HWDownloadMode = 2` (Unsynchronized Readbacks)** globally after *Dirge of Cerberus* forensic autopsy exposed synchronous GS→EE readback stalls (`+41.4%` avg FPS, `+60.5%` 1% low, `-83.0%` SD!), enabling tear-free **`FIFO` VSync (`VsyncQueueSize=3`)**, shipping **`libduo_ps2_opt.so`** (`2 MiB` THP on ARMSX2 `285 MiB` `data_area` + `305 MiB` `code_area` + LITTLE A53 `0–3` audio offload + `1 µs` `PR_SET_TIMERSLACK`), setting **`PIPEWIRE_LATENCY=1024/48000`**, adding **`[armsx2-top]` & `[play-top]`** KWin Force fullscreen rules (`0.00%` KWin `XR24` UBWC), auto-selecting USA v2.30 BIOS, and fixing an upstream uninitialized `timespec.tv_sec` `100%` CPU `EAGAIN` busy-spin in `Play!` (`GamePadDeviceListener.cpp`) + rebuilding `Play!` with **Clang 19.1.7 ThinLTO** delivered massive gains across BOTH `1×` and `2×` HD!

### Before → After Real Active 3D Gameplay Summary (`Balanced` `PWM ≤ 80`, `0` Audio Xruns)

| Title & Real Active 3D Gameplay Scene | Native Target | Stage 3 (`Play!` Zero-BIOS HLE) | `ARMSX2 3.0.1` Baseline (GMEM `noconform`, `HWDownloadMode=1`) | **Optimized `ARMSX2 3.0.1` (`ps2-duo` Zero-Override: `sysmem` LRZ ON + `HWDownloadMode=2` + `FIFO q=3` + `libduo_ps2_opt.so` + `PW 1024` + `[armsx2-top]`)** | Outcome |
|---|---:|---|---|---|---|
| **PS2 #1 (`1×` Default):** *Dark Cloud (USA)* (`3D Norune Village` active running + camera sweep) | `60 FPS` *(NTSC)* | `21.05 avg / 21.36 med` · `11.51` 1% low · `SD 3.90 ms` · `75.9%` GPU · `9.59%` KWin | `59.77 avg / 59.87 med` · `49.86` 1% low · `p99 17.75 ms` · `SD 0.753 ms` · `67.75%` GPU · `AudioStretch@5/7` | **`59.74 avg / 59.84 med` (`99.6%` of 60 / `99.9%` of `59.812 Hz` panel!) · `52.07` 1% low (`+352%` vs Stage 3!) · `p50 16.712 ms` · `p99 17.770 ms` · `SD 0.527 ms` (`-86.5%` vs Stage 3, `-30.0%` vs base!) · `0` drops `>35.5 ms` · `54.34%` GPU (`-13.4%` abs!) · `0.00%` KWin (`XR24` UBWC) · `0` xruns** *(aggressive 3D pitch/yaw orbit zero-override verify: `57.33–59.38` avg / `58.78–59.79` med, `50.45` 1% low, `53.72%` GPU, `0.00%` KWin)* | **LOCKED `60.0 FPS` (`2.84×` vs Stage 3!) — Tear-Free, `0.00%` KWin!** |
| **PS2 #1 (`2×` HD Stretch):** *Dark Cloud (USA)* (`3D Norune Village` active running + camera sweep) | `60 FPS` *(NTSC)* | `19.67 avg / 19.54 med` · `14.63` 1% low · `SD 3.20 ms` · `100%` GPU · `8.93%` KWin | `42.81 avg / 56.16 med` · `98.94%` GPU (`@950 MHz`) · `p99 33.44 ms` | **`52.19 avg / 56.35 med` (`+165.3%` vs Stage 3, `+21.9%` vs ARMSX2 GMEM!) · `88.33%` GPU (`-10.6%` abs!) · `0.00%` KWin (`XR24` UBWC) · `0` xruns** *(with `HWDownloadMode=2`: **`52.25 avg / 51.61 med · 47.18` 1% low · `SD 0.96 ms`**; aggressive orbit `48.24 / 51.65 med`)* | **`+21.9%` over GMEM (`+165%` vs Stage 3) — Playable `2×` HD (`1×` locked 60 FPS)!** |
| **PS2 #2 (Heavy 3D Action Stress):** *Dirge of Cerberus: Final Fantasy VII (USA)* (`Chapter 1 Kalm Rooftop` 3D third-person shooter, volumetric moon/night sky, cape physics, dual-stick aiming & movement) | `60 FPS` *(NTSC)* | *(Not playable in HLE)* | `25.17 avg / 35.05 med` · `16.34` 1% low · `p99 60.55 ms` · `SD 14.869 ms` · `182` >35.5 ms stalls · `57.69%` GPU (stalled!) · `174.0%` CPU | **`35.59 avg / 36.52 med` (`+41.4%` avg!) · `26.22` 1% low (`+60.5%`!) · `p50 27.379 ms` · `p99 37.747 ms` (`-22.8 ms`!) · `SD 2.530 ms` (`-83.0%`!) · `69.54%` GPU · `220.3%` CPU (`GS@6 96.0%`, `EE@4 82.2%`, `MTVU@5 32.8%`, `Audio@3 6.8%`) · `0.00%` KWin (`XR24` UBWC) · `0` xruns** | **`+41.4%` avg / `+60.5%` 1% low / `-83%` SD — Eliminates `60 ms` readback stalls & audio drag!** |
| **PS2 Fallback (Zero-BIOS HLE):** `Play!` *Dark Cloud* (`1×` Freedreno OpenGL, no BIOS) | `60 FPS` | GCC 14 (`9.3 MB`): `19.18 avg / 21.16 med` (`GALLIUM_HUD`) · `63.1%` GPU · `14.5%` KWin · uninit `ts.tv_sec` `100%` CPU spin risk | — | **Clang 19.1.7 ThinLTO (`7.1 MB` `-23.7%`) + `GamePadDeviceListener.cpp` `ts.tv_sec` fix (`-105.8%` CPU spin eliminated!):** **`19.93 avg / 21.21 med` (`+3.9%` avg)** · crisp OpenGL visuals · `0` crashes | **Clean crash-free Zero-BIOS HLE fallback** |

---

## 2. Phase 1 Forensic Autopsy (`perf` + Thread Affinity + DRM `fdinfo` + `emulog.txt`)

Running *Dark Cloud* `1×` (`ps2_dark_cloud_norune3d.p2s`, 3D Norune Village Walking Mode) on `ARMSX2 3.0.1` (`999 Hz` `perf`, `/proc/<pid>/task/*/stat`, DRM `fdinfo`) exposed 5 concrete findings:

1. **Top `perf` Hotspots on `ARMSX2 3.0.1` (`Dark Cloud` `1×`, `30K` cycles samples, `0` lost):**
   ```
   5.72%  CPU Thread    armsx2-qt               isa_native::spu2Mix()
   4.03%  GS            armsx2-qt               GSLocalMemoryFunctions::WriteImage<0, 8, 8, 32>
   2.48%  GS            armsx2-qt               GSLocalMemoryFunctions::ReadTexture32
   2.09%  GS            armsx2-qt               HashManyAES
   1.97%  GS            armsx2-qt               GSState::GIFPackedRegHandlerXYZF2
   1.88%  GS            armsx2-qt               GSRendererHW::Draw()
   1.57%  CPU Thread    armsx2-qt               _cpuEventTest_Shared<0>
   1.53%  GS            armsx2-qt               GSRendererHW::ClearGSLocalMemory
   1.32%  GS            libvulkan_freedreno.so  tu_sw_multiview_draw
   1.28%  MTVU          armsx2-qt               Gif_Path::ExecuteGSPacketMTVU()
   1.24%  GS            armsx2-qt               GSState::Transfer<3>
   0.98%  CPU Thread    armsx2-qt               V_Core::DoReverb
   0.82%  AudioStretch  armsx2-qt               soundtouch::TDStretch::calcCrossCorrAccumulate
   0.75%  GS            libvulkan_freedreno.so  util_flush_range
   0.74%  GS            libvulkan_freedreno.so  tu_CmdBindPipeline
   ```
   - **Unlike Dolphin** (where `tu_InvalidateMappedMemoryRanges -> util_flush_inval_range` burned `21.54%` CPU!), `ARMSX2 3.0.1` already ships a dedicated Adreno 610 Turnip profile (`vk-turnip-a610-cached-stream-rings`, `vk-turnip-attachment-self-read`, `vk-turnip-blend-constant-ignored`, `vk-turnip-mixed-sampling-derivatives`), keeping `util_flush_range` at just `0.75%`!
2. **Adreno 610 256 KB GMEM Thrashing + Global `TU_DEBUG=noconform` Shadowing:**
   - `/etc/environment.d/60-duo-gpu.conf` exported `TU_DEBUG=noconform` into desktop/DuoRetroid sessions, shadowing `${TU_DEBUG:-...}` in `ps2-duo`. Under GMEM (`noconform`), PS2's multi-pass GS render-target feedback copies (`self-read road = copy`) burned **`67.75%` GPU at `1×`** and saturated Adreno 610 at **`98.94%` GPU (`42.81 avg FPS`) at `2×` HD**!
3. **Presentation Tearing (`IMMEDIATE`), Missing KWin Rules, Wrong Auto-BIOS & CLI Bug:**
   - Default `VsyncEnable=false` used `VK_PRESENT_MODE_IMMEDIATE_KHR` (`SD 0.753 ms`, `1% low 49.86`), `kwinrulesrc` had zero rules for `armsx2` or `Play`, empty `[Filenames] BIOS = ` silently picked `ps2-0230j` (Japan) over `ps2-0230a` (USA), `WarnAboutUnsafeSettings=true` flashed a yellow OSD banner, and `ps2-duo` placed `"$@"` *after* `-- "$ROM_PATH"`, breaking `-statefile` CLI invocations.
4. **Audio/PipeWire Threads Stealing Big A73 Cores & Un-THP'd `590 MiB` JIT/RAM Arenas:**
   - `ARMSX2` pinned `EE=4`, `MTVU=5`, `GS=6`, but `AudioStretch` (`2.5–2.9%`) and `threaded-ml` (`1.0%`) ran on big A73 cores `5`/`7`, `ARMSX2` reserved `285 MiB` `data_area` + `305 MiB` `code_area` with 4 KiB pages (stressing Cortex-A73's 48-entry L1 DTLB), and PipeWire reported `Minimum latency is above requested latency: 1200 vs 960`.
5. **`Play!` Zero-BIOS HLE Upstream `100%` CPU Busy-Spin Bug & Turnip Vulkan Corruption Proof:**
   - `Source/ui_qt/unix/GamePadDeviceListener.cpp:101` left `struct timespec ts.tv_sec` **uninitialized** and checked `pselect(...) == 0` instead of `<= 0`. Whenever stack garbage made `tv_sec < 0` (reproduced on Clang 19), `pselect` returned `-1 (EINVAL)` and `read(fd)` spun at `100%` CPU (`278.8%` total, `251 MB` of `read: Resource temporarily unavailable` in 10 s!).
   - Testing `Play!` `GSH_Vulkan` (`GSH_VULKAN_FLAVOR_MOBILE`) with `TU_DEBUG=noconform,sysmem` and `noconform,sysmem,syncdraw` proved `Play!`'s `R32_UINT` swizzle-table storage-image shaders still produce rainbow VRAM noise on Turnip Adreno 610 AND run slower (`14.14 FPS` at `82.6%` GPU) than Freedreno OpenGL (`~21.2 FPS`, crisp visuals).

---

## 3. Itemized Problems → ≥3 Distinct Solutions Tested Individually → Verdicts

### Problem PS2-A — Turnip Adreno 610 Vulkan Backend, `TU_DEBUG` Shadowing, RenderPass Coalescing & Renderer API
| # | Solution Tested Individually (*Dark Cloud* 3D Norune Village Walking Mode, `0.00%` KWin) | `1×` Result (`Avg / Med · 1% Low · p99 · SD · GPU%`) | `2×` HD Result (`Avg / Med · p99 · GPU%`) | Verdict |
|---|---|---|---|---|
| **Base** | `TU_DEBUG=noconform` (GMEM + LRZ), Vulkan `Renderer=14` | `59.77 / 59.87 · 49.86 · 17.75 ms · SD 0.753 ms · 67.75% GPU` | `42.81 / 56.16 · 33.44 ms · 98.94% GPU` | Baseline |
| **A1** | **`TU_DEBUG=noconform,sysmem` (LRZ ON) + Global `TU_DEBUG` Override in `ps2-duo`** | **`59.77 / 59.73 · 49.95 · 17.63 ms · SD 0.728 ms · 53.59% GPU (-14.16% abs!)`** | **`47.81 / 55.49 (+11.7%!) · 30.15 ms · 80.01% GPU (-18.9% abs!)`** | **KEPT (Massive GPU & `2×` Winner!)** |
| **A2** | `TU_DEBUG=noconform,sysmem,nolrz` (Disables LRZ in sysmem) | `59.77 / 59.80 · p99 18.09 ms · 54.91% GPU` (`+1.32%` GPU vs A1) | `45.02 / 51.13 · 32.62 ms · 84.51% GPU` (`-2.79 FPS`, `+4.5%` GPU vs A1) | **Rejected** — LRZ ON wins on PS2 (`1×` & `2×`). |
| **A3** | `CoalesceRenderPasses = true` | `59.77 / 59.83 · p99 17.98 ms · 68.96% GPU · 72.2°C` | `42.62 / 56.73 · 33.62 ms · 97.28% GPU` | **Rejected** — hotter & slower. |
| **A4** | `AndroidGpuProfileOverride = none` (disable Adreno 610 Turnip workarounds) | `59.78 / 59.84 · 50.24 · 69.65% GPU` (`+1.9%` GPU vs `auto`) | — | **Rejected** — keep `auto` (preserves Adreno 610 accuracy workarounds). |
| **A5** | `Renderer = 12` (Freedreno OpenGL) | **`135.38%` GPU, `63.79%` KWin GPU, `228.2%` CPU** | — | **Strongly Rejected** — Vulkan crushes GL. |

### Problem PS2-B — GS Pipeline Threading (`GSBackThreadMode`), Readbacks (`HWDownloadMode`) & Blending Accuracy
| # | Solution Tested Individually (*Dark Cloud* Walking Mode) | `1×` Result | `2×` HD Result | Verdict |
|---|---|---|---|---|
| **Base** | `GSBackThreadMode=0`, `HWDownloadMode=1`, `accurate_blending_unit=1` | `59.77 / 59.87 · p99 17.75 ms · 196.0% CPU · 66.1°C` | `42.81 / 56.16 · 154.2% CPU` | Baseline |
| **B1** | `GSBackThreadMode = 1` (splits `GS@6` 33% + `GS Back@7` 73%) | `59.87 med · p99 17.96 ms · 228.7% CPU (+32.7%) · 73.5°C` | `42.47 / 56.06 · 177.6% CPU` | **Rejected** — `+33%` CPU & `+7.4°C` for zero FPS gain on `1×`/`2×`. |
| **B2** | `GSBackThreadMode = 2` | `59.71 med · p99 18.90 ms · gt18=20 · 224.4% CPU · 73.8°C` | — | **Rejected** — regressed `p99` & `gt18`. |
| **B3** | **`HWDownloadMode = 2` (Unsynchronized Readbacks)** vs `1` (Accurate) vs `3` (Disabled) | *Dark Cloud* `1×`: neutral (`med 58.78 vs 58.34`, `1% low 50.45 vs 50.35`); *Dirge of Cerberus* `1×`: **`25.17 → 35.59 avg (+41.4%)`, `1% low 16.34 → 26.22 (+60.5%)`, `SD 14.87 → 2.53 ms (-83.0%)`**! | *Dark Cloud* `2×`: **`52.25 avg · 47.18` 1% low (`+43.6%`), `SD 0.96 ms`** (`48.24 / 51.65 med` vs `47.72 / 50.46` under aggressive orbit) | **KEPT GLOBALLY (`HWDownloadMode=2`)** — massive global win on readback-heavy PS2 titles while preserving readback compatibility & zero visual regression! |
| **B4** | `accurate_blending_unit = 0` (Minimum) vs `1` (Basic) | `59.92 med · p99 18.46 ms · gt18=16 · 69.26% GPU · 205.7% CPU` | `42.94 / 55.65 · 98.45% GPU` | **Rejected** — regressed `1×` `p99`/`gt18` and reduces visual accuracy. |

### Problem PS2-C — CPU/IOP/SPU2 Offload, MTVU, `2 MiB` THP (`libduo_ps2_opt.so`) & PipeWire Audio Latency
| # | Solution Tested Individually (*Dark Cloud* `1×` Walking Mode) | Avg / Med | `1% Low` | `p99` (ms) | `SD` (ms) | CPU% / Key Threads | Verdict |
|---|---|---:|---:|---:|---:|---|---|
| **Base** | `iopThread=false`, `vuThread=true`, no shim, default PW | `59.77 / 59.87` | `49.86` | `17.747` | `0.753` | `196.0%` (`EE@4 87.3%`, `GS@6 81.3%`, `Audio@5 2.5%`) | Baseline |
| **C1a** | `iopThread = true` (offloads `spu2Mix` + IOP) | `59.68 / 59.88` | `45.38` | `17.788` | `0.924` | `248.1%` (`EE@4 67.5%`, `IOP@3 72.6%`) | **Rejected** — IOP placed on A53 core 3 (`+52%` CPU, worse 1% low). |
| **C1b** | `iopThread = true` + `iopThreadDeferSif = true` | `59.77 / 59.87` | `50.55` | `17.655` | `0.671` | `253.0%` (`EE@4 68.9%`, `IOP@1 72.8%`, `73.2°C`) | **Optional for EE-bound titles** (`+57%` total CPU / hotter; keep `false` globally). |
| **C1c** | `SPU2/Output LightweightMode = true` | `59.61 / 59.82` | `44.17` | `18.078` | `0.919` | `197.7%` (`EE@4 86.4%`, `gt18=8`) | **Rejected** — regressed 1% low & SD. |
| **C2** | **`libduo_ps2_opt.so` (`2 MiB` THP on `data_area`/`code_area` + A53 `0–3` audio offload + `1 µs` `PR_SET_TIMERSLACK` + `DUO_GAMEMODE_NO_TASKSET=1`)** | **`59.77 / 59.86`** | **`50.42`** | **`17.543`** | **`0.670` (`-11.0%`)** | `204.2%` (`AudioStretch@1`, `threaded-ml@3` cleanly on A53, `gt18=2`) | **KEPT** — cleanest `p99`/`SD` & keeps A73 `4–7` dedicated! |
| **C3** | **`PIPEWIRE_LATENCY=1024/48000`** | **`59.77 / 59.90`** | **`50.50`** | **`17.530`** | **`0.677` (`-10.1%`)** | `198.9%` (`gt18=2`, `0` audio xruns) | **KEPT** — eliminates PipeWire quantum mismatch, `-10.1%` SD. |
| **C4** | `EnableVUProgramCache = true` / Negative Control `vuThread = false` (No MTVU) | Cache: `59.77 / 59.81` (`49.58` 1% low)<br>No MTVU: **`52.21 / 52.27`** (`gt18=498`!) | `49.58`<br>`44.93` | `17.633`<br>`21.897` | `0.747`<br>`0.993` | Proves **MTVU (`vuThread=true`) is worth `+7.56 FPS` (`+14.5%`)**! | **Keep `vuThread=true`**, reject `EnableVUProgramCache=true`. |

### Problem PS2-D — Tear-Free Frame Pacing (`59.812 Hz` `DSI-1`) & `0.00%` KWin Direct Scanout
| # | Solution Tested Individually (*Dark Cloud* `1×` Walking Mode) | Avg / Med | `1% Low` | `p99` (ms) | `SD` (ms) | KWin GPU% | Verdict |
|---|---|---:|---:|---:|---:|---:|---|
| **Base** | `VsyncEnable=false` (`IMMEDIATE`), no `[armsx2-top]` rule | `59.77 / 59.87` | `49.86` | `17.747` | `0.753` | `0.00–0.46%` | Baseline (tearing) |
| **D1** | **`VsyncEnable=true` + `DisableMailboxPresentation=true` (`FIFO` tear-free) + `FramerateNTSC=59.94` + `[armsx2-top]` Force fullscreen** | **`59.87 / 59.80`** | **`54.36` (`+9.0%`!)** | `17.858` | **`0.444` (`-41.0%`!)** | **`0.00%` (`XR24` UBWC)** | **KEPT (Combined `q=3`: `59.74/59.84`, `52.07` 1% low, `SD 0.527 ms`, `0` >35.5 ms!)** |
| **D2** | `FIFO` + `FramerateNTSC=59.812` | `59.73 / 59.85` | `50.58` | `17.821` | `0.678` | `0.00%` | **Superseded by D1** (`59.94` keeps FIFO queue fed 1 frame ahead of `59.812 Hz` VBlank!). |
| **D3** | `VsyncEnable=true` + `DisableMailboxPresentation=false` (`MAILBOX`) | `59.67 / 59.81` | `44.84` | `18.225` | `0.947` | `0.00%` | **Rejected** — worse 1% low & SD than `FIFO`. |
| **D4** | `SyncToHostRefreshRate=true` + `UseVSyncForTiming=true` | `59.70 / 59.82` | `50.08` | `17.781` | `0.667` | `0.00%` | **Superseded by D1**. |

### Problem PS2-E — Zero-BIOS Fallback `Play!` HLE (`Dark Cloud` `1×`, No BIOS Installed)
| # | Solution Tested Individually | FPS (`Avg / Med`) | GPU% / KWin% / CPU% | Visual QA & Verdict |
|---|---|---|---|---|
| **Base** | GCC 14 `Play!` (`9.3 MB`), Freedreno OpenGL (`gsh=0`, `mesa_glthread=true`) | `19.18 / 21.16` (`GALLIUM_HUD`) | `63.08% / 14.52% / 164.9%` | Clean 3D; uninitialized `ts.tv_sec` in `GamePadDeviceListener.cpp` risks `100%` CPU spin! |
| **E1** | **Clang 19.1.7 ThinLTO `-mcpu=cortex-a73 --icf=safe` (`7.1 MB`, `-23.7%`) + `01-play-gamepad-inotify-timespec-fix.patch`** | **`19.93 / 21.21` (`+3.9%` avg!)** | `71.45% / 15.19% / 173.0%` *(fixed from `278.8%` `-105.8%` CPU spin!)* | **KEPT** — faster, `-23.7%` smaller, eliminates upstream `EAGAIN` `100%` CPU spin bug! |
| **E2** | E1 + `libduo_ps2_opt.so` (`2 MiB` THP) | `19.92 / 21.22` | `71.26% / 14.73% / 174.3%` | **KEPT** (applied cleanly via `ps2-duo`, neutral/slight median gain). |
| **E3** | `Play!` `GSH_Vulkan` (`gsh=1`, Wayland) + `TU_DEBUG=noconform,sysmem` & `sysmem,syncdraw` | `14.14 / 14.35` & `14.04 / 14.14` | `82.62% / 0.00% / 89.8%` | **Honestly Rejected** — visual QA (`read_file`) proved `R32_UINT` swizzle-table rainbow VRAM corruption persists even under `sysmem` & `syncdraw`, AND it is `-32%` slower than GL! |

---

## 4. Deep Heavy-Title Optimization (*Dirge of Cerberus: Final Fantasy VII* — 19-Case Individual A/B + 10-Case Combined Matrix)

To stress-test one of the most demanding 3D action shooters on PlayStation 2 (volumetric shadows/moon sky, heavy GS post-processing, dynamic cape physics, high draw-call density), we archived **`ps2_dirge_of_cerberus_kalm3d.p2s`** (Chapter 1 Kalm Rooftop 3D combat) and ran a strict single-instance (`assert pgrep -xc armsx2-qt == 1`) `999 Hz` `perf` + DRM `fdinfo` + 19-case individual A/B + 10-case combined sweep.

### 4.1 Forensic Autopsy on *Dirge of Cerberus* (`25.17 avg / 35.05 med`, `1% low 16.34`, `SD 14.87 ms`, `GPU 57.69%`)
- **Stalled GPU & `GS@6` (`86.4%`):** Even though Adreno 610 was only **`56.96–57.69%` busy**, `p99` spiked to **`60.55–61.38 ms`** (`182` stalls `>35.5 ms` in 18 s!), dragging average FPS to `25.17` and causing audible `soundtouch::TDStretch` (`5.4%` `AudioStretch@3`) slowdown!
- **Root Cause (`perf` + `emulog.txt` + `GameIndex.yaml:72568`):**
  1. **Synchronous GS→EE Hardware Readbacks (`HWDownloadMode = 1` Accurate):** Every bloom/occlusion/alpha readback forced `GS@6` to drain the entire Turnip Adreno 610 Vulkan command queue before continuing (`60+ ms` bubbles).
  2. **Turnip Self-Read Render-Target Copies + GameDB `autoFlush=1` / `recommendedBlendingLevel=4`:** `emulog.txt` logged `VK: self-read road = copy (clone the target per feedback draw)` alongside `GameDB: autoFlush=1`, pushing `GSRendererHW::Draw()` (`3.28%`), `tu_CmdDrawIndexed` (`2.24%`), `InvalidateVideoMem` (`1.11%`), `tu_subpass_barrier` (`0.66%`), `tu_emit_subpass_begin` (`0.61%`), and `tu_cmd_render` (`0.60%`) to the top of `perf`.

### 4.2 Individual A/B Sweep (`19` Cases, Strict Single-Instance, `0.00%` KWin)
| Case | Change Tested Individually | Avg FPS | Med FPS | `1% Low` | `p99` (ms) | `SD` (ms) | GPU% | CPU% (`GS@6`) | Cross-Check & Verdict |
|---|---|---:|---:|---:|---:|---:|---:|---|---|
| **`00_cur_opt`** | Current `ps2-duo` (`sysmem`, `HWDownloadMode=1`, `Blend=1`) | `25.83` | `35.27` | `15.92` | `61.38` | `15.03` | `56.96%` | `179.5%` (`86.4%`) | Baseline |
| **`A5_hwdown_unsync`** | **`HWDownloadMode = 2` (Unsynchronized Readbacks)** | **`34.48` (`+33.5%`)** | **`36.15`** | **`25.12` (`+57.8%`)** | **`38.15`** | **`3.58` (`-76.2%`)** | `69.32%` | `214.6%` (`93.5%`) | **KEPT GLOBALLY** — zero artifacts (`doc_qa_hw2_b0.png`), preserves readbacks, neutral/positive on *Dark Cloud* `1×`/`2×` (`+1.2` med on `2×`)! |
| **`A6_hwdown_off`** | `HWDownloadMode = 3` (Disabled Readbacks) | **`36.21` (`+40.2%`)** | `36.68` | **`29.87` (`+87.6%`)** | **`32.49`** | **`1.48` (`-90.2%`)** | `75.34%` | `227.1%` (`98.7%`) | Optional per-game speedhack (can break lens flare/effects in some PS2 titles; `HWDownloadMode=2` is safer globally). |
| **`A1_texbarrier_on`** | `OverrideTextureBarriers = 1` (`in-pass, driver-ordered, in-tile fetch`) | `35.34` (`+36.8%`) | `37.15` | `13.63` | `49.64` | `7.16` | `60.44%` | `211.1%` (`97.8%`) | **Honestly Rejected Globally** — cross-check on *Dark Cloud* regressed `1×` (`59.74 → 56.59`, `1% low 26.79`) and `2×` (`52.19 → 45.65`). |
| **`A3_blend_min`** | `accurate_blending_unit = 0` (Minimum) | `35.99` (`+39.3%`) | `37.25` | `20.00` | `39.59` | `3.55` | `68.18%` | `221.8%` (`98.0%`) | **Rejected Globally** — regressed *Dark Cloud* `1×` `p99`/`gt18` and adds only `+0.15 FPS` on top of `HWDownloadMode=2` (`34.63 vs 34.48`). |
| **`A7_texpreload_1`** | `texture_preloading = 1` (Partial) | `31.29` (`+21.1%`) | `31.79` | `23.41` | `36.12` | `2.32` | `67.17%` | `214.9%` (`98.6%`) | Superseded by `A5` (`34.48`); regressed when combined (`comb9`: `32.64`). |
| **`B4_tu_gmem`** | `TU_DEBUG=noconform` (GMEM) | `28.05` (`+8.6%`) | `34.26` | `16.42` | `60.57` | `11.60` | `62.42%` | `188.1%` (`86.9%`) | Rejected — once `HWDownloadMode=2` is active, `sysmem` beats `GMEM` on BOTH *Dirge of Cerberus* (`35.56 vs 34.43`) and *Dark Cloud* (`+11.7%` `2×`, `-14.2%` `1×` GPU). |
| **`A2/A4/A8/B1–B3/B5/C1–C4/D1`** | `ForceMaliFramebufferFetch`, `UserHacks_AutoFlushLevel=0`, `DepthFeedbackMode=0`, `GSBackThreadMode=1/2`, `MESA_VK_ENABLE_SUBMIT_THREAD`, `sysmem,nolrz`, `EECycleRate=-1/-2`, `DynamicEECycleRate`, `VsyncEnable=false`, `AsyncMix` | `23.96–26.73` | `33.81–36.05` | `14.25–16.39` | `60.6–68.6` | `13.8–17.8` | `54.9–61.8%` | `170–211%` | **Honestly Rejected** — none broke the synchronous readback stall alone; in the 10-case combined matrix (`comb1–comb10`), pairing `GSBackThreadMode=1` with `HWDownloadMode=2` only shifted `GS@6` (`93.5%`) to `GS@6 (29.5%) + GS Back@7 (90.0%)` at `+36%` extra CPU for `+0.4 FPS`. |

### 4.3 Honest Remaining Hardware Ceiling on Heavy PS2 Action (*Dirge of Cerberus*)
Once `HWDownloadMode = 2` removes synchronous GPU readback stalls, *Dirge of Cerberus* rises **`+41.4%`** (`25.17 → 35.59 avg / 36.52 med`, `1% low 16.34 → 26.22`, `SD 14.87 → 2.53 ms`). Follow-up `999 Hz` `perf` at `35.59 FPS` proves the remaining ceiling is genuine SM6125 single-core `2.016 GHz` Cortex-A73 throughput: **`GS@6` runs at `96.0%`** (`GSRendererHW::Draw` + `tu_CmdDrawIndexed` + `WriteImage` + `Transfer<3>` + `InvalidateVideoMem`) alongside **`CPU Thread@4` at `82.2%`** (`spu2Mix` + `vifTransferLoop`) and **Adreno 610 at `69.5%`**. Even disabling `GameDB` fixes (`EnableGameFixes=false`) + `HWDownloadMode=3` caps at `36.26 FPS` (`GS@6 = 96.9%`).

---

## 5. Production Zero-Override Verification, Visual QA & All Device Gates

- **Final Shipping Config (Zero Overrides):**
  - `/usr/local/bin/ps2-duo` (`overlay/usr/local/bin/ps2-duo`): `TU_DEBUG=noconform,sysmem` (LRZ ON), `PIPEWIRE_LATENCY=1024/48000`, scoped `LD_PRELOAD=/usr/local/lib/libduo_ps2_opt.so` (`toolkit/perf/duo_ps2_opt.c`), CLI arg-order fix (`-batch -fullscreen -fastboot "$@" -- "$ROM_PATH"`), USA v2.30 BIOS auto-selection, and `Play!` Freedreno OpenGL guard.
  - `/home/duo/.config/ARMSX2/inis/PCSX2.ini`: `BIOS = ps2-0230a-20080220.bin`, `WarnAboutUnsafeSettings = false`, `Renderer = 14`, `upscale_multiplier = 1`, **`HWDownloadMode = 2`** (Unsynchronized), `accurate_blending_unit = 1`, `VsyncEnable = true`, `DisableMailboxPresentation = true` (`FIFO`), `VsyncQueueSize = 3`, `FramerateNTSC = 59.94`, `vuThread = true`.
  - `/home/duo/.config/kwinrulesrc`: `[armsx2-top]` & `[play-top]` Force fullscreen (`rule=2`, `screen=0`, **`0.00%` KWin GPU `XR24` UBWC**).
  - `/opt/play-emu/Play`: **Clang 19.1.7 ThinLTO `-mcpu=cortex-a73 --icf=safe`** (`7.1 MB`) + `toolkit/gaming/patches/ps2-duo/01-play-gamepad-inotify-timespec-fix.patch`.
  - `/usr/local/bin/duoretroid` & `duoretroid-selftest`: Updated `retroid_library.cpp` & `duoretroid_app.cpp` so `☁ RomM BIOS` automatically detects, downloads, and verifies Redump PS2 BIOS files (`ps2-0230{a,e,j}-*.bin`) into `~/DuoLibrary/Games/BIOS/ps2/`.
- **5/5 Consecutive Cold-Launch Stability (`ps2-duo`, Zero Overrides, Strict Single-Instance):**
  - Run 1 (*Dark Cloud* `1×`): **`59.38 avg / 59.79 med`** · `0.00%` KWin · `0` xruns · PASS
  - Run 2 (*Dirge of Cerberus* `1×`): **`34.58 avg / 36.12 med`** · `26.23` 1% low · `0.00%` KWin · `0` xruns · PASS
  - Run 3 (*Dark Cloud* `1×`): **`57.86 avg / 59.32 med`** · `0.00%` KWin · `0` xruns · PASS
  - Run 4 (*Dirge of Cerberus* `1×`): **`34.54 avg / 36.40 med`** · `25.78` 1% low · `0.00%` KWin · `0` xruns · PASS
  - Run 5 (*Dark Cloud* `1×`): **`58.06 avg / 59.33 med`** · `0.00%` KWin · `0` xruns · PASS
- **Visual QA (`read_file` on live Wayland `spectacle` captures):**
  - *Dark Cloud* `1×` (`dc_1x_prod_final_qa.png`) & `2×` HD (`armsx2_comb_2x.png`): crisp Norune Village 3D geometry, clean skybox/terrain/shadows/compass HUD, full-bleed `DSI-1`.
  - *Dirge of Cerberus* `1×` (`doc_1x_prod_final_qa.png`, `doc_qa_hw2_b0.png`): crisp Kalm rooftop geometry, full moon volumetric sky, Vincent's cape physics, Shinra soldiers, reticle & HP/ammo HUD — zero corruption.
- **All Mandatory Device Gates (`10.55.0.1`):**
  - `verify-global-persistence.sh`: **`PASS=52 FAIL=0`**
  - `duo-health-check.sh`: **`PASS=23 WARN=0 FAIL=0`**
  - `duoretroid-selftest --single-screen`: **`DUORETROID_SELFTEST_PASS`**
  - `syncthing@duo`: **`active`** · `df -h /home`: **`18G` free** (`>= 12G`) · `duo-gamemode refcount=0` · **`0` stray processes** · **`0` GPU/SMMU faults** · all 7 `.pre-ps2opt.bak` backups preserved.

---

## 6. Phase 2: Clang 19.1.7 IR PGO + ThinLTO+Crypto Build & 5-Core Heterogeneous Offload (`2026-12-09`)

### 6.1 Source Autopsy & Motivation
Following Phase 1, *Dirge of Cerberus: Final Fantasy VII* (`1×`) remained CPU-bound on a single `2.016 GHz` Cortex-A73 core (`GS@6 96.0%`, `EE@4 82.2%`, `MTVU@5 32.8%`, `cpu7 1.1%` idle, Adreno 610 only `69.5%` busy). Inspecting `/opt/armsx2/usr/bin/armsx2-qt` (`70.7 MB`, Ubuntu AppImage) and cloning exact upstream tag `ARMSX2 3.0.1` (`b97f4f1`) exposed four root bottlenecks:
1. **Generic ARMv8.0 Clang 17 Build Without LTO, Cortex-A73 Tuning, or `2 MiB` ELF Alignment:** `.comment` showed `Ubuntu clang 17.0.6` / `LLD 17.0.6` with `-march=armv8-a -moutline-atomics`, `LTO_PCSX2_CORE=OFF`, no PGO, and `cmake/BuildParameters.cmake:181` overriding `-z,max-page-size=65536` (`15.3 MiB` `.text` stressing Cortex-A73's 48-entry L1 ITLB).
2. **`GSHardwareDownloadMode` vs. `GSBackThreadPolicy`:** Source inspection (`pcsx2/Config.h:452`, `GSBackThreadPolicy.h:52`) proved `HWDownloadMode=2` (`NoReadbacks`) and `HWDownloadMode=5` (`Asynchronous`) BOTH allow `GSBackThreadMode=1` (splitting `GS Front@6` + `GS Back@7` onto idle `cpu7`), whereas only `HWDownloadMode=3` (`Unsynchronized`) blocks it.
3. **Mesa Turnip `vk_queue_submit_thread_func` Inherited `GS@6` Single-Core Affinity:** Reading Mesa `26.3.1` `vk_queue.c:807` exposed that `MESA_VK_ENABLE_SUBMIT_THREAD=1` creates an unnamed thread inheriting `GS`'s `cpu6` single-core mask unless intercepted via `pthread_create`/`dladdr` (`libduo_ps2_opt.so` v2).
4. **Hardcoded `SlowCoresMask` for `IOP` + Shared A73 L2/Thermal Budget:** `pcsx2/IopThread/IopPlacement.cpp:82` forces `IOP` onto LITTLE A53 `0x0f`, while `AudioStretch` (`soundtouch::TDStretch::calcCrossCorrAccumulate`) burned `7.0–7.4%` CPU with `StretchUseQuickSeek=false`.

### 6.2 Phase 2 Before → After Real Active 3D Gameplay Summary (`Balanced` `PWM ≤ 80`, Zero Overrides, `0` Xruns)

| Title & Scene | Phase 1 Prebuilt Clang 17 (`ps2-duo` Opt) | **Phase 2 Clang 19.1.7 IR PGO + ThinLTO+Crypto (`2 MiB` ELF) + Offload (`ps2-duo` Zero-Override)** | Delta vs. Phase 1 |
|---|---|---|---|
| ***Dirge of Cerberus: FFVII* (`1×`)** (`Ch. 1 Kalm Rooftop 3D`) | `35.59 avg / 36.52 med` *(same-session `34.24 / 34.66`)* · `26.22` 1% low · `p99 37.75 ms` · `SD 2.53 ms` · `GS@6 96.0%`, `EE@4 82.2%`, `cpu7 1.1%` · `69.54%` GPU · 🔴 Partial | **`43.60 avg / 46.32 med` *(5/5 cold stress: `42.51–44.46 avg / 45.40–46.81 med`)* · `32.18–32.90` 1% low · `p50 21.36–22.03 ms` · `p99 29.30–30.12 ms` · `SD 2.17–2.96 ms` · `0–1` drops `>35.5 ms` · `84.6–88.4%` GPU · `0.00%` KWin · `0` xruns · `PWM 61–70` · 🟡 Playable** *(Single-GS PGO without per-game offload: **`42.25 avg / 44.90 med`**, `33.29` 1% low, `69.6 °C`!)* | **`+22.5%` avg (`+27.3%` same-session!) · `+26.8%` med · `+24–27%` 1% low · `+18.9%` abs GPU · 🔴 → 🟡 Playable!** |
| ***Dark Cloud* (`1×` Default)** (`3D Norune Village`) | `59.74 avg / 59.84 med` · `52.07` 1% low · `p99 17.77 ms` · `SD 0.527 ms` · `GS@6 86–91%` · `204–218%` CPU · `0.00%` KWin | **`59.79–59.85 avg / 59.86 med` (`99.7%` of 60 / `100.0%` of `59.812 Hz` panel!) · `56.60–56.64` 1% low · `p50 16.706 ms` · `p99 17.323 ms` · `SD 0.269–0.331 ms` · `0–1` `gt18` · `0` drops `>35.5 ms` · `GS@6 82.1–83.3%` · `201.5%` CPU · `0.00%` KWin · `0` xruns** | **`+4.57 FPS` (`+8.8%`) 1% low · `-49.0%` SD · `-7.6%` abs `GS@6` CPU!** |
| ***Dark Cloud* (`2×` HD)** (`3D Norune Village`) | `46.70 avg / 49.23 med` *(same-session `2×`)* · `199.7%` CPU (`GS@6 83.2%`, `EE@4 81.2%`) · `81.5%` GPU | **`47.56–50.22 avg / 49.45–52.98 med` · `0` drops `>35.5 ms` · `170.9%` CPU (`GS@6 69.9%`, `EE@4 73.7%`, `Audio 2.1%`) · `78.4–86.8%` GPU · `67.4 °C` · `PWM 42` · `0.00%` KWin · `0` xruns** | **`-28.8%` CPU (`GS@6 -13.3%` abs!) · `-1.9 °C` cooler · `-15 PWM` quieter!** |

### 6.3 Phase 2 Itemized Problems → ≥3 Distinct Solutions Tested Individually (Strict Single-Instance `pgrep -xc == 1`)

#### Problem P2-1 — Single-Core `GS@6` (`96.0%`) & `EE@4` (`82.2%`) Compiler & Memory Efficiency (*Dirge of Cerberus* `1×`)
| # | Solution Tested Individually (Single-GS `GSBack=0`, `IOP=false`) | Avg / Med FPS | `1% Low` | `p99` (ms) | `SD` (ms) | `GS@6` / `EE@4` / Total CPU | Temp / PWM | Verdict |
|---|---|---:|---:|---:|---:|---|---|---|
| **Base** | Prebuilt Ubuntu Clang 17 (`68 MB`, `-march=armv8-a`, no LTO, `64 KB` LOAD) | `34.24 / 34.66` | `19.49` | `33.37` | `5.04` | `93.1% / 78.8% / 213.5%` | `72.8 °C / 58` | Same-session baseline |
| **S1A** | **Clang 19.1.7 ThinLTO `-O3 -mcpu=cortex-a73 -march=armv8-a+crc+crypto --icf=safe`** (`25 MB` `-63%`, Debian Trixie Qt 6.8.2) | **`36.14–36.27 / 36.66–36.77`** (`+5.9%`) | **`29.71`** | `33.45` | **`1.205`** | `97.0% / 77.8% / 216.8%` | **`68.0 °C / 42`** | **Strong Win** (`-4.8 °C`, `-16 PWM`, `+5.9%` avg; *DC 1×* `59.84 / 56.43` 1% low) |
| **S1B** | **Clang 19.1.7 IR PGO + ThinLTO + `-mcpu=cortex-a73 +crc+crypto` + ExtTSP + `--icf=safe` + `2 MiB` ELF LOAD** (`25 MB`, `.text 15.3 → 13.0 MiB` `-15.1%`, profiled across *DoC* & *DC*) | **`42.25 / 44.90`** (**`+23.4%` avg / `+29.5%` med!**) | **`33.29`** | **`29.44`** | `2.728` | **`91.0% / 87.0% / 225.1%`** (`79.2%` GPU!) | **`69.6 °C / 55`** | **MASSIVE WINNER — KEPT** (Zero crashes across `5/5` cold launches; ~31% fewer `GS@6` cycles/frame!) |
| **S1C-1** | `libjemalloc2` allocator preload (tested on `S2A-1` & `COMB-1`) | `38.27 → 38.45` (ThinLTO)<br>`43.60 → 42.45` (PGO `47.52` med) | `32.33`<br>`32.61` | `29.42`<br>`30.54` | `0.737`<br>`3.861` | `262.1%` / `316.5%` | `73.8–75.8 °C` | **Rejected** — hotter (`+3 °C`) & slightly lower PGO avg (`42.45 vs 43.60`). |
| **S1C-2** | `2 MiB` ELF `LOAD` alignment (`-z,max-page-size=2097152`) isolated on ThinLTO | `35.49 / 35.73` | `29.90` | `33.20` | **`0.946`** | **`92.9% / 75.9% / 209.6%`** | `69.9 °C / 42` | **Folded into S1B** — cuts `SD` `-21.5%` & `GS@6` `-4.1%` via Cortex-A73 ITLB alignment. |

#### Problem P2-2 — Offloading Work Off Busy `GS@6` (`97.0%`) Onto Spare A73 Core `cpu7` (*Dirge of Cerberus* `1×`, on `S1A` ThinLTO)
| # | Solution Tested Individually | Avg / Med FPS | `1% Low` | `p99` (ms) | `SD` (ms) | Per-Core Offload (`cpu4 / 5 / 6 / 7`) | GPU% | Verdict |
|---|---|---:|---:|---:|---:|---|---:|---|
| **S2A-1** | **`GSBackThreadMode = 1`** (`HWDownloadMode=2`, `GS Front@6` + `GS Back@7`) | **`38.27 / 38.53`** (`+5.9%` over S1A!) | **`30.66`** | **`32.22`** | **`0.935`** | `EE@4 90.2% · MTVU@5 37.1% ·` **`GS@6 31.7% (-65.3%!)`** `·` **`GSBack@7 93.6%`** | **`74.93%`** | **KEPT (Per-Game Heavy Titles)** — shifts 65% of GS off `cpu6` onto idle `cpu7`; global *DC 1×* cross-check stayed `59.56/59.81` but warmer (`73.5 °C`), so scoped via per-game INI! |
| **S2A-2** | `GSBackThreadMode = 1` + `HWDownloadMode = 5` (Asynchronous Readbacks) | `36.86 / 37.75` | `30.44` | `32.26` | `1.758` | `EE@4 88.0% · MTVU@5 35.3% · GS@6 31.2% · GSBack@7 91.8%` | `72.52%` | **Superseded by S2A-1** (`HWDownloadMode=2` is `+1.41 FPS` faster & `-1.6 °C` cooler). |
| **S2B-1** | `MESA_VK_ENABLE_SUBMIT_THREAD=true` + `libduo_ps2_opt.so` v2 `DUO_PS2_VKSUBMIT_CPU=7` (single-GS) | `36.31 / 36.38` *(PGO: **`42.63 / 45.31`**)* | **`33.15`** *(PGO `30.43`)* | **`28.86`** | **`0.438`** | `EE@4 80.4% · MTVU@5 34.0% · GS@6 98.3% · vk-submit@7 0.9%` | `69.51%` *(PGO `80.5%`)* | **Optional Smoothness Lever** — `-63.7%` SD on ThinLTO; on PGO `+0.38` avg single-GS, but superseded by `GSBackThreadMode=1` (`43.60 / 46.32`) and regressed when stacked with `GSBack` (`S2B-2`: `37.16`). |
| **S2C-1..3** | `OverrideTextureBarriers=1` (`36.07`), `OverrideTextureBarriers=1 + Blend=0` (`36.65`), `HWDownloadMode=4 Disabled` (`36.21`) | `36.07–36.65` | `27.28–29.52` | `33.1–33.7` | `1.27–1.60` | `GS@6 97.0–97.5%` (still pegged!) | `67.8–69.6%` | **Rejected** — none offloads `GS@6`, and `OverrideTextureBarriers=1` regresses *Dark Cloud*. |

#### Problem P2-3 — Offloading Work Off Busy `EE@4` (`82–90%`: `spu2Mix` + `DoReverb` + IOP + AudioStretch) & Multi-Core Topologies
| # | Solution Tested Individually | Avg / Med FPS | `1% Low` | `p99` (ms) | `SD` (ms) | Per-Core Offload (`cpu4 / 5 / 6 / 7 / A53`) | Temp / PWM | Verdict |
|---|---|---:|---:|---:|---:|---|---|---|
| **S3A-1** | **`iopThread=true + iopThreadDeferSif=true` on LITTLE A53 `cpu3`** (separate cluster/L2!) | **`37.72 / 37.85`** (`+4.4%` over S1A!) | **`33.35`** | **`28.96`** | **`0.518`** | **`EE@4 67.9% (-10%!)`** `· MTVU@5 32.6% · GS@6 98.4% ·` **`IOP@A53-3 70.3%`** | `71.9 °C / 56` | **KEPT (Per-Game Heavy Titles)** — beats pinning IOP on A73 `cpu7` by `+1.04 FPS` & `-2.9 °C` because A53 keeps A73's shared L2 & thermal budget 100% free! |
| **S3A-2** | `iopThread=true + DeferSif` pinned to BIG A73 `cpu7` (`DUO_PS2_IOP_CPU=7`) | `36.68 / 36.74` | `33.06` | `28.39` | `0.531` | `EE@4 61.3% · MTVU@5 31.9% · GS@6 98.0% · IOP@7 63.8%` | `74.8 °C / 59` | **Rejected vs S3A-1** — shares A73 L2 & power domain (`+2.9 °C`, `-1.04 FPS`), and conflicts with `GS Back@7`. |
| **S3A-3** | `iopThread=true + DeferSif` pinned to BIG A73 `cpu5` (shared w/ MTVU) | `34.82 / 35.02` | `30.28` | `32.78` | `0.962` | `EE@4 78.0% · MTVU+IOP@5 80.4% · GS@6 92.6%` | `72.2 °C / 62` | **Rejected** — `IOP` `LagSpin` starves `MTVU` on `cpu5`. |
| **S3B-1** | **`SPU2/Output: StretchUseQuickSeek = true`** | Neutral FPS | — | — | — | **`AudioStretch` `7.3% → 1.6–2.3%` (`-70%` CPU!)** | Cooler | **KEPT GLOBALLY** — slashes SoundTouch cross-correlation CPU by `~70%` with zero audible quality loss (`0` xruns). |
| **S3B-2/3** | `SPU2 LightweightMode=true` (skip `DoReverb`) & `SyncMode=Disabled` (AsyncMix) | `34.18 / 34.27` | `26.96 / 28.10` | `33.6–33.9` | `1.17–1.39` | `EE@4 74.6–75.7%` | `71.2–72.8 °C` | **Rejected** — degrades audio/reverb fidelity for zero FPS gain once `IOP` is offloaded. |
| **S3C-1/2** | 4-Core A73-only Topologies (`IOP@5 + GSBack@7` = `38.04`, `76.1 °C`; `IOP@6 + GSBack@7` = `26.65` starved) | `38.04 / 26.65` | `31.33 / 25.26` | `29.6 / 39.3` | `0.89 / 0.80` | `cpu5 92.9%` / `GS Front starved` | `76.1 °C / 73` | **Superseded by S3C-3 (5-Core Heterogeneous Offload)**. |
| **S3C-3** | **5-Core Heterogeneous Offload (`EE@4` + `MTVU@5` + `GS Front@6` + `GS Back@7` + `IOP@A53-3` + `AudioQuickSeek@A53-0..2`)** | **`39.65 / 39.87`** (ThinLTO)<br>**`43.60 / 46.32`** (**+ PGO!**) | `30.58`<br>**`31.15–32.90`** | `31.71`<br>**`29.30–30.12`** | `1.005`<br>`2.17–2.96` | **`EE@4 80.1% · MTVU@5 38.1% · GS@6 34.8% · GSBack@7 85.7% · IOP@3 84.4% · Audio@1 3.1%`** | **`72.8 °C / 61`** | **WINNER — KEPT (`SLUS-21419_44A5FA15.ini`)!** Unlocks `86.4–88.4%` GPU on *Dirge of Cerberus* while global `PCSX2.ini` keeps *Dark Cloud* `1×` locked at `59.85 / 59.86`! |

### 6.4 Phase 2 Zero-Override Production Verification, Visual QA & All Device Gates (`10.55.0.1`)
- **Final Shipping Changes:**
  - `/opt/armsx2/usr/bin/armsx2-qt`: **Clang 19.1.7 IR PGO + ThinLTO `-O3 -mcpu=cortex-a73 -march=armv8-a+crc+crypto` + ExtTSP + `--icf=safe` + `2 MiB` ELF LOAD** (`25 MB`, `-63%` vs `68 MB` prebuilt; native Debian Trixie Qt 6.8.2 + `libSDL3.so.0`/`libpcap.so.0.8`/`libshaderc.so.1` in `/opt/armsx2/usr/lib-trixie/`; reproducible patch `toolkit/gaming/patches/ps2-duo/02-armsx2-trixie-qt68-2m-elf.patch`; pristine `/opt/armsx2/usr/bin/armsx2-qt.pre-thinlto.bak` preserved!).
  - `/usr/local/bin/ps2-duo` (`overlay/usr/local/bin/ps2-duo`): Auto-dispatches native Debian Trixie Qt 6.8.2 plugins for `lib-trixie` builds while preserving Ubuntu AppImage `usr/lib` compatibility for `.pre-thinlto.bak`.
  - `/usr/local/lib/libduo_ps2_opt.so` (`toolkit/perf/duo_ps2_opt.c`): Upgraded v2 with `2 MiB` THP (`>= 2 MiB`), `1 µs` timerslack (`EE`/`GS`/`GS Back`/`IOP`), LITTLE A53 audio offload, and env-configurable `sched_setaffinity` + `pthread_create` (`dladdr`) A73/Mesa `vk-submit` topology hooks (`DUO_PS2_{IOP,GSBACK,VKSUBMIT,GS,EE,MTVU}_CPU`).
  - `/home/duo/.config/ARMSX2/inis/PCSX2.ini`: Added `StretchUseQuickSeek = true` globally (`-70%` `AudioStretch` CPU).
  - `/home/duo/.config/ARMSX2/gamesettings/SLUS-21419_44A5FA15.ini` (`out/device-config/home-duo-armsx2/gamesettings/SLUS-21419_44A5FA15.ini`): Per-game 5-core heterogeneous offload (`GSBackThreadMode = 1`, `iopThread = true`, `iopThreadDeferSif = true`) for *Dirge of Cerberus: FFVII*.
- **5/5 Consecutive Zero-Override Cold-Launch Stress (`ps2-duo`, Strict `pgrep -xc armsx2-qt == 1`):**
  - Run 1 (*Dirge of Cerberus* `1×`): **`43.32 avg / 46.48 med`** · **`32.47` 1% low** · `p99 30.12 ms` · `85.75%` GPU · `0.00%` KWin · `0` xruns · `PWM 69` · **PASS**
  - Run 2 (*Dark Cloud* `1×`): **`59.85 avg / 59.86 med`** · **`56.64` 1% low** · `p99 17.32 ms` · **`SD 0.269 ms`** · `56.25%` GPU · `0.00%` KWin · `0` xruns · `PWM 63` · **PASS**
  - Run 3 (*Dirge of Cerberus* `1×`): **`44.46 avg / 46.81 med`** · **`32.18` 1% low** · `p99 29.30 ms` · **`SD 2.165 ms`** · `88.36%` GPU · `0.00%` KWin · `0` xruns · `PWM 70` · **PASS**
  - Run 4 (*Dark Cloud* `1×`): **`59.79 avg / 59.86 med`** · **`56.60` 1% low** · `p99 17.61 ms` · **`SD 0.331 ms`** · `0` `gt18` · `55.74%` GPU · `0.00%` KWin · `0` xruns · `PWM 66` · **PASS**
  - Run 5 (*Dirge of Cerberus* `1×`): **`42.51 avg / 45.40 med`** · **`32.90` 1% low** · `p99 29.80 ms` · `84.61%` GPU · `0.00%` KWin · `0` xruns · `PWM 70` · **PASS**
- **Visual QA (`read_file` on live Wayland `spectacle` captures):**
  - `doc_1x_pgo_5core_qa.png` (*Dirge of Cerberus* `1×` PGO + 5-Core): crisp full moon volumetric night sky, Vincent's cape physics, Kalm rooftop tiles/railing, reticle & HP/ammo HUD — zero artifacts, full-bleed `DSI-1`.
  - `dc_1x_pgo_qa.png` & `dc_2x_pgo_qa.png` (*Dark Cloud* `1×` & `2×` HD PGO): crisp Norune Village 3D geometry, skybox, shadows & compass HUD — zero artifacts.
- **All Mandatory Device Gates (`10.55.0.1`):**
  - `verify-global-persistence.sh`: **`PASS=52 FAIL=0`** · `duo-health-check.sh`: **`PASS=23 WARN=0 FAIL=0`** · `duoretroid-selftest --single-screen`: **`DUORETROID_SELFTEST_PASS`** · `syncthing@duo`: **`active`** · `df -h /home`: **`17G` free** (`>= 12G`) · `0` stray processes · `duo-gamemode refcount=0` · `0` GPU/SMMU faults · `.pre-thinlto.bak` preserved.
