# Benchmark Report — Goals 6 & 7: SM6125 Interconnect (`qnoc`), `videocc`, & Venus `AR50` Video

**Status:** Ratified & Coldplug-Verified (`7.2.11-nf`)  
**Commits:** [`ce2f872`](https://github.com/testyfishy/duolinux/commit/ce2f872) (Goal 6), [`4c06556`](https://github.com/testyfishy/duolinux/commit/4c06556) (Goal 7)  
**Primary Docs & Patches:** [CPU/GPU & Video Stack](../CPU-GPU.md) · [Help Wanted (Venus Solved)](../HELP-WANTED.md#3-hardware-video-venus-working-on-7211-nf-vpu_version_ar50--videocc-qcs615) · [`0084-...patch`](../../kernel/patches/7.2.11/0084-interconnect-qcom-add-SM6125-provider-and-videocc-DT-nodes.patch) · [`0085-...patch`](../../kernel/patches/7.2.11/0085-media-qcom-venus-enable-SM6125-AR50-and-DT-node.patch)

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

### Qualitative Visual Fidelity (`PSNR` & `SSIM`, `60`-Frame Reference Check)

| Workload | Frames | `PSNR` (Average / Range) | `SSIM` (`All` / Y-U-V) | Kernel Faults |
|---|---|---|---|---|
| **`1080p30` HW Decode vs SW** (`8 Mbps`) | `60 / 60` | **`inf` (bit-exact `min:inf max:inf`)** | **`1.000000` (`inf`)** | `0` |
| `720p30` HW Decode vs SW (`4 Mbps`) | `60 / 60` | `25.06 dB` (`min: 23.29`, `max: inf`) | `0.949318` (`Y: 0.9572`, `U: 0.9350`, `V: 0.9320`) | `0` (`2×` FFmpeg `driver decode error` frames on input clip) |
| **`640x480@30` HW Encode** (`h264_v4l2m2m`, `2 Mbps`) vs Source | `60 / 60` (`516,883 B`) | **`47.55 dB`** (`y:47.96 u:46.75 v:46.94`, min `45.95`) | **`0.997591`** (`Y:0.9972 U:0.9982 V:0.9987`) | `0` |

## Qualitative Ratification & Known Userspace Boundaries
- **Verified capabilities (`/dev/video0` & `/dev/video1`):** V4L2 `ENUM_FMT` exposes `H264`, `VP80`, `VP90`, `HEVC`, `MPG2` -> `NV12`/`Q08C` on `/dev/video0` and `NV12` -> `H264`, `VP80`, `HEVC` on `/dev/video1`. `1080p30` H.264 playback achieves bit-exact `PSNR = inf` (`SSIM = 1.000000`) while cutting CPU load by **`8.1×`** (`19.50 s -> 2.40 s`) and dropping SoC temperatures by **`4.5 °C`**.
- **Debian `ffmpeg` `*_v4l2m2m` wrapper caveats (userspace only, zero kernel faults):**
  1. Always pass `-num_capture_buffers 64` to `h264_v4l2m2m` decoder to avoid capture buffer exhaustion.
  2. Two frames on the `720p30` synthetic clip triggered Debian `ffmpeg`'s `capture: driver decode error` (pulling aggregate 720p30 PSNR down while intact frames remained `PSNR = inf`).
  3. Debian `ffmpeg` `h264_v4l2m2m` encoder segfaulted in userspace on `1280x720` (while `640x480` encodes cleanly at `0.9976` SSIM), and `hevc_v4l2m2m` over raw Annex-B `.h265` returned `0` frames after `VIDIOC_G_FMT` negotiation.
- **Coldplug & system health:** `venus_core`/`venus_dec`/`venus_enc`/`videocc_qcs615`/`qnoc_sm6125` load automatically at boot without blacklists, with **`0` failed systemd units** and **`0` SMMU/Venus faults** in `dmesg`.
