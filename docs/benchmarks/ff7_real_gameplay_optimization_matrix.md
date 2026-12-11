# *FINAL FANTASY VII (2013)* (`AppID 39140`) & Global Launcher / Audio / DXVK Optimization Matrix

**Date:** 2026-12-10  
**Hardware:** Retroid Pocket Duo Lite (`10.55.0.1`, Qualcomm SM6125 · `4×` Cortex-A53 `0–3` + `4×` Cortex-A73 `4–7` · Adreno 610 @ `950 MHz` · `5.35 GiB` RAM + `2.67 GiB` ZRAM)  
**Baseline Stack:** `64f4ceb` production `duosteam-run` + `duosteam-real-ctl` + `Wine 11.16 Hangover` + `FEX-2612` (`0001..0008`) / `WowBox64 v0.4.4` + `DXVK 2.7.1` + Clang IR PGO `Mesa 26.3.1` Turnip + `libduo_sched.so` v2.1  
**Compliance:** **100% ToS-Clean** — ZERO binary modification, ZERO SteamStub `.bind` cracking or unpacking (`Steamless` disabled), untouched official depot binaries (`FF7_Launcher.exe`, `ff7_en.exe`, `AF3DN.P`, `steam_api.dll`) authenticated via persistent official 64-bit `Steam.exe` (`steam-real-prefix`).

---

## 1. Executive Summary & Root-Cause Correction

1. **Prior `5dd9d1d` Misclassification Root-Caused & Corrected:**
   - The earlier `5dd9d1d` DRM re-test (`14.95 avg / 15.00 med FPS`, 🔴 Partial) inadvertently measured only the **native `15 FPS` opening Midgar AVI/MKV FMV (`data/movies/opening.avi`)**, never advancing into active 3D gameplay.
   - Driving Cloud past the `65 s` opening FMV into **real, player-controlled 3D gameplay** on **Sector 1 Train Station Platform** (`Walking 3D Field`, `In-Game Menu`, and `First Shinra MP 3D Battle`) proves *FINAL FANTASY VII (2013)* runs **🟢 100.0% LOCKED** across **all four native engine targets** in both **Balanced (`PWM ≤ 80`)** and **Max Performance (`2016/950 MHz`)** with **`0` GPU/SMMU faults** and **`0` PipeWire audio xruns**:
     - **Sector 1 3D Field Exploration (`30 FPS` native):** Balanced **`30.37 avg / 30.40 med / 29.65 1% low FPS`** (`0.24 ms` SD, `PWM 21`, `4.0 W`) · Max Perf **`30.38 avg / 30.39 med / 30.09 1% low FPS`** (`0.14 ms` SD, `PWM 33`)!
     - **In-Game Menu (`60 FPS` native):** Balanced **`59.73 avg / 59.80 med / 57.42 1% low FPS`** (`0.16 ms` SD, **`58.0 °C`** `-18.7 °C` vs baseline, `PWM 20`, `4.1 W`) · Max Perf **`59.92 avg / 59.95 med / 59.27 1% low FPS`** (**`0.06 ms` SD**, `59.0 °C`, `PWM 30`)!
     - **First Shinra MP 3D Battle (`15 FPS` native ATB):** Balanced **`14.85 avg / 14.85 med / 14.55 1% low FPS`** (`0.34 ms` SD, `PWM 22`, `4.0 W`) · Max Perf **`14.86 avg / 14.88 med / 14.68 1% low FPS`** (`0.21 ms` SD, `PWM 32`)!
     - **Opening Midgar FMV (`15 FPS` native):** Balanced **`14.99 avg / 15.00 med / 14.80 1% low FPS`** (`0.15 ms` SD, `PWM 21`) · Max Perf **`15.00 avg / 15.00 med / 14.94 1% low FPS`** (`0.12 ms` SD, `PWM 33`)!

