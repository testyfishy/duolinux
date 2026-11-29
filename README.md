# DuoLinux

### Debian 13 + KDE Plasma 6.3 for the Retroid Pocket Duo Lite — including the [**`duostack`**](#duostack) dual-screen app subproject

Debian 13 (trixie) with a KDE Plasma 6.3 Wayland desktop on the **Retroid Pocket Duo Lite** dual-screen handheld (Qualcomm SM6125, `4× Cortex-A53` + `4× Cortex-A73`, Adreno 610, `5.3 GiB` LPDDR4X). Linux boots from the internal eMMC (`LINUXROOT` ext4, openABL `KERNEL` + DTB on `mmcblk1p88`), Android remains intact with `32 GiB` userdata, and a microSD card carries an independent rescue system.

The active kernel is **`7.2.11-nf`**: ROCKNIX's 79-patch SM6115 series rebased onto Linux `7.2.11` plus 15 DuoLinux patches ([`0080`](kernel/patches/7.2.11/0080-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params.patch)–[`0094`](kernel/patches/7.2.11/0094-wifi-ath10k-skip-hwmon-registration-on-WCN3990.patch)) with netfilter enabled for Tailscale TUN mode and `/opt/mesa-a610` (`Mesa 25.0.7` Adreno 610 backport) promoted system-wide across GLVND and Vulkan. Verified `7.3.5-nf` audio bisect patches (`0001`–`0004`) live under [`kernel/patches/7.3.5/`](kernel/patches/7.3.5/), and a working `7.3.5-nf` rebase image is preserved on `mmcblk1p88` (`.735nf`).

> **Quick Start (`v0.1.0`):** Download `duolinux-v0.1.0-duol-sd.img.xz` + `SHA256SUMS` and follow the step-by-step [**Install Guide**](docs/INSTALL.md) (microSD flash + one-time `openABL` backup/install; Android stays intact). See [**Release Notes**](docs/releases/v0.1.0.md) and [**Changelog**](CHANGELOG.md).

> **Everything resolved so far** — audio (`q6asm`, `aw88166`, `0089` stop-check fix, DMIC2, `7.3.5` bisect), 5 GHz Wi-Fi & `0094` WCN3990 `ath10k_hwmon` fix, dual-screen vblank sync + DPU cursor plane, Mesa 25.0.7 A610, `qnoc-sm6125` (Venus + MDSS/GPU consumers `0090` + BWMONv4/SDHC ICC dynamic DDR scaling `0093`), Venus `AR50` video, Tailscale TUN, 80% hardware charge-limit passthrough (`0088`), InputPlumber `0003` + `duo-controller-apply` trigger/scroll fix, KDE Plasma 6 polish (`duo-osk`, `krunner`, `baloosearch`), and the standalone dual-screen **DuoStack** Qt6 suite — is recorded with full measurements in [**`docs/STATE.md`**](docs/STATE.md) and [**`docs/benchmarks/README.md`**](docs/benchmarks/README.md). Browse all subsystem notes in [**`docs/README.md`**](docs/README.md).

---

## Hardware at a glance

| Part | Details |
|---|---|
| SoC / GPU | Qualcomm SM6125 (`4× A53 @ 1.80 GHz` + `4× A73 @ 2.02 GHz`), Adreno 610 (`320–950 MHz`, `FD610` / Turnip) |
| Top / Bottom panels | `DSI-1` `1080x1920@60` (`59.8121 Hz`) + `DP-1` `1280x960@60` (`84848 kHz` / `59.8123 Hz`, HW cursor `plane-2`) |
| Input | Built-in gamepad (`InputPlumber v0.85.0` fork), two touch panels, [`duo-kbd`](tools/duo-kbd/) Gboard-style Wayland OSK + `EV_FF` LRA haptics + offline `whisper.cpp` voice dictation (`/usr/local/bin/duo-osk`) |
| Storage & Boot | `69 GiB` eMMC ext4 (`LINUXROOT`), openABL `KERNEL` + DTB on `mmcblk1p88`, `2.7 GiB` zram, rescue microSD |
| Stack | Kernel `7.2.11-nf` (`0001`–`0094`), `/opt/mesa-a610` (`Mesa 25.0.7`), Venus `AR50` (`/dev/video0` enc, `/dev/video1` dec) |

