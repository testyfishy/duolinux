# DuoLinux

### Debian 13 + KDE Plasma 6.3 for the Retroid Pocket Duo Lite — including the [**`duostack`**](#duostack) dual-screen app subproject

Debian 13 (trixie) with a KDE Plasma 6.3 Wayland desktop on the **Retroid Pocket Duo Lite** dual-screen handheld (Qualcomm SM6125, `4× Cortex-A53` + `4× Cortex-A73`, Adreno 610, `5.3 GiB` LPDDR4X). Linux boots from the internal eMMC (`LINUXROOT` ext4, openABL `KERNEL` + DTB on `mmcblk1p88`), Android remains intact with `32 GiB` userdata, and a microSD card carries an independent rescue system.

The active kernel is **`7.2.11-nf`**: ROCKNIX's 79-patch SM6115 series rebased onto Linux `7.2.11` plus 14 DuoLinux patches ([`0080`](kernel/patches/7.2.11/0080-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params.patch)–[`0093`](kernel/patches/7.2.11/0093-interconnect-qcom-sm6125-enable-BWMONv4-SDHC-ICC-and-dynamic-BIMC.patch)) with netfilter enabled for Tailscale TUN mode and `/opt/mesa-a610` (`Mesa 25.0.7` Adreno 610 backport) promoted system-wide across GLVND and Vulkan. A `7.3.5-nf` rebase is kept on `mmcblk1p88` (`.735nf`) for bisecting upstream audio.

> **Quick Start (`v0.1.0`):** Download `duolinux-v0.1.0-duol-sd.img.xz` + `SHA256SUMS` and follow the step-by-step [**Install Guide**](docs/INSTALL.md) (microSD flash + one-time `openABL` backup/install; Android stays intact). See [**Release Notes**](docs/releases/v0.1.0.md) and [**Changelog**](CHANGELOG.md).

> **Everything resolved so far** — audio (`q6asm`, `aw88166`, `0089` stop-check fix, DMIC2), 5 GHz Wi-Fi, dual-screen vblank sync + DPU cursor plane, Mesa 25.0.7 A610, `qnoc-sm6125` (Venus + MDSS/GPU consumers `0090` + BWMONv4/SDHC ICC dynamic DDR scaling `0093`), Venus `AR50` video, Tailscale TUN, 80% hardware charge-limit passthrough (`0088`), InputPlumber `0003` stack + L2/R2 profile triggers, DDR/scheduler responsiveness (`10.6×` RAM bandwidth lift), and the standalone dual-screen `DuoFin` Jellyfin client — is recorded with full measurements in [**`docs/STATE.md`**](docs/STATE.md) and [**`docs/benchmarks/README.md`**](docs/benchmarks/README.md). Browse all subsystem notes in [**`docs/README.md`**](docs/README.md).

---

## Hardware at a glance

| Part | Details |
|---|---|
| SoC / GPU | Qualcomm SM6125 (`4× A53 @ 1.80 GHz` + `4× A73 @ 2.02 GHz`), Adreno 610 (`320–950 MHz`, `FD610` / Turnip) |
| Top / Bottom panels | `DSI-1` `1080x1920@60` (`59.8121 Hz`) + `DP-1` `1280x960@60` (`84848 kHz` / `59.8123 Hz`, HW cursor `plane-2`) |
| Input | Built-in gamepad (`InputPlumber v0.85.0` fork), two touch panels, [`wvkbd`](out/wvkbd-0.15/) `/dev/uinput` OSK (no keyboard) |
| Storage & Boot | `69 GiB` eMMC ext4 (`LINUXROOT`), openABL `KERNEL` + DTB on `mmcblk1p88`, `2.7 GiB` zram, rescue microSD |
| Stack | Kernel `7.2.11-nf` (`0001`–`0093`), `/opt/mesa-a610` (`Mesa 25.0.7`), Venus `AR50` (`/dev/video0` enc, `/dev/video1` dec) |

---

## Future things to work on

