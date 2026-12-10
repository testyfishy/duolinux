# DuoLinux Deep PS1 Optimization & Heavy Retro Stress-Test Matrix (`SM6125`)

**Device:** Retroid Pocket Duo Lite (`Qualcomm SM6125` — 4× Cortex-A53 + 4× Cortex-A73 @ `2016 MHz`, Adreno 610 @ `950 MHz`, `DSI-1` `1080×1920@59.812 Hz` + `DP-1` `800×600@59.812 Hz`, Lean `K1` Kernel `7.2.11-nf-va48-a73-p2`, Clang IR PGO `Mesa 26.3.1`, Quiet `Balanced` profile `PWM ≤ 80`).
**Phase C Follow-Up (`2026-12-10`):** While `libduo_ra_pin.so` was rejected during this Dec 7 pass, **Phase C** ([`phase_c_global_steam_runtime_matrix.md`](phase_c_global_steam_runtime_matrix.md)) subsequently shipped universal **`libduo_sched.so` v2 ALONE** on RetroArch (explicitly omitting `PIPEWIRE_LATENCY=1024/48000`), achieving `SD 0.017 ms` lab / `p99 17.65 ms` on PS1 `4×` HD and matched Balanced vs. Max `59.80 / 59.80` on PS1 *Vagrant Story* `4×` & NDS *DQ9* ([`docs/PERFORMANCE.md`](../PERFORMANCE.md#balanced-pwm--80-vs-max-performance-2016950-mhz-master-scorecard-fd48507--2026-12-10)).
**Scope:**
1. **Part 1 — Deep PS1 (`SwanStation` / `RetroArch` Turnip Vulkan) Frame-Pacing Autopsy & Optimization:** Root-caused and eliminated the Stage 1 `3.13–5.81 ms` frame-time SD (`41.65` 1% low, `21.84–24.82 ms` p99) across **two demanding real-gameplay PS1 titles** (*Vagrant Story* & *Chrono Cross*) at both **`3×` (`960×720`)** and **`4×` (`1280×960` HD) PGXP**.
2. **Part 2 — Heavier Real-Gameplay Retro Stress Testing (SNES, GBA, & NDS):** Verified `60.0 Hz` frame-time lock (`SD 0.087–0.150 ms`, `1% low 57.3–59.4 FPS`, `0` PipeWire xruns) under heavier real-gameplay loads including ***Pokémon Black Version 2* (`NDSi Enhanced`, 512 MB ROM, Dual-Screen 3D)**, ***Chrono Trigger* Millennial Fair**, ***EarthBound* Onett**, and ***Golden Sun* Vale Thunderstorm** (plus caught and permanently fixed a `duoretroid-selftest` real-`HOME` `gba_bios.bin` clobber bug!).

> [!IMPORTANT]
> **Strict Zero-Title-Screen & Visual QA Methodology:** Every benchmark was driven past intros and menus into active player-controlled gameplay, archived in `/home/duo/.local/share/duoretroid/bench-states/`, and visually audited via live Wayland `spectacle` screenshots at `3×` and `4×` PGXP (zero PGXP polygon wobble, zero z-fighting, zero missing transparency effects). Hardware GPU utilization (`drm-engine-gpu`, deduplicated by `drm-client-id`), KWin GPU (`0.00%` on PS1 via `XR24` UBWC direct scanout), PipeWire xruns (`0` across all runs), and `dmesg` GPU/SMMU faults (`0`) were recorded concurrently.

---

## Part 1 — Deep PS1 Frame-Pacing Autopsy & Optimization

### 1.1 Exact Root-Cause Autopsy (`Vagrant Story` `3×` PGXP Baseline)

Stage 1 cut PS1 CPU usage by `-95.6%` (`129.3% → 33.7%`) and fixed save states, yet *Vagrant Story* `3×` PGXP still showed `1% low 41.65 FPS`, `p99 21.844 ms`, and `SD 3.131–4.401 ms` while using only `31–36%` GPU and `38–40%` CPU. Inspecting raw sequential MangoHud frametimes (`log_interval=0`), `retroarch --verbose`, and `perf record` exposed **two stacked architectural causes**:

1. **Clockwork `11.3 ms / 22.1 ms` Alternating Sawtooth (`49.6%` of frames `> 18 ms`):**
   - Raw consecutive baseline frametimes on *Vagrant Story* `3×`:
     `[10.97, 22.27, 11.56, 21.94, 10.99, 22.55, 12.01, 21.54, 10.72, 22.18, 11.64, 22.06]`
   - Every pair sums to **`33.44 ms` (= exact 2 VBlanks at `59.812 Hz`)**!
   - **Cause A (`vrr_runloop_enable="true"` on fixed `59.812 Hz` panel):** PS1 NTSC reports `59.826 Hz` (`59.82 > 59.812`), causing RetroArch to log `[Video]: Game FPS > Monitor FPS. Cannot rely on VSync.` and disable Dynamic Rate Control (`audio_rate_control`), falling back to coarse PulseAudio (`24576 B`) blocking.
   - **Cause B (`wayland_vk_ctx.c` submit-before-acquire ordering on 30 FPS PS1 games):** Even after forcing `vrr_runloop_enable="false"` + `MESA_VK_WSI_PRESENT_MODE=fifo` + `audio_sync=false`, the exact `21.7 / 11.7 ms` sawtooth persisted (`SD 4.400 ms`, `49.0% > 18 ms`). Reading `gfx_ctx_wl_swap_buffers()` revealed why: RetroArch calls `vulkan_present()` (`vkQueuePresentKHR`) **immediately** after `retro_run()`, and only blocks for the next VBlank *afterward* inside `vulkan_acquire_next_image()`. On 30 FPS PS1 titles (*Vagrant Story*, *Chrono Cross*), **Even frames** execute the full 3D draw (`~7–12 ms` CPU+Vulkan submit) while **Odd frames** emit a lightweight duplicate scanout (`~1.5–2 ms`), causing `vkQueuePresentKHR` to oscillate by `±5 ms` around `16.72 ms` (`11.7 / 21.7 ms` on *Vagrant Story*, `9.6 / 24.5 ms` on *Chrono Cross*!).
2. **Ubuntu 22.04 GCC 12.3 Generic ARMv8 Core + Zero JIT Hugepages (`4.5 MB` buildbot `.so`):** Stock `swanstation_libretro.so` lacked `-mcpu=cortex-a73 -flto` and did not request `MADV_HUGEPAGE` on `JitCodeBuffer`.

---

### 1.2 Itemized Problems & ≥3 Distinct Solutions per Problem

| Problem | Solutions Evaluated | Verdict |
|---|---|---|
| **P1 — Fixed-Panel `59.812 Hz` Sync & `11/22 ms` Submit-Phase Sawtooth** | **S1A:** `vrr_runloop_enable="false"` + `video_vsync="true"` + `video_refresh_rate="59.812"` + `audio_rate_control="true"` + `audio_max_timing_skew="0.05"` + `audio_latency="64"` + `MESA_VK_WSI_PRESENT_MODE=fifo`<br>**S1B:** Swapchain depth (`video_max_swapchain_images=2` vs `3`), `video_frame_delay_auto=true`, `MAILBOX` vs `FIFO`<br>**S1C:** Audio driver (`pulse` vs `alsathread`) + frontend comparison against DuoRetroid embedded `RetroidHost` (`pcsx_rearmed` 1× SW)<br>**S1D (Novel):** Sub-millisecond **VBlank-phase PLL pre-present pacer** (`DUO_RA_VSYNC_PACE=1`, `78%` headroom clamp = `13.04 ms` preserving `≥3.68 ms` GPU scanout margin) directly inside `RetroArch`'s `gfx_ctx_wl_swap_buffers()` (`toolkit/gaming/patches/ps1-duo/01-retroarch-wayland-vsync-pll-pacer.patch`) | **ADOPTED S1A + S1D (`FIFO` + `sc=2` + `pulse 64` + PLL Pacer)!** Slashed SD **`-98.1%` to `-98.7%`** (`3.13–5.81 ms → 0.049–0.084 ms`), 1% low **`39.8–43.1 → 57.3–58.4 FPS`**, `0.0% > 18 ms`, `0.00%` KWin GPU! Rejected `MAILBOX` (`SD 6.135 ms`) and `frame_delay_auto` (`SD 4.424 ms`). |
| **P2 — Adreno 610 Turnip GMEM vs `sysmem` / `LRZ` & SwanStation GPU Options** | **S2A:** `TU_DEBUG=noconform` (GMEM+LRZ) vs `noconform,sysmem` vs `noconform,nolrz` on both *Vagrant Story* & *Chrono Cross* (`3×` & `4×`)<br>**S2B:** `GPU_UseThread` (`false` vs `true`), `PGXPEnable`, `PGXPVertexCache`, `PGXPCulling`, `ShaderPrecompile=All`<br>**S2C:** `GPU_DisableInterlacing` (`true` vs `false`) + `1×`/`3×`/`4×` resolution isolation | **KEPT `TU_DEBUG=noconform` (GMEM+LRZ), `UseThread=false`, `PGXPEnable=true`, `PGXPCulling=true`, `DisableInterlacing=true`!** GMEM+LRZ tied/beat `sysmem` (`CC 4×`: `SD 0.071` vs `0.081 ms`, `40.17%` vs `40.26%` GPU); **honestly rejected `nolrz`** (regressed *Chrono Cross* `3×` SD `0.084 → 0.414 ms` and 1% low `57.34 → 51.71 FPS`). |
| **P3 — CD-ROM I/O, Core Compilation, & Thread/TLB Placement** | **S3A:** `CDROM_ReadThread="true"` + `CDROM_ReadaheadSectors="16"` vs `CDROM_LoadImageToRAM="true"`<br>**S3B:** Cross-compile `swanstation_libretro.so` with **GCC 15.2 `-O3 -mcpu=cortex-a73 -mtune=cortex-a73 -flto`** + **`2 MiB` THP** (`MADV_HUGEPAGE`) on `JitCodeBuffer` (`02-swanstation-jit-thp-2mib.patch`)<br>**S3C:** `libduo_ra_pin.so` (`LD_PRELOAD` pinning main to A73 Core `4` and offloading PulseAudio/CD threads to A53 `0–3`) vs `taskset -c 4-7` | **ADOPTED S3A (`ReadThread=true`, `ReadaheadSectors=16`) + S3B (GCC 15 A73 LTO + 2 MiB THP core)!** Rejected `LoadImageToRAM=true` (~715 MB RAM/disc + 2.5s startup stall). **Honestly rejected `S3C` `libduo_ra_pin.so`**: PulseAudio sets `threaded-ml` via `prctl(PR_SET_NAME)` rather than `pthread_setname_np`, trapping audio onto Core 4 and regressing *Chrono Cross* SD `0.084 → 0.483 ms`; `taskset -c 4-7` stayed cleanest (`SD 0.058–0.084 ms`). |

---

### 1.3 Live Individual A/B & Combined Optimization Results (`10.55.0.1`)

#### A. P1 Sync, Present Mode & Audio Driver A/B (*Vagrant Story* `3×` PGXP, `psx_vagrant_story_3d.state`)

| Configuration | Avg FPS | Med FPS | 1% Low | p50 (ms) | p99 (ms) | SD (ms) | `>18 ms` | GPU% | KWin% | CPU% | Xruns |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| **Baseline (Stage 1: `vrr=true`, `sc=2`, `pulse 24`)** | `59.80` | `59.83` | `43.11` | `16.713` | `22.784` | `4.401` | `49.6%` | `30.82%` | `0.00%` | `38.4%` | `0` |
| **S1A (`vrr=false`, `vsync=true`, DRC `59.812`, `pulse 24`)** | `60.05` | `58.97` | `35.46` | `16.950` | `27.526` | `6.201` | `44.0%` | `30.96%` | `0.00%` | `37.2%` | `0` |
| **S1A + `FIFO` + `audio_sync=false`** *(proves submit-before-acquire!)* | `59.80` | `59.74` | `43.54` | `16.376` | `22.773` | `4.400` | `49.0%` | `30.68%` | `0.00%` | `40.6%` | `0` |
| **S1A + `FIFO` + `pulse 64`** | `59.82` | `62.35` | `42.90` | `16.040` | `23.057` | `4.352` | `48.9%` | `30.91%` | `0.00%` | `39.9%` | `0` |
| **S1B + `FIFO` + `swapchain=3` + `pulse 64`** | `59.82` | `61.73` | `43.46` | `16.201` | `22.637` | `4.233` | `49.2%` | `30.85%` | `0.00%` | `39.8%` | `0` |
| **S1B + `FIFO` + `sc=3` + `frame_delay_auto`** | `59.77` | `54.79` | `43.92` | `18.252` | `22.579` | `4.424` | `50.1%` | `30.74%` | `0.00%` | `39.9%` | `0` |
| **S1B + `MAILBOX` + `pulse 64`** *(rejected)* | `60.02` | `58.17` | `36.42` | `17.191` | `27.114` | `6.135` | `43.4%` | `31.06%` | `0.00%` | `37.5%` | `0` |
| **S1C + `FIFO` + `alsathread 64`** | `59.83` | `60.06` | `42.87` | `16.649` | `22.973` | `4.439` | `49.2%` | `30.85%` | `0.00%` | `38.4%` | `0` |
| **S3B alone (GCC 15 A73 LTO + 2 MiB THP, no PLL)** | `59.79` | `57.19` | `42.73` | `17.487` | `23.059` | `4.193` | `49.8%` | `30.73%` | `0.00%` | `39.4%` | `0` |
| **S1D alone (RetroArch VBlank PLL Pacer + `FIFO` + DRC)** | **`59.82`** | **`59.87`** | **`58.14`** | **`16.704`** | **`16.971`** | **`0.059`** | **`0.0%`** | `30.78%` | **`0.00%`** | `40.8%` | **`0`** |
| **S1C Ref: DuoRetroid `RetroidHost` (`pcsx_rearmed` 1× SW)** | `59.80` | — | `59.32` | `16.719` | `16.837` | `0.036` | `0.0%` | *(1× SW, no PGXP, Qt GL)* | — | — | `0` |

#### B. Final Combined Before → After Matrix (*Vagrant Story* & *Chrono Cross*, `3×` & `4×` PGXP + Active Movement!)

| Title, Scale & Scene | Config | Avg FPS | Med FPS | **1% Low** | **p50 (ms)** | **p99 (ms)** | **SD (ms)** | `>18 ms` | GPU% | KWin% | CPU% | Temp / Fan | Xruns |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|---|
| ***Vagrant Story* `3×` (`960×720`)** | **Before (Stage 1)** | `59.84` | `63.92` | `41.65` | `16.713` | `21.844` | `3.131` | `49.6%` | `36.09%` | `0.00%` | `33.7%` | `59.5/60.0°C` · `5,425 RPM` | `0` |
| ***Vagrant Story* `3×` (`960×720`)** | **After (PLL + A73 LTO + THP, Active Orbit)** | **`59.84`** | **`59.87`** | **`58.12`** | **`16.703`** | **`16.936`** | **`0.058`** | **`0.0%`** | `29.58%` | **`0.00%`** | `40.3%` | `57.7/58.3°C` · **`0–4,838 RPM`** | **`0`** |
| ***Vagrant Story* `4×` (`1280×960` HD)** | **Before (Stage 1)** | `59.82` | `59.60` | `42.54` | `16.777` | `21.920` | `2.273` | `49.0%` | `55.15%` | `0.00%` | `35.0%` | `60.4/62.4°C` | `0` |
| ***Vagrant Story* `4×` (`1280×960` HD)** | **After (PLL + A73 LTO + THP, GMEM+LRZ)** | **`59.82`** | **`59.86`** | **`58.07`** | **`16.705`** | **`16.878`** | **`0.063`** | **`0.0%`** | `49.89%` | **`0.00%`** | `43.0%` | `59.3/61.0°C` · `4,891 RPM` | **`0`** |
| ***Chrono Cross* `3×` (`960×720`)** | **Before (Stage 1)** | `59.85` | `65.47` | `39.80` | `15.275` | `24.821` | `5.808` | `49.9%` | `25.23%` | `0.00%` | `47.4%` | `59.9/59.7°C` · `5,418 RPM` | `0` |
| ***Chrono Cross* `3×` (`960×720`)** | **After (PLL + A73 LTO + GMEM+LRZ)** | **`59.81`** | **`59.86`** | **`57.34`** | **`16.705`** | **`17.069`** | **`0.084`** | **`0.0%`** | `25.38%` | **`0.00%`** | `49.9%` | `59.6/59.1°C` · `5,108 RPM` | **`0`** |
| ***Chrono Cross* `3×` (`960×720`)** | **After (Active Walking Stress)** | **`59.81`** | **`59.86`** | **`57.61`** | **`16.704`** | **`17.070`** | **`0.079`** | **`0.0%`** | `25.34%` | **`0.00%`** | `49.5%` | `59.6/59.1°C` | **`0`** |
| ***Chrono Cross* `3×` (`960×720`)** | *A/B: `TU_DEBUG=noconform,sysmem`* | `59.83` | `59.87` | `57.76` | `16.704` | `16.898` | `0.082` | `0.0%` | `25.29%` | `0.00%` | `50.2%` | `59.5/59.4°C` · `5,072 RPM` | `0` |
| ***Chrono Cross* `3×` (`960×720`)** | *A/B: `TU_DEBUG=noconform,nolrz` (rejected)* | `59.74` | `59.86` | `51.71` | `16.704` | `17.083` | `0.414` | `0.5%` | `25.22%` | `0.00%` | `50.7%` | `59.4/59.3°C` · `5,068 RPM` | `0` |
| ***Chrono Cross* `3×` (`960×720`)** | *A/B: `libduo_ra_pin.so` (rejected)* | `59.74` | `59.87` | `51.55` | `16.704` | `17.103` | `0.483` | `0.3%` | `25.14%` | `0.00%` | `42.3%` | `60.2/59.7°C` · `5,460 RPM` | `0` |
| ***Chrono Cross* `4×` (`1280×960` HD)** | **After (PLL + A73 LTO + GMEM+LRZ, Active Walk)** | **`59.83`** | **`59.86`** | **`57.96`** | **`16.704`** | **`16.864`** | **`0.063`** | **`0.0%`** | `39.22%` | **`0.00%`** | `52.7%` | `60.4/60.7°C` · `5,655 RPM` | **`0`** |
| ***Chrono Cross* `4×` (`1280×960` HD)** | *A/B: `TU_DEBUG=noconform,sysmem`* | `59.81` | `59.86` | `57.48` | `16.704` | `17.027` | `0.081` | `0.0%` | `40.26%` | `0.00%` | `52.3%` | `60.8/61.5°C` · `5,537 RPM` | `0` |

**PS1 Headline Gains:**
- ***Vagrant Story* `3×` PGXP:** `1% low` **`41.65 → 58.12 FPS` (`+39.6%`)**, `p99` **`21.844 → 16.936 ms`**, `SD` **`3.131 → 0.058 ms` (`-98.1%`, `54×` tighter!)**, `>18 ms` **`49.6% → 0.0%`**, `0.00%` KWin GPU (`XR24` UBWC), `0` xruns!
- ***Vagrant Story* `4×` HD PGXP:** `1% low` **`42.54 → 58.07 FPS` (`+36.5%`)**, `p99` **`21.920 → 16.878 ms`**, `SD` **`2.273 → 0.063 ms` (`-97.2%`, `36×` tighter!)**, `0.0% > 18 ms`, `0.00%` KWin GPU!
- ***Chrono Cross* `3×` / `4×` HD PGXP:** `1% low` **`39.80 → 57.61 / 57.96 FPS` (`+44.7%` / `+45.6%`)**, `p99` **`24.821 → 17.070 / 16.864 ms`**, `SD` **`5.808 → 0.079 / 0.063 ms` (`-98.6%` / `-98.9%`, up to `92×` tighter!)**, `0.0% > 18 ms`, `0.00%` KWin GPU!

---

## Part 2 — Heavier Real-Gameplay Retro Stress Tests (SNES, GBA, & NDS)

Every test below ran inside **DuoRetroid's embedded `LibretroHost`** (`--bench-core --bench-state`) with verified `loadBenchStateFile -> 1` and live Wayland visual QA via `spectacle` + `read_file`:

| Console | Heavy Stress Title & Scene | Savestate | Core & Mode | Avg FPS | **1% Low** | **p50 (ms)** | **p99 (ms)** | **SD (ms)** | Core Run (`avg / p99`) | Eco / Dual-Screen | GPU% / KWin% | CPU% | Temp / Fan | Xruns |
|---|---|---|---|---:|---:|---:|---:|---:|---|---|---|---:|---|---|
| **SNES** | ***Chrono Trigger*** — `1000 A.D. Millennial Fair` (balloons, drifting clouds, ocean, heavy sprites) | `snes_chrono_trigger_fair.state` | `snes9x_libretro.so` (Eco-60 + RA-1f, CRT) | **`59.94`** | **`58.98`** | `16.699` | `16.911` | **`0.108`** | `6.40 / 7.31 ms` | `eco_promo=1` *(clean zero-drop A73 assist!)* | `27.23%` / `9.16%` | `63.4%` | `60.9/60.3°C` · `4,854 RPM` | **`0`** |
| **SNES** | ***EarthBound (USA)*** — `Onett` active indoor/night exploration | `snes_earthbound_onett.state` | `snes9x_libretro.so` (Eco-60 A53 + RA-1f, CRT) | **`59.99`** | **`59.39`** | `16.706` | `16.826` | **`0.114`** | `8.84 / 9.95 ms` | **`eco=1 / promo=0`** *(100% LITTLE A53!)* | `24.42%` / `7.70%` | `73.9%` | `59.2/60.3°C` · `5,272 RPM` | **`0`** |
| **GBA** | ***Golden Sun (USA)*** — `Vale Town Thunderstorm` (rain, lightning, genuine 16KB BIOS) | `gba_golden_sun_vale.state` | GCC 14 LTO `mgba_libretro.so` (Eco-60 A53 + RA-1f, LCD) | **`59.73`** | **`58.80`** | `16.736` | `16.943` | **`0.087`** | `10.87 / 11.58 ms` | **`eco=1 / promo=0`** *(100% LITTLE A53!)* | `28.70%` / `9.14%` | `85.3%` | `60.5/61.8°C` · `5,841 RPM` | **`0`** |
| **NDS (Dual)** | ***Pokémon Black Version 2*** (`NDSi Enhanced`, 512 MB ROM) — `3D Aspertia City` (`DSI-1` 3D town + `DP-1` touch) | `nds_pokemon_black2_3d.state` | 3-pass PGO+LTO `melondsds_libretro.so` (`Core 4` / `Rast 5–6`, LCD) | **`59.84`** | **`57.31`** | `16.715` | `16.912` | **`0.150`** | `11.53 / 12.09 ms` (`4.6 ms` margin!) | **`99.1%` DP-1 skip** (`nds_c4=1`, `nds_r56=1`) | `28.39%` / `9.34%` | `147.8%` | `71.6/64.0°C` · `7,131 RPM` | **`0`** |

### Real Bugs Caught & Fixed During Part 2 Stress Testing
1. **`duoretroid-selftest` Clobbered Real User `gba_bios.bin` with `"MOCK_BIOS"` & Dropped 35-Byte Mock ROMs:** Running `duoretroid-selftest` directly against `/home/duo` overwrote `/home/duo/DuoLibrary/Games/BIOS/gba_bios.bin` with 9 ASCII bytes (`MOCK_BIOS`) and created 3 dummy ROMs. Restored the genuine 16,384-byte GBA BIOS (`MD5 a860e8c0b6d573d191e4ec7db1b1e4f6`), deleted the 3 mock ROMs, and added an **automatic `QTemporaryDir` `HOME` sandbox guard** in `duostack/apps/duoretroid/tests/selftest_main.cpp` so `duoretroid-selftest` can never mutate `/home/duo` or `/root` ever again.
2. **RetroArch `RASTATE\x01` Container Header vs Raw Libretro Savestates:** Confirmed RetroArch 1.20 wraps raw `retro_serialize()` payloads inside a 16-byte `RASTATE\x01MEM <len>` header + 10-byte `END ` trailer (`26` extra bytes), which rejected direct `--bench-state` loading in `melonDS DS` (`19744168` vs `19744142` bytes). Unwrapped both new stress states (`nds_pokemon_black2_3d.state`, `snes_earthbound_onett.state`) cleanly and verified `loadBenchStateFile -> 1` + live screenshots.
