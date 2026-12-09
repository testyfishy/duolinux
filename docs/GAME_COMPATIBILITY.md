# Verified Game Compatibility & Performance Matrix

> **Summary:** **59 hardware-tested titles** (**72 verified scene & preset runs** — `33` 🟢 Locked · `3` 🔵 Near-Locked · `10` 🟡 Playable · `11` 🔴 Partial · `15` ⚫ Unplayable) across **Steam / PC**, **Recompiled Native Ports**, and **9 consoles** (`SNES`, `GBA`, `NDS`, `PS1`, `PSP`, `3DS`, `GameCube`, `Wii`, `PS2`).
>
> **Scope & Test Conditions:** Real, player-controlled in-game gameplay only — no title screens or menus. All runs were measured on the **Retroid Pocket Duo Lite** using **DuoLinux Balanced Mode** (quiet fan cap `PWM ≤ 80`) with exact UTC test dates (`YYYY-MM-DD`).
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

## Steam / PC Games

| Game | Platform | Part of Game Tested | Preset | Avg FPS (Target) | 1% Low | Frame SD | Status | Date Tested |
|---|---|---|---|---:|---:|---:|---|---|
| **Slay the Spire** | Steam | Act 1 Floor 1 Combat (Ironclad vs. Cultist) | 675p (60 Hz Lock) | **60.55** (60) | 52.88 | 1.92 ms | 🟢 Locked | 2026-12-06 |
| **Brotato** | Steam | Wave 3 Swarm Arena Combat | 1080p (60 Hz Lock) | **60.04** (60) | 49.95 | 1.27 ms | 🟢 Locked | 2026-12-06 |
| **CrossCode** | Steam | Hideout Entrance (Night Traversal & Effects) | 675p (60 Hz) | **59.64** (60) | 55.69 | 0.42 ms | 🟢 Locked | 2026-12-06 |
| **Final Fantasy VI Pixel Remaster** | Steam | Narshe Town (Standing) | 540p → 1080p | **54.63** (60) | 48.51 | 1.14 ms | 🔵 Near-Locked | 2026-12-07 |
| **Final Fantasy VI Pixel Remaster** | Steam | Narshe Town (Walking) | 540p → 1080p | **46.49** (60) | 41.08 | 1.28 ms | 🟡 Playable | 2026-12-07 |
| **Final Fantasy VI Pixel Remaster** | Steam | Narshe ATB Guard Combat | 540p → 1080p | **42.14** (60) | 30.32 | 4.10 ms | 🟡 Playable | 2026-12-07 |
| **Crypt of the NecroDancer** | Steam | Zone 1-1 Crypt Dungeon (Active Rhythm Combat) | 1080p (60 Hz) | **60.26** (60) | 56.64 | 0.27 ms | 🟢 Locked | 2026-12-08 |
| **Ara Fell: Enhanced Edition** | Steam | Ancient Ruins (Active Exploration) | 1080p (60 Hz) | **59.45** (60) | 51.74 | 0.76 ms | 🟢 Locked | 2026-12-08 |
| **Shadows of Adam** | Steam | The Tangle Forest (Active Exploration) | 1080p (60 Hz) | **59.85** (60) | 59.81 | 0.01 ms | 🟢 Locked | 2026-12-08 |
| **Evoland 2** | Steam | Opening Dungeon (Exploration & Combat) | 540p → 1080p | **60.26** (60) | 54.93 | 0.82 ms | 🟢 Locked | 2026-12-08 |
| **Cosmic Star Heroine** | Steam | Rhomu Courtyard (Active Rain Exploration) | 540p → 1080p | **45.09** (60) | 38.55 | 1.06 ms | 🟡 Playable | 2026-12-08 |
| **Thomas Was Alone** | Steam | Level 1.1 (Platforming) | 1080p | **3.16** (60) | 2.61 | 86.58 ms | 🔴 Partial | 2026-12-09 |
| **Turnip Boy Commits Tax Evasion** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-09 |
| **Cat Quest** | Steam | Felingard Overworld (Mewtown & Greenfields Combat) | 540p → 1080p (60 Hz) | **53.03** (60) | 30.15 | 5.59 ms | 🟡 Playable | 2026-12-09 |
| **Ys Origin** | Steam | Darm Tower 1F (Active Combat) | 1080p (60 Hz Lock) | **59.81** (60) | 58.13 | 0.17 ms | 🟢 Locked | 2026-12-08 |
| **The Banner Saga** | Steam | Strand Great Hall (First Tactical Battle) | 540p → 1080p | **69.85** (60) | 52.30 | 1.51 ms | 🟢 Locked | 2026-12-08 |
| **Sonic CD** | Steam | Palmtree Panic Zone 1 (Running & Jumping) | 1080p (60 Hz) | **60.06** (60) | 59.53 | 0.11 ms | 🟢 Locked | 2026-12-08 |
| **CHRONO TRIGGER** | Steam | 1000 A.D. Overworld (Active Movement) | 1080p | **58.51** (60) | 43.71 | 1.94 ms | 🔵 Near-Locked | 2026-12-08 |
| **Disgaea PC** | Steam | Overlord's Castle (Active 3D Exploration) | 1080p | **54.45** (60) | 49.56 | 0.70 ms | 🔵 Near-Locked | 2026-12-08 |
| **The Legend of Heroes: Trails in the Sky** | Steam | Prologue Transition (Post-Intro) | 1080p | **0.00** (60) | — | — | 🔴 Partial | 2026-12-08 |
| **FINAL FANTASY VII (2013)** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-08 |
| **Mega Man Legacy Collection** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-08 |
| **Gurumin: A Monstrous Adventure** | Steam | Tiese Town & House (Active 3D Exploration) | 1080p (60 Hz Lock) | **60.00** (60) | 58.88 | 0.25 ms | 🟢 Locked | 2026-12-08 |
| **FINAL FANTASY IX** | Steam | Prima Vista Hold (Opening Gameplay) | 1080p | **17.16** (60) | 12.95 | 8.21 ms | 🔴 Partial | 2026-12-09 |
| **Phoenix Wright: Ace Attorney Trilogy** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-08 |
| **STEINS;GATE** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-08 |
| **Persona 4 Golden** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-08 |
| **Tales of Symphonia** | Steam | Startup Initialization | 1080p | **0.00** (30) | — | — | ⚫ Unplayable | 2026-12-08 |
| **Sonic Adventure 2** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-08 |
| **Hyperdimension Neptunia Re;Birth1** | Steam | Virtua Forest 3D (Active Exploration) | 576p | **10.58** (60) | 8.57 | 10.89 ms | 🔴 Partial | 2026-12-08 |
| **Battle Chasers: Nightwar** | Steam | Title & First-Run Language Menu | 540p → 1080p | **0.00** (60) | — | — | 🔴 Partial | 2026-12-08 |
| **Symphony of War: The Nephilim Saga** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-08 |
| **Bloons TD 6** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-08 |
| **Age of Empires II (2013)** | Steam | Startup Mod Validation Dialog | 1080p | **0.00** (60) | — | — | 🔴 Partial | 2026-12-08 |
| **Disco Elysium** | Steam | Startup Loading Screen | 1080p | **0.00** (60) | — | — | 🔴 Partial | 2026-12-08 |
| **Epic Battle Fantasy 4** | Steam | Opening Prologue Sequence | 1080p | **0.00** (60) | — | — | 🔴 Partial | 2026-12-09 |
| **Epic Battle Fantasy 5** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-09 |
| **PAC-MAN 256** | Steam | Endless 256 Maze (Active Pellet Combo & Ghost Chase) | 540p → 1080p (60 Hz) | **51.15** (60) | 13.94 | 10.47 ms | 🟡 Playable | 2026-12-09 |
| **One Way Heroics** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-09 |
| **Unholy Heights** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-09 |
| **Fairy Bloom Freesia** | Steam | First-Run Gamepad Setup Menu | 1080p | **0.00** (60) | — | — | 🔴 Partial | 2026-12-09 |
| **Astebreed: Definitive Edition** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-09 |
| **Cat Quest II** | Steam | Mewment Shores Overworld (Active Exploration) | 540p → 1080p (60 Hz) | **29.30** (60) | 8.88 | 37.26 ms | 🔴 Partial | 2026-12-09 |
| **Eiyuden Chronicle: Rising** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | — | ⚫ Unplayable | 2026-12-09 |
| **FINAL FANTASY** | Steam | New Game Party Setup & Music Player | 540p → 1080p | **0.00** (60) | — | — | 🔴 Partial | 2026-12-09 |
| **Need for Speed: Underground 2** | Recompiled Port | Bayview Circuit Night Race (Active Driving) | 100% (`1200×674`, 30 FPS Cap, GLES 3.2) | **29.85** (30) | 29.82 | 0.02 ms | 🟢 Locked | 2026-12-09 |
| **Need for Speed: Underground 2** | Recompiled Port | Bayview Circuit Night Race (Active Driving) | 100% (`1200×674`, 60 FPS Cap, GLES 3.2) | **41.29** (60) | 35.50 | 2.33 ms | 🟡 Playable | 2026-12-09 |

