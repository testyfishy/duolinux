# Wave 11 — Global Mesa EGL/Gallium `A6XX_2D` Pre-Rotate Direct Scanout (`0014`) & Fixed-Function Audits (`2026-12-24`)

All measurements below were captured live on the **Retroid Pocket Duo Lite (`10.55.0.1`, Qualcomm SM6125 · Adreno 610 @ 950 MHz · Kernel `7.3.9` · Mesa `26.3.2-w9-pgo 0001..0014`)** with **both screens ON**, **deduplicated `drm-client-id` GPU accounting**, **Visual QA screenshot verification**, and **`DMESG_CLEAN` (`0` GPU/SMMU/ADSP faults, `0` audio xruns)**.

---

## Pillar 1 — SHIPPED WIN: Mesa `0014` EGL/Wayland `A6XX_2D` Pre-Rotate Direct Scanout

**Patch:** [`patches/mesa/0014-egl-wayland-a6xx-2d-prerotate-direct-scanout-26.3.2.patch`](../../patches/mesa/0014-egl-wayland-a6xx-2d-prerotate-direct-scanout-26.3.2.patch)  
**Deployed:** `/opt/mesa-a610/lib/aarch64-linux-gnu/{libEGL_mesa.so.0.0.0,libgallium-26.3.2.so}` (Wave 9 Clang-21 IR PGO + ThinLTO, pre-0014 `.bak-w10-pre0014` backups preserved)

### Engineering Summary
- Extends our Vulkan WSI `0004` `A6XX_2D` hardware pre-rotation to **Mesa EGL/Wayland + Gallium Freedreno (`a6xx`)** across 6 files (`p_state.h`, `fd6_blitter.cc`, `dri_interface.h`, `dri2.c`, `egl_dri2.h`, `platform_wayland.c`):
  1. Adds `uint8_t duo_rotate` to `pipe_blit_info` and `__BLIT_FLAG_DUO_ROTATE_{90,270}` in `dri2_blit_image()`, wired directly into Adreno's fixed-function `A6XX_2D` blitter (`fd6_blitter.cc` `ROTATE_90`/`ROTATE_270`).
  2. Fixes `fd6_blitter::can_do_blit()` to allow void alpha channels (`BGRX8888`/`RGBX8888`) on rotated blits so `BGRA8888 → BGRX8888` stays on the zero-shader `A6XX_2D` engine instead of falling back to 3D `u_blitter`.
  3. Probes rotated `wl_output`s (`DSI-1` `1080×1920`, `WL_OUTPUT_TRANSFORM_90`) on an isolated `wl_display_connect(NULL)` and activates automatically during Game Mode (`/run/duo-gamemode/refcount > 0`, killswitch `DUO_EGL_PREROTATE=0`, force `DUO_EGL_PREROTATE=1`; never touches desktop shells or `4:3` `DP-1` windows), allocating a 5-buffer transposed opaque UBWC (`XR24`/`XB24`) scanout ring with `wl_surface_set_buffer_transform`, opaque region, and refcounted RAII KWin NightLight inhibit.

### Paired Live A/B Results (`NFS: Underground 2` `--cap60` · Deduplicated `drm-client-id` GPU%)

| Condition | Profile | App GPU % | **KWin GPU %** | **Total GPU %** | DRM `plane[47]` | FPS (`wall ms/f`) | USB Power · RSS | Visual QA |
|---|---|---:|---:|---:|---|---:|---|---|
| **BEFORE** (`DUO_EGL_PREROTATE=0`) | Balanced | `11.31%` | **`7.20%`** | **`18.51%`** | `AR30` UBWC `1080×1920` (composited) | `50.2–51.6` (`19.36–19.93 ms`) | `3.7 W` · `184 MB` | Baseline |
| **AFTER (`0014` `auto`)** | Balanced | `13.67%` *(incl. `A6XX_2D`)* | **`0.49%` (`-93.2%`!)** | **`14.16%` (`-23.5%` rel!)** | **`XR24` UBWC `675×1200` `QSEED3` Direct Scanout!** | `50.8–51.7` (`19.33–19.67 ms`) | **`3.4 W` (`-0.3 W`) · `176 MB` (`-8 MB`)** | **100% Upright PASS** |
| **BEFORE** (`DUO_EGL_PREROTATE=0`) | Max Perf | `~11.3%` | `~7.2%` | `~18.5%` | `AR30` UBWC `1080×1920` (composited) | `53.6–54.2` (`18.44–18.67 ms`) | `179 MB` | Baseline |
| **AFTER (`0014` `auto`)** | Max Perf | `13.90%` *(incl. `A6XX_2D`)* | **`0.47%` (`-93.5%`!)** | **`14.37%` (`-22.3%` rel!)** | **`XR24` UBWC `675×1200` `QSEED3` Direct Scanout!** | **`53.7–54.8` ★ NEW PEAK** (`18.24–18.62 ms`) | `177 MB` · `PWM 20%` | **100% Upright PASS** |

