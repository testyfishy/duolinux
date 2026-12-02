# DuoRetroid v2 — Dual-Screen Retro Frontend & Embedded `libretro` Host

**DuoRetroid** (`duoretroid`, native `aarch64` binary) is a C++20 / Qt 6 + OpenGL ES dual-screen retro gaming frontend and embedded `libretro` core host engineered for the **Retroid Pocket Duo Lite** (`Qualcomm SM6125` + Adreno 610).

> [!IMPORTANT]
> **Hardware-Tested Pairings Only (`SM6125`):** Only the **7 specific console + emulator pairings** listed in the [Hardware-Tested Console & Emulator Matrix](#hardware-tested-console--emulator-matrix-105501--tested-only) below have been hardware-tested and tuned on the Retroid Pocket Duo Lite:
> 1. **Dreamcast** — `flycast_libretro.so` (via RetroArch Vulkan)
> 2. **PSP** — Standalone `PPSSPPSDL v1.20.4` (Turnip Vulkan 1.3)
> 3. **Nintendo 3DS** — Standalone `Azahar 2126.2` (ARM64 Flatpak, Turnip Vulkan 1.3)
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

- **Smart RAII `duo-gamemode` (`PerformanceMode`):** Defaults to **`Auto`** (`Auto` / `Always On` / `Balanced` in Settings) — automatically locks Adreno 610 to `950 MHz`, Cortex-A73 to `2016 MHz`, and tmpfs `performance` fan boost on demanding 3D & dual-screen systems (`nds`, `dsi`, `3ds`, `psp`, `n64`, `dc`, `psx`, `gc`, `arcade`), while skipping boost on lightweight 2D systems (`gb`, `gbc`, `gba`, `nes`, `snes`, `megadrive`, where tested 2D cores already run with `5.6–7.9×` 60 Hz headroom) to save battery and thermals. Sets `DUORETROID_GAMEMODE_OWNED=1` for standalone wrappers to prevent double refcounting and guarantees balanced RAII teardown on exit/`SIGTERM`.
- **Cortex-A73 Thread Affinity, `uclamp` & Drift-Free Pacing:** Pins embedded `LibretroHost` and standalone launchers (`PPSSPPSDL`, `azahar`, `retroarch`) to Cortex-A73 BIG cores `4–7` with `uclamp_min=640`, drift-free `clock_nanosleep(TIMER_ABSTIME)` frame pacing, verified Turnip/Freedreno env (`TU_DEBUG=noconform`, `MESA_VK_ENABLE_SUBMIT_THREAD=true`, lowercase `mesa_glthread=true`, `MESA_SHADER_CACHE_MAX_SIZE=2G`), and RetroArch `--appendconfig` (`video_fullscreen_x="1200"`, `video_fullscreen_y="675"`, `video_windowed_fullscreen="true"`, `video_max_swapchain_images="2"`) eliminating the `1728×3072` rotated-panel portrait-overscan Vulkan swapchain bug.

Only the **7 exact console + emulator pairings** below have been empirically tested on Retroid Pocket Duo Lite (`SM6125`) hardware:

| Console (Tested) | Exact Verified Core / Standalone | Before | After (SM6125 Tuned) | Measured Gain |
|---|---|---|---|---|
| **Dreamcast** (3D Vulkan) | `flycast_libretro.so` (via RetroArch Vulkan) | `22.10 FPS` · `600.81 ms` p99 (`1728×3072` overscan + `DP-1` spill) | **`60.01 FPS`** · **`16.66 ms` avg** · **`18.90 ms` p99** (`1920×1080` native, zero spill) | **`+171.5%` FPS**, **`-96.9%` p99**, **`31.9×` 1% low** |
| **PSP** (3D Vulkan `2×`) | Standalone `PPSSPPSDL v1.20.4` (Turnip Vulkan 1.3) | `35.00 FPS` · `63.45 ms` p99 (stale `FailedGraphicsBackends` GL fallback, `572 MHz` GPU) | **`59.15–60.24 FPS`** · **`16.60 ms` avg** · **`18.38 ms` p99** (Turnip Vulkan 1.3, `950 MHz` GPU, `-1.5°C`) | **`+72.1%` FPS**, **`-71.0%` p99**, **`+282%` 1% low** |
| **Nintendo 3DS** | Standalone `Azahar 2126.2` (ARM64 Flatpak, Turnip Vulkan 1.3) | `465 MHz` GPU, `1200×625` taskbar clip, missing gamemode | **`950 MHz` GPU**, **`0,0 1200×675` borderless `DSI-1`** + `DP-1` secondary window, RAII gamemode | **`+104.3%` GPU clock**, clean borderless `DSI-1` |
| **Nintendo DS / DSi** (Dual-Screen) | `melondsds_libretro.so` (`1.4.0`, native `DSI-1` + `DP-1` split) | `12.48 ms` avg (`80.1 FPS` uncapped); `49.4%` frame drops on LITTLE A53 | **`8.19 ms` avg (`122.1 FPS` uncapped)** (JIT + fastmem + threaded); **`-93.3%` misses** on A73 `4–7` | **`+52.4%` throughput**, native `DSI-1` + `DP-1` stylus |
| **SNES** / **GBA** / **GB & GBC** | `snes9x_libretro.so`, `mgba_libretro.so`, `gambatte_libretro.so` | `2.11–2.99 ms` avg | **`2.07–2.99 ms` avg (`334–484 FPS` uncapped)** on A73 `4–7` (`Auto` skips gamemode) | **`5.6–7.9×` 60 Hz headroom**, cooler thermals |

- **Untested Systems & Alternate Cores (Experimental — Not Yet Benchmarked on Duo Lite):** ROM folders or optional cores for **NES**, **Genesis / Mega Drive**, **PS1**, **N64**, **GameCube**, and **Arcade / FBNeo**, as well as alternate cores for tested systems (`ppsspp_libretro`, `citra_libretro`, `desmume`, `bsnes`), have **not** yet been hardware-tested or benchmarked on the Retroid Pocket Duo Lite (`SM6125`). Treat them as experimental/untested until benchmarked.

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