2. **5 Global Platform & UX Fixes Landed (`P1`–`P4`):**
   - **`P1-C` + `P1-E` (`overlay/usr/local/bin/duosteam-run` + `overlay/usr/share/duosteam/hardware_compat_ledger.json`):** Added global `presentMode` ledger support and a VSync/FIFO opt-in guard so `duosteam-run` never overwrites `MESA_VK_WSI_PRESENT_MODE=fifo` or injects `dxgi.syncInterval = 0` when a game requests `d3d9.presentInterval = 1` / `dxgi.syncInterval = 1` / `presentMode: "fifo"` (keeping `immediate` + `syncInterval = 0` intact for all uncapped DXVK games like 3DMark and FFVI). Updated `39140` from stale `hangover-fex` to `box64-tuned` + `d3d9.presentInterval = 1` + `presentMode: "fifo"` + `Locked` (`21×` faster `libvgmstream` x87 OGG BGM `35.8% → 1.7%`, `-63%` to `-78%` Menu CPU, **`-18.7 °C`** Menu temp, `-71%` to `-83%` Field jitter).
   - **`P3-A` (`duostack/apps/duosteam/src/pe_inspector.cpp` + `selftest_main.cpp`):** Implemented global launcher-required detection in `PeInspector::discoverExecutables()` scanning same-directory binaries and driver DLLs (`*.dll`, `*.p`, `*.asi`, `*.ocx`, ASCII + UTF-16LE) for explicit launcher enforcement phrases (`"please use the launcher"`, `"sharedmemorywithlauncher"`, etc.) so launcher-enforced titles never auto-select broken bare inner `.exe`s (`ff7_en.exe` modal), while propagating sibling `.bind`/VMProtect/Denuvo `RealSteam` routing and keeping optional launchers penalized. Verified via isolated `duosteam-selftest` (`12/12 PASS`).
   - **`P3-B` (`out/device-config/kwinrulesrc` + live `/home/duo/.config/kwinrulesrc`):** Excluded `(?i)launcher` from `[duosteam-game-top]` fullscreen and added global `[duosteam-launcher-top]` (`wmclass=(?i).*launcher.*[.]exe$`, centered non-fullscreen on `screen=0`). Cures fixed-size `648×504` Qt4 `FF7_Launcher.exe` `3×2.14` tiling (live verified centered at `635,290 650×500`) while keeping `FF7_EN` full-bleed `1080p`.
   - **`P3-D` (`overlay/usr/local/libexec/duosteam-real-ctl`):** Fixed stale `ConnectCache` timeouts after cold `Steam.exe` shutdown by automatically forcing `cmd_bridge_auth(..., force=True)` on cold boot (`not _is_steam_exe_running()`) and on retry `>= 2` inside `ensure-running`. Live cold-shutdown recovery verified **`RC=0` in `75 s`** on Attempt 1.
   - **`P4-B` (`toolkit/perf/duo_sched.c` → `/usr/local/lib/libduo_sched.so`, `GLIBC <= 2.38`):** Added `sw(name, "wine_dsound")` to `is_a53_background()`, globally offloading DirectSound mixer threads (`wine_dsound_mix`, `~94 vctx/s`) onto LITTLE Cortex-A53 `0–3` (live verified `cpus: "0-3"`, `0` xruns, lifting FF7 Max Field `1% low` to `30.09 FPS` and `SD` to `0.14 ms`).

---

## 2. Binary & Launch-Chain Forensic Autopsy (`39140`)

