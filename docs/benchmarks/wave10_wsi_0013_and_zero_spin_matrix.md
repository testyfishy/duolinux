# Wave 10 — WSI `0013` 5-Buffer Direct Scanout, Zero-Spin MangoHud Pacing & Full-Stack Re-Baseline (`2026-12-23..24`)

All measurements below were captured live on the **Retroid Pocket Duo Lite (`10.55.0.1`, Qualcomm SM6125 · 4× Cortex-A53 + 4× Cortex-A73 @ 2016 MHz · Adreno 610 @ 950 MHz · 5.3 GiB RAM)** with **both displays ON (`DSI-1` `1080×1920@59.812 Hz` + `DP-1` `1280×960@59.812 Hz`)**, **zero manual overrides**, and **`DMESG_CLEAN` (`0` GPU/SMMU/ADSP faults, `0` PipeWire xruns, `23/23` health gate PASS, `5/5` live Steam Cloud & Gamepad probes PASS)**.

## What Changed in Wave 10 (`9b28188`, `8dfb2f9`)

1. **Mesa `26.3.2-w9-pgo + 0013` ([`0013-wsi-wayland-direct-scanout-5buf-and-present-mode-override-26.3.2.patch`](../../patches/mesa/0013-wsi-wayland-direct-scanout-5buf-and-present-mode-override-26.3.2.patch)):**
   - Root-caused post-`physics` 60 Hz direct-scanout starvation via `/proc/<pid>/task/*/stack`: `dxvk-queue`/`dxvk-submit` stalled in `drm_syncobj_timeline_wait_ioctl` because `DXVK maxFrameLatency=3` + 1 active CRTC scanout + 1 KWin pending flip = **5 buffers > 4**.
   - Sized `chain->images[]` allocation to `>= 5` and bumped pre-rotated `MAILBOX`/`IMMEDIATE` direct-scanout swapchains to `>= 5` images (`FIFO` stays `>= 3`), enforced `override_present_mode` in `wsi_wl_swapchain_set_present_mode()`, and resolved `wsi_swapchain_get_present_mode()` prior to `fifo_manager` image-count bumping.
   - Rebuilt with Wave 9 Clang-21 IR PGO + ThinLTO (`libvulkan_freedreno.so`).
2. **Global Zero-Spin MangoHud Frame Cap (`duosteam-run`, `hardware_compat_ledger.json`):**
   - Promoted legacy ledger `dxvkFrameRate` spin-caps onto MangoHud's implicit Vulkan layer (`MANGOHUD=1, no_display, fps_limit=N, fps_limit_method=late`, migrated AppID `787480` *Phoenix Wright*).
   - Live 60-cap A/B on `3DMark GT2`: `DXVK_FRAME_RATE=60` = `79.3%` total CPU / `23.67%` `dxvk-frame` spin vs. MangoHud implicit 60-cap = **`56.0%` total CPU (`-29.4%`) / `0.00%` `dxvk-frame` spin**.
3. **Post-Game RealSteam Idle Containment & Non-RealSteam Auto-Shutdown (`duosteam-real-ctl`, `duosteam-run`):**
   - Fixed uncaught `subprocess.TimeoutExpired` in `cmd_shutdown`, added `idle_tight=True` on `game-exit` (`cpu0 SCHED_IDLE uclamp_max=64` + paused helpers), and auto-shuts down idle `steam.exe` when launching non-RealSteam titles (**`5.7 W · 70°C · 7,236 RPM` → `3.0 W · 53°C · 0 RPM`**).
4. **System X-Ray & Fixed-Function Silicon Hygiene:**
   - Guarded `duo-zram-recomp.service` to skip background `zstd` recompression whenever Game Mode is active (`/run/duo-gamemode/refcount > 0`).
   - Unified microSD `mmcblk0` I/O tuning with eMMC `mmcblk1` (`scheduler=none`, `read_ahead_kb=256`, `iostats=0`) in `60-duo-perf.rules`.

---

## Matched Wave 10 Scorecard — Balanced (`PWM ≤ 80`) vs. Max Performance (`2016/950 MHz`)