---

## Milestones (`Priorities 1–8`)

| Priority | Area | Status & Verified A/B Summary | Where tracked |
|---|---|---|---|
| **1** | **SM6125 CPU `bwmon` / SDHC ICC consumers** | ✅ **Done ([`0093`](kernel/patches/7.2.11/0093-interconnect-qcom-sm6125-enable-BWMONv4-SDHC-ICC-and-dynamic-BIMC.patch)):** verified live on `7.2.11-nf`: `1b8e200.pmu` (`qcom-bwmon`, 10 OPPs) scales `800,000–7,216,000 kBps`, `4,637.5 MB/s` `64 MiB` `memmove` median, eMMC (`SDHC1`) `280.0 MB/s`, microSD (`SDHC2`) `43.9 MB/s`, idle USB battery `0.0 mA`, `0` DPU underruns | [`INTERCONNECT-AND-VENUS.md`](docs/benchmarks/INTERCONNECT-AND-VENUS.md) · [`0093`](kernel/patches/7.2.11/0093-interconnect-qcom-sm6125-enable-BWMONv4-SDHC-ICC-and-dynamic-BIMC.patch) |
| **2** | **`7.3.5-nf` kernel rebase (`MultiMedia1` audio stall)** | ✅ **Bisect & Fix Verified on `.735nf` (device restored cleanly to `7.2.11-nf`):** isolated `q6asm_dai_pointer()` modulo (`0001` revert -> `ptr * period_size - 1`) fixing `480/960` (`periods=2`) `-EIO` failure (`rc=1 -> 0`); stacked with `aw88166` stop fault mask, `q6asm` POPP params, & `vamacro` `qcom,dmic-sample-rate` (`480/1920` `4.092 -> 2.910 s`, `-28.9%`, `pw-play`/`pw-record` clean, `0` audio/taint `dmesg` errors) | [`KERNEL-7.3.5-AUDIO-ANALYSIS.md`](docs/benchmarks/KERNEL-7.3.5-AUDIO-ANALYSIS.md) · [`kernel/patches/7.3.5/`](kernel/patches/7.3.5/) |
| **3** | **FFmpeg `h264_v4l2m2m` & GStreamer Venus A/B** | ✅ **Done:** `gdb` isolated Debian `ffmpeg 7.1.5` `720p` `h264_v4l2m2m` `SIGSEGV` to userspace EOF drain (`avcodec_receive_packet()`, `0` kernel faults); paired `3×` GStreamer A/B proves `v4l2h264enc` `2.35×` faster / `-87.4%` CPU at `720p30` (`46.97 dB`) and `3.09×` faster / `-91.0%` CPU / `-7.1 °C` at `1080p30` (`47.95 dB`), and zero-copy NV12 `v4l2h264dec` `49.37 fps` at `-48.7%` CPU / `-7.8 °C` (`0` new `dmesg` lines) | [`INTERCONNECT-AND-VENUS.md`](docs/benchmarks/INTERCONNECT-AND-VENUS.md) · [`duo-venus-gst-bench.sh`](toolkit/apps/duo-venus-gst-bench.sh) |
| **4** | **Upstream SM6125, AW88166, `ath10k` & Mesa `25.0.7` series** | ✅ **Done (staged locally, not sent):** organized `20` kernel + `1` Mesa patch across `6` bundles under [`patches/upstream-ready/`](patches/upstream-ready/) (`01-sm6125-interconnect-venus/`, `02-asoc-aw88166-lpass/`, `03-power-display-and-board/`, `04-mesa-25.0.7-a610/`, `05-rocknix-report/`, `06-wifi-ath10k-wcn3990/`), plus `4` verified `7.3.5` patches; `24/24` kernel patches pass `checkpatch.pl --no-tree` (`0` errors, `0` warnings, `[OWNER-SOB-REQUIRED]`) | [`UPSTREAM.md`](docs/UPSTREAM.md) · [`upstream-ready/`](patches/upstream-ready/) |
| **5** | **`duo-controller-apply` trigger/scroll fix & soak** | ✅ **Done:** fixed [`duo-controller-apply.cpp`](tools/duo-daemons/duo-controller-apply.cpp) (`!withPassthrough` guards) & deployed (`0` warnings): Before (`l2`/`r2` stripped + scroll injected in `gamepad.yaml`) -> After (`Duo l2`/`Duo r2` preserved, `0` wheel entries in `gamepad.yaml`, scroll retained in `mouse-*.yaml`, `5×` `LoadProfilePath` clean, virtual X360 `ABS_Z`/`ABS_RZ`, `duo-backkey` & `inputplumber` `NRestarts=0`) | [`CONTROLLER-AND-STREAMING-SOAK.md`](docs/benchmarks/CONTROLLER-AND-STREAMING-SOAK.md) · [`DAILY.md`](docs/DAILY.md) |
| **6** | **Live Tailscale, Wi-Fi & 60s `1080p30` streaming soak** | ✅ **Done:** paired `60 s` `1080p30` `8 Mbps` HTTP soak: HW Venus `v4l2h264dec` held `60.80 s` (`1.00×` realtime) at `11.3%` median 8-core CPU / `30.65 s` proc CPU (`-94.2%` / `17.2×` less) / `53.6 -> 50.6 °C` / `-626 MB` RAM / `0 mA` bat draw vs SW `ffmpeg` (`80.75 s` / `527.77 s` CPU / `84.1 °C` / `10,605 RPM`), `0` `dmesg` lines, Tailscale `Running True []` & 5 GHz Wi-Fi steady | [`CONTROLLER-AND-STREAMING-SOAK.md`](docs/benchmarks/CONTROLLER-AND-STREAMING-SOAK.md) · [`TAILSCALE.md`](docs/TAILSCALE.md) |
| **7** | **`0094` `ath10k` WCN3990 fix & peripheral audit** | ✅ **Done:** added [`0094`](kernel/patches/7.2.11/0094-wifi-ath10k-skip-hwmon-registration-on-WCN3990.patch) (`7.2.11-nf #12`) cutting all-`hwmon` read from `5,235.82 ms` (`hwmon14` `-ETIMEDOUT` + `failed to synchronize thermal read`) to **`25.62 ms`** (`204×` faster, `0` errors); verified `aw86927` `EV_FF` rumble, DMIC2, and M7 hardware bounds (tsens MPM pin-2 `NOT_DETERMINABLE`, SoundWire DAI, `pmi632` HVDCP, ADSP-only IMU; physical 3.5 mm plug check manual) | [`HARDWARE-AND-PLASMA-POLISH.md`](docs/benchmarks/HARDWARE-AND-PLASMA-POLISH.md) · [`STATE.md`](docs/STATE.md) |
| **8** | **KDE Plasma 6 polish & cold-reboot check** | ✅ **Done:** fixed [`10-duo-a73.conf`](out/device-config/etc-systemd-user/plasma-krunner.service.d/10-duo-a73.conf) (`0644`, `TimeoutStartSec=15s`), moved `logical_height()` into `start_hidden()` in [`duo-osk`](out/remote/duo-osk) (`show` `603.91 -> 337.29 ms`, `hide` `407.00 -> 123.06 ms`), documented `KWin.ScreenShot2` `NoAuthorized` + `1,655.0 ms` `spectacle`, and verified cold reboot (`0` failed system & `0` failed user units, `baloosearchmodule` absent, `krunner` `67.48 ms`, `0` KWin errors) | [`HARDWARE-AND-PLASMA-POLISH.md`](docs/benchmarks/HARDWARE-AND-PLASMA-POLISH.md) · [`PLASMA.md`](docs/PLASMA.md) |