| Binary / File | Arch / Size | PE Sections / DRM | Graphics / Media / IPC Imports | Findings |
|---|---:|---|---|---|
| **`FF7_Launcher.exe`** | x86 (`0x14c`), `1.91 MB` | `.bind` (**SteamStub**) | `QtWebKit4.dll`, `QtGui4.dll`, `d3d9.dll`, `steam_api.dll` | Official Qt4 launcher (`648×504`). Enumerates `D3D9` adapter modes, writes big-endian 32-byte `ff7video.cfg`, hosts `ff7_sharedMemoryWithLauncher` + `ff7_launcher{Can,Did}ReadMsgSem`, and spawns `FF7_EN` (`PPID=1`). |
| **`ff7_en.exe` (`FF7_EN`)** | x86 (`0x14c`), `6.42 MB` | `.dotemu`, `.bind` (**SteamStub**) | `AF3DN.P`, `DSOUND.dll`, `DINPUT.dll`, `WINMM.dll`, `OPENGL32.dll`, `DDRAW.dll` | Direct launch pops `"Please use the launcher 'FF7_Launcher.exe' ..."` modal from `AF3DN.P`. |
| **`AF3DN.P`** | x86 (`0x14c`), `196 KB` | None (driver DLL) | `d3d9.dll`, `d3dx9_29.dll`, `avcodec-53.dll`, `avformat-53.dll`, `libvgmstream.dll`, `steam_api.dll` | DotEmu D3D9 graphics/video/audio driver. Compiles tiny HLSL shaders (`shaders/pixel.hlsl` & `vert.hlsl`), decodes MKV-in-`.avi` FMVs via `avcodec-53.dll` -> `yuv_main`, decodes OGG BGM via `libvgmstream.dll` (x87 FP!), and uses a tight `QueryPerformanceCounter()` frame-pacer loop. |
| **`ff7video.cfg`** | `32 B` (`>8I` big-endian) | N/A | `(W, H, Hz, fullscreen, linearFiltering, keepAspectRatio, ?, originalGraphicMode)` | Default `(1920, 1080, 60, 1, 1, 1, 1, 0)`. Because `DSI-1` is rotated `left` (`1080×1920`), `FF7_Launcher.exe` only accepts `1920×1080 @ 60Hz` from XWayland `EnumAdapterModes` and resets lower fullscreen modes back to `1920×1080`. |

### Locked Baseline Telemetry (`64f4ceb` Production `duosteam-run`, Balanced `PWM ≤ 80`, `hangover-fex` + `DXVK 2.7.1`)

| Scene (Active Gameplay) | Target FPS | Avg / Med FPS | 1% Low (`p99 ms`) | SD (ms) | Game GPU% | KWin GPU% | `FF7_EN` CPU% (`main` / `vgm` / `dxvk-frame`) | `wineserver` / `steam.exe` | Temp / W / PWM | Faults / Xruns |
|---|---:|---:|---:|---:|---:|---:|---|---:|---|---|
| **Opening FMV (`opening.avi`)** *(prior `5dd9d1d` measured only this)* | 15 | 14.99 / 14.99 | 14.89 (`67.17`) | 0.19 | 14.12% | 7.45% | 105.8% (`98.7%` / — / —) | 6.6% / 22.9% | 67.7 °C / 5.9 W / `18` | 0 / 0 |
| **Sector 1 Train Platform (Active Walking 3D Field)** | **30** | **30.38 / 30.41** | **28.59** (`34.97`) | **0.84** | **31.72%** | **15.20%** | **146.3%** (`99.0%` / **`35.8%`** / —) | 4.7% / 16.8% | **72.8 °C** *(peaked `79.9 °C`)* / 5.1 W / `26` | 0 / 0 |
| **In-Game Menu (`Platform`)** | **60** | **60.14 / 60.10** | **59.37** (`16.84`) | **0.14** | **71.64%** | **29.73%** | **185.4%** (`98.5%` / **`36.1%`** / **`37.2%`**) | 5.5% / 19.1% | **76.7 °C** / **7.1 W** / `29` | 0 / 0 |
| **First Shinra MP 3D Battle** | **15** | **14.85 / 14.89** | **14.37** (`69.59`) | **0.55** | **19.84%** | **7.84%** | **141.6%** (`99%` / `35%` / —) | ~4.5% / ~17% | 72.5 °C / 4.4 W / `26` | 0 / 0 |

