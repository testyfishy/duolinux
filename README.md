<div align="center">

<img src="docs/assets/hero-banner.jpg" alt="DuoLinux — Debian 13 and KDE Plasma 6 for the Retroid Pocket Duo Lite" width="100%" />

# DuoLinux

### A fast, daily-drivable Linux OS & 9-app dual-screen suite for the **Retroid Pocket Duo Lite**

[![Debian 13 trixie](https://img.shields.io/badge/Debian-13%20trixie%20arm64-A81D33?style=flat-square&logo=debian&logoColor=white)](docs/BUILD.md)
[![KDE Plasma 6](https://img.shields.io/badge/KDE%20Plasma-6%20Wayland-1D99F3?style=flat-square&logo=kdeplasma&logoColor=white)](docs/PLASMA.md)
[![Hardware Verified](https://img.shields.io/badge/Health%20Gate-23%2F23%20PASS-00C853?style=flat-square)](toolkit/duo-health-check.sh)
[![Global Persistence](https://img.shields.io/badge/2x%20Reboot%20Persistence-52%2F52%20PASS-00C853?style=flat-square)](toolkit/verify-global-persistence.sh)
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

| Area | Before / Baseline | Live-Verified DuoLinux (`7.2.11-nf-va48` · Baked `Mesa 26.3.1` · 6-Stage + Novel + Phase 2B Boot/DTB) | Measured Gain |
|---|---|---|---|
| **Always-on Duo daemons RSS / PSS** | `59.6 MiB` RSS (`55 MiB` PSS, Python 3) + `kaccess` `27 MiB` | **`14.5 MiB` RSS / `2.57 MiB` unique PSS** (C++20, `0` idle Python, `kaccess=0`) | **`-75.7%` RSS / `-95.3%` PSS** (`-72+ MiB` reclaimed) |
| **OS Idle & Full Cortex-A73 `4–7` Isolation** | `4.4%` IP · `452.9 /s` `IRQ 11` · daemons/IRQs/workqueues on `0–7` | **`0.00%`** IP · **`75.3 /s`** `IRQ 11` · **`51.9 °C` CPU / `50.6 °C` GPU (`0 RPM`)** · **`0`** bg daemons, SPIs, or workqueues (`0f`) on A73 `4–7` · `uclamp.max=40` (`-105 mW`) | **`-83.4%`** timer IRQs · **`-42%`** `CPU0` IRQs · **`52/52`** 2× reboot persist |
| **6-Stage + Novel + Phase 2B CPU Pipeline (`PRE → Phase 2B Final`)** | `28.8 µs` EL3 SMC syscalls · `547 MHz` stuck CPU BIMC · `0` DT cache sizes · mTHP off · `menu`/`PREEMPT_FULL` · `zram zstd` · stock `glibc`/`Box64`/Wine 8-core topo · `-O2` apps | **`C4-1` `nospectre_v2 ssbd=force-off`** *(1-cmd [`toggle-spectre-v2.sh`](toolkit/kernel/toggle-spectre-v2.sh) + untouched `duolinux-hardened.conf` fallback)* · **`C1-5` Kryo-260 DT cache sizes (`32K/64K/512K/1M`)** · **`C2-5` decoupled `1b8e200.pmu` `qcom-bwmon` (`547↔1804.8 MHz` auto)** · **Hybrid mTHP `2M+512K+64K=always` + `shmem=within_size`** · **`PREEMPT_LAZY` + `NO_PLACE_LAG` + `teo` + asymmetric A73 `cpuidle`** · **`zram lz4+zstd`** · **global `GLIBC_TUNABLES`** · **`libduo_winetopo.so`** · **`Box64 DF=0`** · **`-O3`+LTO** | **`121.9×`** `getpid()` (`236 ns`) · **`38.7×`** `eventfd` (`11.7 µs`) · **`18.2×/3.6×`** `pipe` · **`-61.3%`** `64 MB` ptr-chase (`148.0 ns` **auto!**) · **`76.6×`/`27.6×`** `64 MB` page faults · **`7.97×`** LZ4 decomp · **`8.29×`** `malloc 4T` mixed · **`-50.9%`** Python startup · **`-50.7%`** JSON · **`-31.8%`** SQLite · **`-6.0%`** Box64 (`1982 ms`) · **`-35.1%`** total suite wall time |
| **Kernel + initrd boot / Verification Gates** | `17.96 s` (`39-bit VA`) | **`2.76 s`** (`systemd-analyze`) · **`7.2.11-nf-va48`** (`48-bit VA` + `phase2b.dtb` + `0096` `10 ms` boost, `/mnt/boot` `ro`) · **`23/23` Health + `52/52` 2× Cold-Reboot Persistence PASS** | **`6.51×`** faster boot (`tainted=0`, `0` faults) |
| **Adreno 610 `vkpeak` (`950 MHz`, Post-Phase-2B)** | `56.78` fp32-s / `44.93` v4 / `0` fp16 / `0.24` d2h / `1.18 GB/s` d2d (`25.0.7`) | **`60.50 GFLOPS`** (`99.5%` peak) · **`115.53 GFLOPS`** FP16 · **`59.21 GIOPS`** INT16 · **`334.79 GIOPS`** DP4A · **`5.23` h2h / `5.02` h2d / `0.51` d2h (`2.13×`) / `4.37 GB/s` d2d** | **NEW `115.5` FP16 · `3.70×`** d2d · **`2.13×`** d2h · **`+31.7%`** vec4 |
| **`vkmark 2025.01` / `glmark2` (`phong`, Post-Phase-2B)** | `333` (`25.0.7`) / `95 FPS` (`26.3.1` stock) | **`vkmark` `clear 822–851 FPS`** (`+36.8–41.6%` vs `601`; `539` pre-0004 / `454` post-0004) · **`glmark2` `phong` `596–610 FPS`** (NL-inhibited) / **`154 FPS`** (NL-active) · `390` off-screen (`0` faults) | **`+41.6%`** `vkmark clear` · **`+62.1%`–`6.4×`** GLES `phong` |
| **`duobench_d3d11` (`Balanced` `1804/950` & `Max`)** | `10.77 FPS` Old Bal · `12.39` Old Max · `3,991 ms` init | **`25.31–25.41 FPS`** sustained (`p50 39.5 ms`, `p99 40.5 ms`, **`init 850 ms` Bal / `787 ms` Max**, **`PWM 65 avg / 80 max`** 60 s soak, zero whine) | **`+135%`** vs Old Bal (**`2.05×` Old Max**) · **`4.7–4.9×`** faster init! |
| **`3DMark Ice Storm` (`Wine 11.16 + FEX-2612 + libduo_winetopo.so + /dev/ntsync`)** | `8,755` (`Gfx 9,549`) · PRE Bal `12,471` (`Phys 7,245`) · PRE Max `13,221` (`Phys 8,468`) | **Max `15,297`** (**`Gfx 15,950`**, **`Phys 13,382` / `42.48 FPS`**, `GT1 70.2 / GT2 68.5`) · **Bal `14,890`** (**`Gfx 15,982`**, **`Phys 12,017` / `38.15 FPS`**, `GT1 70.4 / GT2 68.6` — **Balanced beats Novel Max by `+1,035` pts!**) | **`+74.7%`** vs early · **`+65.9%`** Bal / **`+58.0%`** Max Physics vs PRE (`0` faults) |
| **`FINAL FANTASY VI` (Tier 2 Wine/`FEX-2612`/`libduo_winetopo.so`/DXVK, `Balanced`)** | `6.52` Title / `1.90` Narshe · `58.84` (`FEX-2608` Wayland `0.5×`) | **Wayland `0.5×` `60.59–61.76 FPS` med (`p50 16.3–16.5 ms`, `XB24` UBWC QSEED3 `540×960→1080×1920` direct scanout, `0.39–0.59%` KWin GPU, `GPU 57.0 °C`)** · Narshe `43.7–45.8 FPS` med | **Locked 60 Hz (`0` faults)** · **`+48–55%`** vs Old Bal |
| **Tier 1 Native ARM64 Steam Runtimes (10 families)** | x86 Wine/FEX overhead | **CrossCode `59.82 FPS`** (`p50 16.72 ms`, `0.00%` KWin) · **Brotato `96.59` med / `116.78` avg FPS** (`83.26` 1% low, `257` menu uncapped) · **10 engines (`0%` x86): JVM/libGDX, Godot 3/4, NW.js/RPG Maker MV/MZ, LÖVE 2D, Mono/FNA, Ren'Py `8.6.2`, Electron `35.7.5`, HashLink `2.0.0` AArch64 IR-JIT** | **`0%`** x86 translation · display-locked |
| **Azahar 3DS (`2×`, native ARM64, `Balanced`)** | `26.2–26.6 FPS` (`99.8%` GPU) · `39.1–41.1%` GPU / `19.4%` KWin (`EXP-17`) | **`59.88` med** (`lenny`, **`25.87%` GPU**, `SD 0.37 ms`) · **`59.95` med** (`toon`, **`27.59%` GPU**, `SD 0.30 ms`, **both `0.00%` KWin GPU `XB24` UBWC**) · **`60.12` avg / `59.79` med** (`fillrate_drs`) | **`+128%`** FPS · **`-33–34%` total GPU** · **`-100%` KWin** |
| **Dreamcast (`Flycast` Vulkan, `Balanced`)** | `23.2` SSBO OIT / `20.4` `2×` / `34.9%` KWin | **`46.02` med** (`ridgeline 1×`, **`27.2%` GPU**) · **`48.8–51.7` med** GMEM OIT (`Gravity Wave` `47.4–52.6`) · **`36.6–39.3` med** `2× HD` — **all `0.00%` KWin GPU (`XB24` UBWC `plane-0`)** | **`2.1–2.2×`** OIT · **`1.8–1.9×`** `2×` · **`-100%` KWin** |
| **PPSSPP (`v1.20.4`, Vulkan + `jemalloc` + `uclamp=640`, `Balanced`)** | `27.4 FPS` `3×` / `98.6%` GPU · `41.7/52.6%` (`25.0.7`) | **`2×` & `3×` `59.82 FPS` locked** (**`p99 16.75–16.76 ms`**, **`59.66/59.69` 1% low**, **`SD 0.01 ms`**, **`22.5%/31.1%` GPU**, **`0.00%` KWin GPU** `XB24` UBWC, `190.8 MiB` RSS) | **`2.19×`** FPS · **`-41–46%` GPU** · **`SD 0.01 ms`** |
| **`melonDS DS` (3-pass PGO+LTO + HW CRC32)** | `27.6–28.0 FPS` 3D | **`60.86 avg / 60.34 med FPS`** *Delve 3D* (`45.16` 1% low, **`3.81%` GPU**, **`0.00%` KWin**) · **`40.6–45.0 FPS`** dual-screen split (`98.9%` `DP-1` skip) | **`+45–63%`** 3D FPS · zero regression |
| **19-Console Expanded Lineup (GC/Wii · PS1/PS2 · Vita · Sega)** | Untested / unconfigured (`uclamp=384`) | **Unified `uclamp=640`** across **GameCube/Wii** `60 VPS` (`Dolphin`), **PS1** `60.0 FPS` (`2×` PGXP), **PS2** **`ARMSX2 3.0.1` `59.98` med (`21.76%` GPU `-35.9%`, `0.00%` KWin, `6.99%` KWin CPU)** + **`Play!` HLE `59.70` med (`47.7%` GPU)**, **PS Vita `Vita3K`** **`1×`/`2×` `60.09/60.06` med (`59.15` 1% low, `SD 0.09 ms`, `19.1%/46.3%` GPU `-47%/-23%`, `0.28%` KWin `-98.8%`, `XB24` UBWC `plane-0`)**, **NES/MD/32X/SMS/GG** `59–60 FPS`, **Saturn** `54.1` med | **19/19 live-tested**, **`0` GPU faults** |
| **Global Fullscreen Direct Scanout (`Mesa 26.3.1` `0004` `A6XX_2D`)** | KWin `AR30` GPU rotation (`19–67%` KWin GPU) | **`plane-0` `XR24`/`XB24` UBWC direct scanout (`0.00–0.28%` KWin GPU)** across `ARMSX2` (`17.2→0.00%`), `Vita3K` (`22–24→0.28%`), `Azahar` (`19.4→0.00%`), `PPSSPP`, `RetroArch`, `FF6` QSEED3 (`540×960→1080×1920`), and `libmpv2` (`59.1/44.6→0.00%`) | **`-99–100%` KWin GPU** · `0` faults · `0` double-rotation |
| **`1080p30` & `1080p60` Video (`libmpv2` `waylandvk` + `/etc/mpv/mpv.conf`)** | Software decode / `855` VO drops @ `1080p60` (`EXP-17`) | **`1080p30` `30.00 FPS` (`0` drops, Venus HW, `4.79%` KWin CPU `-37.5%`, `56.1 °C`)** · **`1080p60` `60.00 FPS` med (`0` dec drops, `59.6 °C`)** · **BOTH `plane-0` `XR24` UBWC `0.00%` KWin GPU, `0 RPM` cold** | **`-99.8%` `1080p60` drops** · `0.00%` KWin · **`-37.5%`** KWin CPU |
| **DuoStack Native Apps (`-O3 -march=armv8-a+crc+crypto -flto=auto`)** | `-O2` (SQLite 2K `768 ms`) · Novel `duosteam` `34.08 s` / `PeInspector 3.57 ms` | **`duosteam-selftest 11/11 PASS` (`28.08 s`**, **`PeInspector 0.87 ms`**, **`zstd 31 ms`**) · **`duoretroid-selftest 9/9 PASS` (`3.68 s`)** | **`-17.6%`** `duosteam` · **`4.10×`** `PeInspector` · **`-32.6%`** `zstd` |

> [!NOTE]
> **Spectre v2 / v4 Security Opt-In (`C4-1`):** DuoLinux's default handheld boot entry enables `nospectre_v2 ssbd=force-off` to eliminate Cortex-A73's `28.8 µs` EL3 TrustZone SMC trap (`121.9×` faster syscalls, `+35.5–35.8%` gaming Physics). If you browse untrusted websites and want full EL3 branch-predictor & SSBD hardening, run **`toolkit/kernel/toggle-spectre-v2.sh --on`** (1 command, safe atomic `ro` boot partition toggle) or boot the untouched **`duolinux-hardened.conf`** fallback entry.

- **OS-Wide `7.2.11-nf-va48` + `Mesa 26.3.1` + Global `A6XX_2D` Direct Scanout + Full A73 `4–7` Isolation Out of the Box:** True 48-bit ARM64 userspace VA (`CONFIG_ARM64_VA_BITS=48`), native `/dev/ntsync`, in-kernel `0096` `10 ms` Adreno 610 `devfreq` submit-boost (`5×` faster clock ramp), zero-OC `950mhz-ddrbw.dtb` lower-OPP LPDDR4X bandwidth boost (`600 → 1555`, `745 → 1804 MHz` DDR, `+9.8%` `copy-d2d` @ `600 MHz`), full Cortex-A73 `4–7` CPU isolation (`system.slice` + 21 user background drop-ins + `duo-irq-affinity` pinning all 53 peripheral SPIs, 11/11 kernel workqueues `0f`, and 48/48 movable housekeeping kthreads to LITTLE A53 `0–3`), isolated `/opt/mesa-a610` (`Mesa 26.3.1` Turnip + Freedreno with 35-reg A610 context-init, **`storage_16bit`** FP16/INT16 unlock, **`supports_double_threadsize`** `THREAD128` fragment waves + [`0003`](patches/mesa/0003-freedreno-a610-cs-wave-cntl-quirk-26.3.1.patch) compute wave-control quirk, [`0002`](patches/mesa/0002-turnip-a610-multiviewport-26.3.1.patch) DXVK `multiViewport`, and [`0004`](patches/mesa/0004-wsi-wayland-a6xx-2d-prerotate-direct-scanout-26.3.1.patch) **global `A6XX_2D` hardware pre-rotated Wayland direct scanout** delivering `0.00%` KWin GPU across fullscreen Vulkan apps & video), zero-warning [`/etc/drirc`](overlay/etc/drirc) (`tu_autotune_algorithm=bandwidth`), system-wide [`60-duo-gpu.conf`](overlay/etc/environment.d/60-duo-gpu.conf) + [`duo-gpu.sh`](overlay/etc/profile.d/duo-gpu.sh), Cortex-A73 tuned **`FEX-2612`** + global [`/etc/fex-emu/Config.json`](overlay/etc/fex-emu/Config.json) (`DynamicL1Cache=0`, `MaxInst=500`, `SMCChecks=mtrack`, `VolatileMetadata=1`, symlinked to `/usr/local/share/fex-emu/Config.json`), global [`/etc/mpv/mpv.conf`](overlay/etc/mpv/mpv.conf) (`waylandvk` direct scanout + Venus `v4l2m2m-copy` + `[duo-highfps-1080p60]` auto-profile), eMMC dirty-writeback cap (`32/128 MiB`), `THP=madvise` + `MGLRU` + `schedutil` `500 µs` fast-ramp ([`99-duo-mm-perf.conf`](overlay/etc/tmpfiles.d/99-duo-mm-perf.conf)), Android-style `uclamp_min` (`384`/`512`), `/dev/cpu_dma_latency = 50 µs`, and a zero-idle-CPU **Global Fullscreen NightLight Guard** (`duo-fullscreen-nightlight`, **`-78–88%`** KWin GPU overhead on every fullscreen app).
- **Quiet-First `Balanced` Default (`1804.8 MHz` A73 / `950 MHz` Verified GPU Ceiling · `≤ 80 PWM` Zero-Whine):** Empirically verified `950 MHz` as SM6125 Adreno 610's exact hardware ceiling (`980 MHz` step-test failed CP ringbuffer bringup at `gpu_cc_pll0 = 1.96 GHz`), calibrated for `18 W` QC (`9 V / 2 A`) and `15 W` USB-C (`5 V / 3 A`) supplies — delivering **`2.05×`** `duobench_d3d11` (`25.31–25.41 FPS`), **`+30.8%`** higher `3DMark Ice Storm` Overall (`14,890` vs `11,388`), and **`+22.9%`** higher Graphics (`15,982` vs `13,009`) than the old `Max Override` while staying strictly within **`PWM ≤ 80`** (`+2.74 dBA` DMIC2 over idle, `-1.8 dB` `7.4–8.0 kHz` prominence = zero cavity whine) with a `74 °C` CPU-first Soft-DVFS shield and live Plasma 6 charger-headroom pill. See [**`docs/GLOBAL_PERFORMANCE_LAB.md`**](docs/GLOBAL_PERFORMANCE_LAB.md) for the full 44-idea engineering backlog and A/B experiment ledger.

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
