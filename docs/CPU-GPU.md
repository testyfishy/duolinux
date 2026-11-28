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

- **Hardware video decode/encode (`Goal 7 verified across coldplug reboot 2026-11-27`):** `0085-...patch` adds `sm6125_res` (`VPU_VERSION_AR50`, `HFI_VERSION_4XX`, `qcom/sm6125/venus.mdt`, `cp_size=0x70800000`, `cp_nonpixel_start=0x1000000`, `cp_nonpixel_size=0x24800000`) to `drivers/media/platform/qcom/venus/core.c` and wires `venus: video-codec@5a00000` (`reg = <0x0 0x05a00000 0x0 0xf0000>`, `iommus = <&apps_smmu 0x840 0x20>`, `memory-region = <&venus_mem>`, `<&videocc>` clocks/GDSCs, single-cell `&mmnrt_virt`/`&bimc`/`&config_noc` interconnects, 5 OPPs `133.3M`–`410M`) in `sm6125.dtsi` and `sm6125-retroid-pocket-duo-lite.dts`. Verified coldplugged on `7.2.11-nf` (`venus_gdsc on`, `/dev/video0` decoder + `/dev/video1` encoder, 0 kernel/SMMU faults): `ffmpeg -c:v h264_v4l2m2m -num_capture_buffers 64` decodes 1080p30 High H.264 cleanly (90/90 frames at 61–71 fps) and completes a 640x480 H.264 hardware encode->remux->hardware decode round-trip at 10.4x (note: Debian `ffmpeg`'s `h264_v4l2m2m` encoder segfaulted in userspace on 1280x720, and container-wrapped HEVC/VP8/VP9 via `*_v4l2m2m` was not exercised with `mp4toannexb` BSF).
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

## Goal 5: Mesa 25.0.7 Adreno 610 Register Backport (`/opt/mesa-a610`, 2026-11-27)

Stock Debian 13 `Mesa 25.0.7-2+deb13u1` groups `GPUId(610)` under the generic A605 `a6xx_gen1_low` table (`highest_bank_bit = 13`, `has_8bpp_ubwc = True` from `a6xx_base`, `prim_alloc_threshold = 0x7`, and stock A605 magic registers).

1. **Backport Analysis & Fix ([`patches/mesa/0001-freedreno-a610-registers-25.0.7.patch`](../patches/mesa/0001-freedreno-a610-registers-25.0.7.patch)):**
   - Inspected `Mesa 25.0.7` (`src/freedreno/common/freedreno_devices.py`, `freedreno_dev_info.h`, `a6xx/fd6_emit.cc`, `vulkan/tu_cmd_buffer.cc`, `registers/adreno/a6xx.xml`): `has_8bpp_ubwc`, `prim_alloc_threshold`, `magic_raw[64]`, and register `0xa600` (`VFD_UNKNOWN_A600`, renamed to `VFD_DBG_ECO_CNTL` in 26.x) already exist in `25.0.7`.
   - Separated `GPUId(610)` with `highest_bank_bit = 14`, `ubwc_swizzle = 0x7`, `macrotile_mode = 0`, `A6XXProps(prim_alloc_threshold = 0x3, has_8bpp_ubwc = False)`, and the full 33-entry `a610_raw_magic_regs` context-init sequence from the stock Android 14 blob. Because `Mesa 25.0.7` emits `magic.*` after `magic_raw[]`, `magic_regs` for `GPUId(610)` also sets `TPL1_DBG_ECO_CNTL = 0x00008000`, `SP_CHICKEN_BITS = 0x00000400`, and `UCHE_UNKNOWN_0E12 = 0x10000001`.
2. **Reproducible Cross-Build & Isolated Deployment ([`toolkit/cross/build-mesa-a610.sh`](../toolkit/cross/build-mesa-a610.sh)):**
   - Cross-compiled `freedreno` (Gallium + Turnip, Wayland/EGL/GBM) against the Debian trixie arm64 sysroot (`-Dc_std=gnu17`, glibc `<= 2.41` verified cleanly) into `/opt/mesa-a610` on Duo without touching system `/usr/lib/aarch64-linux-gnu/` packages or KWin.
3. **Verification on Duo (`7.2.11-nf`):**
   - `LD_LIBRARY_PATH=/opt/mesa-a610/lib/aarch64-linux-gnu eglinfo -B` loads `/opt/mesa-a610/lib/aarch64-linux-gnu/{libEGL.so.1,libgallium-25.0.7.so,libgbm.so.1,gbm/dri_gbm.so}` and reports `FD610` (`OpenGL 4.6` / `OpenGL ES 3.2 Mesa 25.0.7`).
   - `VK_DRIVER_FILES=/opt/mesa-a610/share/vulkan/icd.d/freedreno_icd.cortex-a53.json` loads `/opt/mesa-a610/lib/aarch64-linux-gnu/libvulkan_freedreno.so` (`Turnip Adreno (TM) 610`, `driverInfo = Mesa 25.0.7`).
   - Paired interleaved Wayland benchmarks (`5×` `vkcube --wsi wayland --c 300`, `3×` `es2gears_wayland`): `vkcube` `42.85 ± 4.16` vs `40.87 ± 8.36 fps` mean (eliminating `27.43 fps` cold stall), `es2gears_wayland` `56.17` vs `55.50 fps` median (`58.85 fps` peak), and `0` GPU/SMMU faults in `dmesg` (see [benchmarks/MESA-A610.md](benchmarks/MESA-A610.md)).
   - To run any app against the isolated build:
     ```sh
     LD_LIBRARY_PATH=/opt/mesa-a610/lib/aarch64-linux-gnu \
       VK_DRIVER_FILES=/opt/mesa-a610/share/vulkan/icd.d/freedreno_icd.cortex-a53.json \
       VK_ICD_FILENAMES=/opt/mesa-a610/share/vulkan/icd.d/freedreno_icd.cortex-a53.json \
       <command>
     ```