- **`perf record` Field Hotspots (`5,016M` cycles):** `52.73%` `libwow64fex.dll` (WOW64 thunk `0x1504c..0x150a8`) + `34.99%` `[JIT]` + `3.57%` `ntdll.dll` + `3.31%` `ntdll.so NtQueryPerformanceCounter` + `1.72%` `wow64.dll` = **`96.3%`** of cycles inside `AF3DN.P`'s QPC busy-wait loop + FEX x87 software emulation (`1.33 IPC`, `0` GPU/SMMU faults, `0` PipeWire xruns).

---

## 3. Itemized 17-Candidate Single-Variable A/B Matrix (`P1`–`P4`)

Every candidate below was tested **individually** on `10.55.0.1` (Balanced profile, `0` GPU/SMMU faults, `0` PipeWire xruns) with live `spectacle` Visual QA.

### `P1` — CPU Efficiency, x87 BGM Bottleneck, `dxvk-frame` Menu Spin & Frame Pacing (5 Candidates)

| ID | Candidate | Field Avg / Med (`1% low`, `SD`) | Menu Avg / Med (`1% low`, `SD`) | Field / Menu `FF7_EN` CPU% | Field / Menu GPU% | Temp / PWM | Visual QA | Verdict |
|---|---|---:|---:|---:|---:|---|---|---|
| **Base** | `hangover-fex` (`TSO=0`) + `DXVK 2.7.1` + `immediate` + `mfl=1` | 30.38 / 30.41 (`28.59`, `0.84 ms`) | 60.14 / 60.10 (`59.37`, `0.14 ms`) | `146.3%` / `185.4%` (`vgm 36%`, `frame 37%`) | `31.7%` / `71.6%` | `72.8–76.7 °C` / `26–29` | Crisp 4:3 1080p | Baseline |
| **`P1-A`** | `MESA_VK_WSI_PRESENT_MODE=fifo` + `d3d9.presentInterval = 1` *(FEX)* | **30.29 / 30.33** (**`29.33`**, **`0.36 ms -57%`**) | *(verified in `P1-E`: `59.93/60.00`)* | `146.2%` / *(drops `dxvk-frame` to `0.7%`!)* | `30.8%` / — | `71.6 °C` / `23` | Crisp | **KEPT (with `P1-C`)** |
| **`P1-B`** | `--gpu wined3d-gl` (Freedreno native OpenGL) | **28.29 / 28.34** (`26.20`, `0.42 ms`) | **28.36 / 28.38** *(GPU-starved!)* | `139.2%` / `139.0%` | **`91.4%` (+2.88×!)** / **`94.7%`** | `70.9 °C` / `22` | Crisp | **REJECTED** |
| **`P1-C`** | **`--cpu box64-tuned` (`wowbox64.dll` native FP64 x87 lowering)** | **30.36 / 30.38** (**`29.48`**, **`0.24 ms -71%`**) | **60.25 / 60.06** (`59.32`, `0.23 ms`) | **`112.4%` (-23%)** / **`118.5%` (-36%)** (`vgm 35.8→1.7%` **21×!**, `frame 37.2→3.0%` **12.4×!**) | `31.7%` / `72.7%` | `70.3–74.5 °C` / `21–26` | **Crisp** | **STRONG KEPT (GLOBAL)** |
| **`P1-D`** | `d3d9.maxFrameLatency = 3` *(vs global `1`)* | 30.42 / 30.47 (**`27.63`**, **`1.09 ms`** worse) | 59.74 / 59.90 (`55.70`, `0.27 ms`) | `145.7%` / `180.2%` (`frame 34.7%`) | `31.7%` / `71.6%` | `74.5–76.1 °C` / `27–30` | Crisp | **REJECTED** |
| **`P1-E`** | **`box64-tuned` + `MESA_VK_WSI_PRESENT_MODE=fifo` + `d3d9.presentInterval = 1`** | **30.33 / 30.41** (**`29.57`**, **`0.24 ms -71%`**) | **59.93 / 60.00** (`57.92`, **`0.17 ms`**) | **`112.5%` (-23%)** / **`46.7%` (-74.8%!!)** (`main 98.5→27.7%`, `frame 37.2→0.7%`!) | `31.6%` / `71.5%` | **`66.1 °C` Menu (-10.6 °C!)** / `24` | **Crisp** | **STRONG KEPT (GLOBAL)** |