| Priority | Area | What remains & next step | Where tracked |
|---|---|---|---|
| **1** | **SM6125 CPU `bwmon` / SDHC ICC consumers** | ✅ **Done ([`0093`](kernel/patches/7.2.11/0093-interconnect-qcom-sm6125-enable-BWMONv4-SDHC-ICC-and-dynamic-BIMC.patch)):** verified live on `7.2.11-nf #11` — `qcom-bwmon` (`icc_bwmon`) bound on `1b8e200.pmu`, `xm_sdc1`/`xm_sdc2`/`qhs_sdc1`/`qhs_sdc2`/`slv_snoc_bimc` active in `interconnect_summary`, dynamic `sm6125_bimc.min_active_rate = 547200` kHz, `4,661.4 MB/s` `64 MiB` `memmove` median, `0` failed systemd units, and `0` DPU underruns | [`0093`](kernel/patches/7.2.11/0093-interconnect-qcom-sm6125-enable-BWMONv4-SDHC-ICC-and-dynamic-BIMC.patch) · [`STATE.md`](docs/STATE.md) |
| **2** | **`7.3.5-nf` kernel rebase (`MultiMedia1` audio stall)** | **Analysis & candidate patches ready (held on `.735nf`, active device stays safely on `7.2.11-nf`):** direct `build-7211-full` vs `rocknix-nf-735` tree diff (`q6asm-dai.c`, `lpass-*-macro.c` `100 ms` `pm_clk`, `aw88166.c`, zero `PRI_MI2S_RX` diff in `sm8250.c`) isolated; 4 `patch --dry-run` verified bisect/forward-port patches staged in [`7.3.5-candidates/`](kernel/patches/7.3.5-candidates/) + live APR/ftrace capture script [`trace-7.3.5-audio.sh`](toolkit/kernel/trace-7.3.5-audio.sh) | [`KERNEL-7.3.5-AUDIO-ANALYSIS.md`](docs/benchmarks/KERNEL-7.3.5-AUDIO-ANALYSIS.md) · [`trace-7.3.5-audio.sh`](toolkit/kernel/trace-7.3.5-audio.sh) |
| **3** | **Debian `ffmpeg` `*_v4l2m2m` quirks & GStreamer Venus** | ✅ **Done:** installed `gstreamer1.0-tools` + `gstreamer1.0-plugins-bad` (`1.26.2`) on live image and verified [`duo-venus-gst-bench.sh`](toolkit/apps/duo-venus-gst-bench.sh) with **`0` `dmesg` faults**: bit-exact (`PSNR=inf`, `SSIM=1.000000`) GStreamer decode for `720p` (`-bf 0`/`-bf 2`) & `1080p` H.264, HEVC (`.mp4` + raw `.h265` via `h265parse`), VP8, and VP9; **HW encode up to `1080p30` H.264 (`47.95 dB` PSNR, `1.41 s` / `60f`) & `720p30` HEVC (`46.04 dB`, `1.14 s`)**, isolating Debian `ffmpeg 7.1.5` `720p`/`1080p` `SIGSEGV` (`rc=139`, even with `-pix_fmt nv12`) purely to `ffmpeg` userspace | [`INTERCONNECT-AND-VENUS.md`](docs/benchmarks/INTERCONNECT-AND-VENUS.md) · [`duo-venus-gst-bench.sh`](toolkit/apps/duo-venus-gst-bench.sh) |
| **4** | **Upstream SM6125, AW88166, and Mesa `25.0.7` patch series** | ✅ **Done (staged locally, not sent):** split `0080`–`0093` and Mesa `25.0.7` A610 into 5 organized bundles under [`patches/upstream-ready/`](patches/upstream-ready/) (`01-sm6125-interconnect-venus/`, `02-asoc-aw88166-lpass/`, `03-power-display-and-board/`, `04-mesa-25.0.7-a610/`, `05-rocknix-report/`) with cover letters + `[OWNER-SOB-REQUIRED]` checklists; verified all `19` kernel patches with `checkpatch.pl --no-tree` (**`0` code/description warnings**, zero fabricated SOBs) | [`UPSTREAM.md`](docs/UPSTREAM.md) · [`upstream-ready/`](patches/upstream-ready/) |
| **5** | ✅ Done — **Gamepad `Select +` chord & controller soak** | Restored `Duo l2`/`Duo r2` (`LeftTrigger`/`RightTrigger`) pass-through and stripped stray wheel scroll in live `/etc/inputplumber/profiles/gamepad.yaml`; synced `mouse-right.yaml`; verified `5×` `LoadProfilePath` switching (`0` errors), virtual X360 triggers (`ABS_Z`/`ABS_RZ`), and 15s soak (`inputplumber` `1.60%` of 1 core / `15.7 MiB`, `duo-backkey.service` `0.07%` / `5.5 MiB`, `NRestarts=0`) | [`CONTROLLER-AND-STREAMING-SOAK.md`](docs/benchmarks/CONTROLLER-AND-STREAMING-SOAK.md) · [`DAILY.md`](docs/DAILY.md) |
| **6** | ✅ Done — **Live Tailscale & streaming soak** | Verified `tailscale 1.104.7` (`BackendState=Running`, `TUN=True`, `Health=[]`), clean Firefox ESR (`uBlock Origin` + `Bitwarden Password Manager` only), `wlan0` 5 GHz (`-68` to `-69 dBm`, `97.6–130 Mbit/s`), and a 93.5 s `1080p30` HTTP -> `v4l2h264dec` Venus soak (`6/6` passes, `9.0%–9.9%` CPU, `51.1–51.8 °C`, `4,085–4,147 RPM`, `0` dmesg faults) | [`CONTROLLER-AND-STREAMING-SOAK.md`](docs/benchmarks/CONTROLLER-AND-STREAMING-SOAK.md) · [`GAMING.md`](docs/GAMING.md) · [`TAILSCALE.md`](docs/TAILSCALE.md) |
| **7** | ✅ Done — **Peripherals & `aw86927` haptics audit** | Verified `aw86927-haptics` `EVIOCSFF`/`EV_FF`/`EVIOCRMFF` 80 ms pulse (`0` faults), `duo-clock-restore` (`status=0/SUCCESS`), 11 thermal zones (`37.0–51.2 °C`), `tcpm` `5 V` / `3 A`, `WCD937x` + headset jack `/dev/input/event11`, and documented hardware/firmware limits (ADSP-only IMU, SoundWire port DAI constraint, `tsens` MPM pin-2 polling, `ath10k_hwmon` WMI timeout; physical 3.5 mm plug check left for manual session) | [`HARDWARE-AND-PLASMA-POLISH.md`](docs/benchmarks/HARDWARE-AND-PLASMA-POLISH.md) · [`STATE.md`](docs/STATE.md) |
| **8** | ✅ Done — **KDE Plasma 6 polish & D-Bus checks** | Disabled `baloosearchmodule` permanently in `krunnerrc` + `kded6rc` and unloaded via `kded6` (`NONE` across `krunner` `60.7–64.0 ms` D-Bus calls); verified `org.kde.KWin.ScreenShot2` + `spectacle -b -n` (`2.80–2.96 s`), `duo-osk show/hide` (`574`/`391 ms`, `0` KWin errors), `kglobalaccel` (`61–69 ms`), `DSI-1`/`DP-1` `1.6x` geometry, PipeWire audio, and `0` failed system/user units | [`HARDWARE-AND-PLASMA-POLISH.md`](docs/benchmarks/HARDWARE-AND-PLASMA-POLISH.md) · [`PLASMA.md`](docs/PLASMA.md) |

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
| [`kernel/patches/7.2.11/`](kernel/patches/7.2.11/) | Full patch `SERIES` for `7.2.11-nf` (`0001`–`0079` + `0080`–`0093`) |
| [`patches/mesa/`](patches/mesa/0001-freedreno-a610-registers-25.0.7.patch) | Adreno 610 register + 8bpp UBWC patch for `Mesa 25.0.7` |
| [`toolkit/`](toolkit/) | Cross-builders ([`build-nf-7.2.11.sh`](toolkit/kernel/build-nf-7.2.11.sh), [`build-mesa-a610.sh`](toolkit/cross/build-mesa-a610.sh)), release image packager ([`build-v0.1-image.sh`](toolkit/release/build-v0.1-image.sh)), audio/ACF helpers, USB/Tailscale checks |
| [`out/device-config/`](out/device-config/) | Live device config snapshot (udev rules, `uclamp` slice configs, `q6asm-duo.conf`, PipeWire, WirePlumber, InputPlumber, KWin/KDE, Firefox perf tuning, systemd units) |
| [`out/remote/`](out/remote/) | Deployed Plasma/daemon helpers (`duo-fan`, `duo-pad-node`, `duo-backkey`, `duo-wifi-band`, `duo-tailscale`, settings UIs) |
| [`out/wvkbd-0.15/`](out/wvkbd-0.15/), [`out/inputplumber-fork/`](out/inputplumber-fork/) | On-screen keyboard uinput fork and InputPlumber `v0.85.0` patches |
| [`configs/`](configs/), [`overlay/`](overlay/), [`out/overlay/`](out/overlay/) | Rootfs package list, kernel fragment, USB gadget & initramfs/diagnostic overlays |
| `duo`, `duo.ps1`, `Makefile`, `tests/` | Top-level image/boot tooling & builder unit tests |

