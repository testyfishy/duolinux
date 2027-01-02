<div align="center">

<img src="docs/assets/hero-banner.jpg" alt="DuoLinux — Debian 13 and KDE Plasma 6 for the Retroid Pocket Duo Lite" width="100%" />

# DuoLinux

### A fast, daily-drivable Linux OS & 9-app dual-screen suite for the **Retroid Pocket Duo Lite**

[![Debian 13 trixie](https://img.shields.io/badge/Debian-13%20trixie%20arm64-A81D33?style=flat-square&logo=debian&logoColor=white)](docs/BUILD.md)
[![KDE Plasma 6](https://img.shields.io/badge/KDE%20Plasma-6%20Wayland-1D99F3?style=flat-square&logo=kdeplasma&logoColor=white)](docs/PLASMA.md)
[![Hardware Verified](https://img.shields.io/badge/Health%20Gate-23%2F23%20PASS-00C853?style=flat-square)](toolkit/duo-health-check.sh)
[![Global Persistence](https://img.shields.io/badge/Cold%20Reboot%20Gate-52%2F52%20PASS-00C853?style=flat-square)](toolkit/verify-global-persistence.sh)
[![License: GPLv3](https://img.shields.io/badge/License-GPLv3-blue?style=flat-square)](LICENSE)

[Built for Two Screens](#-built-for-two-screens) · [DuoStack Apps](#-duostack--9-native-dual-screen-apps) · [Performance](#-performance-at-a-glance) · [Game Matrix](docs/GAME_COMPATIBILITY.md) · [Handheld Polish](#-handheld-polish) · [Quick Start](#-quick-start) · [Go Deeper](#-go-deeper)

</div>

---

**DuoLinux** turns the **Retroid Pocket Duo Lite** (`Qualcomm SM6125`) into a snappy, purpose-built Linux handheld for gaming, streaming, reading, and everyday desktop use — booting in seconds alongside your existing Android install (Android stays completely untouched).

- **Designed for Two Screens:** Watch, read, and play fullscreen on the top display (`DSI-1`) while browsing libraries, controlling playback, typing, and tweaking settings on the bottom touchscreen (`DP-1`).
- **9 Native Dual-Screen Apps Included:** Purpose-built C++20/Qt6 apps for Jellyfin, YouTube, Audiobookshelf, Manga, Web Novels & EPUBs, Spotify, Retro Emulation, and PC/Steam gaming — styled in IPS-optimized **Midnight Slate / Soft Dark** palettes.
- **Daily-Driver Ready:** Full Adreno 610 Vulkan/GLES acceleration, `1080p60` hardware video decode, 5 GHz Wi-Fi, Bluetooth, Tailscale VPN, zero-clipping stereo speakers, live 9-axis IMU, offline voice typing, silent idle cooling, and an 80% battery charge cap.

> [!IMPORTANT]
> **Repository Policy — Forks, Issues & No Unsolicited PRs:** You are warmly welcome to **fork or clone** DuoLinux for your own builds, and to report bugs, feature ideas, or game compatibility notes via [**Issues**](https://github.com/testyfishy/duolinux/issues/new/choose). This repository does not accept unsolicited Pull Requests — see [**`CONTRIBUTING.md`**](CONTRIBUTING.md). For security disclosures, see [**`SECURITY.md`**](SECURITY.md).

---

## 🖥️ Built for Two Screens

Instead of fighting two tiny desktop monitors, DuoLinux treats the Duo Lite's screens as one cohesive handheld: a clean, distraction-free **Top Screen** for content and an ergonomic **Bottom Screen** built for your thumbs.

<div align="center">
  <img src="docs/assets/showcase-desktop-and-osk.png" alt="DuoLinux dual-screen Plasma desktop, rearrangeable bottom touch app grid, top-screen keyboard docking, and custom on-screen keyboard" width="100%" />
  <p><em>Clean top desktop paired with a rearrangeable bottom touch app grid, automatic top-screen typing dock, and custom haptic on-screen keyboard.</em></p>
</div>

- **Touch-First Launcher:** Keep your top screen spotless while launching and rearranging your favorite apps from a chunky bottom-screen grid.
- **Custom On-Screen Keyboard & Offline Voice Typing:** Multi-touch keyboard (`duo-kbd`) with haptic feedback, clipboard history, and real-time offline `whisper.cpp` voice dictation. Active apps automatically dock to the top screen whenever the keyboard opens.
- **Built-In Gamepad + Stick-Mouse:** Seamless `InputPlumber` controller profiles with analog stick-to-mouse navigation, label-matched or Xbox face-button layouts, and `0.00%` idle CPU overhead.

---

## 📱 DuoStack — 9 Native Dual-Screen Apps

Every app in **[DuoStack](duostack/README.md)** is built natively for the Duo Lite — sharing IPS-optimized themes, haptic scrolling, swipe-for-volume/brightness gestures, a screen-off **Dark Trackpad** mode, and lid-closed background audio & downloads. All 9 apps integrate directly with established upstream servers, plugins, emulators, and runtimes.

<div align="center">
  <img src="docs/assets/showcase-duofin.png" alt="DuoFin dual-screen Jellyfin movie showcase, Music Stage, and Midnight Slate companion deck" width="100%" />
  <p><em><strong>DuoFin</strong>: fullscreen cinema and synced-lyrics Music Stage up top, with tactile playback controls and Cinema Dim down below.</em></p>
</div>

| App | What It Does | Powered By | Guide |
|---|---|---|---|
| **DuoFin** | Stream Jellyfin movies, TV, and music with `1080p60` Venus HW video, Skip Intro, and synced lyrics. | Jellyfin · `mpv` · FFmpeg Venus | [Guide](duostack/src/README.md) |
| **DuoTube** | Watch YouTube & YouTube Music with `1080p60` HW decode, SponsorBlock, chapters, and local channels. | `yt-dlp` · Piped / Invidious · `mpv` | [Guide](duostack/apps/duotube/README.md) |
| **DuoBooks** | Listen to Audiobookshelf libraries with offline downloads, bookmarks, sleep timer, and lid-closed play. | Audiobookshelf · `mpv` | [Guide](duostack/apps/duobooks/README.md) |
| **DuoManga** | Read manga & comics with auto-crop, Guided Panel Flow, and a live 2.5× bottom-screen loupe. | Kavita · Suwayomi · Mangayomi | [Guide](duostack/apps/duomanga/README.md) |
| **DuoRead** | Read Calibre-Web, web novels, and EPUBs with instant chapter open, FTS5 search, and dark trackpad. | Calibre-Web · LNReader | [Guide](duostack/apps/duoread/README.md) |
| **DuoSpot** | Control Spotify Connect, browse playlists & Liked Songs, and listen with the screen off or lid closed. | Spotify Connect · `librespot` · `mpv` | [Guide](duostack/apps/duospot/README.md) |
| **DuoRetroid** | Play **19 tested consoles**, native ARM64 recompiled ports (*NFSU2*), and PS2 with live `DP-1` GamePanels. | RomM · ARMSX2 · Dolphin · Azahar · PPSSPP · RetroArch | [Guide](duostack/apps/duoretroid/README.md) |
| **DuoSteam** | QR-login Steam & PC gaming with Cloud Sync, live per-game Controls, 16 native ARM64 engines, and Wine/FEX/DXVK. | Steam · 16 Native Engines · Wine · FEX · Box64 · DXVK | [Guide](duostack/apps/duosteam/README.md) |
| **DuoSetup** | Connect self-hosted servers, sign in once, and toggle launcher apps from one unified hub. | DuoStack · [OpenMobileGuac](https://github.com/testyfishy/OpenMobileGuac) | [Guide](duostack/apps/duosetup/README.md) |

<div align="center">
  <img src="docs/assets/showcase-duostack-suite.png" alt="DuoStack media and reader suite showcase" width="100%" />
  <p><em>One cohesive Midnight Slate / Soft Dark interface across the media &amp; reader apps — joined by flagship gaming apps <strong>DuoRetroid</strong> and <strong>DuoSteam</strong> (<a href="duostack/README.md"><strong>DuoStack Architecture</strong></a>).</em></p>
</div>

---

## ⚡ Performance at a Glance

All numbers below are measured live on the **Retroid Pocket Duo Lite (`SM6125`)** with both screens on, `0` GPU/SMMU faults, and `0` audio xruns. Quiet **Balanced Mode** (`PWM ≤ 80`) hits ~99% of silicon peak while staying whisper-quiet; **Max Performance** unlocks full fan headroom for sustained multi-core loads.

<div align="center">
  <img src="docs/assets/performance_progression.png" alt="DuoLinux shared-timeline performance progression from Mesa 25.0.7 baseline (M0) through v0.5.0 (Kernel 7.3.11, Mesa 26.3.3 PGO, DXVK 3.2.1, Dolphin 2612, Box64 0.4.6)" width="100%" />
  <p><em>17-milestone progression from initial bring-up (<code>M0</code>) through <code>v0.5.0</code> (<code>Kernel 7.3.11</code>, <code>Mesa 26.3.3 PGO</code>, <code>DXVK 3.2.1</code>, <code>Dolphin 2612</code>, <code>Box64 v0.4.6 PGO</code>) — generated from verified JSONs via <a href="toolkit/bench/generate-perf-charts.py"><code>generate-perf-charts.py</code></a>.</em></p>
</div>

<div align="center">
  <img src="docs/assets/system_workload_overview.png" alt="DuoLinux SM6125 physical silicon utilization and real in-game gameplay, emulation, and 1080p60 Venus video frame rates" width="100%" />
  <p><em>SM6125 physical silicon utilization (<code>99.5%</code> FP32 · <code>95.0%</code> FP16 · <code>100%</code> KWin direct scanout bypass · <code>92.1%</code> DRAM BW) and real in-game FPS across Steam, Recompiled Ports, retro consoles, and <code>1080p60</code> hardware video.</em></p>
</div>

<div align="center">
  <img src="docs/assets/power_thermal_profile.png" alt="DuoLinux real-world power draw, estimated battery life, and 15-minute sustained Balanced thermal heat-soak" width="100%" />
  <p><em>Hardware-measured board power &amp; battery life (<code>1.27 W / ~18.3 h</code> 1-screen idle → <code>5.18 W / ~4.5 h</code> 3D gaming) and 15-minute Balanced thermal soak (<code>99.78%</code> FPS retention, zero throttling).</em></p>
</div>

### Summary (`v0.5.0` Production Stack · `2027-01-01`)

| Area | Headline Verified Result | Deep Dive |
|---|---|---|
| **Core OS & Security** | Lean `K1` **Kernel `7.3.11`**, **74 Debian 13 CVEs patched**, `11.3 s` cold boot, `getpid 136 ns` (`211×`), `23/23` health & `52/52` persistence PASS | [Performance Scorecard](docs/PERFORMANCE.md) · [Upstream A/B](docs/benchmarks/upstream_upgrade_2027_01_01.md) |
| **GPU & Vulkan / DXVK** | **Mesa `26.3.3-lto` PGO (`0001..0015`)** + **DXVK `3.2.1`**, `100%` Vulkan & EGL direct scanout, **3DMark `19,404` peak / `19,071` `v0.5.0` Balanced** | [v0.5.0 Four-Pillar A/B](docs/benchmarks/v0.5.0_four_pillars_ab_2027_01_01.md) |
| **Steam & PC Gaming** | **16 native ARM64 engines** (`60 FPS` locked), **`5/5` `.bind` DRM locked**, Zero-CEF `Steam.exe` (`-73%` idle RAM), **Box64 `v0.4.6` PGO** (`640.8 ms` ★) | [Game Matrix](docs/GAME_COMPATIBILITY.md) · [DRM Matrix](docs/benchmarks/unified_steam_real_drm_matrix.md) |
| **Heavy 3D / Denuvo** | ***Hatsune Miku* (ALL `251/251` songs tested)**: atomic **40 FPS Tear-Free** (`0.01 ms` SD) & up to **60 FPS**; *Weekender Girl* **`2.45×` faster GPU** | [Miku 251-Song Matrix](docs/benchmarks/hatsune_miku_all_songs_matrix.md) · [Wave 14 Profile](docs/benchmarks/weekender_girl_60fps_pipeline_profile.md) |
| **GameCube, Wii & PS2** | **Dolphin `2612`** (`60 FPS` Wii @ `0 RPM`, `2×` HD GC locked) · **ARMSX2 `3.1` + native `DP-1` GamePanels** (`0%` A73 / `0%` GPU overhead on A53) | [DuoRetroid Guide](duostack/apps/duoretroid/README.md) · [v0.5.0 A/B](docs/benchmarks/v0.5.0_four_pillars_ab_2027_01_01.md) |
| **3DS, PSP, Vita & Retro** | **Azahar** `2×` HD (`60 FPS` dual-screen), **PPSSPP `v2.0.2`** `4×` locked, **Vita3K** `2×` `60 FPS`, **PS1 `4×`** (`0.00 ms` SD), **NFSU2** `54.8 FPS` | [Game Matrix](docs/GAME_COMPATIBILITY.md) · [Benchmarks Index](docs/benchmarks/README.md) |
| **Media, Audio & Battery** | **`1080p60` Venus HW video** (`FFmpeg 7.1.6`, `29%` CPU), zero-clipping stereo DSP (`0` xruns), `~4.5 h` 3D gaming / `~18.3 h` 1-screen idle | [Power & Thermal Report](docs/benchmarks/wave4_full_system_power_thermal_matrix.md) |

> **Full Data:** [**59-Game Compatibility Matrix**](docs/GAME_COMPATIBILITY.md) ([CSV](docs/benchmarks/game_compatibility_dataset.csv) · [JSON](docs/benchmarks/game_compatibility_dataset.json) · [Submit a Game](https://github.com/testyfishy/duolinux/issues/new?template=game_report.yml)) · [**Full Balanced vs. Max Scorecard**](docs/PERFORMANCE.md) · [**All A/B Benchmark Reports**](docs/benchmarks/README.md)

> [!NOTE]
> **Spectre v2 / v4 Security Opt-In:** DuoLinux defaults to `nospectre_v2 ssbd=force-off` to avoid Cortex-A73's `28.8 µs` EL3 trap (`+35.5%` gaming Physics). For full EL3 browser hardening, run `toolkit/kernel/toggle-spectre-v2.sh --on` or boot `duolinux-hardened.conf`.

---

## 🎮 Handheld Polish

- **DuoLite Control:** Instant-launch hub for screen brightness, controller profiles, whisper-quiet balanced fan curves, haptics, voice dictation, and the 80% battery charge cap.
- **One-Button Shortcuts:** Tap **Select** to minimize/restore both screens together, hold **Select (2 s)** to close an app, or hold **Start (3 s)** to turn off the bottom screen cleanly with an animated countdown ring.
- **Quiet & Synced:** `0 RPM` silent idle fan, lid-closed background audio/downloads, and optional Cortex-A53-isolated Syncthing (`toolkit/setup-syncthing.sh`) for ROMs, BIOS, and saves.

<div align="center">
  <img src="docs/assets/showcase-system-polish.png" alt="DuoLite Control settings hub and animated Wayland hold countdown rings" width="100%" />
  <p><em><strong>DuoLite Control</strong> settings hub alongside animated countdown rings for closing apps and toggling the bottom screen.</em></p>
</div>

---

## 🚀 Quick Start

> [!NOTE]
> **Hardware Target:** Built and tested exclusively on the **Retroid Pocket Duo Lite (`SM6125`)** (not the standard Retroid Pocket Duo `Q-7790`). Android stays completely untouched via `openABL` microSD boot. The latest published release is [**`v0.4.0`**](docs/releases/v0.4.0.md), while `main` carries the verified `v0.5.0` stack (`DXVK 3.2.1`, `Dolphin 2612`, native `DP-1` PS2 GamePanels, and opt-in `Wine 12.0-rc3`).

1. **Flash the microSD base image:** Download and reassemble `duolinux-v0.2.0-duol-sd.img.xz` from the [**`v0.2.0` Release**](docs/releases/v0.2.0.md) (or build a fresh image from `main` via [`docs/BUILD.md`](docs/BUILD.md)) and flash it to a 32 GB+ microSD card following the [**Install Guide**](docs/INSTALL.md).
2. **Boot into DuoLinux:** Power off, hold **Volume Down** while powering on, choose **Linux → SD Card**, and press **Start**.
3. **Sign in & connect:** Log in as **`duo`** / **`duo`** (change immediately with `passwd`), then open **DuoSetup** or **DuoLite Control** to configure Wi-Fi and apps.
4. **Pull the latest updates (`v0.4.0` / `main`):** Cross-build and deploy the latest DuoStack apps, kernel, Mesa, and emulator updates anytime — see the [**Build Guide**](docs/BUILD.md) and [**DuoStack Cross-Build**](duostack/README.md#cross-building-on-an-x86_64-host-recommended).

---

## 📚 Go Deeper

- **DuoStack Apps:** [Architecture & Build](duostack/README.md) · [UI Design Language](duostack/shared/UI_LANGUAGE.md) · [DuoSteam](duostack/apps/duosteam/README.md) · [DuoRetroid](duostack/apps/duoretroid/README.md) · [DuoFin](duostack/src/README.md) · [DuoTube](duostack/apps/duotube/README.md) · [DuoManga](duostack/apps/duomanga/README.md) · [DuoRead](duostack/apps/duoread/README.md) · [DuoBooks](duostack/apps/duobooks/README.md) · [DuoSpot](duostack/apps/duospot/README.md) · [DuoSetup](duostack/apps/duosetup/README.md)
- **Benchmarks & Engineering:** [Performance Scorecard](docs/PERFORMANCE.md) · [Game Compatibility Matrix](docs/GAME_COMPATIBILITY.md) · [Hardware A/B Reports](docs/benchmarks/README.md) · [3-Tier Gaming Philosophy](docs/ARCHITECTURE_PHILOSOPHY.md) · [CPU Architecture Lab](docs/CPU_ARCHITECTURE_OPTIMIZATION_LAB.md)
- **OS, Kernel & Guides:** [Docs Index](docs/README.md) · [Port State](docs/STATE.md) · [Kernel `7.3.11`](docs/KERNEL.md) · [Hardware Map](docs/HARDWARE.md) · [Install Guide](docs/INSTALL.md) · [Build Guide](docs/BUILD.md) · [eMMC Dual-Boot](docs/EMMC.md) · [Changelog](CHANGELOG.md) · [Releases (`v0.4.0`)](docs/releases/v0.4.0.md)

---

## 📄 Licence

Project code, DuoStack apps, daemons, tooling, and documentation are licensed under **GPLv3** ([`LICENSE`](LICENSE); pre-2026-11-09 commits remain MIT). Kernel patches under [`kernel/patches/`](kernel/patches/) are **GPL-2.0**. Upstream firmware, openABL, console BIOS files, and third-party binaries keep their own licences and are not redistributed here.
