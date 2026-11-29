# DuoStack (`duostack/`)

`duostack/` is an in-repo **GPLv3** **C++20 / Qt 6 + `libmpv2`** subproject inside [`duolinux`](../README.md), maintained strictly in connection with the **Retroid Pocket Duo Lite** hardware (`DSI-1` `1200×675` fullscreen *Stage* on top + `DP-1` `800×600` maximized *Deck* on bottom) rather than as a standalone repository, with automatic single-screen windowed fallback (`--single-screen`) for desktop testing.

All seven applications share the common [`duo_shared`](shared/) UI core, standardized typography/spacing, true `#000000` **AMOLED Black** + **Midnight Slate** themes, automatic HTTP/HTTPS URL probing (accepting bare `host:port` without schemes or failing back cleanly), 2-step server-first onboarding, **interactive full-Deck top-screen OSK docking** onto `DSI-1` when `duo-kbd` opens on `DP-1`, **`DSI-1` swipe gestures** with a translucent vertical `%` HUD, **2-second hold-to-unlock Cinema Dim** with hardware bottom-screen backlight dimming, single-instance lockfiles + simultaneous dual-window close, hardware gamepad support (`DuoGamepad`), and merged `keepAbove`/`noBorder` `rule=3` KWin Wayland placement rules.

---

## Applications (Stripped `aarch64` Binaries on Debian 13 `trixie`)

