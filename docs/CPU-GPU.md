# CPU and GPU stack

Checked 2026-10-31 on kernel `7.2.0` (ROCKNIX SM6115 tree), Debian 13, Mesa 25.0.7.

## Verdict

Both processors are on the correct upstream drivers. There is no wrong or missing CPU or GPU driver;
the gaps that exist are in the device tree and in subsystems upstream does not support for this part
yet.

## CPU

```
4 x Cortex-A53  (part 0x801)  cpus 0-3   policy0  300 MHz .. 1.8048 GHz
4 x Cortex-A73  (part 0x800)  cpus 4-7   policy4  300 MHz .. 2.016 GHz
driver qcom-cpufreq-hw, governor schedutil, qcom-cpr bound, CONFIG_ENERGY_MODEL=y
cpuidle: WFI + cpu-sleep-0-0 / cpu-sleep-1-0, governor menu (teo available)
cooling devices: cpufreq-cpu0, cpufreq-cpu4, devfreq-5900000.gpu, pwm-fan
```

`qcom-cpufreq-hw` is the SoC's own clock/voltage controller and the correct driver here; `cpufreq-dt`,
`qcom-cpr` and `qcom-cpufreq-nvmem` are built in but not attached to a device, which is normal.
Full OPP tables are exposed for both clusters, so nothing is capped by a speed grade.

Gaps:

- **No energy model.** `/sys/kernel/debug/energy_model` is empty and the device tree has no
  `dynamic-power-coefficient` on the CPU nodes. EAS is on (`sched_energy_aware=1`, capacities 573 vs
  1024) but works from capacity alone. Fixing it means a device-tree patch, so it is a kernel-side
  change, not tuning.
- **No cluster idle state.** Only per-core `WFI` and `cpu-sleep-*` exist, so the L2 cache and cluster
  rails are not powered down at idle. Again a device-tree gap.
- `clk_ignore_unused` is on the kernel command line, and dmesg shows `sync_state() pending due to
  596a000.gmu` and `due to pwm`. Clocks that no driver claimed are therefore never released at boot.
  The flag is in the boot image, not in `/boot` (which is empty and has no extlinux), so removing it
  means rebuilding the boot image and risks the display handoff. Do not remove it blindly: find the
  driver that fails to load first.

## GPU

```
msm DRM + freedreno, Mesa 25.0.7, OpenGL 4.6 core, renderer FD610
devfreq 5900000.gpu: simple_ondemand, 320 / 465 / 600 / 745 / 820 / 900 / 950 MHz
runtime_status: suspended at idle
Vulkan: Turnip Adreno (TM) 610, Mesa 25.0.7 (after installing mesa-vulkan-drivers)
firmware: qcom/sm6125/a610_zap.mbn + qcom/a630_sqe.fw
```

There is no GMU on Adreno 610, so devfreq is the intended design; `simple_ondemand` is what `msm`
expects and needs no change. At idle the device is `suspended` and spends most of its time at
320 MHz.

**Install Turnip** if any Vulkan software is used (emulators, vkmark, DXVK):

```sh
apt-get install -y mesa-vulkan-drivers vulkan-tools
vulkaninfo --summary | grep -i turnip    # Turnip Adreno (TM) 610
```

It only affects Vulkan. KWin composites with GL ES, and browsers use GL, so it does nothing for the
desktop or WebGL.

## What is genuinely missing

- **Hardware video decode/encode (`Goal 7 + Priority 3 verified across coldplug reboot`):** [`0085-...patch`](../kernel/patches/7.2.11/0085-media-qcom-venus-enable-SM6125-AR50-and-DT-node.patch) adds `sm6125_res` (`VPU_VERSION_AR50`, `HFI_VERSION_4XX`, `qcom/sm6125/venus.mdt`) and `video-codec@5a00000`, and [`0086-...patch`](../kernel/patches/7.2.11/0086-media-qcom-venus-fix-encoder-capture-buffer-size.patch) fixes compressed encoder capture buffer sizing in `helpers.c`/`venc.c` (`bufreq.size` clamp, eliminating `venc_FillThisBuffer(9799): allocLen 708608 < 942080` at `1280x720`). Verified on `7.2.11-nf` (`/dev/video0` enc + `/dev/video1` dec, `0` kernel/SMMU faults): `1080p30` H.264 (`52.49 fps` decode via `ffmpeg`, `1.411 s` / `47.95 dB` PSNR HW encode via GStreamer), `720p30` H.264/HEVC(raw + `.mp4`)/VP8/VP9 bit-exact GStreamer decode (`PSNR=inf` / `SSIM=1.000000`), and `720p30` H.264 (`46.97 dB`) + HEVC (`46.04 dB`) HW encode via GStreamer `1.26.2` (`gstreamer1.0-tools` + `gstreamer1.0-plugins-bad`), confirming the Debian `ffmpeg 7.1.5` `720p`/`1080p` `h264_v4l2m2m` encode `SIGSEGV` (`rc=139`, even with `-pix_fmt nv12`) is purely userspace; see [benchmarks/INTERCONNECT-AND-VENUS.md](benchmarks/INTERCONNECT-AND-VENUS.md).
- **Camera (CAMSS).** No upstream support for this part.
- **Interconnect / DDR bandwidth votes (`Goal 6 provider-first bring-up verified 2026-11-27`):** `0084-...patch` adds a minimal provider-first `qnoc-sm6125.ko` (`bimc`, `cnoc`, `snoc`, `mmrt-virt`, `mmnrt-virt`, zero unverified QoS MMIO writes, `ignore_enxio=true`) plus `videocc@5b00000` (`qcom,qcs615-videocc`). Verified across reboot on `7.2.11-nf`: `qnoc_sm6125` and `videocc_qcs615` load cleanly, `/sys/kernel/debug/interconnect/interconnect_summary` exposes all 18 nodes across all 5 buses, and `venus_gdsc`/`vcodec0_gdsc` plus `video_cc_*` clocks register with zero RPM errors. Consumer `interconnects` links can now attach safely.

