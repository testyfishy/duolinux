# DuoRetroid v2 — Dual-Screen Retro Frontend & Embedded `libretro` Host

**DuoRetroid** (`duoretroid`, native `aarch64` binary) is a C++20 / Qt 6 + OpenGL ES dual-screen retro gaming frontend and embedded `libretro` core host engineered for the **Retroid Pocket Duo Lite** (`Qualcomm SM6125` + Adreno 610).

> [!IMPORTANT]
> **Hardware-Tested Pairings Only (`SM6125`):** Only the **7 specific console + emulator pairings** listed in the [Hardware-Tested Console & Emulator Matrix](#hardware-tested-console--emulator-matrix-105501--tested-only) below have been hardware-tested and tuned on the Retroid Pocket Duo Lite:
> 1. **Dreamcast** — `flycast_libretro.so` (via RetroArch Vulkan)
> 2. **PSP** — Standalone `PPSSPPSDL v1.20.4` (Turnip Vulkan 1.3)
> 3. **Nintendo 3DS** — Standalone `Azahar 2126.2` (native ARM64 Cortex-A73 LTO + seamless Flatpak fallback, Turnip Vulkan 1.3)
> 4. **Nintendo DS / DSi** — `melondsds_libretro.so` (`1.4.0`, native `DSI-1` + `DP-1` dual-screen split)
> 5. **SNES** — `snes9x_libretro.so`
> 6. **Game Boy Advance (GBA)** — `mgba_libretro.so`
> 7. **Game Boy / Game Boy Color (GB / GBC)** — `gambatte_libretro.so`
>
> Other systems exposed in DuoRetroid's ROM folders or alternate cores — including **NES**, **Genesis / Mega Drive**, **PS1**, **N64**, **GameCube**, **Arcade / FBNeo**, and alternate cores (`ppsspp_libretro`, `citra_libretro`, `desmume`, `bsnes`) — are **NOT yet hardware-tested or benchmarked** on the Duo Lite and should be treated as experimental/untested.

## Dual-Screen Layout, Telemetry & Themes

- **3 Switchable Frontend Themes:** **`Cocoon Dual`**, **`iiSU Nostalgia`**, and **`ES-DE`** layouts spanning both displays cleanly with IPS-optimized **`Soft Dark`** / **`Midnight Slate`** palettes (zero pure-black AMOLED crush), crisp vector white `✓` / red `✕` checkboxes, and a **Settings → About** technical card.
- **Top Screen (`DSI-1` `1200×675` logical / `1920×1080` physical — *Stage*):**
  - Full-bleed zero-copy OpenGL ES gameplay canvas with native **`RGB565`** (`GL_UNSIGNED_SHORT_5_6_5`) uploads, persistent **`glTexSubImage2D`** texture reuse (zero per-frame texture reallocations), half-height slice uploads for Nintendo DS (`256×192` per screen), and **Sharp Bilinear**, **Integer**, **LCD Grid**, and **CRT** shaders.
  - Game hero showcase, box art, save-state filmstrip, and system carousels when browsing `~/DuoLibrary/Games/`.
  - Forced borderless fullscreen KWin rules (`[retroarch-top]`, `[ppsspp-top]`, `[azahar-top]`, `[azahar-bottom]`) so standalone 3D emulators and RetroArch map full-bleed `0,0 1200×675` on `DSI-1` with zero titlebar and zero `DP-1` spill.
- **Bottom Screen (`DP-1` `800×520` usable — *Companion Deck*):**
  - **Live Horizontal Frame-Time Graph & Hardware Metrics:** DuoSteam-matched anti-aliased `FrameTimeGraphWidget` (`ms`, 200-sample rolling curve, `16.7 ms` 60 fps & `33.3 ms` 30 fps target guides, `Now / Avg / p99` stats, emerald/amber/crimson spike coloring) + compact `FPS / CPU / GPU / RAM` pills fed directly by `LibretroHost` and incremental MangoHud v0.7.x invisible CSV logging (`alpha=0,background_alpha=0`) for standalone emulators. Both are toggleable in Settings (`Show Frame-Time Graph`, `Show Hardware Metrics`).
  - **NDS / DSi Native Dual-Screen Split:** Renders the lower DS/DSi display directly on `DP-1` with unobstructed **1:1 capacitive touchscreen stylus** input, a narrow 28 px top telemetry strip, and a 1-tap **`Perf`** drawer displaying live frame-time curves without pausing gameplay.
  - **In-Game Companion Pod:** **6-slot visual save-state pod** (live PNG thumbnail previews + instant Save/Load), quick shader/pause/fast-forward/rewind/reset controls, top-screen brightness & audio sliders, and opt-in IPS backlight-off dimming (`Auto-Sleep Screen` strictly OFF by default).

## Hardware-Tested Console & Emulator Matrix (`10.55.0.1` — Tested Only)

- **Smart RAII `duo-gamemode` (`PerformanceMode`):** Defaults to **`Auto`** (`Auto` / `Always On` / `Balanced` in Settings) — automatically locks Adreno 610 to `950 MHz`, Cortex-A73 to `2016 MHz`, and tmpfs `performance` fan boost on demanding 3D & dual-screen systems (`nds`, `dsi`, `3ds`, `psp`, `n64`, `dc`, `psx`, `gc`, `arcade`), while skipping boost on lightweight 2D systems (`gb`, `gbc`, `gba`, `nes`, `snes`, `megadrive`, where Eco-60 runs on LITTLE Cortex-A53 `0–3` with up to `5.7×` 60 Hz headroom) to save battery and thermals. Sets `DUORETROID_GAMEMODE_OWNED=1` for standalone wrappers to prevent double refcounting and guarantees balanced RAII teardown on exit/`SIGTERM`.
- **Hardware-Locked Pacing, BIG.little Isolation & Direct Scanout:** Combines 1:1 `DSI-1` Wayland VBlank sync + VBlank-aware DRC (`0` underruns), verified Turnip/Freedreno env (`TU_DEBUG=noconform`, `MESA_VK_ENABLE_SUBMIT_THREAD=true`, lowercase `mesa_glthread=true`, `MESA_SHADER_CACHE_MAX_SIZE=2G`), pre-rotated Vulkan `plane-0` direct scanout (`0.0%` KWin GPU) on Dreamcast and PSP, and RAII KWin NightLight D-Bus inhibit across all 3D standalones.

Only the **7 exact console + emulator pairings** below have been empirically tested on Retroid Pocket Duo Lite (`SM6125`) hardware (all Track 1–4 live A/B measurements captured on `10.55.0.1` under identical workloads):

| Console (Tested) | Exact Verified Core / Standalone | Before (Stock / Pre-Overhaul) | After (SM6125 Track 1–4 Tuned) | Measured Gain |
|---|---|---|---|---|
| **Dreamcast** (3D Vulkan, `640×480` & `2×` HD) | `flycast_libretro.so` (LTO + GMEM Tile-Local OIT) + `RetroArch 1.20.0` (Pre-Rotated Direct Scanout + 4:3 Pillar-Cull) | *Ridgeline*: `per-triangle` `43.24 FPS` (`23.13 ms`, `78.3%` GPU, KWin `34.9%`, `62.2°C`); `per-pixel` SSBO OIT `23.23 FPS` (`43.04 ms`); `2×` HD `20.36 FPS` · *Gravity Wave*: `per-triangle` `63.6%` GPU (KWin `40.7%`); SSBO OIT `29.90 FPS` (`75.6%` GPU) | *Ridgeline*: `per-triangle` **`60.16 FPS`** (`16.62 ms`, **`59.0%` GPU**, **`0.0%` KWin**, `58.0°C`); **`per-pixel-gmem`** OIT **`47.02 FPS`** (`21.27 ms`, `0 MB` SSBO); `2×` HD **`29.72` / `30.28 FPS`** (`sspp_0`) · *Gravity Wave*: `per-triangle` **`24.1%–29.7%` GPU** (`0.0%` KWin); **`per-pixel-gmem`** **`47.76–49.62 FPS`** (`50.5–51.0%` GPU) | **`+39.1%` FPS** to locked 60 Hz, **`-34.9 to -40.7 pp` KWin GPU (`0.0%`)**, **`+102.4%` (`2.02×`) OIT FPS** (`-41.4%` GPU vs opt. SSBO), **`+48.7%` `2×` HD** |
| **PSP** (3D Vulkan `2×` / `3×`) | Standalone `PPSSPPSDL v1.20.4` (Cortex-A73 LTO, Per-FBO Asym Scaling, BIG.little Partition, `59.812 Hz` Lock + Direct Scanout) | *PSP-Flower* `2×`: `98.6%` GPU (KWin `62.4%`, `64.1°C`, `2833 RPM`), FIFO `2` beat hitches (`44.19` 1% low, `SD 1.27 ms`); `3×` `99.7%` GPU (`4460 RPM`) · *Suicide Barbie* `2×`: `40.35 FPS` (`10.32` 1% low, `71.0%` GPU, `4630 RPM`) · *Multi-FBO* `2×` `53.37 FPS` (`94.7%` PPSSPP GPU), `3×` `27.38 FPS` (`94.8%` GPU) | *PSP-Flower* `2×`: **`59.95 FPS`** (`p99 17.24 ms`, `57.25` 1% low, `SD 0.25 ms`, **`41.7%` GPU**, **`0.0%` KWin**, `55.1°C`, **`0 RPM`**), FIFO **`0` hitches** (`54.72` 1% low); `3×` **`52.6%` GPU (`0 RPM`)** · *Suicide Barbie* `2×`: **`41.02 FPS`** (**`21.38` 1% low**, **`23.9%` GPU**, **`0 RPM`**) · *Multi-FBO* `2×`/`3×`: **`59.94 FPS` locked** (`59.0%`/`74.7%` PPSSPP GPU) | **`-57.7%` to `-66.3%` Total GPU**, **`-9.0°C` & silent `0 RPM`**, **`0` FIFO hitches**, **`+118.9%` (`2.19×`) `3×` Multi-FBO FPS** (`-37.7%` PPSSPP GPU at `2×`) |
| **Nintendo 3DS** (Dual-Screen `DSI-1 + DP-1`, `2×`/`3×`) | Standalone `Azahar 2126.2` (native ARM64 Cortex-A73 LTO + Flatpak fallback, Turnip Vulkan 1.3) | Stock Flatpak `SeparateWindows`: **fatal Wayland `syncobj` crash** (`23.21 s` single-screen boot, `99.5%` GPU) · Archs OFF dual-screen: *lenny* `26.63 FPS` (`99.8%` GPU, `0%` DP-1 skip), *toon_shading* `26.18 FPS` (`99.7%` GPU), *fillrate storm* `25.51 FPS` (`99.8%` GPU) | Native dual-screen **`9.91 s` boot** · *lenny*: **`59.88 FPS`** (`p99 17.58 ms`, `52.99` 1% low, **`99.74%` DP-1 skip**, `48.2%` GPU, `57.8°C`) · *toon_shading*: **`59.83 FPS`** (`p99 17.44 ms`, **`99.69%` DP-1 skip**, `51.1%` GPU) · *fillrate storm*: **`57.47 FPS`** (`98.45%` DP-1 skip, `47.3%` GPU, DRS `2×→1×` & `3×↔1×`) | **Crash fixed**, **`2.34×` faster boot**, **`+124.9%` to `+128.5%` (`2.25–2.29×`) FPS**, **`3.60–3.90×` 1% low**, **`-48.6 to -52.5 pp` GPU**, **`-13.8%` to `-16.5%` DRS GPU** |
| **Nintendo DS / DSi** (Dual-Screen `DSI-1 + DP-1`) | `melondsds_libretro.so` (`v1.4.0`, 3-pass LTO + PGO `3.7 MB`, Core `4` + Rasterizer `5–6`, ARMv8 CRC32 DP-1 Skip) | *Delve 3D*: `28.01 FPS` (`35.70 ms`, `p99 55.24 ms`, `8.26` 1% low, `14.21 ms` exec; uncapped `70.79 FPS`) · *NDS 3D RTT*: `27.63 FPS` (`36.19 ms`, `p99 76.15 ms`, `7.89` 1% low, `7.52 ms` exec; uncapped `129.66 FPS`) | *Delve 3D*: **`40.61 FPS`** (`24.63 ms`, `p99 43.33 ms`, **`16.55` 1% low**, `12.47 ms` exec, **`80.3%` DP-1 skip**; uncapped **`82.37 FPS`**) · *NDS 3D RTT*: **`44.98 FPS`** (`22.23 ms`, `p99 31.38 ms`, **`21.10` 1% low**, `6.72 ms` exec, **`98.9%` DP-1 skip**; uncapped **`147.32 FPS`**) | **`+45.0%` to `+62.8%` live FPS**, **`2.00–2.67×` 1% low**, **`-58.8%` p99**, **`+13.6%` to `+16.4%` PGO+LTO core throughput**, `0` underruns |
| **SNES** / **GBA** / **GB & GBC** | `snes9x_libretro.so`, `mgba_libretro.so`, `gambatte_libretro.so` (Eco-60 LITTLE `0–3`, 1-Frame Run-Ahead, VBlank Sync, `RGB565`) | *SNES Mode 7*: `45.38 FPS` (`p99 76.71 ms`, `12.47` 1% low, `SD 11.50 ms`) · *GBA Celeste*: `44.27 FPS` (`p99 89.20 ms`, `10.81` 1% low, `SD 14.77 ms`) · *GBC uCity*: `45.89 FPS` (`p99 72.46 ms`, `13.07` 1% low, `SD 10.25 ms`) | *SNES*: **`51.57 FPS`** (`p99 33.97 ms`, `27.11` 1% low, `SD 5.13 ms`, A53 + RA-1f) · *GBA*: **`52.14 FPS`** (`p99 33.80 ms`, `27.38` 1% low, `SD 4.83 ms`; pure Eco-60 `2.94 ms` on A53 `0–3`) · *GBC*: **`51.56 FPS`** (`p99 33.98 ms`, `27.40` 1% low, `SD 4.93 ms`, A53 + RA-1f) | **`+12.4%` to `+17.8%` FPS**, **`2.10–2.53×` 1% low**, **`-53.1%` to `-62.1%` p99**, **`-16.7 ms` internal lag** (RA-1f), **`0` DP-1 EGL swaps** |

- **Untested Systems & Alternate Cores (Experimental — Not Yet Benchmarked on Duo Lite):** ROM folders or optional cores for **NES**, **Genesis / Mega Drive**, **PS1**, **N64**, **GameCube**, and **Arcade / FBNeo**, as well as alternate cores for tested systems (`ppsspp_libretro`, `citra_libretro`, `desmume`, `bsnes`), have **not** yet been hardware-tested or benchmarked on the Retroid Pocket Duo Lite (`SM6125`). Treat them as experimental/untested until benchmarked.

## 14 Shipped SM6125 Novel Architectures & Reproducible Build Scripts

Every optimization across the 4 emulator tracks is built from clean upstream sources + versioned patches with atomic `--deploy` and instant `--rollback` scripts in [`toolkit/gaming/`](../../../toolkit/gaming/):

### Track 1 — DuoRetroid Native Cores (`duoretroid` + `melondsds_libretro.so`, [`build-melondsds-pgo.sh`](../../../toolkit/gaming/build-melondsds-pgo.sh))
1. **NEON / ARMv8 `CRC32` Dirty-Screen Zero-Upload Gating on `DP-1`:** Dual-lane hardware `__crc32cd` (`<12 µs` per `256×192` RGB565 frame) skips both `glTexSubImage2D` and `DP-1` Wayland commits on static lower screens (`80.3%–98.9%` skip on NDS), while lazy `m_dsBottomCanvas` instantiation keeps 2D games at `0` `DP-1` EGL context switches.
2. **1:1 Hardware-Locked `DSI-1` Wayland VBlank Sync + VBlank-Aware DRC:** Lock-free pipelined pump driven directly by `QOpenGLWidget::frameSwapped()` with feed-forward audio rate control locked to EMA-measured `DSI-1` VBlank cadence (`0` audio underruns across all cores).
3. **Zero-Overhead 1-Frame Predictive Run-Ahead (`Run-Ahead (1 Frame, 2D)`):** Pre-allocated reusable state buffer + `RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE` strips `16.7 ms` of internal 2D game latency, shares buffers with Rewind (zero double-serialization), and includes an automatic `>5.0 ms` serialize safety bypass.
4. **"Eco-60" LITTLE-Only Cluster Pinning (`0–3`) for 2D Cores + Dedicated ARM9 (`4`) / Rasterizer (`5–6`) Pinning for `melondsds`:** Pins `snes9x`, `mgba`, and `gambatte` threads strictly to Cortex-A53 `0–3` (with native `RGB565` uploads and a 4-slot `FramePacket` pool) while isolating `melondsds` ARM9/ARM7 on BIG A73 Core `4` and its 3D software rasterizer worker on BIG A73 Cores `5–6`.
5. **Reproducible 3-Pass LTO + PGO `melondsds_libretro.so` ([`toolkit/gaming/build-melondsds-pgo.sh`](../../../toolkit/gaming/build-melondsds-pgo.sh)):** Trained on 876 live SM6125 frames (208 real `.gcda` profiles) and compiled with `-O3 -mcpu=cortex-a73 -flto=auto`, shrinking `4.9 MB → 3.7 MB` while boosting uncapped 3D throughput `+13.6%–16.4%` (`-20.9%` p99).

### Track 2 — Dreamcast 3D Vulkan (`RetroArch 1.20.0` + `flycast_libretro.so`, [`build-dreamcast-duo.sh`](../../../toolkit/gaming/build-dreamcast-duo.sh))
6. **Vulkan Pre-Rotated Direct Scanout + Auto-MAILBOX & RAII NightLight Inhibit:** Submits native portrait `1080×1920` `XB24` UBWC buffers with `WL_OUTPUT_TRANSFORM_90` + NDC pre-rotation, promotes direct-scanout swapchains to tear-free `MAILBOX` (`>=4` images), and inhibits KWin NightLight via RAII D-Bus — eliminating `34.9%–40.7%` KWin GPU overhead (`0.0%` KWin GPU).
7. **4:3 Pillar-Culled TBDR Renderpass + Opt-In DPU `sspp_0` QSEED3 Scaling:** Clears 4:3 black sidebars once per swapchain image, then tightens `renderArea` to active `1440×1080` tiles (`render_pass_noclear`, eliminating 25% pillarbox shading); opt-in `DUO_VK_SURFACE_SCALE=0.6667` engages MSM DPU VIG `sspp_0` hardware scaling.
8. **GMEM-Resident Tile-Local OIT (`subpassLoad()`):** Adds `reicast_alpha_sorting = "per-pixel-gmem (tile-local OIT)"` in Flycast using 3 transient on-chip GMEM attachments + 3 `BY_REGION` subpasses (`0 MB` SSBO, zero global atomics, zero CPU triangle sorting; up to `2.02×` faster and `-41.4%` less GPU than stock `per-pixel` SSBO OIT).

### Track 3 — PPSSPP Standalone (`PPSSPPSDL v1.20.4`, [`build-ppsspp-duo.sh`](../../../toolkit/gaming/build-ppsspp-duo.sh))
9. **Per-FBO Asymmetric Resolution Scaling (`DUO_PPSSPP_ASYM_FBO=1`):** Renders primary display FBOs at full `2×`/`3×` while clamping offscreen shadow, bloom, and secondary post-FX FBOs to `1×` native PSP resolution (`-37.7%` PPSSPP GPU at `2×`; `27.38 → 59.94 FPS` locked `2.19×` at `3×`).
10. **Asymmetric BIG.little Thread Partitioning (`DUO_PPSSPP_THREAD_PARTITION=1` + Cortex-A73 LTO):** Keeps `EmuThread`, `VulkanRenderMan`, and compute workers on BIG A73 `4–7` while offloading `IO`, `SAS` ATRAC3+ audio, `SDLAudioP2`, PipeWire, `PoolW IO`, and `ShaderCompile` to LITTLE A53 `0–3`.
11. **Exact `59.812 Hz` Panel-Clock Lock (`DUO_PPSSPP_REFRESH_HZ=59.812`) + Wayland Vulkan Pre-Rotated `plane-0` Direct Scanout (`DUO_PPSSPP_PREROTATE=1`):** Eliminates periodic FIFO beat hitches (`2 → 0`, `-54.3%` SD) and bypasses KWin rotation (`KWin GPU 62.4% → 0.0%`, `-9.0°C` GPU, silent `0 RPM` fan).

### Track 4 — Azahar 3DS Standalone (`2126.2` Native ARM64 LTO + Flatpak Fallback, [`build-azahar-duo.sh`](../../../toolkit/gaming/build-azahar-duo.sh))
12. **Adaptive Dirty-Frame `DP-1` Bottom-Screen Gating (`DUO_AZAHAR_DIRTY_DP1=1`) + Dual-Screen Wayland Fix & RAII NightLight Inhibit:** Fixes the fatal stock Flatpak `SeparateWindows` Wayland `syncobj` crash, cuts cold boot `2.34×` (`23.21 s → 9.91 s`), inhibits KWin NightLight via RAII D-Bus (`KWin GPU 82–86% → 21%`), and uses hybrid PICA200 write tracking + ARMv8 `crc32cx`/`crc32cb` (`<40 µs`) to skip `98.45%–99.74%` of static `DP-1` Vulkan submits while preserving 60 Hz touch input.
13. **Frame-Time-Driven Dynamic Resolution Scaling (`DUO_AZAHAR_DRS=1`):** Rolling 30-frame `DSI-1` `p95` window with `60 Hz`/`30 Hz` cadence detection and asymmetric `2×`/`4×` hysteresis (`3×↔2×↔1×`), cutting Azahar GPU `-13.8%` to `-16.5%` during heavy fillrate storms.
14. **Strict 3DS `Core0` / `Core1` / `PICA200-Vulkan` / UI Thread Isolation (`DUO_AZAHAR_THREAD_PIN=1`):** Isolates `CPUCore0` on A73 Core `4` (`uclamp=640`), `CPUCore1_DSP` & shader workers on A73 Core `5` (`uclamp=512`), `VulkanWorker`/`VulkanPresent`/Turnip on A73 Cores `6–7` (`uclamp=640`), and Qt/Wayland/Cubeb audio/disk shader cache/FS workers on LITTLE A53 `0–3`.

## BIOS Verification (15/15 Official MD5)

- Includes an 18-entry built-in BIOS registry covering GB, GBC, GBA, NDS, DSi, PS1, Dreamcast, Sega CD, and PPSSPP assets.
- Verifies **15/15 official Redump/No-Intro/Libretro MD5 checksums** directly against `~/DuoLibrary/Games/BIOS/` (with `BIOS/dc/`, `BIOS/melonDS DS/`, and `BIOS/PPSSPP/` layout support). Local BIOS files are never tracked in git (`.gitignore`).

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live isolated Wayland self-test (dual-screen & single-screen)
./duoretroid-selftest --mock-core ./mock_ds_libretro.so
./duoretroid-selftest --mock-core ./mock_ds_libretro.so --single-screen
```