| Workload / Title | Target | Balanced (`PWM ≤ 80`) | **Max Performance (Unlocked Fan)** | Key Wave 10 Takeaway |
|---|---:|---|---|---|
| **`3DMark Ice Storm` Overall** (`720p` DX11) | Uncap | **`19,404` ★ ALL-TIME SM6125 WORLD RECORD** *(**Gfx `21,873` ★** · `GT1 90.94` · `GT2 99.66` / pk **`101.10 ★`** · **Phys `13,910` ★** `44.16 FPS` · `PWM 31%` · `62°C` · `3.5 W` USB)* | **`18,883–19,204`** *(**Gfx `21,116–21,631`** · `GT1 90.05` · `GT2 93.64–98.50` · `Phys 13,782–13,790` · `PWM 45–47%` · `61–62°C`)* | **Shatters `19,400` Overall & `21,800` Gfx (`+121.6%` vs `M0` `8,755` · `+792` over W8–9 Max!)** |
| **Steam** — *Hatsune Miku: Project DIVA Mega Mix+* (`1761390`, `Locked`) | `30` | **`30.02 / 29.88` 1%L** (`0.15 ms SD`, `PWM 14%`; 35s chorus `29.98 / 28.07`) | **`30.01 / 29.95` 1%L** (`0.14 ms SD`, `PWM 24%`; 35s chorus `29.97 / 28.00`) | 🟢 **Rock-solid `30 FPS` lock (`0.14–0.15 ms` SD)** |
| **Steam** — *FINAL FANTASY VI Pixel Remaster* (`1173820`, Narshe `540p`) | `60` | **`58.67 avg / 59.75 med` ★** (`50.5%` GPU, `PWM 12%`, `61°C`) | **`58.86 avg / 59.61 med / 34.17` 1%L ★** (`29.27 ms p99`, `2.40 ms SD`, `PWM 24%`, `64°C`) | **`+4.45 FPS` vs Wave 5 Balanced (`54.22 → 58.67`), near-60 median!** |
| **Steam** — *Brotato* (`1942280`, Tier 1 Godot 3 GLES2) | `60` | **`61.01 avg / 60.12 med / 59.32` 1%L** (`0.74 ms SD`, `PWM 10%`, `62°C`, `AR30`) | **`60.19 avg / 59.97 med / 58.59` 1%L** (`0.40 ms SD`, `PWM 26%`, `64°C`, `AR30`) | 🟢 Locked 60 (`AR30` EGL baseline before Wave 11 pre-rotate) |
| **Steam** — *CrossCode* (`368340`, Tier 1 NW.js GLES) | `60` | **`59.86–59.88`** (`16.70 ms`, `PWM 18%`, `69°C`, `AR30`) | **`59.86–59.88`** (`16.70 ms`, `PWM 41%`, `AR30`) | 🟢 Locked 60 (`AR30` EGL baseline before Wave 11 pre-rotate) |
| **Steam** — *Slay the Spire* (`646570`, Tier 1 OpenJDK 21 GL) | `60` | **`60.05 med`** (`PWM 17%`, `59°C`, `AR30`) | **`65.24 avg / 60.21 med / 55.69` 1%L** (`PWM 30%`, `62°C`, `AR30`) | 🟢 Locked 60 (`AR30` EGL baseline before Wave 11 pre-rotate) |
| **Port** — *NFS: Underground 2* (`rom 990`, `--cap30` / `--cap60`) | `30`/`60` | `--cap30` **`29.9`** (`NFSU2 21.4%`, `KWin 18.0%`, `PWM 12%`, `63°C`) · `--cap60` **`51.1` ★** (`NFSU2 33.4%`, `KWin 28.4%`, **`0 RPM`**, `61°C`) | `--cap30` **`30.0`** (`NFSU2 19.5%`, `KWin 15.6%`, `PWM 19%`, `61°C`) · `--cap60` **`53.6` ★** (`NFSU2 34.7%`, `KWin 29.4%`, `PWM 20%`, `59°C`) | **`+2.4–9.6 FPS` cap60 vs Wave 5**; exposes **`15.6–29.4%` KWin EGL rotation tax** targeted in Wave 11! |
| **Wii** — `Dolphin 2609-374` (*FE: Radiant Dawn* `1×` QSEED3+RCAS) | `60` | **`59.82 avg / 59.83 med / 56.00` 1%L ★** (`p99 17.86 ms`, `SD 0.42 ms`, `15.6%` GPU, **`0 RPM`**, `XR24` UBWC) | **`59.79 avg / 59.82 med / 54.58` 1%L** (`p99 18.32 ms`, `SD 0.55 ms`, `15.6%` GPU, `PWM 24%`, `XR24` UBWC) | 🟢 **Locked 60 @ `0 RPM` Balanced (`1%L +9.6 FPS` vs Wave 5!)** |
| **GameCube** — `Dolphin 2609-374` (*The Wind Waker*) | `30` | **`29.90 avg / 29.19` 1%L ★** (`0.33 ms SD`, `35.7%` GPU, `PWM 15%`) | **`29.93 avg / 29.12` 1%L ★** (`0.37 ms SD`, `32.3%` GPU, `PWM 25%`) | 🟢 **Locked 30 (`0.33 ms` SD, `PWM 15%` Balanced)** |
| **3DS Dual-Screen** — `Azahar 219d743+09` (*RE: Revelations* `2×` HD) | `30`/`60` | **`60.14 avg / 59.73 med` ★** (`14.2%` GPU, `PWM 10%`, `59°C`) | **`80.83 avg / 54.87` 1%L ★** (`16.9%` GPU, `PWM 16%`, `63°C`) | **FP16 PICA200 TEV (`09`) + `0013` direct scanout (`14–17%` GPU!)** |
| **PSP `4×`** — `PPSSPP v2.0.1` (*Project Diva Extend*) | `30` | **`29.90 avg / 29.91 med / 29.01` 1%L ★** (`p99 34.48 ms`, `SD 0.62 ms`, `24.3%` GPU, `PWM 10%`, `59°C`) | **`29.90 avg / 29.91 med / 29.26` 1%L ★** (`p99 34.18 ms`, `SD 0.54 ms`, `21.6%` GPU, `PWM 15%`, `62°C`) | 🟢 **Locked 30 @ `4×` HD (`PWM 10%` Balanced)** |
| **PS1 `4×`** — `RetroArch 1.22.2` SwanStation (*Vagrant Story*) | `60` | **`59.96 avg`** (`34.2%` GPU, `0.00%` KWin, `XB24` UBWC, `PWM 10%`, `58°C`) | **`59.87 avg / 59.87 med / 59.86` 1%L ★** (`p99 16.71 ms`, **`SD 0.00 ms ★`**, `31.3%` GPU, `0.00%` KWin, `PWM 16%`) | 🟢 **Bit-locked `59.87` (`0.00 ms` SD, `0.00%` KWin GPU)** |

