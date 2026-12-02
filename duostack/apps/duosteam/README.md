# DuoSteam v2 — Dual-Screen Windows & Steam Game Launcher

**DuoSteam** (`duosteam`, `997 KB` stripped `aarch64` binary) is a lightweight native C++20 / Qt 6 dual-screen **Steam & local Windows game launcher** built for the **Retroid Pocket Duo Lite** (`SM6125` + Adreno 610). Running at **`50–60 MB` VmRSS** (`~12–15×` less RAM than the Electron Steam client), it pairs a passwordless QR-authenticated Steam library and depot downloader with an A/B-tuned ARM64 Wine/Box64/FEX/DXVK runtime and an in-game bottom-screen PC Trackpad & Macro Companion Deck.

## Dual-Screen Layout

- **Top Screen (`DSI-1` `1200×675` fullscreen — *Stage*):**
  - Hard QR-Only Login Gate when signed out (zero leaked library/tabs/settings).
  - HiDPI `300×450` cover art (`_stage_v2.jpg`) over a smooth `600×338` 3-pass blurred Steam hero backdrop (`_hero_v2.jpg`), honest hardware-tested compatibility badges (`Untested` by default; verified ledger seeded from `/usr/share/duosteam/hardware_compat_ledger.json`), `Installed Locally` pill, and borderless fullscreen Windows game output (`675p` native `DSI-1` default via KWin `[duosteam-game-top]` + `--window-mode borderless`).
  - Interactive top-screen OSK docking (`AppId::DuoSteam`) when `duo-kbd` opens on `DP-1`.
- **Bottom Screen (`DP-1` `800×520` zero-clipping — *Companion Deck*):**
  - **Library:** Normalized `0600` SQLite WAL + FTS5 game list, virtual `QListView`, persistent green **`Installed`** badges & fixed **`Local`** filter (downloaded Steam titles + custom local EXEs preserved across syncs and restarts), and honest `Untested` / hardware-tested compatibility labels.
  - **Per-Game Tuning, Hardware Test Recorder & Save Backups:** Instant `PeInspector` (`~1.0 ms`) PE32/PE32+/ELF64 & `.bind` SteamStub auto-profiling, white `✓` / red `✕` vector toggles (`DuoToggleCheckBox`), per-game translator/renderer/resolution/borderless/FPS cap overrides, in-app **Hardware Test Status** recorder (auto-filled from last MangoHud session), and **Zstd-1 `SaveSnapshotter`** (`~45 ms` SHA-256 deduplicated backup & atomic restore).
  - **Downloads Queue:** Headless ARM64 **`DepotDownloader 3.4.0`** pinned to Cortex-A53 with pause/resume/cancel, MB/s progress, and lid-closed Wi-Fi keep-awake (`syncDownloadKeepAwakePid()`).
  - **In-Game Companion Mode:** Horizontal anti-aliased live **Frame-Time Graph (`ms`)** (`200`-sample buffer, `16.7 ms` / `33.3 ms` guides, `Now / Avg / p99`, MangoHud v0.7.1 timestamped CSV streaming), live SM6125 telemetry (A73 `2016 MHz` / Adreno 610 `950 MHz` / RAM+ZRAM), 1-tap FPS cap, side-by-side Top Brightness & Volume sliders, **Exit Game** (`setsid`/`-PGID` + `wineserver -k`), kernel **`/dev/uinput` PC Mouse Trackpad**, **2-page Hotkey Macro Deck**, and manual **`DuoDarkTrackpad`** (`🌙 Dim Screen`, auto-sleep OFF by default).
  - **Settings & About:** Account Sign Out, Theme selector (`Midnight Slate` / `Soft Dark`, zero top-bar Theme button, zero AMOLED Black), 5 configurable **Telemetry Deck** toggles (`Show Frame-Time Graph`, `Show FPS`, `Show CPU & Temp`, `Show GPU`, `Show Memory`), and uniform **About** technical details card.

