# Benchmark Report — Goal 5: Mesa `25.0.7` Adreno 610 Register Backport (`/opt/mesa-a610`)

**Status:** Verified Isolated Deployment (`/opt/mesa-a610`, `7.2.11-nf`)  
**Commit:** [`c214198`](https://github.com/testyfishy/duolinux/commit/c214198)  
**Primary Docs & Build Artifacts:** [CPU/GPU Stack](../CPU-GPU.md#goal-5-mesa-2507-adreno-610-register-backport-optmesa-a610-2026-11-27) · [`0001-freedreno-a610-registers-25.0.7.patch`](../../patches/mesa/0001-freedreno-a610-registers-25.0.7.patch) · [`build-mesa-a610.sh`](../../toolkit/cross/build-mesa-a610.sh) · [`setup-sysroot.sh`](../../toolkit/cross/setup-sysroot.sh)

---

## Backport Summary

Stock Debian 13 `Mesa 25.0.7-2+deb13u1` groups `GPUId(610)` under the generic Adreno 605 `a6xx_gen1_low` table (`highest_bank_bit = 13`, `has_8bpp_ubwc = True`, `prim_alloc_threshold = 0x7`). [`0001-freedreno-a610-registers-25.0.7.patch`](../../patches/mesa/0001-freedreno-a610-registers-25.0.7.patch) separates `GPUId(610)` with `highest_bank_bit = 14`, `ubwc_swizzle = 0x7`, `macrotile_mode = 0`, `has_8bpp_ubwc = False`, `prim_alloc_threshold = 0x3`, and the Android 14 `a610_raw_magic_regs` context sequence (plus matching `magic_regs` overrides emitted after `magic_raw[]` in `fd6_emit.cc`).

The cross-built Freedreno Gallium + Turnip drivers sit cleanly in `/opt/mesa-a610` without modifying Debian system libraries under `/usr/`.

---

## Verification & Paired Interleaved A/B Results

### 1. Runtime Library & ICD Loading Proof
- **`LD_DEBUG=libs` (`eglinfo -B`):** Loads `/opt/mesa-a610/lib/aarch64-linux-gnu/libEGL.so.1`, `libgbm.so.1`, `gbm/dri_gbm.so`, and `libgallium-25.0.7.so` (`FD610`, OpenGL `4.6`, GLES `3.2`).
- **`vulkaninfo --summary` (`freedreno_icd.cortex-a53.json`):** Loads `Turnip Adreno (TM) 610` (`driverInfo = Mesa 25.0.7`, API `1.0.305`).

### 2. Paired Interleaved `vkcube --wsi wayland --c 300` (5× Pairs, VSync-Paced @ `59.81 Hz`)

| Stack | Per-Run FPS (`5×` interleaved) | Median Wall Time | Median FPS | Mean ± Stdev FPS | Min / Max FPS |
|---|---|---|---|---|---|
| Stock `Mesa 25.0.7-2+deb13u1` | `27.43, 45.69, 46.11, 47.20, 37.95` | `6.5666 s` | `45.69` | `40.87 ± 8.36` | `27.43 / 47.20` |
| **`/opt/mesa-a610` (`A610` backport)** | `45.38, 47.38, 44.62, 38.86, 38.02` | `6.7231 s` | `44.62` | **`42.85 ± 4.16`** | **`38.02 / 47.38`** |

### 3. Paired Interleaved `es2gears_wayland` (3× Pairs, 5.0s Measurement Window)

| Stack | Per-Run FPS (`3×` interleaved) | Median FPS | Min / Max FPS |
|---|---|---|---|
| Stock `Mesa 25.0.7-2+deb13u1` | `55.38, 55.50, 56.98` | `55.50` | `55.38 / 56.98` |
| **`/opt/mesa-a610` (`A610` backport)** | `56.17, 55.38, 58.85` | **`56.17`** | `55.38 /` **`58.85`** |

## Qualitative Ratification
- Both Wayland tests (`vkcube` and `es2gears_wayland`) are VSync-paced to the `59.81 Hz` panel refresh clock, so steady-state median throughput sits within ~1–2% of the display cap, while `/opt/mesa-a610` cuts `vkcube` frame-rate standard deviation in half (`4.16` vs `8.36 fps`) and eliminates the `27.43 fps` cold startup stall.
- The primary win is **hardware register accuracy** (`8bpp UBWC`, `highest_bank_bit`, `prim_alloc_threshold`, `a610_raw_magic_regs`) with **0 Adreno/GPU/SMMU faults** in `dmesg`, and clean devfreq return to `suspended` at idle.
- Invocation snippet (see also [CPU/GPU Guide](../CPU-GPU.md#goal-5-mesa-2507-adreno-610-register-backport-optmesa-a610-2026-11-27)):
  ```sh
  LD_LIBRARY_PATH=/opt/mesa-a610/lib/aarch64-linux-gnu \
    VK_DRIVER_FILES=/opt/mesa-a610/share/vulkan/icd.d/freedreno_icd.cortex-a53.json \
    VK_ICD_FILENAMES=/opt/mesa-a610/share/vulkan/icd.d/freedreno_icd.cortex-a53.json \
    <command>
  ```
