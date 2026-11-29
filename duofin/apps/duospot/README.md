# DuoSpot — Dual-Screen Spotify Client

**DuoSpot** is a lightweight C++20 / Qt 6 + `libmpv2` Spotify client built specifically for the **Retroid Pocket Duo Lite**:

- **Top Screen (`DSI-1` `1200x675` fullscreen) — *DuoSpot Library*:** Browse Playlists, Saved Albums, Search Results, and Queue with rounded cover art, plus automatic top-screen OSK mirroring whenever the bottom keyboard opens.
- **Bottom Screen (`DP-1` `800x600` deck) — *DuoSpot Player*:** 2-step API endpoint + OAuth Bearer token onboarding (with auto HTTP/HTTPS probe), Connect device switcher (`/me/player/devices` + optional local `librespot` / `libmpv2` preview playback), tactile `Prev` / `Play-Pause` / `Next` controls, Shuffle/Repeat, Volume, and `CinemaDim`.