## Qualcomm's own Linux is not usable here

The QRB4210 (IoT sibling of SM6115) board support package is a downstream 4.19-era kernel whose GPU
driver is `kgsl`, not DRM. The closed Adreno GL/Vulkan libraries talk to `kgsl` directly, so adopting
them means replacing the kernel GPU driver, which breaks the display stack. Newer "Qualcomm Linux"
releases target QCS6490 and newer rather than QRB4210. Firmware from another board will not
authenticate on a Retroid; the blobs used here come from this device's own Android partitions.

## Do not bother

- Swapping `schedutil` or `simple_ondemand` for something else.
- VA-API/VDPAU, or chasing Venus without an upstream port.
- A kernel upgrade for CPU or GPU performance: capability there comes from Mesa, and desktop
  performance from the compositor's GL path.

## Goal 5: Mesa 25.0.7 Adreno 610 Register Backport (`/opt/mesa-a610`, Promoted System-Wide)

Stock Debian 13 `Mesa 25.0.7-2+deb13u1` groups `GPUId(610)` under the generic A605 `a6xx_gen1_low` table (`highest_bank_bit = 13`, `has_8bpp_ubwc = True` from `a6xx_base`, `prim_alloc_threshold = 0x7`, and stock A605 magic registers).

1. **Backport Analysis & Fix ([`patches/mesa/0001-freedreno-a610-registers-25.0.7.patch`](../patches/mesa/0001-freedreno-a610-registers-25.0.7.patch)):**
   - Inspected `Mesa 25.0.7` (`src/freedreno/common/freedreno_devices.py`, `freedreno_dev_info.h`, `a6xx/fd6_emit.cc`, `vulkan/tu_cmd_buffer.cc`, `registers/adreno/a6xx.xml`): `has_8bpp_ubwc`, `prim_alloc_threshold`, `magic_raw[64]`, and register `0xa600` (`VFD_UNKNOWN_A600`, renamed to `VFD_DBG_ECO_CNTL` in 26.x) already exist in `25.0.7`.
   - Separated `GPUId(610)` with `highest_bank_bit = 14`, `ubwc_swizzle = 0x7`, `macrotile_mode = 0`, `A6XXProps(prim_alloc_threshold = 0x3, has_8bpp_ubwc = False)`, and the full 33-entry `a610_raw_magic_regs` context-init sequence from the stock Android 14 blob. Because `Mesa 25.0.7` emits `magic.*` after `magic_raw[]`, `magic_regs` for `GPUId(610)` also sets `TPL1_DBG_ECO_CNTL = 0x00008000`, `SP_CHICKEN_BITS = 0x00000400`, and `UCHE_UNKNOWN_0E12 = 0x10000001`.
2. **Reproducible Cross-Build & System-Wide GLVND Integration ([`toolkit/cross/build-mesa-a610.sh`](../toolkit/cross/build-mesa-a610.sh)):**
   - Cross-compiled `freedreno` (Gallium + Turnip, `--wrap-mode=nodownload -Dplatforms=x11,wayland -Dglx=dri -Dglvnd=enabled`) against the Debian trixie arm64 sysroot (`libglvnd-dev`, X11/XCB dev libs, `libxml2-dev`, `libarchive-dev`; zero stray subproject `libxml2`/`libarchive` bundled) into `/opt/mesa-a610`.
   - Activated system-wide via [`out/device-config/etc-ld-so-conf-d/00-mesa-a610.conf`](../out/device-config/etc-ld-so-conf-d/00-mesa-a610.conf), [`out/device-config/glvnd/10_mesa_a610.json`](../out/device-config/glvnd/10_mesa_a610.json), [`out/device-config/vulkan/10_freedreno_a610.json`](../out/device-config/vulkan/10_freedreno_a610.json), and `dpkg-divert` on stock `50_mesa.json` / `freedreno_icd.json`.
3. **Post-Reboot Verification on Duo (`7.2.11-nf`, Zero Custom Env Vars):**
   - Both `kwin_wayland` and `Xwayland` natively map `/opt/mesa-a610/lib/aarch64-linux-gnu/{gbm/dri_gbm.so, libEGL_mesa.so.0.0.0, libgallium-25.0.7.so, libgbm.so.1.0.0}` after cold reboot (`0` failed systemd units, `0` GPU/SMMU faults in `dmesg`).
   - Native `eglinfo -B` reports `FD610` (`OpenGL 4.6` / `OpenGL ES 3.2 Mesa 25.0.7`), native `vulkaninfo --summary` reports `Turnip Adreno (TM) 610` (`Mesa 25.0.7`, API `1.0.305`), and native `vkcube --wsi wayland --c 300` runs at `40.58–41.67 fps` cleanly. See [benchmarks/MESA-A610.md](benchmarks/MESA-A610.md) for paired A/B results and the one-step rollback commands.
