# DuoFin — Dual-Screen Jellyfin Client

**DuoFin** (`duofin`, `1.1 MB` stripped `aarch64` binary) is a native C++20 / Qt 6 + `libmpv2` dual-screen **Jellyfin** client for movies, TV shows, and music on the **Retroid Pocket Duo Lite** (`DSI-1` top *Stage* + `DP-1` bottom *Deck*).

## Dual-Screen Layout

- **Top Screen (`DSI-1` `1200×675` fullscreen — *Stage*):**
  - Fullscreen `libmpv2` OpenGL video playback tuned for `1080p` / `10 Mbps` Qualcomm Venus hardware decoding (`hwdec=auto-safe`).
  - Rich idle showcase with backdrop, taglines, Director/Cast metadata, and `♥ Favorite` / `✓ Watched` status.
  - Dedicated **Music Stage** featuring album art, live tracklist, synced **`♪ Lyrics`**, **`✨ Mix`** Instant Mix radio, `♡`/`♥` favorites, and horizontal transport/seek/volume bar.
  - Vertical swipe HUD (`FullSplit` / `EdgeStrips`) for Volume (`0%`–`100%`) on the left and `DSI-1` brightness on the right, live **Trickplay visual Scrub Preview HUD**, **`⏭ Skip Intro` / `Credits`** toast pills (`/MediaSegments/{id}` with chapter fallback), and **5s Next Up** countdown cards.
  - Always-on interactive top-screen OSK docking when `duo-kbd` opens on `DP-1`.
- **Bottom Screen (`DP-1` `800×600` maximized — *Deck*):**
  - AMOLED Black / Midnight Slate touch browser with `28 px` scrub scrollbars, `A–Z` fast-scroll index badges + LRA haptic ticks, `All` / `Unwatched` / `♥ Favorites` & `A–Z` / `Newest` / `Year` chips, auto-pagination (`> 250` items), and `4 px` loading progress bars.
  - Optically centered 2× HiDPI vector Play/Pause/Stop transport icons, exact live-mpv Stop/Seek/Resume sync with instant `ActiveEncodings` teardown, one-tap Played/Favorite/Similar actions, **`🌙 Bg`** lid-closed background music playback, and **2s hold Cinema Dim** (`DP-1` hardware backlight dimming).
  - **2-column grouped Settings** (`Display & UI`, `Playback`, `Audio & Subs`, `Dim & Power`, `Account & Tools`, plus uniform **About**) with smart Preferred/Secondary Audio & Subtitle language auto-selection and Jellyfin Quick Connect login.

## Storage Locations

- Config & auth token (`0600`): `~/.config/duofin/config.json`

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live Wayland self-test (126/126 checks)
./duofin-selftest
```
