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
| **DuoSteam** | Sign into **Steam** via QR code to download and play Windows & indie games with automatic bidirectional Steam Cloud Sync, **13 native ARM64 Tier 1 engine families** (`JVM/libGDX`, `Godot 3.7`, `Godot 4.4`, `NW.js/HTML5` + `RPG Maker MV/MZ`, `LÖVE 2D`, `Mono/FNA`, `Ren'Py 8.6.2`, `Electron 35.7.5`, `HashLink 2.0.0` AArch64 IR-JIT, **`EasyRPG 0.8.1.1`**, **`ScummVM 2.9.0`**, **`AGS v3.6.3.17`** — `0%` x86 translation), a hardened `Wine 11.16 ARM64EC + FEX-2612 + /dev/ntsync + Cortex-A73 ARM64EC DXVK 2.7.1 (D3D8/9/10/11) + vkd3d-proton v2.14.1 (D3D12)` Tier 2 stack ([**3-Tier Gaming Philosophy**](docs/ARCHITECTURE_PHILOSOPHY.md)), save backups, and a bottom-screen PC trackpad & macro deck. | Steam · 13 Native ARM64 Engines · Hangover (Wine) · FEX-2612 / Box64 · ARM64EC DXVK & vkd3d-proton · DepotDownloader | [DuoSteam Guide](duostack/apps/duosteam/README.md) · [3-Tier Philosophy](docs/ARCHITECTURE_PHILOSOPHY.md) |
| **DuoSetup** | Connect your self-hosted servers, sign in once, and toggle which DuoStack apps appear on your launcher from one unified dashboard. | DuoStack clients · [OpenMobileGuac](https://github.com/testyfishy/OpenMobileGuac) | [DuoSetup Guide](duostack/apps/duosetup/README.md) |

<div align="center">
  <img src="docs/assets/showcase-duostack-suite.png" alt="DuoStack gallery showing DuoTube, DuoBooks, DuoManga, DuoRead, DuoSpot, and DuoSetup" width="100%" />
  <p><em>One cohesive Midnight Slate / Soft Dark interface across video, music, audiobooks, manga, novels, retro emulation, and PC gaming — see <a href="duostack/README.md"><strong>DuoStack Architecture</strong></a>.</em></p>
</div>

---

## ⚡ Performance & Engineering Highlights

Every optimization in DuoLinux is measured head-to-head on real **Retroid Pocket Duo Lite (`SM6125` · 4× Cortex-A73 + 4× Cortex-A53 · Adreno 610 · 5.3 GiB RAM)** hardware — keeping idle power and acoustics near zero while extracting near-theoretical silicon throughput from a `15–18 W` handheld envelope ([**Global Performance Lab**](docs/GLOBAL_PERFORMANCE_LAB.md) · [**6-Stage CPU Architecture Lab**](docs/CPU_ARCHITECTURE_OPTIMIZATION_LAB.md) · [full benchmarks & methodology](docs/PERFORMANCE.md) · [3-Tier Gaming Philosophy](docs/ARCHITECTURE_PHILOSOPHY.md)):

| Area | Before / Baseline | Live-Verified DuoLinux (**`7.2.11-nf-va48-a73` Clang ThinLTO** · **Clang ThinLTO+ICF+RELR `Mesa 26.3.1`** · **All 6 Silicon Levers Active**) | Measured Gain |
|---|---|---|---|
| **Always-on Duo daemons RSS / PSS** | `59.6 MiB` RSS (`55 MiB` PSS, Python 3) + `kaccess` `27 MiB` | **`14.5 MiB` RSS / `2.57 MiB` unique PSS** (C++20, `0` idle Python, `kaccess=0`) | **`-75.7%` RSS / `-95.3%` PSS** (`-72+ MiB` reclaimed) |
| **OS Idle & Full Cortex-A73 `4–7` Isolation** | `4.4%` IP · `452.9 /s` `IRQ 11` · daemons/IRQs/workqueues on `0–7` | **`0.00%`** IP · **`75.3 /s`** `IRQ 11` · **`51.9 °C` CPU / `50.6 °C` GPU (`0 RPM`)** · **`0`** bg daemons, SPIs, or workqueues (`0f`) on A73 `4–7` · `uclamp.max=40` (`-105 mW`) | **`-83.4%`** timer IRQs · **`-42%`** `CPU0` IRQs · **`52/52`** 2× reboot persist |
| **6-Stage + Novel + Phase 2B + All-6 Silicon Levers (`PRE → All-6 Final`)** | `28.8 µs` EL3 SMC syscalls · `133,121` dead `paciasp` NOPs · `547 MHz` stuck CPU BIMC · `0` DT cache sizes · mTHP off · static `1804 MHz` Balanced · stock Wine/Box64/Mesa | **Lean Clang 21.1.8 ThinLTO `7.2.11-nf-va48-a73`** (`-mtune=cortex-a73`, `0` dead `paciasp` NOPs, `+COMPAT_VDSO`, `-74.3%` modules) · **`C4-1` `nospectre_v2 ssbd=force-off`** *(1-cmd [`toggle-spectre-v2.sh`](toolkit/kernel/toggle-spectre-v2.sh) + `duolinux-hardened.conf`)* · **`C1-5` Kryo-260 DT caches** · **`C2-5` decoupled `qcom-bwmon` (`547↔1804.8 MHz` auto)** · **Hybrid mTHP `2M+512K+64K=always`** · **`PREEMPT_LAZY` + `NO_PLACE_LAG` + `teo`** · **`L5-V4` Balanced `2016 MHz` quiet boost (`+4.95%` burst @ `pwm=0`)** · **`L2-V1` `libduo_winetopo.so` A53 async offload** | **`122.5×`** `getpid()` (`235 ns`) · **`18.8×`** `pipe` (`6.87 µs`) · **`35.9×`** `eventfd` · **`-61.4%`** `64 MB` ptr-chase (`147.9 ns` **auto!**) · **`76.4×`/`27.6×`** `64 MB` page faults · **`7.99×`** LZ4 / **`2.54×`** zstd decomp · **`8.42×`** `malloc 4T` mixed · **`-51.3%`** Python startup (`67.8 ms`) · **`+25.3%`** `memcpy 64K` · **`-35.0%`** suite wall time |
| **Kernel + initrd boot / Verification Gates** | `17.96 s` (`39-bit VA`) | **`2.76 s`** (`systemd-analyze`) · **`7.2.11-nf-va48-a73`** (Clang ThinLTO + `phase2b.dtb` + `0096` `10 ms` boost, `/mnt/boot` `ro`, `duolinux-prev-va48.conf` fallback) · **`23/23` Health + `52/52` 2× Cold-Reboot Persistence PASS** | **`6.51×`** faster boot (`tainted=0`, `0` faults) |
| **Adreno 610 `vkpeak` (`950 MHz`, Clang ThinLTO `Mesa 26.3.1`)** | `56.78` fp32-s / `44.93` v4 / `0` fp16 / `0.24` d2h / `1.18 GB/s` d2d (`25.0.7`) | **`60.50 GFLOPS`** (`99.5%` peak) · **`115.53 GFLOPS`** FP16 · **`59.21 GIOPS`** INT16 · **`334.79 GIOPS`** DP4A · **`5.23` h2h / `5.02` h2d / `0.51` d2h (`2.13×`) / `4.37 GB/s` d2d** · **`.rela.dyn -94.5%` (`1,232→67.6 KB` via LLD ICF+`DT_RELR`)** | **NEW `115.5` FP16 · `3.70×`** d2d · **`2.13×`** d2h · **`-94.5%`** Mesa relocs |
| **`vkmark 2025.01` / `glmark2` (`phong`, All-6 Final)** | `333` (`25.0.7`) / `95 FPS` (`26.3.1` stock) | **`glmark2` on-screen `phong 630 FPS` (`Score 629`)** (NL-inhibited) / `154 FPS` (NL-active) · `336` full-scale (`+1.8%`) / `490` (`800×600`) off-screen · **`vkmark`** ABBA `474` (`clear 822–851 FPS`, `1,250` Bal unscaled `1280×720`, `0` faults) | **`6.6×`** GLES `phong` · **`+41.6%`** `vkmark clear` |
| **Native ARM64EC `DXVK 2.7.1` & `vkd3d-proton v2.14.1` (`duobench`)** | `10.77 FPS` Old Bal · `12.39` Old Max · `3,991 ms` init · `65.4 FPS` x64 D3D9 · no ARM64EC D3D12 | **`duobench_d3d11` `25.35` Bal / `25.37` Max** (`p50 39.3–39.5 ms`, **`init 605 ms` Bal / `610 ms` Max!**) · **ARM64EC D3D9 `137.1 FPS` (`p50 3.56 ms`)** · **ARM64EC `vkd3d` `duobench_d3d12` `2,651 FPS` (`p50 0.34 ms`, `0` faults)** | **`6.59×` faster D3D11 init** · **`2.10×` D3D9 FPS** · **NEW native D3D12!** |
| **`3DMark Ice Storm` (`Wine 11.16 + FEX-2612 + libduo_winetopo.so L2-V1 + /dev/ntsync`)** | `8,755` (`Gfx 9,549`) · PRE Bal `12,471` (`Phys 7,245`) · PRE Max `13,221` (`Phys 8,468`) | **Max `15,335`** (**`Gfx 15,984`**, **`Phys 13,430` / `42.64 FPS`**, `GT1 70.2 / GT2 68.8`) · **Bal `14,795–15,004`** (**`Gfx 16,024–16,089`**, **`GT2 69.04`**, `Phys 11,666–12,140`, `PWM 66–68` quiet!) | **`+75.2%`** vs early · **`+58.6%`** Max / **`+61–67%`** Bal Physics vs PRE (`0` faults) |
| **`FINAL FANTASY VI` (Tier 2 Wine/`FEX-2612`/`L2-V1` A53 Offload/DXVK, `Balanced`)** | `6.52` Title / `1.90` Narshe · `58.84` (`FEX-2608` Wayland `0.5×`) | **Wayland `0.5×` `58.1–61.8 FPS` med (`+24.2%` cold avg via `L2-V1`, `XB24` UBWC QSEED3 `540×960→1080×1920` direct scanout, `0.20%` KWin GPU, `0` MangoHud crashes)** · Narshe `43.7–45.8 FPS` med | **Locked 60 Hz (`0` faults)** · **`-66%` KWin GPU** |
| **Tier 1 Native ARM64 Steam Runtimes (`13` families)** | x86 Wine/FEX overhead | **CrossCode `59.82 FPS`** (`0.00%` KWin) · **Brotato `96.6`/`116.8` FPS** · **13 engines (`0%` x86): JVM/libGDX, Godot 3/4, NW.js/RPGM MV/MZ, LÖVE 2D, Mono/FNA, Ren'Py `8.6.2`, Electron `35.7.5`, HashLink `2.0.0`, `EasyRPG 0.8.1.1` (`-30%` CPU), `ScummVM 2.9.0` (`2.0%` CPU, `0.0%` KWin), `AGS v3.6.3.17` (`49.8 MiB`)** | **`0%`** x86 translation · **`10 → 13`** engine families |
| **Azahar 3DS (`2×`, native ARM64, `Balanced`)** | `26.2–26.6 FPS` (`99.8%` GPU) · `39.1–41.1%` GPU / `19.4%` KWin (`EXP-17`) | **`59.81–59.95` med** (`lenny` **`25.53%` GPU**, **`58.43` 1% low**, **`SD 0.16 ms`**; `toon` `27.59%` GPU, **both `0.00%` KWin GPU `XR24`/`XB24` UBWC**) · `fillrate_drs` `60.12`/`59.79` | **`+128%`** FPS · **`-57%` `lenny` SD** · **`-100%` KWin** |
| **Dreamcast (`Flycast` Vulkan, `Balanced`)** | `23.2` SSBO OIT / `20.4` `2×` / `34.9%` KWin | **`46.02` med** (`ridgeline 1×`, **`27.2%` GPU**) · **`48.8–51.7` med** GMEM OIT (`Gravity Wave` `47.4–52.6`) · **`36.6–39.3` med** `2× HD` — **all `0.00%` KWin GPU (`XB24` UBWC `plane-0`)** | **`2.1–2.2×`** OIT · **`1.8–1.9×`** `2×` · **`-100%` KWin** |
| **PPSSPP (`v1.20.4`, Vulkan + `jemalloc` + `uclamp=640`, `Balanced`)** | `27.4 FPS` `3×` / `98.6%` GPU · `41.7/52.6%` (`25.0.7`) | **`2×` & `3×` `59.82 FPS` locked** (**`p99 16.74–16.75 ms`**, **`59.75` 1% low**, **`SD 0.01 ms`**, **`23.0%/31.1%` GPU**, **`0.00%` KWin GPU** `XR24`/`XB24` UBWC) | **`2.19×`** FPS · **`-41–46%` GPU** · **`SD 0.01 ms`** |
| **`melonDS DS` (3-pass PGO+LTO + HW CRC32)** | `27.6–28.0 FPS` 3D | **`60.86 avg / 60.34 med FPS`** *Delve 3D* (`45.16` 1% low, **`3.81%` GPU**, **`0.00%` KWin**) · **`40.6–45.0 FPS`** dual-screen split (`98.9%` `DP-1` skip) | **`+45–63%`** 3D FPS · zero regression |
| **19-Console Expanded Lineup (GC/Wii · PS1/PS2 · Vita · Sega)** | Untested / unconfigured (`uclamp=384`) | **Unified `uclamp=640`** across **GameCube/Wii** `60 VPS` (`Dolphin`), **PS1** `60.0 FPS` (`2×` PGXP), **PS2** **`ARMSX2 3.0.1` `59.98` med (`21.76%` GPU `-35.9%`, `0.00%` KWin, `6.99%` KWin CPU)** + **`Play!` HLE `59.70` med (`47.7%` GPU)**, **PS Vita `Vita3K`** **`1×`/`2×` `60.09/60.06` med (`59.15` 1% low, `SD 0.09 ms`, `19.1%/46.3%` GPU `-47%/-23%`, `0.28%` KWin `-98.8%`, `XB24` UBWC `plane-0`)**, **NES/MD/32X/SMS/GG** `59–60 FPS`, **Saturn** `54.1` med | **19/19 live-tested**, **`0` GPU faults** |
| **Global Fullscreen Direct Scanout (`Mesa 26.3.1` `0004` `A6XX_2D`)** | KWin `AR30` GPU rotation (`19–67%` KWin GPU) | **`plane-0` `XR24`/`XB24` UBWC direct scanout (`0.00–0.28%` KWin GPU)** across `ARMSX2` (`17.2→0.00%`), `Vita3K` (`22–24→0.28%`), `Azahar` (`19.4→0.00%`), `PPSSPP`, `RetroArch`, `FF6` QSEED3 (`24.4→0.20%`), and `libmpv2` (`59.1/44.6→0.00%`) | **`-99–100%` KWin GPU** · `0` faults · `0` double-rotation |
| **`1080p30` & `1080p60` Video (`libmpv2` `waylandvk` + `/etc/mpv/mpv.conf`)** | Software decode / `855` VO drops @ `1080p60` (`EXP-17`) | **`1080p30` `30.00 FPS` (`0` drops, Venus HW, `4.79%` KWin CPU `-37.5%`)** · **`1080p60` `60.00 FPS` med (`0` dec / `0` VO drops)** · **BOTH `plane-0` `XR24` UBWC `0.00%` KWin GPU, `0 RPM` cold** | **`-100%` drops** · `0.00%` KWin · **`-37.5%`** KWin CPU |
| **DuoStack Native Apps (`-O3 -march=armv8-a+crc+crypto -flto=auto`)** | `-O2` (SQLite 2K `768 ms`) · Novel `duosteam` `34.08 s` | **`duosteam-selftest 11/11 PASS` (`30.06 s`**, **`zstd 19 ms`**, **`PeInspector 0.87–1.33 ms`** w/ 13-engine guards) · **`duoretroid-selftest 9/9 PASS` (`3.58 s`)** | **`-38.7%`** `zstd` (`31→19 ms`) · **`duoretroid -9.1%`** |

> [!NOTE]
> **Spectre v2 / v4 Security Opt-In (`C4-1`):** DuoLinux's default handheld boot entry enables `nospectre_v2 ssbd=force-off` to eliminate Cortex-A73's `28.8 µs` EL3 TrustZone SMC trap (`121.9×` faster syscalls, `+35.5–35.8%` gaming Physics). If you browse untrusted websites and want full EL3 branch-predictor & SSBD hardening, run **`toolkit/kernel/toggle-spectre-v2.sh --on`** (1 command, safe atomic `ro` boot partition toggle) or boot the untouched **`duolinux-hardened.conf`** fallback entry.

- **OS-Wide `7.2.11-nf-va48-a73` (Clang ThinLTO) + Clang ThinLTO+ICF+RELR `Mesa 26.3.1` + Global `A6XX_2D` Direct Scanout + Full A73 `4–7` Isolation Out of the Box:** Custom lean Cortex-A73 Clang 21.1.8 ThinLTO kernel (`0` dead `paciasp` NOPs vs `133,121` before, `+COMPAT_VDSO`, `-74.3%` modules, `48-bit VA`, native `/dev/ntsync`, `0096` `10 ms` submit-boost, `phase2b.dtb` Kryo-260 caches + decoupled `qcom-bwmon` BIMC, untouched `duolinux-prev-va48.conf` & `duolinux-hardened.conf` fallbacks), full Cortex-A73 `4–7` CPU isolation (`system.slice` + 21 user background drop-ins + `duo-irq-affinity` pinning all 53 SPIs, `11/11` workqueues `0f`, and `48/48` movable kthreads to A53 `0–3`), isolated `/opt/mesa-a610` (Clang 21.1.8 `-O3` ThinLTO + LLD `--icf=safe` + `DT_RELR` `-94.5%` relocs, `storage_16bit` FP16/INT16, `THREAD128` FS + `0003`, `0002` `multiViewport`, and `0004` global `A6XX_2D` pre-rotated Wayland direct scanout at `0.00%` KWin GPU), native ARM64EC `DXVK 2.7.1` (`d3d8`/`d3d9`/`d3d10core`/`d3d11`/`dxgi`) + `vkd3d-proton v2.14.1` (`d3d12`/`d3d12core`) cross-built `-O3 -mcpu=cortex-a73`, zero-`dlsym` `libduo_winetopo.so` (`DUO_A53_OFFLOAD=1` async offload), Cortex-A73 `FEX-2612`, global `/etc/drirc`, `/etc/mpv/mpv.conf`, hybrid mTHP (`2M+512K+64K=always`) + `MGLRU` + `PREEMPT_LAZY` + `teo`, and the zero-idle-CPU **Global Fullscreen NightLight Guard** (`-78–88%` KWin GPU).
- **Quiet-First `Balanced` Default (`L5-V4` Thermal-Gated `2016 ↔ 1804.8 MHz` A73 / `950 MHz` Verified GPU Ceiling · `≤ 80 PWM` Zero-Whine):** Reclaims full **`2016 MHz` burst turbo (`+4.95%` burst CPU at `pwm=0`, `605 ms` `duobench_d3d11` init)** for all cool-cruise gaming (`<68 °C`: `FF6`, `PPSSPP`, `Azahar`, shader/app load), stepping smoothly to `1804.8 MHz` in `2.0 s` (`68/64 °C`) and `1536 MHz` (`74/70 °C` CPU-first shield) under sustained 4-core load while leaving Adreno 610 uncapped at its verified `950 MHz` ceiling and keeping the blower strictly below `PWM ≤ 80` (zero `7.4–8.0 kHz` cavity whine). See [**`docs/GLOBAL_PERFORMANCE_LAB.md`**](docs/GLOBAL_PERFORMANCE_LAB.md) and [**`docs/CPU_ARCHITECTURE_OPTIMIZATION_LAB.md`**](docs/CPU_ARCHITECTURE_OPTIMIZATION_LAB.md) for the complete 44-idea backlog, 6-lever A/B decision matrix, and 5-way progression ledger.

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
