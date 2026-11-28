# DuoLinux

Debian 13 (trixie) with a KDE Plasma 6.3 Wayland desktop on the **Retroid Pocket Duo Lite** dual-screen handheld (Qualcomm SM6125, Adreno 610). Linux boots from the internal eMMC through a custom openABL (`KERNEL` + DTB on `mmcblk1p88`); Android remains intact with 32 GiB userdata, and a microSD card carries an independent rescue system.

The active kernel is **`7.2.11-nf`**: ROCKNIX's 79-patch SM6115 series rebased onto Linux `7.2.11` plus 7 DuoLinux subsystem patches (`0080`–`0086` in [`kernel/patches/7.2.11/`](kernel/patches/7.2.11/)) with netfilter enabled for Tailscale TUN mode. A `7.3.5-nf` rebase is also built and kept on `mmcblk1p88` (`.735nf`), currently held back pending a Q6DSP `MultiMedia1` playback stall bisect documented in [`docs/STATE.md`](docs/STATE.md#next-steps--future-goals).

> **Hobby project, maintained in bursts.** Built for one device; every feature in this repository runs on real hardware and is backed by live device measurements. Browse the organized documentation index in [**`docs/README.md`**](docs/README.md) and the full benchmark suite in [**`docs/benchmarks/README.md`**](docs/benchmarks/README.md).

