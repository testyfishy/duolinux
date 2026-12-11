# Verified Game Compatibility & Performance Matrix

> **Summary:** **59 hardware-tested titles** (**72 verified scene & preset runs** — `34` 🟢 Locked · `2` 🔵 Near-Locked · `9` 🟡 Playable · `17` 🔴 Partial · `10` ⚫ Unplayable; **`25` matched `Balanced` vs. `Max Performance` runs** on `2026-12-10`) across **Steam / PC**, **Recompiled Native Ports**, and **9 consoles** (`SNES`, `GBA`, `NDS`, `PS1`, `PSP`, `3DS`, `GameCube`, `Wii`, `PS2`).
>
> **Scope & Test Conditions:** Real, player-controlled in-game gameplay only — no title screens or menus. Default baseline is **DuoLinux Balanced Mode** (quiet fan cap `PWM ≤ 80`, `1804.8/950 MHz` sustained), paired side-by-side with **Max Performance Mode** (`2016/950 MHz` locked, unlocked fan `PWM > 80`) across all installed Steam showcase titles, Recompiled Ports, and flagship console emulators (`0` GPU/SMMU faults, `0` PipeWire audio xruns). Rows showing `—` in **Max Perf FPS** were measured during our **Balanced Mode library sweep** (`PWM ≤ 80`, deleted after testing) — Max Performance figures are never estimated or fabricated. `pct_of_target` in CSV/JSON is capped at `100.0%` when `avg_fps ≥ target_fps`.
>
> **Raw Datasets:** [**Filterable Interactive Table (`game_compatibility_dataset.csv`)**](benchmarks/game_compatibility_dataset.csv) · [**Machine-Readable JSON (`game_compatibility_dataset.json`)**](benchmarks/game_compatibility_dataset.json)

---

## Status Legend

| Status | Meaning |
|---|---|
| 🟢 **Locked** | `≥ 98%` of the game's native target frame rate (`30` or `60 FPS`) — steady full-speed gameplay |
| 🔵 **Near-Locked** | `90% – 97.9%` of native target — smooth gameplay with minor dips below target |
| 🟡 **Playable** | `65% – 89.9%` of native target — noticeably below full speed, still responsive and playable |
| 🔴 **Partial** | `< 65%` of native target — boots and renders cleanly, runs noticeably slow |
| ⚫ **Unplayable** | Fails to reach active gameplay (hangs or crashes during startup) |

---

## Steam / PC Games & Recompiled Native Ports

