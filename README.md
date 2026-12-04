<div align="center">

<img src="docs/assets/hero-banner.jpg" alt="DuoLinux — Debian 13 and KDE Plasma 6 for the Retroid Pocket Duo Lite" width="100%" />

# DuoLinux

### A fast, daily-drivable Linux OS & 9-app dual-screen suite for the **Retroid Pocket Duo Lite**

[![Debian 13 trixie](https://img.shields.io/badge/Debian-13%20trixie%20arm64-A81D33?style=flat-square&logo=debian&logoColor=white)](docs/BUILD.md)
[![KDE Plasma 6](https://img.shields.io/badge/KDE%20Plasma-6%20Wayland-1D99F3?style=flat-square&logo=kdeplasma&logoColor=white)](docs/PLASMA.md)
[![Hardware Verified](https://img.shields.io/badge/Health%20Gate-23%2F23%20PASS-00C853?style=flat-square)](toolkit/duo-health-check.sh)
[![License: GPLv3](https://img.shields.io/badge/License-GPLv3-blue?style=flat-square)](LICENSE)

[Why DuoLinux](#-built-for-two-screens) · [DuoStack Apps](#-duostack--9-native-dual-screen-apps) · [Performance](#-performance--engineering-highlights) · [Gaming Philosophy](docs/ARCHITECTURE_PHILOSOPHY.md) · [Handheld Polish](#-handheld-polish) · [Quick Start](#-quick-start) · [Go Deeper](#-go-deeper) · [Policy & Issues](CONTRIBUTING.md)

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
| **DuoRetroid** | Play hardware-tested consoles & handhelds (**Dreamcast** via Flycast, **PSP** via PPSSPP, **3DS** via native ARM64 Azahar, **NDS/DSi** via PGO+LTO melonDS DS, **SNES** via Snes9x, **GBA** via mGBA, **GB/GBC** via Gambatte; other consoles/cores untested — see guide) with 14 SM6125 performance architectures (pre-rotated `0.0%` KWin GPU direct scanout, GMEM tile-local OIT, per-FBO asymmetric scaling, `99.7%` dirty `DP-1` skip & DRS, Eco-60 LITTLE + 1-frame Run-Ahead 2D), native DS/3DS dual-screen stylus play, visual save states, and shaders. | Flycast (RetroArch) · PPSSPP · Azahar · melonDS DS · Snes9x · mGBA · Gambatte | [DuoRetroid Guide](duostack/apps/duoretroid/README.md) |
| **DuoSteam** | Sign into **Steam** via QR code to download and play Windows & indie games with automatic bidirectional Steam Cloud Sync, **6 native ARM64 Tier 1 engine runtimes** (`JVM/libGDX`, `Godot 3.7`, `Godot 4.4`, `NW.js/HTML5`, `LÖVE 2D`, `Mono/FNA` — `0%` x86 translation), a hardened `Wine 11.16 ARM64EC + FEX + /dev/ntsync + DXVK 2.7.1` Tier 2 translation stack ([**3-Tier Gaming Philosophy**](docs/ARCHITECTURE_PHILOSOPHY.md)), save backups, and a bottom-screen PC trackpad & macro deck. | Steam · Native ARM64 Engines · Hangover (Wine) · FEX / Box64 · DXVK · DepotDownloader | [DuoSteam Guide](duostack/apps/duosteam/README.md) · [3-Tier Philosophy](docs/ARCHITECTURE_PHILOSOPHY.md) |
| **DuoSetup** | Connect your self-hosted servers, sign in once, and toggle which DuoStack apps appear on your launcher from one unified dashboard. | DuoStack clients · [OpenMobileGuac](https://github.com/testyfishy/OpenMobileGuac) | [DuoSetup Guide](duostack/apps/duosetup/README.md) |

<div align="center">
  <img src="docs/assets/showcase-duostack-suite.png" alt="DuoStack gallery showing DuoTube, DuoBooks, DuoManga, DuoRead, DuoSpot, and DuoSetup" width="100%" />
  <p><em>One cohesive Midnight Slate / Soft Dark interface across video, music, audiobooks, manga, novels, retro emulation, and PC gaming — see <a href="duostack/README.md"><strong>DuoStack Architecture</strong></a>.</em></p>
</div>

---

## ⚡ Performance & Engineering Highlights

Every optimization in DuoLinux is measured head-to-head on real **Retroid Pocket Duo Lite (`SM6125` · 4× Cortex-A73 + 4× Cortex-A53 · Adreno 610 · 5.3 GiB RAM)** hardware — keeping idle power and acoustics near zero while extracting near-theoretical silicon throughput from a `15–18 W` handheld envelope ([**Global Performance Lab & 44-Idea Manifesto**](docs/GLOBAL_PERFORMANCE_LAB.md) · [full benchmarks & methodology](docs/PERFORMANCE.md) · [3-Tier Gaming Philosophy](docs/ARCHITECTURE_PHILOSOPHY.md)):

| Area | Before / Baseline | Live-Verified DuoLinux (`SM6125` · `Mesa 26.3.1`) | Measured Gain |
|---|---|---|---|
| **Always-on Duo daemons RSS** | `59.6 MiB` (Python 3) | **`14.2 MiB`** (C++20, `0` idle Python procs) | **`-76.2%`** RAM |
| **`InputPlumber` settled idle CPU** | `~4.4%` 1-core (`451 ctx/s`) | **`0.00%`** CPU (`0.00 ctx/s`, all 8 threads) | **`-100%`** idle wakeups |
| **Kernel + initrd boot / Health Gate** | `17.96 s` | **`2.98 s`** · **`0 RPM`** silent idle · **`PASS=23 WARN=0 FAIL=0`** | **`6.04×`** faster boot |
| **Adreno 610 `vkpeak` (`950 MHz` S665 Shootout)** | `56.78` scalar / `44.93` vec4 / `1.18 GB/s` d2d (`25.0.7`) | **`60.54 GFLOPS`** (`99.6%` peak) · **`59.24`** vec4 · **`335 GIOPS`** DP4A · **`4.67 GB/s`** d2d | **`3.96×`** copy-d2d · **`+31.8%`** vec4 |
| **`vkmark 2025.01` (`1280×720` Wayland)** | `333` (`Mesa 25.0.7`) | **`475`** (`434/415/352/569/606` FPS, `0` GPU faults) | **`+42.6%`** Vulkan score |
| **`duobench_d3d11` (`Balanced` `1804/950` Soak)** | `10.77 FPS` Old Bal (`1536/820`) · `12.39` Old Max | **`14.13 FPS`** (`60 s` steady `14.12 FPS` @ **`PWM 51–52`**, **`-38.29 dBA-FS`** zero whine) | **`+31.2%`** vs Old Bal (**`+14.0%` vs Old Max**) |
| **`3DMark Ice Storm` (`Wine 11.16 + FEX + /dev/ntsync`)** | `8,755` (`Graphics 9,549` / `Physics 6,784`) | **Max `12,561`** (**`Graphics 14,637`**, `Physics 8,395`) · **Bal `11,796`** (`Gfx 14,513`) | **`+43.5%`** Overall (**`+53.3%` Graphics**) |
| **`FINAL FANTASY VI` (Title / Narshe Town)** | `6.52 FPS` / `1.90 FPS` | **`59.4 FPS`** / **`40.8 FPS`** median | **`9.1×`** / **`21.5×`** |
| **Native ARM64 Tier 1 Steam Runtimes (6 engines)** | x86 Wine/FEX overhead | **CrossCode `59.7 FPS`** (`-84%` KWin GPU) · **Brotato `60 FPS @ 0 RPM`** | **`0%`** x86 translation |
| **Azahar 3DS (`2×`, native ARM64)** | `26.2–26.6 FPS` | **`59.9 FPS`** (`99.7%` dirty `DP-1` skip, `2.34×` faster boot) | **`+128%`** (`3.9×` 1% low) |
| **Dreamcast (Flycast Vulkan)** | `23.2 FPS` OIT / `34.9%` KWin | **`47.0 FPS`** GMEM tile-local OIT · **`0.0%`** KWin GPU scanout (`60.2 FPS`) | **`2.02×`** OIT · **`0%`** comp. GPU |
| **PPSSPP (`v1.20.4`, asym FBO + direct scanout)** | `27.4 FPS` `3×` / `98.6%` GPU | **`59.9 FPS`** `3×` locked · **`41.7%`** total GPU · **`0 RPM`** fan | **`2.19×`** FPS · **`-57.7%`** GPU |
| **`melonDS DS` (3-pass PGO+LTO + HW CRC32)** | `27.6–28.0 FPS` 3D | **`40.6–45.0 FPS`** 3D (`98.9%` `DP-1` skip) + Eco-60 LITTLE / 1-frame RA | **`+45–63%`** 3D FPS |

- **OS-Wide `Mesa 26.3.1` & SM6125 Defaults Out of the Box:** Isolated `/opt/mesa-a610` (`Mesa 26.3.1` Turnip + Freedreno + 35-reg A610 context-init), system-wide [`60-duo-gpu.conf`](overlay/etc/environment.d/60-duo-gpu.conf) + [`duo-gpu.sh`](overlay/etc/profile.d/duo-gpu.sh), zero-warning Mesa 26.3.1 [`/etc/drirc`](overlay/etc/drirc), global [`/etc/fex-emu/Config.json`](overlay/etc/fex-emu/Config.json), `THP=madvise` + `MGLRU` ([`99-duo-mm-perf.conf`](overlay/etc/tmpfiles.d/99-duo-mm-perf.conf)), Android-style `uclamp_min` (`384`/`512`) in [`duo-gamemode`](toolkit/gaming/duo-gamemode), **`10 ms`** global Adreno 610 `devfreq` polling ([`99-duo-gpu-devfreq.rules`](overlay/etc/udev/rules.d/99-duo-gpu-devfreq.rules), `5×` faster clock ramp), `/dev/cpu_dma_latency = 50 µs` deep-idle lockout, and a zero-idle-CPU **Global Fullscreen NightLight Guard** (`duo-fullscreen-nightlight`, **`-78–88%`** KWin GPU overhead on every fullscreen app).
- **Quiet-First `Balanced` Default (`1804.8 MHz` A73 / `950 MHz` GPU · `≤ 80 PWM` Zero-Whine):** Calibrated for `18 W` QC (`9 V / 2 A`) and `15 W` USB-C (`5 V / 3 A`) supplies — delivering **`+14.0%`** faster `duobench_d3d11` and **`+11.6%`** faster `3DMark` Graphics than the old `Max Override` while holding **`PWM 51–52`** (`-38.29 dBA-FS` DMIC2, zero `7.4–8.0 kHz` exhaust whine) and protecting thermals with a `74 °C` CPU-first Soft-DVFS shield. See [**`docs/GLOBAL_PERFORMANCE_LAB.md`**](docs/GLOBAL_PERFORMANCE_LAB.md) for the full 44-idea global engineering backlog and A/B experiment ledger.

---

## 🎮 Handheld Polish

- **DuoLite Control:** One instant-launch hub for screen brightness, controller profiles, whisper-quiet balanced fan curves, haptics, voice dictation, and the 80% battery charge cap.
- **One-Button Window & Screen Shortcuts:** Tap **Select** to minimize or restore both screens together, hold **Select (2 s)** to close an app, or hold **Start (3 s)** to turn the bottom screen off cleanly with an animated countdown ring.
- **Quiet & Battery-Friendly:** Silent fan at idle, automatic lid sleep with background audio/download support, and verified 23/23 system health checks out of the box.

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
- **Hardware Support & Optimization:** [**Global Performance Lab & 44-Idea Manifesto**](docs/GLOBAL_PERFORMANCE_LAB.md) · [**3-Tier Gaming Architecture Philosophy**](docs/ARCHITECTURE_PHILOSOPHY.md) · [Documentation Index](docs/README.md) · [Hardware Map](docs/HARDWARE.md) · [Performance & Power](docs/PERFORMANCE.md) · [Plasma 6 & Input](docs/PLASMA.md) · [Kernel Port](docs/KERNEL.md) · [Game Streaming](docs/GAMING.md) · [Hardware A/B Benchmarks](docs/benchmarks/README.md)
- **Ongoing Work, Roadmap & Governance:** [Engineering Milestones & Roadmap](docs/MILESTONES.md) · [Subsystem State Ledger](docs/STATE.md) · [Full Changelog](CHANGELOG.md) · [Help Wanted](docs/HELP-WANTED.md) · [Contributing & PR Policy](CONTRIBUTING.md) · [Security Policy](SECURITY.md)
- **Install, Build, eMMC & Rescue Guides:** [Install Guide](docs/INSTALL.md) · [Image Build Guide](docs/BUILD.md) · [eMMC Dual-Boot Migration](docs/EMMC.md) · [Boot Chain & openABL](docs/BOOT.md) · [v0.1.0 Release Notes](docs/releases/v0.1.0.md)

---

## 📄 Licence

Project code, DuoStack apps, daemons, tooling, and documentation are licensed under **GPLv3** ([`LICENSE`](LICENSE); pre-2026-11-09 commits remain MIT). Kernel patches under [`kernel/patches/`](kernel/patches/) are **GPL-2.0**. Upstream firmware, openABL, console BIOS files, and third-party binaries keep their own licences and are not redistributed here.
