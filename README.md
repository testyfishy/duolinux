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
| **DuoRetroid** | Play **19 hardware-tested consoles & handhelds** (**NES**, **SNES**, **GB/GBC/GBA**, **NDS/DSi**, **3DS** via native ARM64 Azahar, **GameCube/Wii** via Dolphin 2503 Vulkan, **PS1** via SwanStation 2× PGXP, **PS2** via native ARM64 `ARMSX2 3.0.1` + zero-BIOS `Play!` Mobile-Vulkan HLE, **PSP** via PPSSPP, **PS Vita** via native ARM64 `Vita3K` Turnip Vulkan, **Genesis/MD/CD**, **32X**, **Master System**, **Game Gear**, **Saturn**, and **Dreamcast** via Flycast GMEM OIT) with 14 SM6125 performance architectures (pre-rotated `0.0%` KWin GPU direct scanout, GMEM tile-local OIT, per-FBO asymmetric scaling, `99.7%` dirty `DP-1` skip & DRS, Eco-60 LITTLE + 1-frame Run-Ahead 2D), native DS/3DS dual-screen stylus play, visual save states, and shaders. | ARMSX2 / Play! · Vita3K · Dolphin · Azahar · PPSSPP · Flycast · SwanStation · YabaSanshiro · melonDS DS · RetroArch | [DuoRetroid Guide](duostack/apps/duoretroid/README.md) |
| **DuoSteam** | Sign into **Steam** via QR code to download and play Windows & indie games with automatic bidirectional Steam Cloud Sync, **10 native ARM64 Tier 1 engine families** (`JVM/libGDX`, `Godot 3.7`, `Godot 4.4`, `NW.js/HTML5` + `RPG Maker MV/MZ`, `LÖVE 2D`, `Mono/FNA`, `Ren'Py 8.6.2`, `Electron 35.7.5`, `HashLink 2.0.0` AArch64 IR-JIT — `0%` x86 translation), a hardened `Wine 11.16 ARM64EC + FEX-2612 + /dev/ntsync + DXVK 2.7.1` Tier 2 translation stack ([**3-Tier Gaming Philosophy**](docs/ARCHITECTURE_PHILOSOPHY.md)), save backups, and a bottom-screen PC trackpad & macro deck. | Steam · Native ARM64 Engines · Hangover (Wine) · FEX-2612 / Box64 · DXVK · DepotDownloader | [DuoSteam Guide](duostack/apps/duosteam/README.md) · [3-Tier Philosophy](docs/ARCHITECTURE_PHILOSOPHY.md) |
| **DuoSetup** | Connect your self-hosted servers, sign in once, and toggle which DuoStack apps appear on your launcher from one unified dashboard. | DuoStack clients · [OpenMobileGuac](https://github.com/testyfishy/OpenMobileGuac) | [DuoSetup Guide](duostack/apps/duosetup/README.md) |

<div align="center">
  <img src="docs/assets/showcase-duostack-suite.png" alt="DuoStack gallery showing DuoTube, DuoBooks, DuoManga, DuoRead, DuoSpot, and DuoSetup" width="100%" />
  <p><em>One cohesive Midnight Slate / Soft Dark interface across video, music, audiobooks, manga, novels, retro emulation, and PC gaming — see <a href="duostack/README.md"><strong>DuoStack Architecture</strong></a>.</em></p>
</div>

---

## ⚡ Performance & Engineering Highlights

Every optimization in DuoLinux is measured head-to-head on real **Retroid Pocket Duo Lite (`SM6125` · 4× Cortex-A73 + 4× Cortex-A53 · Adreno 610 · 5.3 GiB RAM)** hardware — keeping idle power and acoustics near zero while extracting near-theoretical silicon throughput from a `15–18 W` handheld envelope ([**Global Performance Lab**](docs/GLOBAL_PERFORMANCE_LAB.md) · [**6-Stage CPU Architecture Lab**](docs/CPU_ARCHITECTURE_OPTIMIZATION_LAB.md) · [full benchmarks & methodology](docs/PERFORMANCE.md) · [3-Tier Gaming Philosophy](docs/ARCHITECTURE_PHILOSOPHY.md)):

| Area | Before / Baseline | Live-Verified DuoLinux (`7.2.11-nf-va48` · Baked `Mesa 26.3.1` · 6-Stage CPU Pipeline) | Measured Gain |
|---|---|---|---|
| **Always-on Duo daemons RSS** | `59.6 MiB` (Python 3) + `kaccess` `27 MiB` | **`13.3 MiB`** (C++20, `0` idle Python, `kaccess` removed) | **`-77.7%`** daemons (`-73.3 MiB` total) |
| **OS Idle & Full Cortex-A73 `4–7` Isolation** | `4.4%` IP · `452.9 /s` `IRQ 11` · daemons/IRQs/workqueues on `0–7` | **`0.00%`** IP · **`88.2 /s`** `IRQ 11` · **`0`** background daemons, peripheral IRQs, or workqueues (`0f`) on BIG A73 `4–7` · 4-core A53 IRQ spread | **`-80.5%`** timer IRQs · **`-42%`** `CPU0` IRQs |
| **6-Stage SM6125 CPU Pipeline (`PRE → POST`)** | `64 KB` mTHP off · `menu`/`PREEMPT_FULL` · `zram zstd` · stock `glibc`/`Box64` · `-O2` apps | **`64 KB` `CONT_PTE` mTHP** · **`cpuidle=teo`** · **`PREEMPT_LAZY`** · **EEVDF `3ms/1ms`** · **`zram lz4+zstd`** · **global `GLIBC_TUNABLES`** · **`TimerSlackNSec=1us`** · **A73 `Box64` `[*]`** · **`-O3`+LTO DuoStack** (`-17–49%` bin size) | **`9.8–11.2×`** page faults · **`-15.9%`** `64 MB` ptr-chase · **`-89.1%`** `EventFD` · **`-91–95%`** gamemode wakeup (`35 µs`) · **`-54.2%`** `IPI1` · **`-38.9%`** Python JSON · **`-23.1%`** SQLite · **`+5.4%`** Bal `3DMark` Physics |
| **Kernel + initrd boot / Health Gate** | `17.96 s` (`39-bit VA`) | **`2.98 s`** · **`7.2.11-nf-va48`** (`48-bit VA` + `950mhz-ddrbw.dtb` + `0096` `10 ms` boost) · **`PASS=23 WARN=0 FAIL=0`** | **`6.04×`** faster boot (`tainted=0`) |
| **Adreno 610 `vkpeak` (`950 MHz` S665 Shootout)** | `56.78` fp32-s / `44.93` v4 / `0` fp16 / `1.18 GB/s` d2d (`25.0.7`) | **`60.54 GFLOPS`** (`99.6%` peak) · **`115.58 GFLOPS`** FP16 · **`59.24 GIOPS`** INT16 · **`335.02 GIOPS`** DP4A · **`4.31–4.67 GB/s`** d2d | **NEW `115.6` FP16 · `3.96×`** d2d · **`+31.8%`** vec4 |
| **`vkmark 2025.01` / `glmark2` (`phong`)** | `333` (`25.0.7`) / `95 FPS` (`26.3.1` stock) | **`539`** (`555/516/439/585/601` FPS) · **`154 FPS`** (`THREAD128` FS + `0003` CS quirk, `0` faults) | **`+61.9%`** Vulkan · **`+62.1%`** GLES |
| **`duobench_d3d11` (`Balanced` `1804/950` 60 s Soak)** | `10.77 FPS` Old Bal (`1536/820`) · `12.39` Old Max | **`25.41 FPS`** sustained (`p50 39.10 ms`, `p99 39.80 ms`, **`PWM 65 avg / 80 max`**, `+2.74 dBA` DMIC2 zero whine) | **`+135.9%`** vs Old Bal (**`2.05×` Old Max!**) |
| **`3DMark Ice Storm` (`Wine 11.16 + FEX-2612 + /dev/ntsync`)** | `8,755` (`Gfx 9,549`) · `11,388` (`25.0.7`) · PRE Bal `12,471` (`Phys 7,245`) | **Max `13,255–13,319`** (**`Gfx 16,088`**, **`Phys 8,529`** / `8,608` peak) · **Bal `12,803`** (**`Gfx 15,872`**, **`Phys 7,636`**, `+5.4%` vs PRE at `7,536 RPM`, `0` faults) | **`+52.1%`** Overall (**`+68.5%` Gfx**) · **`+5.4%`** Bal Physics |
| **`FINAL FANTASY VI` (Tier 2 Wine/`FEX-2612`/DXVK, `Balanced`)** | `6.52` Title / `1.90` Narshe · `58.84` (`FEX-2608` Wayland `0.5×`) | **Wayland `0.5×` `59.84 FPS` med (`p50 16.71 ms`, locked 60 Hz, `0.00%` KWin GPU)** · **Narshe/Intro `43.7–45.8 FPS` med** (`PWM 30–37`, `0` faults) | **Locked 60 Hz (`+1.00 FPS` vs `2608`)** · **`+48–55%`** vs Old Bal |
| **Tier 1 Native ARM64 Steam Runtimes (10 families)** | x86 Wine/FEX overhead | **CrossCode `59.85 FPS`** (`16.7/16.8/16.8 ms`) · **Brotato `59.7`** / **`100.2 FPS`** uncapped · **JVM/libGDX, Godot 3/4, NW.js/RPG Maker MV/MZ, LÖVE 2D, Mono/FNA, Ren'Py `8.6.2`, Electron `35.7.5`, HashLink `2.0.0` AArch64 IR-JIT** | **`0%`** x86 translation · display-locked |
| **Azahar 3DS (`2×`, native ARM64, `Balanced`)** | `26.2–26.6 FPS` (`99.8%` GPU) · `48.2–51.1%` GPU (`25.0.7`) | **`59.7–59.9 FPS`** (`SD 0.71–0.84 ms`, **`39.1–41.1%` total GPU**, `Dirty-DP1`, `0` faults) | **`+128%`** FPS · **`-19%` GPU** vs `25.0.7` |
| **Dreamcast (`Flycast` Vulkan, `Balanced`)** | `23.2` SSBO OIT / `20.4` `2×` / `34.9%` KWin | **`51.7–52.6 FPS`** GMEM OIT · **`39.3 FPS`** `2× HD` · **`0.0%`** KWin GPU (`42.9%` 1× GPU, `-27.3%` vs `25.0.7`) | **`2.22×`** OIT · **`1.93×`** `2×` (**`+32.3%`** vs `25.0.7`) |
| **PPSSPP (`v1.20.4`, `2×`/`3×` Vulkan, `Balanced`)** | `27.4 FPS` `3×` / `98.6%` GPU · `41.7/52.6%` (`25.0.7`) | **`59.91 FPS`** `3×` locked (`SD 0.06 ms`, `59.1` 1% low) · **`23.2%` (`2×`) / `31.8%` (`3×`) GPU** · **`0.0%`** KWin | **`2.19×`** FPS · **`-40 to -44%` GPU** vs `25.0.7` |
| **`melonDS DS` (3-pass PGO+LTO + HW CRC32)** | `27.6–28.0 FPS` 3D | **`60.2 FPS`** *Delve 3D* (`4.1%` GPU, `0.0%` KWin) · **`40.6–45.0 FPS`** dual-screen split (`98.9%` `DP-1` skip) | **`+45–63%`** 3D FPS · zero regression |
| **19-Console Expanded Lineup (GC/Wii · PS1/PS2 · Vita · Sega)** | Untested / unconfigured | **GameCube/Wii** `60 VPS` (`1×`/`2×` Dolphin Vulkan) · **PS1** `60.0 FPS` (`2×` PGXP) · **PS2** `60.0 FPS` (`Play!` Mobile-Vulkan HLE 3D + `ARMSX2 3.0.1` Wayland Vulkan) · **PS Vita** `60.3` (`1×`) / `59.9 FPS` (`2×` `Vita3K` Turnip Vulkan) · **NES/MD/32X/SMS/GG** `59–60 FPS` (`0.0%` KWin) · **Saturn** `54.1` med | **19/19 live-tested**, **`0` GPU faults** |
| **Global Fullscreen Direct Scanout (`Mesa 26.3.1` `0004` `A6XX_2D`)** | KWin `AR30` GPU rotation (`24–67%` KWin GPU on `ARMSX2`, `FF6`, `mpv`) | **`plane-0` `XR24`/`XB24` UBWC direct scanout (`0.00%` KWin GPU)** (`ARMSX2` `67.0→0.0%`, `FF6` QSEED3 `540×960→1080×1920` `24.4→0.0%`, `mpv` `59.1/44.6→0.0%`, KWin CPU `-39–45%`) | **`-100%` KWin GPU** · `0` faults · `0` double-rotation |
| **`1080p30` & `1080p60` Video (`libmpv2` `waylandvk` + `/etc/mpv/mpv.conf`)** | Software decode / `855` VO drops @ `1080p60` (`EXP-17`) | **`1080p30` `30.00 FPS` (`0` drops, Venus HW)** · **`1080p60` `60.00 FPS` (`0` steady-state VO drops)** · **BOTH `plane-0` `XR24` UBWC `0.00%` KWin GPU, `GPU 56.7–59.9 °C`, `0 RPM` fan** | **`-99.9%` `1080p60` drops** · `0.00%` KWin · silent fan |

- **OS-Wide `7.2.11-nf-va48` + `Mesa 26.3.1` + Global `A6XX_2D` Direct Scanout + Full A73 `4–7` Isolation Out of the Box:** True 48-bit ARM64 userspace VA (`CONFIG_ARM64_VA_BITS=48`), native `/dev/ntsync`, in-kernel `0096` `10 ms` Adreno 610 `devfreq` submit-boost (`5×` faster clock ramp), zero-OC `950mhz-ddrbw.dtb` lower-OPP LPDDR4X bandwidth boost (`600 → 1555`, `745 → 1804 MHz` DDR, `+9.8%` `copy-d2d` @ `600 MHz`), full Cortex-A73 `4–7` CPU isolation (`system.slice` + 21 user background drop-ins + `duo-irq-affinity` pinning all 53 peripheral SPIs, 11/11 kernel workqueues `0f`, and 48/48 movable housekeeping kthreads to LITTLE A53 `0–3`), isolated `/opt/mesa-a610` (`Mesa 26.3.1` Turnip + Freedreno with 35-reg A610 context-init, **`storage_16bit`** FP16/INT16 unlock, **`supports_double_threadsize`** `THREAD128` fragment waves + [`0003`](patches/mesa/0003-freedreno-a610-cs-wave-cntl-quirk-26.3.1.patch) compute wave-control quirk, [`0002`](patches/mesa/0002-turnip-a610-multiviewport-26.3.1.patch) DXVK `multiViewport`, and [`0004`](patches/mesa/0004-wsi-wayland-a6xx-2d-prerotate-direct-scanout-26.3.1.patch) **global `A6XX_2D` hardware pre-rotated Wayland direct scanout** delivering `0.00%` KWin GPU across fullscreen Vulkan apps & video), zero-warning [`/etc/drirc`](overlay/etc/drirc) (`tu_autotune_algorithm=bandwidth`), system-wide [`60-duo-gpu.conf`](overlay/etc/environment.d/60-duo-gpu.conf) + [`duo-gpu.sh`](overlay/etc/profile.d/duo-gpu.sh), Cortex-A73 tuned **`FEX-2612`** + global [`/etc/fex-emu/Config.json`](overlay/etc/fex-emu/Config.json) (`DynamicL1Cache=0`, `MaxInst=500`, `SMCChecks=mtrack`, `VolatileMetadata=1`, symlinked to `/usr/local/share/fex-emu/Config.json`), global [`/etc/mpv/mpv.conf`](overlay/etc/mpv/mpv.conf) (`waylandvk` direct scanout + Venus `v4l2m2m-copy` + `[duo-highfps-1080p60]` auto-profile), eMMC dirty-writeback cap (`32/128 MiB`), `THP=madvise` + `MGLRU` + `schedutil` `500 µs` fast-ramp ([`99-duo-mm-perf.conf`](overlay/etc/tmpfiles.d/99-duo-mm-perf.conf)), Android-style `uclamp_min` (`384`/`512`), `/dev/cpu_dma_latency = 50 µs`, and a zero-idle-CPU **Global Fullscreen NightLight Guard** (`duo-fullscreen-nightlight`, **`-78–88%`** KWin GPU overhead on every fullscreen app).
- **Quiet-First `Balanced` Default (`1804.8 MHz` A73 / `950 MHz` Verified GPU Ceiling · `≤ 80 PWM` Zero-Whine):** Empirically verified `950 MHz` as SM6125 Adreno 610's exact hardware ceiling (`980 MHz` step-test failed CP ringbuffer bringup at `gpu_cc_pll0 = 1.96 GHz`), calibrated for `18 W` QC (`9 V / 2 A`) and `15 W` USB-C (`5 V / 3 A`) supplies — delivering **`2.05×`** `duobench_d3d11` (`25.41 FPS`) and **`+21.8%`** higher `3DMark` Graphics (`15,845` vs `13,009`) than the old `Max Override` while staying strictly within **`PWM ≤ 80`** (`+2.74 dBA` DMIC2 over idle, `-1.8 dB` `7.4–8.0 kHz` prominence = zero cavity whine) with a `74 °C` CPU-first Soft-DVFS shield and live Plasma 6 charger-headroom pill. See [**`docs/GLOBAL_PERFORMANCE_LAB.md`**](docs/GLOBAL_PERFORMANCE_LAB.md) for the full 44-idea engineering backlog and A/B experiment ledger.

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
- **Hardware Support & Optimization:** [**Global Performance Lab & 44-Idea Manifesto**](docs/GLOBAL_PERFORMANCE_LAB.md) · [**6-Stage SM6125 CPU Architecture Lab**](docs/CPU_ARCHITECTURE_OPTIMIZATION_LAB.md) · [**3-Tier Gaming Architecture Philosophy**](docs/ARCHITECTURE_PHILOSOPHY.md) · [Documentation Index](docs/README.md) · [Hardware Map](docs/HARDWARE.md) · [Performance & Power](docs/PERFORMANCE.md) · [Plasma 6 & Input](docs/PLASMA.md) · [Kernel Port](docs/KERNEL.md) · [Game Streaming](docs/GAMING.md) · [Hardware A/B Benchmarks](docs/benchmarks/README.md)
- **Ongoing Work, Roadmap & Governance:** [Engineering Milestones & Roadmap](docs/MILESTONES.md) · [Subsystem State Ledger](docs/STATE.md) · [Full Changelog](CHANGELOG.md) · [Help Wanted](docs/HELP-WANTED.md) · [Contributing & PR Policy](CONTRIBUTING.md) · [Security Policy](SECURITY.md)
- **Install, Build, eMMC & Rescue Guides:** [Install Guide](docs/INSTALL.md) · [Image Build Guide](docs/BUILD.md) · [eMMC Dual-Boot Migration](docs/EMMC.md) · [Boot Chain & openABL](docs/BOOT.md) · [v0.1.0 Release Notes](docs/releases/v0.1.0.md)

---

## 📄 Licence

Project code, DuoStack apps, daemons, tooling, and documentation are licensed under **GPLv3** ([`LICENSE`](LICENSE); pre-2026-11-09 commits remain MIT). Kernel patches under [`kernel/patches/`](kernel/patches/) are **GPL-2.0**. Upstream firmware, openABL, console BIOS files, and third-party binaries keep their own licences and are not redistributed here.
