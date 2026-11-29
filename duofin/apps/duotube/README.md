# DuoTube — Dual-Screen YouTube & YouTube Music Client

**DuoTube** is a lightweight C++20 / Qt 6 + `libmpv2` dual-screen **YouTube Video + YouTube Music** client tailored to the **Retroid Pocket Duo Lite**, drawing proven architecture from **PlasmaTube**, **FreeTube**, and **NewPipe**:

- **Top Screen (`DSI-1` `1200x675` fullscreen) — *DuoTube Library*:** `Home`, local `Subscriptions`, `Playlists`, `Search`, and `Queue` views, edge-to-edge `TubeVideoWidget` (`QOpenGLWidget` + `libmpv2` OpenGL render context `vo=libmpv` with `hwdec=auto-safe` and adaptive video/audio pairing), plus automatic top-screen OSK mirror when the bottom keyboard opens.
- **Bottom Screen (`DP-1` `800x600` deck) — *DuoTube Player*:** Toggleable **Music Only** switch (`musicOnlyMode`), **Browse Library / Show Video** stage switch, quality cap selector (`360p`–`1080p`), SponsorBlock auto-skip (`SB On/Off`), playback speed selector, local channel `+ Subscribe` persistence (`subscriptions.json`), chapter jump selector, `TouchSlider` timeline, tactile `Prev` / `Pause` / `Next` / `Shuffle` / `Repeat` transport, Volume, `Cinema Dim`, and 2-step multi-backend setup (Piped / Invidious auto-probe or local `yt-dlp`).
