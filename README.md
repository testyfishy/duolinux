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
| **DuoRetroid** | Play **19 consoles & handhelds** (NES through PS2, GameCube, Wii, 3DS, PSP, and PS Vita) plus **Native ARM64 Recompiled Ports** ([*NFS: Underground 2*](duostack/apps/duoretroid/README.md#recompiled-games) + N64 Recomp sheets & `recomp.fyi`) with RomM cloud browsing, native RetroArch WebDAV sync, dual-screen DS/3DS play, and live **PS2 `DP-1` GamePanels** telemetry. | RomM 5.4.1/5.5.2 · Recompiled Ports · ARMSX2 3.1 + `DP-1` GamePanels · Dolphin 2612 · Azahar · Vita3K · PPSSPP v2.0.2 · RetroArch 1.22.2 | [DuoRetroid Guide](duostack/apps/duoretroid/README.md) · [Recompiled Games](duostack/apps/duoretroid/README.md#recompiled-games) |
| **DuoSteam** | Sign into **Steam** via QR code to download and play Windows & indie games with automatic Steam Cloud Sync, live per-game **Controls** remapper, **16 native ARM64 engines** (`0%` x86 overhead: HashLink 2.0, UZDoom 5.0.3, OpenMW 0.52.0, DevilutionX 1.5.6), Wine 11.16 (+ opt-in `12.0-rc3`) + FEX-2612.1 / Box64 v0.4.6 / **DXVK 3.2.1** / vkd3d-proton v3.2, a ToS-clean official **`Steam.exe`** DRM runtime, and a bottom-screen trackpad & macro deck. | Steam · Official `Steam.exe` · 16 Native Engines · Wine 11.16 / opt-in `12.0-rc3` · FEX-2612.1 / Box64 v0.4.6 · **DXVK 3.2.1** · vkd3d-proton v3.2 | [DuoSteam Guide](duostack/apps/duosteam/README.md) · [DRM Matrix](docs/benchmarks/unified_steam_real_drm_matrix.md) |
| **DuoSetup** | Connect your self-hosted servers, sign in once, and toggle which DuoStack apps appear on your launcher from one unified dashboard. | DuoStack clients · [OpenMobileGuac](https://github.com/testyfishy/OpenMobileGuac) | [DuoSetup Guide](duostack/apps/duosetup/README.md) |

<div align="center">
  <img src="docs/assets/showcase-duostack-suite.png" alt="DuoStack media and reader suite showcase (DuoTube, DuoBooks, DuoManga, DuoRead, DuoSpot, and DuoSetup — joined by DuoRetroid and DuoSteam in the 9-app suite)" width="100%" />
  <p><em>One cohesive Midnight Slate / Soft Dark interface across the core media & reader apps (above) plus flagship gaming apps <strong>DuoRetroid</strong> and <strong>DuoSteam</strong> — see <a href="duostack/README.md"><strong>DuoStack Architecture</strong></a>.</em></p>
</div>

---

## ⚡ Performance & Biggest Wins

Every number below was measured in **real active gameplay or live hardware workloads** on the **Retroid Pocket Duo Lite (`SM6125` · 4× Cortex-A73 + 4× Cortex-A53 · Adreno 610 · 5.3 GiB RAM)** with `0` GPU/SMMU faults and `0` PipeWire xruns. **Balanced Mode** (`PWM ≤ 80` quiet cap) hits `99–100%` of silicon peak on GPU-bound and VSync-locked titles while running `14–61 PWM` quieter; **Max Performance** (`2016/950 MHz`, unlocked fan) unlocks extra multi-core CPU headroom.

<div align="center">
  <img src="docs/assets/performance_progression.png" alt="DuoLinux shared-timeline performance progression from initial Mesa 25.0.7 baseline (M0) through Wave 10 WSI 0013 5-Buffer Direct Scanout (3DMark 19,404 Bal / 21,873 Gfx / 19,204 Max / 13,910 Phys, 13.5s cold boot, Mesa 26.3.2-w9-pgo 0013, Kernel 7.3.9, Azahar FP16 TEV) on SM6125" width="100%" />
  <p><em>16-milestone hardware progression from <code>M0</code> (Mesa 25.0.7) through <code>Wave 10 — WSI 0013 5-Buffer Direct Scanout &amp; Zero-Spin</code> (<code>3DMark 19,404</code> Bal ★ / <code>21,873</code> Gfx ★ / <code>19,204</code> Max / <code>13,910</code> Phys, <code>13.54 s</code> cold boot, <code>Mesa 26.3.2-w9-pgo 0013</code>, <code>Kernel 7.3.9</code>, <code>Azahar 09</code> FP16 TEV) — generated via <a href="toolkit/bench/generate-perf-charts.py"><code>generate-perf-charts.py</code></a>.</em></p>
</div>

<div align="center">
  <img src="docs/assets/system_workload_overview.png" alt="DuoLinux SM6125 physical silicon utilization and matched Wave 10 Balanced vs. Max Performance real in-game gameplay, emulation, and 1080p60 Venus DRM-PRIME video frame rates" width="100%" />
  <p><em>SM6125 physical silicon utilization (<code>60.51</code> FP32 / <code>115.47</code> FP16 GFLOPS) and Wave 10 real-world frame rates across Steam, NFSU2 Recompiled, 9-console emulators, and <code>1080p60</code> Venus DRM-PRIME video.</em></p>
</div>

### Biggest Wins — Balanced (`PWM ≤ 80`) vs. Max Performance (`v0.5.0` · `2027-01-01`)

| Highlight / Workload | Balanced (`PWM ≤ 80`) | **Max Performance** | Biggest Win |
|---|---|---|---|
| **`3DMark Ice Storm` (`720p` DX11)** | **`19,404` ★ ALL-TIME SM6125 WORLD RECORD** *(**Gfx `21,873` ★** · `GT1 90.94` · `GT2 99.66` / pk **`101.10 ★`** · `Phys 13,910` `44.16 FPS` · `PWM 31%` · `62°C` · `3.5 W` USB)* | **`18,883–19,204`** *(**Gfx `21,116–21,631`** · `GT1 90.05` · `GT2 93.64–98.50` · `Phys 13,782–13,790`, W9 full-suite pk **`14,046 ★`** · `PWM 45–47%`)* | **Shatters `19,400` Overall & `21,800` Gfx (`+121.6%` vs M0 · `+792` vs W8–9 Max) via Mesa `0013` 5-buf direct scanout!** |
| **CPU, DRAM, Lean `K1` Kernel `7.3.11` & Debian 13 Security** | `duobench` Bal **`699.70 ms` ★** (`FEX-2612.1 + 0013` `W7=2`) · **Cold Boot `11.28 s`** · **`trixie-security` + `trixie-updates` (74 CVEs patched)** · **`MADV_PAGEOUT` RAM reclaimer (`+546..641 MiB`)** | `duobench` **`670.89 ms` ★** · **`Box64 v0.4.6` PGO** · **`13.30 GB/s`** 4M `DC ZVA` | **Kernel `7.3.11` (`tainted=0`, `52/52` PASS) + `74` Debian CVEs patched + `197×` faster zram guard** |
| **Power, Battery Life & 15-Min Heat-Soak (`23.31 Wh`)** | Idle **`1.27 W` (`~18.3 h`)** 1-scr / **`2.49 W` (`~9.4 h`)** 2-scr (`-22%` matched BL) · **15-min 3D Soak `5.18 W` (`~4.5 h`, `PWM 52–57`)** · **Idle Steam containment `3.0 W · 0 RPM`** | 3D **`5.74–5.92 W` (`~3.9–4.1 h`, `PWM 90–94`)** · GC `1.5×` **`6.65 W` (`~3.5 h`)** vs **`5.80 W` (`~4.0 h`)** Bal | **`99.78%` FPS retention over 15-min soak (0 throttling)** · **Game-Mode zram guard + opt-in `DP-1` dim** ([Chart](docs/assets/power_thermal_profile.png)) |
| **Adreno 610 GPU (`950 MHz`, Mesa `26.3.3-pgo 0015` + `vkd3d v3.2`)** | **`60.51 GFLOPS`** FP32 (`99.5%`) · **`115.47 GFLOPS`** FP16 · `vkd3d` **`4,326 MB/s`** · **`21,873` Bal Gfx ★** · **Post-SSA NIR `FP16_FS=3` + `VS=1` (`-10.7%` GPU, zero black eyes)** | `950 MHz` lock · **`Mesa 26.3.3-pgo 0001..0015` (Clang-21 ThinLTO + PGO Turnip + 5-buf Vulkan & EGL `A6XX_2D` pre-rotate + NIR FP16 FS/VS)** | **Mesa `26.3.3` + `0015` (`+7.0%` PPSSPP 1% low, `-10.7%` Miku GPU, Vulkan `1.4.363`) · `0` faults** |
| **SM6125 Unified Gaming Pipeline (Zero-CEF Steam + DXVK `3.2.1` `0001..0009`)** | **Zero-CEF `Steam.exe`**: `18.4–19.8 s` boot (`-41%`), **`-3.29 GiB` (`-73.4%`) idle mem**, `flock` warm-pool (`-72.6%`) · **DXVK `3.2.1`**: `dxbc-spirv` DRS + `POST_HDR=0.25` (**`-20.7%` D3D11 init**, **`+3.4%` D3D9**, **`+5.2%` *FFVI* Max**, *Weekender Girl* **`2.45×` faster GPU**, **`39.78 avg / 40.00 med / 0` hitches**) | *Weekender Girl* Max **`46.01 avg / 46.43 med / 0` hitches** · **`DXVK 3.2.1` `0001..0009`** (Adreno 610 `storageBuffer8BitAccess` unlock) + opt-in **Wine `12.0-rc3`** (`+8.0%` / `-95 ms` p99 on Unity 2019.4) + `960/48000` Q6DSP audio + live per-game **Controls** remapper | **All 4 pillars + `v0.5.0` DXVK `3.2.1` + opt-in Wine `12.0-rc3` verified ([v0.5.0 Four Pillars A/B](docs/benchmarks/v0.5.0_four_pillars_ab_2027_01_01.md) · [Wave 14 Profile](docs/benchmarks/weekender_girl_60fps_pipeline_profile.md))** |
| **Steam Tier 1 & Official `Steam.exe` DRM (`Waves 10–13`)** | *Brotato* **`61.01`** (`59.32` 1%L), *Slay* **`60.05`**, *CrossCode* **`59.88`**, *FFVI* Narshe **`58.67 / 59.75 med` ★** (`PWM 12%`), ***Hatsune Miku* (Denuvo, ALL `251/251` songs tested!) `47.95` catalog med (`79.7%` `>=40 FPS`, `249/251` zero xruns; `40 FPS Tear-Free` `40.00 / SD 0.01–0.09 ms` ★; *Far Away* `55.25–57.60`)**, *SA2* (`.bind`) **`59.85`**, *Mega Man LC* (`.bind`) **`60.15`**, *Phoenix Wright* (`.bind`) **`59.64`**, *STEINS;GATE* **`60.95`**, *FF VII* **`30.37`**, *Symphonia* **`30.0 / 21.66`** | *Brotato* **`60.19`** (`58.59` 1%L), *Slay* **`65.24 / 60.21`**, *CrossCode* **`59.88`**, *FFVI* **`58.86 / 59.61 med` ★** (`PWM 24%`), ***Hatsune Miku* (Denuvo) *Far Away* `54.81–59.70 / 59.91 med` ★, *Marginal* `52.14 med`, *Cantarella* `49.95 med`, *Tell Your World* `43.37 med`**, *SA2* **`59.81`**, *Mega Man LC* **`59.95`**, *Phoenix Wright* **`59.64`**, *FF VII* **`30.38`**, *Symphonia* **`30.0 / 24.02`** | **🟢 First Denuvo title at `60 FPS` / atomic Tear-Free `40 FPS` (`SD 0.01 ms`) across ALL `251/251` songs + `5/5` `.bind` ALL Locked!** |
| **Recompiled PC Port (*NFS: Underground 2*, `Wave 11` EGL `0014`)** | `--cap30` **🟢 `29.9`** (`PWM 12%`) · `--cap60` **`51.7` ★** (`KWin 0.49%` **`-93.2%`**, **`-23.5%` total GPU**, `XR24` UBWC `QSEED3`, `3.4 W`) | `--cap30` **🟢 `30.0`** (`PWM 19%`) · `--cap60` **`54.8` ★** (`KWin 0.47%` **`-93.5%`**, `XR24` UBWC `QSEED3`, `PWM 20%`) | **Mesa `0014` EGL `A6XX_2D` direct scanout (`-93.2%` KWin GPU, `-0.3 W` USB, `54.8 FPS` Max ★)** |
| **GameCube (`Dolphin 2612` PGO+`ext-tsp` + FP16 TEV)** | *Twilight Princess* **`2×` HD 🟢 `29.70`** · *Wind Waker* **🟢 `29.90`** (`29.19` 1%L, `0.33 ms` SD, `PWM 15%`) | *Twilight Princess* **`2×` HD 🟢 `29.73`** · *Wind Waker* **`26.62` uncapped (`+10.1%` vs `2609`)** / **🟢 `29.93`** locked | **`Dolphin 2612` (`+10.1%` GC Max, `+4.9..7.2%` Wii 1%L) + 8-core `v3.0.1`** |
| **Wii (`Dolphin 2612` PGO+`ext-tsp` `1×` QSEED3+RCAS)** | *Fire Emblem: Radiant Dawn* **🟢 `59.82`** (**`55.49` 1%L `+4.9%`**, `p99 17.97 ms`, `h50=0`, **`0 RPM`**, `XR24` UBWC) | *Fire Emblem: Radiant Dawn* **🟢 `59.82`** (**`58.25` 1%L `+7.2%`**, **`p99 17.17 ms`**, `h50=0`) | **🟢 Locked 60 FPS @ `0 RPM` Balanced (`Dolphin 2612` `-0.91..1.23 ms` p99, `h50=0`!)** |
| **PS2 (`ARMSX2 3.1` PGO + Native `DP-1` GamePanels)** | *Dark Cloud* `1×` **🟢 `59.78`**, **`1.5×` HD `49.80`** (`57.51` PerfLog), `2×` `46.29` · *Dirge* `1×` **🟡 `42.25` ★** | *Dark Cloud* `1×` **🟢 `59.70`**, **`1.5×` HD `50.58`**, `2×` `46.37` · *Dirge* **🟡 `40.59`** (`43.19 med`, W4) | **ARMSX2 `3.1` + native `duo-ps2-panel` `DP-1` GamePanels (`0.0%` A73 / `0.0%` GPU overhead via lock-free SHM on A53 `0-3`)** |
| **3DS Dual-Screen (`Azahar 219d743+09` PGO + Native FP16 TEV)** | *Bravely Default* **`2×` HD 🟢 `59.81`** · *RE Rev* **`2×` HD `60.14 / 59.73 med` ★** (`14.2%` GPU, `PWM 10%`) | *Bravely Default* **`2×` HD 🟢 `59.50–59.85`** · *RE Rev* **`2×` HD `80.83 / 54.87` 1%L ★** (`16.9%` GPU, `PWM 16%`) | **Wave 9–10 `09` FP16 PICA200 TEV (`DUO_AZAHAR_FP16_TEV=2`, pixel-identical)** + `0.00%` KWin |
| **PSP `4×` (`PPSSPP v2.0.2`) / Vita `2×` / PS1 `4×` (`RA 1.22.2`) / NDS / SNES / GBA** | *Project Diva* `4×` **`29.90`** (`28.89` 1%L, `p99 34.61 ms`, `h50=0`) · *Vita3K* `2×` **`60.00`** · *Vagrant Story* `4×` **`59.96`** (`0%` KWin) · *DQ IX* **`59.80`** · *Chrono* **`59.94`** · *Golden Sun* **`60.07`** | *Diva* `4×` **`29.91`** (**`29.31` 1%L**, `p99 34.12 ms`, `h50=0`) · *Vita3K* **`60.00`** · *Vagrant Story* `4×` **`59.87`** (**`59.86` 1%L, `0.00 ms` SD ★**) · *DQ IX* **`59.80`** | **🟢 Bit-locked across all 6 (`+6–7%` PSP 1%L on Mesa `26.3.3` + PPSSPP `2.0.2`, `0.00 ms` PS1 SD)** |
| **`1080p60` Venus Video (`FFmpeg 7.1.6`), Zero-Clip Audio & System Health** | **`duo-venus-env` `1080p60` H.264/HEVC/VP9 `60.0 FPS` @ `29%` CPU** · **Unity Q6ASM + C DSP (`2.5 kHz` THD `1,708% → 3.4%` @ 70%)** · **`InputPlumber v0.86.1`** | Identical hardware video & zero-clipping DSP (`0` PipeWire xruns, `0` Venus/ADSP/SMMU faults, `13G` free) | **DPU `0.00 IRQ/s`** · **`11.3 s` cold boot** · **`23/23`** Health & **`52/52`** Persistence PASS |

**Full 59-Title / 73-Run Compatibility Matrix** (`38` 🟢 Locked · `3` 🔵 Near-Locked · `11` 🟡 Playable · `12` 🔴 Partial · `9` ⚫ Unplayable; `28` matched Balanced vs. Max pairs): [**`docs/GAME_COMPATIBILITY.md`**](docs/GAME_COMPATIBILITY.md) · [**Submit a Game Report & Logs**](https://github.com/testyfishy/duolinux/issues/new?template=game_report.yml) ([Offline Portal](docs/community/submit-game.html)) · [**CSV**](docs/benchmarks/game_compatibility_dataset.csv) · [**JSON**](docs/benchmarks/game_compatibility_dataset.json) · [**`v0.5.0` Four-Pillar Major Rewrites A/B**](docs/benchmarks/v0.5.0_four_pillars_ab_2027_01_01.md) · [**2027-01-01 Upstream & Security A/B**](docs/benchmarks/upstream_upgrade_2027_01_01.md) · [**Wave 14 *Weekender Girl* `2.45×` Pipeline**](docs/benchmarks/weekender_girl_60fps_pipeline_profile.md) · [**SM6125 Unified Pipeline A/B**](docs/benchmarks/sm6125_unified_pipeline_ab.md) · [**Wave 13 *Miku* ALL `251/251` Songs & Tear-Free `40 FPS`**](docs/benchmarks/hatsune_miku_all_songs_matrix.md) · [**Performance Scorecard**](docs/PERFORMANCE.md)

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
- **Roadmap, Install & Governance:** [Install Guide](docs/INSTALL.md) · [Image Build Guide](docs/BUILD.md) · [eMMC Dual-Boot](docs/EMMC.md) · [Boot Chain & openABL](docs/BOOT.md) · [**v0.4.0 Release**](docs/releases/v0.4.0.md) ([v0.3.0](docs/releases/v0.3.0.md) · [v0.2.0](docs/releases/v0.2.0.md) · [v0.1.0](docs/releases/v0.1.0.md)) · [Milestones](docs/MILESTONES.md) · [State Ledger](docs/STATE.md) · [Changelog](CHANGELOG.md) · [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md)

---

## 📄 Licence

Project code, DuoStack apps, daemons, tooling, and documentation are licensed under **GPLv3** ([`LICENSE`](LICENSE); pre-2026-11-09 commits remain MIT). Kernel patches under [`kernel/patches/`](kernel/patches/) are **GPL-2.0**. Upstream firmware, openABL, console BIOS files, and third-party binaries keep their own licences and are not redistributed here.