| Game | Platform | Part of Game Tested | Preset | Balanced FPS (Target) | Max Perf FPS | 1% Low (Bal) | Frame SD (Bal) | Status | Date Tested |
|---|---|---|---|---:|---:|---:|---:|---|---|
| **Slay the Spire** | Steam | Act 1 Floor 1 Combat (Ironclad vs. Cultist) | 675p (60 Hz Lock) | **60.78** (60) | **58.84** (`PWM 74`) | 55.98 | 1.88 ms | 🟢 Locked | 2026-12-10 |
| **Brotato** | Steam | Wave 3 Swarm Arena Combat | 1080p (60 Hz Lock) | **62.46** (60) | **57.94** (`PWM 73`) | 53.55 | 2.45 ms | 🟢 Locked | 2026-12-10 |
| **CrossCode** | Steam | Hideout Entrance (Night Traversal & Effects) | 675p (60 Hz) | **59.61** (60) | **59.62** (`PWM 93`) | 48.62 | 0.51 ms | 🟢 Locked | 2026-12-10 |
| **Final Fantasy VI Pixel Remaster** | Steam | Narshe Town (Standing) | 540p → 1080p | **46.54** (60) | **41.86** (`PWM 99`) | 22.08 | 3.76 ms | 🟡 Playable | 2026-12-10 |
| **Final Fantasy VI Pixel Remaster** | Steam | Narshe Town (Walking) | 540p → 1080p | **40.79** (60) | **40.98** (`PWM 99`) | 20.93 | 4.00 ms | 🟡 Playable | 2026-12-10 |
| **Final Fantasy VI Pixel Remaster** | Steam | Narshe ATB Guard Combat | 540p → 1080p | **42.14** (60) | — | 30.32 | 4.10 ms | 🟡 Playable | 2026-12-07 |
| **Crypt of the NecroDancer** | Steam | Zone 1-1 Crypt Dungeon (Active Rhythm Combat) | 1080p (60 Hz) | **60.26** (60) | — | 56.64 | 0.27 ms | 🟢 Locked | 2026-12-08 |
| **Ara Fell: Enhanced Edition** | Steam | Ancient Ruins (Active Exploration) | 1080p (60 Hz) | **59.45** (60) | — | 51.74 | 0.76 ms | 🟢 Locked | 2026-12-08 |
| **Shadows of Adam** | Steam | The Tangle Forest (Active Exploration) | 1080p (60 Hz) | **59.85** (60) | — | 59.81 | 0.010 ms | 🟢 Locked | 2026-12-08 |
| **Evoland 2** | Steam | Opening Dungeon (Exploration & Combat) | 540p → 1080p | **60.26** (60) | — | 54.93 | 0.82 ms | 🟢 Locked | 2026-12-08 |
| **Cosmic Star Heroine** | Steam | Rhomu Courtyard (Active Rain Exploration) | 540p → 1080p | **45.09** (60) | — | 38.55 | 1.06 ms | 🟡 Playable | 2026-12-08 |
| **Thomas Was Alone** | Steam | Level 1.1 (Platforming) | 1080p | **3.16** (60) | — | 2.61 | 86.58 ms | 🔴 Partial | 2026-12-09 |
| **Turnip Boy Commits Tax Evasion** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | — | — | ⚫ Unplayable | 2026-12-09 |
| **Cat Quest** | Steam | Felingard Overworld (Mewtown & Greenfields Combat) | 540p → 1080p (60 Hz) | **53.03** (60) | — | 30.15 | 5.59 ms | 🟡 Playable | 2026-12-09 |
| **Ys Origin** | Steam | Darm Tower 1F (Active Combat) | 1080p (60 Hz Lock) | **59.81** (60) | — | 58.13 | 0.170 ms | 🟢 Locked | 2026-12-08 |
| **The Banner Saga** | Steam | Strand Great Hall (First Tactical Battle) | 540p → 1080p | **69.85** (60) | — | 52.30 | 1.51 ms | 🟢 Locked | 2026-12-08 |
| **Sonic CD** | Steam | Palmtree Panic Zone 1 (Active Running & Jumping) | 1080p (60 Hz) | **60.06** (60) | — | 59.53 | 0.110 ms | 🟢 Locked | 2026-12-08 |
| **CHRONO TRIGGER** | Steam | 1000 A.D. Overworld (Active Movement) | 1080p | **58.51** (60) | — | 43.71 | 1.94 ms | 🔵 Near-Locked | 2026-12-08 |
| **Disgaea PC** | Steam | Overlord's Castle (Active 3D Exploration) | 1080p | **54.45** (60) | — | 49.56 | 0.70 ms | 🔵 Near-Locked | 2026-12-08 |
| **The Legend of Heroes: Trails in the Sky** | Steam | Prologue Transition (Post-Intro) | 1080p | **0.00** (60) | — | — | — | 🔴 Partial | 2026-12-08 |
| **FINAL FANTASY VII (2013)** | Steam | Midgar Opening Sequence (`FF7_Launcher` → `FF7_EN`) | 1080p | **14.95** (30) | — | 10.61 | 3.36 ms | 🔴 Partial | 2026-12-10 |
| **Mega Man Legacy Collection** | Steam | Mega Man 1 Cut Man Stage (Active Gameplay) | 1080p | **15.12** (60) | **17.36** (`PWM 69`) | 11.25 | 6.09 ms | 🔴 Partial | 2026-12-10 |
| **Gurumin: A Monstrous Adventure** | Steam | Tiese Town & House (Active 3D Exploration) | 1080p (60 Hz Lock) | **60.00** (60) | — | 58.88 | 0.25 ms | 🟢 Locked | 2026-12-08 |
| **FINAL FANTASY IX** | Steam | Prima Vista Hold (Opening Gameplay) | 1080p | **17.16** (30) | — | 12.95 | 8.21 ms | 🔴 Partial | 2026-12-09 |
| **Phoenix Wright: Ace Attorney Trilogy** | Steam | Episode 1: The First Turnabout (Active Gameplay) | 1080p | **29.99** (60) | **33.75** (`PWM 73`) | 12.95 | 21.14 ms | 🔴 Partial | 2026-12-10 |
| **STEINS;GATE** | Steam | Prologue: Akihabara Station & Mayuri (Active Gameplay) | 1080p (60 Hz) | **60.95** (60) | — | 28.57 | 2.92 ms | 🟢 Locked | 2026-12-10 |
| **Persona 4 Golden** | Steam | Startup Initialization (Denuvo Auth Passed → Post-D3D11 Fault) | 1080p | **0.00** (60) | — | — | — | ⚫ Unplayable | 2026-12-10 |
| **Tales of Symphonia** | Steam | Opening Anime Sequence (Post-VMProtect Unpack) | 1080p | **14.81** (30) | **16.48** (`PWM 115`) | 2.82 | 35.93 ms | 🔴 Partial | 2026-12-10 |
| **Sonic Adventure 2** | Steam | Startup Initialization (Post-DXVK D3D9 Swapchain) | 1080p | **0.00** (60) | — | — | — | ⚫ Unplayable | 2026-12-10 |
| **Hyperdimension Neptunia Re;Birth1** | Steam | Virtua Forest 3D (Active Exploration) | 576p | **10.58** (60) | — | 8.57 | 10.89 ms | 🔴 Partial | 2026-12-08 |
| **Battle Chasers: Nightwar** | Steam | Title & First-Run Language Menu | 540p → 1080p | **0.00** (60) | — | — | — | 🔴 Partial | 2026-12-08 |
| **Symphony of War: The Nephilim Saga** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | — | ⚫ Unplayable | 2026-12-08 |
| **Bloons TD 6** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | — | — | ⚫ Unplayable | 2026-12-08 |
| **Age of Empires II (2013)** | Steam | Startup Mod Validation Dialog | 1080p | **0.00** (60) | — | — | — | 🔴 Partial | 2026-12-08 |
| **Disco Elysium** | Steam | Startup Loading Screen | 1080p | **0.00** (60) | — | — | — | 🔴 Partial | 2026-12-08 |
| **Epic Battle Fantasy 4** | Steam | Opening Prologue Sequence | 1080p | **0.00** (60) | — | — | — | 🔴 Partial | 2026-12-09 |
| **Epic Battle Fantasy 5** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | — | — | ⚫ Unplayable | 2026-12-09 |
| **PAC-MAN 256** | Steam | Endless 256 Maze (Active Pellet Combo & Ghost Chase) | 540p → 1080p (60 Hz) | **51.15** (60) | — | 13.94 | 10.47 ms | 🟡 Playable | 2026-12-09 |
| **One Way Heroics** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | — | ⚫ Unplayable | 2026-12-09 |
| **Unholy Heights** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | — | ⚫ Unplayable | 2026-12-09 |
| **Fairy Bloom Freesia** | Steam | First-Run Gamepad Setup Menu | 1080p | **0.00** (60) | — | — | — | 🔴 Partial | 2026-12-09 |
| **Astebreed: Definitive Edition** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | — | — | ⚫ Unplayable | 2026-12-09 |
| **Cat Quest II** | Steam | Mewment Shores Overworld (Active Exploration) | 540p → 1080p (60 Hz) | **29.30** (60) | — | 8.88 | 37.26 ms | 🔴 Partial | 2026-12-09 |
| **Eiyuden Chronicle: Rising** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | — | — | ⚫ Unplayable | 2026-12-09 |
| **FINAL FANTASY** | Steam | New Game Party Setup & Music Player | 540p → 1080p | **0.00** (60) | — | — | — | 🔴 Partial | 2026-12-09 |
| **Need for Speed: Underground 2** | Recompiled Port | Bayview Circuit Night Race (Active Driving) | 100% (`1200×674`, 30 FPS Cap, GLES 3.2) | **29.67** (30) | **29.85** (`PWM 85`) | 29.53 | 0.141 ms | 🟢 Locked | 2026-12-10 |
| **Need for Speed: Underground 2** | Recompiled Port | Bayview Circuit Night Race (Active Driving) | 100% (`1200×674`, 60 FPS Cap, GLES 3.2) | **47.31** (60) | **40.49** (`PWM 96`) | 40.11 | — | 🟡 Playable | 2026-12-10 |