Built images, compiled kernels, proprietary firmware blobs, and SSH keys are excluded via [`.gitignore`](.gitignore). The legacy USB rescue shell (`duo-rescue-shell`) is excluded because of a hard-coded token.

---

## Deploying & building

Reach the Duo Lite over the USB gadget (`10.55.0.1`, PC `10.55.0.2`; [`out/remote/duo-remote.ps1`](out/remote/duo-remote.ps1)) or Wi-Fi / Tailscale with your own SSH key. See [`docs/BUILD.md`](docs/BUILD.md), [`docs/KERNEL.md`](docs/KERNEL.md), [`docs/BOOT.md`](docs/BOOT.md), and [`docs/EMMC.md`](docs/EMMC.md) for image creation, kernel builds, and eMMC deployment.

## Licence

- **Project code** (`toolkit/`, `duostack/`, `out/remote/`, `out/device-config/`, overlays, docs): **GPLv3** — see [`LICENSE`](LICENSE). Pre-2026-11-09 commits remain MIT.
- **`kernel/patches/`**: **GPL-2.0**, matching the patched Linux kernel files.
- **`out/wvkbd-0.15/`**: Modified [wvkbd](https://git.sr.ht/~proycon/wvkbd), **GPLv3** (`os-compatibility.[ch]` MIT/X).
- **`out/inputplumber-fork/`**: Patch set only, **GPLv3**. Upstream kernel, firmware, openABL, and InputPlumber keep their own licences and are not redistributed here.
