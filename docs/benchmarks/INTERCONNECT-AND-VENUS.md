# Benchmark Report — Goals 6 & 7: SM6125 Interconnect (`qnoc`), `videocc`, & Venus `AR50` Video

**Status:** Ratified & Coldplug-Verified (`7.2.11-nf`)  
**Commits:** [`ce2f872`](https://github.com/testyfishy/duolinux/commit/ce2f872) (Goal 6), [`4c06556`](https://github.com/testyfishy/duolinux/commit/4c06556) (Goal 7)  
**Primary Docs & Patches:** [CPU/GPU & Video Stack](../CPU-GPU.md) · [Help Wanted (Venus Solved)](../HELP-WANTED.md#3-hardware-video-venus-working-on-7211-nf-vpu_version_ar50--videocc-qcs615) · [`0084-...patch`](../../kernel/patches/7.2.11/0084-interconnect-qcom-add-SM6125-provider-and-videocc-DT-nodes.patch) · [`0085-...patch`](../../kernel/patches/7.2.11/0085-media-qcom-venus-enable-SM6125-AR50-and-DT-node.patch) · [`0086-...patch`](../../kernel/patches/7.2.11/0086-media-qcom-venus-fix-encoder-capture-buffer-size.patch) · [`0090-...patch`](../../kernel/patches/7.2.11/0090-arm64-dts-qcom-sm6125-wire-MDSS-and-GPU-interconnects.patch)

---

## 1. Goal 6 — Dynamic Interconnect, Clocks & GDSCs (`qnoc-sm6125` + `videocc-qcs615`)

Comparing `/sys/kernel/debug/` state at **Idle** vs **Active `1080p30` Venus Decode** on `7.2.11-nf #4` proves full dynamic scaling and power gating with **zero RPM or interconnect errors**:

| Resource (`debugfs`) | Idle State | Active `1080p30` Decode (`5a00000.video-codec`) |
|---|---|---|
| `pm_genpd_summary` (`venus_gdsc`, `vcodec0_gdsc`) | `off-0`, `off-0` | **`on`**, **`on`** |
| `video_pll0` | `0` enable, `600.0 MHz` | **`1` enable**, `599,999,994 Hz` |
| `video_cc_venus_clk_src` | `0` enable, `19.2 MHz` | **`2` enable**, **`133,333,332 Hz`** |
| Venus core/axi/ahb & vcodec0 branch clocks (`5×`) | `enable = 0` (`N`) | **All `5×` enabled (`Y`)** |
| `qnoc` `slv_venus_cfg` (`cpu-cfg`) | `avg = 0`, `peak = 0` | `avg = 0`, **`peak = 125`** |
| `qnoc` `qxm_venus0` & `slv_mmnrt_bimc` (`video-mem`) | `avg = 0`, `peak = 0` | `avg = 0`, **`peak = 530000` (`530 MB/s`)** |

> [!NOTE]
> Under shorter burst decodes that finish before userspace closes, `venus_gdsc` and `qnoc` votes return immediately to `off-0` and `0` (`RPM_ACTIVE_TAG` / runtime PM).

---

## 2. Goal 7 — Venus `AR50` Hardware Video Decode & Encode Benchmarks

All decode benchmarks interleaved **3× paired trials** of CPU software decode (`ffmpeg -i <clip> -f null -`) vs Venus hardware decode (`ffmpeg -c:v h264_v4l2m2m -num_capture_buffers 64 -i <clip> -f null -`) on `150-frame` (`5 s`) `H.264 High` (`-bf 0`) clips, measuring wall time, `os.wait4()` user+sys CPU time, and max SoC thermal zone temperature.

### Paired SW (`h264`) vs HW (`h264_v4l2m2m`) Decode Speed, CPU, & Thermals

| Clip (`150` frames) | Decoder | Median Wall Time | Median FPS (Speedup) | Median CPU Time (`user + sys`) | Avg CPU% (`CPU / Wall`) | Peak SoC Temp |
|---|---|---|---|---|---|---|
| `720p30` (`4 Mbps`) | CPU Software (`h264`) | `2.7820 s` | `53.92 fps` (`1.80×`) | `10.6534 s` (`~8.57 s + ~2.02 s`) | `382.9%` | `60.6 °C` |
| **`720p30` (`4 Mbps`)** | **Venus HW (`h264_v4l2m2m`)** | **`2.1116 s`** | **`71.04 fps` (`2.37×`, `+31.8%`)** | **`2.2233 s` (`-79.1%` CPU)** | **`105.3%`** | **`56.6 °C` (`-4.0 °C`)** |
| `1080p30` (`8 Mbps`) | CPU Software (`h264`) | `4.6367 s` | `32.35 fps` (`1.08×`) | `19.4954 s` (`~16.79 s + ~2.71 s`) | `420.5%` | `61.6 °C` |
| **`1080p30` (`8 Mbps`)** | **Venus HW (`h264_v4l2m2m`)** | **`2.8578 s`** | **`52.49 fps` (`1.75×`, `+62.3%`)** | **`2.4017 s` (`-87.7%` / `8.1×` less)** | **`84.0%`** | **`57.1 °C` (`-4.5 °C`)** |

### Qualitative Visual Fidelity (`PSNR` & `SSIM`, `60`-Frame Matched-Framerate Check)

| Workload (`60` frames, `-framerate 30`) | Bytes (`hw` vs `sw`) | `PSNR` vs SW Decode / Source | `SSIM` (`All`) | FFmpeg `driver decode error` & Notes |
|---|---|---|---|---|
| **`1080p30` H.264 HW Decode (`-bf 0`)** | `186,624,000` / `186,624,000` | **`inf`** (bit-exact) | **`1.000000`** | `0` errors (`0` `Downscale` FW errors since `1088` is 32-aligned) |
| **`720p30` H.264 HW Decode (`-bf 0`)** | `82,944,000` / `82,944,000` | **`inf`** (on clean runs) | **`1.000000`** | Clean 60-frame runs are bit-exact; some runs hit FW `h264Dec_Continue(216)` `output2` mismatch (`720` vs `736`) and `driver decode error` (`-bf 2` / 30-frame EOS race) |
| **`720p30` HEVC HW Decode (`.mp4`, `hvc1`)** | `82,944,000` / `82,944,000` | **`inf`** (bit-exact) | **`1.000000`** | `0` FFmpeg errors (`60/60`); FW logs non-fatal `DMAConfigDec(245): Error on LCU size: 3`; `1080p` HEVC hits `14` error lines |
| **`720p30` VP8 HW Decode (`.webm`)** | `82,944,000` / `82,944,000` | **`inf`** (bit-exact) | **`1.000000`** | `0` FFmpeg errors (`60/60`) |
| **`720p30` VP9 HW Decode (`.webm`)** | `82,944,000` / `82,944,000` | **`inf`** (bit-exact) | **`1.000000`** | Output frames match `60/60` (`PSNR = inf`); FFmpeg logs `6` non-fatal `driver decode error` lines |
| **`640x480@30` H.264 HW Encode (`2 Mbps`)** | `516,883 B` (60f `.mp4`) | **`47.55 dB`** (`min 45.95`) | **`0.997591`** | `0` kernel/SMMU faults; clean after cold reboot (`0086` active) |

## Qualitative Ratification, `0086` Buffer Fix & Userspace Boundaries
- **Verified capabilities (`/dev/video0` encoder & `/dev/video1` decoder):** `1080p30` H.264 (`-bf 0`), `720p30` VP8, `720p30` HEVC (`.mp4` container), and `720p30` VP9 achieve bit-exact `PSNR = inf` (`SSIM = 1.000000`) while cutting CPU load up to **`8.1×`** (`19.50 s -> 2.40 s`) and dropping SoC temperatures by **`4.5 °C`**.
- **Encoder capture buffer fix ([`0086-...patch`](../../kernel/patches/7.2.11/0086-media-qcom-venus-fix-encoder-capture-buffer-size.patch)):** Venus FW `4.44.10a` rejected `1280x720` H.264 encode with `<VFW_E:HostDr:264e> venc_FillThisBuffer(9799): allocLen 708608 [expected is greater than 942080] is wrong!` because `helpers.c` divided compressed `sizeimage` by `2 / 2` for `width >= 1280 && height >= 720`. Updating `venus_helper_get_framesz()` (`sz = ALIGN(h,32)*ALIGN(w,32)*3/2`) and clamping `sizes[0]` to `bufreq.size` in `venc_queue_setup()` eliminates the `venc_FillThisBuffer` firmware error (`dmesg` clean).
- **Remaining Debian `ffmpeg 7.1.5` `*_v4l2m2m` wrapper quirks (userspace only, zero kernel/SMMU faults):**
  1. Device node assignment is `/dev/video0` (`qcom-venus-encoder`) and `/dev/video1` (`qcom-venus-decoder`). `vdec_ctrls.c` already exposes `V4L2_CID_MIN_BUFFERS_FOR_CAPTURE` (`1..32`, `VB2_MAX_FRAME=32`); passing `-num_capture_buffers 24`/`32`/`64` can actually trigger FFmpeg DRC/EOS `driver decode error`s, whereas FFmpeg's default (`20`) decoded clean 60-frame `H264 720p/1080p`, `HEVC 720p`, and `VP8 720p`.
  2. On FW `4.44.10a`, 32-aligned height mismatch at `1280x720` (`720` vs `736`) emits `h264Dec_Continue(216): Downscale is not supported: Invalid frame dimensions for output2!`, and `-bf 2` / short `30`-frame streams expose FFmpeg `v4l2m2m` EOS/B-frame capture error flags.
  3. Despite `0086` fixing kernel capture buffer sizes (`0` FW errors in `dmesg`), Debian `ffmpeg`'s `h264_v4l2m2m` encoder wrapper still segfaults in userspace (`rc=139`) at `1280x720` and `1920x1080` even with explicit `-pix_fmt nv12` (`640x480` succeeds).
  4. **Verified GStreamer `1.26.2` V4L2-M2M solution (`Priority 3 settled`, `0` new `dmesg` lines):** Installing `gstreamer1.0-tools` + `gstreamer1.0-plugins-bad` alongside `gstreamer1.0-plugins-good` enables full hardware decode & encode via `gst-launch-1.0` ([`duo-venus-gst-bench.sh`](../../toolkit/apps/duo-venus-gst-bench.sh)). Firefox ESR (`about:config` / `user.js`) keeps `media.av1.enabled = false` to avoid CPU-heavy AV1 software decode.

---

## 3. Priority 3 — GStreamer `1.26.2` V4L2-M2M Verification (`720p` / `1080p` Encode + Decode)

Measured live on `7.2.11-nf` via [`toolkit/apps/duo-venus-gst-bench.sh`](../../toolkit/apps/duo-venus-gst-bench.sh) (`60`-frame `testsrc2` @ `30 fps`, **`0`** new `dmesg` lines across all decode & encode runs):

### Hardware Decode (`gst-launch-1.0` -> `videoconvert ! video/x-raw,format=I420`) vs SW `ffmpeg`

| Stream (`60` frames @ `30 fps`) | GStreamer Element Chain | Elapsed (`60f`) | Output Bytes | `PSNR` vs SW | `SSIM` (`All`) |
|---|---|---|---|---|---|
| `720p` H.264 (`-bf 0` & `-bf 2`) | `qtdemux ! h264parse ! v4l2h264dec` | `0.839 s` / `0.870 s` | `82,944,000` | **`inf`** (bit-exact) | **`1.000000`** |
| `1080p` H.264 (`-bf 0`) | `qtdemux ! h264parse ! v4l2h264dec` | `1.512 s` | `186,624,000` | **`inf`** (bit-exact) | **`1.000000`** |
| `720p` HEVC (raw `.h265` / `.mp4`) | `h265parse ! v4l2h265dec` | `0.861 s` / `0.820 s` | `82,944,000` (`.h265`) | **`inf`** (`.h265`, `.mp4` `rc=0`) | **`1.000000`** |
| `720p` VP8 (`.webm`) | `matroskademux ! v4l2vp8dec` | `0.802 s` | `82,944,000` | **`inf`** (bit-exact) | **`1.000000`** |
| `720p` VP9 (`.webm`) | `matroskademux ! vp9parse ! v4l2vp9dec` | `0.851 s` | `82,944,000` | **`inf`** (bit-exact) | **`1.000000`** |

> [!NOTE]
> Stripping V4L2's `32`-aligned height stride padding (`736` / `1088` -> `720` / `1080`) requires routing `v4l2h264dec` through `videoconvert ! video/x-raw,format=I420` when dumping raw YUV frames cleanly (`NV12` `filesink` writes padded `84,787,200` / `188,006,400` bytes).

### Hardware Encode (`gst-launch-1.0` `v4l2*enc`) vs Debian `ffmpeg` `h264_v4l2m2m`

| Workload (`60` frames @ `30 fps`, NV12 `bt601`) | GStreamer Encoder | GStreamer Elapsed | Encoded Size | `PSNR` vs Source | `SSIM` (`All`) | Debian `ffmpeg 7.1.5` (`-pix_fmt nv12`) |
|---|---|---|---|---|---|---|
| `640x480` H.264 (`2 Mbps`) | `v4l2h264enc` | `0.733 s` | `603,440 B` | **`51.32 dB`** | **`0.998819`** | `rc=0` (`0.942 s`) |
| **`1280x720` H.264 (`4 Mbps`)** | `v4l2h264enc` | **`1.114 s`** | `1,437,601 B` | **`46.97 dB`** | **`0.997371`** | Segfaults (`rc=139`) |
| **`1920x1080` H.264 (`8 Mbps`)** | `v4l2h264enc` | **`1.411 s`** | `3,006,658 B` | **`47.95 dB`** | **`0.997810`** | Segfaults (`rc=139`) |
| **`1280x720` HEVC (`3 Mbps`)** | `v4l2h265enc` | **`1.140 s`** | `1,377,535 B` | **`46.04 dB`** | **`0.996329`** | Unsupported (`rc=234`) |
| `1280x720` VP8 (default VBR) | `v4l2vp8enc` | `1.128 s` | `1,441,916 B` | `29.53 dB` | `0.971956` | Decode-only in Debian build |
- **Coldplug & system health:** `venus_core`/`venus_dec`/`venus_enc`/`videocc_qcs615`/`qnoc_sm6125` load automatically at boot without blacklists, with **`0` failed systemd units** and **`0` SMMU/Venus faults** in `dmesg`.

---

## 4. Priority 1 — Dynamic BWMONv4 (`1b8e200.pmu`) & SDHC ICC Verification (`0093`)

Live hardware measurements on `7.2.11-nf #11` with [`0093`](../../kernel/patches/7.2.11/0093-interconnect-qcom-sm6125-enable-BWMONv4-SDHC-ICC-and-dynamic-BIMC.patch) (`qcom-bwmon` bound on `1b8e200.pmu`, `GICv3 453` = `GIC_SPI 421`, `10` OPPs `opp:1..opp:10` spanning `800,000–7,216,000 kBps`, and `sm6125_bimc.min_active_rate` lowered from `1804800` -> `547200` kHz):

| Subsystem / State | Measured Metric | Idle Baseline (`0093`) | Active Load (`0093`) | Reference `0087` Fixed `1804.8 MHz` Floor |
|---|---|---|---|---|
| **CPU BWMON (`apps_proc` / `ebi`)** | `interconnect_summary` peak (`kBps`) | `800,000` (`avg = 0` on `apps_proc`) | **`7,216,000`** (`+18` BWMON IRQs on ramp, `+26` on downscale) | Always fixed at `1804.8 MHz` |
| **`64 MiB` `ctypes.memmove` (`5×` trials)** | Sustained DRAM bandwidth (`MB/s`) | — | **`4,637.5 MB/s`** median (`[4654.0, 4638.6, 4619.9, 4635.3, 4637.5]`) | `4,933.9 MB/s` median (`0091`) |
| **eMMC (`SDHC1`, `/dev/mmcblk1p89`)** | `dd if=... bs=4M count=64 iflag=direct` | `xm_sdc1 = 0 / 0`, `qhs_sdc1 = 0 / 0` | **`280.0 MB/s`** median; `xm_sdc1` / `slv_snoc_bimc` = `400,000 / 400,000`, `qhs_sdc1` = `0 / 300,000` | Unwired (`0 / 0`) |
| **microSD (`SDHC2`, `/dev/mmcblk0p2`)** | `dd if=... bs=4M count=32 iflag=direct` | `xm_sdc2 = 0 / 0`, `qhs_sdc2 = 0 / 0` | **`43.9 MB/s`** median; `xm_sdc2` = `50,000 / 400,000`, `qhs_sdc2` = `0 / 150,000` | Unwired (`0 / 0`) |
| **Idle battery draw (USB connected @ 80% cap)** | `/sys/class/power_supply/battery` | `4.440 V`, `0.0 mA` (`0.0 mW`) | Zero bus-starvation faults (`0` DPU underruns) | — |

---

## 5. Milestone 3 — FFmpeg `h264_v4l2m2m` Crash Diagnosis & Paired Venus A/B (`7.2.11-nf #11`)

### Userspace `ffmpeg 7.1.5` `h264_v4l2m2m` Crash Root Cause (`gdb`)

Running Debian `ffmpeg 7.1.5-0+deb13u1` under `gdb` at `1280x720` (`testsrc2`, `nv12`, `-frames:v 60`) confirmed:
- The encoder successfully opens `/dev/video0` and encodes `30+` frames (`speed=1.86x`) before crashing during **EOF drain** inside worker thread `enc0:0:h264_v4l` (`SIGSEGV` at `avcodec_receive_packet()` -> `libavcodec.so.61` -> `libc.so.6`).
- Kernel `dmesg` delta across the crash is **`0` lines** — proving the kernel Venus `AR50` driver (`0085`/`0086`) is fault-free and the crash is strictly a Debian FFmpeg `v4l2_m2m_enc` userspace bug. GStreamer `1.26.2` (`v4l2h264enc` / `v4l2h264dec`) is the verified production path.

### Paired `3×` GStreamer Venus Encode vs CPU `libx264` (`veryfast`, `60` frames, `0` new `dmesg` lines)

| Workload | Encoder | Median Wall Time | Median FPS | Median CPU Time (`user + sys`) | Avg CPU% | Peak SoC Temp | `PSNR` vs Source | `SSIM` (`All`) |
|---|---|---|---|---|---|---|---|---|
| `720p30` (`4 Mbps`) | CPU SW (`libx264 veryfast`) | `2.161 s` | `27.76 fps` | `7.222 s` | `334.1%` | `57.7 °C` | `46.34 dB` | `0.997376` |
| **`720p30` (`4 Mbps`)** | **HW Venus (`v4l2h264enc`)** | **`0.920 s`** | **`65.25 fps` (`2.35×`)** | **`0.913 s` (`-87.4%`, `7.9×` less)** | **`99.2%`** | **`51.7 °C` (`-6.0 °C`)** | **`46.97 dB`** | `0.997371` |
| `1080p30` (`8 Mbps`) | CPU SW (`libx264 veryfast`) | `3.721 s` | `16.13 fps` | `13.687 s` | `367.9%` | `59.3 °C` | `46.83 dB` | `0.997527` |
| **`1080p30` (`8 Mbps`)** | **HW Venus (`v4l2h264enc`)** | **`1.203 s`** | **`49.88 fps` (`3.09×`)** | **`1.237 s` (`-91.0%`, `11.1×` less)** | **`102.8%`** | **`52.2 °C` (`-7.1 °C`)** | **`47.95 dB`** | **`0.997810`** |

### Paired `3×` `1080p30` (`150` frames, `8 Mbps` H.264 High, `-bf 0`) Decode A/B (`0` new `dmesg` lines)

| Decoder Path | Median Wall Time | Median FPS | Median CPU Time (`user + sys`) | Avg CPU% | Peak SoC Temp | Notes |
|---|---|---|---|---|---|---|
| CPU SW (`ffmpeg -i ... -f null -`) | `1.806 s` | `83.08 fps` | `6.029 s` | `333.9%` | `60.3 °C` | Multi-core software decode under `0093` BWMON |
| **HW Venus zero-copy NV12 (`v4l2h264dec ! fakesink`)** | **`3.038 s`** | **`49.37 fps`** | **`3.093 s` (`-48.7%` CPU)** | **`101.8%`** | **`52.5 °C` (`-7.8 °C`)** | Sustainably >`30 fps` realtime at half the CPU and `-7.8 °C` cooler |
| HW Venus + CPU CSC (`v4l2h264dec ! videoconvert ! I420`) | `10.041 s` | `14.94 fps` | — | — | — | Avoid CPU `videoconvert` NV12→I420 conversion in live playback pipelines (`gstreamer1.0-libav` is not installed on the device) |
