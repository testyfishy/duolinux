# DuoTube — Dual-Screen YouTube Music Client

**DuoTube** is a lightweight C++20 / Qt 6 + `libmpv2` YouTube Music client tailored to the **Retroid Pocket Duo Lite**:

- **Top Screen (`DSI-1` `1200x675` fullscreen) — *DuoTube Library*:** Home / Trending, Search, Playlists, Queue browser, and automatic top-screen OSK mirror when the bottom keyboard opens.
- **Bottom Screen (`DP-1` `800x600` deck) — *DuoTube Player*:** Active `DuoMpvAudio` player with rounded album art, `TouchSlider` timeline, tactile `Prev` / `Play-Pause` / `Next` buttons, Shuffle / Repeat, Volume, `CinemaDim` overlay, 2-step instance setup (Piped / Invidious with auto HTTP/HTTPS probe or local `yt-dlp` direct mode), and quick search trigger.