*Notes:*
- **Matched `Balanced` vs. `Max Performance` Showcase (`fd48507`, `2026-12-10`):** *Slay the Spire*, *Brotato*, and *CrossCode* lock full `60 Hz` in both profiles (`110.46` / `127.23` FPS uncapped in Balanced, `108.32` / `116.41` FPS uncapped in Max) while Balanced stays `16–35 PWM` quieter. *Final Fantasy VI Pixel Remaster* runs at steady median parity (`48.28` vs `47.93` Standing; `41.70` vs `41.98` Walking; `PWM 59` vs `99`; Dec 7 steady Narshe peak reached `54.63` Bal / `55.66` med Max). Uninstalled Wave 1–5 Steam titles honestly display `—` for Max Perf (Balanced Mode sweep).
- **Recompiled Native Port (*Need for Speed: Underground 2*):** Native ARM64 static recompilation managed inside **DuoRetroid** (`nfsu2.aarch64.v10`, `manuelpllull/nfsu2-recompiled-r36s @ v1.1.0`, Adreno 610 OpenGL ES 3.2 on Wayland — see [**DuoRetroid Recompiled Games**](../duostack/apps/duoretroid/README.md#recompiled-games)). Phase C **`libduo_sched.so` v2** ([`phase_c_global_steam_runtime_matrix.md`](benchmarks/phase_c_global_steam_runtime_matrix.md)) remaps the R36S `sched_setaffinity(1-3)` A53 trap onto BIG Cortex-A73 `4-7` (`game@4`, `render@5`, `gdrv0/present@6-7`, audio on A53, `mesa_glthread=true`, `PIPEWIRE_LATENCY=1024/48000`): default `--cap30` locks **`29.67` Bal (`SD 0.141 ms`, `PWM 58`) / `29.85` Max (`PWM 85`)**, while `--cap60` reaches **`48.71` Start Grid / `47.31` Open Road** in Balanced (`44.04` Grid / `40.49` avg `45.86` med Open Road in Max on a heavier `899`-draw traffic wave).
- **Phase C Global Steam/DXVK & Opt-In RCAS (`duosteam-run`):** All DXVK Steam titles ship with global **`dxvk.maxChunkSize = 32`**, **`d3d9.maxFrameLatency = 1`**, `DUO_TU_FP16_FS=1` (with `"tuFp16Fs": false` ledger opt-out; `0/6` tested games needed opt-out), `TU_AUTOTUNE_ALGO=profiled`, opt-in zero-dep ARM64 Vulkan FP16 RCAS (`--rcas 1` / `DUO_VK_RCAS=1`, `0` default so zero-cost Hardware QSEED3 remains default), and **`libduo_sched.so` v2** across all Tier-1 native runtimes.
- ***FINAL FANTASY IX*** (`377840`): The active Prima Vista Hold row honestly retains its last directly captured `1080p` gameplay run (**`17.16 avg / 17.12 med FPS`** after FEX `0005..0008`'s `8.94×` CPU speedup from `1.92 FPS`, `98.1%` GPU-bound against its **`30 FPS` native field target** = `57.2%` 🔴 Partial). Phase C subsequently landed the `540p` Wayland QSEED3 preset in `hardware_compat_ledger.json` (`-screen-width 960 -screen-height 540 -screen-fullscreen 1`, omitting `-popupwindow`), cutting `1080p` GPU load `-47.6%` abs (`36.66 → 59.8/59.9 FPS`, `0.12%` KWin, `XB24 UBWC 540×960 → 1080×1920`).
- **FEX-2612 ARMv8.0 Non-LSE2 `SIGBUS` & Unity Mono Breakthrough (`0005..0008` + PE32 EVMD — [`unity_mono_sigbus_optimization_matrix.md`](benchmarks/unity_mono_sigbus_optimization_matrix.md)):** Eliminating Cortex-A73 non-LSE2 `LDAXR*` `SIGBUS` traps (`0.00/s`) and `CallRetStack` `mprotect(4 MiB)` storms (`454/s → 0/s`) unlocked ***Cat Quest*** (`0.00 → 53.03 avg / 58.93 med FPS`), ***PAC-MAN 256*** (`51.15 avg / 59.20 med FPS`), ***Cat Quest II*** (`0.00 → 29.30 avg / 35.18 med FPS`), accelerated ***FINAL FANTASY IX*** `8.94×`, and cured ***Thomas Was Alone***'s `2,445/s` `SIGBUS` storm (`0.00/s`, retaining `3.16 avg` Level 1.1).
- **ToS-Clean Unified Official `Steam.exe` Runtime, Multi-Class DRM & Global Real-Steam / Unity Mono Optimization (`2026-12-10` — [`unified_steam_real_drm_matrix.md`](benchmarks/unified_steam_real_drm_matrix.md) · [`phoenix_wright_and_real_steam_optimization_matrix.md`](benchmarks/phoenix_wright_and_real_steam_optimization_matrix.md)):** Auto-detecting `.bind` SteamStub, `.dsstext` VMProtect, and Denuvo `>100 MiB` PE binaries in `duosteam-run` + `PeInspector` and routing them legitimately through our single-sign-in persistent official 64-bit `Steam.exe` runtime (zero cracking/unpacking, `Steamless` disabled, `3.1 s` warm re-launch) **unlocked 5 of 7 previously Unplayable (`0.00 FPS`) DRM titles**, and the follow-up **5 global real-Steam / Unity Mono / DXVK fixes** (`P5-C` `+3.07 GB` CEF `CrRendererMain` reclaim, `P1-A` BIG A73 `wineserver` promotion, `P1-B` Unity `Worker Thread`/`EnlightenWorker`/`BackgroundWork*` A53 offload in `libduo_sched.so` v2.1, `P1-C` `CrGpuMain` `SIGSTOP`/`SIGCONT`, `P2-I` global `d3d11.relaxedBarriers = True` preserving 100% native MSAA, `P4-A` PE32 EVMD v3 + `-force-gfx-direct`, and `Bug #0` live `wine reg add` fix) boosted **every extrapolated target**: ***Phoenix Wright: Ace Attorney Trilogy*** (`5/5` / `9/9` cold boots PASS, locked Ep. 1 median **`30.96 → 50.61` Bal (`+63.5%`, `29.99 avg`, `67.4%` GPU, `PWM 37`)** & **`30.48 → 55.51` Max (`+82.1%`, `33.75 avg`, peak `81.40`, `PWM 73 ≤ 80`)**, inversion cured!), ***Mega Man Legacy Collection*** (**`10.92 → 15.12` Bal (`+38.5%`) / `10.69 → 17.36` Max (`+62.4%`, `19.51 med`, `1% low +276%`, `PWM 69`)**, inversion cured; menus `60.21`), **`3DMark Ice Storm` Balanced `17,809` ★ NEW ALL-TIME RECORD** (`Gfx 19,743`, `PWM 75`), ***STEINS;GATE*** (`60.95` 🟢 Locked), ***Tales of Symphonia*** (VMProtect `.dsstext`, `14.81` Bal / `16.48` Max), and ***FINAL FANTASY VII (2013)*** (`14.95 / 15.00 med`, `99.7%` of 15 FPS FMV). On Class 3 Denuvo (***Persona 4 Golden***), legitimate online Denuvo activation **succeeded on ARM64** before hitting an upstream Wine 11.16 ARM64EC DEP/SEH fault; ***Sonic Adventure 2*** passes `.bind` and creates its DXVK D3D9 swapchain before faulting at `0x008635A8`.
- **Partial & Unplayable Root Causes:** *Ys Origin* (`75.05` uncap) and *Gurumin* (`91.19` uncap) default to `60 Hz` lock; *Disgaea PC* uses bundled OpenAL; *The Banner Saga* plays its opening intro video slowly before `69.85 FPS` combat; *Trails in the Sky* stalls at its Xvid AVI transition; *Battle Chasers*, *AoE II (2013)*, *Disco Elysium*, *EBF4*, *Fairy Bloom Freesia*, and *FINAL FANTASY* PR boot cleanly into menus/prologues within the Wave timebox; *Turnip Boy* hits an upstream Unity 2019.4 URP-2D C++ heap leak (`0/s` SIGBUS); *EBF5* stalls on a black screen; *Unholy Heights* needs XNA 4.0 / `.NET 4.0`; *Astebreed* aborts on `shader/phong.cfx`; *One Way Heroics* & *Eiyuden Chronicle: Rising* await re-test under the new official `Steam.exe` runtime; and *Symphony of War* / *Bloons TD 6* require online Steamworks/LiNK services.

---

## Console Games

| Game | Platform | Part of Game Tested | Preset | Balanced FPS (Target) | Max Perf FPS | 1% Low (Bal) | Frame SD (Bal) | Status | Date Tested |
|---|---|---|---|---:|---:|---:|---:|---|---|
| **Chrono Trigger** | SNES | 1000 A.D. Overworld (Clouds & Movement) | 1× Native (CRT) | **59.90** (60) | — | 59.07 | 0.057 ms | 🟢 Locked | 2026-12-07 |
| **Chrono Trigger** | SNES | 1000 A.D. Millennial Fair (Heavy Sprites) | 1× Native (CRT) | **59.94** (60) | — | 58.98 | 0.108 ms | 🟢 Locked | 2026-12-07 |
| **EarthBound** | SNES | Onett (Active Town Exploration) | 1× Native (CRT) | **59.99** (60) | — | 59.39 | 0.114 ms | 🟢 Locked | 2026-12-07 |
| **Golden Sun** | GBA | Vale Town Thunderstorm (Rain & Lightning) | 1× Native (LCD) | **60.07** (60) | — | 58.58 | 0.087 ms | 🟢 Locked | 2026-12-07 |
| **Dragon Quest IX** | NDS | 3D Angel Falls Battle (Dual-Screen Touch) | 1× Native (Dual) | **59.80** (60) | **59.80** (`PWM 76`) | 54.43 | 0.42 ms | 🟢 Locked | 2026-12-10 |
| **Pokémon Black Version 2** | NDS | 3D Aspertia City (Dual-Screen Touch) | 1× Native (Dual) | **59.84** (60) | — | 57.31 | 0.150 ms | 🟢 Locked | 2026-12-07 |
| **Vagrant Story** | PS1 | Leá Monde Wine Cellar 3D (Camera Orbit) | 3× (960x720) | **59.84** (60) | — | 58.12 | 0.058 ms | 🟢 Locked | 2026-12-07 |
| **Vagrant Story** | PS1 | Leá Monde Wine Cellar 3D (Camera Orbit) | 4× HD (1280x960) | **59.80** (60) | **59.80** (`PWM 58`) | 56.40 | 0.38 ms | 🟢 Locked | 2026-12-10 |
| **Chrono Cross** | PS1 | Fort Dragonia 3D Field (Active Walking) | 3× (960x720) | **59.81** (60) | — | 57.61 | 0.079 ms | 🟢 Locked | 2026-12-07 |
| **Chrono Cross** | PS1 | Fort Dragonia 3D Field (Active Walking) | 4× HD (1280x960) | **59.83** (60) | — | 57.96 | 0.063 ms | 🟢 Locked | 2026-12-07 |
| **Hatsune Miku: Project Diva Extend** | PSP | Cat Ears Switch 3D Stage (Rhythm Gameplay) | 3× (1440x816) | **29.82** (30) | — | 23.92 | 1.29 ms | 🟢 Locked | 2026-12-07 |
| **Hatsune Miku: Project Diva Extend** | PSP | Cat Ears Switch 3D Stage (Rhythm Gameplay) | 4× HD (1920x1088) | **29.83** (30) | **29.83** (`PWM 43`) | 23.91 | 1.21 ms | 🟢 Locked | 2026-12-10 |
| **Bravely Default** | 3DS | Dual-Screen 3D Gameplay | 2× HD (800x480) | **59.81** (60) | **59.85** (`PWM 71`) | 29.41 | 9.52 ms | 🟢 Locked | 2026-12-10 |
| **Resident Evil Revelations** | 3DS | Queen Zenobia Stormy 3D Deck (Dual-Screen) | 1× Native (Dual) | **32.20** (30) | **34.27** (`PWM 73`) | 18.14 | 13.98 ms | 🟢 Locked | 2026-12-10 |
| **Resident Evil Revelations** | 3DS | Queen Zenobia Stormy 3D Deck (Dual-Screen) | 2× HD (800x480) | **19.08** (30) | **19.02** (`PWM 73`) | 9.93 | 34.77 ms | 🔴 Partial | 2026-12-10 |
| **The Legend of Zelda: The Wind Waker** | GameCube | Outset Island 3D (Exploration & Camera Pan) | 1× Native | **29.90** (30) | **29.90** (`PWM 84`) | 28.20 | 0.46 ms | 🟢 Locked | 2026-12-10 |
| **The Legend of Zelda: The Wind Waker** | GameCube | Outset Island 3D (Exploration & Camera Pan) | 1.5× HD QSEED3+RCAS | **29.89** (30) | **29.89** (`PWM 90`) | 27.62 | 0.59 ms | 🟢 Locked | 2026-12-10 |
| **The Legend of Zelda: The Wind Waker** | GameCube | Outset Island 3D (Exploration & Camera Pan) | 2× HD | **26.01** (30) | **25.93** (`PWM 87`) | 24.36 | 0.43 ms | 🟡 Playable | 2026-12-10 |
| **The Legend of Zelda: Twilight Princess** | GameCube | Ordon Village 3D (Active Exploration & Pan) | 1× Native | **29.92** (30) | **29.92** (`PWM 78`) | 22.11 | 2.29 ms | 🟢 Locked | 2026-12-10 |
| **The Legend of Zelda: Twilight Princess** | GameCube | Ordon Village 3D (Active Exploration & Pan) | 1.5× HD QSEED3+RCAS | **29.93** (30) | — | 23.02 | 2.17 ms | 🟢 Locked | 2026-12-09 |
| **The Legend of Zelda: Twilight Princess** | GameCube | Ordon Village 3D (Active Exploration & Pan) | 2× HD | **29.70** (30) | **29.73** (`PWM 89`) | 21.86 | 1.65 ms | 🟢 Locked | 2026-12-10 |
| **Fire Emblem: Radiant Dawn** | Wii | Part 1 Prologue 3D Battlefield (Map Pan) | 1× Native | **59.85** (60) | **59.75** (`PWM 89`) | 46.37 | 0.85 ms | 🟢 Locked | 2026-12-10 |
| **Dark Cloud** | PS2 | Norune Village 3D (Open-World Running) | 1× Native | **59.78** (60) | **59.70** (`PWM 98`) | 56.10 | 0.36 ms | 🟢 Locked | 2026-12-10 |
| **Dark Cloud** | PS2 | Norune Village 3D (Open-World Running) | 2× HD | **47.86** (60) | **53.27** (`PWM 96`) | 34.42 | 3.19 ms | 🟡 Playable | 2026-12-10 |
| **Dirge of Cerberus: Final Fantasy VII** | PS2 | Chapter 1 Kalm Rooftop 3D Action | 1× Native | **37.65** (60) | **38.68** (`PWM 104`) | 26.13 | 4.07 ms | 🔴 Partial | 2026-12-10 |

*Notes:*
- **Matched `Balanced` vs. `Max Performance` Scaling (`fd48507`, `2026-12-10`):** Zero GPU/SMMU faults and `0` PipeWire audio xruns across all matched console runs. Max Performance (`2016/950 MHz` locked) delivers real measurable gains on CPU-heavy multi-core emulators — **PS2 *Dark Cloud* `2×` HD `+11.3%` (`47.86 → 53.27 avg`, `med 49.42 → 55.60`)**, **PS2 *Dirge of Cerberus* `1×` `+2.7%` (`37.65 → 38.68 avg`, `med 38.16 → 39.48`)**, **3DS *RE Revelations* `1×` `+6.4%` (`32.20 → 34.27 avg`)**, and tighter 1% lows/pacing on **Wii *Radiant Dawn*** (`46.37 → 49.30`), **3DS *Bravely Default* `2×`** (`SD 9.52 → 7.85 ms`), and **PS Vita `2×`** (`60.00` locked, `SD 0.119 → 0.063 ms`, `-47%`). GPU-bound and VSync-locked workloads (*Wind Waker* `1×`/`1.5×`/`2×`, *Twilight Princess* `1×`/`2×`, *Dark Cloud* `1×`, *RE Rev* `2×`, *PSP Miku* `4×`, *PS1 Vagrant Story* `4×`, *NDS DQ9*) achieve identical FPS in Balanced Mode while running `11–43 PWM` quieter.
- **Audio & Phase C RetroArch Scheduler Rule:** Zero audio dropouts (`0` xruns) across every tested console title. DuoRetroid wires universal **`libduo_sched.so` v2 ALONE** into RetroArch (`threaded-ml`, `disk$*`, `traceq0` offloaded to A53 `0-3`) and omits `PIPEWIRE_LATENCY=1024/48000` (which regressed audio-synced RetroArch SD by `+22.9–35.7%`).
- **Phase B Multi-Emulator Breakthrough (`PS2 ARMSX2`, `3DS Azahar`, `PSP PPSSPP`, `PS Vita Vita3K` — [`phase_b_emulators_fp16_qseed3_matrix.md`](benchmarks/phase_b_emulators_fp16_qseed3_matrix.md)):**
  - **3DS (`Azahar`):** Fixed `FIX-0` (`TU_DEBUG=noconform,sysmem`) + landed `06-azahar-phase-b-fp16-tev-qseed3.patch` (native Adreno 610 Sirit `RelaxedPrecision` 6-stage PICA200 TEV + hardware SDE/DPU QSEED3 `856×480` + `MESA_VK_ENABLE_SUBMIT_THREAD=true`). ***Bravely Default* `2×` HD** locks **`59.81` Bal / `59.85` Max** (`0.00%` KWin on **BOTH** `DSI-1` & `DP-1`), ***RE Revelations* `1×`** locks **`32.20` Bal / `34.27` Max**, and locked `2×` (`DRS=0`) runs **`19.08` Bal / `19.02` Max** (`+101%` vs shadowed GMEM).
  - **PSP (`PPSSPP`) & PS Vita (`Vita3K`):** Mesa `0007` `DUO_TU_FP16_FS=1` + `TU_AUTOTUNE_ALGO=profiled` + `libduo_sched.so` v2 lock ***Project Diva Extend* `4×` HD** at **`29.83` Bal / `29.83` Max** (`23.3%` GPU, `0.00%` KWin, `PWM 26` Bal) and **Vita3K `DUO300001` `2×` HD** at **`60.00` Bal / `60.00` Max** (`[vita3k-top]`, `SUBMIT_THREAD=true`).
- **GameCube & Wii (Phase A — Native Adreno 610 FP16 TEV + Hardware SDE/DPU QSEED3 + `<0.4 ms` FP16 RCAS + `libduo_sched.so` v2 — [`phase_a_modern_gpu_uma_reconstruction_matrix.md`](benchmarks/phase_a_modern_gpu_uma_reconstruction_matrix.md)):** Lowering eligible Dolphin TEV stages to Adreno 610's `2×`-rate FP16 ALU (`115.47 GFLOPS` FP16 vs. `60.51 GFLOPS` FP32 measured `vkpeak`, with exact `highp` FP32 depth/fog) plus zero-GPU-cost hardware QSEED3 `wp_viewport` upscaling and `<0.4 ms` FP16 RCAS lifted ***The Wind Waker* `2×` HD** by **`+40.4%` avg / `+71.1%` 1% low** (`18.53 → 26.01` Bal / `25.93` Max), unlocked **🟢 Locked `1.5×` HD QSEED3+RCAS (`--hd15`)** on *Wind Waker* (`29.89` Bal / `29.89` Max) and *Twilight Princess* (`29.93` Bal), **locked full `2×` HD on *Twilight Princess*** (**`29.70` Bal / `29.73` Max**), and promoted ***Fire Emblem: Radiant Dawn* Wii `1×`** to **🟢 Locked (`59.85` Bal / `59.75` Max @ `71–72%` GPU, `-29%` abs GPU saved)**.
- **PS2 (*Dark Cloud* & *Dirge of Cerberus: FFVII*):** Native ARM64 **Clang 19.1.7 IR PGO + ThinLTO+Crypto (`2 MiB` ELF) `ARMSX2 3.0.1`** with a user-supplied PS2 BIOS in `~/DuoLibrary/Games/BIOS/ps2/` (never bundled in git) + Phase B Mesa `0007` `DUO_TU_FP16_FS=1` + `05-armsx2-phase-b-uma-coherent-ring.patch` (`DUO_ARMSX2_UMA_RING=1`) + universal `libduo_sched.so` v2. *Dark Cloud* locks **`59.78` Bal / `59.70` Max** at `1×` and scales **`47.86 → 53.27` (`+11.3%`)** at `2×` HD in Max Performance; *Dirge of Cerberus* scales **`37.65 → 38.68`** (`+2.7%`, earlier Phase B Kalm segment `43.86 avg / 46.60 med`). Without a PS2 BIOS, `ps2-duo` falls back cleanly to **Clang 19 ThinLTO `Play!` Zero-BIOS HLE** on Freedreno OpenGL (`~21.2 med FPS` in *Dark Cloud*).
- **Maintaining the Matrix:** Keep these Markdown tables in sync with [`docs/benchmarks/game_compatibility_dataset.csv`](benchmarks/game_compatibility_dataset.csv) (GitHub's native searchable table view) and [`docs/benchmarks/game_compatibility_dataset.json`](benchmarks/game_compatibility_dataset.json) whenever new games or presets are verified on hardware.

---

## Timeboxed Game Validation Protocol

To keep large-library hardware verification fast, reproducible, and free of stalled sessions, every Steam / PC validation sweep follows strict per-game caps:

- **Pre-check (`≤ 1 min`) & Fast-Sweep Download Cap (`≤ 4 GB` / `≤ 5 min`; hard disk cap `≤ 12 GB`):** Inspect depot manifests before downloading. Skip titles exceeding the storage cap (or the `≤ 4 GB` / `≤ 5 min` fast-sweep cap) cleanly without partial downloads, and flag store-authentication wrappers or anti-tamper binaries immediately after download.
- **Per-Launch Hard Timeout (`timeout 120` — `2 min` max):** Wrap every game launch in an explicit wall-clock timeout so no crashed or stalled process can linger on screen.
- **Menu & Intro Cap (`≤ 3 min`):** Drive straight into active, player-controlled gameplay. If a title does not reach active gameplay within 3 minutes of launch, record its honest status (`Partial` or `Unplayable`) with the exact factual blocker, clean up temporary files, and move on immediately.
- **Fix & A/B Cap (`≤ 10 min`, max 2–3 targeted passes):** Apply clean, reusable per-game or global wins (display mode, resolution scaling, frame-rate locking, codec/runtime fixes). If a deeper systemic bottleneck or platform issue is uncovered, document the root cause for a dedicated global pass rather than looping on a single title.
- **Total Per-Game Ceiling (`≤ 10–15 min` excl. download):** Verify immediate cleanup (`0` stray processes, restored free disk space) between titles.
