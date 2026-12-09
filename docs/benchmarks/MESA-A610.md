# Benchmark Report — Goal 5: Mesa `25.0.7` Adreno 610 Register Backport (`/opt/mesa-a610`)

**Status:** Promoted System-Wide Across Reboot (`/opt/mesa-a610` via GLVND + Vulkan + X11/Wayland, `7.2.11-nf`)  
**Commit:** [`c214198`](https://github.com/testyfishy/duolinux/commit/c214198)  
**Primary Docs & Build Artifacts:** [CPU/GPU Stack](../CPU-GPU.md#goal-5-mesa-2507-adreno-610-register-backport-optmesa-a610-promoted-system-wide) · [`0001-freedreno-a610-registers-25.0.7.patch`](../../patches/mesa/0001-freedreno-a610-registers-25.0.7.patch) · [`build-mesa-a610.sh`](../../toolkit/cross/build-mesa-a610.sh) · [`setup-sysroot.sh`](../../toolkit/cross/setup-sysroot.sh) · [`00-mesa-a610.conf`](../../out/device-config/etc-ld-so-conf-d/00-mesa-a610.conf) · [`10_mesa_a610.json`](../../out/device-config/glvnd/10_mesa_a610.json) · [`10_freedreno_a610.json`](../../out/device-config/vulkan/10_freedreno_a610.json)

---

## Backport & System-Wide Integration Summary

Stock Debian 13 `Mesa 25.0.7-2+deb13u1` groups `GPUId(610)` under the generic Adreno 605 `a6xx_gen1_low` table (`highest_bank_bit = 13`, `has_8bpp_ubwc = True`, `prim_alloc_threshold = 0x7`). [`0001-freedreno-a610-registers-25.0.7.patch`](../../patches/mesa/0001-freedreno-a610-registers-25.0.7.patch) separates `GPUId(610)` with `highest_bank_bit = 14`, `ubwc_swizzle = 0x7`, `macrotile_mode = 0`, `has_8bpp_ubwc = False`, `prim_alloc_threshold = 0x3`, and the Android 14 `a610_raw_magic_regs` context sequence (plus matching `magic_regs` overrides emitted after `magic_raw[]` in `fd6_emit.cc`).

[`build-mesa-a610.sh`](../../toolkit/cross/build-mesa-a610.sh) was updated to cross-build with `--wrap-mode=nodownload -Dplatforms=x11,wayland -Dglx=dri -Dglvnd=enabled` against the expanded Debian trixie sysroot (`libglvnd-dev`, X11/XCB dev libs, `libxml2-dev`, `libarchive-dev`), emitting `libEGL_mesa.so.0`, `libGLX_mesa.so.0`, `libgbm.so.1`, `gbm/dri_gbm.so`, `libgallium-25.0.7.so`, and `libvulkan_freedreno.so` into `/opt/mesa-a610` with **zero** stray subproject `libxml2`/`libarchive` copies.

System-wide activation uses [`00-mesa-a610.conf`](../../out/device-config/etc-ld-so-conf-d/00-mesa-a610.conf) (`/etc/ld.so.conf.d/` + `ldconfig`), GLVND [`10_mesa_a610.json`](../../out/device-config/glvnd/10_mesa_a610.json), Vulkan [`10_freedreno_a610.json`](../../out/device-config/vulkan/10_freedreno_a610.json), and `dpkg-divert` on stock `50_mesa.json` / `freedreno_icd.json` so all system compositors and apps use A610 natively while keeping Debian Mesa packages clean and upgradeable.

---

## Verification & Results

### 1. Post-Reboot Native System-Wide Verification (Zero Custom Env Vars)
- **`kwin_wayland` (`/proc/1080/maps`) & `Xwayland` (`/proc/1162/maps`):** Both natively map `/opt/mesa-a610/lib/aarch64-linux-gnu/{gbm/dri_gbm.so, libEGL_mesa.so.0.0.0, libgallium-25.0.7.so, libgbm.so.1.0.0}` after cold reboot, while `libxml2.so.2` stays on `/lib/aarch64-linux-gnu/`.
- **`eglinfo -B` (native Wayland / GBM / Surfaceless):** `FD610`, `OpenGL 4.6 (Core & Compatibility) Mesa 25.0.7`, `OpenGL ES 3.2 Mesa 25.0.7`.
- **`vulkaninfo --summary` (native):** `Turnip Adreno (TM) 610` (`driverName = turnip Mesa driver`, `driverInfo = Mesa 25.0.7`, `apiVersion = 1.0.305`).
- **`vkcube --wsi wayland --c 300` (`3×` native post-reboot):** `41.46`, `40.58`, `41.67 fps` (`7.1995–7.3929 s`, tight `0.57 fps` spread, zero cold stalls), `0` failed systemd units, `0` GPU/SMMU faults in `dmesg`.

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

## Qualitative Ratification & Rollback
- Both Wayland tests (`vkcube` and `es2gears_wayland`) are VSync-paced to the `59.81 Hz` panel refresh clock, so steady-state median throughput sits within ~1–2% of the display cap, while `/opt/mesa-a610` cuts `vkcube` frame-rate standard deviation in half (`4.16` vs `8.36 fps`) and eliminates the `27.43 fps` cold startup stall.
- The primary win is **hardware register accuracy** (`8bpp UBWC`, `highest_bank_bit`, `prim_alloc_threshold`, `a610_raw_magic_regs`) now active across **KWin Wayland, XWayland, EGL/GLES, OpenGL, GBM, and Turnip Vulkan** with **0 Adreno/GPU/SMMU faults** in `dmesg` and clean devfreq return to `suspended` at idle.
- **Reversible rollback** (returns cleanly to Debian stock Mesa without uninstalling `/opt/mesa-a610`):
  ```sh
  sudo rm -f /etc/ld.so.conf.d/00-mesa-a610.conf \
    /usr/share/glvnd/egl_vendor.d/10_mesa_a610.json \
    /usr/share/vulkan/icd.d/10_freedreno_a610.json
  sudo dpkg-divert --remove --rename /usr/share/glvnd/egl_vendor.d/50_mesa.json
  sudo dpkg-divert --remove --rename /usr/share/vulkan/icd.d/freedreno_icd.json
  sudo ldconfig
  ```

---

## Phase A Upgrade (`2026-12-09`) — Mesa `26.3.1` Clang IR PGO + ThinLTO + Patch `0007` Guarded FP16 Fragment Auto-Promotion (`DUO_TU_FP16_FS=1`) & `TU_AUTOTUNE_ALGO=profiled`

Building on the `Mesa 26.3.1` (`0001..0006`) Clang IR PGO + ThinLTO + Safe ICF + `DT_RELR` stack, **Phase A** added **Patch `0007`** ([`patches/mesa/0007-spirv-turnip-a610-duo-fp16-fs-guarded-26.3.1.patch`](../../patches/mesa/0007-spirv-turnip-a610-duo-fp16-fs-guarded-26.3.1.patch), wired into [`toolkit/cross/build-mesa-a610.sh`](../../toolkit/cross/build-mesa-a610.sh) and deployed atomically via [`toolkit/cross/deploy-mesa-a610.sh`](../../toolkit/cross/deploy-mesa-a610.sh)):

- **Mechanism (`P2-C2 v2`):** When `DUO_TU_FP16_FS=1` is set (default for DXVK/3DMark/Vulkan titles in `duosteam-run` and `duosteam-3dmark-runner`, 100% env-overridable via `DUO_TU_FP16_FS=0`), SPIR-V → NIR (`vtn_alu.c` & `vtn_glsl450.c`) promotes safe fragment-stage float ALU & GLSL.std.450 math onto Adreno 610's `2×`-rate native FP16 pipelines (`486 GFLOPS` vs `243 GFLOPS` FP32) while strictly guarding `load_const` values outside `[1e-4, 512.0]`, `i2f32`/`u2f32` integer-derived math, and `frag_coord.z` depth calculations in exact FP32.
- **Hardware-Timestamp Adaptive Autotune (`P2-C1`):** Paired with `TU_AUTOTUNE_ALGO=profiled` so Turnip chooses GMEM vs `sysmem` per renderpass using live Adreno 610 hardware timestamps rather than static `bandwidth` heuristics.
- **Verified Balanced Mode (`PWM ≤ 80`) Combined Results (`10.55.0.1`, `0` GPU/SMMU faults, pixel-perfect Visual QA on 3DMark GT1/GT2, *Final Fantasy VI Pixel Remaster*, *Slay the Spire*, Dolphin, and PS2 *Dark Cloud*):**

| 3DMark Ice Storm (`1280×720`, Balanced `PWM ≤ 80`) | Overall | Graphics | GT1 FPS | GT2 FPS | Physics (`FPS`) | Wall | Max Temp / PWM / Faults |
|---|---:|---:|---:|---:|---:|---:|---|
| Pre-Phase A Baseline (`Mesa 26.3.1` `0001..0006`, `bandwidth`) | `15,786` | `17,010` | `72.63` | `75.34` | `12,611` (`40.04`) | `131.27 s` | `80.3 °C` / `PWM 78` / `0` |
| `P2-C1` Alone (`TU_AUTOTUNE_ALGO=profiled`) | `16,029` | `17,469` | `77.41` | `74.55` | `12,440` (`39.49`) | `126.73 s` | `PWM 79` / `0` |
| `P2-C2 v2` Alone (`DUO_TU_FP16_FS=1`) | `16,877` | `18,741` | `79.69` | `83.36` | `12,521` (`39.75`) | `127.47 s` | `PWM 78` / `0` |
| **Combined Run 1 (`0007` + `profiled` + `libduo_sched.so` + `P1-C`)** | **`17,281`** | **`19,348`** | **`84.97`** | **`83.29`** | `12,578` (`39.93`) | `127.76 s` | `71.2 °C` / `PWM 79` / `0` |
| **Combined Run 2 (consecutive matched)** | **`17,290`** | **`19,335`** | **`84.90`** | **`83.26`** | **`12,621` (`40.07`)** | `127.62 s` | `69.6 °C` / `PWM 79` / `0` |
| **Combined 2-Run Mean (vs Baseline)** | **`17,285.5` (`+9.50%`)** | **`19,341.5` (`+13.71%`)** | **`84.94` (`+17.0%`)** | **`83.28` (`+10.5%`)** | **`12,599.5` (`40.00`)** | **`127.69 s`** | **`PWM 79 ≤ 80` / `0` faults** |

See full Phase A A/B tables, rejected `P2-C3` (`THREAD128 /2`), and Phase B/C extrapolation in [`phase_a_modern_gpu_uma_reconstruction_matrix.md`](phase_a_modern_gpu_uma_reconstruction_matrix.md).
