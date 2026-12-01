# DuoRead v3 — Dual-Screen Web Novel, Calibre-Web & EPUB Reader

**DuoRead** (`duoread`, `2.9 MB` stripped `aarch64` binary) is a native C++20 / Qt 6 + OpenGL ES dual-screen ebook and web-novel reader supporting **Calibre-Web** (OPDS + web login), **LNReader** QuickJS-NG plugins, and **local EPUB** files on the **Retroid Pocket Duo Lite** (`DSI-1` top *Stage* + `DP-1` bottom *Deck*).

## Dual-Screen Layout

- **Top Screen (`DSI-1` `1200×675` fullscreen — *Reader Stage*):**
  - Pixel-locked typography (`AMOLED`, `Midnight`, `Sepia`, `Paper`) across **Continuous Scroll** and zero-blur **Page-by-Page** modes, backed by a dedicated off-thread persistent `DuoTileRaster` tile pre-rasterizer.
  - `RightEdgeOnly` `DSI-1` brightness swipe HUD, single-stick scroll isolation (`Left` or `Right` analog stick), `L1`/`L2` & `R1`/`R2` chapter navigation, and interactive top-screen OSK docking.
- **Bottom Screen (`DP-1` `800×520` — *Companion Deck*):**
  - **Ergonomic 2-Column Read Deck:** Compact header (`⚙` unified Reader Tools, `🌙 Dim`, `✕`), Left Column with live reading metrics (chapter/book progress, word count, reading time at 250 wpm, session timer, `◀ Prev Ch` / `Next Ch ▶`, `★ Mark`, `Read ✓`), and Right Column with full-height **`DuoInlineTrackpadWidget`** (speed-sensitive velocity curve + kinetic 60 Hz momentum fling + persisted `⇄` left/right hand-swap).
  - **Unified `⚙` Reader Tools:** 1-tap tabs for **`Aa Display`** (debounced typography & line-spacing `-`/`+`), **`⚙ Scroll`** (trackpad acceleration slider), **`🧠 Memory`** (deterministic zero-LLM C++ **Entity Memory** for characters/sects/places + **Illustration Pinboard** & quick notes), and **`🔍 Search`** (off-thread SQLite FTS5 full-book search with 2-line snippets).
  - **`DuoDarkTrackpad` (`0/255` Backlight Off):** Explicit `🌙 Dim` (auto-dim OFF by default, toggleable in Settings) with zero touch bleed-through and top-center `88×88 px` emerald hold-to-wake ring.
  - **Library, Discover & Migration:** Immediate cold launch into LNReader/Local/Calibre libraries, sapphire blue **`✓ Library`** badge in Discover (distinct from emerald `✓ Offline` and red `✕`), persistent readability probe cache (`novel_health.json`), Smart Parallel `2×` downloads with lid-closed keep-awake, **1-Tap Source Migration (`⇄ Migrate`)** with fuzzy chapter matching, and uniform **Settings → About**.

## Storage Engine, CLI & Measured Benchmarks (SM6125)

| Capability | Measured Result |
|---|---|
| Instant Multi-Thousand-Chapter Open (3,523 ch) | `28,290 ms → 225.6 ms` cold (**`125×`**), `~80 ms` warm (up to **`350×`**) |
| Off-Thread Tile Pre-Rasterizer Spike | `229.16 ms → 0.103 ms` (**`2,225×`** lower main-thread spike) |
| Off-Thread SQLite WAL + FTS5 Search (3,514 ch) | `1,879 ms → 9.4–28 ms` SQLite (`1.4 ms` on 500 ch / **`103×`**) |
| Zstd `.duopack` Single-File Chapter Archives | **`14.1×`** smaller on 500 ch, **`~0.81 ms`** `mmap()` cached read |
| Native C++20 HTML5 DOM (`__duoDomQuery`) | **`17–33×`** faster than pure JS `cheerio` |
| Deterministic Entity Memory (windowed) | **`< 1 ms/ch`** (`8.5–56 ms` spoiler-free 24-ch window) |

### Headless Library Migration CLI (`--migrate-library`)

```bash
# Safely packs legacy loose .html chapters into verified Zstd .duopack archives
# and bulk-indexes all chapters into SQLite WAL + FTS5 (no display required):
duoread --migrate-library
```

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live Wayland self-test (27/27 checks incl. 3,500-ch open & <50 ms FTS5 search)
./duoread-selftest
```
