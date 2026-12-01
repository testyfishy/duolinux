# DuoTube — Dual-Screen YouTube & YouTube Music Client

**DuoTube** (`duotube`, `652 KB` stripped `aarch64` binary) is a native C++20 / Qt 6 + `libmpv2` dual-screen **YouTube Video and YouTube Music** client built for the **Retroid Pocket Duo Lite** (`DSI-1` top *Stage* + `DP-1` bottom *Deck*).

## Dual-Screen Layout

- **Top Screen (`DSI-1` `1200×675` fullscreen — *Stage*):**
  - Edge-to-edge `TubeVideoWidget` (`QOpenGLWidget` + `libmpv2` OpenGL render context with `hwdec=auto-safe` for Venus hardware decoding and clean GL surface clear on Stop).
  - `Home`, local `Subscriptions`, `Playlists`, `Search`, and `Queue` views with `28 px` touch-scrub scrollbars, `A–Z` fast-scroll on Subscriptions & Playlists, and `4 px` loading progress bars.
  - `FullSplit` (video) / `EdgeStrips` (library) vertical swipe HUD for Volume & `DSI-1` brightness, live **Scrub Preview HUD**, **SponsorBlock auto-skip toast pill**, **5s Next Up** countdown card, and interactive top-screen OSK docking.
- **Bottom Screen (`DP-1` `800×600` maximized — *Deck*):**
  - Optically centered 2× HiDPI vector Play/Pause/Stop transport icons, `TouchSlider` timeline, playback speed, chapter jump selector, and **`Music Only`** toggle.
  - Multi-backend setup supporting **Piped / Invidious** auto-probe or local **`yt-dlp`**, quality cap (`360p`–`1080p`), SponsorBlock toggle, local channel `+ Subscribe` persistence (`subscriptions.json`), **`🌙 Bg`** lid-closed audio keep-awake (`duo-lid` + `DuoScreenInhibitor`), **2s hold Cinema Dim**, and uniform **Settings → About**.

## Storage Locations

- Config & subscriptions (`0600`): `~/.config/duotube/config.json`, `~/.config/duotube/subscriptions.json`

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live Wayland self-test
./duotube-selftest
```
