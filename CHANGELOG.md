# Changelog

All notable changes in **DuoLinux** for the **Retroid Pocket Duo Lite** (`Qualcomm SM6125`) are documented in this file.

## [Unreleased]

### Priorities 1–8 Verification, Benchmarks & Upstream Prep
- **Priority 1–2 (Interconnect & `7.3.5-nf` Audio Diff):** Closed BWMONv4/SDHC ICC verification on `7.2.11-nf #11`; added full `7.3.5-nf` vs `7.2.11-nf` Q6DSP audio DMA stall audit, 4 isolated bisect patches, and live APR tracing helper.
- **Priority 3–4 (Venus GStreamer & Upstream Series):** Verified GStreamer `1.26.2` `v4l2h264dec`/`v4l2h264enc` matrix and documented Debian `ffmpeg` quirks; organized 20 `checkpatch.pl`-clean (`0` errors, `0` warnings) upstream patch bundles across SM6125, ASoC/AW88166, and Mesa Adreno 610.
- **Priority 5–6 (Controller, Tailscale & 90s Soak):** Restored `InputPlumber` `L2`/`R2` trigger passthrough and verified `5×` profile switches + 15s soak (`1.60%` of 1 core); verified Tailscale `1.104.7` TUN (`Online=True`, `Health=[]`), 5 GHz Wi-Fi (`5745 MHz`), and a 93.51s continuous `1080p30` Venus decode soak with `0` new `dmesg` errors.
- **Priority 7–8 (Peripherals & Plasma 6 Polish):** Verified `aw86927-haptics` `EV_FF` force-feedback pulse, RTC, thermals, PD `5V/3A`, `wcd937x` jack detect, and `ath10k_hwmon` firmware `-ETIMEDOUT`; permanently disabled `baloosearchmodule` across `krunnerrc`/`kded6rc` and verified Plasma 6 KWin screenshot/OSK/kglobalaccel responsiveness with `0` failed units.

