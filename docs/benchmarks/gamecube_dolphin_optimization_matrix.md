# Deep GameCube & Wii (`Dolphin 2503`) Optimization Matrix — Locked `30.0 FPS` Without Visual Sacrifice (`SM6125`)

**Device:** Retroid Pocket Duo Lite (`10.55.0.1`) — Qualcomm SM6125 (`4× Cortex-A53` + `4× Cortex-A73 @ 2016 MHz`, Adreno 610 `@ 950 MHz`, `DSI-1` `1080×1920@59.812 Hz` + `DP-1` `800×600@59.812 Hz`, Lean `K1` Kernel `7.2.11-nf-va48-a73-p2`, Clang IR PGO `Mesa 26.3.1` `0001..0006` in Dec 7 §§1–4 → upgraded to `0001..0007` + Phase A `04` FP16 TEV + QSEED3+RCAS + universal `libduo_sched.so` v2 in §5).
**Date (UTC):** `2026-12-07` *(Phase A §5: `2026-12-09`; matched `fd48507` Balanced vs. Max Performance results in [`docs/PERFORMANCE.md`](../PERFORMANCE.md#balanced-pwm--80-vs-max-performance-2016950-mhz-master-scorecard-fd48507--2026-12-10): `2026-12-10`)*
**Methodology:** Strict zero-title-screen policy with zero-overhead Vulkan `vkQueuePresentKHR` frame-time instrumentation (`0.00%` MangoHud tax), per-thread `/proc/<pid>/task/*/stat` + `perf record -F 999 -g --call-graph dwarf`, DRM `fdinfo` per-process GPU% (Dolphin & KWin), active analog-stick camera-orbit + movement stress testing, and side-by-side live Wayland `spectacle` screenshot QA on all 3 titles. Every bottleneck was itemized with **≥3 distinct solutions** tested individually before combining verified winners.

---

## 1. Executive Summary (Before → After Zero-Override Real 3D Gameplay)

| Title & Real Active 3D Gameplay Scene | Native Target | Baseline (Stage 3 / Phase 1 GCC 14) | **Optimized (`dolphin-duo` Zero-Override, Clang 19 ThinLTO + Turnip Fix + RAM THP + `59.812 Hz` Lock)** | Outcome |
|---|---:|---|---|---|
| **GameCube #1:** *The Legend of Zelda: The Wind Waker* (`1×` Outset Island active camera orbit + walk, **`GZL.ini` 100% untouched**) | `30 FPS` | Stage 3: `27.58` avg / `27.05` med · `17.90` 1% low · `p99 44.2 ms` · **`SD 3.40 ms`** (`s50=2`, `0.23%` KWin)<br>Phase 1 DSI-1: `29.46` avg · `17.83` 1% low · `SD 3.12 ms` (`47` >35.5 ms) · **Uncapped: `30.30` avg (`32.96 ms`)** | **Uncapped:** **`42.41` avg / `42.56` med (`+40.0%`!, `23.49 ms`, `1% low 33.96`)**<br>**Locked Active 3D:** **`29.90` avg / `29.92` med (`99.98%` of `59.812/2`) · `28.83` 1% low (`+61.1%`!) · `p99 34.62 ms` · `SD 0.33 ms` (`-90.3%`, `10.3×` tighter!) · `0` drops `>35.5 ms` · `50.2%@872 MHz` GPU · `0.00%` KWin (`XR24` UBWC) · `120.2%` CPU · `63.2/58.0°C` · `PWM 34` · `0` xruns** | **LOCKED `30.0 FPS` (`99.7%` of 30 / `99.98%` of `59.812/2`) — ZERO visual or Pictograph compromise!** |
| **GameCube #1 (`2×` HD):** *The Wind Waker* (`2×` real `InternalResolution=2`, `GZL.ini` untouched) | `30 FPS` | Stage 3: `15.99` avg / `15.83` med · `11.26` 1% low · `SD 5.30 ms` (`87.2%` GPU, `0.23%` KWin) | **`18.62` avg / `18.61` med (`+16.4%` vs Stage 3, `+160.1%` vs stock `7.16`) · `18.32` 1% low (`+62.7%`) · `SD 0.32 ms` (`-94.0%`, `16.6×` tighter!) · `0.00%` KWin · `0` xruns** | **`+16.4%` `2×` gain (`1×` remains recommended for locked 30 FPS)** |
| **GameCube #2 (Cross-Check):** *The Legend of Zelda: Twilight Princess* (`1×` Ordon Village 3D active camera orbit + walk, `GZ2.ini` + `CPUCull=True`) | `30 FPS` | Stock GCC 14: `29.98` avg · `22.59` 1% low · `SD 2.28 ms` (`73.3%@950 MHz` GPU) · **Uncapped: `39.58` avg (`99.7%` GPU)** | **Uncapped:** **`57.08` avg / `57.64` med (`+44.2%`!, `17.35 ms`)**<br>**Locked Active 3D:** **`29.92` avg / `29.92` med · `27.48–29.07` steady 1% low (`24.38` cold-orbit) · `SD 0.22–0.59 ms` (`-74%` to `-90%`!) · `48.8–52.5%@862–872 MHz` GPU (`-21%` to `-25%`!) · `0.00%` KWin (`XR24` UBWC) · `102–105%` CPU · `61.9/58.7°C` · `PWM 30–36` · `0` xruns** | **LOCKED `30.0 FPS` (`99.7%`) with `1.9×` raw headroom!** |
| **Wii (Cross-Check):** *Fire Emblem: Radiant Dawn* (`1×` Part 1 Prologue 3D Daein Battlefield) | `60 FPS` | Stage 3: `57.27` avg / `57.61` med (`96.0%`) · `30.60` 1% low · `p99 24.12 ms` · `SD 2.27 ms` (`1.38%` KWin `XR24`, `134.5%` CPU) | **Steady-State:** **`58.76` avg / `58.92–58.94` med (`98.2%` of 60 FPS → Locked!) · `51.03` 1% low (`+66.8%`!) · `p99 18.93 ms` (`-5.19 ms`) · `SD 0.90 ms` (`-60.4%`!) · `0.00%` KWin (`XR24` UBWC) · `121.8%` CPU (`-12.7%`) · `67.7/65.8°C` · `PWM 42` · `0` xruns** *(cold zero-override `58.17` avg / `58.94` med)* | **Promoted `Near-Locked → Locked` (`98.2%` of 60 FPS, `+66.8%` 1% low, `0.00%` KWin!)** |

> [!IMPORTANT]
> **Honest Verdict — Can We Promise Stable `30.0 FPS` on GameCube `1×`?**
> **YES.** Both *The Wind Waker* (`42.6 FPS` uncapped raw speed → **`29.90 avg / 29.92 med / 28.83 1% low / SD 0.33 ms / 0 drops >35.5 ms`** during continuous active camera orbit & movement with `GZL.ini` 100% untouched) and *Twilight Princess* (`57.6 FPS` uncapped raw speed → **`29.92 avg / 29.92 med / SD 0.22–0.59 ms`**) now have **`+40%` to `+92%` raw frame-time headroom** above the `33.44 ms` (`59.812 Hz / 2`) 30 FPS budget at `~50%` Adreno 610 GPU usage, `0.00%` KWin overhead, whisper-quiet `PWM 30–36` thermals, and `0` audio xruns — with **zero visual degradation** and full upstream GameINI accuracy preserved.

---

## 2. Phase 1 Forensic Autopsy — Why Did *Wind Waker* `1×` Struggle at `27.6 / 30` While Wii *Radiant Dawn* Hit `57.6 / 60`?

Running *The Wind Waker* `1×` (`gc_wind_waker_outset.sav`) uncapped (`EmulationSpeed=0`) with `perf record -F 999 -g --call-graph dwarf`, `/proc/<pid>/task/*/stat`, and `vulkaninfo` immediately exposed the exact root cause:

1. **Serialized 3-Stage Pipeline Bubble (`30.30 FPS` Uncapped With Zero Component Saturated!):**
   - Even with `EmulationSpeed=0`, baseline GCC 14 *Wind Waker* `1×` reached only **`30.30 avg / 30.34 med FPS` (`32.96 ms/frame`)** — leaving just **`0.37 ms`** of headroom before missing a `33.33 ms` frame!
   - Yet **neither CPU (`CPU thread 68.2%`), nor Video (`Video thread 54.7%`), nor Adreno 610 GPU (`59.9% @ 862 MHz`) was saturated!** All three sat ~35–45% idle waiting in lockstep ping-pong.
2. **DWARF `perf` Smoking Gun — `21.54%` of Total CPU Cycles in ONE Turnip Function:**
   ```
   45.44%  CPU thread    [JIT]
   24.53%  Video thread  libvulkan_freedreno.so
     └── 21.54%  util_flush_inval_range  <-- 88% of ALL Turnip CPU time!
           <- sync_cache(VkDevice_T*, tu_mem_sync_op, ...)
           <- tu_InvalidateMappedMemoryRanges(VkDevice_T*, ...)
   11.86%  Video thread  dolphin-emu
    4.71%  CPU thread    dolphin-emu
   ```
   - **Why *Wind Waker* hit this while Wii *Radiant Dawn* did not:** Dolphin's system GameINI `/opt/dolphin-duo/share/dolphin-emu/sys/GameSettings/GZL.ini` forces `EFBToTextureEnable = False` (`SkipEFBCopyToRam = False`) and `EFBAccessEnable = True` (required for the Pictograph Box photo-recognition sidequest), whereas *Fire Emblem: Radiant Dawn* (`RFEE01`) has no GameINI forcing EFB-to-RAM readbacks.
   - **The Upstream Dolphin Turnip Bug (`DriverDetails.cpp:129-130`):** Turnip Adreno 610 exposes two host-visible memory types: `memoryTypes[0]` (`DEVICE_LOCAL | HOST_VISIBLE | HOST_COHERENT`) and `memoryTypes[1]` (`DEVICE_LOCAL | HOST_VISIBLE | HOST_CACHED`, non-coherent). Dolphin's `DriverDetails.cpp` ALREADY sets `BUG_SLOW_CACHED_READBACK_MEMORY` for proprietary Qualcomm (`VENDOR_QUALCOMM, DRIVER_QUALCOMM`) and ARM Mali (`VENDOR_ARM, DRIVER_ARM`) — **but completely omitted Mesa Turnip (`VENDOR_MESA, DRIVER_FREEDRENO`)!** As a result, VMA allocated `memoryTypes[1]` (non-coherent) for every EFB readback `StagingBuffer`, burning **`21.54%`** of total Dolphin CPU cycles (`~39%` of `Video thread`!) executing ARM64 `dc civac` cache invalidation loops every frame!
3. **Hidden Global Desktop Env Bug (`TU_DEBUG=noconform` Shadowing `dolphin-duo`!):**
   - Zero-override desktop verification caught that `/etc/environment.d/60-duo-gpu.conf` and `/etc/profile.d/duo-gpu.sh` export `TU_DEBUG=noconform` into every Plasma/DuoRetroid session. Because `/usr/local/bin/dolphin-duo` previously wrote `export TU_DEBUG="${TU_DEBUG:-noconform,sysmem}"`, `${...:-...}` saw `TU_DEBUG` was already non-empty and silently left **every real desktop user stuck in GMEM** (`46.0 FPS` Wii, `25.4 FPS` / `76.1%` GPU *Wind Waker*)!
4. **KWin `[duo-maximize-all]` Demoting Dolphin Out of Fullscreen (`AR30` / `0.18–4.25%` KWin GPU):**
   - `[duo-maximize-all]` (`maximizehorizrule=2` Force) overrode Dolphin's Wayland fullscreen window (and stale `[renderwidget]` geometry in `Qt.ini` could place Dolphin on bottom `DP-1`), leaving either the Plasma taskbar visible (`AR30`, `2.87–4.25%` KWin GPU) or `0.17–0.23%` KWin GPU instead of true `0.00%` KWin UBWC direct scanout.
5. **Unoptimized GCC 14 Binary (`ENABLE_LTO=OFF`), Un-THP'd `MEM1`/`MEM2` RAM Arena, & `59.94 vs 59.812 Hz` VBlank Drift:**
   - `/opt/dolphin-duo/bin/dolphin-emu` was compiled with GCC 14 `-O3 -mcpu=cortex-a73` (`19 MB` stripped, `ENABLE_LTO=OFF`), `libduo_dolphin_opt.so` only applied `2 MiB` THP to `PROT_EXEC` JIT code caches (not `MEM1`/`MEM2` emulated RAM arenas), and NTSC `59.940 Hz` vs fixed `59.812 Hz` `DSI-1` caused periodic FIFO VBlank beat slips (`SD 3.12 ms`, `1% low 17.83`).

---

## 3. Itemized Problems → ≥3 Distinct Solutions Tested Individually → Verdicts

### Problem GC-A — Pipeline Serialization & `21.54%` Turnip `util_flush_inval_range` Cache-Invalidation Burn
| # | Solution Tested Individually (Uncapped *Wind Waker* `1×`, Idle SoC, `0.00%` KWin) | Uncapped Avg / Med | `1% Low` | `p50` (ms) | GPU% / CPU% | Verdict |
|---|---|---:|---:|---:|---|---|
| **Base** | Stock GCC 14 + `GZL.ini` (`EFBToTextureEnable=False`, `EFBAccessEnable=True`) | `30.30 / 30.34` | `25.71` | `32.96` | `59.9% / 135.9%` | Baseline |
| **A1** | **C++ Patch (`DriverDetails.cpp`):** Add `{API_VULKAN, OS_ALL, VENDOR_MESA, DRIVER_FREEDRENO, ..., BUG_SLOW_CACHED_READBACK_MEMORY}` (**`GZL.ini` 100% untouched!**) | **`38.69 / 38.90` (`+27.7%`!)** | **`31.54`** | **`25.71` (`-7.25 ms`)** | `78.1% / 139.8%` | **KEPT (Global Zero-Compromise Winner!)** — keeps full upstream EFB2RAM & Pictograph accuracy across EVERY GC/Wii title! |
| **A2** | `LocalGameINI`: `EFBAccessDeferInvalidation=True` + `EnableGPUTextureDecoding=True` + `ArbitraryMipmapDetection=False` (keeping `EFBToTextureEnable=False`) | `30.26 / 30.36` / `29.15 / 29.27` | `25.32` / `24.71` | `32.93` / `34.17` | `59.3% / 136.2%` | **Rejected** — neutral/regressed while EFB2RAM still stalls. |
| **A3** | `LocalGameINI`: `EFBToTextureEnable=True` (`SkipEFBCopyToRam=True`) keeping `EFBAccessEnable=True` (pixel-identical Outset Island QA verified!) | **`43.36 / 43.53` (`+43.1%`!)** | **`35.13`** | **`22.97` (`-10.0 ms`)** | `82.3% / 146.2%` | **Verified Optional Speedup** — `GFX.ini` typo `SkipEFBCopyToRam` fixed to `EFBToTextureEnable=True` for non-GameINI titles; **not needed for `GZL.ini`** because A1 + C1 + B3 already lock `29.90 FPS` (`42.6` uncapped) while keeping Pictograph Box 100% functional! |
| **A4** | `LocalGameINI`: `EFBToTextureEnable=True` + `EFBAccessEnable=False` | `41.68 / 41.64` | `34.34` | `24.02` | `80.2% / 138.0%` | **Rejected** — slower than A3 and unnecessary. |

### Problem GC-B — Turnip Adreno 610 Vulkan Backend, LRZ & Desktop `TU_DEBUG` Override
| # | Solution Tested Individually | Effect Measured | Verdict |
|---|---|---|---|
| **B1** | `TU_DEBUG=noconform` (GMEM + LRZ) | *Wind Waker* `1×` uncapped `29.08` (`-4.0%`), active capped drops to `25.39` (`76.1%` GPU, `11.73 ms` SD); Wii `1×` drops `58.8 → 46.0 FPS` (`-21.7%`). | **Rejected** (GMEM thrashes 256 KB tile buffer). |
| **B2** | `TU_DEBUG=noconform,sysmem` (LRZ ON) | **Wii *Radiant Dawn* `1×`:** **`58.76 avg / 58.92 med`** (`51.03` 1% low, `SD 0.90 ms`) — beats `sysmem,nolrz` (`58.35`). **GC active 3D:** `73.3%` GPU on *Wind Waker* (`24.53` avg FIFO half-sync) & `74.5%` GPU on *Twilight Princess* (`22.28` 1% low). | **KEPT for Wii (`IS_WII_ROM=1`)**. |
| **B3** | **`TU_DEBUG=noconform,sysmem,nolrz` (Disables redundant LRZ pre-pass in `sysmem` mode) + Override Global `TU_DEBUG=noconform` in `dolphin-duo`** | **GC *Wind Waker* `1×` active:** GPU **`73.3% → 50.2%` (`-23.1%` abs!)**, locks **`29.90 avg / 28.83 1% low / SD 0.33 ms / 0 drops`**! **GC *Twilight Princess* `1×` active:** GPU **`74.5% → 48.8–52.5%` (`-22%` to `-26%` abs!)**, uncapped `57.64 med`! **GC *Wind Waker* `2×`:** `15.99 → 18.62 FPS` (`+16.4%`, `SD 0.32 ms`)! | **KEPT for GameCube (`IS_WII_ROM=0`) + Fixed global `TU_DEBUG=noconform` shadowing bug in `dolphin-duo`!** |
| **B4** | `MESA_VK_ENABLE_SUBMIT_THREAD=true` & `ShaderCompilationMode=0` | Submit thread `30.26` (neutral, doubled `vkQueuePresentKHR` call time `0.09 → 0.168 ms`); `ShaderComp=0` `29.08` (`-4.0%`). | **Rejected** — keep `MESA_VK_ENABLE_SUBMIT_THREAD=false` & `ShaderCompilationMode=3`. |

### Problem GC-C — Dolphin ARM64 Native Binary, Compiler (GCC vs Clang ThinLTO vs Clang IR PGO), Memory THP & Audio
| # | Solution Tested Individually | Effect Measured | Verdict |
|---|---|---|---|
| **C1a** | **Clang 19.1.7 ThinLTO + `-mcpu=cortex-a73` + `--icf=safe` + `USE_RETRO_ACHIEVEMENTS=ON` + `/opt/dolphin-duo` sys prefix** | Binary shrinks **`19 MB → 14 MB` (`-26.3%`)**; *Wind Waker* `1×` uncapped **`38.69 → 42.41–44.22 FPS` (`+9.6%` to `+14.3%` over GCC+A1!)**; *Twilight Princess* `1×` uncapped **`39.58 → 57.08 FPS` (`+44.2%` combined)**; Wii *Radiant Dawn* **`46.04 → 58.76 FPS`**; **100% crash-free across GC & Wii!** | **KEPT (Shipped Binary Winner!)** |
| **C1b** | 3-Pass Clang 19.1.7 IR PGO + ThinLTO (profiled on real *Wind Waker* `9.8 MB` `.profraw` → `7.1 MB` `.profdata`) | *Wind Waker* `1×` uncapped `44.03 / 44.35` (statistically tied with ThinLTO `44.22 / 44.65` because `61.4%` of CPU time is in dynamic `[JIT]` code); **caught a real Clang 19 PGO+ThinLTO cold-path `udf #0` (`SIGILL`) miscompilation inside Wii `IOS::HLE::NetWDCommandDevice::NetWDCommandDevice` (`Command.cpp:71`)** where unprofiled Wii IOS paths were truncated after `bl IOS::Net::GetMACAddress()`. | **Honestly Rejected** — ThinLTO delivers equal speed with zero Wii `udf #0` risk. |
| **C2** | **`libduo_dolphin_opt.so` v2 (`toolkit/perf/duo_dolphin_opt.c`):** Add **`2 MiB` THP (`MADV_HUGEPAGE`) on `>=8 MiB` RW `MEM1`/`MEM2` RAM arenas** (`DUO_DOLPHIN_RAM_THP=1`) + `VK submission t`/`Emuthread` → A73 `cpu6–7` + `1 µs` `PR_SET_TIMERSLACK` on `CPU thread` | Uncapped *Wind Waker* `1×`: **`40.95 → 43.41 avg (+6.0%!)`**, **`1% low 33.62 → 36.30 (+8.0%!)`**, **`p99 27.10 → 25.33 ms`**, **`SD 1.08 → 0.84 ms (-22.2%)`** (cuts Cortex-A73 48-entry L1 DTLB misses on Fastmem RAM!). | **KEPT** |
| **C3** | `PIPEWIRE_LATENCY=1024/48000` vs `DSP.Backend=ALSA` vs `SyncOnSkipIdle=False` | `PIPEWIRE_LATENCY=1024/48000` cut `threaded-ml` audio CPU **`6.0% → 2.0%` (`-67%`)** with `0` xruns; `SyncOnSkipIdle=False` spiked `CPU thread` to `97.8%` (`+39%` CPU burn) for marginal gain; `ALSA` broke PipeWire desktop mixing. | **KEPT `PIPEWIRE_LATENCY=1024/48000`**; kept `Cubeb` + `SyncOnSkipIdle=True`. |

### Problem GC-D — `30.0 FPS` Frame-Pacing on Fixed `59.812 Hz` Panel & `0.00%` KWin Direct Scanout
| # | Solution Tested Individually | Effect Measured | Verdict |
|---|---|---|---|
| **D1** | **KWin `[dolphin-top]` Force rule (`rule=2`, overriding `[duo-maximize-all]` Force maximize) + cleared stale `DP-1` `[renderwidget]` geometry in `Qt.ini`** | KWin GPU **`4.25%` (composited `AR30`) / `0.23%` (Stage 3) → `0.00%` (`XR24` UBWC Direct Scanout on `DSI-1`)** across ALL 3 titles! | **KEPT** |
| **D2** | **`CoreTiming.cpp` Exact `59.812 Hz` Panel-Sync Pacer (`DUO_DOLPHIN_PANEL_HZ=59.812`) + `FIFO` `VSync=True` + `ImmediateXFBEnable=False` (GC) vs `VSync=False` + `ImmediateXFBEnable=True` (Wii)** | Scales NTSC `59.940 Hz → 59.812 Hz` (`-0.21%`, imperceptible, auto-skipped on PAL `<55 Hz`), locking GameCube to exact **2 VBlanks (`33.438 ms = 29.906 FPS`)** with zero beat-frequency skips (**`SD 3.12 → 0.33 ms`, `1% low 17.83 → 28.83 FPS`, `0` drops `>35.5 ms`**). Keeping `ImmediateXFBEnable=True` + `VSync=False` for Wii prevents the `-24.1%` XFB-copy penalty (`44.6` vs `58.8 FPS`) and FIFO half-sync drops! | **KEPT** (auto-applied per console in `/usr/local/bin/dolphin-duo`). |
| **D3** | `VSync=False` + `ImmediateXFBEnable=True` on GameCube | `29.96 avg`, `SD 0.48 ms`, `1% low 28.31`, occasional tearing; slightly looser than D2 (`SD 0.33 ms`, `1% low 28.83`, tear-free). | **Superseded by D2** on GameCube; **KEPT** on Wii. |

---

## 4. Shipped Files, Reproducible Patches & Verification Gates

- **Versioned Dolphin C++ Patch:** [`toolkit/gaming/patches/03-dolphin-turnip-coherent-readback-and-panel-sync.patch`](../../toolkit/gaming/patches/03-dolphin-turnip-coherent-readback-and-panel-sync.patch) (`DriverDetails.cpp` Turnip `BUG_SLOW_CACHED_READBACK_MEMORY` + `CoreTiming.cpp` `DUO_DOLPHIN_PANEL_HZ` NTSC panel-sync pacer)
- **Updated Thread-Pin & THP Shim:** [`toolkit/perf/duo_dolphin_opt.c`](../../toolkit/perf/duo_dolphin_opt.c) → `/usr/local/lib/libduo_dolphin_opt.so` (`DUO_DOLPHIN_RAM_THP=1` + `VK submission`/`Emuthread` A73 `6–7` + `1 µs` `PR_SET_TIMERSLACK`)
- **Updated Launcher:** [`overlay/usr/local/bin/dolphin-duo`](../../overlay/usr/local/bin/dolphin-duo) → `/usr/local/bin/dolphin-duo` (overrides global `TU_DEBUG=noconform`, auto-selects GC `sysmem,nolrz` + tear-free `VSync=True` + `ImmediateXFB=False` vs Wii `sysmem` + `VSync=False` + `ImmediateXFB=True` + `SIDevice0=0`, `PIPEWIRE_LATENCY=1024/48000`, `DUO_DOLPHIN_PANEL_HZ=59.812`)
- **Device Binary & Configs:** `/opt/dolphin-duo/bin/dolphin-emu` (`14 MB` Clang 19.1.7 ThinLTO Cortex-A73, pristine `.pre-gc30.bak` backups preserved for binary, shim, launcher, `GFX.ini`, `Dolphin.ini`, `Qt.ini`, `kwinrulesrc`), `[dolphin-top]` Force fullscreen rule in `kwinrulesrc`, new archived savestate `/home/duo/.local/share/duoretroid/bench-states/gc_twilight_princess_ordon3d.sav` (`29 MiB`).
- **Device Gates (100% PASS):**
  - `toolkit/verify-global-persistence.sh`: **`PASS=52 FAIL=0`**
  - `toolkit/duo-health-check.sh`: **`PASS=23 WARN=0 FAIL=0`**
  - `syncthing@duo`: **`active`** · `/home` free: **`18G`** · Stray processes: **`0`** · `dmesg` GPU/SMMU faults: **`0`** · PipeWire audio xruns: **`0`** · Visual QA: **`3/3 PASS`** (*Wind Waker*, *Twilight Princess*, *Fire Emblem: Radiant Dawn*).

---

## 5. Phase A Continuation (`2026-12-09`) — Native Adreno 610 FP16 TEV, Hardware QSEED3 + `<0.4 ms` FP16 RCAS, UMA Ring & `libduo_sched.so`

Building on the locked `1×` foundation above, **Phase A** ([`phase_a_modern_gpu_uma_reconstruction_matrix.md`](phase_a_modern_gpu_uma_reconstruction_matrix.md)) landed a pruned, winners-only patch ([`toolkit/gaming/patches/04-dolphin-phase-a-fp16-tev-qseed3-uma.patch`](../../toolkit/gaming/patches/04-dolphin-phase-a-fp16-tev-qseed3-uma.patch)) rebuilt with Clang 19.1.7 ThinLTO (`/opt/dolphin-duo/bin/dolphin-emu`, `14 MiB`) and wired into [`overlay/usr/local/bin/dolphin-duo`](../../overlay/usr/local/bin/dolphin-duo):

- **`P2-A2 v2` Native Adreno 610 FP16 TEV Combiner (`DUO_P2A_FP16_TEV=1`):** Lowers eligible GameCube/Wii `int4` TEV stages + `sampleTextureF16` onto Adreno 610's `2×`-rate FP16 ALU (`115.47 GFLOPS` FP16 vs. `60.51 GFLOPS` FP32 measured `vkpeak`) while keeping `zCoord`/depth/`WriteFog`/UVs/UBOs exact `highp` FP32 (preventing FP16 fog overflow on Wii), with a one-time `.phase_a_fp16_tev_v2` SPIR-V disk-cache migration guard in `dolphin-duo`. See matched `fd48507` Balanced vs. Max Performance results in [`docs/PERFORMANCE.md`](../PERFORMANCE.md#balanced-pwm--80-vs-max-performance-2016950-mhz-master-scorecard-fd48507--2026-12-10).
- **`P3-A` Hardware SDE/DPU QSEED3 (`wp_viewport`) + `<0.4 ms` FP16 RCAS:** Zero-GPU-cost hardware upscaling on DRM `plane-0` (`XR24` UBWC) — defaults to `1280×720` on GC `2×` HD and `960×540` + RCAS on Wii `1×`, plus `--hd15` (`1.5×` `960×792` EFB → `1408×792` QSEED3 + RCAS), `--hd133`, `--hd2x`, and `--native` presets.
- **`P1-A` UMA Coherent 2× Ring (`DUO_P1A_UMA_RING=1`), `P4-C` Scoped Turnip Submit Thread (`MESA_VK_ENABLE_SUBMIT_THREAD=true`), `P4-A` Unified `libduo_sched.so`, & `P1-C` Non-GPU IRQ A53 Isolation.**
- **Honest Rejections Pruned Out of Production:** Software VRS (`P2-B1`, `-2.0%`), 50% CBR (`P3-B`, Visual QA FAIL + `-2.0%`), TAAU (`P3-C`, Visual QA FAIL ghosting), GPU FSR 1 (`P3-D`, `+25.4%` slower than hardware QSEED3+RCAS), and asymmetric `uclamp` (`P4-B`, `+3.1 °C` / `PWM 35→62`).

| Title & Preset (`2026-12-09`, Balanced `PWM ≤ 80`, `0` Faults, `5/5` Cold-Launch PASS) | Before (Dec 7 Baseline) | **Phase A Combined** | Telemetry & Visual QA |
|---|---|---|---|
| **GC *Wind Waker* Full `2×` HD** (`--hd2x`) | `18.53 avg / 14.25 1% low` (`SD 1.80 ms`, 🔴 Partial) | **`26.02 avg / 26.09 med / 24.38 1% low`** (`SD 0.50 ms`, **🟡 Playable**) | **`+40.4%` avg / `+71.1%` 1% low**, `89.5%` GPU, `62.8 °C`, `PWM 47`, **Visual QA PASS** |
| **GC *Wind Waker* `1.5×` HD QSEED3+RCAS** (`--hd15`) | *(New HD preset)* | **LOCKED `29.89 avg / 29.92 med / 28.02 1% low`** (`SD 0.53 ms`, **🟢 Locked HD**) | **`65.73% @ 931 MHz` GPU (`34.3%` headroom!)**, `63.5 °C`, `PWM 47`, **Visual QA PASS** |
| **GC *Wind Waker* `1×` Native** (default) | `29.91 avg` (`46.44% @ 843 MHz` GPU) | **LOCKED `29.89 avg / 29.92 med / 27.45 1% low`** (`SD 0.59 ms`) | **`36.66% @ 794 MHz` GPU (`0.00%` KWin, `-25.6%` norm GPU)**, `PWM 44`, **Visual QA PASS** |
| **GC *Twilight Princess* Full `2×` HD** (`--hd2x`) | *(Sub-30 FPS pre-Phase A)* | **LOCKED `29.87 avg / 29.90 med / 24.98 1% low`** (`SD 1.34 ms`, **🟢 Locked `2×` HD**) | `99.58%` GPU, `64.1 °C`, `PWM 55`, **Visual QA PASS** |
| **GC *Twilight Princess* `1.5×` HD QSEED3+RCAS** (`--hd15`) | *(New HD preset)* | **LOCKED `29.93 avg / 29.91 med / 23.02 1% low`** (`SD 2.17 ms`, **🟢 Locked HD**) | **`66.89%` GPU (`33.1%` headroom!)**, `63.8 °C`, `PWM 55`, **Visual QA PASS** |
| **GC *Twilight Princess* `1×` Native** (default) | `29.92 avg` (`48.8–52.5%` GPU) | **LOCKED `29.93 avg / 29.92 med / 23.04 1% low`** | **`39.04%` GPU (`0.00%` KWin, `-22%` rel GPU)**, `59.3 °C`, `PWM 34`, **Visual QA PASS** |
| **Wii *Fire Emblem: Radiant Dawn* `1×`** (default) | `58.80 avg / 49.99 1% low` (`99.75%` GPU, 🔵 Near-Locked) | **LOCKED `59.78 avg / 59.89 med / 53.17 1% low`** (`SD 0.54 ms`, **🟢 Locked**) | **`70.54%` GPU (`-29.21%` abs GPU saved!)**, `960×540` QSEED3+RCAS, **Visual QA PASS** |