*Notes:* *Need for Speed: Underground 2* runs as a **native ARM64 statically recompiled port** managed directly inside **DuoRetroid** (`nfsu2.aarch64.v10`, `manuelpllull/nfsu2-recompiled-r36s @ v1.1.0`, Adreno 610 OpenGL ES 3.2 on Wayland — see [**DuoRetroid Recompiled Games**](../duostack/apps/duoretroid/README.md#recompiled-games)). Default `100%` (`1200×674`) `--cap30` delivers glass-smooth **`29.85 avg / 29.82 1% low / 0.02 ms SD`** (`28.8%` GPU, `65.8 °C`, `PWM 27`, `0` xruns); `60 FPS` cap delivers `41.29` (`100%`), `38.20` (`75%` heavy `634` draws), or `45.05 FPS` (`50%`, `38.52` 1% low). **FEX-2612 ARMv8.0 Non-LSE2 `SIGBUS` & Unity Mono Breakthrough (`0005..0008` + PE32 EVMD — see [`unity_mono_sigbus_optimization_matrix.md`](benchmarks/unity_mono_sigbus_optimization_matrix.md)):** Eliminating Cortex-A73 non-LSE2 `LDAXR*` `SIGBUS` traps (`0.00/s`), `SMCChecks` config parsing, `MonoHacks` backpatching, and `CallRetStack` `mprotect(4 MiB)` storms (`454/s → 0/s`) unlocked ***Cat Quest*** from `0.00 FPS` (`5,690–6,650/s SIGBUS`) to **🟡 Playable `53.03 avg / 58.93 med FPS`** (`49.5%` GPU, `0.52%` KWin, `0` xruns) in active Felingard Overworld combat, unlocked ***PAC-MAN 256*** to **🟡 Playable `51.15 avg / 59.20 med FPS`** (`30.8%` GPU, `0.54%` KWin) in active Endless 256 Maze gameplay, unlocked ***Cat Quest II*** from `0.00 FPS` splash stall into active Mewment Shores Overworld gameplay (**`29.30 avg / 35.18 med FPS`**, `21.9%` GPU, `0.35%` KWin, `0.00/s SIGBUS`), accelerated ***FINAL FANTASY IX*** **`8.94×`** in Prima Vista Hold (**`1.92 → 17.16 avg / 17.12 med FPS`**, `12.95` 1% low, `0.00/s SIGBUS`, `11.4%` CPU, now `98.1%` GPU-bound at `1080p` D3D9 against its `30 FPS` native field target), and eliminated ***Thomas Was Alone***'s `2,445/s` `SIGBUS` traps (`0.00/s` on `libwow64fex`, retaining its verified `3.16 avg` Level 1.1 score). *Slay the Spire*, *Brotato*, *Ys Origin*, and *Gurumin: A Monstrous Adventure* reach `93.7`, `113.8`, `75.05`, and `91.19 FPS` uncapped; all four default to a `60 Hz` lock for cooler, quieter play. *Final Fantasy VI Pixel Remaster* was verified across standing, walking, and turn-based combat with `10/10` clean cold launches. All playable Steam entries run with zero audio dropouts under Balanced Mode. *The Banner Saga*'s brief opening intro video plays slowly before active tactical combat runs above `60 FPS`, and *Disgaea PC* requires installing its bundled OpenAL audio runtime. *Thomas Was Alone*, *FINAL FANTASY IX*, *Cat Quest II*, and *Hyperdimension Neptunia Re;Birth1* render cleanly into active gameplay with zero audio dropouts; *The Legend of Heroes: Trails in the Sky* renders 3D intro sequences cleanly at `60 FPS` before stalling during the opening video transition. *Battle Chasers: Nightwar* renders its 3D title scene smoothly at `540p → 1080p` (`29.0 FPS` vs. `16.0 FPS` at `1080p`), *Age of Empires II (2013)* opens cleanly into its offline mod validation dialog (requiring a pointer click to continue), *Disco Elysium* boots cleanly into its opening loading screen, *Epic Battle Fantasy 4* renders full-bleed `1080p` into its opening storybook prologue (`10.8 avg FPS`, CPU-bound Flash vector rendering), *Fairy Bloom Freesia* locks `60.0 FPS` (`0.24–0.49 ms` SD) on its first-run gamepad mapping screen, and *FINAL FANTASY* (Pixel Remaster) boots cleanly `3/3` cold launches via automatic Unity optimization and surgical EVMD discovery at locked `60.4 FPS` through character naming and the animated Music Player before concluding within the menu timebox. *Turnip Boy Commits Tax Evasion* has `0.00/s` `SIGBUS`/`SIGSEGV` and `0/s` `mprotect` after FEX `0005..0008` but remains unplayable due to a separate upstream Unity 2019.4 URP-2D / Wine-DXVK C++ `rw-p` heap leak (`+25–38 MB/s` post-Static Data Manager; `wined3d-gl` crashes at `0x5A0`). *Tales of Symphonia* and *Epic Battle Fantasy 5* stall on a black screen during startup initialization; *Unholy Heights* requires Microsoft XNA Framework `4.0` (`.NET 4.0`); *Astebreed: Definitive Edition* aborts during Direct3D 9 shader compilation (`shader/phong.cfx`); and *FINAL FANTASY VII (2013)*, *Mega Man Legacy Collection*, *Phoenix Wright: Ace Attorney Trilogy*, *STEINS;GATE*, *Persona 4 Golden*, *Sonic Adventure 2*, *Symphony of War: The Nephilim Saga*, *Bloons TD 6*, *One Way Heroics*, and *Eiyuden Chronicle: Rising* fail to launch or reach gameplay offline due to store authentication checks or online account service requirements.

---

## Console Games

| Game | Platform | Part of Game Tested | Preset | Avg FPS (Target) | 1% Low | Frame SD | Status | Date Tested |
|---|---|---|---|---:|---:|---:|---|---|
| **Chrono Trigger** | SNES | 1000 A.D. Overworld (Clouds & Movement) | 1× Native (CRT) | **59.90** (60) | 59.07 | 0.057 ms | 🟢 Locked | 2026-12-07 |
| **Chrono Trigger** | SNES | 1000 A.D. Millennial Fair (Heavy Sprites) | 1× Native (CRT) | **59.94** (60) | 58.98 | 0.108 ms | 🟢 Locked | 2026-12-07 |
| **EarthBound** | SNES | Onett (Active Town Exploration) | 1× Native (CRT) | **59.99** (60) | 59.39 | 0.114 ms | 🟢 Locked | 2026-12-07 |
| **Golden Sun** | GBA | Vale Town Thunderstorm (Rain & Lightning) | 1× Native (LCD) | **60.07** (60) | 58.58 | 0.087 ms | 🟢 Locked | 2026-12-07 |
| **Dragon Quest IX** | NDS | 3D Angel Falls Battle (Dual-Screen Touch) | 1× Native (Dual) | **59.99** (60) | 58.50 | 0.096 ms | 🟢 Locked | 2026-12-07 |
| **Pokémon Black Version 2** | NDS | 3D Aspertia City (Dual-Screen Touch) | 1× Native (Dual) | **59.84** (60) | 57.31 | 0.150 ms | 🟢 Locked | 2026-12-07 |
| **Vagrant Story** | PS1 | Leá Monde Wine Cellar 3D (Camera Orbit) | 3× (960×720) | **59.84** (60) | 58.12 | 0.058 ms | 🟢 Locked | 2026-12-07 |
| **Vagrant Story** | PS1 | Leá Monde Wine Cellar 3D (Camera Orbit) | 4× HD (1280×960) | **59.82** (60) | 58.07 | 0.063 ms | 🟢 Locked | 2026-12-07 |
| **Chrono Cross** | PS1 | Fort Dragonia 3D Field (Active Walking) | 3× (960×720) | **59.81** (60) | 57.61 | 0.079 ms | 🟢 Locked | 2026-12-07 |
| **Chrono Cross** | PS1 | Fort Dragonia 3D Field (Active Walking) | 4× HD (1280×960) | **59.83** (60) | 57.96 | 0.063 ms | 🟢 Locked | 2026-12-07 |
| **Hatsune Miku: Project Diva Extend** | PSP | Cat Ears Switch 3D Stage (Rhythm Gameplay) | 3× (1440×816) | **29.82** (30) | 23.92 | 1.290 ms | 🟢 Locked | 2026-12-07 |
| **Hatsune Miku: Project Diva Extend** | PSP | Cat Ears Switch 3D Stage (Rhythm Gameplay) | 4× HD (1920×1088) | **29.82** (30) | 23.92 | 1.269 ms | 🟢 Locked | 2026-12-07 |
| **Bravely Default** | 3DS | Dual-Screen 3D Gameplay | 2× HD (800×480) | **70.24** (60) | — | — | 🟢 Locked | 2026-12-07 |
| **Resident Evil Revelations** | 3DS | Queen Zenobia Stormy 3D Deck (Dual-Screen) | 1× Native (Dual) | **29.68** (30) | — | — | 🟢 Locked | 2026-12-07 |
| **Resident Evil Revelations** | 3DS | Queen Zenobia Stormy 3D Deck (Dual-Screen) | 2× HD (800×480) | **20.67** (30) | — | — | 🟡 Playable | 2026-12-07 |
| **The Legend of Zelda: The Wind Waker** | GameCube | Outset Island 3D (Exploration & Camera Pan) | 1× Native | **29.89** (30) | 27.45 | 0.59 ms | 🟢 Locked | 2026-12-09 |
| **The Legend of Zelda: The Wind Waker** | GameCube | Outset Island 3D (Exploration & Camera Pan) | 1.5× HD QSEED3+RCAS | **29.89** (30) | 28.02 | 0.53 ms | 🟢 Locked | 2026-12-09 |
| **The Legend of Zelda: The Wind Waker** | GameCube | Outset Island 3D (Exploration & Camera Pan) | 2× HD | **26.02** (30) | 24.38 | 0.50 ms | 🟡 Playable | 2026-12-09 |
| **The Legend of Zelda: Twilight Princess** | GameCube | Ordon Village 3D (Active Exploration & Pan) | 1× Native | **29.93** (30) | 23.04 | 2.25 ms | 🟢 Locked | 2026-12-09 |
| **The Legend of Zelda: Twilight Princess** | GameCube | Ordon Village 3D (Active Exploration & Pan) | 1.5× HD QSEED3+RCAS | **29.93** (30) | 23.02 | 2.17 ms | 🟢 Locked | 2026-12-09 |
| **The Legend of Zelda: Twilight Princess** | GameCube | Ordon Village 3D (Active Exploration & Pan) | 2× HD | **29.87** (30) | 24.98 | 1.34 ms | 🟢 Locked | 2026-12-09 |
| **Fire Emblem: Radiant Dawn** | Wii | Part 1 Prologue 3D Battlefield (Map Pan) | 1× Native | **59.78** (60) | 53.17 | 0.54 ms | 🟢 Locked | 2026-12-09 |
| **Dark Cloud** | PS2 | Norune Village 3D (Open-World Running) | 1× Native | **59.85** (60) | 56.64 | 0.27 ms | 🟢 Locked | 2026-12-09 |
| **Dark Cloud** | PS2 | Norune Village 3D (Open-World Running) | 2× HD | **52.19** (60) | 47.18 | 0.96 ms | 🟡 Playable | 2026-12-09 |
| **Dirge of Cerberus: Final Fantasy VII** | PS2 | Chapter 1 Kalm Rooftop 3D Action | 1× Native | **43.60** (60) | 32.47 | 2.17 ms | 🟡 Playable | 2026-12-09 |

*Notes:*
- **Audio:** Zero audio dropouts (`0` xruns) were recorded across every tested console title.
- **3DS (`—`):** 3DS dual-screen runs were measured cleanly via wall-clock frame counters without an on-screen overlay to avoid distorting dual-display performance.
- **GameCube & Wii (Phase A — Native Adreno 610 FP16 TEV + Hardware SDE/DPU QSEED3 + `<0.4 ms` FP16 RCAS + `libduo_sched.so` — see [`phase_a_modern_gpu_uma_reconstruction_matrix.md`](benchmarks/phase_a_modern_gpu_uma_reconstruction_matrix.md)):** Lowering eligible Dolphin TEV stages to Adreno 610's `2×`-rate `486 GFLOPS` FP16 ALU (with exact `highp` FP32 depth/fog) plus zero-GPU-cost hardware QSEED3 `wp_viewport` upscaling and `<0.4 ms` FP16 RCAS lifted ***The Wind Waker* `2×` HD** by **`+40.4%` avg / `+71.1%` 1% low** (`18.53 → 26.02 avg / 24.38 1% low`, 🔴 Partial → **🟡 Playable**), unlocked **🟢 Locked `1.5×` HD QSEED3+RCAS (`--hd15`)** on *Wind Waker* (`29.89 avg / 28.02 1% low @ 65.7% GPU`, `34.3%` headroom) and *Twilight Princess* (`29.93 avg @ 66.9% GPU`), **locked full `2×` HD on *Twilight Princess*** (**`29.87 avg / 29.90 med / 24.98 1% low`**, `SD 1.34 ms`, `PWM 55`), and promoted ***Fire Emblem: Radiant Dawn* Wii `1×`** from 🔵 Near-Locked (`58.76 @ 99.8% GPU`) to **🟢 Locked (`59.78 avg / 59.89 med / 53.17 1% low @ 70.5% GPU`, `-29.2%` abs GPU saved!)** — `5/5` crash-free cold launches and pixel-perfect Visual QA across all presets.
- **PS2 (*Dark Cloud* & *Dirge of Cerberus: FFVII*):** Tested via native ARM64 **Clang 19.1.7 IR PGO + ThinLTO+Crypto (`2 MiB` ELF) `ARMSX2 3.0.1`** with a user-supplied PS2 BIOS in `~/DuoLibrary/Games/BIOS/ps2/` (synced on-device via DuoRetroid's `☁ RomM BIOS` button; never bundled in git). *Dark Cloud* locks full **`59.85 avg / 59.86 med FPS`** (`56.64` 1% low, `SD 0.27 ms`, `GS@6 -7.6%`) at `1×` (`47.56–52.19` at `2×` HD with `-28.8%` CPU), while heavy 3D action shooter *Dirge of Cerberus: FFVII* jumps from 🔴 Partial (`35.59`) to **🟡 Playable `43.60 avg / 46.32 med FPS`** (`42.51–44.46` across `5/5` cold launches, `+22.5%` vs prebuilt / `+73.2%` vs GMEM, `86.4%` GPU, `0.00%` KWin) via Clang 19 IR PGO + 5-core heterogeneous offload (`EE@4`, `MTVU@5`, `GS Front@6`, `GS Back@7`, `IOP@A53-3`, `AudioQuickSeek@A53`). Without a PS2 BIOS, `ps2-duo` falls back cleanly to **Clang 19 ThinLTO `Play!` Zero-BIOS HLE** on Freedreno OpenGL (`~21.2 med FPS` in *Dark Cloud*).
- **Maintaining the Matrix:** Keep these Markdown tables in sync with [`docs/benchmarks/game_compatibility_dataset.csv`](benchmarks/game_compatibility_dataset.csv) (GitHub's native searchable table view) and [`docs/benchmarks/game_compatibility_dataset.json`](benchmarks/game_compatibility_dataset.json) whenever new games or presets are verified on hardware.

---

## Timeboxed Game Validation Protocol

To keep large-library hardware verification fast, reproducible, and free of stalled sessions, every Steam / PC validation sweep follows strict per-game caps:

- **Pre-check (`≤ 1 min`) & Fast-Sweep Download Cap (`≤ 4 GB` / `≤ 5 min`; hard disk cap `≤ 12 GB`):** Inspect depot manifests before downloading. Skip titles exceeding the storage cap (or the `≤ 4 GB` / `≤ 5 min` fast-sweep cap) cleanly without partial downloads, and flag store-authentication wrappers or anti-tamper binaries immediately after download.
- **Per-Launch Hard Timeout (`timeout 120` — `2 min` max):** Wrap every game launch in an explicit wall-clock timeout so no crashed or stalled process can linger on screen.
- **Menu & Intro Cap (`≤ 3 min`):** Drive straight into active, player-controlled gameplay. If a title does not reach active gameplay within 3 minutes of launch, record its honest status (`Partial` or `Unplayable`) with the exact factual blocker, clean up temporary files, and move on immediately.
- **Fix & A/B Cap (`≤ 10 min`, max 2–3 targeted passes):** Apply clean, reusable per-game or global wins (display mode, resolution scaling, frame-rate locking, codec/runtime fixes). If a deeper systemic bottleneck or platform issue is uncovered, document the root cause for a dedicated global pass rather than looping on a single title.
- **Total Per-Game Ceiling (`≤ 10–15 min` excl. download):** Verify immediate cleanup (`0` stray processes, restored free disk space) between titles.