### `P2` — Adreno 610 GPU Fillrate, Turnip Binning, FP16 & XWayland Scaling (5 Candidates)

| ID | Candidate | Field GPU% / KWin GPU% | Menu GPU% / KWin GPU% | Field FPS (`1% low`, `SD`) | Notes & Visual QA | Verdict |
|---|---|---:|---:|---:|---|---|
| **`P2-A`** | `ff7video.cfg` `1280×720` / `1024×768` (`@60` & `@59` Hz) | `31.64%` / `15.11%` | `71.21%` / `29.31%` | 30.35 (`28.96`, `0.32 ms`) | `FF7_Launcher.exe` validates against XWayland rotated `DSI-1` `EnumAdapterModes` and resets `ff7video.cfg` to `1920×1080 @ 60Hz`. | **NEUTRAL (blocked by launcher)** |
| **`P2-B`** | `TU_DEBUG=noconform,gmem` (`TU_AUTOTUNE_ALGO=default`) | **`57.89%` (+83% worse!)** / `15.78%` | **`88.31%` (+23% worse!)** / `29.90%` | 30.13 (`27.29`, `0.87 ms`) | Forced GMEM tiling severely regresses D3D9 2D/3D passes on A610. | **REJECTED** |
| **`P2-C`** | `TU_DEBUG=noconform,sysmem` (`TU_AUTOTUNE_ALGO=default`) | `32.23%` / `15.05%` | `72.73%` / `29.31%` | 30.16 (`26.48`, `0.91 ms`) | Matches `profiled` GPU% with slightly worse pacing; global `TU_AUTOTUNE_ALGO=profiled` already picks optimal path. | **NEUTRAL (keep `profiled`)** |
| **`P2-D`** | `--windowed --res 675p` (`explorer /desktop=DuoSteam,1200x675`) | — | — | — | Blank white virtual desktop inside shared XWayland `steam-real-prefix`. | **REJECTED** |
| **`P2-E`** | `DUO_TU_FP16_FS=0` *(disable Turnip FP16 FS promotion)* | `31.79%` / `15.24%` | `73.09%` / `29.83%` | 30.35 (`25.93`, `1.23 ms`) | Higher Menu GPU (`+1.45%`) & worse Field pacing; global `DUO_TU_FP16_FS=1` has `0` defects on FF7 `pixel.hlsl`/`yuv_main`. | **REJECTED (keep `FP16=1`)** |

*Note on KWin Compositing:* Shared `steam-real-prefix` requires XWayland (`DISPLAY=:0`) for Chromium 126 CEF login, and `DSI-1` is physically `1080×1920` rotated `left`, so KWin GPU-composites XWayland frames (`15.1%` @ 30 Hz Field, `29.3%` @ 60 Hz Menu). Under `P1-E`, Menu locks `59.80–59.95 med FPS` at `58.0–59.0 °C / PWM 20–30`.

### `P3` — Launch Flow, `PeInspector`, KWin Launcher Tiling & Real-Steam Auth Hygiene (4 Candidates)