| App | Binary (`/usr/local/bin/`) | Stripped Size | Backend / Purpose | Top (`DSI-1`) & Bottom (`DP-1`) Split |
|---|---|---|---|---|
| **DuoFin** | `duofin` | `973K` | Jellyfin video, TV & music streaming | Stage: `keepAbove` fullscreen showcase, dedicated **Music Stage** (album art left, tracklist right, horizontal seek/transport/volume bar bottom, Background Play & low-power lid-closed audio), `1080p`/`10 Mbps` hardware-matched streaming, always-on interactive OSK Deck dock, `libmpv2` OpenGL video with vertical swipe HUD, live **Scrub Preview HUD**, **`⏭ Skip Intro` / `Credits`** (`/MediaSegments/{id}` + chapter fallback), and **5s Next Up** countdown card; Deck: optically centered vector Play/Pause/Stop icons, exact live-mpv Stop/Seek/Resume sync, **2-column grouped Settings** (`Display & UI`, `Playback`, `Audio & Subs`, `Dim & Power`, `Account & Tools`), persistent Music sub-tabs with smooth `180 ms` collapse, `28 px` scrub scrollbar + `A`–`Z` fast-scroll badge + LRA haptic ticks, `All`/`Unwatched` & `A–Z`/`Newest`/`Year` library chips, loading progress bar, smart Preferred/Secondary Audio & Subtitle language auto-selection, and Cinema Dim |
| **DuoBooks** | `duobooks` | `715K` | Audiobookshelf client | Stage: `keepAbove` library & chapters browser (`28 px` scrub scrollbar + amber `A`–`Z` fast-scroll badge on Libraries & Offline, `All`/`Unfinished`/`Offline` quick filters, `4 px` loading bar, 2-card side-by-side Stage Settings) + cover view with `EdgeStrips` volume/brightness swipe HUD + interactive OSK docking; Deck: multi-track `DuoMpvAudio` player with centered vector transport icons, instant local Resume/Finished sync, seek/chapter jumps, `🌙 Bg` background play + `duo-lid` audio keep-awake, bookmarks, offline downloads, sleep timer, rich Cinema Dim |
| **DuoManga** | `duomanga` | `651K` | Kavita OPDS & REST manga/comic reader | Stage: `keepAbove` fullscreen reader (continuous scroll, Fit Width/Height, LTR/RTL, zoom, analog scroll, `RightEdgeOnly` `DSI-1` brightness swipe HUD, live **Page Scrub Preview HUD**) + interactive OSK docking; Deck: 2×2 library sub-tabs (`28 px` scrub scrollbar + purple `A`–`Z` fast-scroll badge on On Deck/OPDS, All Series & Offline, `All`/`Unread` quick filter, `4 px` loading bar), vector Play/Resume icon, instant local progress sync on close, chapter rows with offline downloads, page slider, rich Cinema Dim (`Page X / Y`), settings |
| **DuoRead** | `duoread` | `651K` | Calibre-Web OPDS & EPUB ebook reader | Stage: `keepAbove` zero-hscroll EPUB text view with single-stick scroll isolation, `RightEdgeOnly` `DSI-1` brightness swipe HUD, live **Chapter Scrub Preview HUD**, & interactive OSK docking; Deck: 2-row OPDS catalog (`28 px` scrub scrollbar + emerald `A`–`Z` fast-scroll badge auto-hidden in chronological `New` mode, `4 px` loading bar) + full-width search, instant local `Ch X`/`[Read]` sync + flush on Close, extra-large Prev/Next chapter buttons (`L1`/`R1` + touch), bookmarks, offline EPUB sync, rich Cinema Dim (`Chapter X / Y`) |
| **DuoTube** | `duotube` | `652K` | YouTube Video & YouTube Music client (`Piped` / `Invidious` + local `yt-dlp`, SponsorBlock, local subscriptions) | Stage: `keepAbove` `TubeVideoWidget` (`libmpv2` OpenGL, clean GL surface clear on Stop) + `FullSplit` video / `EdgeStrips` library swipe HUD, live **Scrub Preview HUD**, **SponsorBlock toast pill**, **5s Next Up** countdown card, `4 px` loading bar, `A`–`Z` fast-scroll on Subscriptions & Playlists + interactive OSK docking; Deck: centered vector Play/Pause/Stop icons, toggleable `Music Only`, Video/Library switcher, `🌙 Bg` background play + `duo-lid` keep-awake + `DuoScreenInhibitor`, quality cap (`360p`–`1080p`), SponsorBlock auto-skip, chapters, `TouchSlider`, rich Cinema Dim |
| **DuoSpot** | `duospot` | `587K` | Spotify client (`Spotify Connect` + OAuth2 PKCE + `libmpv2` preview) | Stage: `keepAbove` playlists, Liked Songs, albums, search results & queue (`28 px` scrub scrollbar + green `A`–`Z` fast-scroll badge, `4 px` loading bar + stale-tap guard) + `EdgeStrips` swipe HUD + interactive OSK docking; Deck: centered vector Play/Pause/Stop icons, live seek timestamp preview, Spotify Connect playback/device transfer, `🌙 Bg` background play + `duo-lid` keep-awake, debounced volume control, rich Cinema Dim |
| **DuoSetup** | `duosetup` | `587K` | Unified 7-app setup, launcher & credentials (`DuoFin`..`DuoGuac`) | Stage: `keepAbove` 7-app live status dashboard + interactive OSK docking (auto-minimizes on Launch so launched apps are never covered); Deck: scrollable 44px touch cards, AMOLED/Midnight theme toggle, launcher visibility toggle (`enabled.json`/`.desktop`), live HTTP/HTTPS probe & auth (`0600` native configs across all 7 apps including [`OpenMobileGuac`](https://github.com/testyfishy/OpenMobileGuac) `DuoGuac`), and Jellyfin Quick Connect |

---

## Shared Core (`shared/`)

| Module | Purpose |
|---|---|
| `duo_theme.h` / `duo_theme.cpp` | Standardized AMOLED Black (`#000000`) & Midnight Slate stylesheets (`28 px` vertical scrub scrollbar + `SharedTouchScrollBarFilter`, `0 px` horizontal scrollbar, `4 px` `createLoadingBar()`, touch checkboxes/radios, tuned `QScrollerProperties`), per-app brand accents (`AppId`), `TouchSlider`, `DuoAlphabetOverlay` + `attachAlphabetFastScroll(..., enabledPred)`, `DuoScrubOverlay`, `DuoToastPill`, `DuoNextUpCard`, optically centered 2× HiDPI `transportIcon()` (`play`/`pause`/`stop`), and `CinemaDimOverlay` (2s press-and-hold unlock with LRA haptic confirm, hardware `serial0-0` bottom backlight min-dim/restore, 3-line media details, `updateCustomProgress()`) |
| `duo_haptics.h` / `duo_haptics.cpp` | Singleton `DuoHaptics` interface opening `aw86927-haptics` `EV_FF` lazily for crisp `12 ms` light detent ticks (`playTick()`) and `22 ms` unlock confirm pulses (`playConfirm()`), gated by `~/.config/duo/ui-haptics` (default ON, toggled via DuoLite Control) |
| `duo_screen_router.h` / `.cpp` | `DSI*` Stage (`keepAbove` + `noBorder`) + `DP*` Deck output placement via Qt Wayland & `org.kde.KWin /Scripting`, `acquireSingleInstanceLock()`, and `wireDualWindowClose()` |
| `duo_osk.h` / `.cpp` | Watches `$XDG_RUNTIME_DIR/duo-osk.on` (`duo-osk` state), supports **interactive full-Deck top-screen docking** (`DuoOskDockHost` + `DuoOskDeckPlaceholder`) as well as read-only mirroring, compacts bottom controls, and builds `buildServerUrlCandidates()` HTTP/HTTPS probe URLs |
| `duo_power.h` / `.cpp` | Bottom backlight hardware read/set helpers (`duo-bottom-backlight`), `$XDG_RUNTIME_DIR/duo-audio-keepawake.pid` `duo-lid` background audio integration, `enterBackgroundAudioPlay()` confirmation flow, and `DuoScreenInhibitor` (`org.freedesktop.ScreenSaver`) |
| `duo_stage_gestures.h` / `.cpp` | `DuoGestureOverlayWidget` translucent vertical filling-bar `%` HUD and `DuoStageGestureFilter` (`FullSplit`, `EdgeStrips`, `RightEdgeOnly`: left = Volume `0%` Mute..`100%`, right = `DSI-1`-only brightness via PowerDevil D-Bus) |
| `duo_gamepad.h` / `.cpp` | Reads handheld evdev gamepad input (`L1`/`L2`/`R1`/`R2`, D-pad, triggers, analog sticks with selectable stick isolation) |
| `duo_mpv_audio.h` / `.cpp` | Lightweight `libmpv2` audio engine (`ao=pipewire,pulse,alsa`, speed, seek, volume, mute/`toggleMute()`, chapters/duration events) |
| `duo_ui.h` / `.cpp` & `duo_icon.h` | Shared `DuoHeaderBar`, `DuoStepHeader`, touch helpers, and bundled SVG/Qt launcher icons |

---

## Cross-Building on an x86_64 Host (Recommended)

`duostack/` ships a reproducible `debian:trixie` (`amd64 → arm64`) Docker toolchain ([`Dockerfile.cross`](Dockerfile.cross) + [`cmake/toolchain-aarch64-debian.cmake`](cmake/toolchain-aarch64-debian.cmake)) that cross-compiles all 7 release binaries and all 7 `*-selftest` harnesses with zero QEMU CPU emulation:

```bash
cd duostack
./scripts/cross-build.sh
```

Stripped `aarch64` binaries are written to `duostack/build-arm64/` (ignored by git and Nextcloud sync).

### Deploying to the Duo Lite

Ensure the handheld is reachable over USB (`10.55.0.1`) or Tailscale/Wi-Fi, then run:

```bash
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1
```

`install-duo.sh` automatically:
1. Installs runtime `libmpv2` if missing on the device.
2. Installs `/usr/local/bin/duofin` and every built sub-app (`duobooks`, `duomanga`, `duoread`, `duotube`, `duospot`, `duosetup`) along with SVG icons and `.desktop` launcher entries.
3. Merges all Stage/Deck rules from `packaging/kwin-rules.ini` and `apps/*/packaging/kwin-rules.ini` into `/home/duo/.config/kwinrulesrc` (preserving existing rules), installs & enables the [`duo-sync-minimize`](packaging/kwin-scripts/duo-sync-minimize/contents/code/main.js) KWin 6 script (so minimizing or restoring either screen minimizes/restores both windows together across all Duo dual-screen apps), and reloads KWin.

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

All 7 applications ship standalone Wayland self-test executables (`*-selftest` + local Python mock servers) that exercise dual-screen KWin `rule=3` placement, auto HTTP/HTTPS probing, OSK mirroring, touch controls, gamepad stick/shoulder inputs, offline caching, `libmpv2` A/V playback, OAuth2 PKCE + token refresh, Calibre-Web CSRF `/login` + read-state toggle, and `0600` XDG launcher config persistence directly on the Duo Lite (`DSI-1` `1200×675` + `DP-1` `800×600`):

- `duofin-selftest`: **110/110** checks passed (`0` failed)
- `duobooks-selftest`: **32/32** checks passed (`0` failed)
- `duomanga-selftest`: **32/32** checks passed (`0` failed)
- `duoread-selftest`: **passed** (`opds_hits=6`, `downloads=1`, `web_logins=1`, `toggleread=1`)
- `duotube-selftest`: **passed** (`video=3`, `audio=7`, `sb=5`, `invidious=3`, `av01=0`, `dubbed=0`, `yt-dlp=yes`)
- `duospot-selftest`: **passed** (`refresh=2`, `items=1`, `liked=2`, `polls=4`, `vol_puts=1`)
- `duosetup-selftest`: **passed** (7-app default-all-ON `.desktop` toggle, interactive OSK dock, and live test/save across `DuoFin`..`DuoGuac`)
