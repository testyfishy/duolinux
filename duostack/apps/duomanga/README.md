# DuoManga v4 — Dual-Screen Manga & Comic Reader

**DuoManga** (`duomanga`, native `aarch64` C++20 / Qt 6 + OpenGL ES 3.0 binary) is a dual-screen manga and comic reader with full **DuoRead UI/UX parity**, supporting **Mangayomi JS** extensions, **Suwayomi / Tachiyomi**, **Kavita** (REST & OPDS-PSE), and **Local `.cbz` folders** on the **Retroid Pocket Duo Lite** (`DSI-1` top *Stage* + `DP-1` bottom *Deck*).

## Dual-Screen Architecture (v4)

- **Top Screen (`DSI-1` `1200×675` fullscreen — *Visual Browser & GPU Reader Stage*):**
  - **Visual Browser Stage:** Full-height **Cards / List / Compact** browser (persisted in `libraryViewMode`) with crisp non-overlapping status badges — sapphire blue **`✓ Library`**, emerald **`✓ Offline`**, and crimson **`✕`** broken indicators — plus **A–Z** & **Fuzzy Chapter** `DuoAlphabetOverlay` fast-scroll index, 520 ms long-press context menus with haptics, double-tap open, and infinite scroll.
  - **Pure-Art GPU Reader Canvas:** Pure `#000000` AMOLED Black OpenGL ES 3.0 reading canvas supporting **Vertical Strip (Continuous)**, **Fit Width**, **Fit Height**, and **Guided Panel Flow** (connected-component panel detection in `< 10 ms/page` and `220 ms` GPU camera animation), `100%`–`175%` zoom, `RTL`/`LTR` reading order, `RightEdgeOnly` brightness swipe HUD, and interactive top-screen OSK docking when `duo-kbd` opens.
- **Bottom Screen (`DP-1` `800×520` — *4-Tab Companion Deck*):**
  - **Zero Cold-Launch Login Flash:** Boots directly into the active library (`Library · <ActiveName>`) with zero Kavita login flash and clean 4-tab navigation (**`Reader`** [hidden when idle] · **`Library`** · **`Discover`** · **`Settings`**).
  - **`Library` Tab:** Unified control deck (zero 3-level nesting) with Search, filter chips (`All`, `★ Favs`, `Unread`, `Offline`, `History`, Custom Tags), `A–Z`/`Recent` sort, Selected Manga Showcase Card, Series Detail & Chapters Action Deck (chapters hosted full-height on `DSI-1`), and parallel Downloads Queue (`Safe 1×` / `Smart 2×` / `Fast 3×`) with lid-closed keep-awake.
  - **`Discover` Tab:** **`All Sources`** global browse + installed source pills, `Popular`/`Latest`/Search, batch **`🔍 Check Readable`** backed by persistent `manga_health.json` (skipping already-checked titles with manual single re-probe override), dynamic sapphire **`✓ Library`** badge refresh, **`⚙ Sources`** shortcut, and clean empty-state **`+ Add Sources`** CTA.
  - **2-Column Settings Hub (7 Categories):**
    1. **`Sources & Repos`** — Saved Mangayomi JS / Suwayomi repositories (auto-filtering Dart `sourceCodeLanguage: 0` entries), live search, language filter, `A–Z`/`Installed` sort, 1-tap Install + `Browse →`.
    2. **`Libraries`** — Manage Manga Extensions, Suwayomi, Kavita, and **Local CBZ** folder profiles.
    3. **`Tags`** — Custom user tag management and multi-tag series assignment.
    4. **`Reading`** — Layout, direction, theme, night warmth, download speed, GPU enhancers, and **`Auto-dim bottom screen`** (OFF by default) using custom vector `DuoToggleCheckBox` controls (white **`✓`** ON / bold red **`✕`** OFF) and permanently bright right-side violet scrollbars.
    5. **`Controls`** — Left/Right Trackpad Side, **`Trackpad Accel`** (`0–100%`) synced across inline and dark trackpads, stick/D-pad scroll & page modes, and OSK top-screen mirror.
    6. **`Backup & Sync`** — JSON config/library backup export & restore, self-signed HTTPS toggle, image cache clear, and server sign-out.
    7. **`About`** — App summary and plain-text technical architecture table.
  - **Redesigned 2-Column Reader Deck:** Compact top bar (**`🔍 Loupe`**, **`⚙`** 4-tab Tools drawer [`Display`, `Layout`, `Loupe`, `Chapters`], combined Hold-to-Wake **`🌙 Dim`**, **`✕`**), Left Column Live Reading Metrics + `◀ Prev Ch`/`Next Ch ▶` + `📑 Chapters`/`▶ Auto` (zero accidental bottom scrubber), and Right Column always-visible swappable **`DuoInlineTrackpadWidget`** with velocity-curved acceleration and kinetic momentum fling.
  - **1-Tap Live `🔍 Loupe` & `🌙 Dim` Trackpad:** Full-deck `2.5×`/`3.5×` speech-bubble loupe with panel minimap, plus unified Hold-to-Wake `DuoDarkTrackpadOverlay` (`DP-1` whisper-dim with zero touch bleed-through and top-center hold ring).
  - **1-Tap Source Migration (`⇄ Migrate`)** across installed sources transferring library membership and chapter page progress.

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
| Coalescing Async Persistence (`AsyncSaveWorker`) | `0 ms` main-thread I/O stall on config, health, tags, and library saves |

## Controls & Storage

- **Gamepad (`/dev/input/js*`):** Left/Right stick Y smoothly scrolls; D-Pad Left/Right turns pages respecting `RTL`/`LTR` (`lr_only` default in Page Mode); `L1`/`R1` switches chapters; `South` toggles `DuoDarkTrackpad`.
- **Storage:** Config (`0600`), `manga_health.json`, and `series_meta.json` under `~/.config/duostack/duomanga/`, cover cache under `~/.cache/duostack/duomanga/`, offline `.cbz` packs & SQLite WAL index under `~/DuoLibrary/Manga/`, and JSON backups under `~/DuoLibrary/Backups/duomanga-backup.json`.

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_ssh_key ./scripts/install-duo.sh root@10.55.0.1

# Live dual-screen Wayland self-test (53/53 checks)
./duomanga-selftest --server http://127.0.0.1:18098
```