There is no physical keyboard. Input uses the built-in gamepad (via an [InputPlumber](https://github.com/ShadowBlip/InputPlumber) `v0.85.0` fork) and two touchscreens.

---

## Where it stands

| Area | State | Implementation & Citation |
|---|---|---|
| **Speakers & loudness** | **Works** (`+3.87 dB` broadband RMS, `0` clips) | `q6asm` POPP `VOL_CTRL` (`0x4500`, [`0080`](kernel/patches/7.2.11/0080-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params.patch)), patched `aw883xx_acf.bin` (`0x8001` via [`patch-aw88166-acf-vol0.py`](toolkit/apps/patch-aw88166-acf-vol0.py)), WirePlumber soft-mixer, and PipeWire `180 Hz` HPF/EQ/limiter ([`90-duo-loudness.conf`](out/device-config/home-duo-pipewire/90-duo-loudness.conf)) — [Speakers](docs/SPEAKERS-NEXT.md) · [Audio Benchmark](docs/benchmarks/AUDIO-AND-DMIC.md) |
| **Built-in microphone (DMIC2)** | **Works** (`48 kHz` `S16_LE`, `+24 dB`) | `lpass-tx-macro` VA clock lifecycle toggle ([`0081`](kernel/patches/7.2.11/0081-ASoC-codecs-lpass-tx-macro-enable-VA-DMIC-clock-on-S.patch)), WirePlumber `S16LE` rule (`52-duo-mic-s16.conf`), UCM `TX_DEC0 = 108` — [Microphone](docs/MICROPHONE.md) · [Audio Benchmark](docs/benchmarks/AUDIO-AND-DMIC.md) |
| **5 GHz Wi-Fi (`WCN3990`)** | **Works** (`81.73 Mbps` DL, `3.96 ms` RTT) | `wireless-regdb 2026.09.03` + `band=""` auto with [`0068`](kernel/patches/7.2.11/0068-rk-0078-wifi-ath10k-wcn3990-firmware-workarounds.pat.patch) / [`0069`](kernel/patches/7.2.11/0069-rk-0079-wifi-ath10k-wcn3990-defer-sta-vdev-start-unt.patch) — [Wireless](docs/WIRELESS.md) · [Wi-Fi Benchmark](docs/benchmarks/WIFI-5GHZ.md) |
| **Dual displays & cursor plane** | **Works** (`59.812 Hz` sync, HW cursor) | `DP-1` pixel clock aligned to `84848 kHz` ([`0082`](kernel/patches/7.2.11/0082-drm-panel-duolite-bottom-sync-refresh-clock.patch)) matching physical `DSI-1`; DPU 5.4 SmartDMA + `plane-2` HW cursor ([`0083`](kernel/patches/7.2.11/0083-drm-msm-dpu-sm6125-enable-SmartDMA-and-cursor-plane.patch)) — [Display & DPU Benchmark](docs/benchmarks/DISPLAY-SYNC-AND-DPU.md) |
| **GPU (`Adreno 610`)** | **Works** (system-wide GLVND + Vulkan) | ROCKNIX A610 register/UBWC fix backported onto Debian `Mesa 25.0.7` ([A610 patch](patches/mesa/0001-freedreno-a610-registers-25.0.7.patch), [`build-mesa-a610.sh`](toolkit/cross/build-mesa-a610.sh)) in `/opt/mesa-a610` and promoted across `kwin_wayland`, `Xwayland`, & Vulkan — [CPU/GPU](docs/CPU-GPU.md) · [Mesa Benchmark](docs/benchmarks/MESA-A610.md) |
| **SM6125 Interconnect (`qnoc`)** | **Works** (`bimc`/`cnoc`/`snoc`/`mmrt`/`mmnrt`) | Provider-first `qnoc-sm6125.ko` RPM bus clock scaling + `videocc-qcs615` DT nodes ([`0084`](kernel/patches/7.2.11/0084-interconnect-qcom-add-SM6125-provider-and-videocc-DT-nodes.patch)) — [Interconnect Benchmark](docs/benchmarks/INTERCONNECT-AND-VENUS.md) |
| **Hardware video (`Venus AR50`)** | **Works** (`H.264`/`HEVC`/`VP8`/`VP9` dec, `H.264` enc) | `sm6125_res` (`VPU_VERSION_AR50`, stock `venus.mdt`, Android SID `0x840`/`0x20`, [`0085`](kernel/patches/7.2.11/0085-media-qcom-venus-enable-SM6125-AR50-and-DT-node.patch), enc buf fix [`0086`](kernel/patches/7.2.11/0086-media-qcom-venus-fix-encoder-capture-buffer-size.patch)); coldplugs `/dev/video0` enc & `/dev/video1` dec — [Help Wanted](docs/HELP-WANTED.md#3-hardware-video-venus-working-on-7211-nf-vpu_version_ar50--videocc-qcs615) · [Venus Benchmark](docs/benchmarks/INTERCONNECT-AND-VENUS.md) |
| **Open items** | **Upstream & polishing** | `pa stop check fail:0x0330` cosmetic amp log, upstreaming AW88166/SM6125 patches, `7.3.5-nf` Q6DSP `hw_ptr` bisect — [Help Wanted](docs/HELP-WANTED.md) · [State](docs/STATE.md) |

---

## Benchmarks & Verification Highlights

Full methodologies, interleaved multi-run A/B data, and qualitative checks live in [**`docs/benchmarks/README.md`**](docs/benchmarks/README.md):

| Benchmark | Baseline -> Result | Qualitative Check | Report |
|---|---|---|---|
| **Speaker Sweep (`q6asm` + ACF)** | `-28.18 -> -24.31 dBFS` (**`+3.87 dB`**) | `0` DMIC clips (`250 Hz–6 kHz`), `180 Hz` HPF active | [AUDIO-AND-DMIC.md](docs/benchmarks/AUDIO-AND-DMIC.md) |
| **DMIC Capture (`TX_DEC0 = 108`)** | `S16_LE`, `-27.2 dBFS` RMS / `-6.0 dBFS` peak | `0` clips, `uniq_b0=256`, `0.1%` >12 kHz PDM noise | [AUDIO-AND-DMIC.md](docs/benchmarks/AUDIO-AND-DMIC.md) |
| **5 GHz Wi-Fi (`5745 MHz` VHT)** | `14.90 -> 81.73 Mbps` DL (**`5.49×`**), p95 RTT `34.65 -> 6.28 ms` | `20/20` RTT pass, `0.10%` TX fail, zero `ath10k` errors | [WIFI-5GHZ.md](docs/benchmarks/WIFI-5GHZ.md) |
| **Dual-Panel Refresh (`WAIT_VBLANK`)** | Beat delta `186.8 mHz` (`5.4 s`) -> **`131.2 µHz` (`2.12 h`)** | `300`-frame sampling: `0` missed vblanks, `0` underruns | [DISPLAY-SYNC-AND-DPU.md](docs/benchmarks/DISPLAY-SYNC-AND-DPU.md) |
| **DPU 5.4 Cursor (`plane-2`)** | `2 Primary` -> **`2 Primary + 1 Cursor` (`512x512 AR30`)** | Active HW cursor in `/sys/kernel/debug/dri/0/state`, `0` underruns | [DISPLAY-SYNC-AND-DPU.md](docs/benchmarks/DISPLAY-SYNC-AND-DPU.md) |
| **`/opt/mesa-a610` (`vkcube`/`es2gears`)** | `vkcube` stdev `8.36 -> 4.16 fps`; `es2gears` `55.50 -> 56.17 fps` | Eliminated `27.43 fps` cold stall, Turnip A610 + `0` GPU faults | [MESA-A610.md](docs/benchmarks/MESA-A610.md) |
| **Venus `1080p30` H.264 Decode** | `32.35 -> 52.49 fps` (**`+62.3%`**), CPU `19.50 -> 2.40 s` (**`-87.7%`**) | **`PSNR = inf`**, **`SSIM = 1.000000`**, `-4.5 °C`, `0` faults | [INTERCONNECT-AND-VENUS.md](docs/benchmarks/INTERCONNECT-AND-VENUS.md) |
| **Venus `640x480` H.264 Encode** | `2 Mbps` `h264_v4l2m2m` (`516,883 B`, `60/60` frames) | **`PSNR = 47.55 dB`**, **`SSIM = 0.997591`** vs raw source | [INTERCONNECT-AND-VENUS.md](docs/benchmarks/INTERCONNECT-AND-VENUS.md) |

---

## Hardware at a glance

| Part | Details |
|---|---|
| SoC / GPU | Qualcomm SM6125 (`4× A53` @ `1.80 GHz` + `4× A73` @ `2.02 GHz`), Adreno 610 (`320–950 MHz`) |
| Top screen | `DSI-1`, `1080x1920@60` (`59.812 Hz` measured), scale `1.6` → `1200x675` logical |
| Bottom screen | `DP-1`, `1280x960@60` behind WL818S bridge (`84848 kHz` / `59.812 Hz` synced), scale `1.6` → `800x600` |
| Input | Built-in gamepad (`InputPlumber v0.85.0` fork), two touch panels, no keyboard |
| Boot & storage | openABL (`KERNEL` + DTB on `mmcblk1p88`), 69 GiB eMMC ext4 (`LINUXROOT`), 32 GiB Android userdata kept, rescue microSD |
| Kernel & Mesa | `7.2.11-nf` (`0001`–`0085`), `/opt/mesa-a610` (`Mesa 25.0.7` A610 backport), `.735nf` preserved for bisecting |

---

## Repository structure

| Path | What it is |
|---|---|
| [`docs/README.md`](docs/README.md) | Organized documentation index (Status, Hardware, Kernel, Desktop, Build, [`docs/archive/`](docs/archive/)) |
| [`docs/benchmarks/`](docs/benchmarks/README.md) | Dedicated quantitative benchmarks & qualitative verification reports (`AUDIO-AND-DMIC`, `WIFI-5GHZ`, `DISPLAY-SYNC-AND-DPU`, `MESA-A610`, `INTERCONNECT-AND-VENUS`) |
| [`kernel/patches/7.2.11/`](kernel/patches/7.2.11/) | Full patch `SERIES` for `7.2.11-nf` (ROCKNIX `0001`–`0079` + DuoLinux `0080`–`0086`) |
| [`patches/mesa/`](patches/mesa/0001-freedreno-a610-registers-25.0.7.patch) | Adreno 610 register + 8bpp UBWC patch for Debian `Mesa 25.0.7` |
| [`toolkit/`](toolkit/) | Image builders ([`build-nf-7.2.11.sh`](toolkit/kernel/build-nf-7.2.11.sh), [`build-mesa-a610.sh`](toolkit/cross/build-mesa-a610.sh)), audio/ACF helpers ([`patch-aw88166-acf-vol0.py`](toolkit/apps/patch-aw88166-acf-vol0.py)), USB/Tailscale device checks ([`toolkit/test-env/`](toolkit/test-env/)), and LLM/Colab RE tooling |
| [`out/device-config/`](out/device-config/) | Reproducible device configuration snapshot (`/etc/modprobe.d/q6asm-duo.conf`, PipeWire `90-duo-loudness.conf`, WirePlumber, InputPlumber, KWin/KDE, systemd units) |
| [`out/remote/`](out/remote/) | Deployed Plasma/daemon helpers (`duo-fan`, `duo-pad-node`, `duo-backkey`, `duo-wifi-band`, `duo-tailscale`, settings UIs) |
| [`out/wvkbd-0.15/`](out/wvkbd-0.15/) | Forked on-screen keyboard (`--output NAME` + kernel `uinput` backend for KWin) |
| [`out/inputplumber-fork/`](out/inputplumber-fork/) | 3-patch set for InputPlumber (axis-to-wheel, idle poll backoff, keyboard `needs_poll`) |
| [`configs/`](configs/), [`overlay/`](overlay/), [`out/overlay/`](out/overlay/) | Rootfs package list, kernel fragment, USB gadget / SSH self-heal / diagnostic units |
| `duo`, `duo.ps1`, `Makefile`, `tests/` | Top-level image/boot tooling & builder unit tests |

Built images, compiled kernels, proprietary firmware blobs, and SSH keys are excluded via [`.gitignore`](.gitignore).

---

## Key daemons & hardware quirks

- **DP-1 manual detect & sync:** Analogix/WL818S bridge requires `echo detect > /sys/class/drm/card0-DP-1/status` before compositor start (`duo-bottom-detect.service`), and pixel clock `84848 kHz` ([`0082`](kernel/patches/7.2.11/0082-drm-panel-duolite-bottom-sync-refresh-clock.patch)) to lock onto physical `DSI-1` (`59.812 Hz`).
- **InputPlumber hides physical pad:** `duo-pad-node` recreates the raw evdev node from sysfs so right-stick scrolling remains readable. Stick scaling differs between physical (`+/-850`) and virtual DualSense (`0..255`).
- **KWin OSK:** KWin lacks `zwp_virtual_keyboard_v1`, so [`out/wvkbd-0.15/`](out/wvkbd-0.15/) emits key events through `/dev/uinput`.
- **Thermal fan takeover:** [`duo-fan`](out/remote/) switches thermal zones off kernel `pwm1` before applying adaptive hysteresis profiles (`0.124%` CPU).
- **Audio controls:** `amixer -c 0` aborts on UCM `PlaybackMixerElem` lookup (`amixer -D hw:0` and `alsactl` work); PipeWire + WirePlumber (`api.alsa.soft-mixer = true`) drive volume smoothly.

---

## Deploying & building

Device link reaches the Duo Lite over USB gadget (`10.55.0.1`, PC `10.55.0.2`; [`out/remote/duo-remote.ps1`](out/remote/duo-remote.ps1)) or 5 GHz Wi-Fi / Tailscale with your own SSH key. See [`docs/BUILD.md`](docs/BUILD.md), [`docs/KERNEL.md`](docs/KERNEL.md), [`docs/BOOT.md`](docs/BOOT.md), and [`docs/EMMC.md`](docs/EMMC.md) for image creation, kernel compilation, and eMMC deployment.

## Verified on the hardware

| Area | Evidence |
|---|---|
| Boot & storage | eMMC `LINUXROOT`, HS400 Enhanced Strobe @ `192 MHz` (`294 MB/s` direct read), `0` failed systemd units |
| Panels & GPU | `DSI-1` (`59.8121 Hz`) + `DP-1` (`59.8123 Hz`), `plane-2` HW cursor active, `/opt/mesa-a610` `FD610` OpenGL `4.6` / Turnip Vulkan, `0` underruns/GPU faults |
| Video (Venus) | Coldplugged `/dev/video0` & `/dev/video1` (`VPU_VERSION_AR50`), `1080p30` H.264 `52.49 fps` (`PSNR=inf`, `-87.7%` CPU), `640x480` encode (`0.9976` SSIM) |
| Audio & mic | Speakers `+3.87 dB` (`0` clips, `q6asm 0x4500` + ACF `0x8001` + `180 Hz` HPF); DMIC2 `S16_LE` `+24 dB` (`0` clips, `0.1%` PDM >12 kHz) |
| Wireless & VPN | 5 GHz `80 MHz` VHT `81.73 Mbps` DL / `3.96 ms` RTT; Tailscale TUN mode + MagicDNS + `duo-clock-restore.service` |
| Power & input | Real lid suspend/resume (`0` failures), JEITA charging (~1.7 A), InputPlumber `v0.85.0` (~4.8% idle CPU) |

## Status and known limitations

- **Debian `ffmpeg` `*_v4l2m2m` userspace quirks:** `h264_v4l2m2m` decode needs `-num_capture_buffers 64` (2 frames logged `driver decode error` on `720p30`), `h264_v4l2m2m` encode segfaults at `720p` in userspace while `480p` succeeds, and `hevc_v4l2m2m` yielded `0` frames on raw Annex-B `.h265` ([INTERCONNECT-AND-VENUS.md](docs/benchmarks/INTERCONNECT-AND-VENUS.md)).
- **`7.3.5-nf` audio DMA stall:** `MultiMedia1` stalls at `480–960` frames on `7.3.5-nf`; root-cause candidates isolated in [`docs/STATE.md`](docs/STATE.md#next-steps--future-goals).
- **L2/R2 triggers** are unassigned in the default controller profile; the GTK remapper works by button name.
- **Documentation scope:** Older Sway-era notes remain labeled as historical context inside [`docs/README.md`](docs/README.md) & [`docs/archive/`](docs/archive/); the active Plasma desktop configuration lives in [`out/device-config/`](out/device-config/) and [`out/remote/`](out/remote/).
- The USB rescue shell (`duo-rescue-shell`) is excluded from the repo because of a legacy hard-coded token.

## Licence

- **Project code** (`toolkit/`, `out/remote/`, `out/device-config/`, overlays, docs): **GPLv3** — see [`LICENSE`](LICENSE). Pre-2026-11-09 commits remain MIT.
- **`kernel/patches/`**: **GPL-2.0**, matching the patched Linux kernel files.
- **`out/wvkbd-0.15/`**: Modified [wvkbd](https://git.sr.ht/~proycon/wvkbd), **GPLv3** (`os-compatibility.[ch]` MIT/X).
- **`out/inputplumber-fork/`**: Patch set only, **GPLv3**. Upstream kernel, firmware, openABL, and InputPlumber keep their own licences and are not redistributed here.
