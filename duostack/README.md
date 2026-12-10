# DuoStack (`duostack/`)

`duostack/` is an in-repo **GPLv3** **C++20 / Qt 6 + OpenGL ES + `libmpv2`** application suite inside [`duolinux`](../README.md), purpose-built for the **Retroid Pocket Duo Lite** (`DSI-1` `1200×675` fullscreen *Stage* on top + `DP-1` `800×600` maximized *Deck* on bottom, `800×520` below the Plasma panel), with automatic `--single-screen` windowed fallback for desktop testing.

Every application builds on the shared [`duo_shared`](shared/) C++20 core and adheres to the suite-wide minimalist UI design language ([`shared/UI_LANGUAGE.md`](shared/UI_LANGUAGE.md)):
- **IPS-optimized Midnight Slate & Soft Dark palettes** (with optional high-contrast dark tokens in `duo_theme.cpp`) with `28 px` vertical touch-scrub scrollbars (`SharedTouchScrollBarFilter`), `0 px` horizontal scrollbars, `A–Z` fast-scroll index badges with `aw86927-haptics` `EV_FF` LRA detent ticks (toggleable globally in DuoLite Control via `~/.config/duo/ui-haptics`), `4 px` loading progress bars, optically centered 2× HiDPI vector transport icons, custom white `✓` / red `✕` vector toggles (`DuoToggleCheckBox`), zero developer jargon on user-facing screens, and a uniform theme-aware **Settings → About** card carrying moved runtime/hardware technical details.
- **Always-On Interactive Top-Screen OSK Docking:** When `duo-kbd` opens on `DP-1`, the live interactive Deck (`DuoOskDockHost`) seamlessly docks onto the `DSI-1` touchscreen so you can tap inputs and type without juggling windows.
- **`DSI-1` Swipe Gestures & Live Stage HUDs:** Vertical swipes adjust **Volume (`0%` Mute – `100%`)** on the left and **`DSI-1`-only brightness** on the right without pausing playback; translucent AMOLED **Scrub Preview HUDs**, **Skip Intro / SponsorBlock toast pills**, and **5s Next Up** countdown cards float cleanly over content.
- **`DuoDarkTrackpad` (`0/255` Backlight Off) & Cinema Dim (`2 s` Hold):** Cuts the bottom `DP-1` backlight completely off while keeping `ft5x06` capacitive touch alive for eyes-free scrolling, page turns, and LRA haptic feedback (zero touch bleed-through, top-center hold-to-wake progress ring in reader/gaming apps; `2 s` hold-to-unlock Cinema Dim in media players).
- **Lid-Closed Low-Power Audio & Downloads (`🌙 Bg`):** Signals `duo-lid` (`duo-audio-keepawake.pid` / `syncDownloadKeepAwakePid()`) to keep audio playback or queued manga, novel, and Steam depot downloads running over Wi-Fi with the clamshell closed, then auto-suspends cleanly on completion.
- **Shared Native C++20 Engine & Lockstep Dual-Window Controls:** Built-in SQLite WAL + FTS5 (`DuoSqliteStore`), native C++20 HTML5/CSS DOM (`DuoNativeDom` + QuickJS-NG bridge), `.cbz` and Zstd `.duopack` archives (`DuoChapterPack`), merged `keepAbove`/`noBorder` `rule=3` KWin Wayland placement rules, and the [`duo-sync-minimize`](packaging/kwin-scripts/duo-sync-minimize/contents/code/main.js) KWin 6 script keeping Stage and Deck synchronized on `Select` tap (minimize/restore) and `2 s` hold (close both).

---

## Applications (9 Native `aarch64` Binaries on Debian 13 `trixie`)

**Powered by Open Upstream Ecosystems:** DuoStack apps connect directly to established upstream servers, plugin ecosystems, emulators, and runtimes (`libmpv2`, `yt-dlp` / Piped / Invidious / SponsorBlock, Jellyfin, Audiobookshelf, Kavita / Suwayomi / Mangayomi JS plugins, Calibre-Web / LNReader JS plugins, Spotify Connect / `librespot`, RetroArch / `libretro` cores / PPSSPP / Azahar, and Hangover Wine / Box64 / FEX / DXVK / `DepotDownloader`). Upstream updates — new plugins, scraper fixes, emulator cores, `yt-dlp` extractors, and Wine/Box64/DXVK/DepotDownloader speedups — flow straight into DuoStack without rewriting the dual-screen UI.

