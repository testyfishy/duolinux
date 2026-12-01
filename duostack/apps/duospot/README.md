# DuoSpot — Dual-Screen Spotify Client

**DuoSpot** (`duospot`, `587 KB` stripped `aarch64` binary) is a native C++20 / Qt 6 + `libmpv2` dual-screen **Spotify Connect & preview** client built for the **Retroid Pocket Duo Lite** (`DSI-1` top *Stage* + `DP-1` bottom *Deck*).

## Dual-Screen Layout

- **Top Screen (`DSI-1` `1200×675` fullscreen — *Stage*):**
  - Browse **Playlists**, **Liked Songs**, **Saved Albums**, **Search Results**, and **Queue** with rounded album art, `28 px` touch-scrub scrollbars, emerald-green `A–Z` fast-scroll badge with LRA haptic ticks, `4 px` loading bar with stale-tap guard, `EdgeStrips` volume/brightness swipe HUD, and interactive top-screen OSK docking.
- **Bottom Screen (`DP-1` `800×600` maximized — *Deck*):**
  - **OAuth2 PKCE** authentication with automatic `401` token refresh (plus API endpoint auto-probe).
  - Optically centered 2× HiDPI vector Play/Pause/Stop transport icons, live seek timestamp preview, **Spotify Connect** device transfer (`/me/player/devices` + optional local `librespot` / `libmpv2` preview playback), Shuffle/Repeat, debounced volume control, **`🌙 Bg`** lid-closed background playback (`duo-lid`), rich **2s hold Cinema Dim**, and uniform **Settings → About**.

## Storage Locations

- Config & OAuth tokens (`0600`): `~/.config/duospot/config.json`

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live Wayland self-test
./duospot-selftest
```
