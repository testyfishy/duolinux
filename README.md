# DuoLinux

Debian 13 (trixie) with a KDE Plasma 6.3 Wayland desktop on the **Retroid Pocket Duo Lite** dual-screen handheld (Qualcomm SM6125, `4× Cortex-A53` + `4× Cortex-A73`, Adreno 610, `5.3 GiB` LPDDR4X). Linux boots from the internal eMMC (`LINUXROOT` ext4, openABL `KERNEL` + DTB on `mmcblk1p88`), Android remains intact with `32 GiB` userdata, and a microSD card carries an independent rescue system.

The active kernel is **`7.2.11-nf`**: ROCKNIX's 79-patch SM6115 series rebased onto Linux `7.2.11` plus 11 DuoLinux patches ([`0080`](kernel/patches/7.2.11/0080-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params.patch)–[`0090`](kernel/patches/7.2.11/0090-arm64-dts-qcom-sm6125-wire-MDSS-and-GPU-interconnects.patch)) with netfilter enabled for Tailscale TUN mode and `/opt/mesa-a610` (`Mesa 25.0.7` Adreno 610 backport) promoted system-wide across GLVND and Vulkan. A `7.3.5-nf` rebase is kept on `mmcblk1p88` (`.735nf`) for bisecting upstream audio.

> **Everything resolved so far** — audio (`q6asm`, `aw88166`, `0089` stop-check fix, DMIC2), 5 GHz Wi-Fi, dual-screen vblank sync + DPU cursor plane, Mesa 25.0.7 A610, `qnoc-sm6125` (Venus + MDSS/GPU consumers `0090`), Venus `AR50` video, Tailscale TUN, 80% hardware charge-limit passthrough (`0088`), InputPlumber `0003` stack + L2/R2 profile triggers, and DDR/scheduler responsiveness (`10.6×` RAM bandwidth lift) — is recorded with full measurements in [**`docs/STATE.md`**](docs/STATE.md) and [**`docs/benchmarks/README.md`**](docs/benchmarks/README.md). Browse all subsystem notes in [**`docs/README.md`**](docs/README.md).

---

## Hardware at a glance

| Part | Details |
|---|---|
| SoC / GPU | Qualcomm SM6125 (`4× A53 @ 1.80 GHz` + `4× A73 @ 2.02 GHz`), Adreno 610 (`320–950 MHz`, `FD610` / Turnip) |
| Top / Bottom panels | `DSI-1` `1080x1920@60` (`59.8121 Hz`) + `DP-1` `1280x960@60` (`84848 kHz` / `59.8123 Hz`, HW cursor `plane-2`) |
| Input | Built-in gamepad (`InputPlumber v0.85.0` fork), two touch panels, [`wvkbd`](out/wvkbd-0.15/) `/dev/uinput` OSK (no keyboard) |
| Storage & Boot | `69 GiB` eMMC ext4 (`LINUXROOT`), openABL `KERNEL` + DTB on `mmcblk1p88`, `2.7 GiB` zram, rescue microSD |
| Stack | Kernel `7.2.11-nf` (`0001`–`0090`), `/opt/mesa-a610` (`Mesa 25.0.7`), Venus `AR50` (`/dev/video0` enc, `/dev/video1` dec) |

---

## Future things to work on

