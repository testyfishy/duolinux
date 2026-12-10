# DuoLinux Gaming Architecture Philosophy — The 3-Tier Umbrella Strategy

> **How a 5.3 GiB ARM64 Linux handheld (`Qualcomm SM6125` · 4× Cortex-A73 + 4× Cortex-A53 · Adreno 610) plays PC & Steam games at locked 60 FPS without per-game hacks — by routing at the engine layer, hardening the global Windows translation stack, and keeping per-title hints strictly declarative.**

> [!IMPORTANT]
> **Current Production Baseline (`2026-12-10`, `fd48507`):** The architecture below has scaled far beyond its initial 6-runtime / `Mesa 25.0.7` / `39-bit VA` / `FEX-2608` launch draft:
> - **Tier 1 Native ARM64 Runtimes:** Expanded from `6` → **`16` shipped & verified engine families** (`JVM/libGDX`, `Godot 3.7`, `Godot 4.4`, `NW.js/RPG Maker MV/MZ`, `LÖVE 2D`, `Mono/FNA`, **`Ren'Py 8.6.2`**, **`Electron 35.7.5`**, **`HashLink 2.0.0`**, **`EasyRPG 0.8.1.1`**, **`ScummVM 2.9.0`**, **`AGS v3.6.3.17`**, **`OpenMW 0.49.0`**, **`DevilutionX 1.5.5`**, **`GZDoom g4.14.2`**), all wired to universal **`libduo_sched.so` v2**!
> - **Tier 2 Stack & Kernel:** Now runs **48-bit VA Lean `K1` `7.2.11-nf-va48-a73-p2`**, Clang IR PGO **`Mesa 26.3.1` `0001..0007`** (`0004` direct scanout, `0006` LRZ, `0007` guarded FP16 FS), **`FEX-2612` (`0001..0008` — `2 MiB` PMD, `RET x30` RAS, `ubfiz`, ARMv8.0 non-LSE2 `SIGBUS` & lock-free `CallRetStack` fixes)**, ARM64EC **`DXVK 2.7.1` ICF/UMA** (`maxChunkSize=32`, `d3d9.maxFrameLatency=1`, `enableDescriptorBuffer=False`), **`duo_unity_opt.dll` v2**, PE32/PE32+ **`duosteam-unity-evmd.py` v2**, opt-in `VkLayer_duo_rcas` (`DUO_VK_RCAS=0` default), and Quiet-First **Balanced `1804.8/950` (`PWM ≤ 80`, `uclamp=384` Bal / `512` Max)** — delivering **`3DMark Ice Storm` `17,268` (`17,304` peak) Bal / `17,526` Max ★** (`Gfx 19,324`, `Phys 13,226`).
> - **Retro Emulation & Ports:** Expanded from `14` → **`19` hardware-tested consoles + Recompiled Native Ports** (*NFS: Underground 2*) — see [**`docs/PERFORMANCE.md`**](PERFORMANCE.md) and [**`docs/GAME_COMPATIBILITY.md`**](GAME_COMPATIBILITY.md) for current matched Balanced vs. Max Performance numbers.

---

## 1. Why 1-to-1 Per-Game Tuning Fails

There are over **100,000 games on Steam**. Treating each game as a bespoke engineering project — hardcoding game titles into shell launchers, hand-patching individual executables, or shipping one-off scripts per Steam AppID — does not scale. It creates fragile technical debt, breaks when a game updates, and leaves 99.99% of a user's Steam library untouched.

On an ARM64 handheld like the **Retroid Pocket Duo Lite** (`SM6125`, `5.3 GiB` RAM, Adreno 610 GPU, `1080×1920@60` rotated `DSI-1` top screen + `1280×960@60` `DP-1` bottom touchscreen), raw brute force is not an option either. Every megabyte of RAM, every millisecond of `kwin_wayland` compositor GPU time, and every x86-64 → ARM64 JIT cycle matters.

DuoLinux solves this by applying engineering leverage at the **highest-multiplier layer possible**:

1. **Tier 1 — Native ARM64 Engine Runtimes (`0%` x86 translation):** Intercept cross-platform game engines by binary/file signature at launch and run the game's untouched Windows Steam assets directly on native ARM64 Linux runtimes. **One engine runtime unlocks hundreds to thousands of Steam titles simultaneously** — cutting RAM `3–10×`, cold boot `4–20×`, and often hitting locked `60 FPS` at **literal `0 RPM` silent fan** on the `Balanced` power profile.
2. **Tier 2 — Hardened Global Windows Translation Stack (`Wine 11.16 ARM64EC + FEX + /dev/ntsync + Native ARM64EC DXVK 2.7.1 + Mesa Turnip`):** When a title truly requires Windows binary execution (e.g., native C++/Unity/Unreal/DirectX engines), run it on a single empirically dissected, zero-bloat translation stack where every global default — from kernel `/dev/ntsync` and `50 µs` PM QoS to RAII KWin NightLight inhibit and asymmetric Cortex-A53 thread offloading — was proven by paired A/B telemetry on real SM6125 silicon.
3. **Tier 3 — Lightweight Data-Driven Hints (`hardware_compat_ledger.json`):** Keep **zero hardcoded game names** inside `duosteam-run`. Per-class and hardware-verified launch hints (`wayland`, `renderScale`, `tuDebug`, `extraArgs`) live purely in declarative JSON, paired with honest **Asymmetric Fuzzy-Logic PC Spec Screening (`Unlikely Playable`)** and **Automatic Bidirectional Steam Cloud Sync**.

---

## 2. The 3-Tier Routing Architecture

Every game launched through **DuoSteam** (`duosteam`) and **`duosteam-run` v2.0.0** passes through the same deterministic, signature-driven routing pipeline:

```mermaid
flowchart TD
    Launch["Steam / Local Game Launch (duosteam-run v2.0.0)"] --> Inspect["Zero-Alloc Binary & File-Signature Inspection (PeInspector + duosteam-run)"]

    Inspect --> T1Check{"Matches Tier 1 Native ARM64 Engine Signature?"}

    T1Check -- "Yes (0% x86 / 0% Wine / 0% FEX)" --> T1Hub["Tier 1: Native ARM64 Engine Bypass (16 Shipped Engine Families)"]
    T1Hub --> R_JVM["JVM / libGDX (OpenJDK 21 Gen-ZGC)"]
    T1Hub --> R_G3["Godot 3.x (GDPC ver_major=3 · ARM64 Godot 3.7)"]
    T1Hub --> R_G4["Godot 4.x (GDPC ver_major=4 · ARM64 Godot 4.4.1)"]
    T1Hub --> R_NW["NW.js / HTML5 (ARM64 NW.js 0.121 · Wayland Ozone)"]
    T1Hub --> R_LOVE["LÖVE 2D (ARM64 love 11.5 · LuaJIT 2.1)"]
    T1Hub --> R_FNA["Mono / FNA (CLR Dir #14 · Mono 6.12 + FNA3D 25.01)"]

    T1Check -- "No (Native Win32/Win64 Engine)" --> T2Hub["Tier 2: Hardened Global Windows Translation Stack"]
    T2Hub --> T2_Wine["Wine 11.16 Hangover ARM64EC + /dev/ntsync + 39-bit VA Skip"]
    T2_Wine --> T2_CPU["FEX ARM64EC / WoW64 (Safe Non-JVM TSO=0) + Box64 v0.4.5"]
    T2_CPU --> T2_GPU["Native ARM64EC DXVK 2.7.1 + Mesa Turnip A610 + winewayland.drv"]

    T3["Tier 3: Declarative Ledger (hardware_compat_ledger.json) + PC Spec Screener + Steam Cloud Sync"] -. "Opt-in hints (wayland, renderScale, tuDebug, extraArgs)" .-> T2Hub
    T3 -. "1:1 PICS ufs Cloud Saves (Linux & Windows Roots)" .-> T1Hub
    T3 -. "1:1 PICS ufs Cloud Saves (Wine Prefix & Root 0)" .-> T2Hub

    R_JVM & R_G3 & R_G4 & R_NW & R_LOVE & R_FNA & T2_GPU --> Shared["Shared SM6125 Platform Layer: RAII KWin NightLight Inhibit (-84–90% KWin GPU) · PM QoS 50us · Asymmetric A73/A53 · MangoHud DP-1"]
```

---

## 3. Tier 1 — Native ARM64 Engine Runtimes (`0%` x86 Translation)

