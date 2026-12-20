# DuoTube v3 — Ultra-Low-Power Dual-Screen YouTube & YouTube Music Client

**DuoTube v3** (`duotube` + `duotube-sink`) is a native C++20 / Qt 6 dual-screen **YouTube Video and YouTube Music** player engineered specifically for the **Retroid Pocket Duo Lite** (`Qualcomm SM6125`, `DSI-1` top *Stage* + `DP-1` bottom *Deck*).

## DuoTube v3 Architecture — All 5 SM6125 Hardware & Power Optimizations

1. **Zero-Copy Qualcomm Venus AR50 DMABUF Daemon (`duotube-sink`):**
   - Pure C++20 `149 KB` standalone daemon (`DT_NEEDED` only `libstdc++`, `libgcc_s`, `libc`; **zero Qt, zero OpenGL, zero EGL, zero `libmpv`**) that lazily `dlopen`s GStreamer/GLib/`libcurl` on first `LOAD` (`2.87 MiB` idle RSS).
   - Feeds `v4l2vp9dec` / `v4l2h264dec` (`capture-io-mode=dmabuf`, `video/x-raw(memory:DMABuf), drm-format=NV12, colorimetry=bt709`) directly into `waylandsink` (`fullscreen=true`), routed full-bleed borderless to `DSI-1` via KWin `[duotube-sink-top]` with **0.00% app GPU usage** and zero CPU pixel copies.
   - Automatically falls back to `TubeVideoWidget` (`libmpv2` OpenGL ES 3.0) for unsupported hardware codecs (e.g. AV1) or when hardware sink mode is disabled in Settings.
2. **Native Hardware VP9 Priority + Zero-Resample `48 kHz` Opus (`itag 251`):**
   - Prioritizes Venus-accelerated **VP9** (`vp09`/`vp9`, 62% smaller than 1080p H.264 for longer Wi-Fi sleep) and H.264 (`avc1`) while strictly rejecting AV1 (`av01`) in both `TubeClient` and `duotube-backend-worker.py`.
   - Prioritizes native **`48 kHz` Opus (`itag 251`)** through `opusdec -> audio/x-raw,rate=48000 -> pulsesink` (`PIPEWIRE_LATENCY=2048/48000`, `42.67 ms` quantum), eliminating 44.1→48 kHz software resampling and cutting audio interrupts by 8×.
   - Includes deadlock-free Qualcomm Venus VP9 seek recovery (flushing `waylandsink` sink pad before resetting `v4l2vp9dec` `READY -> PAUSED` + `GST_SEEK_FLAG_KEY_UNIT` for `< 0.3 s` seeks).
3. **UI-Freezer Top-Window Teardown + Touch-Gated `DP-1` Zero-Commit Freeze:**
   - **Top-Screen Teardown:** On `duotube-sink` launch, `TubeStageWindow::enterHardwareSinkMode()` calls `TubeVideoWidget::releaseSurfaceResources()` (destroying the `libmpv` GL context and `10.5 MiB` AR30 framebuffer) and hides `TubeStageWindow`, restoring it instantaneously on `STOP`, `EOF`, Audio-Only, or Library browse.
   - **Touch-Gated `DP-1` Idle Freeze (3 s):** Keeps `DP-1` at **100% user brightness** (`hw=255`) while suppressing all Qt repaints and Wayland commits (`UI_FREEZE true` -> ~4 voluntary context switches/s on `duotube`), scheduling an exact single-shot wake timer for upcoming SponsorBlock skips and thawing instantaneously on any touch or gamepad input.
   - **LITTLE-Core Pinning (`0–3`) & `uclamp_max=512`:** Both `duotube-sink` and `duotube` (during active sink playback) pin to Cortex-A53 LITTLE cores `0–3` near `Vmin` (`375–466 MHz` avg), restoring full `0–7` affinity for library browsing.
4. **Headless UNIX Domain Socket JSON-Lines IPC (`TubeSinkClient`):**
   - Communicates over `${XDG_RUNTIME_DIR}/duotube-sink.sock` (`LOAD`, `PAUSE`, `SEEK`, `SEEK_REL`, `VOLUME`, `SPEED`, `VIDEO_ENABLE`, `UI_FREEZE`, `STOP`, `PING`, `QUIT` ↔ `READY`, `STATE`, `EOF`, `ERROR`, `PONG`).
   - Supports instant zero-re-resolve `VIDEO_ENABLE false/true` Audio-Only / lid-closed switching (`0.0%` GPU, `320 MHz` min Adreno clock, `29.14 MiB` RSS).