---

## DuoStack

[`duostack/`](duostack/) is an in-repo **C++20 / Qt 6 + `libmpv2`** subproject inside **`duolinux`** — maintained strictly in connection with the **Retroid Pocket Duo Lite** hardware (`DSI-1` `1200×675` top *Stage* + `DP-1` `800×600` bottom *Deck*) rather than as an actively maintained standalone repository. Cross-compiled via a reproducible Debian 13 `arm64` Docker toolchain (`GPLv3`), all 7 apps share the common [`duo_shared`](duostack/shared/) UI language (true `#000000` **AMOLED Black** & **Midnight Slate** themes, auto HTTP/HTTPS URL probing, 2-step login flow, live top-screen OSK mirroring onto `DSI-1` when typing on the bottom keyboard, `DuoGamepad`, `TouchSlider`, `CinemaDimOverlay`, and `rule=3` KWin Wayland placement rules):

- **DuoFin (`duofin`, `650K`):** Dual-screen Jellyfin video client (top Stage artwork/playback + bottom Deck Quick Connect, library browse, transport, audio/sub tracks & sync, quality switch, chapters).
- **DuoBooks (`duobooks`, `585K`):** Audiobookshelf client (top-screen library/chapters + bottom companion player, bookmarks, offline downloads, sleep timer).
- **DuoManga (`duomanga`, `521K`):** Kavita OPDS & REST manga/comic reader (continuous vertical scroll, Fit Width/Height, LTR/RTL modes, zoom, offline chapter cache).
- **DuoRead (`duoread`, `521K`):** Calibre-Web OPDS & EPUB ebook reader (top-screen reading view with single selectable analog-stick scroll, `L1`/`R1` & giant touch Prev/Next chapter buttons, bookmarks, offline EPUBs, read-state sync).
- **DuoTube (`duotube`, `521K`):** Dual-screen YouTube Video + YouTube Music player with toggleable `Music Only` preference, `TubeVideoWidget` (`libmpv2` OpenGL), Piped/Invidious auto-detection, local `yt-dlp`, SponsorBlock auto-skip, quality cap, chapters, and local subscriptions.
- **DuoSpot (`duospot`, `457K`):** Spotify Connect & `libmpv2` preview player (OAuth2 PKCE + token refresh, playlists, Liked Songs, albums, search, queue, Connect device transfer & control).
- **DuoSetup (`duosetup`, `456K`):** Unified setup & onboarding hub for all **7** apps (`DuoFin`, `DuoBooks`, `DuoManga`, `DuoRead`, `DuoTube`, `DuoSpot`, plus [`OpenMobileGuac`](https://github.com/testyfishy/OpenMobileGuac) **`DuoGuac`**) — toggles launcher `.desktop` visibility (all enabled by default) and tests/saves `0600` credentials directly into each app's native config store so every client launches ready to use.

Copy [`duostack/`](duostack/) on its own and run `./scripts/cross-build.sh` + `./scripts/install-duo.sh` — see [`duostack/README.md`](duostack/README.md) for architecture, build flags, and verification details.

---

## Repository structure

| Path | What it is |
|---|---|
| [`duostack/`](duostack/) | In-repo C++20/Qt6/`libmpv2` 7-app **DuoStack** subproject (`duofin`, `duobooks`, `duomanga`, `duoread`, `duotube`, `duospot`, `duosetup`) + Debian 13 `arm64` cross-builder ([`duostack/README.md`](duostack/README.md)) |
| [`docs/README.md`](docs/README.md) | Documentation index, [`docs/STATE.md`](docs/STATE.md) full subsystem ledger, and [`docs/archive/`](docs/archive/) |
| [`docs/benchmarks/`](docs/benchmarks/README.md) | Quantitative benchmarks & verification reports (`AUDIO-AND-DMIC`, `WIFI-5GHZ`, `DISPLAY-SYNC-AND-DPU`, `MESA-A610`, `INTERCONNECT-AND-VENUS`, `SYSTEM-RESPONSIVENESS`, `CONTROLLER-AND-STREAMING-SOAK`, `HARDWARE-AND-PLASMA-POLISH`) |
| [`kernel/patches/7.2.11/`](kernel/patches/7.2.11/) | Full patch `SERIES` for `7.2.11-nf` (`0001`–`0079` + `0080`–`0094`) + verified `7.3.5` audio bisect stack under [`kernel/patches/7.3.5/`](kernel/patches/7.3.5/) |
| [`patches/mesa/`](patches/mesa/0001-freedreno-a610-registers-25.0.7.patch) | Adreno 610 register + 8bpp UBWC patch for `Mesa 25.0.7` |
| [`toolkit/`](toolkit/) | Cross-builders ([`build-nf-7.2.11.sh`](toolkit/kernel/build-nf-7.2.11.sh), [`build-mesa-a610.sh`](toolkit/cross/build-mesa-a610.sh)), release image packager ([`build-v0.1-image.sh`](toolkit/release/build-v0.1-image.sh)), audio/ACF helpers, USB/Tailscale checks, and [`duo-health-check.sh`](toolkit/duo-health-check.sh) regression gate |
| [`out/device-config/`](out/device-config/) | Live device config snapshot (udev rules, `uclamp` slice configs, `q6asm-duo.conf`, PipeWire, WirePlumber, InputPlumber, hardened KWin/KDE display layout, Firefox perf tuning, systemd units) |
| [`out/remote/`](out/remote/) | Deployed Plasma/daemon helpers (`duo-fan`, `duo-pad-node`, `duo-backkey`, `duo-wifi-band`, `duo-tailscale`, settings UIs) |
| [`tools/duo-kbd/`](tools/duo-kbd/), [`tools/duolite-control/`](tools/duolite-control/), [`out/inputplumber-fork/`](out/inputplumber-fork/) | Original C++20/Cairo/Wayland [`duo-kbd`](tools/duo-kbd/) Gboard-style OSK (multi-touch, long-press, spacebar cursor slide, `aw86927-haptics` `EV_FF`, offline two-pass `whisper.cpp` voice dictation + live draft strip, `SIGHUP` prefs), **DuoLite Control** (`Keyboard` & voice settings UI), and InputPlumber `v0.85.0` patches |
| [`configs/`](configs/), [`overlay/`](overlay/), [`out/overlay/`](out/overlay/) | Rootfs package list, kernel fragment, USB gadget & initramfs/diagnostic overlays |
| `duo`, `duo.ps1`, `Makefile`, `tests/` | Top-level image/boot tooling & builder unit tests |

Built images, compiled kernels, proprietary firmware blobs, and SSH keys are excluded via [`.gitignore`](.gitignore). The legacy USB rescue shell (`duo-rescue-shell`) is excluded because of a hard-coded token.

---

## Deploying & building

Reach the Duo Lite over the USB gadget (`10.55.0.1`, PC `10.55.0.2`; [`out/remote/duo-remote.ps1`](out/remote/duo-remote.ps1)) or Wi-Fi / Tailscale with your own SSH key. See [`docs/BUILD.md`](docs/BUILD.md), [`docs/KERNEL.md`](docs/KERNEL.md), [`docs/BOOT.md`](docs/BOOT.md), and [`docs/EMMC.md`](docs/EMMC.md) for image creation, kernel builds, and eMMC deployment. Run [`toolkit/duo-health-check.sh`](toolkit/duo-health-check.sh) after device updates to verify displays, touch mappings, audio, services, and OSK health.

## Licence

- **Project code** (`tools/duo-kbd/`, `tools/duolite-control/`, `tools/duo-daemons/`, `toolkit/`, `duostack/`, `out/remote/`, `out/device-config/`, overlays, docs): **GPLv3** — see [`LICENSE`](LICENSE). Pre-2026-11-09 commits remain MIT.
- **`kernel/patches/`**: **GPL-2.0**, matching the patched Linux kernel files.
- **`out/inputplumber-fork/`**: Patch set only, **GPLv3**. Upstream kernel, firmware, openABL, and InputPlumber keep their own licences and are not redistributed here.