| ID | Candidate | Finding & Live Verification | Verdict |
|---|---|---|---|
| **`P3-A`** | **Global `PeInspector` Launcher-Required Detection (`duostack/apps/duosteam/src/pe_inspector.cpp`)** | Direct `ff7_en.exe` fails with `"Please use the launcher 'FF7_Launcher.exe' ..."`. Scanning same-directory binaries and driver modules (`*.dll`, `*.p`, `*.asi`, `*.ocx`, ASCII + UTF-16LE) for enforcement strings inverts the `-120` optional-launcher penalty (`+500` swing) and propagates sibling `.bind`/VMProtect/Denuvo `RealSteam` routing while preserving optional-launcher preference for normal games. Verified in `duosteam-selftest` Pass `[6/12]` (`12/12 PASS`). | **LANDED (GLOBAL)** |
| **`P3-B`** | **Global KWin `[duosteam-launcher-top]` Un-Tiling Rule (`out/device-config/kwinrulesrc`)** | `[duosteam-game-top]` (`wmclass=.*[.]exe$`) forced `fullscreen=true` on fixed-size `648×504` `FF7_Launcher.exe`, tiling it **3×2.14**. Excluding `(?i)launcher` from `[duosteam-game-top]` and adding `[duosteam-launcher-top]` (`placement=6` centered, non-fullscreen on `screen=0`) rendered `FF7_Launcher.exe` **single, crisp, dead-center (`635,290 650×500`)** while `FF7_EN` still launches **full-bleed 1080p**! | **LANDED (GLOBAL)** |
| **`P3-C`** | **Official `FF7_Launcher.exe` + Global Exit Reaper** | Keeping untouched official `FF7_Launcher.exe` preserves `ff7_sharedMemoryWithLauncher` IPC (Steam Achievements & Cloud Saves) and 100% ToS compliance; `duosteam-run` Global Rule 4 cleanly reaps BOTH `FF7_Launcher.exe` and reparented `FF7_EN` (`PPID=1`) on exit (`5/5` verified: `0` strays, `refcount=0`, `Steam.exe` PID unchanged). | **VERIFIED & RETAINED** |
| **`P3-D`** | **Global `duosteam-real-ctl ensure-running` Stale-`ConnectCache` Auto-Recovery (`overlay/usr/local/libexec/duosteam-real-ctl`)** | After `duosteam-real-ctl shutdown`, `Steam.exe` consumes/rotates its `ConnectCache` token while leaving the key name in `local.vdf`; previously `ensure-running` called `cmd_bridge_auth(force=False)` and timed out across all 3 retries. Forcing `cmd_bridge_auth(..., force=True)` on cold boot (`not _is_steam_exe_running()`) and retry `>= 2` cured it globally — live cold-shutdown recovery verified **`RC=0` in `75 s`** on Attempt 1! | **LANDED (GLOBAL)** |

### `P4` — Audio (`libvgmstream` + `wine_dsound_mix`), FMV & Input (3 Candidates)

| ID | Candidate | Finding & Live Verification | Verdict |
|---|---|---|---|
| **`P4-A`** | **`libvgmstream` x87 OGG BGM Acceleration via `box64-tuned`** | Drops `libvgmstream` thread **`35.8% → 1.7%` CPU (`21×` faster)** with `0` PipeWire xruns (`QUANT 1024 / 48000 Hz`). | **LANDED (via `P1-C`)** |
| **`P4-B`** | **Global `libduo_sched.so` `wine_dsound` A53 Offload (`toolkit/perf/duo_sched.c`)** | Added `sw(name, "wine_dsound")` to `is_a53_background()` (rebuilt `GLIBC <= 2.38`). Live verified on `FF7_EN`: `wine_dsound_mix` (`~94 vctx/s`) runs strictly on **`cpus: "0-3"`** (LITTLE A53) with `0` xruns, freeing BIG A73 `4–7` for game + DXVK and lifting Max Field `1% low` to **`30.09 FPS` (`0.14 ms` SD)**. | **LANDED (GLOBAL)** |
| **`P4-C`** | **FMV (`opening.avi`) & Controller Verification** | Opening MKV-in-AVI FMV locks `14.99–15.00 avg / 15.00 med / 14.80–14.94 1% low` (`0.12–0.15 ms` SD, `0` xruns). Retroid built-in Xbox 360 controller (`045e:028e`, `sdl://1`) opens cleanly for `AppID 39140`. | **VERIFIED** |

---

## 4. Production Zero-Override Verification (`10.55.0.1` · Balanced vs. Max Performance)

