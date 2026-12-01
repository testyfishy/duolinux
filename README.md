<div align="center">

<img src="docs/assets/hero-banner.jpg" alt="DuoLinux — Debian 13 + KDE Plasma 6.3 Wayland for the Retroid Pocket Duo Lite" width="100%" />

# DuoLinux

### Purpose-built Debian 13 + KDE Plasma 6.3 Wayland OS & native dual-screen C++20 app suite for the **Retroid Pocket Duo Lite**

[![Debian 13 trixie](https://img.shields.io/badge/Debian-13%20trixie%20arm64-A81D33?style=flat-square&logo=debian&logoColor=white)](docs/BUILD.md)
[![KDE Plasma 6.3](https://img.shields.io/badge/KDE%20Plasma-6.3%20Wayland-1D99F3?style=flat-square&logo=kdeplasma&logoColor=white)](docs/PLASMA.md)
[![Kernel 7.2.11-nf](https://img.shields.io/badge/Linux-7.2.11--nf-FCC624?style=flat-square&logo=linux&logoColor=black)](docs/KERNEL.md)
[![Mesa 25.0.7 A610](https://img.shields.io/badge/Mesa-25.0.7%20Adreno%20610-2E7D32?style=flat-square)](docs/benchmarks/MESA-A610.md)
[![Health Check](https://img.shields.io/badge/Health%20Gate-23%2F23%20PASS-00C853?style=flat-square)](toolkit/duo-health-check.sh)
[![License: GPLv3](https://img.shields.io/badge/License-GPLv3-blue?style=flat-square)](LICENSE)

[Quick Start](#-quick-start) · [Built for Dual Screens](#-built-for-dual-screens) · [DuoStack Apps](#-duostack--9-native-c20-dual-screen-apps) · [System Polish](#-handheld-ergonomics--system-polish) · [Benchmarks](#-performance--hardware-highlights) · [Docs](docs/README.md)

</div>

---

**DuoLinux** turns the **Retroid Pocket Duo Lite** (`Qualcomm SM6125`, dual AMOLED-tuned panels, built-in gamepad, `5.3 GiB` LPDDR4X) into a fast, daily-drivable Linux handheld desktop — booting in **`2.975 s`** (kernel + initrd) from internal eMMC (`LINUXROOT`) while keeping Android intact alongside an independent rescue microSD.

- **True Dual-Screen UX:** Vblank-synced `DSI-1` top *Stage* (`59.8121 Hz`) + `DP-1` bottom *Deck* (`59.8123 Hz`, HW cursor `plane-2`), icon-free top desktop, rearrangeable **9-app bottom touch grid**, and automatic KWin Wayland window routing.
- **Native C++20 Stack — Zero Python Bloat:** 9 dual-screen **DuoStack** Qt 6 / OpenGL ES / `libmpv2` media, reader, retro & Windows/Steam gaming apps, custom Gboard-style Wayland OSK with **real-time offline streaming Zipformer voice dictation & LRA haptics**, pure **AMOLED Black `DuoLite Control`**, and `14.2 MiB` total system daemon RSS.
- **Full Hardware Enablement:** Adreno 610 (`Mesa 25.0.7` OpenGL 4.6 / Vulkan 1.4), Venus `AR50` 1080p HW video decode/encode, 5 GHz VHT Wi-Fi + Tailscale TUN, calibrated Q6DSP speakers & built-in DMIC, dynamic DDR bandwidth scaling, and 80% hardware charge-limit passthrough.
- **Measured, Not Guessed:** **`PASS=23 WARN=0 FAIL=0`** on [`duo-health-check.sh`](toolkit/duo-health-check.sh), **`0`** failed systemd units, **`0`** DPU errors/underruns, **`0.00 ctx/s`** idle `InputPlumber`, and **`0 RPM`** silent idle fan.

---

## 🖥️ Built for Dual Screens

DuoLinux treats the Duo Lite's two displays as one cohesive handheld interface instead of two competing monitors: the top `DSI-1` screen stays distraction-free for fullscreen content, reading, and video, while the bottom `DP-1` touchscreen acts as your app launcher, playback deck, system controller, and keyboard.

<div align="center">
  <img src="docs/assets/showcase-desktop-and-osk.png" alt="DuoLinux live Plasma 6 desktop, rearrangeable 9-app bottom-screen grid, interactive OSK docking, and duo-kbd Wayland OSK" width="100%" />
  <p><em>Clean icon-free top desktop (<code>DSI-1</code>), rearrangeable 9-app touch grid (<code>102×102 px</code> targets) on <code>DP-1</code>, always-on interactive top-screen OSK docking, and native C++20 <code>duo-kbd</code> Gboard-style Wayland OSK.</em></p>
</div>

### What Works Out of the Box

| Experience | How It Works on DuoLinux |
|---|---|
| **Synced Dual Displays & HW Cursor** | `DSI-1` (`1080×1920@60`, logical `1200×675`) + `DP-1` (`1280×960@60`, logical `800×600`, `84848 kHz` vblank-locked within `131.2 µHz`), `512×512` DPU SmartDMA hardware cursor (`plane-2`), hardened anti-clamshell KWin layout, and `0` DPU `LM_1` Night Color errors. |
| **Rearrangeable 9-App Bottom Grid & Battery Bar** | [`setup-duo-bottom-grid.sh`](toolkit/setup-duo-bottom-grid.sh) pairs a clean top desktop with a free-form, touch-friendly `DP-1` icon grid for all 9 Duo apps, plus a custom bottom-panel battery widget ([`org.kde.plasma.battery`](out/device-config/home-duo-plasmoids/org.kde.plasma.battery/contents/ui/CompactRepresentation.qml)) displaying a proportional fill bar beside a bold `18 px` live percentage (`⚡98%`). |
| **Gboard-Style Wayland OSK (`duo-kbd`)** | 100% original C++20 / Cairo / `zwlr_layer_shell_v1` keyboard ([`tools/duo-kbd/`](tools/duo-kbd/)) with a clean Gboard top bar (`⚙` Settings → DuoLite Control, `📋` **in-keyboard Clipboard History Drawer** with pinning & 1-tap `[Paste]` pill), 3-slot `wl_surface_frame`-paced zero-flicker rendering, multi-touch rollover, 4 layers (`ABC`, `?123`, `=\<`, `Fn`), floating previews, long-press alternates, spacebar cursor slide, **`aw86927-haptics` `EV_FF` LRA rumble**, and system-wide **touch long-press → right-click** (`duo-touch-rclick`, `0%` idle CPU). |
| **Real-Time Direct-to-Cursor Voice Dictation** | Tap `Mic` on `duo-kbd`'s utility strip to stream punctuated speech directly into any focused cursor (browsers, terminals, Qt apps) word-by-word via `sherpa-onnx` **Streaming Zipformer** (`Kroko-2025` & lightweight `20M-mobile`, `5.6×` realtime, **unlimited duration**, zero top banner, zero surface jump, optional **`0 ms` start / `0%` idle CPU** RAM pre-warm toggle in DuoLite Control) on the calibrated built-in DMIC (`TX_DEC0 = 120` / `+36 dB`, `0` clips). |
| **Gamepad + Stick-Mouse Input** | Patched `InputPlumber v0.85.0` fork ([`0004-zero-idle-poll.patch`](out/inputplumber-fork/0004-zero-idle-poll.patch)): `L2`/`R2` triggers preserved, smooth stick-to-mouse + scroll wheel profiles, **`0.00 ctx/s` (`0.00%` CPU)** `epoll`-driven idle (down from `451.2 ctx/s`), zero daemon restarts. |
| **Audio, 5 GHz Wi-Fi & Tailscale** | Q6DSP `VOL_CTRL` + `aw883xx_acf.bin` + PipeWire loudness/EQ (`+3.87 dB` lift, `0` PA stop errors), `5 GHz` 80 MHz VHT Wi-Fi (`81.73 Mbps` median DL), Bluetooth, and full-TUN Tailscale with persistent `duo-clock-restore`. |

---

## 📱 DuoStack — 9 Native C++20 Dual-Screen Apps

[`duostack/`](duostack/) is an in-repo **C++20 / Qt 6 + OpenGL ES + `libmpv2`** application suite crafted specifically for the Duo Lite's Stage (`DSI-1`) + Deck (`DP-1`) ergonomics. Every app shares the [`duo_shared`](duostack/shared/) foundation:

- **True `#000000` AMOLED Black** & **Midnight Slate** themes with **`28 px` vertical touch-scrub scrollbars** (`SharedTouchScrollBarFilter`), `0 px` horizontal scrolling, **`A–Z` fast-scroll index badges** with **`aw86927` LRA haptic detent ticks** (globally toggleable in DuoLite Control), **`4 px` loading progress bars**, and **optically centered 2× HiDPI vector Play/Pause/Stop icons**.
- **Always-On Interactive Top-Screen OSK Docking:** When `duo-kbd` opens on `DP-1`, the live interactive Deck seamlessly transfers to the `DSI-1` touchscreen so you can tap fields and type without juggling windows.
- **`DSI-1` Swipe Gestures & Live Stage HUDs:** Vertical swipes adjust **Volume (`0%` Mute – `100%`)** on the left and **`DSI-1`-only brightness** on the right without pausing playback; live translucent AMOLED **Scrub Preview HUDs**, **Skip Intro / SponsorBlock toast pills**, and **5s Next Up** countdown cards float cleanly over content.
- **`DuoDarkTrackpad` (`0/255` Backlight Off) & Cinema Dim (`2 s` Hold):** Cuts the bottom `DP-1` backlight completely to `0/255` while keeping `ft5x06` capacitive touch alive for eyes-free page turns, scrolling, and LRA haptic feedback (double-tap wake shield in reader/gaming apps; `2 s` hold-to-unlock Cinema Dim in media players).
- **Lid-Closed Low-Power Audio & Downloads (`🌙 Bg`):** Signals `duo-lid` (`duo-audio-keepawake.pid` / `syncDownloadKeepAwakePid()`) to blank both screens while audio playback or queued manga/novel/Steam depot downloads continue over Wi-Fi with the clamshell closed, then auto-suspends cleanly after completion.
- **Shared Native C++20 Engine & Synced Dual-Window Controls:** Built-in SQLite WAL + FTS5 (`DuoSqliteStore`), native C++20 HTML5/CSS DOM (`DuoNativeDom`), `.cbz`/Zstd `.duopack` archives, plus the [`duo-sync-minimize`](duostack/packaging/kwin-scripts/duo-sync-minimize/contents/code/main.js) KWin 6 script keeping Stage and Deck in lockstep on `Select` tap (minimize/restore) and `2 s` hold (close both).

<div align="center">
  <img src="docs/assets/showcase-duofin.png" alt="DuoFin dual-screen Jellyfin showcase and dedicated Music Stage on DSI-1 paired with AMOLED Black Deck and Cinema Dim on DP-1" width="100%" />
  <p><em><strong>DuoFin</strong>: fullscreen <code>DSI-1</code> Showcase &amp; dedicated <strong>Music Stage</strong> paired with the zero-hscroll AMOLED Black <code>DP-1</code> Deck, <code>1080p</code>/<code>10 Mbps</code> Venus HW streaming, smart audio/subtitle defaults, and <code>2s</code> hold Cinema Dim.</em></p>
</div>

| App | Binary | Size | Purpose | Dual-Screen Highlights (`DSI-1` Stage + `DP-1` Deck) |
|---|---|---|---|---|
| **DuoFin** | `duofin` | `1.1M` | **Jellyfin** video, TV & music | `keepAbove` fullscreen showcase (`Taglines`, Director/Cast, `♥ Favorite`/`✓ Watched`) & dedicated **Music Stage** (**synced `♪ Lyrics`**, **`✨ Mix`** Instant Mix radio, `♡`/`♥`, `🌙 Bg` lid-closed play), `1080p`/`10 Mbps` Venus HW streaming, swipe volume/brightness HUD, live **Trickplay visual Scrub Preview HUD**, **`⏭ Skip Intro` / `Credits`** (`/MediaSegments/{id}`), **5s Next Up** card, exact Stop/Seek/Resume sync + instant `ActiveEncodings` teardown, one-tap **Played/Favorite/Similar**, auto-pagination (`> 250` items), **2-column grouped Settings**, `All`/`Unwatched`/`♥ Favorites` & `A–Z`/`Newest`/`Year` chips, smart audio/subtitle auto-select (`124/124` Wayland selftests) |
| **DuoTube** | `duotube` | `652K` | **YouTube** & YouTube Music | `libmpv2` OpenGL Stage with `FullSplit`/`EdgeStrips` swipe HUD, live **Scrub Preview HUD**, **SponsorBlock toast pill**, **5s Next Up** countdown card, centered vector transport icons, `A–Z` fast-scroll on Subscriptions & Playlists, `4 px` loading bar, `Music Only` toggle, `Piped`/`Invidious` + local `yt-dlp`, `360p`–`1080p` cap, chapters, `🌙 Bg` background play |
| **DuoBooks** | `duobooks` | `715K` | **Audiobookshelf** | Top-screen library/chapters & cover view (`A–Z` fast-scroll on Libraries & Offline, `All`/`Unfinished`/`Offline` quick filters, `4 px` loading bar, **2-card side-by-side Stage Settings**); bottom 5-button `DuoMpvAudio` player with centered vector transport icons, instant local Resume/Finished sync, bookmarks, offline downloads, sleep timer, `🌙 Bg` lid-closed audio (`32/32` selftests) |
| **DuoManga v3** | `duomanga` | `2.4M` | **Kavita**, **Tachiyomi / Suwayomi** & **Manga JS** | **Off-thread page decode + GLES 3.0 PBO** (**`210×`** less main-thread hitch), ARM64 **NEON `GL_R8` grayscale fast path** (`4×` less VRAM), **Zero-Copy Auto-Crop (`+70.1%`)**, Adreno 610 **Anti-Moiré** screentone shader, pure-C++ Guided **Panel Flow** 4th layout mode, live `DP-1` **2.5× Panel Loupe**, **`.cbz`** chapter packs, **SQLite WAL**, **Native C++20 DOM (`23.3×`)**, **1-Tap Source Migration** (`⇄ Migrate`), Smart Parallel `2×` downloads, and **`DuoDarkTrackpad`** (`0/255` backlight off); Kavita / Suwayomi / QuickJS-NG Mangayomi (`63/63` selftests) |
| **DuoRead v3** | `duoread` | `2.9M` | **Calibre-Web**, **LNReader** & EPUB | **Dedicated off-thread tile pre-rasterizer** (**`2,225×`** lower main-thread spike), deterministic C++ **Entity Memory** & **Illustration Pinboard** on `DP-1`, **SQLite WAL + FTS5** instant search (**`1.4 ms`** / **`103×`** faster), **Zstd `.duopack`** chapter packs (**`14.1×`** smaller), **Native C++20 DOM (`17–33×`)**, **1-Tap Source Migration** (`⇄ Migrate`), zero-blur **Page-by-Page** mode, Smart Parallel `2×` downloads, and **`DuoDarkTrackpad`** (`0/255` backlight off); Calibre-Web / QuickJS-NG LNReader / Local EPUB (`20/20` selftests) |
| **DuoSpot** | `duospot` | `587K` | **Spotify** Connect & preview | OAuth2 PKCE + automatic `401` refresh, playlists, Liked Songs, albums, search & queue (`A–Z` fast-scroll + `4 px` loading bar + stale-tap guard); centered vector transport icons, live seek timestamp preview, Connect device transfer, debounced volume, `🌙 Bg` background play & rich Cinema Dim |
| **DuoRetroid v2** | `duoretroid` | `716K` | **Dual-Screen Retro & `libretro`** | Native C++20 dual-screen retro frontend & embedded `libretro` host (**`Cocoon Dual`** / **`iiSU Nostalgia`** / **`ES-DE`** themes), dedicated Cortex-A73 thread + zero-copy GLES, **NDS/DSi dual-screen split + 1:1 stylus**, **6-slot visual save-state pod**, **Sharp Bilinear / Integer / LCD / CRT** shaders, **15/15 official BIOS MD5** verification, standalone **`PPSSPPSDL v1.20.4`** & **`Azahar 2126.2`** on Turnip Vulkan 1.3, and 6-console SM6125 tuning (GB/GBC/GBA/NDS/DSi/3DS/PSP) |
| **DuoSteam** | `duosteam` | `997K` | **Local Windows & Steam Games** | Native C++20 dual-screen Windows/Steam runner (**`60 MB` RSS** vs `1.5 GB` Electron Steam) powered by **`Hangover 11.16`** (native ARM64 Wine + `wowbox64.dll` + FEX 2608 ARM64EC), **`Box64 v0.4.5`** (DynaCache), **`DXVK-Sarek v1.14.1`** / **`DXVK 2.7.1 ARM64EC`** / **`WineD3D Freedreno GL 4.6`**, native ARM64 **`DepotDownloader 3.4.0`** (QR/2FA + lid-closed downloads), **`gbe_fork`** low-RAM Steamworks shim + Real Steam fallback, kernel `/dev/uinput` `DP-1` **PC Mouse Trackpad & Hotkey Macro Deck**, live SM6125 telemetry, `DuoDarkTrackpad`, and A/B-proven **`540p` + A73 big-core pinning** (**`+77.4%` FPS**, **`2.02×`** warm launch) |
| **DuoSetup** | `duosetup` | `587K` | **DuoStack Onboarding Hub** | Unified live status dashboard, `.desktop` visibility toggles, HTTP/HTTPS auto-probe, Jellyfin Quick Connect, and `0600` native credential setup across DuoStack clients + [`OpenMobileGuac`](https://github.com/testyfishy/OpenMobileGuac) (**DuoGuac**) |

<div align="center">
  <img src="docs/assets/showcase-duostack-suite.png" alt="DuoStack multi-app visual gallery: DuoTube, DuoBooks, DuoManga, DuoRead, DuoSpot, and DuoSetup" width="100%" />
  <p><em>Unified AMOLED Black design language across <strong>DuoTube</strong>, <strong>DuoBooks</strong>, <strong>DuoManga</strong>, <strong>DuoRead</strong>, <strong>DuoSpot</strong>, and <strong>DuoSetup</strong> — cross-compiled with zero QEMU via Debian 13 <code>arm64</code> Docker (<a href="duostack/README.md"><code>duostack/README.md</code></a>).</em></p>
</div>

---

## 🎮 Handheld Ergonomics & System Polish

Every core daemon (`duo-fan`, `duo-lid`, `duo-backkey`, `duo-hold-overlay`, `duo-brightness-guard`, `duo-bottom-backlight`, `duo-bottom-bar`, `duo-controller-apply`, `duo-sys-set`) and **DuoLite Control** is written in native **C++20**.

- **Pure AMOLED Black `DuoLite Control` (`327K`, `219 ms` cold start / `36.9 MB` RSS):** Touch-first settings hub with `28 px` touch-scrub scrollbars, `TouchSlider` tap-anywhere scrubbers, and touch-scrollable popups for controller profiles, dual-screen brightness, fan curves, 80% battery charge limit, bottom bar customization, `duo-kbd` / offline voice controls, global **DuoStack UI LRA haptic ticks** toggle (`~/.config/duo/ui-haptics`), and Hold Action toggles.
- **Dual-Function Select + Synchronized Dual-Screen Minimize & Hold Overlay (`duo-sync-minimize`, `duo-hold-overlay`):**
  - **Select tap** → instant lockstep KWin *Window Minimize* across **both** screens (`duo-sync-minimize` KWin 6 script; restoring either window restores both); **Select `2 s` hold** → *Window Close* (coral-red progress ring `2 → 1`; release early or press `Select + D-pad` to cancel cleanly).
  - **Start `3 s` hold** → toggle *Bottom Screen Off/On* (sky-cyan/emerald ring `3 → 2 → 1` dimming `DP-1` smoothly into blackness before backlight cut, using zero-fork `0.05 ms` sysfs DRM detection).
  - Pure C++20 `zwlr_layer_shell_v1` (`LAYER_OVERLAY`, focus-free, click-through) Cairo/Pango ring starting `250 ms` into the hold so quick taps never flash (`7/7` live uinput tests passed).

<div align="center">
  <img src="docs/assets/showcase-system-polish.png" alt="DuoLite Control AMOLED Black hub alongside live Wayland hold countdown overlays for 2s Close and 3s Bottom Screen Off" width="100%" />
  <p><em><strong>DuoLite Control</strong> (AMOLED Black, <code>219 ms</code> startup) paired with the focus-free Wayland <strong><code>duo-hold-overlay</code></strong> countdown ring for <code>2s Close</code> and <code>3s Bottom Screen Off</code>.</em></p>
</div>

---

## ⚡ Performance & Hardware Highlights

Every subsystem on `7.2.11-nf` (`0001`–`0094`) is backed by paired A/B hardware benchmarks in [`docs/benchmarks/README.md`](docs/benchmarks/README.md).

| Metric | Measured Result on Duo Lite | Reference |
|---|---|---|
| **Kernel + Initrd Boot** | **`2.975 s`** (`-14.982 s` / `6.04×` faster; `36.898 s` to `graphical.target`) | [`FINAL-QUALITY-AUDIT.md`](docs/benchmarks/FINAL-QUALITY-AUDIT.md) |
| **System Health Gate** | **`PASS=23 WARN=0 FAIL=0`** · `0` failed units · `0` DPU errors/underruns · `cpu0–7` `300 MHz` / GPU `320 MHz` idle | [`duo-health-check.sh`](toolkit/duo-health-check.sh) |
| **Idle Wakeups & Thermals** | `InputPlumber 0.85.0` **`451.2 → 0.00 ctx/s`** (**`-100%`**, `0.00%` CPU); `pwmfan` **`4,516 → 0 RPM`** / **`162.8 → 0.0` IRQs/s** (`60 °C/54 °C` quiet curve); `IRQ 11` **`-66.5%+`**; all daemons A53 `0-3` (`cpu4–7` `99.3–100%` `cpu-sleep-1-0`) | [`IDLE-EFFICIENCY-AND-THERMALS.md`](docs/benchmarks/IDLE-EFFICIENCY-AND-THERMALS.md) |
| **DRAM & Storage I/O** | **`4,637.5 MB/s`** `64 MiB` `memmove` (`qcom-bwmon` dynamic DDR) · **`280.0 MB/s`** eMMC · **`43.9 MB/s`** microSD | [`INTERCONNECT-AND-VENUS.md`](docs/benchmarks/INTERCONNECT-AND-VENUS.md) |
| **Venus `AR50` HW Video** | `60 s` `1080p30` `8 Mbps` HTTP soak at `1.00×` realtime, **`11.3%`** 8-core CPU (**`-94.2%`** proc CPU vs SW, `50.6 °C`); HW encode up to **`3.09×`** faster (`-91.0%` CPU) | [`CONTROLLER-AND-STREAMING-SOAK.md`](docs/benchmarks/CONTROLLER-AND-STREAMING-SOAK.md) |
| **5 GHz Wi-Fi & `hwmon`** | **`81.73 Mbps`** median DL (`5.49×` vs 2.4 GHz), **`3.96 ms`** median LAN RTT; `0094` WCN3990 fix cuts all-`hwmon` read **`204×`** (`5,235.82 → 25.62 ms`) | [`WIFI-5GHZ.md`](docs/benchmarks/WIFI-5GHZ.md) · [`HARDWARE-AND-PLASMA-POLISH.md`](docs/benchmarks/HARDWARE-AND-PLASMA-POLISH.md) |
| **Power & C++20 Efficiency** | `0088` **80% hardware charge-limit passthrough** (`0.0 mA` idle battery draw at cap); **`0.00 ctx/s`** idle `InputPlumber`; silent **`0 RPM`** idle `duo-fan` (`60 °C`/`54 °C` quiet curve); all background daemons pinned to Cortex-A53 (`cpu0`–`cpu3`), **`14.2 MiB`** total C++20 RSS (`-76.2%` vs Python) | [`CPP-DAEMONS-AND-EFFICIENCY.md`](docs/benchmarks/CPP-DAEMONS-AND-EFFICIENCY.md) |
| **DuoManga v3 & DuoRead v3** | Off-thread GLES 3.0 PBO **`210×`** less hitch & Auto-Crop **`+70.1%`**; off-thread tile pre-raster **`2,225×`** lower spike; SQLite FTS5 **`1.4 ms`** (**`103×`**); Zstd `.duopack` **`14.1×`** smaller; Native C++20 DOM **`17–33×`** faster | [`CHANGELOG.md`](CHANGELOG.md) |
| **DuoSteam & DuoRetroid v2** | **`60 MB`** VmRSS (`~12–15×` lower RAM than Electron Steam); `540p` + A73 big-core pinning **`+77.4%` FPS** & **`2.02×`** warm cache launch; `60 fps` A73 `libretro` + Turnip Vulkan 1.3 (`PPSSPPSDL v1.20.4`, `Azahar 2126.2`) | [`CHANGELOG.md`](CHANGELOG.md) |

<details>
<summary><strong>Hardware &amp; Kernel Stack Details (Qualcomm SM6125 · Kernel 7.2.11-nf · Mesa 25.0.7)</strong></summary>

| Part | Details |
|---|---|
| **SoC / GPU** | Qualcomm SM6125 (`4× Cortex-A53 @ 1.80 GHz` + `4× Cortex-A73 @ 2.02 GHz`), Adreno 610 (`320–950 MHz`, `FD610` OpenGL 4.6 / GLES 3.2 + Turnip Vulkan 1.4 via `/opt/mesa-a610` `Mesa 25.0.7`) |
| **Panels** | Top `DSI-1` `1080×1920@60` (`59.8121 Hz`) + Bottom `DP-1` `1280×960@60` (`84848 kHz` / `59.8123 Hz`, custom EDID, `512×512 AR30` HW cursor `plane-2`) |
| **Memory & Storage** | `5.3 GiB` LPDDR4X (`2.7 GiB` zram), `69 GiB` eMMC ext4 (`LINUXROOT`), openABL `KERNEL` + DTB on `mmcblk1p88`, intact Android (`32 GiB` userdata), independent rescue microSD |
| **Kernel & Patches** | `7.2.11-nf` (`0001`–`0079` ROCKNIX SM6115 rebase + `0080`–`0094` DuoLinux patches with netfilter TUN); verified `7.3.5-nf` audio bisect stack under [`kernel/patches/7.3.5/`](kernel/patches/7.3.5/); `24/24` upstream-staged patches pass `checkpatch.pl --no-tree` (`0` errors, `0` warnings) under [`patches/upstream-ready/`](patches/upstream-ready/) |
| **Hardware Video** | Qualcomm Venus `AR50` (`/dev/video0` encoder, `/dev/video1` decoder) + `qnoc-sm6125` + `videocc-qcs615` |

</details>

---

## 🚀 Quick Start

> [!TIP]
> **Flashable microSD release (`v0.1.0`):** Download `duolinux-v0.1.0-duol-sd.img.xz` + `SHA256SUMS` and follow the step-by-step [**Install Guide**](docs/INSTALL.md) (microSD flash + one-time `openABL` backup/install — **Android remains intact**). Post-`v0.1.0` features documented above (**DuoStack 9-app suite** — `DuoManga v3`, `DuoRead v3`, `DuoRetroid v2`, `DuoSteam` — plus `duo-kbd`, `duo-hold-overlay`, and boot/DPU polish) are live on `main` (see [**Changelog**](CHANGELOG.md)) and deployable directly from this repo.

### 1. Install `v0.1.0` on microSD (Android stays intact)
1. Flash `duolinux-v0.1.0-duol-sd.img.xz` to a **16 GB+ microSD card** (`BalenaEtcher`, `Rufus` dd mode, `Raspberry Pi Imager`, or `xzcat ... | sudo dd ...`).
2. Inside Android (one-time setup): run `ROCKNIX/abl/backup_abl.sh`, **copy `abl_a.img` & `abl_b.img` safely off the device**, then run `flash_abl.sh` (`openABL`).
3. Power off → hold **Volume Down** at power-on → select **Boot mode = Linux**, **Boot source = SD Card** → **Start**.
4. Log in with default user **`duo`** / password **`duo`** (change immediately with `passwd`), or connect via USB-C gadget (`10.55.0.1`, PC `10.55.0.2`; [`out/remote/duo-remote.ps1`](out/remote/duo-remote.ps1)).

### 2. Cross-Build & Deploy DuoStack (x86_64 Docker, zero QEMU)
```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1
```

### 3. Verify Device Health After Updates
```bash
bash toolkit/duo-health-check.sh   # Expected: PASS=23 WARN=0 FAIL=0
```

See [**v0.1.0 Release Notes**](docs/releases/v0.1.0.md), [**`docs/BUILD.md`**](docs/BUILD.md), [**`docs/KERNEL.md`**](docs/KERNEL.md), [**`docs/BOOT.md`**](docs/BOOT.md), and [**`docs/EMMC.md`**](docs/EMMC.md) for full image builds, kernel compilation, and optional eMMC migration.

---

## 🗂️ Repository Structure & Documentation

| Path | What It Contains |
|---|---|
| [`duostack/`](duostack/) | 9-app C++20 / Qt 6 / OpenGL ES / `libmpv2` dual-screen suite (`duofin`, `duobooks`, `duomanga`, `duoread`, `duotube`, `duospot`, `duoretroid`, `duosteam`, `duosetup`) + Debian 13 `arm64` cross-builder ([`duostack/README.md`](duostack/README.md)) |
| [`tools/duo-kbd/`](tools/duo-kbd/) | Original C++20 / Cairo / Wayland Gboard-style OSK with 3-slot zero-flicker rendering, multi-touch, `aw86927-haptics` `EV_FF`, and real-time `sherpa-onnx` Streaming Zipformer voice dictation |
| [`tools/duolite-control/`](tools/duolite-control/) · [`tools/duo-daemons/`](tools/duo-daemons/) | AMOLED Black **DuoLite Control** settings hub + native C++20 system daemons (`duo-backkey`, `duo-hold-overlay`, `duo-fan`, `duo-lid`, `duo-controller-apply`, `duo-bottom-backlight`, etc.) |
| [`kernel/patches/`](kernel/patches/) · [`patches/`](patches/) | `7.2.11-nf` patch series (`0001`–`0094`), verified `7.3.5-nf` audio bisect stack, `Mesa 25.0.7` Adreno 610 patch, and `checkpatch`-clean [`upstream-ready/`](patches/upstream-ready/) bundles |
| [`toolkit/`](toolkit/) | Kernel & Mesa cross-builders, release packager ([`build-v0.1-image.sh`](toolkit/release/build-v0.1-image.sh)), bottom-grid setup ([`setup-duo-bottom-grid.sh`](toolkit/setup-duo-bottom-grid.sh)), and [`duo-health-check.sh`](toolkit/duo-health-check.sh) |
| [`out/device-config/`](out/device-config/) · [`out/remote/`](out/remote/) · [`out/inputplumber-fork/`](out/inputplumber-fork/) | Live device config snapshot (udev, `uclamp`, UCM2/PipeWire/WirePlumber, hardened KWin layout, systemd units), session helpers, and InputPlumber `v0.85.0` patches |
| [`configs/`](configs/) · [`overlay/`](overlay/) · `duo` / `Makefile` / `tests/` | Rootfs package list, kernel fragment, initramfs/USB gadget overlays, and top-level image builder & tests |

### Deeper Engineering Docs
- [**Documentation Index (`docs/README.md`)**](docs/README.md) — Subsystem guides for displays, audio, DMIC, Wi-Fi, Tailscale, suspend, Plasma 6, and streaming
- [**Full Subsystem State (`docs/STATE.md`)**](docs/STATE.md) — Verified live status ledger & remaining upstream items
- [**Engineering Milestones (`docs/MILESTONES.md`)**](docs/MILESTONES.md) — Future target milestones (including planned ROCKNIX `7.3.x`/`7.4` kernel upgrade) & archived Priorities 1–8 ledger
- [**Hardware Benchmarks (`docs/benchmarks/README.md`)**](docs/benchmarks/README.md) — Paired A/B reports across Goals 1–12
- [**Changelog (`CHANGELOG.md`)**](CHANGELOG.md) — Full chronological record of all releases and `[Unreleased]` updates

*Built images, compiled kernels, proprietary firmware blobs, local console `BIOS/` dumps (synced directly to `~/DuoLibrary/Games/BIOS/` on the device and MD5-verified by DuoRetroid), and SSH keys are excluded via [`.gitignore`](.gitignore).*

---

## 📄 Licence

- **Project code** (`tools/duo-kbd/`, `tools/duolite-control/`, `tools/duo-daemons/`, `toolkit/`, `duostack/`, `out/remote/`, `out/device-config/`, overlays, docs): **GPLv3** — see [`LICENSE`](LICENSE). *(Pre-2026-11-09 commits remain MIT.)*
- **`kernel/patches/`**: **GPL-2.0**, matching the patched Linux kernel files.
- **`out/inputplumber-fork/`**: Patch set only, **GPLv3**. Upstream kernel, firmware, openABL, and InputPlumber keep their own licences and are not redistributed here.