### DuoStack (`duostack/`)
- Renamed the `duofin/` directory to `duostack/` as the in-repo C++20/Qt6/`libmpv2` application subproject maintained alongside the Duo Lite hardware in `duolinux`.
- Extracted shared C++20/Qt6 UI core into `duo_shared` (standardized **AMOLED Black** / **Midnight Slate** theme language, opaque `CinemaDimOverlay` rendering, `TouchSlider`, `DuoGamepad`, `DuoMpvAudio`, `0600` atomic `QSaveFile` config writes, and `rule=3` KWin Wayland placement rules across all 7 apps + `duo-guac-*`), plus `install-duo.sh` runtime checks (`yt-dlp` and `/usr/local/bin/duoguac`).
- Upgraded **DuoFin** (`duofin`) with automatic HTTP/HTTPS URL scheme probing (`host:port` without scheme -> candidate fallback), 2-step server-first onboarding, live **top-screen OSK mirroring** (`DSI-1`) when typing on the bottom virtual keyboard (`DP-1`), and subtitle/mirror persistence fixes (`56/56` live Wayland self-test checks).
- Hardened and verified all six companion dual-screen C++20/Qt6 applications under `duostack/apps/` end-to-end on live Wayland (`DSI-1` + `DP-1`):
  - **DuoBooks** (`duobooks`) — Audiobookshelf player & library viewer with multi-track playback, bookmarks, offline cache, sleep timer, and clean replay from start on completed audiobooks (`31/31` self-test checks).
  - **DuoManga** (`duomanga`) — Kavita OPDS-PSE & REST manga/comic reader (continuous scroll, Fit Width/Height, LTR/RTL, zoom, per-chapter offline downloads, PDF `extractPdf=true`, and `31/31` self-test checks).
  - **DuoRead** (`duoread`) — Calibre-Web OPDS & EPUB reader with single-stick scroll isolation, `L1`/`R1` + giant chapter buttons, bookmarks, offline EPUBs, standalone `--open-epub` key isolation, and Flask-Login CSRF `/login` + `/ajax/toggleread/<id>` sync.
  - **DuoTube** (`duotube`) — Dual-screen YouTube Video + YouTube Music player (`libmpv2` OpenGL stage playback, toggleable `Music Only` preference, `Piped`/`Invidious` auto-probe + local `yt-dlp`, SponsorBlock auto-skip, quality selector, chapters, and local subscriptions/playlists).
  - **DuoSpot** (`duospot`) — Spotify Connect controller & `libmpv2` preview player with OAuth2 PKCE + loopback callback, automatic `401` token refresh, `/search` `limit=10`, `/playlists/{id}/items` + `/tracks` pagination, `/me/tracks` Liked Songs, and `GET/PUT /me/player` device transfer & debounced volume control.
  - **DuoSetup** (`duosetup`) — Unified launcher & credential setup hub across **7** apps (`duofin`, `duobooks`, `duomanga`, `duoread`, `duotube`, `duospot`, and [`OpenMobileGuac`](https://github.com/testyfishy/OpenMobileGuac) `duoguac`), with live server probe/login verification (including Jellyfin Quick Connect), offline save, `0600` native config writers (`~/.config/DuoGuac/{profiles,credentials}.json` preserving distinct multi-profile entries), top-screen OSK mirroring, and launcher `.desktop` visibility management.

## [0.1.0] - 2026-11-28

First public flashable release of **DuoLinux** (Debian 13 `trixie` `aarch64` + KDE Plasma 6.3 Wayland) for the Retroid Pocket Duo Lite.

### Kernel & Hardware Support (`7.2.11-nf`, patches `0001`–`0093`)
- Rebased ROCKNIX's 79-patch SM6115 hardware enablement series onto Linux `7.2.11` with netfilter enabled (`-nf`) for Tailscale TUN mode and `EXT4`/`FAT32` multi-partition boot.
- **Displays (`0082`, `0083`):** Synchronized `DP-1` bottom panel pixel clock (`84848 kHz`) to match physical `DSI-1` hardware vblank (`59.812 Hz`), added custom `DP-1` EDID (`drm.edid_firmware=DP-1:edid/bottom-screen.bin`) and `wl818s`/`serial0-0` backlight isolation (`0092`), and enabled DPU 5.4 SmartDMA + hardware cursor plane (`plane-2`).
- **GPU & Graphics (`/opt/mesa-a610`):** Ported `Mesa 25.0.7` Adreno 610 (`FD610` / Turnip) register & 8bpp UBWC patches system-wide across GLVND (`OpenGL 4.6` / `GLES 3.2`) and Vulkan `1.4`.
- **Audio & Microphone (`0080`, `0081`, `0089`):** Enabled Q6ASM `VOL_CTRL` in-band gain + `aw883xx_acf.bin` speaker tuning + PipeWire filter-chain loudness/EQ/limiter, fixed AW88166 PA stop-check false errors (`0089`), enabled built-in VA DMIC2 (`2.4 MHz` clock + `S16LE` capture tuning), and routed headphone/internal speaker profiles via UCM2.
- **Hardware Video (`0084`–`0086`):** Enabled Qualcomm Venus `AR50` (`/dev/video0` encoder, `/dev/video1` decoder), `videocc-qcs615`, and encoder capture buffer sizing fixes.
- **Interconnects & Power (`0087`, `0088`, `0090`, `0091`, `0093`):** Brought up `qnoc-sm6125` interconnect provider with active BIMC floor (`547.2 MHz`), `bwmon_ddr` (`1b8e200.pmu`) dynamic memory bandwidth scaling (`800–1804 MB/s`), `sdhc_1`/`sdhc_2`/MDSS/GPU ICC consumers, `qcom_smbx` 80% hardware charge-limit passthrough (`0 uA` idle battery draw at cap), and `qcom_hwrng` hardware TRNG.
- **Wireless, Cooling & Input:** Unpinned NM Wi-Fi band for 5 GHz 80 MHz VHT + Bluetooth (`WCN3990`/`WCN3950`), `duo-fan` PWM thermal curve, `duo-lid` hall sensor suspend/resume, `duo-clock-restore` RTC workaround, `wvkbd` `/dev/uinput` on-screen keyboard, and patched `InputPlumber v0.85.0` fork with L2/R2 triggers and stick-mouse mode.

### Desktop, Daemons & C++20 Rewrite
- Rewrote core Duo system helpers/daemons in native C++20 (`tools/duo-daemons/`): `duo-fan`, `duo-lid`, `duo-backkey`, `duo-brightness-guard`, `duo-bottom-backlight`, `duo-bottom-bar`, `duo-controller-apply`, and `duo-sys-set`.
- Rewrote **DuoLite Control** (`tools/duolite-control/`) in C++20 / Qt 6 / QtDBus with lazy tab loading for controller mappings, dual-screen brightness, fan profiles, 80% battery limit, and bottom-bar customization.
- Tuned EEVDF scheduler (`1.5 ms` slice), cgroupv2 `cpu.uclamp.min` / `A53`/`A73` CPU affinity isolation, `duo-input-boost`, `duo-preload`, `QSG_RENDER_LOOP=basic`, `rtkit`, `power-profiles-daemon`, and Firefox ESR defaults.

### DuoFin (`duofin/`)
- Added **DuoFin**, a standalone GPLv3 C++20 / Qt 6 + `libmpv2` dual-screen Jellyfin client (`duofin/README.md`) with a reproducible Debian 13 `arm64` Docker cross-builder (`duofin/scripts/cross-build.sh`), custom dual-screen SVG/Qt icon (`assets/duofin.svg`), true `#000000` **AMOLED Black** theme (plus Midnight Slate toggle), and enlarged handheld touch controls (`TouchSlider`, scrollable dropdowns).
- Automatic KWin Wayland routing splits launch cleanly into fullscreen **DuoFin Stage** (`DSI-1` top screen for synced artwork Showcase & edge-to-edge video) and maximized **DuoFin Deck** (`DP-1` bottom screen for 6-digit Quick Connect login, library navigation, playback transport/tracks/sync/quality/chapters, and tap-to-wake **Cinema Dim**).
- Verified with a `48/48` end-to-end hardware test suite (`duofin/tests/selftest_main.cpp` + `mock_jellyfin_server.py`) under live Wayland on the Duo Lite, fixing external subtitle auth (`api_key=`), server chapter parsing/fallback, Restart from `00:00`, clean sign-out resets, and HTTP header handling.

### Release Packaging & Privacy
- Added reproducible sanitized release packager (`toolkit/release/build-v0.1-image.sh`) producing `duolinux-v0.1.0-duol-sd.img.xz` with `initrd.img` rewritten to boot `LABEL=STORAGE` (preserving the bottom-screen EDID stream), cleared personal network/account state, reset default passwords (`duo`), empty `/etc/machine-id`, and first-boot partition expansion + SSH host-key regeneration.
- Parameterized helper scripts under `toolkit/` and `out/remote/duo-dictate` to remove hardcoded LAN IPs and Wi-Fi connection names.