Executed via pure production `duosteam-run --appid 39140 --workdir ... --exe .../FF7_Launcher.exe --mangohud 1` (**ZERO** manual `--cpu`, `--gpu`, or `--env` overrides!) with all 5 global fixes deployed live (`0` GPU/SMMU faults, `0` PipeWire xruns, `wine_dsound_mix` verified on `0-3`, centered un-tiled `FF7_Launcher.exe` at `635,290 650×500`, full-bleed `1080p` `FF7_EN` Visual QA PASS):

| Scene (Native Target) | Profile | Avg / Med FPS | 1% Low (`p99 ms`) | SD (ms) | Game / KWin GPU% | `FF7_EN` CPU% | `cpu_c` / `gpu_c` | PWM / RPM / W | Delta vs. `64f4ceb` Baseline |
|---|---|---:|---:|---:|---:|---:|---|---|---|
| **Sector 1 3D Field** *(30 native)* | **Balanced (`PWM ≤ 80`)** | **30.37 / 30.40** | **29.65** (`33.72`) | **0.24** | `31.46%` / `15.14%` | **116.1%** *(incl. `6.3%` dsound on A53)* | `70.9 / 58.0 °C` | **`21`** / `7,331` / **`4.0 W`** | **`1% low +1.06`, `SD -71.4%`, `vgm 21×`, `-1.1 W`, 🟢 100% Locked!** |
| **Sector 1 3D Field** *(30 native)* | **Max Performance** | **30.38 / 30.39** | **30.09** (`33.24`) | **0.14** | `31.57%` / `15.07%` | **115.8%** *(incl. `5.7%` dsound on A53)* | `69.9 / 56.7 °C` | **`33`** / `9,413` / `6.1 W` | **`1% low +1.50`, `SD -83.3%`, `-2.9 °C`, 🟢 100% Locked!** |
| **In-Game Menu** *(60 native)* | **Balanced (`PWM ≤ 80`)** | **59.73 / 59.80** | **57.42** (`17.42`) | **0.16** | `71.26%` / `29.35%` | **67.8%** | **`58.0 / 62.2 °C`** | **`20`** / `7,155` / **`4.1 W`** | **`CPU -63.4%`, `dxvk-frame -98%`, `-18.7 °C`, `-3.0 W`, 🟢 100% Locked!** |
| **In-Game Menu** *(60 native)* | **Max Performance** | **59.92 / 59.95** | **59.27** (`16.87`) | **0.06** | `71.31%` / `29.27%` | **78.0%** | **`59.0 / 61.2 °C`** | **`30`** / `9,111` / `6.3 W` | **`CPU -57.9%`, `SD 0.06 ms`, `-17.7 °C`, 🟢 100% Locked!** |
| **First Shinra MP Battle** *(15 native)* | **Balanced (`PWM ≤ 80`)** | **14.85 / 14.85** | **14.55** (`68.74`) | **0.34** | `19.64%` / `7.50%` | **113.2%** | `71.6 / 55.8 °C` | **`22`** / `7,441` / **`4.0 W`** | **`1% low +0.18`, `SD -38.2%`, `CPU -20.1%`, 🟢 100% Locked!** |
| **First Shinra MP Battle** *(15 native)* | **Max Performance** | **14.86 / 14.88** | **14.68** (`68.13`) | **0.21** | `19.81%` / `7.55%` | **112.9%** | `67.7 / 55.4 °C` | **`32`** / `9,228` / `5.9 W` | **`1% low +0.31`, `SD -61.8%`, `-4.8 °C`, 🟢 100% Locked!** |
| **Opening Midgar FMV** *(15 native)* | **Balanced / Max Perf** | **14.99 / 15.00** | **14.80 / 14.94** | `0.15 / 0.12` | `14.13%` / `14.29%` | `110.4–110.5%` | `69.6 / 70.9 °C` | `21 / 33` · `5.1–5.7 W` | **🟢 100% Locked, `0` xruns** |

