# DuoFin

**DuoFin** is a standalone native **C++20 / Qt 6 + `libmpv2`** Jellyfin client engineered specifically for the **Retroid Pocket Duo Lite** dual-screen handheld (and any Linux/Wayland desktop via single-screen fallback).

Open a single app (`duofin`) and it automatically splits across both displays:

- **Top Screen (`DSI-1` `1200×675` fullscreen) — *DuoFin Stage*:** Pure visual canvas showing an ambient welcome screen, full-bleed backdrop + poster + synopsis preview synced to bottom-screen navigation, and edge-to-edge `libmpv2` OpenGL video playback with automatic D-Bus screen-blanking inhibition.
- **Bottom Screen (`DP-1` `800×600` maximized below the bottom bar) — *DuoFin Deck*:** Tactile touch + gamepad navigation (`Home` Continue Watching / Next Up / Recently Added, `Libraries` drill-down, `Search`, `Settings`), playback timeline & transport controls, live audio/subtitle track & sync adjustments, live quality/bitrate switching, chapter & season episode queue, and a tap-to-wake **Cinema Dim** blackout veil.

> This directory (`duofin/`) is completely self-contained and licensed under **GPLv3** — you can copy just this folder to build or fork DuoFin independently of the rest of DuoLinux.

---

## Architecture & Highlights

| Component | Implementation | Purpose |
|---|---|---|
| Dual-screen auto-routing | [`src/screen_router.cpp`](src/screen_router.cpp) + [`packaging/kwin-rules.ini`](packaging/kwin-rules.ini) | Targets `DSI*` (Stage) & `DP*` (Deck) via Qt Wayland + built-in `org.kde.KWin /Scripting` D-Bus placement (`keepAbove` fullscreen on Stage, maximized below panel on Deck), with automatic single-screen windowed fallback |
| Media playback engine | [`src/mpv_widget.cpp`](src/mpv_widget.cpp) | `QOpenGLWidget` + `libmpv2` OpenGL render API (`ao=pipewire,pulse,alsa`, `64 MiB` cache, external subtitles, aspect/zoom, playback speed, delay sync, live `hwdec` selection) |
| Jellyfin REST & cache | [`src/jellyfin_client.cpp`](src/jellyfin_client.cpp) | Native `QtNetwork` async client supporting server probe, **6-digit Quick Connect**, password login, `PlaybackInfo` Direct Play + HLS transcoding fallback, `/Sessions/Playing*` progress sync, and 64 MiB RAM + disk poster/backdrop cache |
| UI & Config | [`src/stage_window.cpp`](src/stage_window.cpp), [`src/deck_window.cpp`](src/deck_window.cpp), [`src/theme.cpp`](src/theme.cpp), [`src/config.cpp`](src/config.cpp) | Touch-ergonomic Qt Widgets (`TouchSlider`, scrollable popups, `>=46px` controls) with live **AMOLED Black** (`#000000`) & **Midnight Slate** themes and custom dual-screen SVG/Qt icon (`assets/duofin.svg`); persists settings/session (`0600`) under `~/.config/duofin/config.json` and thumbnails under `~/.cache/duofin/images/` |

**Verified footprint on Duo Lite (Debian 13 `trixie`, `7.2.11-nf`):**
- Stripped binary size: **`392 KiB`** (`ELF 64-bit LSB pie executable, ARM aarch64`, max `GLIBC_2.34`)
- Measured RSS: **`~119 MiB`** (`122,128 KiB`) on login/idle, **`~256 MiB`** (`262,412 KiB`) during 720p H.264 playback over PipeWire/Q6ASM

---

## Cross-Building on an x86_64 Laptop (Recommended)

Because compiling Qt 6 / C++20 projects directly on the SM6125 handheld is slow, `duofin/` ships a reproducible `debian:trixie` multi-arch (`amd64 → arm64`) Docker toolchain that matches Debian 13 (`Qt 6.8.2`, `libmpv2 0.40.0`, `glibc 2.41`) byte-for-byte with zero QEMU CPU emulation:

```bash
cd duofin
./scripts/cross-build.sh
```

The stripped `aarch64` binary is written to `duofin/build-arm64/duofin` (ignored by git).

### Deploying to the Duo Lite

Ensure the handheld is reachable over USB (`10.55.0.1`) or Tailscale/Wi-Fi, then run:

```bash
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1
```

`install-duo.sh` automatically:
1. Installs runtime `libmpv2` if missing on the device.
2. Installs `/usr/local/bin/duofin` and `~/.local/share/applications/duofin.desktop`.
3. Merges `[duofin-stage]` and `[duofin-deck]` from [`packaging/kwin-rules.ini`](packaging/kwin-rules.ini) into `/home/duo/.config/kwinrulesrc` (preserving existing rules) and reloads KWin via `busctl`/`qdbus6`.

---

## Native Build (Desktop Linux or Direct on ARM64)

```bash
sudo apt install --no-install-recommends \
  build-essential cmake ninja-build pkg-config \
  qt6-base-dev libqt6opengl6-dev libgl-dev libgles-dev libmpv-dev

cd duofin
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./build/duofin --help
```

---

## Launching & CLI Flags

- Launch **DuoFin** from the Plasma application menu (`AudioVideo`), or run `duofin` from a terminal.
- On first launch, enter your Jellyfin server URL on the bottom screen (`Check Server`) and tap **Start Quick Connect** to pair in seconds with a 6-digit code (or sign in with username & password).
- Optional flags:
  - `duofin --test-video /path/to/video.mp4` — play a local file or stream URL directly across Stage (`DSI-1`) and Deck (`DP-1`) without signing into a server.
  - `duofin --single-screen` — force single-screen windowed mode for desktop testing.
