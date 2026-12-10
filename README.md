<div align="center">

<img src="docs/assets/hero-banner.jpg" alt="DuoLinux — Debian 13 and KDE Plasma 6 for the Retroid Pocket Duo Lite" width="100%" />

# DuoLinux

### A fast, daily-drivable Linux OS & 9-app dual-screen suite for the **Retroid Pocket Duo Lite**

[![Debian 13 trixie](https://img.shields.io/badge/Debian-13%20trixie%20arm64-A81D33?style=flat-square&logo=debian&logoColor=white)](docs/BUILD.md)
[![KDE Plasma 6](https://img.shields.io/badge/KDE%20Plasma-6%20Wayland-1D99F3?style=flat-square&logo=kdeplasma&logoColor=white)](docs/PLASMA.md)
[![Hardware Verified](https://img.shields.io/badge/Health%20Gate-23%2F23%20PASS-00C853?style=flat-square)](toolkit/duo-health-check.sh)
[![Global Persistence](https://img.shields.io/badge/2x%20Reboot%20Persistence-52%2F52%20PASS-00C853?style=flat-square)](toolkit/verify-global-persistence.sh)
[![License: GPLv3](https://img.shields.io/badge/License-GPLv3-blue?style=flat-square)](LICENSE)

[Why DuoLinux](#-built-for-two-screens) · [DuoStack Apps](#-duostack--9-native-dual-screen-apps) · [Game Compatibility](#-verified-game-performance-matrix) · [Performance](#-performance--engineering-highlights) · [Gaming Philosophy](docs/ARCHITECTURE_PHILOSOPHY.md) · [Handheld Polish](#-handheld-polish) · [Quick Start](#-quick-start) · [Go Deeper](#-go-deeper) · [Policy & Issues](CONTRIBUTING.md)

</div>

---

**DuoLinux** turns the **Retroid Pocket Duo Lite** into a snappy, purpose-built Linux handheld for gaming, streaming, reading, and everyday desktop use — booting in seconds alongside your existing Android install (Android stays completely untouched).

- **Designed for Two Screens:** Watch, read, and play fullscreen on the top display while browsing libraries, controlling playback, typing, and tweaking settings on the bottom touchscreen.
- **9 Native Dual-Screen Apps Included:** Purpose-built apps for Jellyfin, YouTube, Audiobookshelf, Manga, Web Novels & EPUBs, Spotify, Retro Emulation, and PC/Steam gaming — fast, lightweight, and styled in IPS-optimized **Midnight Slate / Soft Dark** palettes.
- **Ready for Real Daily Use:** Full hardware acceleration, 1080p hardware video playback, 5 GHz Wi-Fi, Bluetooth, Tailscale VPN, crisp stereo speakers, offline voice typing, silent idle cooling, and an 80% battery health charge cap.

> [!IMPORTANT]
> **Repository Policy — Forks, Issues & No Unsolicited PRs:** You are warmly welcome to **fork or clone** DuoLinux for your own builds and customizations, and to report bugs, feature ideas, or game/emulator compatibility notes via [**Issues**](https://github.com/testyfishy/duolinux/issues/new/choose). However, this repository is actively maintained by the author and **does not accept unsolicited Pull Requests** (PRs from non-allowlisted accounts are automatically closed) — see [**`CONTRIBUTING.md`**](CONTRIBUTING.md). For security vulnerabilities, please disclose privately via [**`SECURITY.md`**](SECURITY.md) rather than opening a public issue.

---

## 🖥️ Built for Two Screens

Instead of fighting two tiny desktop monitors, DuoLinux treats the Duo Lite's screens as one cohesive handheld: a clean, distraction-free **Top Screen** for content and an ergonomic **Bottom Screen** built for your thumbs.

<div align="center">
  <img src="docs/assets/showcase-desktop-and-osk.png" alt="DuoLinux dual-screen Plasma desktop, 9-app bottom touch grid, top-screen keyboard docking, and custom on-screen keyboard" width="100%" />
  <p><em>Clean top desktop paired with a rearrangeable 9-app bottom touch grid, automatic top-screen typing dock, and custom haptic on-screen keyboard.</em></p>
</div>

- **Touch-First Launcher:** Keep your top screen spotless while launching and rearranging your favorite apps from a chunky bottom-screen grid.
- **Custom On-Screen Keyboard & Offline Voice Typing:** Multi-touch Gboard-style keyboard with haptic feedback, built-in clipboard history, and real-time offline voice dictation straight into any text field. When the keyboard pops up, active apps automatically dock to the top screen so nothing gets hidden.
- **Built-In Gamepad + Stick-Mouse:** Seamless controller profiles with analog stick-to-mouse navigation, triggers, and zero-overhead idle power use.

---

## 📱 DuoStack — 9 Native Dual-Screen Apps

Every app in **[DuoStack](duostack/README.md)** is built natively for the Duo Lite — sharing IPS-optimized **Midnight Slate / Soft Dark** themes, haptic scrolling, swipe-for-volume/brightness gestures, a screen-off **Dark Trackpad** mode for eyes-free control, and lid-closed background audio & downloads.

<div align="center">
  <img src="docs/assets/showcase-duofin.png" alt="DuoFin dual-screen Jellyfin movie showcase, Music Stage, and Midnight Slate companion deck" width="100%" />
  <p><em><strong>DuoFin</strong>: fullscreen cinema and synced-lyrics Music Stage up top, with tactile playback controls and Cinema Dim down below.</em></p>
</div>

Rather than locking you into closed forks, every DuoStack app integrates directly with established upstream servers, plugin ecosystems, emulators, and runtimes — so upstream fixes, new sources, and performance updates roll straight in.

| App | What It Does | Upstream Ecosystem | Deep Dive |
|---|---|---|---|
| **DuoFin** | Stream movies, TV shows, and music from **Jellyfin** with hardware video playback, Skip Intro, synced lyrics, and Instant Mix radio. | Jellyfin · `mpv` | [DuoFin Guide](duostack/src/README.md) |
| **DuoTube** | Watch **YouTube** and listen to **YouTube Music** with SponsorBlock auto-skip, chapters, local subscriptions, and background audio. | `yt-dlp` · Piped / Invidious · SponsorBlock · `mpv` | [DuoTube Guide](duostack/apps/duotube/README.md) |
| **DuoBooks** | Listen to your **Audiobookshelf** library with offline downloads, chapter lists, bookmarks, sleep timer, and lid-closed playback. | Audiobookshelf · `mpv` | [DuoBooks Guide](duostack/apps/duobooks/README.md) |
| **DuoManga** | Read manga and comics from **Kavita**, **Suwayomi**, or extensions with auto-crop, Guided Panel Flow, and a live 2.5× bottom-screen loupe. | Kavita · Suwayomi (Tachiyomi) · Mangayomi plugins | [DuoManga Guide](duostack/apps/duomanga/README.md) |
| **DuoRead** | Read **Calibre-Web**, **LNReader** web novels, and **EPUBs** with instant chapter opening, full-book search, character memory, and a flickable trackpad. | Calibre-Web · LNReader plugins | [DuoRead Guide](duostack/apps/duoread/README.md) |
| **DuoSpot** | Control **Spotify Connect** devices, browse playlists and Liked Songs, manage your queue, and listen with the screen dimmed or lid closed. | Spotify Connect · `librespot` · `mpv` | [DuoSpot Guide](duostack/apps/duospot/README.md) |
| **DuoRetroid** | Play **19 hardware-tested consoles & handhelds** plus **Native ARM64 Recompiled PC Ports** ([*Need for Speed: Underground 2*](duostack/apps/duoretroid/README.md#recompiled-games)) — **NES**, **SNES**, **GB/GBC/GBA**, **NDS/DSi**, **3DS** via native ARM64 Azahar `sysmem`+THP, **GameCube/Wii** via native Wayland Clang 19 ThinLTO Dolphin 2503 `XR24` Vulkan with Turnip coherent readback fix + `59.812 Hz` panel-sync + `sysmem,nolrz`/`sysmem` + `0.00%` KWin, **PS1** via SwanStation `3×/4×` PGXP, **PS2** via native Wayland ARM64 Clang 19 IR PGO + ThinLTO+Crypto (`2 MiB` ELF) `ARMSX2 3.0.1` (`sysmem` LRZ ON + `HWDownloadMode=2` + `FIFO` + `StretchUseQuickSeek` + `libduo_ps2_opt.so` v2 THP/A53 audio + 5-core heterogeneous offload + `0.00%` KWin) with user PS2 BIOS + Clang 19 ThinLTO zero-BIOS `Play!` Freedreno GL HLE fallback, **PSP** via PPSSPP `3×/4×`, **PS Vita** via native ARM64 `Vita3K` Turnip Vulkan, **Genesis/MD/CD**, **32X**, **Master System**, **Game Gear**, **Saturn**, and **Dreamcast** via Flycast GMEM OIT — with native **RomM 5.4.1** cloud library browsing (incl. Redump PS2 BIOS sync & multi-file resumable Recompiled Port downloads with SQLite checkpointing), async `.zip`/`.7z` disc archive extraction, 3-way cloud save/state & `memcard` zip sync with offline queue self-heal, PLL hrtimer 2D pacing, FP16 shaders, pre-rotated `0.0%` KWin GPU direct scanout, native DS/3DS dual-screen stylus play, `DP-1` Recompiled Port Companion Pod, and visual save states. | RomM 5.4.1 · Native Recompiled Ports · ARMSX2 / Play! · Vita3K · Dolphin · Azahar · PPSSPP · Flycast · SwanStation · YabaSanshiro · melonDS DS · RetroArch | [DuoRetroid Guide](duostack/apps/duoretroid/README.md) · [Recompiled Games](duostack/apps/duoretroid/README.md#recompiled-games) |
| **DuoSteam** | Sign into **Steam** via QR code to download and play Windows & indie games with automatic bidirectional Steam Cloud Sync, **16 native ARM64 Tier 1 engine families** (`JVM/libGDX`, `Godot 3.7`, `Godot 4.4`, `NW.js/HTML5` + `RPG Maker MV/MZ`, `LÖVE 2D`, `Mono/FNA`, `Ren'Py 8.6.2`, `Electron 35.7.5`, `HashLink 2.0.0` AArch64 IR-JIT, `EasyRPG 0.8.1.1`, `ScummVM 2.9.0`, `AGS v3.6.3.17`, **`OpenMW 0.49.0`**, **`DevilutionX 1.5.5`**, **`GZDoom g4.14.2`** — `0%` x86 translation), a hardened `Wine 11.16 ARM64EC + FEX-2612 (2 MiB PMD + 0002 EVMD + 0003 Cortex-A73 RET x30 RAS + 0005–0008 ARMv8.0 non-LSE2 SIGBUS & lock-free CallRetStack Unity Mono fixes) + /dev/ntsync + universal Unity IL2CPP optimizer (duo_unity_opt) + auto PE32/PE32+ Unity EVMD + Goldberg offline + Cortex-A73 ARM64EC DXVK 2.7.1 (D3D8/9/10/11) + 32-bit dxvk-2.7.1/x32 + wined3d-vk + vkd3d-proton v2.14.1 (D3D12)` Tier 2 stack ([**3-Tier Gaming Philosophy**](docs/ARCHITECTURE_PHILOSOPHY.md)), save backups, and a bottom-screen PC trackpad & macro deck. | Steam · 16 Native ARM64 Engines · Hangover (Wine) · FEX-2612 / Box64 · ARM64EC DXVK & vkd3d-proton · DepotDownloader | [DuoSteam Guide](duostack/apps/duosteam/README.md) · [3-Tier Philosophy](docs/ARCHITECTURE_PHILOSOPHY.md) |
| **DuoSetup** | Connect your self-hosted servers, sign in once, and toggle which DuoStack apps appear on your launcher from one unified dashboard. | DuoStack clients · [OpenMobileGuac](https://github.com/testyfishy/OpenMobileGuac) | [DuoSetup Guide](duostack/apps/duosetup/README.md) |

<div align="center">
  <img src="docs/assets/showcase-duostack-suite.png" alt="DuoStack gallery showing DuoTube, DuoBooks, DuoManga, DuoRead, DuoSpot, and DuoSetup" width="100%" />
  <p><em>One cohesive Midnight Slate / Soft Dark interface across video, music, audiobooks, manga, novels, retro emulation, and PC gaming — see <a href="duostack/README.md"><strong>DuoStack Architecture</strong></a>.</em></p>
</div>

---

## 🎯 Verified Game Performance Matrix

Every game below was tested in **real, active in-game gameplay** (no title screens or menus) on the **Retroid Pocket Duo Lite** under **DuoLinux Balanced Mode (`PWM ≤ 80`)** — **59 hardware-tested titles** (**72 verified scene & preset runs**: `33` 🟢 Locked · `3` 🔵 Near-Locked · `9` 🟡 Playable · `12` 🔴 Partial · `15` ⚫ Unplayable) across **Steam**, **Recompiled Native Ports**, and **9 consoles**.

| Game | Platform | Part of Game Tested | Preset | Avg FPS (Target) | 1% Low | Status | Date |
|---|---|---|---|---:|---:|---|---|
| **Slay the Spire** | Steam | Act 1 Floor 1 Combat | 675p (60 Hz) | **60.55** (60) | 52.88 | 🟢 Locked | 2026-12-06 |
| **Brotato** | Steam | Wave 3 Swarm Arena | 1080p (60 Hz) | **60.04** (60) | 49.95 | 🟢 Locked | 2026-12-06 |
| **CrossCode** | Steam | Hideout Entrance (Night) | 675p (60 Hz) | **59.64** (60) | 55.69 | 🟢 Locked | 2026-12-06 |
| **Final Fantasy VI Pixel Remaster** | Steam | Narshe (Stand / Walk / ATB) | 540p → 1080p | **54.63** / 46.49 / 42.14 (60) | 48.51 / 41.08 / 30.32 | 🔵 Near-Locked / 🟡 Playable | 2026-12-07 |
| **Crypt of the NecroDancer** | Steam | Zone 1-1 Crypt Dungeon | 1080p (60 Hz) | **60.26** (60) | 56.64 | 🟢 Locked | 2026-12-08 |
| **Ara Fell: Enhanced Edition** | Steam | Ancient Ruins Exploration | 1080p (60 Hz) | **59.45** (60) | 51.74 | 🟢 Locked | 2026-12-08 |
| **Shadows of Adam** | Steam | The Tangle Forest | 1080p (60 Hz) | **59.85** (60) | 59.81 | 🟢 Locked | 2026-12-08 |
| **Evoland 2** | Steam | Opening Dungeon Combat | 540p → 1080p | **60.26** (60) | 54.93 | 🟢 Locked | 2026-12-08 |
| **Cosmic Star Heroine** | Steam | Rhomu Courtyard Rain | 540p → 1080p | **45.09** (60) | 38.55 | 🟡 Playable | 2026-12-08 |
| **Thomas Was Alone** | Steam | Level 1.1 Platforming | 1080p | **3.16** (60) | 2.61 | 🔴 Partial | 2026-12-09 |
| **Turnip Boy Commits Tax Evasion** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-09 |
| **Cat Quest** | Steam | Felingard Overworld Combat | 540p → 1080p (60 Hz) | **53.03** (60) | 30.15 | 🟡 Playable | 2026-12-09 |
| **Ys Origin** | Steam | Darm Tower 1F Combat | 1080p (60 Hz) | **59.81** (60) | 58.13 | 🟢 Locked | 2026-12-08 |
| **The Banner Saga** | Steam | Strand Great Hall Battle | 540p → 1080p | **69.85** (60) | 52.30 | 🟢 Locked | 2026-12-08 |
| **Sonic CD** | Steam | Palmtree Panic Zone 1 | 1080p (60 Hz) | **60.06** (60) | 59.53 | 🟢 Locked | 2026-12-08 |
| **CHRONO TRIGGER** | Steam | 1000 A.D. Overworld | 1080p | **58.51** (60) | 43.71 | 🔵 Near-Locked | 2026-12-08 |
| **Disgaea PC** | Steam | Overlord's Castle 3D | 1080p | **54.45** (60) | 49.56 | 🔵 Near-Locked | 2026-12-08 |
| **The Legend of Heroes: Trails in the Sky** | Steam | Prologue Transition | 1080p | **0.00** (60) | — | 🔴 Partial | 2026-12-08 |
| **FINAL FANTASY VII (2013)** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-08 |
| **Mega Man Legacy Collection** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-08 |
| **Gurumin: A Monstrous Adventure** | Steam | Tiese Town & House 3D | 1080p (60 Hz) | **60.00** (60) | 58.88 | 🟢 Locked | 2026-12-08 |
| **FINAL FANTASY IX** | Steam | Prima Vista Hold | 1080p | **17.16** (60) | 12.95 | 🔴 Partial | 2026-12-09 |
| **Phoenix Wright: Ace Attorney Trilogy** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-08 |
| **STEINS;GATE** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-08 |
| **Persona 4 Golden** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-08 |
| **Tales of Symphonia** | Steam | Startup Initialization | 1080p | **0.00** (30) | — | ⚫ Unplayable | 2026-12-08 |
| **Sonic Adventure 2** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-08 |
| **Hyperdimension Neptunia Re;Birth1** | Steam | Virtua Forest 3D Exploration | 576p | **10.58** (60) | 8.57 | 🔴 Partial | 2026-12-08 |
| **Battle Chasers: Nightwar** | Steam | Title & Language Menu | 540p → 1080p | **0.00** (60) | — | 🔴 Partial | 2026-12-08 |
| **Symphony of War: The Nephilim Saga** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-08 |
| **Bloons TD 6** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-08 |
| **Age of Empires II (2013)** | Steam | Startup Mod Validation | 1080p | **0.00** (60) | — | 🔴 Partial | 2026-12-08 |
| **Disco Elysium** | Steam | Startup Loading Screen | 1080p | **0.00** (60) | — | 🔴 Partial | 2026-12-08 |
| **Epic Battle Fantasy 4** | Steam | Opening Prologue Sequence | 1080p | **0.00** (60) | — | 🔴 Partial | 2026-12-09 |
| **Epic Battle Fantasy 5** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-09 |
| **PAC-MAN 256** | Steam | Endless 256 Maze Gameplay | 540p → 1080p (60 Hz) | **51.15** (60) | 13.94 | 🟡 Playable | 2026-12-09 |
| **One Way Heroics** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-09 |
| **Unholy Heights** | Steam | Startup Initialization | 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-09 |
| **Fairy Bloom Freesia** | Steam | First-Run Gamepad Setup | 1080p | **0.00** (60) | — | 🔴 Partial | 2026-12-09 |
| **Astebreed: Definitive Edition** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-09 |
| **Cat Quest II** | Steam | Mewment Shores Overworld | 540p → 1080p (60 Hz) | **29.30** (60) | 8.88 | 🔴 Partial | 2026-12-09 |
| **Eiyuden Chronicle: Rising** | Steam | Startup Initialization | 540p → 1080p | **0.00** (60) | — | ⚫ Unplayable | 2026-12-09 |
| **FINAL FANTASY** | Steam | Party Setup & Music Player | 540p → 1080p | **0.00** (60) | — | 🔴 Partial | 2026-12-09 |
| **Need for Speed: Underground 2** | [Recompiled Port](duostack/apps/duoretroid/README.md#recompiled-games) | Bayview Circuit Night Race | 100% 30 cap *(60 cap)* | **29.86** (30) *(44.34–54.2 / 60)* | 29.77 *(35.64)* | 🟢 Locked *(🟡 60 cap)* | 2026-12-10 |
| **Chrono Trigger** | SNES | Overworld & Millennial Fair | 1× Native (CRT) | **59.90–59.94** (60) | 58.98 | 🟢 Locked | 2026-12-07 |
| **EarthBound** | SNES | Onett Town Exploration | 1× Native (CRT) | **59.99** (60) | 59.39 | 🟢 Locked | 2026-12-07 |
| **Golden Sun** | GBA | Vale Town Thunderstorm | 1× Native (LCD) | **60.07** (60) | 58.58 | 🟢 Locked | 2026-12-07 |
| **Dragon Quest IX** | NDS | 3D Angel Falls Battle (Dual) | 1× Native (Dual) | **59.99** (60) | 58.50 | 🟢 Locked | 2026-12-07 |
| **Pokémon Black Version 2** | NDS | 3D Aspertia City (Dual) | 1× Native (Dual) | **59.84** (60) | 57.31 | 🟢 Locked | 2026-12-07 |
| **Vagrant Story** | PS1 | Leá Monde Wine Cellar 3D | 3× / 4× HD | **59.84** / **59.82** (60) | 58.12 / 58.07 | 🟢 Locked | 2026-12-07 |
| **Chrono Cross** | PS1 | Fort Dragonia 3D Field | 3× / 4× HD | **59.81** / **59.83** (60) | 57.61 / 57.96 | 🟢 Locked | 2026-12-07 |
| **Hatsune Miku: Project Diva Extend** | PSP | Cat Ears Switch 3D Stage | 3× / 4× HD | **29.82** / **29.80** (30) | 23.92 / 24.91 | 🟢 Locked | 2026-12-09 |
| **Bravely Default** | 3DS | Dual-Screen 3D Gameplay | 2× HD (FP16 TEV + QSEED3) | **59.76** (60) | 29.19 | 🟢 Locked | 2026-12-09 |
| **Resident Evil Revelations** | 3DS | Queen Zenobia Stormy Deck | 1× Native *(2× HD `DRS=0`)* | **31.90** *(19.11)* (30) | 18.51 *(9.91)* | 🟢 Locked *(🔴 2×)* | 2026-12-09 |
| **The Legend of Zelda: The Wind Waker** | GameCube | Outset Island 3D | 1× / 1.5× QSEED3+RCAS *(2× HD)* | **29.89** / **29.89** *(26.02)* (30) | 27.45 / 28.02 *(24.38)* | 🟢 Locked *(🟡 2×)* | 2026-12-09 |
| **The Legend of Zelda: Twilight Princess** | GameCube | Ordon Village 3D | 1× / 1.5× / **2× HD** | **29.93** / **29.93** / **29.87** (30) | 23.04 / 23.02 / 24.98 | 🟢 Locked (`2×` HD!) | 2026-12-09 |
| **Fire Emblem: Radiant Dawn** | Wii | Part 1 Prologue 3D Map | 1× Native (QSEED3+RCAS) | **59.78** (60) | 53.17 | 🟢 Locked | 2026-12-09 |
| **Dark Cloud** | PS2 | Norune Village 3D | 1× Native *(2× HD)* | **59.79** *(52.52)* (60) | 56.38 *(29.96)* | 🟢 Locked *(🟡 2×)* | 2026-12-09 |
| **Dirge of Cerberus: Final Fantasy VII** | PS2 | Ch. 1 Kalm Rooftop 3D | 1× Native | **43.86** (60) | 32.53 | 🟡 Playable | 2026-12-09 |

- [**Full 72-Run Compatibility Tables, Frame SD & Notes (`docs/GAME_COMPATIBILITY.md`)**](docs/GAME_COMPATIBILITY.md)
- [**DuoRetroid Recompiled Games & Upstream Drift Watcher (`duostack/apps/duoretroid/README.md#recompiled-games`)**](duostack/apps/duoretroid/README.md#recompiled-games)
- [**Filterable Interactive Table on GitHub (`game_compatibility_dataset.csv`)**](docs/benchmarks/game_compatibility_dataset.csv)
- [**Machine-Readable Dataset (`game_compatibility_dataset.json`)**](docs/benchmarks/game_compatibility_dataset.json)

---

## ⚡ Performance & Engineering Highlights

Every optimization in DuoLinux is measured head-to-head on real **Retroid Pocket Duo Lite (`SM6125` · 4× Cortex-A73 + 4× Cortex-A53 · Adreno 610 · 5.3 GiB RAM)** hardware — keeping idle power and acoustics near zero while extracting near-theoretical silicon throughput from a `15–18 W` handheld envelope.

<div align="center">
  <img src="docs/assets/performance_progression.png" alt="DuoLinux shared-timeline performance progression from initial Mesa 25.0.7 baseline (M0) to Ceiling-Breaker (M9) on SM6125" width="100%" />
  <p><em>Shared-timeline progression across 10 hardware-verified milestones (<code>M0</code> Mesa 25.0.7 baseline → <code>M9</code> Ceiling-Breaker: Mesa <code>0006</code> LRZ, DXVK ICF, Lean <code>K1</code> Kernel <code>7.2.11-nf-va48-a73-p2</code>) — reproduced directly from benchmark JSONs via <a href="toolkit/bench/generate-perf-charts.py"><code>generate-perf-charts.py</code></a>.</em></p>
</div>

<div align="center">
  <img src="docs/assets/system_workload_overview.png" alt="DuoLinux SM6125 physical silicon utilization and real in-game gameplay, emulation, and 1080p60 video frame rates" width="100%" />
  <p><em>Real-world SM6125 silicon utilization (up to <code>99.5%</code> Adreno 610 FP32 / <code>100%</code> KWin direct-scanout bypass) and Balanced Quiet frame rates across real in-game Tier 1 ARM64 PC titles, Tier 2 DXVK (<code>FF VI</code> Narshe/ATB), retro 3D emulators, and <code>1080p60</code> Vulkan video (<code>0</code> GPU/SMMU faults).</em></p>
</div>

### At-a-Glance Final Silicon & Real-World Summary (`7.2.11-nf-va48-a73-p2` · Clang IR PGO+`0006` LRZ `Mesa 26.3.1` · Ceiling-Breaker `M9`)

| Domain | Live-Verified Final State (`0` GPU/SMMU Faults) | Headline Gain vs. Baseline |
|---|---|---|
| **Adreno 610 GPU (`950 MHz`)** | **`60.51 GFLOPS`** FP32 (**`99.5%`** silicon ceiling) · **`115.47 GFLOPS` FP16**, `59.21 GIOPS` INT16 & `334.79 GIOPS` DP4A · `vkmark` **`1,234/1,248`** (`clear 3,777`) · `glmark2` `phong` **`611–630 FPS`** · **Clang IR PGO + ThinLTO + ICF + `DT_RELR` + `0005` `ir3 /3` + `0006` A610 LRZ Fast-Clear/Feedback/Dir-Tracking `Mesa 26.3.1`** (`+2.4%` Gfx, `+3.7–4.3%` GT2, `.rela.dyn -94.5%`) | **`3.70–3.96×`** `copy-d2d` · **`6.4–6.6×`** GLES `phong` · **`+80%`** 3DMark Gfx |
| **Cortex-A73 CPU, LPDDR4X-1804 & Lean `K1` Kernel** | Lean C3 Clang ThinLTO **`7.2.11-nf-va48-a73-p2`** (`NR_CPUS=8`, `NUMA=n`, `KVM=n`, `0` stack canaries vs `13,838`, `0` `paciasp` NOPs, `.text -6.1%`, `-74.3%` modules) · **`30.35 GFLOPS`** NEON / `18.02 G` SGEMM · **`getpid` `136.5 ns`** · **`EventFD 8T` `9.58 µs/hop`** · **`1804.8 MHz` exact BIMC DTB (`14,438,400 / 7,219,200 kBps`)**: `DC ZVA` **`12.21–13.30 GB/s`** (**`84.6–92.1%`** wire peak), `STREAM Copy` **`10.64–11.31 GB/s`** (`~91%` physical R+W ceiling), `64 MB` ptr-chase **`147.96 ns`** · **Wine `11.16` ARM64X NEON+`DC ZVA` CRT** (`+85.3%` `4 KB` / `+20–26%` `4–32 MB` `memcpy`, `+7.6%` `DC ZVA` `memset`) · **`2.625 s`** kernel+initrd boot | **`211.0×`** syscalls · **`84.6%`** DRAM BW · **`+85%`** Wine CRT · **`6.84×`** boot |
| **`3DMark Ice Storm`** | **Quiet Balanced Peak `17,304` ★ (`Gfx 19,354–19,392` ★ `+14.0%`, `GT1 85.27 / GT2 83.06`, `Phys 12,624 / 40.08 FPS` ★, Mean `17,248.5–17,285.5`, `PWM ≤ 79`, `0` faults)** via **Phase A+C Mesa `26.3.1` `0007` Guarded FP16 FS + `TU_AUTOTUNE_ALGO=profiled` + `dxvk.maxChunkSize=32` + `libduo_sched.so` v2 + `P1-C` IRQ A53** · Max pre-Phase A `16,183` peak (`Phys 13,608` / `43.20 FPS` ★) | **`+103%` vs early** · **`+14.0%` Gfx (`+9.6%` Bal) in Phases A–C!** |
| **Steam, Recompiled Ports & PC Gaming** | **`16` native ARM64 Tier 1 engine families** (`0%` x86, wired to universal **`libduo_sched.so` v2** with auto THP bypass for NW.js/Electron/JVM) + hardened Wine `11.16` `/dev/ntsync` (`03` ARM64 `CNTVCT_EL0` QPC + 1-syscall `NtYieldExecution`) / `FEX-2612` (`0001..0008` `2 MiB` PMD + `RET x30` RAS + ARMv8.0 non-LSE2 `SIGBUS` & lock-free `CallRetStack` fixes) / universal `duo_unity_opt.dll` v2 + auto `duosteam-unity-evmd.py` + global Goldberg offline / ARM64EC `DXVK 2.7.1` ICF (**Phase C global `maxChunkSize=32` & `d3d9.maxFrameLatency=1`**, `enableDescriptorBuffer=False`, `DUO_TU_FP16_FS=1` w/ ledger opt-out, opt-in zero-dep ARM64 Vulkan FP16 RCAS layer `--rcas 1`) / `vkd3d-proton` D3D12 (`2,651 FPS`) · **Live `Balanced` (`PWM ≤ 68`, `0` faults):** **NFS: Underground 2** (`libduo_sched.so` v2 A53→A73 remap): **`--cap60` `42.66` grid (`+61.2%`) / `44.34–54.2 FPS` open** & `--cap30` LOCKED **`29.86`** (`0.08 ms` SD), **Brotato** Wave 3 **`60.0 / 59.9`** (`PWM 40`), **CrossCode** **`59.6 / 59.9`** (`1% low 55.7`, `PWM 46`), **Slay the Spire** Floor 1 **`60.6 / 60.1`** (`1% low 52.9`, `PWM 44`), **FF6** Narshe standing **`54.63`** (peak `55.58`, **`+164%`**), walking **`47.07`**, ATB **`42.14`**, **FF IX** `540p` Wayland QSEED3 ledger (`36.66 → 59.8/59.9`, `-47.6%` GPU, `0.12%` KWin) · `duobench_cpu_x64` **`729.94 ms` (`137.0 pts`, bit-exact)**, `duobench_d3d11` **`26.02`** | **`+164%` FF6 · `+61%` NFSU2 grid (`54.2` peak) · `-47.6%` FF IX GPU · universal `libduo_sched.so` v2** |
| **9-Console Real Gameplay (`19` Tested · `Balanced`)** | **Real active in-game gameplay (zero title screens, `0` PipeWire xruns, Phase A + Phase B FP16/QSEED3/UMA):** **SNES** *Chrono Trigger* **`59.90` (`SD 0.057 ms`, `0 RPM`)** & *EarthBound* **`59.99` (`100%` A53)** · **GBA** *Golden Sun* **`60.07` (`100%` A53, `SD 0.087 ms`)** · **NDS Dual** *DQ IX 3D* **`59.99` (`SD 0.096 ms`)** & *Pokémon Black 2* (`NDSi Enhanced`) **`59.84` (`SD 0.150 ms`, `99.1%` DP-1 skip)** · **PS1 `3×/4×` PGXP** *Vagrant Story* **`59.84 / 59.82` (`SD 0.058 / 0.063 ms`, `1% low 58.1`, `0.00%` KWin)** & *Chrono Cross* **`59.81 / 59.83` (`SD 0.079 / 0.063 ms`)** · **PSP `3×/4×`** *Project Diva* **`29.80–29.91/30` (`23.3%` GPU, A53 audio offload, `0.00%` KWin, `PWM 26`)** · **3DS Dual (Phase B `FIX-0` + Native FP16 PICA200 TEV + Hardware QSEED3 `856×480`)** *Bravely Default `2×`* **`59.76/60.10` (`45.3%` GPU `-33.6%` rel!, `PWM 34`)** / *RE Rev `1×`* **`31.90/30.26` LOCKED (`1% low 18.51`, `66.1%` GPU)** / *RE Rev `2×` `DRS=0`* **`19.11 / 19.75–21.19 med` (`+101%` vs shadowed GMEM, `0.00%` KWin BOTH screens, `5/5` cold PASS)** · **GameCube `1×/1.5×/2×` (Phase A Native FP16 TEV + QSEED3+RCAS)** *Wind Waker* **`1.5×` HD LOCKED `29.89/30` (`65.7%` GPU, `34.3%` headroom!)**, **`2×` HD `26.02` (`+40.4%`, 🟡 Playable!)**, `1×` `29.89` (`36.7%` GPU, `0.00%` KWin) & *Twilight Princess* **Full `2×` HD LOCKED `29.87/30` (`SD 1.34 ms`, `PWM 55`)**, `1.5×` `29.93` (`66.9%` GPU), `1×` `29.93` (`39.0%` GPU) · **Wii `1×`** *FE Radiant Dawn* **LOCKED `59.78 avg / 59.89 med` (`99.6%`, `53.17` 1% low, `SD 0.54 ms`, GPU `99.8% → 70.5%` `-29.2%` abs GPU saved!)** · **PS2 (`ARMSX2 3.0.1` Phase B Clang 19 IR PGO + Mesa `0007` FP16 FS + Coherent UMA Ring)** *Dark Cloud* **`1×` `59.79/59.85` LOCKED (`54.6%` GPU, `CPU -9.6%`, `0.00%` KWin)** / **`2×` HD `52.52/55.34` (lab `53.84/58.02`, `SD -14.1%`, `PWM 56`)** & heavy *Dirge of Cerberus: FFVII* **`1×` `43.86/46.60` (`SD -8.0%`, `CPU -6.5%`, `5/5` cold PASS, 🟡 Playable!)** (+ `Vita3K` `DUO300001` `2×` locked `60.00`, `PWM 30`, `[vita3k-top]`) — [**Phase B Multi-Emulator Matrix**](docs/benchmarks/phase_b_emulators_fp16_qseed3_matrix.md) · [**9-Console Matrix**](docs/benchmarks/emulator_9console_optimization_matrix.md) · [**Deep PS2 Matrix**](docs/benchmarks/ps2_optimization_matrix.md) · [**GameCube Dolphin Matrix**](docs/benchmarks/gamecube_dolphin_optimization_matrix.md) | **`-33.6%` 3DS GPU · `+101%` RE Rev `2×` · `+40%` GC `2×` · `2.84×` PS2 · `0.00%` KWin · `0` xruns** |
| **`1080p60` Video, Native DSP & Idle** | **`1080p30`** (`30.00`, Venus HW) & **`1080p60`** (`60.00`, **`0` VO / `0` dec drops**) on `XR24` UBWC `plane-0` (**`0.00%` KWin GPU, `0 RPM` cold**) · **3-band native PipeWire C biquad DSP** (`-79%` BUSY `36–112 µs`, `-47%` CPU, **`0.0us` suspended idle & USB-C bypass**) · Settled idle **`IRQ 11 64.5 /s`** (`-85.8%`), **`3.07 MiB`** C++20 daemon PSS, `0.00%` InputPlumber, **`0`** bg PIDs/SPIs/WQs on A73 `4–7` | **`-100%`** `1080p60` drops · **`-79%`** audio DSP · **`-94.4%`** daemon PSS |
| **Persistence & Health Gates** | **`52/52` Persistence PASS** + **`23/23` Health Gate PASS** + **`10/10` Live Dual-Screen DuoStack & Control App Audit PASS** (`0` QML/GL errors, median `46.6 MiB` PSS) + **Ultra-Low-Resource Syncthing** (`0.000%` idle CPU, `13.6 MiB` PSS on A53 `0–3`, Game Mode auto-pause) + `duosteam 12/12` & `duoretroid 11/11` PASS (`tainted=0`, `/mnt/boot` `ro`) | **100% zero-drift** across cold reboots |

> [!NOTE]
> **Real In-Game Benchmarks Across Steam & All 9 Retro Consoles (`2026-12-08`):** All Steam tables, the 9-console emulator matrix, and `system_workload_overview.png` strictly report **real active in-game gameplay** (zero title screens, zero synthetic demo padding, explicit `30 FPS` vs `60 FPS` native targets). On Steam, global platform breakthroughs — **FEX-2612 Patches `0002`–`0004`**, **Wine `11.16` `ntdll.so` Patch `03`**, zero-poll **`libduo_winetopo.so` v2**, **`PIPEWIRE_LATENCY=1024/48000`**, **`dxvk.enableDescriptorBuffer=False`**, universal **`duo_unity_opt.dll` v2**, automatic **`duosteam-unity-evmd.py`**, and Goldberg offline — lifted `FINAL FANTASY VI Pixel Remaster` real Narshe gameplay from **`20.7` → `54.63 med / 54.63 avg`** (matrix peak `55.36 / 55.58`) Balanced and `55.52–55.66 med` Max. On retro emulation, a 6-stage campaign fixed **35 real bugs** across **`SNES`, `GBA`, `NDS`, `PS1`, `PSP`, `3DS`, `GameCube`, `Wii`, and `PS2`** with **`0` audio xruns** (including a RetroArch Wayland VBlank-phase PLL pre-present pacer + GCC 15 Cortex-A73 LTO `2 MiB` THP `swanstation` slashing PS1 `3×/4×` SD to **`0.058–0.079 ms`**, a Clang 19 ThinLTO Dolphin Turnip coherent-readback + `59.812 Hz` panel-sync + `sysmem,nolrz` overhaul locking GameCube *Wind Waker* & *Twilight Princess* `1×` to **`29.90–29.92 FPS`** and lifting Wii *Radiant Dawn* `1×` to **`58.76 avg / 58.92 med`**, and a Deep PS2 `ARMSX2 3.0.1` + `Play!` campaign (rebuilt with **Clang 19.1.7 IR PGO + ThinLTO+Crypto `2 MiB` ELF** + 5-core heterogeneous offload) unlocking **`59.85/59.86 FPS` LOCKED** (`56.64` 1% low, `SD 0.27 ms`) at `1×` & **`47.6–52.2 FPS`** at `2×` HD in *Dark Cloud* plus **`+73.2%`** vs GMEM (**`+22.5%`** vs prebuilt) to **`43.60/46.32 FPS`** (🟡 Playable, `86.4%` GPU) in heavy *Dirge of Cerberus: FFVII* via Turnip `sysmem` LRZ ON + `HWDownloadMode=2` + `libduo_ps2_opt.so` v2 + `[armsx2-top]` **`0.00%` KWin**) — see [**9-Console Real-Gameplay Emulator Matrix**](docs/benchmarks/emulator_9console_optimization_matrix.md), [**Deep PS2 Optimization Matrix**](docs/benchmarks/ps2_optimization_matrix.md), [**GameCube Dolphin 30 FPS Matrix**](docs/benchmarks/gamecube_dolphin_optimization_matrix.md), [**PS1 & Retro Stress Matrix**](docs/benchmarks/ps1_and_retro_stress_matrix.md), [**SM6125 Frontier Hunt Matrix**](docs/benchmarks/sm6125_frontier_hunt_matrix.md), & [**Unity Single-Core & FEX-2612 Matrix**](docs/benchmarks/unity_singlecore_optimization_matrix.md).

> [!NOTE]
> **Spectre v2 / v4 Security Opt-In (`C4-1`):** DuoLinux's default handheld boot entry enables `nospectre_v2 ssbd=force-off` to eliminate Cortex-A73's `28.8 µs` EL3 TrustZone SMC trap (paired with Lean `K1` `7.2.11-nf-va48-a73-p2`: **`211.0×` faster syscalls `136.5 ns`**, `+35.5–35.8%` gaming Physics). If you browse untrusted websites and want full EL3 branch-predictor & SSBD hardening, run **`toolkit/kernel/toggle-spectre-v2.sh --on`** (1 command, safe atomic `ro` boot partition toggle) or boot the untouched **`duolinux-hardened.conf`** fallback entry.

**Full granular benchmark tables, A/B decision matrices & PMU flame profiles:** [**Performance & Resource Scorecard**](docs/PERFORMANCE.md) · [**Phase A Modern GPU FP16 / QSEED3 / Unified Scheduler Matrix**](docs/benchmarks/phase_a_modern_gpu_uma_reconstruction_matrix.md) · [**Phase B Multi-Emulator FP16 / QSEED3 / Coherent UMA Matrix**](docs/benchmarks/phase_b_emulators_fp16_qseed3_matrix.md) · [**Phase C Global Steam/DXVK, Opt-In FP16 RCAS & `libduo_sched.so` v2 Matrix**](docs/benchmarks/phase_c_global_steam_runtime_matrix.md) · [**9-Console Real-Gameplay Emulator Matrix**](docs/benchmarks/emulator_9console_optimization_matrix.md) · [**SM6125 LPDDR4X DRAM BW Matrix**](docs/benchmarks/sm6125_dram_bw_optimization_matrix.md) · [**SM6125 Frontier Hunt Matrix**](docs/benchmarks/sm6125_frontier_hunt_matrix.md) · [**Unity Single-Core & FEX-2612 Optimization Matrix**](docs/benchmarks/unity_singlecore_optimization_matrix.md) · [**Global Performance Lab (44-Idea Backlog)**](docs/GLOBAL_PERFORMANCE_LAB.md) · [**6-Stage CPU Architecture Lab & 7-Way Progression**](docs/CPU_ARCHITECTURE_OPTIMIZATION_LAB.md) · [**Hardware PMU Flame Report**](docs/benchmarks/pmu_flame_report.md) · [**3-Tier Gaming Philosophy**](docs/ARCHITECTURE_PHILOSOPHY.md)

---

## 🎮 Handheld Polish

- **DuoLite Control:** One instant-launch hub for screen brightness, controller profiles, whisper-quiet balanced fan curves, haptics, voice dictation, and the 80% battery charge cap.
- **One-Button Window & Screen Shortcuts:** Tap **Select** to minimize or restore both screens together, hold **Select (2 s)** to close an app, or hold **Start (3 s)** to turn the bottom screen off cleanly with an animated countdown ring.
- **Quiet & Battery-Friendly:** Silent fan at idle, automatic lid sleep with background audio/download support, and verified 23/23 system health checks out of the box.
- **Ultra-Low-Resource Syncthing ROM/BIOS/Save Sync (`toolkit/setup-syncthing.sh`):** Pre-configured for `DuoLibrary/Games/{ROMs,BIOS,Saves}` with LAN/Tailscale/USB-C Web UI (`:8384`), strictly isolated to Cortex-A53 `0–3` (`13.6 MiB` PSS / `22.0 MiB` RSS, `0.000%` idle CPU, `0` A73 hits, `0` PipeWire xruns), and automatically paused/resumed on Game Mode entry/exit (`duo-gamemode-ctl`, `0 ms` launch overhead).

<div align="center">
  <img src="docs/assets/showcase-system-polish.png" alt="DuoLite Control settings hub and animated Wayland hold countdown rings" width="100%" />
  <p><em><strong>DuoLite Control</strong> settings hub alongside animated countdown rings for closing apps and toggling the bottom screen.</em></p>
</div>

---

## 🚀 Quick Start

> [!NOTE]
> **`v0.1.0` is the first public pre-release — built and tested only on the Retroid Pocket Duo Lite (`SM6125`)** (not the standard Retroid Pocket Duo `Q-7790`). Android stays completely untouched via `openABL` microSD boot; the core OS is daily-drivable, while the 9 DuoStack apps are in active alpha development with bugs being fixed one by one.

1. **Flash the microSD image:** Download `duolinux-v0.1.0-duol-sd.img.xz` from the [**`v0.1.0` Release**](docs/releases/v0.1.0.md) and flash it to a 16 GB+ microSD card following the step-by-step [**Install Guide**](docs/INSTALL.md) (includes one-time `openABL` backup & setup).
2. **Boot into DuoLinux:** Power off, hold **Volume Down** while powering on, choose **Linux → SD Card**, and press **Start**.
3. **Sign in & connect:** Log in with user **`duo`** / password **`duo`** (change it right away with `passwd`), then open **DuoSetup** or **DuoLite Control** to connect your Wi-Fi and apps.
4. **Update or build from source:** Pull the latest post-`v0.1.0` DuoStack apps and OS improvements anytime — see the [**Build Guide**](docs/BUILD.md) and [**DuoStack Build & Deploy**](duostack/README.md#cross-building-on-an-x86_64-host-recommended).

---

## 📚 Go Deeper

All hardware architecture, kernel patches, A/B benchmarks, and developer guides live in dedicated docs:

- **DuoStack Architecture & App Guides:** [DuoStack Overview & Build Guide](duostack/README.md) · [UI Design Language](duostack/shared/UI_LANGUAGE.md) · Individual guides for [DuoFin](duostack/src/README.md), [DuoTube](duostack/apps/duotube/README.md), [DuoBooks](duostack/apps/duobooks/README.md), [DuoManga](duostack/apps/duomanga/README.md), [DuoRead](duostack/apps/duoread/README.md), [DuoSpot](duostack/apps/duospot/README.md), [DuoRetroid](duostack/apps/duoretroid/README.md), [DuoSteam](duostack/apps/duosteam/README.md), and [DuoSetup](duostack/apps/duosetup/README.md)
- **Hardware Support & Optimization:** [**Verified Game Compatibility Matrix**](docs/GAME_COMPATIBILITY.md) · [**9-Console Real-Gameplay Emulator Matrix**](docs/benchmarks/emulator_9console_optimization_matrix.md) · [**Global Performance Lab & 44-Idea Manifesto**](docs/GLOBAL_PERFORMANCE_LAB.md) · [**6-Stage SM6125 CPU Architecture Lab**](docs/CPU_ARCHITECTURE_OPTIMIZATION_LAB.md) · [**SM6125 LPDDR4X DRAM BW Matrix**](docs/benchmarks/sm6125_dram_bw_optimization_matrix.md) · [**Unity Single-Core & FEX-2612 Optimization Matrix**](docs/benchmarks/unity_singlecore_optimization_matrix.md) · [**3-Tier Gaming Architecture Philosophy**](docs/ARCHITECTURE_PHILOSOPHY.md) · [Documentation Index](docs/README.md) · [Hardware Map](docs/HARDWARE.md) · [Performance & Power](docs/PERFORMANCE.md) · [Plasma 6 & Input](docs/PLASMA.md) · [Kernel Port](docs/KERNEL.md) · [Game Streaming](docs/GAMING.md) · [Hardware A/B Benchmarks](docs/benchmarks/README.md)
- **Ongoing Work, Roadmap & Governance:** [Engineering Milestones & Roadmap](docs/MILESTONES.md) · [Subsystem State Ledger](docs/STATE.md) · [Full Changelog](CHANGELOG.md) · [Help Wanted](docs/HELP-WANTED.md) · [Contributing & PR Policy](CONTRIBUTING.md) · [Security Policy](SECURITY.md)
- **Install, Build, eMMC & Rescue Guides:** [Install Guide](docs/INSTALL.md) · [Image Build Guide](docs/BUILD.md) · [eMMC Dual-Boot Migration](docs/EMMC.md) · [Boot Chain & openABL](docs/BOOT.md) · [v0.1.0 Release Notes](docs/releases/v0.1.0.md)

---

## 📄 Licence

Project code, DuoStack apps, daemons, tooling, and documentation are licensed under **GPLv3** ([`LICENSE`](LICENSE); pre-2026-11-09 commits remain MIT). Kernel patches under [`kernel/patches/`](kernel/patches/) are **GPL-2.0**. Upstream firmware, openABL, console BIOS files, and third-party binaries keep their own licences and are not redistributed here.
