# Duo Suite Standardized UI Language

All standalone dual-screen applications in the `duofin` suite share one unified C++20/Qt6 design system implemented in `duo_shared` so switching between Video, Audiobooks, Manga/Comics, Ebooks, and Music feels native and cohesive on the **Retroid Pocket Duo Lite**.

## 1. Surface & Theme Tokens (`duo_theme.h` / `duo_theme.cpp`)

| Surface Token | Midnight Slate (IPS Default) | High-Contrast Dark (Optional) |
| --- | --- | --- |
| Canvas (`#DuoRoot`, `#PageContainer`, `#ScrollContent`) | `#0D1117` | `#000000` |
| Cards (`#CardFrame`, `QGroupBox`) | `#121823` | `#08080C` |
| Inputs (`QLineEdit`, `QComboBox`, `#UserPill`) | `#151C28` | `#0B0B10` |
| Buttons | `#1A2332` | `#111118` |
| Primary Text / Secondary Text / Muted Text | `#F1F5F9` / `#94A3B8` / `#64748B` | `#DCE3EE` / `#8B95A7` / `#566073` |
| Borders (`border` / `borderSoft`) | `#2A364B` / `#222C3D` | `#232332` / `#1A1A26` |
| Destructive (`#DangerButton`) | `#7F1D1D` / `#EF4444` | `#450A0A` / `#DC2626` |

Selected pill/tab backgrounds mix a subtle accent tint (`12%–20%`) into the canvas rather than a fixed hue, keeping every app's IPS-tuned Midnight Slate / Soft Dark look consistent without pure-black IPS crush.

## 2. Per-App Signature Accents (`duoshared::appBrand(AppId)`)

| App | Role | Accent | Primary Button | Icon Glyph |
| --- | --- | --- | --- | --- |
| **DuoFin** | Jellyfin Video | `#38BDF8` (Sky) | `#075985` | Play triangle |
| **DuoBooks** | Audiobookshelf | `#F59E0B` (Amber) | `#B45309` | Headphones + equalizer |
| **DuoManga** | Kavita Manga / Comics | `#A855F7` (Violet) | `#7E22CE` | Asymmetric comic panels |
| **DuoRead** | Calibre-Web Ebooks | `#10B981` (Emerald) | `#047857` | Open book pages |
| **DuoTube** | YouTube Music | `#F43F5E` (Rose) | `#BE123C` | Music eighth notes |
| **DuoSpot** | Spotify | `#22C55E` (Green) | `#15803D` | Music eighth notes |
| **DuoSetup** | First-Run App Selector | `#38BDF8` (Sky) | `#0284C7` | Dual-screen icon |

All desktop icons share the identical dark obsidian rounded-squircle silhouette showing the upper `16:9` screen (`DSI-1`), hinge glow bar, and lower `4:3` companion control deck (`DP-1`).

## 3. Handheld Touch Ergonomics

- **Interactive controls (`QPushButton`, `QLineEdit`, `QComboBox`, nav tabs):** Minimum `48px` outer touch height (`min-height: 36px` + vertical padding + border) and `8–12px` layout spacing.
- **Sliders (`TouchSlider`):** `40px` vertical hit region, `14px` groove, `30px` circular handle, instant press-anywhere scrub.
- **Touch scrolling:** `QScroller::LeftMouseButtonGesture` applied uniformly via `enableTouchScroll(...)`, `enableHorizontalTouchScroll(...)`, and `enableTouchCombo(...)`.

## 4. Dual-Screen Architecture Grammar

- **Visual Consumption Apps** (`DuoFin`, `DuoManga`, `DuoRead`):
  - **Top (`DSI-1` `1200×675`, fullscreen):** Pure `#000000` viewing Stage (video, manga canvas, ebook page, or idle showcase).
  - **Bottom (`DP-1` `800×600`, maximized below Plasma panel):** Deck switching seamlessly between **Library** browsing and **Reader/Playback Controls + Settings**.
- **Audio Apps** (`DuoBooks`, `DuoTube`, `DuoSpot`):
  - **Top (`DSI-1`, fullscreen):** Library browser, search, offline downloads, and metadata showcase.
  - **Bottom (`DP-1`, maximized below panel):** Companion Idle card or full Active Media Player.
- **Shared Controls:** `DuoHeaderBar` navigation header, `readDeviceTelemetry()` (`<battery>% · HH:mm`), `CinemaDimOverlay` blackout wake screen, and `/dev/input/js*` non-grabbing `DuoGamepad` support (`L1`/`R1` chapter/track step, D-Pad/sticks navigation).