5. **Race-to-Sleep HTTP/TLS Prefetcher (`BurstHttpSource`) + Static-Frame Deduplication (`StaticFrameGate`):**
   - `BurstHttpSource` (`libcurl` HTTP `Range` -> `appsrc`) fills an `8 MiB` video / `2 MiB` audio ring buffer in `< 1 s` bursts with `20%` low / `95%` high watermark hysteresis, leaving the Wi-Fi radio idle (`~0.2 KB/s`) for **95–100%** of playback (`20–55 s` sleep windows).
   - `StaticFrameGate` inspects parser delta packets (`<= 256 B`) and skips redundant Wayland surface commits on `waylandsink` (1 Hz floor) without corrupting Venus DPB reference frames.

## Empirical Before vs. After SM6125 Benchmarks (`10.55.0.1`, 20 s Steady-State)

All 1080p runs played real YouTube `dQw4w9WgXcQ` (`1920×1080@25`); 720p60 played `aqz-KE-bpKQ` (`1280×720@60 VP9`):

| Metric (20 s steady-state; 15 s Audio-Only) | Clean Idle | **BEFORE** `duotube` v2 (`1080p H.264`) | **AFTER** `duotube-sink` (`1080p H.264`) | **AFTER** `duotube-sink` (`1080p VP9`) | **AFTER** `duotube-sink` (`720p60 VP9`) | **AFTER** `duotube-sink` (`Audio-Only Opus`) | **BEFORE → AFTER (`1080p VP9`)** |
|---|---:|---:|---:|---:|---:|---:|---:|
| **Total System CPU %** | `1.02%` | `14.19%` | `8.47%` | **`7.92%`** | `12.73%` | `6.97%` | **`-44.2%`** |
| **LITTLE A53 (`0–3`) CPU %** | `2.03%` | `14.98%` | `10.15%` | **`9.34%`** | `10.94%` | `10.23%` | **`-37.7%`** |
| **BIG A73 (`4–7`) CPU %** | `0.15%` | `13.47%` | `6.82%` | **`6.44%`** | `14.47%` | `3.50%` | **`-52.2%`** |
| **LITTLE (`cpu0`) Avg Clock** | `~300 MHz` | `1305–1804 MHz` | **`450.4 MHz`** | **`466.1 MHz`** | **`375.2 MHz`** | **`400.3 MHz`** | **Near `Vmin`** |
| **Player CPU (1-core equiv.)** | `0.00%` | `67.97%` | `28.34%` | **`27.09%`** | `29.10%` | `26.39%` | **`-60.1%`** *(>3× lower MHz)* |
| **Player App GPU Engine %** | `0.00%` | `9.50%` | **`0.00%`** | **`0.00%`** | **`0.00%`** | **`0.00%`** | **`-100.0%` (Zero GL)** |
| **`kwin_wayland` GPU Engine %** | `0.00%` | `58.07%` | `45.86%` | **`43.41%`** | `75.40%` | **`0.00%`** | **`-25.2%`** |
| **Total GPU Busy (App+KWin)** | `0.00%` | `67.57%` | `45.86%` | **`43.41%`** | `75.40%` | **`0.00%`** | **`-35.8%`** |
| **Adreno 610 Avg Freq (MHz)** | `465 MHz` | `950.0 MHz` *(max)* | **`731.2 MHz`** | **`672.2 MHz`** | `887.0 MHz` | **`320.0 MHz`** *(min)* | **`-29.2%` (`-278 MHz`)** |
| **Player Process RSS (`VmRSS`)** | — | `423.62 MiB` | `80.54 MiB` *(idle `2.87`)* | **`63.42 MiB`** *(idle `2.87`)* | `63.17 MiB` | **`29.14 MiB`** | **`-85.0%` (`-360.2 MiB`)** |
| **`kwin_wayland` RSS Delta** | `67.48 MiB` | `+43.35 MiB` | `+0.10 MiB` | **`+0.11 MiB`** | `+0.11 MiB` | `+0.10 MiB` | **`-99.7%` delta** |
| **Player Context Switches/s** | — | `668.7 /s` | `264.8 /s` | **`245.5 /s`** | `433.2 /s` | **`16.7 /s`** | **`-63.3%`** (`-97.5%` audio) |
| **System Context Switches/s** | `412.7 /s` | `5,189.5 /s` | `3,552.2 /s` | **`3,402.5 /s`** | `5,357.6 /s` | `1,537.3 /s` | **`-34.4%`** |
| **System Interrupts/s** | `833.3 /s` | `5,234.3 /s` | `3,226.8 /s` | **`3,044.9 /s`** | `4,713.1 /s` | `1,722.2 /s` | **`-41.8%`** |
| **Dropped Frames** | — | `0` | **`0`** | **`0`** | **`0`** | **`0`** | **0 drops across all modes** |
| **Static Frames Skipped** | — | N/A | `0` | **`46`** | **`369`** | `0` | **Zero motion artifacts** |
| **Network RX Pattern (20 s)** | `~1 KB/s` | Continuous `775 KB/s` | 1× `6.68 MB` burst, **19 s @ `0 KB/s`** | **0 bursts, 20 s @ `0.2 KB/s`** | 1× `3.79 MB` burst, **19 s @ `0 KB/s`** | **15 s @ `0.2 KB/s` (`85.6 s` buf)** | **95–100% Wi-Fi sleep** |
| **SoC CPU / GPU Temp (°C)** | `51.9 / 50.3` | `59.3 / 62.2` | **`55.8 / 58.7`** | **`56.7 / 61.2`** | `60.6 / 67.4` | **`54.1 / 52.8`** | **`-2.6°C / -3.5°C` cooler** |