## Fixed-Function Hardware Audit & Next Wave Target (Wave 11)

- **Already Maximized on SM6125:** MSM DPU `UBWC` (`mod=0x500000000000001`) on both `DSI-1` & `DP-1`, Vulkan `0004`+`0013` `A6XX_2D` pre-rotate + `QSEED3` direct scanout (`0.00%` KWin GPU), Adreno `LRZ`/`GMEM`/`sam.f16`/`FP16` 2× ALU (`99.5%` FP32 / `95.0%` FP16 `vkpeak`), Qualcomm Venus `/dev/video0..1` (`DuoFin`/`DuoTube`), Q6DSP unity + PipeWire `0.0 µs` idle, Kernel `7.3.9` (`PREEMPT`, `NTSYNC`, `MGLRU`, `nospectre_v2`).
- **#1 Remaining Fixed-Function Gap:** Wayland EGL/GLES apps (`NFSU2`, `Brotato`, `CrossCode`, `Slay the Spire`) still composite via KWin (`AR30`), costing up to **`15.6–29.4%` GPU** on 60 FPS animated scenes. Wave 11 ports Adreno `A6XX_2D` pre-rotate direct scanout into Mesa's EGL/Gallium `platform_wayland.c` + `fd6_blitter.cc` and audits FEX-2612 Wine FOZ persistent disk cache & Venus V4L2 Wine video decode.