A massive fraction of beloved indie and handheld-friendly Steam games are **not** architecture-locked x86 C++ monoliths. They ship portable bytecode, scripts, `.pck` archives, HTML5/JS bundles, or `.NET` CIL assemblies wrapped inside a thin Windows `.exe` launcher.

Instead of translating a Windows JVM, a Windows Chromium engine, or a Windows Godot executable through FEX and Wine on a 4-core Cortex-A73, **DuoSteam detects the underlying engine by fast, deterministic file signatures** and launches the untouched Windows game files directly on a native `aarch64` Linux runtime.

### Initial 6 Shipped Tier 1 Runtimes (Now Expanded to `16` Engine Families via `build-tier1-runtimes.sh`)

| Runtime (`--runtime`) | Auto-Detection Signature (Zero Hardcoded Titles) | Native ARM64 Engine & Offline Steamworks Stub | Steam Cloud (`ufs`) Compatibility | Measured SM6125 Performance |
|---|---|---|---|---|
| **`native-arm64-jvm`** (`--runtime native-jvm`) | Packr `config.json` (`mainClass` + `classPath`), direct `.jar` with `com/badlogic/gdx/` or `org/lwjgl/`, or bundled `jre/bin/java.exe` + `desktop-*.jar` | **OpenJDK 21** (Generational ZGC) + `-O3` ARM64 `liblwjgl64.so` / `libgdx64.so` / OpenAL Soft + offline **`libsteamworks4j.so`** JNI stub | `effectiveOs = Linux` · `gameinstall` + Root 0 | **Slay the Spire (`646570`):** **`59.70 FPS`** locked on **Balanced (`1536/820`)** (`P50 = 16.63 ms`, `10.16%` combined GPU @ `600 MHz`, `55.4°C` GPU), **`251.98 FPS`** uncapped headroom |
| **`native-arm64-godot3`** (`--runtime native-godot3`) | Sibling `<stem>.pck` (or single `*.pck`) with `GDPC` magic, `format_version <= 1`, **`ver_major == 3`** (`ver_minor <= 7`) | Custom ARM64 **Godot `3.7.dev`** (`GLES2`, `mesa_glthread=true`, `vblank_mode=0`) + built-in offline **`GodotSteam`** C++ singleton | `effectiveOs = Linux` · `LinuxXdgDataHome` + Root 0 | **Brotato (`1942280`):** **`60 FPS`** locked on **Balanced (`1536/820`)** at **literal `0 RPM` silent fan** (`57.7°C` CPU / `55.8°C` GPU, `6.65%` combined GPU), **`59.89 FPS`** (`1.21 ms` SD) Max, **`220.77 FPS`** uncapped |
| **`native-arm64-godot4`** (`--runtime native-godot4`) | Sibling `<stem>.pck`, single `*.pck`, OR embedded PE footer `GDPC` with **`ver_major == 4`** (`format_version` 1–3) | Official upstream **`Godot_v4.4.1-stable_linux.arm64`** (zero missing `ldd` deps on Debian Trixie). Default: **`--rendering-driver opengl3 --display-driver x11`** (`mesa_glthread=false`). Opt-in 3D: `DUOSTEAM_GODOT4_DRIVER=vulkan` → **`--rendering-method mobile`** + Turnip `TU_DEBUG=noconform` *(never `forward_plus` on A610!)* | `effectiveOs = Linux` · `LinuxXdgDataHome` + Root 0 | **Godot 4 ARM64 (`10.55.0.1`, Balanced):** **Vulkan Mobile:** **`59.75 FPS`** (`1% low = 55.38 FPS`, **`0.20 ms` jitter SD**, `3.72 s` boot); **OpenGL3 Compat:** **`57.43 FPS`** (`122.0 MiB` PSS, `2.68 s` boot) |
| **`native-arm64-nwjs`** (`--runtime native-nwjs`) | `package.json` with `.html`/`.htm` `"main"` + NW.js marker (`nw.dll`, `nw_elf.dll`, `icudtl.dat`, `assets/node-webkit.html`, or `www/index.html`) | Official **NW.js `v0.121.0`** (`linux-arm64`, Chromium 158) via **`--ozone-platform=wayland`** (`DUOSTEAM_NWJS_OZONE=x11` fallback) + `MALLOC_ARENA_MAX=2` + ANGLE Freedreno GLES 3.2 + read-only shadow overlay (`duosteam-nwjs-stage.py`) + offline **`greenworks`** JS stub | `effectiveOs = Linux` · Automatic `--user-data-dir` redirect to `~/.local/share/duosteam/nwjs-data/<gameKey>/Default` | **CrossCode (`368340`, live night-lit `hideout.entrance`):** **`59.42–59.71 FPS`** Max / **`59.21–59.40 FPS`** Balanced (**`P50/P95/P99 = 16.7 / 16.8 / 16.8 ms`** on Wayland Ozone, **`1.58 ms`** gameplay SD, **`190.0 MiB`** PSS, upright full-bleed `DSI-1`, zero `DP-1` spill!) |
| **`native-arm64-love2d`** (`--runtime native-love2d`) | Sibling `love.dll` (or PE import `love.dll`), OR fused Windows `.exe` ZIP archive containing root `main.lua` (or sibling `*.love`) | Debian Trixie **`love 11.5`** + **LuaJIT `2.1.0`** (`6.4 MB` disk) + compiled native ARM64 offline **`luasteam.so`** C module (`init`, `user`, `userStats` with local persistence, `friends`, `utils`, `extra.parseUint64`) + Wayland `SDL_VIDEODRIVER=wayland` (`-31.5%` GPU via `wp_viewporter`) | `effectiveOs = Linux` · `LinuxXdgDataHome/love/` + Root 0 | **LÖVE 2D Fused Windows PE (`10.55.0.1`, Balanced):** **`60 Hz` locked** (`P50 = 16.73 ms`, **`41.7 MiB` PSS**, **`2.07 s` boot**, `33.89%` Game GPU on Wayland vs `49.49%` X11) |
| **`native-arm64-fna-mono`** (`--runtime native-fna-mono`) | PE32/PE32+ with non-zero **CLR Runtime Header (Data Dir #14)** or `mscoree.dll` import **AND** sibling `FNA.dll` or `MonoGame.Framework.dll` *(explicitly excluding Unity `UnityPlayer.dll`)* | Debian Trixie **`mono-runtime 6.12`** + **`libfaudio0 25.05`** + **`libsdl2 2.32.4`** + natively compiled **`libFNA3D.so.0.25.01`** (pinned tag `25.01` for SDL2 + MojoShader) + **`libsteam_api_stub.so`** + `FNA.dll.config` `dllmap` | `effectiveOs = Linux` · `LinuxXdgDataHome` + Root 0 | **FNA/Mono Windows CIL PE (`10.55.0.1`, Balanced):** **`59.85 FPS`** locked (`1% low = 57.00 FPS`, **`0.36 ms` jitter SD**, `P50/P95/P99 = 16.71 / 17.34 / 17.41 ms`, **`28.2 MiB` PSS**, **`1.11 s` boot**, `6.72%` Game GPU) |

### Key Design Rules for Every Tier 1 Runtime

- **Original Steam Game Directories Stay 100% Untouched:** Never overwrite game binaries or assets. Use shadow symlink overlays (NW.js), `--main-pack` arguments (Godot 3/4), `LUA_CPATH` (LÖVE 2D), `MONO_CONFIG` + `LD_LIBRARY_PATH` (FNA/Mono), or `-cp` bootstrap jars (JVM).
- **Offline Steamworks Parity Without Calling Home:** Every Tier 1 runtime includes a lightweight native ARM64 Steamworks stub (`libsteamworks4j.so`, built-in `GodotSteam`, `greenworks/index.js`, `luasteam.so`, `libsteam_api_stub.so`) consuming `DUOSTEAM_APPID`, `DUOSTEAM_STEAMID64`, and `DUOSTEAM_ACCOUNT_NAME`, so games expecting Steamworks never crash or hang on startup.
- **1:1 Steam Cloud `ufs` Compatibility:** `SteamCloudPaths` detects all 6 Tier 1 runtimes and resolves `effectiveOs = "Linux"`, evaluating Valve's official PICS `ufs` `savefiles`, `rootoverrides`, and `pathtransforms` (including NW.js `--user-data-dir` redirection) so saves flow seamlessly between a Windows/Steam Deck PC and DuoLinux's native ARM64 runtimes.
- **Reproducible One-Command Installers:** Every runtime is built and verified via standalone scripts in [`toolkit/gaming/`](../toolkit/gaming/):
  - [`setup-arm64-jvm-runtime.sh`](../toolkit/gaming/setup-arm64-jvm-runtime.sh)
  - [`setup-arm64-godot3-runtime.sh`](../toolkit/gaming/setup-arm64-godot3-runtime.sh)
  - [`setup-arm64-godot4-runtime.sh`](../toolkit/gaming/setup-arm64-godot4-runtime.sh)
  - [`setup-arm64-nwjs-runtime.sh`](../toolkit/gaming/setup-arm64-nwjs-runtime.sh)
  - [`setup-arm64-love2d-runtime.sh`](../toolkit/gaming/setup-arm64-love2d-runtime.sh)
  - [`setup-arm64-fna-mono-runtime.sh`](../toolkit/gaming/setup-arm64-fna-mono-runtime.sh)

### Tier 1 Expansion (Shipped Post-Launch: `6 → 16` Engine Families!)

All three original roadmap items plus 7 additional native ARM64 engine families are now **shipped & verified** via [`toolkit/cross/build-tier1-runtimes.sh`](../toolkit/cross/build-tier1-runtimes.sh) (see [`duostack/apps/duosteam/README.md`](../duostack/apps/duosteam/README.md)):
- **Shipped:** `Ren'Py 8.6.2`, `Electron 35.7.5`, `HashLink 2.0.0` (AArch64 IR-JIT), `EasyRPG 0.8.1.1`, `ScummVM 2.9.0`, `AGS v3.6.3.17`, `OpenMW 0.49.0`, `DevilutionX 1.5.5`, and `GZDoom g4.14.2` (`gles2` `263.6 FPS`).
- **Remaining Future Opportunity:** `mkxp-z` (Ruby RGSS for RPG Maker XP/VX/VXAce) & `Solar2D`.

---

## 4. Tier 2 — Hardened Global Windows Translation Stack

When a Steam game is a compiled native x86/x86-64 C++ or Unity/Unreal title (like *FINAL FANTASY VI Pixel Remaster* or *3DMark*), Tier 1 does not apply — so `duosteam-run` routes it into DuoLinux's **hardened global ARM64 Windows translation stack**.

Rather than stacking random internet environment variables, every single layer below was isolated, profiled with `perf` / `/proc` / `kgsl` / MangoHud CSVs, and A/B-proven on the Retroid Pocket Duo Lite (`SM6125`):

### Every Layer Dissected & Optimized

| Layer | Shipped Architecture | Measured SM6125 Impact |
|---|---|---|
| **Display Compositor (KWin Wayland)** | **Persistent RAII KWin NightLight Inhibit** ([`duo-nightlight-inhibit.c`](../toolkit/gaming/duo-nightlight-inhibit.c), `67 KB` stripped C11, `dlopen("libdbus-1.so.3")`, `PR_SET_PDEATHSIG` + kernel socket auto-cleanup) disables KWin's full-screen 4500K GLES2 color-matrix shader during active gameplay — applies to **both Tier 1 and Tier 2**! | Collapses `kwin_wayland` Adreno 610 GPU usage by **`-78%` to `-89.7%`** (`59–68% → 7–9%` in CrossCode, `18.2% → 2.7%` in Brotato, `21.8% → 2.5%` in Slay the Spire); unlocks CrossCode `46.2 → 59.7 FPS` (`+29.2%`)! |
| **Kernel Idle & Scheduling** | **PM QoS `50 µs` Deep-Idle Lockout** ([`duo-gamemode-ctl`](../toolkit/gaming/duo-gamemode-ctl)) holds `/dev/cpu_dma_latency = 50` while `refcount > 0`, locking out SM6125's `621 µs` `cpu-sleep-1-0` C-state; cleanly released on exit (`2000000000`). Paired with **Profile-Aware Power Equilibrium** (`Quiet 1401/600`, `Balanced 1536/820` `0 mA` battery drain on USB-C, `Max Override 2016/950`) + `uclamp_min=640`. | Eliminates micro-wake latency spikes on Cortex-A73 during frame submission and audio callbacks without burning idle battery. |
| **Asymmetric BIG.little Threading** | Game, FEX JIT, and DXVK threads run on BIG **Cortex-A73 `4–7`** (`taskset -c 4-7`); a lightweight self-terminating pinner offloads `wineserver -p 60`, `Sead*` audio, `HIDInput`, `wine_xinput*`, and `wine_mmdevapi*` to LITTLE **Cortex-A53 `0–3`**. | Protects BIG Cortex-A73 L2 cache from audio/IPC thrashing while preserving multi-core bursts. |
| **Wine 11.16 Hangover (Kernel Sync + VA + Wayland)** | Custom Unix-only cross-build ([`build-hangover-ntsync.sh`](../toolkit/gaming/build-hangover-ntsync.sh)) with: (1) complete Linux 6.14+/7.2 **`/dev/ntsync`** ioctls, (2) zero-alloc `/proc/self/maps` **39-bit ARM64 VA VMA-skip** in `try_map_free_area()`, and (3) **`winewayland.drv`** `wl_output.transform` Rotation 2 fix + opt-in `WINE_WAYLAND_RENDER_SCALE` `wp_viewporter` hardware scaling (`0.5×` = `960×540 → 1920×1080`). | `wineserver` CPU collapses **`75.5% → 3.9–6.2%`**; boot/load time drops **`-15%` to `-17%`**; `wp_viewporter` halves Adreno 610 fill-rate with crisp full-bleed `DSI-1` scaling and zero `DP-1` spillover. |
| **CPU Translation (`FEX ARM64EC` + `Box64`)** | **Hangover `11.16`** (`HODLL64=libarm64ecfex.dll`, `HODLL=wowbox64.dll` / `libwow64fex.dll`, **FEX `2608`**) + global **`MALLOC_ARENA_MAX=2`** (`-20 MiB` RSS, `-59%` page faults) + safe non-JVM **`FEX_TSOENABLED=0; FEX_VECTORTSOENABLED=0; FEX_MEMCPYSETTSOENABLED=0; FEX_MULTIBLOCK=1`** scoped strictly to Unity IL2CPP & 3DMark workloads (paired with `-force-gfx-direct` to eliminate lock-free ring wedges). | **`3DMark Ice Storm` Overall `10,098`** (`+15.3%` over `8,755`; Physics **`8,657`**, `+27.6%`); **`FF6`** Title **`6.5 → 52.90 FPS` avg / `59.39 FPS` median** & Narshe Town **`1.9 → 29.01 FPS` avg / `40.78 FPS` median** (`15×–21×` faster!). |
| **Graphics Translation (`DXVK 2.7.1` + `Mesa Turnip`)** | Native ARM64EC **DXVK `2.7.1`** (`d3d10core`/`d3d11`/`dxgi` native ARM64EC DLLs = zero x86 translation in D3D11!), **`MESA_VK_ENABLE_SUBMIT_THREAD=false`** (eliminating the redundant Turnip double submit-queue hop), default 3-frame DXVK pipeline (omitting lockstep `dxgi.maxFrameLatency = 1`), `dxvk.enableGraphicsPipelineLibrary = False` (fixes Unity D3D11 black swapchains on A610), `TU_DEBUG=noconform` (upgrades A610 Vulkan 1.0 → 1.3). | `+59.8%` 1% low from removing double submit thread; `+13.3%` to `+16.4%` throughput from restoring DXVK's 3-frame pipeline; `3DMark Graphics 10,603`. |
| **Unity Engine Umbrella Rules** | Automatic `-job-worker-count 3` under `/dev/ntsync` (`1` fallback without), `-force-gfx-direct` when `FEX_TSOENABLED=0`, `-nolog -no-stereo-rendering`, automatic `user.reg` `Screenmanager` sync + clean Wayland `wineserver` restart. | Eliminates 7-worker wineserver IPC collapse, log I/O overhead, stereo shader permutations, and stale X11 `2×` `wp_viewporter` overflow across all Unity games. |

### Scientific Rigor: What We A/B-Tested and Rejected

Equally important to what shipped is **what we measured on SM6125 silicon and explicitly rejected** so future contributors don't re-introduce regressions:

| Rejected Optimization | Hypothesis | Actual Measured SM6125 Result (Why Rejected) |
|---|---|---|
| **Kernel `mTHP` (`always`/`madvise` large folios)** | Reduce TLB misses inside FEX JIT / Wine heap | Inflated RSS and caused memory-compaction frame spikes on `5.3 GiB` RAM with zero throughput gain. |
| **FEX Disk CodeCache (`FEX_CodeCache`)** | Speed up repeat launches via cached JIT blocks | Unstable / zero measurable steady-state FPS gain under Hangover ARM64EC; stripped phantom `FEX_DISKCACHE` env var. |
| **`FEX-2611.1` Drop-In Upgrade** | Newer FEX release over pinned `FEX-2608` | Regressed stability/ABI compatibility under Hangover `11.16` ARM64EC; pinned `FEX-2608` remains the verified baseline. |
| **Static 1-Core Pinning (`taskset -c 4` / single-core locks)** | Eliminate cross-core migration overhead | Starved multi-threaded DXVK shader compilation, Unity job workers, and 3DMark physics; 4-core A73 cluster (`4–7`) + A53 (`0–3`) background offload beat it decisively. |
| **`jemalloc` `LD_PRELOAD` Replacement** | Faster allocator than glibc `ptmalloc2` | Added memory fragmentation / Chromium & Wine compatibility risk; plain `MALLOC_ARENA_MAX=2` delivered `-20 MiB` RSS and `-59%` page faults cleanly for Wine & NW.js (while A/B proved `MALLOC_ARENA_MAX=2` **regresses** Godot 3 `1% low` and OpenJDK 21 ZGC `P99`, so it is strictly excluded from Godot 3 and JVM!). |
| **Godot 4 `forward_plus` on Adreno 610** | Use Godot 4's default desktop Vulkan renderer | Fails compute shader pipeline creation (`compute_pipeline_create` null shader errors) on Adreno 610; `native-arm64-godot4` therefore defaults to `opengl3` (X11, `mesa_glthread=false`) and maps `DUOSTEAM_GODOT4_DRIVER=vulkan` strictly to `--rendering-method mobile` (`59.75 FPS`, `0.20 ms` SD). |
| **CrossCode `--force-device-scale-factor=1` / `--disable-gpu-vsync` / `mesa_glthread=true` / V8 `512M` cap** | Reduce Chromium fill-rate or GC overhead | Every one of these regressed `1% low` (`-20%` to `-35%`) or caused `100–116 ms` GC/jitter spikes in live A/B testing; rejected in favor of pure Wayland Ozone + `MALLOC_ARENA_MAX=2`. |

---

## 5. Tier 3 — Lightweight Data-Driven Hints, Honest Screening & Cloud Sync

Tier 3 ensures the remaining long-tail edge cases stay **clean, transparent, and user-controlled** without polluting `duosteam-run` with game-name `if/else` spaghetti:

1. **Declarative Hardware Compatibility Ledger ([`hardware_compat_ledger.json`](../overlay/usr/share/duosteam/hardware_compat_ledger.json)):**
   - Contains **only** real hardware-tested metrics (`avgFps`, `avgFrameMs`, `p99FrameMs`, `testedProfile`) and optional declarative launch hints (`wayland`, `renderScale`, `tuDebug`, `extraArgs`).
   - Explicit user CLI flags, `--env`, or `DUOSTEAM_CUSTOM_ENV` overrides **always win** over ledger defaults.
   - `duosteam-run` has **zero hardcoded game titles** — if a new Unity title benefits from `wayland: true, renderScale: 0.5, tuDebug: "noconform,nolrz"`, adding one JSON entry activates it immediately without touching a line of code.
2. **Asymmetric Fuzzy-Logic PC Spec Screening (`Unlikely Playable`):**
   - DuoSteam never fabricates `Verified` or `Playable` badges for untested games.
   - Instead, a deterministic scorer (`steam_feasibility.cpp`) politely caches Steam Store minimum PC requirements in SQLite WAL and flags titles whose published floor clearly overwhelms SM6125 (`5.3 GiB` RAM / Adreno 610 / ARM64 Wine+FEX) — such as `≥16 GB` RAM, `RTX`/`GTX 1060+`/`≥4 GB` VRAM, mandatory DX12/Ray Tracing/AVX2, `VR Only`, or kernel anti-cheat — as **`Unlikely Playable`** with a transparent reason breakdown.
   - Everything else stays strictly **`Untested`** until actually measured on hardware, and `Unlikely Playable` never blocks `Install` or `Config`.
3. **Native Automatic Bidirectional Steam Cloud Sync (`SteamCmSocket` + `SteamCloudPaths` + `SteamCloudManager`):**
   - Zero-dependency RFC-6455 Binary WebSocket + Protobuf Steam CM client reusing DuoSteam's QR `session.vault` JWT (`EMsg 5514/751`, `8903/8904` PICS `ufs`, `151/147` `Cloud.*#1`).
   - Automatically pulls cloud saves before launch, uploads mutations/deletions atomically after exit, creates a mandatory **Zstd-1 `SaveSnapshotter`** `.tar.zst` safety backup before any download mutates disk, and offers a touch-friendly 3-way `CloudConflictDialog` if both sides diverge.
   - Works identically across **all 6 Tier 1 native ARM64 runtimes** (`effectiveOs = Linux`) and **Tier 2 Wine prefixes** (`effectiveOs = Windows`).

---

## 6. Upstream Alignment — Riding the ARM64 Linux Gaming Wave

DuoLinux is intentionally architected to **ride upstream ARM64 Linux gaming momentum**, never fight it with dead-end private forks:

- **Valve `Proton-ARM64` & Steamworks:** By targeting native ARM64 Wine/ARM64EC (`Hangover`), FEX, DXVK ARM64EC, and standard Steam Cloud PICS `ufs` + `ISteamRemoteStorage` semantics, DuoLinux aligns 1:1 with Valve's own ARM64 Steam/Proton trajectory — including Steam's official `IAuthenticationService` QR auth and CM WebSocket cloud protocols.
- **`FEX-Emu` & `Wine ARM64EC`:** Running `libarm64ecfex.dll` inside ARM64EC Wine means only actual x86-64 game code is JIT-translated; Wine's `ntdll`, `kernel32`, `win32u`, `winewayland`, and **DXVK 2.7.1** execute as native `aarch64` machine code. Every upstream FEX JIT optimization and Wine ARM64EC improvement drops straight in.
- **`Mesa Turnip` & `Freedreno` (`FD610`):** DuoLinux uses mainline **`Mesa 26.3.1`** (`/opt/mesa-a610`, Clang IR PGO + ThinLTO + patches `0001..0007`) Freedreno/Turnip with zero closed binary blobs. As upstream Turnip improves Adreno 6xx Vulkan conformance, shader compiler optimizations, and WSI presentation, both Tier 1 and Tier 2 benefit automatically.
- **Linux Kernel `/dev/ntsync` & `48-bit VA`:** DuoLinux ships Lean `K1` **48-bit VA** **`7.2.11-nf-va48-a73-p2`** (`CONFIG_ARM64_VA_BITS=48`) with mainline `/dev/ntsync` ioctls so Wine/FEX run natively without 39-bit VA address pressure.

---

## 7. Quick Reference: Where Everything Lives

- **Launcher & Runtime Orchestrator:** [`overlay/usr/local/bin/duosteam-run`](../overlay/usr/local/bin/duosteam-run) (`v2.0.0`)
- **Tier 1 Setup Scripts (`16` Engine Families):** [`toolkit/gaming/setup-arm64-{jvm,godot3,godot4,nwjs,love2d,fna-mono}-runtime.sh`](../toolkit/gaming/) + [`toolkit/cross/build-tier1-runtimes.sh`](../toolkit/cross/build-tier1-runtimes.sh)
- **Tier 2 Translation Stack Builders & Helpers:** [`toolkit/gaming/build-hangover-ntsync.sh`](../toolkit/gaming/build-hangover-ntsync.sh), [`toolkit/cross/build-fex-arm64ec.sh`](../toolkit/cross/build-fex-arm64ec.sh), [`toolkit/cross/build-dxvk-arm64ec.sh`](../toolkit/cross/build-dxvk-arm64ec.sh), [`toolkit/perf/duo_sched.c`](../toolkit/perf/duo_sched.c), [`toolkit/gaming/duo-gamemode-ctl`](../toolkit/gaming/duo-gamemode-ctl), [`toolkit/gaming/duosteam-3dmark-runner.py`](../toolkit/gaming/duosteam-3dmark-runner.py)
- **Tier 3 Ledger & DuoSteam C++ App:** [`overlay/usr/share/duosteam/hardware_compat_ledger.json`](../overlay/usr/share/duosteam/hardware_compat_ledger.json), [`duostack/apps/duosteam/`](../duostack/apps/duosteam/README.md)
- **Dual-Screen Retro Emulation (`19` Hardware-Tested Consoles + Recompiled Ports):** [`duostack/apps/duoretroid/README.md`](../duostack/apps/duoretroid/README.md)
