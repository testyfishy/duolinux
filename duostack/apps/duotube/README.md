# DuoTube v2 — Dual-Screen YouTube & YouTube Music Client

**DuoTube v2** (`duotube`) is a native C++20 / Qt 6 + `libmpv2` dual-screen **YouTube Video and YouTube Music** player built for the **Retroid Pocket Duo Lite** (`Qualcomm SM6125`, `DSI-1` top *Stage* + `DP-1` bottom *Deck*).

## Key Features (v2)

- **Lag-Free OpenGL ES 3.0 + Qualcomm Venus AR50 Hardware Video Engine (`TubeVideoWidget`):**
  - Renders directly via `QOpenGLWindow` (`createWindowContainer`) with OpenGL ES 3.0, `swapInterval(0)`, and zero Desktop-GL `INVALID_ENUM` FBO double-copy overhead.
  - Applies A/B-proven `libmpv2` fast flags (`profile=fast`, bilinear scaling, `opengl-pbo=yes`, `framedrop=vo`, `video-sync=audio`, `32 MiB` / `20 s` demuxer readahead) and 4 Hz UI position throttling so `DP-1` repaints never stall `DSI-1` playback.
  - **Smart Auto-HWDec Guard (`hwdecMode="auto"`):** Engages Qualcomm Venus `v4l2m2m-copy` hardware decoding for H.264 streams within the Venus AR50 sweet spot (`<= 65M px/s`: `1080p25/30` and `720p60`), and automatically switches to tuned software decoding if `1080p60` or VP9/AV1 is explicitly requested.
  - Live codec & hardware acceleration telemetry badge on the Mini Player (e.g., `1080p25 · H.264 · Venus HW` / `720p60 · H.264 · Venus HW`).
- **Fast Native InnerTube JSON + Parallel Atom/RSS Upstream Engine (`TubeClient`):**
  - **Built-In Mode (Default, Zero API Key):** Uses native C++/Qt InnerTube JSON (`youtubei/v1/{browse,search,next,player}`, `navigation/resolve_url`) for `< 1.5 s` Home Feed loads, channel search (`params=EgIQAg==`), `@handle` resolution, chapters/related videos, and fast-path `InnerTube (IOS)` stream playback.
  - **Parallel Chronological Atom/RSS Subscriptions:** Aggregates subscribed channels directly from `youtube.com/feeds/videos.xml` in exact chronological order with `★` Favorite Channel pinning and a dedicated `★ Favorites Only` feed.
  - **Hot-Updatable Persistent `yt-dlp` Fallback + Federated Servers:** Automatically falls back to the persistent warm `yt-dlp` worker (`~/.local/share/duostack/duotube/upstream/yt-dlp`, SmartTube player-client ladder, EJS JS runtime + optional PO-Token) and supports optional Piped / Invidious / Invidious Companion servers with 503 circuit-breaker failover.
- **Dual-Screen Multi-View Stage (`DSI-1` `1200×675`) & Decluttered Deck (`DP-1` `800×520`):**
  - **Top Screen (`DSI-1`):** Multi-View switcher (**`⊞ Cards`** 4-across, **`▤ 2-Col`** edge-to-edge 2-column, **`☰ Compact`** list, persisted in `libraryViewMode`), rounded 16:9 thumbnails with duration/`SHORT`/`★` badges, configurable Home Feed with dismissible first-run setup card & topic chips, quick Video Action bar (`▶ Play`, `+ Queue`, `+ Subscribe`, `★ Favorite`), Subscriptions split pane with `@handle` quick add, swipe volume/brightness HUD, Scrub Preview HUD, SponsorBlock skip toast, 5 s Next Up countdown, and top-screen OSK mirroring.
  - **Bottom Screen (`DP-1`):** Decluttered 4-row Mini Player (`+ Sub`/`★ Fav`, live `Venus HW` telemetry, `1.0x` speed, Chapters, Queue, Related, `-10s`/`+10s`, Volume, `☀ Top` brightness slider, `🌙 Dim` Cinema Dim, `🌙 Bg` lid-closed audio keep-awake) and a non-destructive **2-Column 6-Pane Settings Hub** (**`Home Feed`**, **`Playback & Video`**, **`Sources & Engine`**, **`Appearance`**, **`Controls`**, **`About`**) featuring IPS-optimized **`Midnight Slate` ↔ `Soft Dark`** themes (zero AMOLED Black) and universal vector white `✓` / red `✕` checkboxes (`DuoCheckBoxStyle`).

## Storage Locations

- Config, subscriptions, playlists & queue (`0600`): `~/.config/duostack/duotube/` (`config.json`, `subscriptions.json`, `playlists.json`, `queue.json`)
- Hot-updatable upstream `yt-dlp` zipapp: `~/.local/share/duostack/duotube/upstream/yt-dlp`
- Persistent worker script: `/usr/local/lib/duotube/duotube-backend-worker.py`

## Build & Self-Test

```bash
# Cross-compile ARM64 inside duofin-cross-trixie
cmake --build /src/build-arm64 --target duotube duotube-selftest -j$(nproc)

# Live Wayland self-test (isolated config + DUOTUBE_UPSTREAM_DIR)
./duotube-selftest --server http://127.0.0.1:<port> --shot-dir /tmp/shots
```
