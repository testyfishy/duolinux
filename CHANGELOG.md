# Changelog

All notable changes in **DuoLinux** for the **Retroid Pocket Duo Lite** (`Qualcomm SM6125`) are documented in this file.

## [Unreleased]

### Priorities 1–8 Verification, Fixes & Paired A/B Benchmarks
- **Priority 1–2 (`0093` BWMONv4/SDHC & `7.3.5-nf` Audio Bisect):** Verified `1b8e200.pmu` dynamic `800–7,216 MB/s` DDR scaling, `4,637.5 MB/s` `64 MiB` `memmove`, `280.0 MB/s` eMMC, `43.9 MB/s` microSD, and `0.0 mA` idle battery draw at 80% cap. Bisected `7.3.5-nf` audio live on hardware: reverting `q6asm_dai_pointer()` modulo fixed `480/960` (`periods=2`) `-EIO` failure (`rc=1 -> 0`); stacked with `aw88166` stop fault mask, `q6asm` POPP params, and `vamacro qcom,dmic-sample-rate` (`kernel/patches/7.3.5/`, `480/1920` `4.092 -> 2.910 s`, `-28.9%`, `0` audio/taint `dmesg` errors) and restored `7.2.11-nf`.
- **Priority 3–4 (Venus GStreamer A/B & Upstream Series):** `gdb` isolated Debian `ffmpeg 7.1.5` `h264_v4l2m2m` `720p` `SIGSEGV` to userspace EOF drain (`avcodec_receive_packet()`); paired `3×` GStreamer A/B proved `v4l2h264enc` up to `3.09×` faster (`-91.0%` CPU, `-7.1 °C` at `1080p30`) and zero-copy NV12 `v4l2h264dec` `49.37 fps` (`-48.7%` CPU, `-7.8 °C`); staged bundle `06-wifi-ath10k-wcn3990/` (`0094`) with **`24/24` `checkpatch.pl` passes** (`0` errors, `0` warnings).
- **Priority 5–6 (`duo-controller-apply` Fix & 60s Streaming A/B Soak):** Fixed `tools/duo-daemons/duo-controller-apply.cpp` (`!withPassthrough` guards) so `Duo l2`/`Duo r2` triggers stay intact in `gamepad.yaml` with `0` scroll entries; paired `60 s` `1080p30` `8 Mbps` HTTP soak proved HW Venus `v4l2h264dec` sustains `60.80 s` (`1.00×` realtime) at `11.3%` median 8-core CPU / `50.6 °C` (`-94.2%` process CPU vs `ffmpeg` at `80.75 s` / `84.1 °C` / `10,605 RPM`).
- **Priority 7–8 (`0094` `ath10k` Fix & Plasma 6 Polish on `7.2.11-nf #12`):** Added [`0094`](kernel/patches/7.2.11/0094-wifi-ath10k-skip-hwmon-registration-on-WCN3990.patch) skipping `ath10k_hwmon` on `QCA_REV_WCN3990(ar)`, cutting all-`hwmon` reads from `5,235.82 ms` (`hwmon14` `-ETIMEDOUT`) to **`25.62 ms`** (`204×` faster); fixed `plasma-krunner.service` drop-in (`0644`, `TimeoutStartSec=15s`), optimized `duo-osk` (`603.91 -> 337.29 ms` show, `407.00 -> 123.06 ms` hide), documented `KWin.ScreenShot2` `NoAuthorized` + `1,655.0 ms` `spectacle`, and verified cold reboot on `7.2.11-nf #12` (`0` failed system/user units, `baloosearchmodule` absent, `0` regressions).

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
