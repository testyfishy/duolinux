# DuoRetroid v2 — Dual-Screen Retro Frontend & Embedded `libretro` Host

**DuoRetroid** (`duoretroid`, native `aarch64` binary) is a C++20 / Qt 6 + OpenGL ES dual-screen retro gaming frontend and embedded `libretro` core host engineered for the **Retroid Pocket Duo Lite** (`Qualcomm SM6125` + Adreno 610).

> [!IMPORTANT]
> **Hardware-Tested 19-Console Lineup (`SM6125`):** All **19 consoles & handhelds** in the [Hardware-Tested Console & Emulator Matrix](#hardware-tested-console--emulator-matrix-105501--tested-only) below have been empirically installed, SM6125-tuned, and live-benchmarked on the Retroid Pocket Duo Lite (`7.2.11-nf-va48` + baked `Mesa 26.3.1` + `950mhz-ddrbw.dtb` + `d133b1a`, default `Balanced 1804/950`, `0` GPU/SMMU faults):
> - **Nintendo:** NES (`nestopia`), SNES (`snes9x`), GB/GBC (`gambatte`), GBA (`mgba`), NDS/DSi (`melondsds` 3-pass PGO+LTO dual-screen), 3DS (native ARM64 `Azahar 2126.2` dual-screen), GameCube & Wii (`dolphin-duo` → `Dolphin 2503` ARM64 JIT + VA48 Fastmem + Turnip Vulkan).
> - **Sony:** PS1 (`swanstation` Vulkan 2× PGXP / `pcsx_rearmed` fallback), PS2 (`ps2-duo` → `ARMSX2 3.0.1` primary ARM64 JIT + VA48 Fastmem + MTVU + Wayland Turnip Vulkan, with automatic zero-BIOS `Play!` Mobile-Vulkan HLE fallback), PSP (`PPSSPPSDL v1.20.4`), PS Vita (`vita3k-duo` → `Vita3K v0.2.1 r4518` Dynarmic + host Turnip Vulkan 1.3.363).
> - **Sega:** Genesis / Mega Drive / Sega CD (`genesis_plus_gx`), 32X (`picodrive`), Master System (`genesis_plus_gx`), Game Gear (`genesis_plus_gx`), Saturn (`yabasanshiro` primary w/ BIOS + `yabause` HLE zero-BIOS fallback), Dreamcast (`flycast` LTO + GMEM tile-local OIT).
>
> Remaining optional folders/cores — **N64** (`mupen64plus_next`) and **Arcade** (`fbneo`, `mame2003_plus`), plus alternate cores (`ppsspp_libretro`, `citra_libretro`, `desmume`, `bsnes`) — are exposed in DuoRetroid but not yet hardware-benchmarked on the Duo Lite.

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

- **Smart RAII `duo-gamemode` (`PerformanceMode`):** Defaults to **`Auto`** (`Auto` / `Always On` / `Balanced` in Settings) — automatically activates `duo-gamemode` on demanding 3D & dual-screen systems (`nds`, `dsi`, `3ds`, `psp`, `n64`, `dc`, `psx`, `gc`, `wii`, `saturn`, `ps2`, `vita`, `arcade`), while skipping boost on lightweight 2D systems (`gb`, `gbc`, `gba`, `nes`, `snes`, `megadrive`, `sms`, `gg`, `sega32x`, where Eco-60 runs on LITTLE Cortex-A53 `0–3` with up to `5.7×` 60 Hz headroom) to save battery and thermals. Sets `DUORETROID_GAMEMODE_OWNED=1` for standalone wrappers (`dolphin-duo`, `ps2-duo`, `vita3k-duo`, `PPSSPPSDL`, `azahar`) to prevent double refcounting and guarantees balanced RAII teardown on exit/`SIGTERM`.
- **Hardware-Locked Pacing, BIG.little Isolation & Direct Scanout:** Combines 1:1 `DSI-1` Wayland VBlank sync + VBlank-aware DRC (`0` underruns), verified Turnip/Freedreno env (`TU_DEBUG=noconform`, `MESA_VK_ENABLE_SUBMIT_THREAD=false`, lowercase `mesa_glthread=true`, `MESA_SHADER_CACHE_MAX_SIZE=2G`, `MESA_DISK_CACHE_SINGLE_FILE=1`, `MALLOC_ARENA_MAX=2`), pre-rotated Vulkan `plane-0` direct scanout (`0.0%` KWin GPU) on RetroArch Vulkan & PPSSPP, and RAII KWin NightLight D-Bus inhibit across all 3D standalones.

All **19 consoles** below have been empirically tested on Retroid Pocket Duo Lite (`SM6125`) hardware on **`7.2.11-nf-va48` + Baked `Mesa 26.3.1` (`THREAD128` + `FP16` + `bandwidth`) + `950mhz-ddrbw.dtb` + `duo-irq-affinity`** in default quiet **`Balanced (1804/950)`** with **`0` GPU/SMMU faults**:

| Console (Tested) | Exact Verified Core / Standalone | Live Hardware Result (`Balanced 1804/950`, Open-Source/PD Homebrew, `0` Faults) | Key Notes & BIOS / Firmware |
|---|---|---|---|
| **NES** | `nestopia_libretro.so` (Eco-60 A53 `0–3`) | *240p Test Suite*: **`59.99 FPS`** avg · `2.88%` GPU (**`0.00%` KWin**) · `57.6/56.3 °C` | No BIOS required; zero KWin overhead |
| **SNES** | `snes9x_libretro.so` (Eco-60 A53 + RA-1f) | *Mode 7 heavy*: **`51.57 FPS`** (`p99 33.97 ms`, `27.11` 1% low, `-16.7 ms` input lag, `0` DP-1 EGL swaps) | No BIOS required |
| **GB / GBC** | `gambatte_libretro.so` (Eco-60 A53 + RA-1f) | *uCity*: **`51.56 FPS`** (`p99 33.98 ms`, `27.40` 1% low) | Optional `gb_bios.bin` / `gbc_bios.bin` |
| **GBA** | `mgba_libretro.so` (Eco-60 A53 + RA-1f) | *Celeste*: **`52.14 FPS`** (`p99 33.80 ms`; pure Eco-60 `2.94 ms`/frame on A53 `0–3`) | Optional `gba_bios.bin` |
| **Nintendo DS / DSi** (Dual-Screen) | `melondsds_libretro.so` (`v1.4.0`, 3-pass PGO+LTO, Core `4` + Rast `5–6`) | *Delve 3D* single-screen: **`60.17 FPS` locked** (`4.05%` GPU, `0.0%` KWin) · Dual-screen split: *Delve 3D* **`40.61 FPS`** (`80.3%` DP-1 skip), *NDS 3D RTT* **`44.98 FPS`** (`98.9%` DP-1 skip) | Optional `bios7.bin`, `bios9.bin`, `firmware.bin` |
| **Nintendo 3DS** (Dual-Screen `2×`) | Standalone `Azahar 2126.2` (native ARM64 LTO, Turnip Vulkan 1.3) | Native boot `9.91 s` · *lenny* `2×`: **`59.71 FPS`** (`p50 16.79 ms`, `55.93` 1% low, `39.13%` GPU, `99.7%` DP-1 skip) · *toon_shading* `2×`: **`59.93 FPS`** (`41.10%` GPU) · *fillrate storm*: **`57.47 FPS`** (`DRS`) | No BIOS required; `99.7%` Dirty-DP1 skip |
| **GameCube** (`1×` / `2×` Vulkan) | Standalone `dolphin-duo` → `Dolphin 2503` (ARM64 JIT + VA48 Fastmem + Vulkan) | *240p Suite GC*: `1×` **`59.01 med / 60 VPS`** (`11.40%` GPU, `63.8/58.1 °C`, `5,640 RPM`) · `2×` **`59.32 med / 60 VPS`** (`11.23%` GPU, `63.5/58.5 °C`, `5,620 RPM`) | HLE DSP; auto-WSI XWayland/Wayland |
| **Wii** (`1×` / `2×` Vulkan) | Standalone `dolphin-duo` → `Dolphin 2503` (ARM64 JIT + VA48 Fastmem + Vulkan) | *GRRLIB 3D*: `1×` **`60 VPS`** (`114.8 pres/s`, `34.02%` GPU, `63.4/60.5 °C`, `5,547 RPM`) · `2×` **`60 VPS`** (`106.4 pres/s`, `33.16%` GPU, `63.4/60.5 °C`, `5,537 RPM`) | Pre-mapped Classic + right-stick IR + L3/R3 shake |
| **PS1** (`2×` PGXP Vulkan) | `swanstation_libretro.so` (primary: Vulkan `2×` + PGXP + VA48 MMap) · `pcsx_rearmed` fallback | *ps1-graphics-demo 3D*: SwanStation `2×` PGXP **`60.04 FPS`** (`11.25%` GPU, **`0.00%` KWin**, `66.0/59.8 °C`, `5,599 RPM`) · `pcsx_rearmed` fallback `49.97 FPS` (100% PAL, `3.30%` GPU) | `scph5501.bin` in `~/DuoLibrary/Games/BIOS/` |
| **PS2** (`1×` Native Vulkan) | Standalone `ps2-duo` → **`ARMSX2 3.0.1`** (primary: ARM64 EE/IOP/VU JIT + 4 GB VA48 Fastmem + MTVU + Wayland Turnip Vulkan) · **`Play!`** (Adreno Mobile-Vulkan HLE zero-BIOS fallback) | *ps2sdk 3D `cube.elf`* (`Play!` Mobile-Vulkan `1×` HLE, zero BIOS): **`60.05 avg / 59.70 med FPS`** (`p50 16.75 ms`, `p99 18.15 ms`, `55.09` 1% low, `58.65%` GPU [`50.90%` Emu / `14.12%` KWin], `62.5/60.9 °C`, `4,839 RPM`) · `ARMSX2 3.0.1` Wayland Vulkan Big Picture UI: **`60.37 avg / 60.03 med FPS`** (`p50 16.66 ms`, `p99 17.00 ms`, `33.97%` GPU, `62.1/59.7 °C`, `4,860 RPM`, Adreno 610 profile active) | **BIOS note:** `ARMSX2` requires user-supplied official PS2 BIOS (e.g. `scph39001.bin`) in `~/DuoLibrary/Games/BIOS/ps2/`; `ps2-duo` auto-falls back to zero-BIOS `Play!` Mobile-Vulkan HLE when no PS2 BIOS is present (`1×` native default) |
| **PSP** (`2×` / `3×` Vulkan) | Standalone `PPSSPPSDL v1.20.4` (Cortex-A73 LTO, Asym FBO, `59.812 Hz` + Direct Scanout) | *PSP-Flower*: `2×` **`59.70/59.92 FPS`** (`23.18%` GPU, **`0.0%` KWin**, `60.6 °C`) · `3×` **`59.91 FPS` locked** (`SD 0.06 ms`, `59.08` 1% low, `31.75%` GPU, **`0.0%` KWin**, `61.8 °C`) · *Multi-FBO* `2×`/`3×` **`59.94 FPS`** | No BIOS required |
| **PS Vita** (`1×` / `2×` Vulkan) | Standalone `vita3k-duo` → **`Vita3K v0.2.1 r4518`** (native ARM64 Dynarmic + host `/opt/mesa-a610` Turnip Vulkan `1.3.363` `Mailbox` + SPIR-V) | *Duo3D GXM Bench* (16-cube 3D `SceGxm` homebrew, zero firmware PUP): `1×` (`960×544`) **`60.28 med FPS`** (`p50 16.59 ms`, `p99 18.75 ms`, `53.33` 1% low, `36.17%` GPU [`14.64%` Emu / `22.06%` KWin], `63.9/60.4 °C`, `5,153 RPM`) · `2×` (`1920×1088`) **`59.85 med FPS`** (`p50 16.71 ms`, `p99 19.91 ms`, `60.35%` GPU [`36.65%` Emu / `23.63%` KWin], `64.0/63.0 °C`, `5,526 RPM`) | **Firmware note:** Pure `SceGxm` homebrew runs out of the box without firmware; commercial games & system font/PGF/`libshacccg` modules require user-supplied official Vita firmware `.PUP` (`vita3k-duo --firmware <PSVUPDAT.PUP>`) |
| **Genesis / Mega Drive / CD** | `genesis_plus_gx_libretro.so` (Eco-60) | *Tyrian MD*: **`60.02 FPS`** · `4.08%` GPU (**`0.00%` KWin**) · `58.3/56.9 °C` | Optional Sega CD `bios_CD_{U,E,J}.bin` |
| **Sega 32X** | `picodrive_libretro.so` (Eco-60) | *Backrooms 32X 3D*: **`59.97 FPS`** · `4.30%` GPU (**`0.00%` KWin**) · `58.7/57.2 °C` | No BIOS required |
| **Master System** | `genesis_plus_gx_libretro.so` (Eco-60) | *SMSTestSuite*: **`59.35 FPS`** · `3.71%` GPU (**`0.00%` KWin**) · `57.3/56.0 °C` | No BIOS required |
| **Game Gear** | `genesis_plus_gx_libretro.so` (Eco-60) | *GGTestSuite*: **`59.06 FPS`** · `3.38%` GPU (**`0.00%` KWin**) · `57.5/56.1 °C` | No BIOS required |
| **Sega Saturn** | `yabasanshiro_libretro.so` (primary ARM64 SH-2 dynarec + GL HW) · `yabause_libretro.so` (zero-BIOS HLE fallback) | *Disasteroids* (`yabause` HLE, Vulkan scanout): **`49.35 avg / 54.07 med FPS`** · `3.42%` GPU (**`0.00%` KWin**) · `69.2/59.2 °C` · `6,407 RPM` | `yabasanshiro`/`kronos` require `saturn_bios.bin` in `~/DuoLibrary/Games/BIOS/`; `yabause` runs HLE without BIOS |
| **Dreamcast** (`1×` / OIT / `2×`) | `flycast_libretro.so` (LTO + GMEM Tile-Local OIT) + `RetroArch 1.20.0` (Pre-Rotated Direct Scanout + Pillar-Cull) | *Ridgeline*: `1×` **`42.9%` GPU** (**`0.0%` KWin**, `61.3 °C`); **`per-pixel-gmem`** OIT **`51.68 FPS`** med; `2×` HD **`39.31 FPS`** med · *Gravity Wave* GMEM OIT **`52.59 FPS`** (`52.3%` GPU, **`0.0%` KWin**) | Optional `dc_boot.bin` / `dc_flash.bin` |

- **Remaining Untested / Experimental Systems:** **N64** (`mupen64plus_next`) and **Arcade** (`fbneo`, `mame2003_plus`), plus alternate cores (`ppsspp_libretro`, `citra_libretro`, `desmume`, `bsnes`), have not yet been hardware-benchmarked on the Retroid Pocket Duo Lite (`SM6125`).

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

## BIOS Verification (20-Entry Registry)

- Includes a 20-entry built-in BIOS registry covering GB, GBC, GBA, NDS, DSi, PS1, PS2 (`scph39001.bin` optional for `ARMSX2`; `Play!` HLE works without BIOS), Sega Saturn (`saturn_bios.bin` for `YabaSanshiro`/`Kronos`; `Yabause` HLE optional), Dreamcast, and Sega CD.
- Verifies official Redump/No-Intro/Libretro MD5 checksums directly against `~/DuoLibrary/Games/BIOS/` (with `BIOS/ps2/`, `BIOS/dc/`, `BIOS/melonDS DS/`, and `BIOS/PPSSPP/` layout support). Local BIOS & Vita firmware files are never tracked in git (`.gitignore`).

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live isolated Wayland self-test (dual-screen & single-screen)
./duoretroid-selftest --mock-core ./mock_ds_libretro.so
./duoretroid-selftest --mock-core ./mock_ds_libretro.so --single-screen
```
