# DuoManga v3 — Dual-Screen Manga & Comic Reader

**DuoManga** (`duomanga`, `2.4 MB` stripped `aarch64` binary) is a native C++20 / Qt 6 + OpenGL ES 3.0 dual-screen manga and comic reader for **Kavita**, **Tachiyomi / Suwayomi**, and **Mangayomi JS** plugins on the **Retroid Pocket Duo Lite** (`DSI-1` top *Stage* + `DP-1` bottom *Deck*).

## Dual-Screen Layout

- **Top Screen (`DSI-1` `1200×675` fullscreen — *Reader Stage*):**
  - Pure `#000000` AMOLED Black OpenGL ES 3.0 reading canvas supporting **Continuous Scroll**, **Fit Width**, **Fit Height**, and **Guided Panel Flow** (4th layout mode with connected-component panel detection in `< 5.2 ms/page` and `220 ms` GPU camera animation), plus `100%`–`175%` zoom and `RTL` / `LTR` direction.
  - `RightEdgeOnly` `DSI-1` brightness swipe HUD, live **Page Scrub Preview HUD**, and interactive top-screen OSK docking when `duo-kbd` opens.
- **Bottom Screen (`DP-1` `800×520` — *Companion Deck*):**
  - Direct-to-Library startup with `Library · <ActiveName>`, **Discover** (infinite scroll + batch `🔍 Check` readability verifier), **Offline**, dynamic **Reader** tab, and **Settings** (including Library Manager edit-in-place and uniform **About** card).
  - Live **`🔍 Loupe`** sub-tab displaying a page minimap with detected panel outlines and a **2.5× speech-bubble loupe** strictly inside `800×520`.
  - **`🌙 Trackpad` (`DuoDarkTrackpad`):** Cuts `DP-1` backlight to `0/255` while keeping `ft5x06` capacitive touch alive for eyes-free page turns, scrolling, LRA haptic micro-ticks, and top-center hold-to-wake.
  - **1-Tap Source Migration (`⇄ Migrate`)** across Kavita, Suwayomi, and Mangayomi JS extensions, plus a resilient parallel download queue (`Safe 1×` / `Smart Parallel 2×` / `Fast 3×`) with Cloudflare/stub auto-throttle, pause/resume, and lid-closed Wi-Fi download keep-awake.

## Rendering Pipeline & Hardware Benchmarks (SM6125)

| Optimization | Measured Result |
|---|---|
| Off-thread Decode + GLES 3.0 4-PBO Async Upload | `452.9 ms → 2.16 ms` main-thread block (**`210×`** less hitch) |
| ARM64 NEON Single-Channel `GL_R8` Grayscale Path | **`4.0×`** less VRAM (`16.48 → 4.12 MB`), **`14.0×`** faster upload (`96.19 → 6.86 ms`) |
| Zero-Copy GPU White/Black Margin Auto-Crop | **`+70.1%`** usable panel area |
| Adreno 610 Anti-Moiré Screentone Shader | Mipmapped 4-tap RGSS eliminating halftone shimmer |
| Native C++20 HTML5 DOM (`__duoDomQuery`) | `364.05 → 15.64 ms` (**`23.3×`** faster JS extension scraping) |
| `.cbz` `mmap()` Packs & SQLite WAL Index | `1.37 ms` read, `21 → 1` inode per chapter, legacy loose-PNG auto-discovery |
| Off-Thread DCT Cover Decoding | `382.6 → 44.3 ms` (**`8.63×`** faster, **`19.5×`** less RAM) |

## Controls & Storage

- **Gamepad (`/dev/input/js*`):** Left/Right stick Y smoothly scrolls; D-Pad Left/Right turns pages respecting `RTL`/`LTR` (`lr_only` default in Page Mode); `L1`/`R1` switches chapters; `South` toggles `DuoDarkTrackpad`.
- **Storage:** Config (`0600`) at `~/.config/duomanga/config.json`, cover cache at `~/.cache/duomanga/covers/`, offline `.cbz` packs & SQLite WAL index under `~/.local/share/duomanga/`.

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live Wayland self-test (64/64 checks)
./duomanga-selftest
```