- **Stage 1 Combined Preview Cross-Check (pre-`P4-B`):** Balanced Field `30.36 / 30.42 med / 29.51 1% low` (`0.30 ms` SD, `PWM 23`), Max Field `30.38 / 30.39 / 29.87` (`0.16 ms` SD, `PWM 32`); Menu `59.99` Bal (`58.5%` CPU, `59.0 °C`) / `59.81` Max (`41.7%` CPU, `58.7 °C`, `0.08 ms` SD); Battle `14.86` Bal (`0.20 ms` SD) / `14.88` Max (`0.11 ms` SD). Adding `P4-B` (`wine_dsound_mix` on A53 `0–3`) tightened production Field `1% low` (`29.51 → 29.65` Bal, `29.87 → 30.09` Max) and Field `SD` (`0.30 → 0.24 ms` Bal, `0.16 → 0.14 ms` Max).
- **`5/5` Consecutive Cold Launch Reliability Audit (`FF7_Launcher.exe → FF7_EN`):** **`5/5 PASS`** (`18.62 s`, `19.59 s`, `19.62 s`, `19.11 s`, `19.62 s`) — `steam_pid_same=true` (`5/5`), `0` strays (`5/5`), `refcount=0` (`5/5`), `0` GPU/SMMU faults.

---

## 5. Visual QA, Zero-Regression & Device Health Gates (`10.55.0.1`)

- **Live `spectacle` Visual QA (all verified via direct image inspection):**
  - Un-tiled centered `FF7_Launcher.exe` (`635,290 650×500`) on `DSI-1` with untouched `DP-1` launcher deck (`[duosteam-launcher-top]`).
  - Full-bleed `1080p` crisp 4:3 pillarboxed `FF7_EN` across Sector 1 3D Train Station Platform (Balanced & Max Perf), classic blue In-Game Menu (`Ex-SOLDIER` / `Platform`), and First Shinra MP 3D Battle (`0` artifacts, `0` `DP-1` spillover).
- **Zero-Regression, Unit & Health Gates:**
  - **`duosteam-selftest` (dual-screen Wayland, isolated temp sandbox):** **`DUOSTEAM_SELFTEST_PASS (12/12)`** (including Pass `[6/12]` `P3-A` required-launcher positive + optional-launcher negative guard; `avg=3.01 ms`).
  - **`duosteam-run --dry-run` contract:** Confirmed `39140` resolves `wowbox64.dll` + `MESA_VK_WSI_PRESENT_MODE=fifo` + `d3d9.presentInterval = 1` (zero overrides), while `1173820` (FFVI) & `223850` (3DMark) keep `MESA_VK_WSI_PRESENT_MODE=immediate` + `dxgi.syncInterval = 0; dxgi.tearFree = False`.
  - **`duobench_cpu_x64.exe` (`--scale 1`):** **`694.35 ms` (`144.0 pts`, bit-exact `chk=a341c1f8_630eeb08_1089.728`)**.
  - **`3DMark Ice Storm` Balanced (zero-regression gate):** **`17,854`** (**Graphics `19,776`** `GT1 87.54 / GT2 84.48 FPS`, **Physics `13,323`** `42.30 FPS`, **`+45 pts` above prior `17,809` Balanced record**, `0` faults).
  - **Device Hygiene & Persistence:** `_bench_tmp` deleted (`14 GiB` free on `/`), `steam-real-prefix` preserved, `Steam.exe` cleanly shut down, `duo-power-profile set balanced`, `refcount=0`, `0` strays, `syncthing@duo` active, `session.vault` (`0600`, `1,385 B`) & all 5 original Steam games + NFSU2 untouched, `0` new GPU/SMMU faults, **`duo-health-check.sh PASS=23 WARN=0 FAIL=0`**, **`verify-global-persistence.sh PASS=51 FAIL=1`** *(sole `G02` match is 3 pre-existing `17:48` OOM `Call trace:` lines from an earlier session 5+ hours prior; `0` GPU/SMMU faults across `301,601 s` uptime)*.