| App | Binary | Stripped Size | Deep-Dive Guide | Purpose & Dual-Screen Architecture (`DSI-1` Stage + `DP-1` Deck) |
|---|---|---|---|---|
| **DuoFin** | `duofin` | `1.1M` | [`src/README.md`](src/README.md) | **Jellyfin** video, TV & music — `keepAbove` fullscreen showcase, dedicated **Music Stage** (synced `♪ Lyrics`, `✨ Mix` radio, `🌙 Bg`), `1080p`/`10 Mbps` Venus HW streaming, Trickplay scrub preview, `⏭ Skip Intro`/`Credits`, 5s Next Up, exact Stop/Seek/Resume sync, 2-column Settings, smart audio/sub auto-select |
| **DuoTube** | `duotube` | `652K` | [`apps/duotube/README.md`](apps/duotube/README.md) | **YouTube** & YouTube Music — `libmpv2` OpenGL Stage, `FullSplit`/`EdgeStrips` swipe HUD, live Scrub Preview, SponsorBlock auto-skip toast pill, 5s Next Up, `Music Only` toggle, `Piped`/`Invidious` + local `yt-dlp`, `360p`–`1080p` cap, chapters, `🌙 Bg` |
| **DuoBooks** | `duobooks` | `715K` | [`apps/duobooks/README.md`](apps/duobooks/README.md) | **Audiobookshelf** — top-screen library/chapters & cover view (`A–Z` fast-scroll, `All`/`Unfinished`/`Offline` filters, 2-card Settings); bottom multi-track `DuoMpvAudio` player with instant Resume/Finished sync, bookmarks, offline downloads, sleep timer, `🌙 Bg` lid-closed play |
| **DuoManga v3** | `duomanga` | `2.4M` | [`apps/duomanga/README.md`](apps/duomanga/README.md) | **Kavita**, **Tachiyomi / Suwayomi** & **Mangayomi JS** — off-thread decode + GLES 3.0 PBO (`210×` less hitch), ARM64 NEON `GL_R8` grayscale (`4×` less VRAM), Zero-Copy Auto-Crop (`+70.1%`), Anti-Moiré screentone shader, pure-C++ Guided **Panel Flow**, live `DP-1` **2.5× Loupe**, `.cbz` packs, SQLite WAL, Native DOM (`23.3×`), `⇄ Migrate`, Smart Parallel `2×` downloads, `DuoDarkTrackpad` |
| **DuoRead v3** | `duoread` | `2.9M` | [`apps/duoread/README.md`](apps/duoread/README.md) | **Calibre-Web**, **LNReader** & **EPUB** — instant O(1) multi-thousand-chapter open (`125×–350×` faster), off-thread tile pre-rasterizer (`2,225×` lower spike), off-thread SQLite WAL + FTS5 search (`1.4–28 ms`), Zstd `.duopack` (`14.1×` smaller), deterministic Entity Memory & Illustration Pinboard, Discover blue `✓ Library` badge & persistent readability cache, velocity/fling `DuoDarkTrackpad`, `⇄ Migrate`, `--migrate-library` CLI |
| **DuoSpot** | `duospot` | `587K` | [`apps/duospot/README.md`](apps/duospot/README.md) | **Spotify** Connect, `librespot` & `libmpv2` preview — OAuth2 PKCE + automatic `401` refresh, playlists, Liked Songs, albums, search & queue, Connect device transfer, debounced volume, `🌙 Bg` lid-closed play & rich Cinema Dim |
| **DuoRetroid v2** | `duoretroid` | `716K` | [`apps/duoretroid/README.md`](apps/duoretroid/README.md) | **Dual-Screen Retro, `libretro` & Recompiled Native Ports** — native C++20 frontend & embedded `libretro` host (`Cocoon Dual` / `iiSU Nostalgia` / `ES-DE` themes), **19 hardware-tested consoles** + **Recompiled Native Ports** (*NFS: Underground 2*), **20-entry BIOS registry**, native RomM 5.4.1 cloud library & 3-way save sync, Dolphin 2503 Phase A (FP16 TEV + QSEED3+RCAS), ARMSX2 3.0.1 Phase B (IR PGO + UMA ring + Mesa `0007` FP16 FS), Azahar Phase B (`FIX-0` + FP16 TEV + QSEED3 `856×480`), PPSSPP v1.20.4, Vita3K, RetroArch + universal `libduo_sched.so` v2 |
| **DuoSteam v2** | `duosteam` | `997K` | [`apps/duosteam/README.md`](apps/duosteam/README.md) | **Local Windows & Steam Games** — `50–60 MB` RSS native runner, 100% passwordless QR-only hard login gate (`AES-256-GCM` vault), automatic bidirectional Steam Cloud Sync, **16 Tier 1 native ARM64 engine families** (`0%` x86), `Wine 11.16 Hangover` + `FEX-2612` (`0001..0008`) + `Box64 v0.4.5` + ARM64EC `DXVK 2.7.1` ICF/UMA + `vkd3d-proton v2.14.1` + `duo_unity_opt.dll` v2 + auto PE32/PE32+ EVMD + opt-in `VkLayer_duo_rcas` + universal `libduo_sched.so` v2, `PeInspector`, Zstd-1 `SaveSnapshotter`, `/dev/uinput` `DP-1` PC Trackpad & Macro Deck |
| **DuoSetup** | `duosetup` | `587K` | [`apps/duosetup/README.md`](apps/duosetup/README.md) | **DuoStack Onboarding Hub** — unified live status dashboard, `.desktop` visibility toggles, HTTP/HTTPS auto-probe, Jellyfin Quick Connect, and `0600` native credential setup across DuoStack clients + [`OpenMobileGuac`](https://github.com/testyfishy/OpenMobileGuac) (`DuoGuac`) |

---

## Shared Core (`shared/`)

| Module | Purpose |
|---|---|
| `duo_theme.{h,cpp}` | IPS-optimized Midnight Slate & Soft Dark stylesheets (plus optional high-contrast dark tokens; `28 px` vertical scrub scrollbar + `SharedTouchScrollBarFilter`, `0 px` horizontal scrollbar, `4 px` `createLoadingBar()`, uniform `QDialog` / Settings `About` framing, custom white `✓` / red `✕` `DuoToggleCheckBox`), per-app brand accents (`AppId`), `TouchSlider`, `DuoAlphabetOverlay` + `attachAlphabetFastScroll()`, `DuoScrubOverlay`, `DuoToastPill`, `DuoNextUpCard`, 2× HiDPI `transportIcon()`, and `CinemaDimOverlay` (2s hold-to-unlock with LRA haptic confirm and hardware bottom-backlight dim/restore) |
| `duo_dark_trackpad.{h,cpp}` | Solid-black `0/255` backlight-off `DuoDarkTrackpadOverlay` & `DuoInlineTrackpadWidget` with zero touch bleed-through (`WA_AcceptTouchEvents` + `qApp` event filter), speed-sensitive scroll acceleration + kinetic momentum fling, L/R tap/swipe page turns with LRA micro-ticks, and top-center `88×88 px` hold-to-wake emerald progress ring |
| `duo_sqlite_store.{h,cpp}` | Zero-`-dev`-dependency SQLite3 WAL + FTS5 wrapper (`dlopen("libsqlite3.so.0")`) with `256 MB` `mmap_size`, `32 MB` `cache_size`, KV store, aligned `rowid` FTS5 indexing, and 2-pass exact-then-prefix BM25 `searchBook()` |
| `duo_chapter_pack.{h,cpp}` | Uncompressed `.cbz` (ZIP STORE + `zlib` CRC32) writer & `mmap()` random-access reader for manga, plus single-file Zstd `.duopack` (`dlopen("libzstd.so.1")` with `zlib` fallback) for novels |
| `duo_native_dom.{h,cpp}` & `duo_native_dom_qjs.cpp` | Pure-C++20 HTML5 tokenizer + CSS selector engine (`__duoDomQuery` QuickJS-NG bridge with 4-slot parsed-doc LRU cache, `17–33×` faster than pure JS `cheerio`) |
| `duo_haptics.{h,cpp}` | Singleton `DuoHaptics` lazily opening `aw86927-haptics` `EV_FF` for `12 ms` light detent ticks (`playTick()`) and `22 ms` confirm pulses (`playConfirm()`), gated by `~/.config/duo/ui-haptics` |
| `duo_screen_router.{h,cpp}` | `DSI*` Stage (`keepAbove` + `noBorder`) + `DP*` Deck output placement via Qt Wayland & `org.kde.KWin /Scripting`, `acquireSingleInstanceLock()`, and `wireDualWindowClose()` |
| `duo_osk.{h,cpp}` | Watches `$XDG_RUNTIME_DIR/duo-osk.on` (`duo-kbd` state), powers **interactive full-Deck top-screen docking** (`DuoOskDockHost` + `DuoOskDeckPlaceholder`), compacts bottom controls, and builds `buildServerUrlCandidates()` HTTP/HTTPS probe URLs |
| `duo_power.{h,cpp}` | Bottom backlight read/set helpers (`duo-bottom-backlight`), `$XDG_RUNTIME_DIR/duo-audio-keepawake.pid` & `syncDownloadKeepAwakePid()` `duo-lid` integration, `enterBackgroundAudioPlay()`, and `DuoScreenInhibitor` |
| `duo_stage_gestures.{h,cpp}` | `DuoGestureOverlayWidget` translucent vertical `%` HUD and `DuoStageGestureFilter` (`FullSplit`, `EdgeStrips`, `RightEdgeOnly`: left = Volume `0%`..`100%`, right = `DSI-1` brightness via PowerDevil D-Bus) |
| `duo_gamepad.{h,cpp}` | Non-grabbing handheld evdev gamepad input (`L1`/`L2`/`R1`/`R2`, D-pad, triggers, analog sticks with selectable stick isolation) |
| `duo_mpv_audio.{h,cpp}` & `duo_mpv_dl.{h,cpp}` | Lightweight `libmpv2` audio engine (`ao=pipewire,pulse,alsa`, speed, seek, volume/mute, chapters) and runtime symbol loader |
| `duo_ui.{h,cpp}`, `duo_icon.{h,cpp}`, `duo_paths.{h,cpp}` | Shared `DuoHeaderBar`, `DuoStepHeader`, `DuoLibrary` standard paths, touch helpers, and bundled SVG/Qt launcher icons |

---

## Cross-Building on an x86_64 Host (Recommended)

`duostack/` ships a reproducible `debian:trixie` (`amd64 → arm64`) Docker toolchain ([`Dockerfile.cross`](Dockerfile.cross) + [`cmake/toolchain-aarch64-debian.cmake`](cmake/toolchain-aarch64-debian.cmake)) that cross-compiles all 9 release binaries and all 9 `*-selftest` harnesses with zero QEMU CPU emulation:

```bash
cd duostack
./scripts/cross-build.sh
```

Stripped `aarch64` binaries are written to `duostack/build-arm64/` (ignored by git).

### Deploying to the Duo Lite

Ensure the handheld is reachable over USB (`10.55.0.1`) or Tailscale/Wi-Fi, then run:

```bash
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1
```

`install-duo.sh` automatically:
1. Installs runtime `libmpv2` if missing on the device.
2. Installs `/usr/local/bin/duofin` and all sub-apps (`duobooks`, `duomanga`, `duoread`, `duotube`, `duospot`, `duosetup`, `duoretroid`, `duosteam`) along with SVG icons and `.desktop` launcher entries.
3. Merges all Stage/Deck rules from `packaging/kwin-rules.ini` and `apps/*/packaging/kwin-rules.ini` into `/home/duo/.config/kwinrulesrc` (preserving existing rules), installs & enables the [`duo-sync-minimize`](packaging/kwin-scripts/duo-sync-minimize/contents/code/main.js) KWin 6 script, and reloads KWin.

---

## Native Build (Desktop Linux or Direct on ARM64)

```bash
sudo apt install --no-install-recommends \
  build-essential cmake ninja-build pkg-config \
  qt6-base-dev libqt6opengl6-dev libgl-dev libgles-dev libmpv-dev zlib1g-dev

cd duostack
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./build/duofin --help
```

---

## Live End-to-End Hardware Verification

All 9 applications ship standalone Wayland self-test harnesses (`*-selftest` + local mock servers) exercising dual-screen KWin `rule=3` placement, auto HTTP/HTTPS probing, interactive OSK docking, touch/gamepad/uinput controls, `libmpv2`/GLES pipelines, SQLite WAL+FTS5, Zstd/CBZ packs, QR auth, and `0600` config persistence directly on the Duo Lite (`DSI-1` `1200×675` + `DP-1` `800×600`):

- `duofin-selftest`: **126/126** passed (`0` failed)
- `duobooks-selftest`: **33/33** passed (`0` failed)
- `duomanga-selftest`: **64/64** passed (`0` failed)
- `duoread-selftest`: **27/27** passed (`0` failed, incl. 3,500-ch instant open & `< 50 ms` FTS5 search)
- `duosteam-selftest`: **12/12** dual-screen + **12/12** `--single-screen` passed (`0` failed)
- `duoretroid-selftest`: **12/12** passed (`0` failed — A73 thread, GLES, save states, BIOS verification, Turnip ICD, RomM, Recompiled Ports Manager E2E)
- `duotube-selftest`: **PASS** (video, audio, SponsorBlock, Invidious, `yt-dlp`)
- `duospot-selftest`: **PASS** (PKCE refresh, Liked Songs, queue, Connect device/volume)
- `duosetup-selftest`: **PASS** (default-all-ON `.desktop` toggles, OSK dock, live credential test/save)