- **Non-Wayland-EGL apps verified untouched (`DMESG_CLEAN`):** `Brotato` (`godot3-runner` XWayland/GLX) and `CrossCode` (NW.js Ozone direct `gbm_bo`) ran with zero regression and zero faults.

---

## Pillar 2 — HONEST REJECTION: FEX-2612 Wine FOZ Persistent JIT Disk Cache (`FEX_DISKCACHE=1`)

- **Discovery:** Upstream `FEX-2612` (`Core.cpp:116`) already invokes `DiskCache.Init(this)` on Wine ARM64EC/WOW64 and writes real `.foz` databases directly into `%LOCALAPPDATA%\fex-emu\DiskCache\` inside the Wine prefix (`RWCacheDB_2dbe7fc724b695e8.foz` = `50.7 MB` + `_idx.foz` = `6.3 MB` = `56.5 MB` for `FINAL FANTASY VI`).
- **Live A/B on `FINAL FANTASY VI Pixel Remaster` (`1173820`, Balanced):**
  - `FEX_DISKCACHE=0` (Default): First frame **`23.01 s`**, **`64.61 avg / 60.37 med / 23.54 1%L`** (`p99 42.48 ms`, `SD 6.89 ms`, `0 MB` disk).
  - `FEX_DISKCACHE=1` (Cold Write): Missed `22.5 s` window writing `56.5 MB`, `61.45 avg / 60.52 med`.
  - `FEX_DISKCACHE=1` (Warm Read): First frame `22.02 s` (`-0.98 s` / `-4.3%`), **but warm frametimes regressed heavily**: **`43.63 avg` (`-32.5%`!) / `8.70 1%L` (`-63.0%`!) / `p99 114.90 ms` / `SD 23.71 ms` (`3.4×` worse jitter!)** because `DiskCache.IsWritingDiskCache()` forces relocatable position-independent JIT codegen (`NeedRelocatableCode() == true`) and spawns background FOZ writer I/O.
- **Verdict:** **REJECTED as global default** (`FEX_DISKCACHE=0` retained; test `.foz` cleaned up).

---

## Pillar 3 — AUDITED & VERIFIED: Wine Venus V4L2 Decode & `sched_ext` (`scx_lavd`) Feasibility

1. **Wine `11.16` GStreamer/MF Qualcomm Venus V4L2 Decode — Already Active Out of the Box:**
   - `/usr/lib/wine/aarch64-unix/winegstreamer.so` links natively to system ARM64 `libgstreamer-1.0.so.0`.
   - `gst-inspect-1.0 video4linux2` exposes all 5 Qualcomm Venus AR50 hardware decoders (`v4l2h264dec`, `v4l2h265dec`, `v4l2mpeg2dec`, `v4l2vp8dec`, `v4l2vp9dec`) on `/dev/video0..1`, and **`v4l2h264dec` already holds `Rank = primary + 1 (257)` > `avdec_h264` (`256`)** — so Wine Media Foundation automatically prioritizes Venus fixed-function video decode over CPU `libavcodec` with zero extra shims.
2. **Kernel `7.3.9` `sched_ext` (`scx_lavd`) — Honestly Held:**
   - Lean `K1` `7.3.9-nf-va48-a73` deliberately omits `CONFIG_DEBUG_INFO_BTF` and `CONFIG_SCHED_CLASS_EXT` to keep `.text` inside Cortex-A73's 64 KB L1i cache (`2.19 s` kernel boot, `getpid 136.4 ns`, `EventFD 9.58 µs/hop`). Enabling BTF (`+4–6 MB` wired RAM) + BPF scheduler hooks + a userspace Rust daemon would trade guaranteed Lean `K1` latency/footprint wins against an already-optimal `EEVDF 1.5 ms` + `uclamp` + `libduo_sched.so` v3.0.1 stack (`0.14 ms` SD on *Hatsune Miku*, `0.00 ms` SD on PS1 `4×`).