## Security & Passwordless QR Authentication

- **100% QR-Only Steam Auth:** Uses native `IAuthenticationService/BeginAuthSessionViaQR/v1` + `PollAuthSessionStatus/v1` with `k_EAuthTokenPlatformType_SteamClient` (`platform_type = 1`), integer-scaled `libqrencode.so.4` QR codes, and live countdown — zero password, 2FA code, or Web API key entry fields.
- **Encrypted Vault & Ephemeral Bridge:** Stores session credentials in a `0600` **AES-256-GCM** `session.vault` (`libcrypto.so.3`) with offline cached-session support; passes credentials to `DepotDownloader` only via a `0600` tmpfs `account.config` shredded on exit, sign-out, or queue drain.

## SM6125 Runtime Stack (`duosteam-run` v2.0.0)

Orchestrated via [`overlay/usr/local/bin/duosteam-run`](../../../overlay/usr/local/bin/duosteam-run), [`toolkit/gaming/setup-arm64-godot3-runtime.sh`](../../../toolkit/gaming/setup-arm64-godot3-runtime.sh), [`toolkit/gaming/setup-arm64-jvm-runtime.sh`](../../../toolkit/gaming/setup-arm64-jvm-runtime.sh), [`toolkit/gaming/setup-arm64-nwjs-runtime.sh`](../../../toolkit/gaming/setup-arm64-nwjs-runtime.sh), [`toolkit/gaming/duosteam-3dmark-runner.py`](../../../toolkit/gaming/duosteam-3dmark-runner.py), [`toolkit/gaming/duo-gamemode-ctl`](../../../toolkit/gaming/duo-gamemode-ctl), and [`out/device-config/kwinrulesrc`](../../../out/device-config/kwinrulesrc):
- **Native ARM64 NW.js / HTML5 Runtime (`/opt/duosteam/arm64-nwjs/`):** Automatically detects NW.js / HTML5 games (`package.json` with `.html`/`.htm` `"main"` + `nw.dll` / `nw_elf.dll` / `icudtl.dat` / `assets/node-webkit.html` / `www/index.html`; `--runtime auto|native-nwjs|native-godot3|native-jvm|3dmark-ipc|wine`) to run natively on official **NW.js `v0.121.0` (`linux-arm64`, Chromium 158)** via ANGLE **Freedreno GLES 3.2** (`mesa_glthread=false`, `vblank_mode=0`, `--class=duosteam-nwjs`, KWin `[duosteam-nwjs-top]` full-bleed `1920×1080` on `DSI-1`). Uses a read-only shadow overlay (`duosteam-nwjs-stage.py`, `~/.cache/duosteam/nwjs-stage/<gamekey>/`) so original game directories remain 100% untouched, bundles a generalizable offline **`greenworks`** JS stub (`NODE_PATH` + nested `assets/modules/greenworks-*` overlay), streams real compositor frame times in MangoHud v0.7.x CSV format to `DP-1`'s `FrameTimeGraphWidget` (avoiding `libMangoHud_dlsym.so` Chromium allocator deadlock), persists saves under `~/.local/share/duosteam/nwjs-data/<gamekey>/`, and reaps both `-PGID` and detached `chrome_crashpad_handler` helpers cleanly on `Exit Game`.
- **Native ARM64 Godot 3.x Runtime (`/opt/duosteam/arm64-godot3/`):** Automatically detects Godot 3.x `.pck` packs (`GDPC` magic, `fmt<=1`, `3.0–3.7`) to run natively on ARM64 **Godot 3.7.dev** (`GLES2`, `mesa_glthread=true`, `vblank_mode=0`, built-in offline `GodotSteam` 3.x singleton, `DUOSTEAM_WM_CLASS=duosteam-godot3`, Retroid Pocket Duo Lite `gamecontrollerdb.txt`, KWin `[duosteam-godot3-top]` full-bleed `1920×1080` on `DSI-1`) with zero Wine/FEX and untouched `.pck` files.
- **Native ARM64 JVM / libGDX Runtime (`/opt/duosteam/arm64-jvm/`):** Automatically intercepts Packr `config.json` / libGDX / LWJGL2 Java titles to run natively on **ARM64 OpenJDK 21** with **Generational ZGC** (`-XX:+UseZGC -XX:+ZGenerational -Xms512m -Xmx1G -XX:+AlwaysPreTouch`), `mesa_glthread=false`, automatic `Display.sync()` double-pacer removal, MangoHud `gl_vsync=0,fps_limit=60,fps_limit_method=late`, `-O3` ARM64 `liblwjgl64.so` (`DUOSTEAM_WM_CLASS=duosteam-jvm`, hardware `glBlitFramebuffer` `675p→1080p` scaler), `libgdx64.so`, OpenAL Soft, and an offline `libsteamworks4j.so` JNI stub.
- **Zero-CEF 3DMark Choros IPC Runner (`/usr/local/bin/duosteam-3dmark-runner`):** Auto-dispatched on `3DMark.exe` (`--runtime 3dmark-ipc`) to drive authentic Futuremark DX11 workloads (Ice Storm, Cloud Gate, Sky Diver, Fire Strike) in `<400 MiB` RAM full-bleed on `DSI-1` with live MangoHud telemetry on `DP-1` and official Futuremark score calculation.
- **CPU Translators & Clocks:** **Hangover `11.16`** (native ARM64 Wine + `wowbox64.dll` + FEX `2608` ARM64EC/WoW64, with verified TSO-safe `FEX_TSOENABLED=0; FEX_MULTIBLOCK=1; STAGING_SHARED_MEMORY=1` scoped strictly to non-JVM Unity IL2CPP & 3DMark workloads) and **Box64 `v0.4.5`**; `duo-gamemode` locks Adreno 610 to **`950 MHz`** and Cortex-A73 to **`2016 MHz`** with tmpfs `performance` fan override (atomically restored on exit).
- **Graphics Backends:** Native ARM64EC **DXVK `v2.7.1`** default (`--gpu dxvk`, `MESA_VK_ENABLE_SUBMIT_THREAD=true`, `dxvk.enableGraphicsPipelineLibrary = False; d3d11.cachedDynamicResources = a; dxvk.maxFrameLatency = 1; dxvk.numCompilerThreads = 3` — fixing Turnip A610 black swapchains on Unity 2019+ D3D11 titles), **DXVK-Sarek `v1.14.1`** (`--gpu dxvk-sarek`), and **WineD3D / Freedreno GL 4.6** (`--gpu wined3d-gl|native`, `renderer=gl;csmt=on`, lowercase `mesa_glthread=true`) — enforcing Turnip ICD (`10_freedreno_a610.json`) to prevent `llvmpipe` fallback.
- **Borderless Fullscreen & Telemetry:** `--window-mode borderless` (`675p` default; automatic `-screen-width 1920 -screen-height 1080 -screen-fullscreen 1` for borderless Unity DXVK games) paired with KWin `[duosteam-game-top]` & `[duosteam-godot3-top]` snaps games full-bleed on `DSI-1`; MangoHud v0.7.1 logs invisible CSVs (`alpha=0,background_alpha=0,log_interval=250,autostart_log=2`, `MANGOHUD_DLSYM=1`, `fps_limit_method=late` for JVM/Wine, `early` for Godot 3) straight to the `DP-1` Frame-Time Graph.
- **Steamworks & Performance:** Low-RAM **`gbe_fork`** Steamworks shim (with Real Steam fallback), **`Steamless` `v3.1.0.5`**, Cortex-A73 big-core pinning (`taskset -c 4-7 uclampset -m 640`), hardlink prefix management, and unified `/home/duo/.cache/duosteam/` shader/dynarec cache vault.

