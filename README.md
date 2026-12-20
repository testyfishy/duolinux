<div align="center">

<img src="docs/assets/hero-banner.jpg" alt="DuoLinux — Debian 13 and KDE Plasma 6 for the Retroid Pocket Duo Lite" width="100%" />

# DuoLinux

### A fast, daily-drivable Linux OS & 9-app dual-screen suite for the **Retroid Pocket Duo Lite**

[![Debian 13 trixie](https://img.shields.io/badge/Debian-13%20trixie%20arm64-A81D33?style=flat-square&logo=debian&logoColor=white)](docs/BUILD.md)
[![KDE Plasma 6](https://img.shields.io/badge/KDE%20Plasma-6%20Wayland-1D99F3?style=flat-square&logo=kdeplasma&logoColor=white)](docs/PLASMA.md)
[![Hardware Verified](https://img.shields.io/badge/Health%20Gate-23%2F23%20PASS-00C853?style=flat-square)](toolkit/duo-health-check.sh)
[![Global Persistence](https://img.shields.io/badge/2x%20Reboot%20Persistence-52%2F52%20PASS-00C853?style=flat-square)](toolkit/verify-global-persistence.sh)
[![License: GPLv3](https://img.shields.io/badge/License-GPLv3-blue?style=flat-square)](LICENSE)

[Why DuoLinux](#-built-for-two-screens) · [DuoStack Apps](#-duostack--9-native-dual-screen-apps) · [Performance & Wins](#-performance--biggest-wins) · [Game Matrix](docs/GAME_COMPATIBILITY.md) · [Gaming Philosophy](docs/ARCHITECTURE_PHILOSOPHY.md) · [Handheld Polish](#-handheld-polish) · [Quick Start](#-quick-start) · [Go Deeper](#-go-deeper) · [Policy & Issues](CONTRIBUTING.md)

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
  <img src="docs/assets/showcase-desktop-and-osk.png" alt="DuoLinux dual-screen Plasma desktop, rearrangeable bottom touch app grid, top-screen keyboard docking, and custom on-screen keyboard" width="100%" />
  <p><em>Clean top desktop paired with a rearrangeable bottom touch app grid (expanded to all 9 DuoStack apps), automatic top-screen typing dock, and custom haptic on-screen keyboard.</em></p>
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
| **DuoFin** | Stream movies, TV shows, and music from **Jellyfin** with zero-copy Venus `1080p60` hardware video (`duo-venus-env`), Skip Intro, synced lyrics, and Instant Mix radio. | Jellyfin · `mpv` · FFmpeg Venus | [DuoFin Guide](duostack/src/README.md) |
| **DuoTube** | Watch **YouTube** and listen to **YouTube Music** with zero-copy Venus `1080p60` decode, SponsorBlock auto-skip, chapters, local subscriptions, and background audio. | `yt-dlp` · Piped / Invidious · SponsorBlock · `mpv` | [DuoTube Guide](duostack/apps/duotube/README.md) |
| **DuoBooks** | Listen to your **Audiobookshelf** library with offline downloads, chapter lists, bookmarks, sleep timer, and lid-closed playback. | Audiobookshelf · `mpv` | [DuoBooks Guide](duostack/apps/duobooks/README.md) |
| **DuoManga** | Read manga and comics from **Kavita**, **Suwayomi**, or extensions with auto-crop, Guided Panel Flow, and a live 2.5× bottom-screen loupe. | Kavita · Suwayomi (Tachiyomi) · Mangayomi plugins | [DuoManga Guide](duostack/apps/duomanga/README.md) |
| **DuoRead** | Read **Calibre-Web**, **LNReader** web novels, and **EPUBs** with instant chapter opening, full-book search, character memory, and a flickable trackpad. | Calibre-Web · LNReader plugins | [DuoRead Guide](duostack/apps/duoread/README.md) |
| **DuoSpot** | Control **Spotify Connect** devices, browse playlists and Liked Songs, manage your queue, and listen with the screen dimmed or lid closed. | Spotify Connect · `librespot` · `mpv` | [DuoSpot Guide](duostack/apps/duospot/README.md) |
| **DuoRetroid** | Play **19 consoles & handhelds** (NES through PS2, GameCube, Wii, 3DS, PSP, and PS Vita) plus **Native ARM64 Recompiled Ports** ([*NFS: Underground 2*](duostack/apps/duoretroid/README.md#recompiled-games) + N64 Recomp sheets & `recomp.fyi`) with RomM cloud browsing, native RetroArch WebDAV sync, and dual-screen DS/3DS play. | RomM 5.4.1/5.5.2 · Recompiled Ports · ARMSX2 3.0.3 · Dolphin 2609 · Azahar · Vita3K · PPSSPP v2.0 · RetroArch 1.22.2 | [DuoRetroid Guide](duostack/apps/duoretroid/README.md) · [Recompiled Games](duostack/apps/duoretroid/README.md#recompiled-games) |
| **DuoSteam** | Sign into **Steam** via QR code to download and play Windows & indie games with automatic Steam Cloud Sync, **16 native ARM64 engines** (`0%` x86 overhead: HashLink 2.0, UZDoom 5.0.3, OpenMW 0.51), Wine + FEX-2612.1 / Box64 / DXVK / vkd3d-proton v3.2, a ToS-clean official **`Steam.exe`** DRM runtime, and a bottom-screen trackpad & macro deck. | Steam · Official `Steam.exe` · 16 Native Engines · Wine / FEX-2612.1 / Box64 · DXVK 2.7.1 · vkd3d-proton v3.2 | [DuoSteam Guide](duostack/apps/duosteam/README.md) · [DRM Matrix](docs/benchmarks/unified_steam_real_drm_matrix.md) |
| **DuoSetup** | Connect your self-hosted servers, sign in once, and toggle which DuoStack apps appear on your launcher from one unified dashboard. | DuoStack clients · [OpenMobileGuac](https://github.com/testyfishy/OpenMobileGuac) | [DuoSetup Guide](duostack/apps/duosetup/README.md) |

<div align="center">
  <img src="docs/assets/showcase-duostack-suite.png" alt="DuoStack media and reader suite showcase (DuoTube, DuoBooks, DuoManga, DuoRead, DuoSpot, and DuoSetup — joined by DuoRetroid and DuoSteam in the 9-app suite)" width="100%" />
  <p><em>One cohesive Midnight Slate / Soft Dark interface across the core media & reader apps (above) plus flagship gaming apps <strong>DuoRetroid</strong> and <strong>DuoSteam</strong> — see <a href="duostack/README.md"><strong>DuoStack Architecture</strong></a>.</em></p>
</div>

---

## ⚡ Performance & Biggest Wins

Every number below was measured in **real active gameplay or live hardware workloads** on the **Retroid Pocket Duo Lite (`SM6125` · 4× Cortex-A73 + 4× Cortex-A53 · Adreno 610 · 5.3 GiB RAM)** with `0` GPU/SMMU faults and `0` PipeWire xruns. **Balanced Mode** (`PWM ≤ 80` quiet cap) hits `99–100%` of silicon peak on GPU-bound and VSync-locked titles while running `14–61 PWM` quieter; **Max Performance** (`2016/950 MHz`, unlocked fan) unlocks extra multi-core CPU headroom.

<div align="center">
  <img src="docs/assets/performance_progression.png" alt="DuoLinux shared-timeline performance progression from initial Mesa 25.0.7 baseline (M0) through Wave 9 Full-Stack Frontier (3DMark 18,612 Max / 20,590 Gfx / 18,406 Bal / 14,046 Phys, 13.5s cold boot, Mesa 26.3.2-w9-pgo, Kernel 7.3.9, Azahar FP16 TEV) on SM6125" width="100%" />
  <p><em>15-milestone hardware progression from <code>M0</code> (Mesa 25.0.7) through <code>Wave 9 — Full-Stack Frontier</code> (<code>3DMark 18,612</code> Max ★ / <code>20,590</code> Gfx ★ / <code>18,406</code> Bal ★ / <code>14,046</code> Phys ★, <code>13.54 s</code> cold boot, <code>Mesa 26.3.2-w9-pgo</code>, <code>Kernel 7.3.9</code>, <code>Azahar 09</code> FP16 TEV) — generated via <a href="toolkit/bench/generate-perf-charts.py"><code>generate-perf-charts.py</code></a>.</em></p>
</div>

<div align="center">
  <img src="docs/assets/system_workload_overview.png" alt="DuoLinux SM6125 physical silicon utilization and matched Balanced vs. Max Performance real in-game gameplay, emulation, and 1080p60 Venus DRM-PRIME video frame rates" width="100%" />
  <p><em>SM6125 physical silicon utilization (<code>60.51</code> FP32 / <code>115.47</code> FP16 GFLOPS) and real-world frame rates across Steam, NFSU2 Recompiled, 9-console emulators, and <code>1080p60</code> Venus DRM-PRIME video.</em></p>
</div>

### Biggest Wins — Balanced (`PWM ≤ 80`) vs. Max Performance

| Highlight / Workload | Balanced (`PWM ≤ 80`) | **Max Performance** | Biggest Win |
|---|---|---|---|
| **`3DMark Ice Storm` (`720p` DX11)** | **`18,406` ★ ALL-TIME BAL RECORD** *(**Gfx `20,307` ★** · `GT2 93.28 ★` · `Phys 13,864–13,940`; `14,095` solo, `PWM 79`)* | **`18,612` ★ ALL-TIME SM6125 RECORD** *(**Gfx `20,590` ★** · `GT2 94.54 ★` · **Phys `14,046` ★** full-suite, W9 `18,487`)* | **Shatters `18,400` Quiet Bal & `18,600` Max (`+112.6%` vs M0) · `99.56%` Bal/Max parity** |
| **CPU, DRAM, Lean `K1` Kernel `7.3.9` & `13.5 s` Cold Boot** | `duobench` Bal **`699.70 ms` ★** (`FEX main + 0013` `W7=2`: **`x86 -7.9% / -14.4% int`**) · **Cold Boot `13.54 s` (`8.98 s` Desktop!)** | `duobench` **`670.89 ms` ★** · **`Box64` PGO `641.81 ms` ★** · **`13.30 GB/s`** 4M `DC ZVA` | **Kernel `7.3.9` (`2.19 s` kernel · `4.37×` faster cold boot, `52/52` PASS)** · **9-Axis IMU** |
| **Power, Battery Life & 15-Min Heat-Soak (`23.31 Wh`)** | Idle **`1.27 W` (`~18.3 h`)** 1-scr / **`2.49 W` (`~9.4 h`)** 2-scr (`-22%` matched BL) · **15-min 3D Soak `5.18 W` (`~4.5 h`, `PWM 52–57`)** | 3D **`5.74–5.92 W` (`~3.9–4.1 h`, `PWM 90–94`)** · GC `1.5×` **`6.65 W` (`~3.5 h`)** vs **`5.80 W` (`~4.0 h`)** Bal | **`99.78%` FPS retention over 15-min soak (0 throttling)** · **Opt-in `DP-1` companion dim** ([Chart](docs/assets/power_thermal_profile.png)) |
| **Adreno 610 GPU (`950 MHz`, Mesa `26.3.2-w9-pgo` + `vkd3d v3.2`)** | **`60.51 GFLOPS`** FP32 (`99.5%`) · **`115.47 GFLOPS`** FP16 · `vkd3d` **`4,326 MB/s`** · **`20,307` Bal Gfx ★** | `950 MHz` lock · **`Mesa 26.3.2-w9-pgo` `0012` (fresh Clang-21 IR PGO + `early_preamble` + `QUARTER` CCU + `BW-15` + `FP16_SAM=2`: `20,590` Gfx ★)** | **Closes Turnip/DXVK gap (`+8.7%` GT2, `0` faults, pixel-identical) · `vkd3d` `8.1–12.3×`** |
| **Steam Tier 1 & Official `Steam.exe` DRM** | *Brotato* **`62.46`**, *Slay* **`60.78`**, *CrossCode* **`59.61`**, *FFVI* Narshe **`54.22 / 51.12`** (`SD 1.09`, `PWM 43`), *SA2* (`.bind`) **`59.85`**, *Mega Man LC* (`.bind`) **`60.15`**, *Phoenix Wright* (`.bind`) **`59.64`**, *STEINS;GATE* (`.bind`) **`60.95`**, *FF VII* (`.bind`) **`30.37`**, *Symphonia* (VMProtect) **`30.0` / `21.66`**, *Ys Origin* **`59.81`** | *Brotato* **`57.94`**, *Slay* **`58.84`**, *CrossCode* **`59.62`**, *FFVI* **`54.93 ★ / 53.81 ★`** (`W7=2` `+15.7%` 1%L, `56.57` walk med), *SA2* **`59.81`**, *Mega Man LC* **`59.95`**, *Phoenix Wright* **`59.64`**, *FF VII* **`30.38`**, *Symphonia* **`30.0` / `24.02`** | **🟢 Locked 30/60 (`5/5` `.bind` ALL Locked + VMProtect Playable!)** · *FFVI* **`W7=2` Stand `54.93` ★ & `-12%` Walk SD** |
| **Recompiled PC Port (*NFS: Underground 2*)** | `--cap30` **🟢 `29.67`** (`SD 0.141 ms`) · `--cap60` **`48.71`** Grid / **`47.31`** Open | `--cap30` **🟢 `29.85`** · `--cap60` **`44.04`** Grid / **`40.49`** Open | **`+61%`** grid FPS via `libduo_sched.so` v2 · locked `30 FPS` daily driver |
| **GameCube (`Dolphin 2609-374` PGO+`ext-tsp` + FP16 TEV)** | *Twilight Princess* **`2×` HD 🟢 `29.70`** · *Wind Waker* **`1.5×` 🟢 `29.89`** (`2×` `26.01`, uncap **`51.18`**) | *Twilight Princess* **`2×` HD 🟢 `29.73`** · *Wind Waker* **`1.5×` 🟢 `29.89`** (`2×` `25.93`, uncap `50.71`) | **Wave 7 `ext-tsp` + 8-core `v3.0.1` (`+7.5..12.2%` uncap, `21` bg threads → A53)** |
| **Wii (`Dolphin` PGO+`ext-tsp` `1×` QSEED3+RCAS)** | *Fire Emblem: Radiant Dawn* **🟢 `59.85`** (`PWM 61`, uncap **`-18.3%` SD**) | *Fire Emblem: Radiant Dawn* **🟢 `59.75`** (`1% 49.30`, `PWM 89`) | **🟢 Locked 60 FPS** · **`-29%`** GPU saved · **`-18.3%` SD** (`ext-tsp`) |
| **PS2 (`ARMSX2 3.0.4` IR PGO + `ext-tsp` + `DS-as-RT`)** | *Dark Cloud* `1×` **🟢 `59.78`**, **`1.5×` HD `49.80`** (`57.51` PerfLog), `2×` `46.29` · *Dirge* `1×` **🟡 `42.25` ★** | *Dark Cloud* `1×` **🟢 `59.70`**, **`1.5×` HD `50.58`**, `2×` `46.37` · *Dirge* **🟡 `40.59`** (`43.19 med`, W4) | **ARMSX2 `3.0.4` IR PGO + `ext-tsp` + `Mesa W6 SP=2`: *Dirge* `42.25 FPS` ★ all-time record!** |
| **3DS Dual-Screen (`Azahar 219d743+06..09` PGO + Native FP16 TEV)** | *Bravely Default* **`2×` HD 🟢 `59.81`** (**`-36.5%` SD**) · *RE Rev* `1×` **🟢 `32.20`** · **`2×` 3D Deck `-14.8..16%` p99 / `+37%` throughput!** | *Bravely Default* **`2×` HD 🟢 `59.50–59.85`** (**`+29%` 1%L / `-61%` SD**) · *RE Rev* `1×` **🟢 `34.27`** | **Wave 9 `09` FP16 PICA200 TEV (`DUO_AZAHAR_FP16_TEV=2`, pixel-identical)** + `v3.0.1` (`0.00%` KWin) |
| **PSP `4×` (`PPSSPP v2.0.1` PGO) / Vita `2×` / PS1 `4×` (`RA 1.22.2`) / NDS / SNES / GBA** | *Project Diva* `4×` **`29.88`** (`-3.4%` CPU PGO) · *Vita3K* `2×` **`60.00`** · *Vagrant Story* `4×` **`59.80`** · *DQ IX* **`59.80`** · *Chrono* **`59.94`** · *Golden Sun* **`60.07`** | *Diva* **`29.88`** · *Vita3K* **`60.00`** *(SD `-47%`)* · *Vagrant Story* **`59.80`** · *DQ IX* **`59.80`** | **🟢 Locked** across all 6 · **`RetroArch 1.22.2` `-73%` CPU + RomM WebDAV** · `PPSSPP v2.0.1` PGO+`ext-tsp` |
| **`1080p60` Venus Video, Zero-Clip Audio & System Health** | **`duo-venus-env` `1080p60` H.264/HEVC/VP9 `60.0 FPS` @ `29%` CPU** · **Unity Q6ASM + C DSP (`2.5 kHz` THD `1,708% → 3.4%` @ 70%)** · **`InputPlumber v0.86.1`** | Identical hardware video & zero-clipping DSP (`0` PipeWire xruns, `0` Venus/ADSP/SMMU faults, `13G` free) | **DPU `0.00 IRQ/s`** · **`13.5 s` cold boot** · **`23/23`** Health & **`52/52`** Persistence PASS |

**Full 59-Title / 73-Run Compatibility Matrix** (`38` 🟢 Locked · `3` 🔵 Near-Locked · `11` 🟡 Playable · `12` 🔴 Partial · `9` ⚫ Unplayable; `28` matched Balanced vs. Max pairs): [**`docs/GAME_COMPATIBILITY.md`**](docs/GAME_COMPATIBILITY.md) · [**Submit a Game Report & Logs**](https://github.com/testyfishy/duolinux/issues/new?template=game_report.yml) ([Offline Portal](docs/community/submit-game.html)) · [**CSV**](docs/benchmarks/game_compatibility_dataset.csv) · [**JSON**](docs/benchmarks/game_compatibility_dataset.json) · [**Wave 9 Frontier**](docs/benchmarks/wave9_fullstack_frontier_matrix.md) · [**Wave 8 GPU Gap**](docs/benchmarks/wave8_adreno610_gpu_gap_closure_matrix.md) · [**Performance Scorecard**](docs/PERFORMANCE.md)

> [!NOTE]
> **Spectre v2 / v4 Security Opt-In:** DuoLinux's default handheld boot entry enables `nospectre_v2 ssbd=force-off` to eliminate Cortex-A73's `28.8 µs` EL3 trap (`211×` faster syscalls, `+35.5%` gaming Physics). If you browse untrusted websites and want full EL3 hardening, run **`toolkit/kernel/toggle-spectre-v2.sh --on`** or boot the untouched **`duolinux-hardened.conf`** entry.

---

## 🎮 Handheld Polish

- **DuoLite Control:** One instant-launch hub for screen brightness, controller profiles, whisper-quiet balanced fan curves, haptics, voice dictation, and the 80% battery charge cap.
- **One-Button Window & Screen Shortcuts:** Tap **Select** to minimize or restore both screens together, hold **Select (2 s)** to close an app, or hold **Start (3 s)** to turn the bottom screen off cleanly with an animated countdown ring.
- **Quiet & Battery-Friendly:** Silent fan at idle, automatic lid sleep with background audio/download support, and verified 23/23 system health checks out of the box.
- **Ultra-Low-Resource Syncthing Sync (`toolkit/setup-syncthing.sh`):** Syncs `DuoLibrary/Games/{ROMs,BIOS,Saves}` over LAN/Tailscale/USB-C (`:8384`), isolated to Cortex-A53 (`13.6 MiB` PSS, `0.000%` idle CPU) and auto-paused on Game Mode entry.

<div align="center">
  <img src="docs/assets/showcase-system-polish.png" alt="DuoLite Control settings hub and animated Wayland hold countdown rings" width="100%" />
  <p><em><strong>DuoLite Control</strong> settings hub alongside animated countdown rings for closing apps and toggling the bottom screen.</em></p>
</div>

---

## 🚀 Quick Start

> [!NOTE]
> **`v0.2.0` is built and tested exclusively on the Retroid Pocket Duo Lite (`SM6125`)** (not the standard Retroid Pocket Duo `Q-7790`). Android stays completely untouched via `openABL` microSD boot; the core OS and gaming pipelines are daily-drivable, while the 9 DuoStack apps continue to mature iteratively.

1. **Flash the microSD image:** Download and reassemble `duolinux-v0.2.0-duol-sd.img.xz` (`.partaa` + `.partab`) from the [**`v0.2.0` Release**](docs/releases/v0.2.0.md) and flash it to a 32 GB+ microSD card (`16 GB` minimum) following the step-by-step [**Install Guide**](docs/INSTALL.md) (includes one-time `openABL` backup & setup).
2. **Boot into DuoLinux:** Power off, hold **Volume Down** while powering on, choose **Linux → SD Card**, and press **Start**.
3. **Sign in & connect:** Log in with user **`duo`** / password **`duo`** (change it right away with `passwd`), then open **DuoSetup** or **DuoLite Control** to connect your Wi-Fi and apps.
4. **Update or build from source:** Pull the latest post-`v0.2.0` DuoStack apps and OS improvements anytime — see the [**Build Guide**](docs/BUILD.md) and [**DuoStack Build & Deploy**](duostack/README.md#cross-building-on-an-x86_64-host-recommended).

---

## 📚 Go Deeper

All hardware architecture, kernel patches, A/B benchmarks, and developer guides live in dedicated docs:

- **DuoStack Apps & UI:** [DuoStack Overview & Build Guide](duostack/README.md) · [UI Design Language](duostack/shared/UI_LANGUAGE.md) · [DuoFin](duostack/src/README.md) · [DuoTube](duostack/apps/duotube/README.md) · [DuoBooks](duostack/apps/duobooks/README.md) · [DuoManga](duostack/apps/duomanga/README.md) · [DuoRead](duostack/apps/duoread/README.md) · [DuoSpot](duostack/apps/duospot/README.md) · [DuoRetroid](duostack/apps/duoretroid/README.md) · [DuoSteam](duostack/apps/duosteam/README.md) · [DuoSetup](duostack/apps/duosetup/README.md)
- **Compatibility, Benchmarks & Engineering Labs:** [**Game Compatibility Matrix**](docs/GAME_COMPATIBILITY.md) · [**Performance Scorecard**](docs/PERFORMANCE.md) · [**Hardware A/B Benchmarks (`docs/benchmarks/`)**](docs/benchmarks/README.md) · [**Steam DRM Matrix**](docs/benchmarks/unified_steam_real_drm_matrix.md) · [**3-Tier Gaming Philosophy**](docs/ARCHITECTURE_PHILOSOPHY.md) · [**Global Performance Lab**](docs/GLOBAL_PERFORMANCE_LAB.md) · [**CPU Architecture Lab**](docs/CPU_ARCHITECTURE_OPTIMIZATION_LAB.md)
- **OS, Hardware & Docs Index:** [Documentation Index](docs/README.md) · [Hardware Map](docs/HARDWARE.md) · [Plasma 6 & Input](docs/PLASMA.md) · [Kernel Port](docs/KERNEL.md) · [Game Streaming](docs/GAMING.md)
- **Roadmap, Install & Governance:** [Install Guide](docs/INSTALL.md) · [Image Build Guide](docs/BUILD.md) · [eMMC Dual-Boot](docs/EMMC.md) · [Boot Chain & openABL](docs/BOOT.md) · [**v0.2.0 Release**](docs/releases/v0.2.0.md) ([v0.3.0 staged](docs/releases/v0.3.0.md) · [v0.1.0](docs/releases/v0.1.0.md)) · [Milestones](docs/MILESTONES.md) · [State Ledger](docs/STATE.md) · [Changelog](CHANGELOG.md) · [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md)

---

## 📄 Licence

Project code, DuoStack apps, daemons, tooling, and documentation are licensed under **GPLv3** ([`LICENSE`](LICENSE); pre-2026-11-09 commits remain MIT). Kernel patches under [`kernel/patches/`](kernel/patches/) are **GPL-2.0**. Upstream firmware, openABL, console BIOS files, and third-party binaries keep their own licences and are not redistributed here.