| Priority | Area | What remains & next step | Where tracked |
|---|---|---|---|
| **1** | **SM6125 CPU `bwmon` / SDHC ICC consumers** | [`0090`](kernel/patches/7.2.11/0090-arm64-dts-qcom-sm6125-wire-MDSS-and-GPU-interconnects.patch) wires MDSS (`mdp0-mem`/`cpu-cfg`) and GPU (`gfx-mem` OPP-scaled) dynamically onto `qnoc-sm6125`. Stock Android `vendor_boot_a` RE shows `bwmon_ddr@01b8e200` (`qcom,bwmon4`, `0x1b8e200`/`0x1b8e100`) uses downstream `qcom,dcvs`/`memlat` (not `qcom,sdm845-bwmon`) and `sdhc` uses downstream RPM IDs missing from `qnoc-sm6125`, so [`0087`](kernel/patches/7.2.11/0087-interconnect-qcom-sm6125-add-active-bus-clock-floor.patch) retains the active `1804.8 MHz` bus floor (`4.9 GB/s` `memcpy`) until an SM6125 `bwmon` driver extension is written | [`HARDWARE-AND-PLASMA-POLISH.md`](docs/benchmarks/HARDWARE-AND-PLASMA-POLISH.md) · [`0084`](kernel/patches/7.2.11/0084-interconnect-qcom-add-SM6125-provider-and-videocc-DT-nodes.patch) |
| **2** | **`7.3.5-nf` kernel rebase (`MultiMedia1` audio stall)** | Non-audio subsystems boot cleanly on `.735nf`, and SM6125 diff audit narrows the `MultiMedia1` stall (`hw_ptr` frozen at `480–960` frames) to `q6asm-dai.c` pointer modulo (`periods`), `lpass-*-macro` `pm_clk` (`100 ms` autosuspend), and `aw88166.c`; capture APR traces and bisect on `.735nf` | [`STATE.md`](docs/STATE.md#next-steps--future-goals) · [`HELP-WANTED.md`](docs/HELP-WANTED.md) |
| **3** | **Debian `ffmpeg` `*_v4l2m2m` userspace quirks** | `h264_v4l2m2m` decode requires `-num_capture_buffers 64` (2 frames log `driver decode error` on `720p30`), `>=720p` H.264 encode segfaults inside Debian `ffmpeg` userspace (`480p` works), and raw `.h265` fails without MP4 packetization; test newer `ffmpeg` / GStreamer (`gst-launch-1.0` not installed on image) | [`INTERCONNECT-AND-VENUS.md`](docs/benchmarks/INTERCONNECT-AND-VENUS.md) · [`CPU-GPU.md`](docs/CPU-GPU.md) |
| **4** | **Upstream SM6125, AW88166, and Mesa `25.0.7` patch series** | [`0089`](kernel/patches/7.2.11/0089-ASoC-codecs-aw88166-check-fault-bits-on-stop.patch) resolves the false `pa stop check fail:0x0330` log on Q6AFE MI2S teardown; prepare and submit upstreamable `0080`–`0090`, `aw88166` volume/stop-mask, and Mesa `25.0.7` backports | [`HELP-WANTED.md`](docs/HELP-WANTED.md) · [`UPSTREAM.md`](docs/UPSTREAM.md) |
| **5** | **Gamepad `Select +` chord ergonomics & controller soak** | L2/R2 (`LeftTrigger`/`RightTrigger`) pass-through mappings are wired and `0003-needs-poll.patch` is cleanly stacked on `0001`–`0002` (with invalid spaced duplicates removed from `gamepad.yaml`); validate `Select +` shortcuts in-game | [`out/inputplumber-fork/`](out/inputplumber-fork/) · [`DAILY.md`](docs/DAILY.md) |
| **6** | **Live Tailscale Jellyfin/Moonlight streaming soak** | Firefox ESR is clean (`uBlock Origin` + `Bitwarden Password Manager` only, zero `PopUpOFF`/`Privacy Badger` overlap) and Tailscale TUN is online; verify sustained streaming sessions | [`GAMING.md`](docs/GAMING.md) · [`TAILSCALE.md`](docs/TAILSCALE.md) |
| **7** | **IMU (`iio`), SoundWire / `tsens` IRQ & peripheral polish** | [`0091`](kernel/patches/7.2.11/0091-arm64-dts-qcom-sm6125-duo-lite-set-VA-DMIC-rate-and-.patch) fixed `hw_random` (`qcom_hwrng` at `4.9 MB/s`) and `va_macro` `qcom,dmic-sample-rate` (`<2400000>`, `0` dmesg errors, DMIC2 verified); `duo-preload.service` ordering cycle is fixed (`status=0/SUCCESS`), and `aw86927-haptics` is bound (`EV_FF` verified). Remaining: ADSP/SSC-only IMU (absent from Android AP DTBO), SoundWire `din/dout` port-count log (DAI index constraint), `tsens0` `uplow` MPM pin-2 GIC mapping, `ath10k_hwmon` thermal sync, USB-PD >`5 V` (`tcpm` `5 V` `3 A`; Android uses HVDCP + `smb1355`), and manual 3.5 mm jack plug check | [`HARDWARE-AND-PLASMA-POLISH.md`](docs/benchmarks/HARDWARE-AND-PLASMA-POLISH.md) · [`STATE.md`](docs/STATE.md) |
| **8** | **KDE Plasma 6 remaining items** | Fixed: `duo-preload.service` cycle (`konsole` **`1,471.0 → 1,178.7 ms`**, `kdialog` **`314.5 → 276.4 ms`**), `rtkit` (`RR 99`), `power-profiles-daemon` (`balanced` / `power-saver`), `libnotify-bin` / `org.freedesktop.Notifications` (`:1.25`), `plasma-krunner.service` pre-warm on `A73` (`1,798.9 → 42.4 ms`, **`42.4×`**), and `duo-brightness-guard` synced top/bottom hardware backlights with `12%` floor. Remaining: `spectacle` headless latency, `KWin VirtualKeyboard` (`available=false`, `wvkbd` out-of-band), `baloosearchmodule` session re-activation under `kded6`, and `xdg-desktop-portal-kde`/`kglobalaccel` idle state | [`HARDWARE-AND-PLASMA-POLISH.md`](docs/benchmarks/HARDWARE-AND-PLASMA-POLISH.md) · [`PLASMA.md`](docs/PLASMA.md) |

---

## Repository structure

| Path | What it is |
|---|---|
| [`docs/README.md`](docs/README.md) | Documentation index, [`docs/STATE.md`](docs/STATE.md) full subsystem ledger, and [`docs/archive/`](docs/archive/) |
| [`docs/benchmarks/`](docs/benchmarks/README.md) | Quantitative benchmarks & verification reports (`AUDIO-AND-DMIC`, `WIFI-5GHZ`, `DISPLAY-SYNC-AND-DPU`, `MESA-A610`, `INTERCONNECT-AND-VENUS`, `SYSTEM-RESPONSIVENESS`) |
| [`kernel/patches/7.2.11/`](kernel/patches/7.2.11/) | Full patch `SERIES` for `7.2.11-nf` (`0001`–`0079` + `0080`–`0088`) |
| [`patches/mesa/`](patches/mesa/0001-freedreno-a610-registers-25.0.7.patch) | Adreno 610 register + 8bpp UBWC patch for `Mesa 25.0.7` |
| [`toolkit/`](toolkit/) | Cross-builders ([`build-nf-7.2.11.sh`](toolkit/kernel/build-nf-7.2.11.sh), [`build-mesa-a610.sh`](toolkit/cross/build-mesa-a610.sh)), audio/ACF helpers ([`patch-aw88166-acf-vol0.py`](toolkit/apps/patch-aw88166-acf-vol0.py)), USB/Tailscale checks ([`toolkit/test-env/`](toolkit/test-env/)), local LLM & Colab tooling |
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

- **Project code** (`toolkit/`, `out/remote/`, `out/device-config/`, overlays, docs): **GPLv3** — see [`LICENSE`](LICENSE). Pre-2026-11-09 commits remain MIT.
- **`kernel/patches/`**: **GPL-2.0**, matching the patched Linux kernel files.
- **`out/wvkbd-0.15/`**: Modified [wvkbd](https://git.sr.ht/~proycon/wvkbd), **GPLv3** (`os-compatibility.[ch]` MIT/X).
- **`out/inputplumber-fork/`**: Patch set only, **GPLv3**. Upstream kernel, firmware, openABL, and InputPlumber keep their own licences and are not redistributed here.