## Measured Hardware Highlights (SM6125)

| Benchmark / Title | Tier | Result |
|---|---|---|
| **Slay the Spire** (`646570`) | **Verified** | **Native ARM64 OpenJDK 21 (Gen-ZGC) + Freedreno GL 4.6 (`mesa_glthread=false`, `675p→1080p` blit + MH `fps_limit=60,late`):** **`59.78 FPS`** (`16.73 ms` avg / `16.66 ms` p50 / `28.35 ms` p99, **`sd=2.82 ms` `-26.8%`**, **`max=31.61 ms` `-66.0%`**, zero `>32 ms` pauses), `10.3 s` GL splash, native gamepad |
| **Brotato** (`1942280`) | **Verified** | **Native ARM64 Godot 3.7.dev + Freedreno GLES2 (`vblank_mode=0`, `1080p` full-bleed `DSI-1`):** **`65.85 FPS`** Wave 1 combat (`16.09 ms` avg / `16.66 ms` p50 / `22.56 ms` p99 / `44.33 FPS` 1% low / `sd=3.33 ms`, `+50.6%` over GLES3), `27.1 s` cold boot (eliminates Wine+FEX `>95 s` stall), native gamepad |
| **3DMark** (`223850`) | **Playable** | **Zero-CEF Choros IPC (`duosteam-3dmark-runner`, `<400 MiB` RAM, DXVK 2.7.1 `GPL=False`, `FEX_TSO=0`):** Official **Ice Storm Score `8,631`** (**Graphics `9,432`**: GT1 `44.06 FPS` / GT2 `38.46 FPS`; **Physics `6,655`**: `21.13 FPS`), full-bleed `DSI-1`, `≤61.2°C` |
| **FINAL FANTASY VI** (`1173820`) | **Playable** | **DXVK 2.7.1 `GPL=False` + `FEX_TSO=0` (`1080p` full-bleed):** crisp Title & Narshe Town gameplay (`7.8–9.6 FPS`, single-thread IL2CPP FEX CPU-bound); **`14.40 FPS` avg (`23.7 FPS` median / `42.21 ms` p50)** on `wined3d-gl + mesa_glthread=true + CSMT + FEX_TSO=0` |
| **CrossCode** (`368340`) | **Verified** | **Native ARM64 NW.js `v0.121.0` + ANGLE Freedreno GLES 3.2 (`mesa_glthread=false`, `vblank_mode=0`, `1080p` full-bleed `DSI-1`):** **`59.96 FPS`** Title Screen (`16.68 ms` avg / `16.80 ms` p99 / `sd=0.06 ms`), **`48.58 FPS`** night-lit gameplay (`20.59 ms` avg / `19.60 ms` p50 / `42.50 ms` p99 / `23.53 FPS` 1% low / `sd=6.23 ms`, `+45.6%` FPS & `-50.9%` jitter vs Turnip Vulkan ANGLE `33.36 FPS`), active PipeWire stereo audio, offline Greenworks JS stub, persistent saves, untouched game dir |
| Cold Shell Startup & RSS | — | **`599 ms`** (`50.8–60.3 MB` VmRSS vs `1.2–1.5 GiB` Electron Steam) |
| `duobench_d3d11_x64` (`DXVK 2.7.1` ARM64EC) | — | `-33.4%` init, `-22.0%` p99 (`103.3 ms`) vs `dxvk-sarek`; `19.03 FPS` (`51.4 ms` p50) on `wined3d-gl + glthread` |
| 2,000-Game Library Sync / FTS5 Search | — | **`655–682 ms`** 5% delta sync · **`4.98–5.55 ms`** FTS5 search |
| Save Snapshot (Zstd-1 + SHA-256) | — | **`~42–48 ms`** per snapshot (`315.8×` ratio) with atomic restore |

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live Wayland self-test (10/10 dual-screen + 10/10 --single-screen)
./duosteam-selftest
./duosteam-selftest --single-screen
```