## Core UX & Upstream Engine

- **Default Embedded `libmpv2` + `duo-venus-env` Venus HW Decode (v3 default, `duotube-sink` opt-in):** Defaults to `TubeVideoWidget` (`QOpenGLWidget`, matching DuoFin) paired with `/usr/local/bin/duo-venus-env` (Wave 3+ patched FFmpeg 7.1.5 Qualcomm Venus `v4l2m2m-copy` for H.264/HEVC/VP9) with FFmpeg HTTP auto-reconnect, automatic silent `yt-dlp` fallback, instant Play/Pause/Seek, and full Wayland compositing for top-screen overlays (eliminating `Burst-Fill` ↔ `Burst-Sleep` stalls). The split-process `duotube-sink` DMABUF daemon remains available as an opt-in toggle in Settings → Playback with hardened `2 MiB` bursts and a 3-error circuit-breaker falling back automatically to `libmpv2`.
- **Unified OS Volume (`0–125%`) & Top-Screen Brightness HUD Overlay:** DuoTube reads and writes the main PipeWire/WirePlumber `@DEFAULT_AUDIO_SINK@` directly (`duoshared::SystemAudio`) with internal players locked at `100%` unity (live-synced with hardware volume buttons, including amber `105%–125%` manual boost readout). Bottom-deck brightness clutter is removed in favor of DuoFin-style left/right video swipe gestures and a tap-to-toggle translucent top-screen Video HUD Overlay (`← Library`, `-10s`, `▶/⏸`, `+10s`, `☀ Top Brightness`).
- **Fast Native InnerTube JSON + Parallel Atom/RSS + Inline Channel Search (`TubeClient`):** Built-in zero-API-key mode (`youtubei/v1/{browse,search,next,player}`, `navigation/resolve_url`), inline channel search right inside **Subscriptions** (`+ Sub`, `☆ Fav`, `Videos`), bottom-deck `Videos | Channels` search toggle, parallel chronological Atom/RSS subscriptions with `★` Favorite Channel pinning, hot-updatable persistent `yt-dlp` fallback (`~/.local/share/duostack/duotube/upstream/yt-dlp`), and optional Piped / Invidious / Invidious Companion failover.
- **Responsive Zero-Cutoff Dual-Screen Stage (`DSI-1` `1200×675`) & Decluttered Deck (`DP-1` `800×520`):** Responsive 4-column card grid (8 full cards across 2 complete rows) + multi-view switcher (`⊞ Cards`, `▤ 2-Col`, `☰ List`), merged single compact sub-bar, 2-Column 6-Pane Settings Hub, IPS-optimized `Midnight Slate` ↔ `Soft Dark` themes (zero AMOLED Black), and universal vector white `✓` / red `✕` checkboxes.

## Storage & Runtime Locations

- Config, subscriptions, playlists & queue (`0600`): `~/.config/duostack/duotube/` (`config.json`, `subscriptions.json`, `playlists.json`, `queue_state.json`)
- Hardware sink daemon & UNIX IPC socket: `/usr/local/bin/duotube-sink` -> `${XDG_RUNTIME_DIR}/duotube-sink.sock`
- Hot-updatable upstream `yt-dlp` zipapp: `~/.local/share/duostack/duotube/upstream/yt-dlp`
- Persistent worker script: `/usr/local/lib/duotube/duotube-backend-worker.py`

## Build & Self-Test

```bash
# Cross-compile ARM64 inside duofin-cross-trixie
cmake --build /src/build-arm64 --target duotube duotube-sink duotube-selftest -j$(nproc)

# Live Wayland self-test (isolated config + DUOTUBE_UPSTREAM_DIR)
./duotube-selftest --server http://127.0.0.1:<port> --shot-dir /tmp/shots
./duotube-selftest --server http://127.0.0.1:<port> --shot-dir /tmp/shots --single-screen
```
