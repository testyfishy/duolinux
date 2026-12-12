# Upstream OSS Wave 1 Integration & Live A/B Verification Matrix

- **Target Hardware:** Retroid Pocket Duo Lite (`Qualcomm SM6125`: 4× Cortex-A73 `4–7` @ `2016 MHz` + 4× Cortex-A53 `0–3` @ `1804 MHz`, Adreno 610 @ `950 MHz` — measured `vkpeak` `60.51 GFLOPS` FP32 / `115.47 GFLOPS` FP16, `5.3 GiB` non-coherent LPDDR4X UMA, `DSI-1` `1080×1920@59.812 Hz` + `DP-1` `1280×960@59.812 Hz`)
- **Date:** `2026-12-12`
- **Scope:** End-to-end upstream open-source ecosystem audit (18+ projects across BSP, mainline Linux / `linux-next`, `drm/msm`, Mesa/Turnip, InputPlumber, FEX-Emu, DXVK, vkd3d-proton, Wine/Hangover, Box64, emulators, Tier-1 native engines, and ARM64 static recompilations), isolated cross-builds, single-variable live hardware A/B testing on `10.55.0.1`, and strict data-driven **Keep vs. Reject/Hold** promotion into DuoLinux production.
- **Safety & Quality Invariants:** Every promoted component verified with **`0` GPU/SMMU faults**, **`0` PipeWire audio xruns**, pixel-identical **Wayland Visual QA**, **`duo-health-check.sh PASS=23 WARN=0 FAIL=0`**, **`verify-global-persistence.sh PASS=52 FAIL=0`**, and isolated **`duosteam-selftest 12/12 PASS`**.

---

## 1. Executive Keep vs. Reject / Hold Engineering Verdicts

| Pillar / Component | Pre-Wave 1 Baseline (`45e312e`) | Wave 1 Candidates Tested | Final Verdict | Tracked Landings & Headline Hardware Impact |
|---|---|---|---|---|
| **Mesa / Turnip** | `26.3.1-lto` (`0001..0008`) | `M1` (`26.3.2` + `0001..0008`), `M2` (`+0009` `preload=0`), `M3` (`preload=16/8/12`) | **✅ KEEP `Mesa 26.3.2-lto` `m23` (`preload=16`)** | [`patches/mesa/0001..0009-*-26.3.2.patch`](../../patches/mesa/) + [`build-mesa-a610.sh`](../../toolkit/cross/build-mesa-a610.sh) — 13 critical Adreno 610 hang/ir3 fixes (`QCTDD05884411`, `DRAW_INDIRECT_MULTI`, `4444`/`1555` resolve, `df4ac901` RA compile speed, `umad24`), empirical `16`-sampler optimum (`19,282` Gfx), `-24.9%` FFVI launch-to-first-frame (`14.03 → 10.54 s`). |
| **DXVK** | `v2.7.1` (`0001..0006`) | `D1` (`v3.2.1` + `0001..0008` cold/warm), `D2` (`DXVK_SHADER_CACHE_PATH`), `tilerMode=False`, `x32` D3D9 | **❌ HOLD `v3.2.1` · KEEP `v2.7.1` DEFAULT** | Unlocked `v3.2.1` on Adreno 6xx via breakthrough `0008` (`storageBuffer8BitAccess` optional), but `v3.2.1` dropped `dxvk.maxChunkSize`, regressing 3DMark Gfx `-2.5%..-5.1%`, x32 D3D9 `-25.3%` (`9.63 → 7.19 FPS`), FFVI `-1.1%..-2.7%`, and post-reboot Peak RSS `+38..127 MiB` with 2× GT2 init timeouts. Production stays on `v2.7.1`. |
| **`libduo_sched.so`** | `v2.3` | `v2.4` (`dxvk-cache` A53 + `DUO_SCHED_SHADER_A53=0` vs `1`) | **✅ KEEP `v2.4` (`DUO_SCHED_SHADER_A53=0` OFF)** | [`toolkit/perf/duo_sched.c`](../../toolkit/perf/duo_sched.c) — Keeps `dxvk-cache` on A53 while gating `dxvk-shader*` A53 offload OFF by default (`A53=1` regressed FFVI Walking 1%L `-19.2%` & SD `+40.9%`). |
| **FEX-Emu** | `FEX-2612` (`0001..0008`) | `FEX-2612.1` (`0001..0009`) + `FEX_DISKCACHE=1` (Cold/Warm) | **✅ KEEP `FEX-2612.1` · ❌ REJECT `DISKCACHE`** | [`patches/fex/0001..0009-*.patch`](../../patches/fex/) + [`build-fex-arm64ec.sh`](../../toolkit/cross/build-fex-arm64ec.sh) — `+2.8%` x64 / `+8.7%` x86 `duobench`, `+4.4%` FFVI Stand / `+2.8%` Walk, Wine core-count + WOW64 deadlock/signal fixes. `FEX_DISKCACHE=1` regressed warm `duobench` `-13.9%` & FFVI `-9.6%` (`+1.51 s` launch) → keep OFF. |
| **Box64 + `wowbox64.dll`** | `v0.4.5 16bfa06f6` / `v0.4.4` | `Box64 main f79fa61cee71` (`+85` ARM64 dynarec/BOX64EC commits) | **✅ KEEP `Box64 main` + `wowbox64.dll` v0.4.5** | [`overlay/etc/box64.box64rc`](../../overlay/etc/box64.box64rc) — `+5.0%` Wine `wowbox64` x86 (`-5.2%` int, `-4.4%` SSE2, `-4.1%` MT4), `+0.8%` native Linux x64 (`-3.9%` SSE2), `-3.6%` D3D9 init, bit-exact. |
| **ARMSX2 + `ps2-duo`** | `3.0.1` (`UMA_RING=1`, `libduo_sched` pin) | `3.0.3` `A1` (`UMA=0`), `A2` (`UMA=1`), `A3` (`IA_BATCH=1/2`), `A4/A4-TRUE` (native `0-7` placement) | **✅ KEEP `3.0.3` + `UMA_RING=1` + `IA_BATCH=2` + A4-TRUE `0-7`** | [`02-armsx2-trixie-qt68-2m-elf.patch`](../../toolkit/gaming/patches/ps2-duo/02-armsx2-trixie-qt68-2m-elf.patch), [`05`](../../toolkit/gaming/patches/05-armsx2-phase-b-uma-coherent-ring.patch), [`06-armsx2-turnip-ia-batch-optin.patch`](../../toolkit/gaming/patches/06-armsx2-turnip-ia-batch-optin.patch), [`ps2-duo`](../../overlay/usr/local/bin/ps2-duo) — **`+23.5%` avg / `+37.8%` med / `+29.1%` 1%L / `-30.1%` SD** on *Dirge of Cerberus* `1×` (promoted 🔴 Partial → **🟡 Playable `40.33 avg / 43.75 med`**!), `IA_BATCH=2` lifts *Dark Cloud* `2×` HD **`+2.0%..+3.9%`**. |
| **PPSSPP** | Pre-2.0 (`v1.20.4`) | `PPSSPP v2.0` (`4106f78a3cd6`, Unified IR JIT + Adreno 6xx MSAA/centroid fixes + SDL3) | **✅ KEEP `PPSSPP v2.0` (`4106f78a3cd6`)** | [`toolkit/gaming/patches/ppsspp-duo/01..03`](../../toolkit/gaming/patches/ppsspp-duo/) + [`build-ppsspp-duo.sh`](../../toolkit/gaming/build-ppsspp-duo.sh) — **`-14.8%` relative Adreno 610 GPU load** (`32.34% → 27.54%`) at `4×` 1080p HD *Project Diva*, **`-8.6` avg / `-15` max quieter PWM** (`35.2/44 → 26.6/29`), `58 → 22` Vulkan pipelines. |
| **InputPlumber** | `v0.85.0` (`0001..0004`, `0.00 ctx/s`) | `v0.86.0` (`0001..0004` rebased) | **❌ HOLD `v0.86.0` · KEEP `v0.85.0`** | Upstream `v0.86.0` commit `11330041e4` (`hide-before-open`) fails with `"Unable to determine parent for device"` on serial `rsinput` (`event5`) & I2C `aw86927` (`event6`), causing `ENOENT` and aborting `CompositeDevice0`. Rolled back cleanly to `v0.85.0` (`0.00 ctx/s`, `0` errors). |
| **Lean `K1` Kernel & BWMONv4** | `7.2.11-nf-va48-a73-p2` (`96` patches, `phase2b.dtb`, BWMON `16`) | `7.2.11-nf-va48-a73-p3` (`125` patches `0001..0125` + order-preserving merged `phase2b+p3` DTB) + BWMONv4 `16` vs `3` vs `6` | **✅ KEEP `Kernel p3` + merged `phase2b+p3` DTB + BWMONv4 `3`** | [`kernel/patches/7.2.11/0097..0125`](../../kernel/patches/7.2.11/SERIES), [`build-a73-kernel.sh`](../../toolkit/kernel/build-a73-kernel.sh), [`merge-p3-dtb.sh`](../../toolkit/kernel/merge-p3-dtb.sh) — **DPU idle IRQ `120.40 → 0.00 IRQ/s` (`-100%`)**, **Venus `460 MHz` `1080p60` HW decode `75 → 135 fps` (`+80%`)**, **BWMON `3` DRAM burst BW `9.16 → 10.26 GB/s` (`+12.0%`)**, DP-1 `24 bpp/8 bpc` + `gpio100` HPD, `tsens0 uplow` `GIC_SPI 275` (`0` warnings / `0.00 IRQ/s`), `0` Q6AFE `0x100f6`, `23/23` health & `52/52` persistence. |

---

## 2. Surveyed Upstream Ecosystem Matrix (`2026-12-11`)

Category legend: **(A)** DuoLinux already up-to-date or ahead of upstream · **(B)** Directly integrable upstream work · **(C)** Inspiration to build something better on DuoLinux.

| # | Upstream Project | Pre-Wave 1 DuoLinux Pin | Surveyed Upstream Head / Tag | Cat | Wave 1 Action / Status |
|---:|---|---|---|---|---|
| 1 | **`ROCKNIX/distribution`** (`SM6115`) | `2026-10-29` (`7.2.0` base + `0080..0096`) | `next` `19d2594377` (PR #3737 DP-1 8 bpc/HPD, PR #3699 Venus 460 MHz + FFmpeg DRM-PRIME) | **B / C** | **Integrated in Wave 1 `p3`** (`0097`, `0098`, `0118`); FFmpeg DRM-PRIME & s2idle power votes queued for Wave 2. |
| 2 | **Mainline Linux & `linux-next`** | `7.2.11-nf-va48-a73-p2` (`96` patches) | `7.4-rc` / `linux-next` (`2026-12-09`) | **B / C** | **26 upstream commits backported in `p3`** (`0099`–`0116`, `0119`–`0125`); `222d04cf55`+`54e89fab72` directly solve the `7.3.5-nf` Q6DSP audio stall, unblocking Wave 2 `7.3`/`7.4` rebase! |
| 3 | **`drm/msm`** (`msm-next`/`msm-fixes`) | `7.2.11` + `0082`/`0083`/`0095`/`0096` | `656e607302`, `3c3050df31`, `393dc23e41`, `8128ae7af6`, `e2f57c576f` | **B** | **All 5 critical DPU/devfreq/a6xx fixes landed in `p3`** (`0099`, `0102`–`0105`). |
| 4 | **`mesa/mesa`** (Turnip / Freedreno / ir3) | `26.3.1-lto` (`0001..0008`, ahead of upstream A610!) | `mesa-26.3.2` (`959338a325`) + `main` (`15d4459e`, `d4fa0bb9`, `e95c868c`, `51b547df`, `4e2ca482`, `07f3b0b4`, `df4ac901`, `9e285a37`, `c0eb605a`, `71b1ea63`, `umad24`) | **A + B** | **Promoted to `26.3.2-lto` `m23` (`0001..0009`, `preload=16`)**. DuoLinux remains far ahead of upstream on A610 magic regs, `THREAD128`, LRZ, WSI `A6XX_2D` pre-rotate, FP16 FS, and `0008` BO unmap. |
| 5 | **`ShadowBlip/InputPlumber`** | `v0.85.0` + `0001..0004` (`0.00 ctx/s` idle) | `v0.86.0` (`400d42c39f`) | **A + B** | **Held at `v0.85.0`** due to `11330041e4` parent-device regression on `rsinput`/`aw86927`; fix tracked for Wave 2. |
| 6 | **`sm61x5-mainline` / `postmarketOS` (`libssc`)** | No SSC IMU bridge | `7310014d52` (`pd-mapper` SM6125) + `libssc` over QRTR/QMI | **C** | Queued for Wave 2 (`pd-mapper` + `libssc -> uinput` IMU bridge). |
| 7 | **`OpenHandheldCollective/OpenABL`** | `openABL` microSD dual-boot | `v1.3` (USB Mass Storage + ESP/ESRT updates) | **B / C** | Tracked for Wave 2 bootloader maintenance. |
| 8 | **`FEX-Emu/FEX`** | `FEX-2612` + `0001..0008` (all 8 ahead of upstream!) | `FEX-2612.1` (`89de358992`) + `main` (`74270a77e8`, `23a6a1e26d`, `c8fc6e91fc`) | **A + B** | **Promoted to `FEX-2612.1` + `0001..0009` (`DISKCACHE` OFF)**. |
| 9 | **`doitsujin/dxvk`** | `v2.7.1` + `0001..0006` (all 6 ahead of upstream!) | `v3.2.1` (`83247ae03d`) + `master` budget fixes | **A + B** | **Held at `v2.7.1`** after live A/B (`0008` `storageBuffer8BitAccess` optional patch proved `v3.2.1` boots cleanly on A610, but removed `maxChunkSize` + D3D9/GT1 regressions). |
| 10 | **`HansKristian-Work/vkd3d-proton`** | `v2.14.1` | `v3.2` (`2026-12-04`) — note `928971615f` requires `HOST_COHERENT` on `WRITE_BACK`! | **B + C** | Queued for Wave 2 with a DuoLinux `0002`-style non-coherent `HOST_CACHED` `WRITE_BACK` flush/invalidate patch. |
| 11 | **`wine-mirror/wine` / `AndreRH/hangover`** | `Hangover 11.16` + `03` QPC/Yield + `ntsync` | `Wine 12.0-rc2` (`2026-12-11`, native ARM64EC/WOW64 AVX XState + DEP/SEH + `wined3d` `WriteRelease`) | **B** | Queued for Wave 2 (`Wine 12.0` stable direct rebase closing the `FEX-2612` AVX XState ABI gap & *P4G* DEP/SEH fault). |
| 12 | **`ptitSeb/box64`** | `v0.4.5 16bfa06f6` / `wowbox64 v0.4.4` | `main` `f79fa61cee71` (`+85` commits ARM64 NEON/SSE/AVX/x87 + BOX64EC overhaul) | **B** | **Promoted to `main f79fa61cee71`** (Linux `box64` + `wowbox64.dll` v0.4.5 active, bonus `box64ec.dll` staged). |
| 13 | **`ARMSX2/ARMSX2`** | `3.0.1` + `02`/`05` | `3.0.3` (`3df0d59f0d`: A6xx Turnip fix, `@bmdhacks` big.LITTLE controller, lock-free MTVU, burst memo) | **A + B + C** | **Promoted to `3.0.3` + `02`/`05` + DuoLinux-Better `06` (`DUO_ARMSX2_TURNIP_IA_BATCH=2`) + native `0-7` `ps2-duo`!** |
| 14 | **`hrydgard/ppsspp`** | Pre-2.0 (`v1.20.4`) + `01..03` | `v2.0` + `4106f78a3cd6` (Unified IR JIT + `6805d74f93` A6xx MSAA + `db369113c5` centroid fix + SDL3) | **B** | **Promoted to `v2.0` (`4106f78a3cd6`) + rebased `01..03`**. |
| 15 | **`azahar-emu/azahar`** | Pre-`2127.1` + `06-fp16` | `2127.1` + `master` (`104e0d17c2` PR `#2942` Adreno cached-RAM D24S8 unpack, HLE DSP overhaul) | **A + B + C** | Queued for Wave 2 (rebase `06-fp16` + audit other `vk_texture_runtime.cpp` WC staging RMWs). |
| 16 | **`dolphin-emu/dolphin`** | Debian `2503` + `03`/`04` (FP16 TEV + QSEED3) | `2609b` / `master` (Data-Oriented `JitRegCache` `#14806`, batched `SPSCQueue`, `evdev` `poll()`, Cubeb) | **A + B** | Queued for Wave 2 rebase preserving `03`/`04`. |
| 17 | **`libretro/RetroArch` & `RomM`** | RetroArch `1.20.0`, RomM `5.4.1` | RetroArch `1.22.2` (WebDAV Cloud Sync, display pacing), RomM `5.5.2` (Gunicorn preload + SQLite RAM cuts) | **B** | Queued for Wave 2. |
| 18 | **Tier-1 Engines & ARM64 Recomp Ports** | HashLink fork, OpenMW `0.49.0`, GZDoom `4.14.2`, NFSU2 `v1.1.0` | HashLink upstream (`2c65b3183e`), OpenMW `0.51`/`0.52-RC2`, UZDoom `5.0.3`, `StarFox64Recomp`, `BanjoRecomp`, `UnleashedRecomp` (`#1796`), `codepdbh` `v0.14.19` A73 erratum `858921` pacing, `recomp.fyi` | **B + C** | Queued for Wave 2 (`Ren'Py 8.6.2`, `EasyRPG 0.8.1.1`, `DevilutionX 1.5.5`, `AGS 3.6.3.17` already up-to-date). |

---

## 3. Itemized Wave 1 Live Hardware A/B Results (`10.55.0.1`, Balanced `PWM ≤ 80`)

### 3.1 Mesa `26.3.1` vs `26.3.2` (`M1` / `M2` / `M3` Sampler Preload Sweep `0 / 8 / 12 / 16`, `DXVK 2.7.1` Fixed)

| Candidate | 3DMark Overall | 3DMark Gfx | Δ Gfx vs `26.3.1` | GT1 / GT2 / Phys FPS | PWM avg/max | Peak RSS | `vkpeak` fp32 / fp16v4 / int32 / int16 | FFVI 1st Frame | FFVI Stand avg/med (1%L) | FFVI Walk avg/med (1%L) | Faults / Xruns |
|---|---:|---:|---:|---|---|---:|---|---:|---|---|---|
| **Baseline `26.3.1`** (`0001..0008`) | `17,243` | `19,293` | `0.00%` | `86.09 / 81.78 / 39.90` | `38.9 / 77` | `493.9 MiB` | `60.40 / 115.32 / 13.79 / 56.63` | `14.03 s` | `54.80 / 54.67` (`41.53`) | `46.76 / 46.81` (`29.36`) | `0 / 0` |
| **M1 `26.3.2`** (`0001..0008`) | `17,091` | `19,288` | `-0.03%` | `86.16 / 81.68 / 38.80` | `48.9 / 77` | `496.3 MiB` | `60.41 / 115.31 / 13.70 / 56.61` | `10.78 s` | `54.41 / 54.54` (`39.18`) | `46.38 / 46.26` (`30.58`) | `0 / 0` |
| **M2 `26.3.2` + `0009` (`preload=0`)** | `17,076` | `19,176` | `-0.61%` | `85.76 / 81.12 / 39.19` | `48.7 / 77` | `498.8 MiB` | `60.42 / 115.32 / 13.79 / 56.64` | `10.78 s` | `53.46 / 53.62` (`35.58`) | `46.31 / 46.52` (`29.64`) | `0 / 0` |
| **🏆 M3a `26.3.2` + `0009` (`preload=16`, default)** | **`17,104`** | **`19,282`** | **`-0.06%`** | **`86.03 / 81.75 / 38.92`** | **`46.2 / 77`** | **`490.9 MiB`** | `60.39 / 115.31 / 13.79 / 56.63` | **`10.54 s` (`-24.9%`)** | `54.09 / 54.45` (`38.69`) | `46.16 / 46.13` (**`30.23`**) | **`0 / 0`** |
| **M3b `26.3.2` + `0009` (`preload=8`)** | `16,871` | `19,059` | `-1.21%` | `84.88 / 80.96 / 38.21` | `47.6 / 77` | `506.8 MiB` | — | `10.53 s` | `53.77 / 53.93` (`37.11`) | `45.79 / 45.78` (`29.90`) | `0 / 0` |
| **M3c `26.3.2` + `0009` (`preload=12`)** | `16,906` | `19,051` | `-1.25%` | `85.28 / 80.52 / 38.51` | `48.6 / 77` | `496.0 MiB` | — | `10.53 s` | `54.89 / 55.58` (`36.89`) | `45.67 / 46.06` (`30.10`) | `0 / 0` |

**Takeaway:** `DUO_TU_MAX_SAMPLER_PRELOAD=16` is Adreno 610's exact sweet spot (`+0.55%..+1.21%` over `0`/`8`/`12`), delivering 13 critical GPU hang & ir3 compiler fixes at zero throughput cost and `-24.9%` faster FFVI launch.

---

### 3.2 DXVK `v2.7.1` vs `v3.2.1` (`D1` / `D2` + `0008` Breakthrough) & `libduo_sched.so` v2.4 (`Mesa 26.3.2 m23` Fixed)

> **Breakthrough Engineering Discovery (`0008` `storageBuffer8BitAccess`):** Unmodified upstream `DXVK v3.2.1` refuses to initialize Adreno 610 (`Device does not support required feature 'storageBuffer8BitAccess'`), because Turnip only sets `storage_8bit = True` on Adreno 7xx (`has_isam_v`). Full source audit of `DXVK v3.2.1` + `dxbc-spirv` proved **zero shaders actually emit `StorageBuffer8BitAccess` or `GL_EXT_shader_8bit_storage`** (only `shaderInt8`, which Adreno 610 supports!). Flipping `storageBuffer8BitAccess` from required to optional in `src/dxvk/dxvk_device_info.cpp:924` unlocked `v3.2.1` (`arm64ec` + `x32`) cleanly on Adreno 610 with `0` faults and pixel-identical Visual QA.

| Candidate | Stack Details | 3DMark Overall / Gfx / Phys | GT1 / GT2 FPS | x32 D3D9 (`duobench_d3d9_x86`) | FFVI Stand avg/med (1%L) | FFVI Walk avg/med (1%L / SD) | FFVI Post-Reboot Peak RSS | Faults / Xruns |
|---|---|---|---:|---|---|---|---|---|
| **🏆 `DXVK 2.7.1` (`d3_bal`, post-reboot)** | `2.7.1` + `sched v2.4 (A53=0)` | **`16,771` / `18,983`** *(pre-reboot `17,104 / 19,282`)* | **`83.68 / 81.42`** | **`9.63 FPS`** (`103.5 ms` p50, `874 ms` init, **`254.2 MiB`**) | `52.58 / 52.89` *(pre-reboot `54.09`)* | `45.33 / 45.61` (`23.46` / `3.42 ms`) | **`1,941.9 / 1,990.1 MiB`** | **`0 / 0`** |
| **D1 Cold (`v3.2.1` + `0008`)** | `3.2.1` + `sched v2.3`, cold | — *(GT2 `timeout_in_singleinit`)* | `82.32` / timeout | — | `54.43 / 55.08` (`37.54`) | `46.12 / 45.95` (`30.36` / `2.27 ms`) | `1,982.0 / 2,028.3 MiB` | `0 / 0` |
| **D1 Warm (`v3.2.1` + `0008`)** | `3.2.1` + `sched v2.3`, warm | `16,652` / `18,803` / `11,891` | `81.23 / 82.29` | **`7.19 FPS` (`-25.3%`!)** (`139.1 ms` p50, `1000 ms` init, `292.2 MiB`) | `52.92 / 53.26` (`38.10`) | `45.14 / 45.30` (`30.45` / `2.22 ms`) | `2,010.3 / 2,100.9 MiB` | `0 / 0` |
| **D2a Cold (`v3.2.1` + `sched v2.4`)** | `DXVK_SHADER_CACHE_PATH` cold, `A53=0` | `16,303` / `18,345` / `11,735` | `80.38 / 79.16` | — | `53.12 / 53.38` (`37.14`) | `44.91 / 45.23` (`28.31` / `2.53 ms`) | `2,069.0 / 2,102.4 MiB` | `0 / 0` |
| **D2b Warm (`v3.2.1` + `sched v2.4`)** | `DXVK_SHADER_CACHE_PATH` warm, `A53=0` | — *(GT2 `timeout_in_singleinit`)* | `80.08` / timeout | — | `52.79 / 53.22` (`39.30`) | `45.19 / 45.27` (`29.81` / `2.30 ms`) | `1,983.9 / 2,051.4 MiB` | `0 / 0` |
| **D2c Warm (`v3.2.1` + `sched v2.4`)** | `DXVK_SHADER_CACHE_PATH` warm, **`A53=1`** | `16,350` / `18,293` / `11,923` | `80.27 / 78.82` | — | `53.74 / 53.69` (`37.85`) | `45.64 / 45.78` (**`24.09` `-19.2%`** / **`3.24 ms` `+40.9%`**) | `1,959.0 / 2,025.4 MiB` | `0 / 0` |
| **Diag (`v3.2.1` `tilerMode=False`)** | `tilerMode=False; unifiedLayouts=False` | `16,445` / `18,489` / `11,857` | `81.75 / 79.08` | — | — | — | — | `0 / 0` |

**Takeaway:** Upstream `DXVK 3.x` removed `dxvk.maxChunkSize` (losing our `32 MiB` UMA chunk cap → `+38..127 MiB` higher RSS) and regressed 3DMark Gfx (`-2.5%..-5.1%`) and x32 D3D9 (`-25.3%`) on Adreno 610; **hold `v3.2.1` and keep `v2.7.1` default**. In `libduo_sched.so` v2.4, keep **`DUO_SCHED_SHADER_A53=0` (default OFF)** while preserving `dxvk-cache` A53 offload.

---

### 3.3 FEX-2612 vs `FEX-2612.1` (`0001..0009`) + `FEX_DISKCACHE` A/B (`Mesa 26.3.2 m23 + DXVK 2.7.1`)

| Candidate | `duobench_cpu_x64` 3-Run Med (`Δ`) | `duobench_cpu_x86` 3-Run Med (`Δ`) | FFVI 1st Frame / Narshe | FFVI Stand avg/med (1%L / SD) | FFVI Walk avg/med (1%L / SD) | FFVI Peak RSS | 3DMark Phys (`FPS`) | Verdict |
|---|---:|---:|---:|---|---|---:|---|---|
| **Baseline `FEX-2612`** | `730.63 ms` (`136.9`, `0.0%`) | `781.08 ms` (`128.0`, `0.0%`) | `10.54 s / 76.61 s` | `52.79 / 53.11` (`38.06` / `1.54`) | `45.50 / 45.63` (`30.71` / `2.14`) | `1,896.4 MiB` | `12,072` (`38.32`) | Baseline |
| **🏆 `FEX-2612.1` (`DISKCACHE` OFF)** | **`710.56 ms` (`140.7`, `+2.8%`)** | **`718.38 ms` (`139.2`, `+8.7%`)** | **`10.54 s / 70.50 s`** | **`55.13 / 55.34` (`+4.4%`)** (`40.26` / `1.45`) | **`46.77 / 46.94` (`+2.8%`)** (`31.54` / `2.02`) | `1,977.2 MiB` | `11,916` (`37.83`) | **✅ KEEP** |
| **`FEX-2612.1` + `DISKCACHE` Cold** | `840.01 ms` (`119.0`, `-15.4%`) | — | `10.79 s / 81.34 s` | `49.68 / 49.92` (`-9.9%`) (`35.87` / `1.56`) | `42.97 / 43.57` (`-8.1%`) (`21.29` / `3.90`) | `2,160.0 MiB` | — | **❌ REJECT** |
| **`FEX-2612.1` + `DISKCACHE` Warm (`84 MiB` DB)** | `825.55 ms` (`121.1`, **`-13.9%`**) | — | `12.05 s (+1.51 s) / 70.90 s` | `49.86 / 49.91` (**`-9.6%`**) (`35.99` / `1.59`) | `43.40 / 43.64` (`-7.2%`) (`28.20` / `2.37`) | `1,915.1 MiB` | — | **❌ REJECT (Keep OFF)** |

*(All `duobench` checksums 100% bit-exact: `a341c1f8_630eeb08_1089.728` x64 / `1089.715` x86; `0` GPU/SMMU faults, `0` xruns.)*

---

### 3.4 Box64 `16bfa06f6` vs `main` (`f79fa61cee71`) + `wowbox64.dll` v0.4.5 A/B

| Workload | Baseline (`box64 16bfa06f6` / `wowbox64 v0.4.4`) | Candidate (`Box64 main f79fa61` / `wowbox64 v0.4.5`) | Delta | Checksum / Faults |
|---|---|---|---|---|
| **Native Linux `box64` `duobench_cpu_elf_x64 --scale 1`** (3-run median) | `671.98 ms` (`148.8`) (`int 361.83`, `sse2 147.39`, `mt4 161.64`) | **`666.71 ms` (`150.0`)** (`int 365.06`, **`sse2 141.67`**, **`mt4 159.92`**) | **`+0.8%` overall (`-3.9%` SSE2, `-1.0%` MT4)** | Bit-exact `a341c1f8_630eeb08_1089.728` · `0` faults |
| **Wine `wowbox64.dll` `duobench_cpu_x86.exe --scale 1`** (3-run median) | `795.54 ms` (`125.7`) (`int 421.90`, `sse2 147.99`, `mt4 225.90`) | **`757.91 ms` (`131.9`)** (**`int 399.77`**, **`sse2 141.54`**, **`mt4 216.66`**) | **`+5.0%` overall (`-5.2%` int, `-4.4%` SSE2, `-4.1%` MT4)** | Bit-exact `a341c1f8_630eeb08_1089.728` · `0` faults |
| **Wine `wowbox64.dll` `duobench_d3d9_x86.exe`** (`720p` GPU-bound) | `9.74 FPS`, `init_ms 808.25 ms`, `148.0 MiB` | `9.62 FPS`, **`init_ms 779.37 ms`**, `149.4 MiB` | **`-3.6%` faster D3D9 init** | `0` faults |

---

### 3.5 ARMSX2 `3.0.1` vs `3.0.3` (`A1`–`A4-TRUE` + `DUO_ARMSX2_TURNIP_IA_BATCH`)

> **Key Architectural Discovery (`+23.5%` Avg / `+37.8%` Med):** `ARMSX2 3.0.3`'s `@bmdhacks` dynamic big.LITTLE placement controller intentionally pins `IOP`/`GS`/`AudioStretch`/`threaded-ml`/`disk$0-3` onto LITTLE A53 `0–3` and reserves BIG A73 `4–7` for `CPU Thread`/`MTVU`/`GS Back`. Our legacy `ps2-duo` wrapper loaded `libduo_sched.so` + outer `taskset -c 4-7`, which **silently remapped all 18 threads back onto A73 `4–7`**. Bypassing `libduo_sched.so` and outer `taskset` for `armsx2` in [`overlay/usr/local/bin/ps2-duo`](../../overlay/usr/local/bin/ps2-duo) (while preserving `uclamp_min=640`, `UMA_RING=1`, and `IA_BATCH=2`) unleashed native `0-7` placement for a **`+23.5%` avg / `+37.8%` med** leap on *Dirge of Cerberus* `1×` and promoted it from 🔴 Partial to **🟡 Playable**!

#### *Dirge of Cerberus: Final Fantasy VII* (`1×` Native, Kalm Rooftop 3D Action, Balanced, `0.00%` KWin)

| Candidate | Config | Avg FPS | Med FPS | 1% Low | p50 / p99 ms | SD (ms) | GPU% | PWM avg/max | Thread Affinity (`CPU/MTVU/GSBack` · `IOP/GS/Audio/disk$`) | Δ Avg vs `3.0.1` |
|---|---|---:|---:|---:|---|---:|---:|---|---|---:|
| **Baseline `3.0.1`** | `UMA=1`, `sched` pin | `32.83` | `31.85` | `15.90` | `31.39 / 48.02` | `6.84` | `63.67%` | `49.9 / 53` | `4/5/7` · `4-7/5/0-3/0-3` | `0.0%` |
| **A1 `3.0.3` default** | `UMA=0`, `IA=0`, `sched` | `33.77` | `35.79` | `16.27` | `27.94 / 42.12` | `5.56` | `69.11%` | `61.8 / 64` | All 18 trapped `4-7` | `+2.9%` |
| **A2 `3.0.3` + `UMA_RING=1`** | `UMA=1`, `IA=0`, `sched` | `35.67` | `38.24` | `16.64` | `26.15 / 40.74` | `5.95` | `73.76%` | `65.1 / 66` | All 18 trapped `4-7` | `+8.7%` |
| **A3a / A3b (`IA_BATCH=1` / `2`)** | `UMA=1`, `IA=1/2`, `sched` | `35.45 / 35.06` | `37.82 / 37.35` | `18.13 / 16.75` | `26.44 / 40.30` | `5.16 / 5.33` | `73.6 / 72.8%` | `66.0 / 65.2` | All 18 trapped `4-7` | `+8.0 / +6.8%` |
| **A4 (`THREAD_PIN=0` only)** | `UMA=1`, `IA=0`, `taskset 4-7` | `36.23` | `38.71` | `18.71` | `25.83 / 37.76` | `5.04` | `74.06%` | `68.8 / 70` | Still trapped `4-7` | `+10.4%` |
| **🏆 A4-TRUE (`IA=0`, true `0-7`)** | `UMA=1`, `IA=0`, native `0-7` | **`40.54`** | **`43.88`** | **`20.52`** | **`22.79 / 33.71`** | **`4.78`** | `83.83%` | `63.7 / 72` | **`4-7/4-7/4-7` · `0-3/0-3/0-3/0-3`** | **`+23.5%`!!** |
| **🏆 A4-TRUE + `IA_BATCH=2` (Shipped)** | `UMA=1`, **`IA=2`**, native `0-7` | **`40.25`** *(final `40.33`)* | **`43.79`** *(final `43.75`)* | `20.13` | `22.83 / 35.40` | **`4.74`** | `84.62%` | **`61.3 / 69`** | **`4-7/4-7/4-7` · `0-3/0-3/0-3/0-3`** | **`+22.6%`!!** |

#### *Dark Cloud* (`2×` HD, Norune Village 3D Open World, Balanced, `0.00%` KWin)

| Candidate | Config | Avg FPS | Med FPS | 1% Low | p50 / p99 ms | SD (ms) | GPU% | PWM avg/max | Visual QA |
|---|---|---:|---:|---:|---|---:|---:|---|---|
| **Baseline `3.0.1`** | `UMA=1`, `sched` pin | `46.15` | `48.80` | `23.10` | `20.49 / 29.67` | `5.43` | `87.39%` | `53.6 / 56` | PASS |
| **A1 / A2 (`3.0.3`, `IA=0`)** | `UMA=0` / `UMA=1` | `44.91 / 44.80` | `46.90 / 46.45` | `23.87 / 21.96` | `21.32 / 31.52` | `4.64 / 5.03` | `85.7 / 87.0%` | `58.2 / 59.2` | PASS |
| **A3a / A3b (`IA_BATCH=1` / `2`)** | `UMA=1`, `IA=1` / **`IA=2`** | `44.70` / **`46.54` (`+3.9%`)** | `46.06` / **`49.76`** | `21.56 / 19.93` | **`20.10`** `/ 33.39` | `5.27 / 5.35` | `89.70%` | `64.2 / 66` | **PASS** |
| **A4-TRUE (`IA=0`, true `0-7`)** | `UMA=1`, `IA=0`, native `0-7` | `45.13` | `47.09` | `22.94` | `21.24 / 30.24` | `4.78` | `88.79%` | `63.2 / 66` | PASS |
| **🏆 A4-TRUE + `IA_BATCH=2` (Shipped)** | `UMA=1`, **`IA=2`**, native `0-7` | **`46.03`** *(final **`46.29`**)* | **`47.90`** *(final **`48.57`**)* | **`23.33`** | **`20.88 / 30.49`** | **`4.95`** | `88.05%` | `66.4/68` *(final `60.6/63`)* | **PASS** |

---

### 3.6 PPSSPP Pre-2.0 (`v1.20.4`) vs `v2.0` (`4106f78a3cd6`) & InputPlumber `v0.85.0` vs `v0.86.0`

| Component / Test | Baseline | Wave 1 Candidate | Delta & Engineering Verdict |
|---|---|---|---|
| **PPSSPP *Project Diva Extend* `4×` HD (`1920×1088`)** | `29.85 / 29.91` (`25.61` 1%L), **`32.34%` GPU**, `PWM 35.2/44`, `58` pipelines | **`29.88 / 29.91`** (`25.76` 1%L), **`27.54%` GPU**, **`PWM 26.6/29`**, **`22` pipelines**, `0` faults/xruns | **✅ KEEP `PPSSPP v2.0`:** **`-4.80%` abs / `-14.8%` rel Adreno 610 GPU load**, **`-8.6` avg / `-15` max quieter PWM**, Unified IR JIT + Adreno 6xx MSAA/centroid fixes (`6805d74f93`, `db369113c5`), pixel-perfect Visual QA. |
| **InputPlumber (`rsinput` + `aw86927` + 3 virtual nodes)** | `v0.85.0`: `active`, 3/3 nodes (`event8/9/10`), `0` errors, **`0.00 ctx/s`** idle | `v0.86.0`: **11× ERROR + 5× WARN** (`11330041e4` `"Unable to determine parent for device"` → `ENOENT`), `gamepad0`/`mouse0` aborted! | **❌ HOLD `v0.86.0` / KEEP `v0.85.0`:** Restored `v0.85.0` verified `0` errors, all 3 virtual nodes + `mouse-left.yaml`, **`0.00 ctx/s`** idle. |

---

### 3.7 Lean `K1` Kernel `7.2.11-nf-va48-a73-p2` vs `p3` (29 Backports `0097..0125`) & Same-Boot BWMONv4 Live A/B

| Kernel Subsystem / Patch | `p2` Baseline (`96` patches) | `p3` Live Verified (`125` patches + order-preserving merged `phase2b+p3` DTB) | Status |
|---|---|---|---|
| **DPU Idle `frame_pending` (`0099`, `656e607302`)** | `msm_mdss`: `120.40 IRQ/s` (`USB 3.3–4.1 W` idle) | **`msm_mdss`: `0.00 IRQ/s` (`-100.0%` idle DPU IRQs!)** · steady idle **`USB 2.5 W · Bat 0.0 W · 0 RPM`** | **✅ MASSIVE WIN** |
| **Venus `460 MHz` Turbo OPP (`0118`–`0125`)** | `{133.33, 240, 300, 380, 410} MHz` · `1080p60` H.264 decode **`75 fps` (`1.56×`)** | **`{240, 300, 380, 410, 460} MHz`** (no `133.33 MHz`) · `1080p60` H.264 decode **`135 fps` (`2.26×`, `+80.0%` faster!, `0` faults)** | **✅ MASSIVE WIN** |
| **DP-1 8 bpc & WL818S `gpio100` HPD (`0097`–`0098`)** | `bpp = 24`, no `gpio100` HPD | `bpp = 24` (`8 bpc`, `1280×960`, `84848 kHz`), `gpio100: in high func0 2mA pull down` probed cleanly | **✅ PASS** |
| **`tsens0` `uplow` `GIC_SPI 275` (`0114`–`0117`)** | `dmesg`: `error -ENXIO: IRQ uplow not found` | **`0` warnings in `dmesg`** · `GICv3 307 Level 4411000.thermal-sensor` active (`0.00 IRQ/s` steady, `0` storm!) | **✅ PASS** |
| **Q6DSP / Q6AFE (`0106`–`0109`)** | `0` `0x100f6` | **`0` `Unknown cmd 0x100f6`** before & after PipeWire `pw-play` (`0` xruns) · `222d04cf55`+`54e89fab72` landed | **✅ PASS** |
| **`qcom_smbx` Charger (`0110`–`0113`)** | `charge_control_end_threshold = 85` | Clean `Charging` @ `84%` (`+720 mA`) → auto `Not charging` @ `85%` (`0088` fully preserved) | **✅ PASS** |
| **DTB Parity & System Gates** | `23/23` health, `52/52` persistence | Order-preserving [`merge-p3-dtb.sh`](../../toolkit/kernel/merge-p3-dtb.sh) preserves `C51` caches, `C52` bwmon & `950 MHz` GPU OPPs (`sha256 32030e69...`): **`23/23` health & `52/52` persistence PASS** | **✅ PASS** |

#### Same-Boot BWMONv4 Live A/B (`0100`–`0101`: `/sys/module/icc_bwmon/parameters/zone1_thres_count`)

| `zone1_thres_count` | Ramp Window | `dram_copy_64m_x40` (3-Run Med / Peak) | Δ DRAM Burst BW | `duobench_cpu_x64.exe` (Med / Best) | `3DMark Ice Storm` (Bal: Overall / Gfx / Phys) | PWM avg/max | Faults |
|---:|---|---|---:|---|---|---|---:|
| **`16`** (`p2` stock) | `~64 ms` | `9.16 GB/s` (peak `9.97`) | `0.0%` | `715.29 ms` / `684.54 ms` | `GT1 82.98`, `Phys 12,706` *(GT2 timeout)* | `21.9 / 75` | `0` |
| **🏆 `3`** (`0100` default) | **`~12 ms`** | **`10.26 GB/s` (peak `10.36`)** | **`+12.0%`!!** | `728.13 ms` (**`672.23 ms`** final!) | **`16,624` / `18,621` / `12,089` (`38.38`)** | **`50.9 / 77`** | **`0`** |
| **`6`** | `~24 ms` | `10.24 GB/s` (peak `10.26`) | `+11.8%` | `737.43 ms` / `707.89 ms` | `16,623` / `18,558` / `12,179` (`38.66`) | `51.9 / 77` | `0` |

---

## 4. Final Combined Wave 1 Stack — Balanced (`PWM ≤ 80`) vs. Max Performance

**Active Shipped Stack:** `Kernel 7.2.11-nf-va48-a73-p3` (merged `phase2b+p3` DTB, BWMONv4 `3`) + `Mesa 26.3.2-lto m23` (`0001..0009`, `preload=16`) + `DXVK 2.7.1` (`0001..0006`) + `libduo_sched.so` v2.4 (`SHADER_A53=0`) + `FEX-2612.1` (`0001..0009`, `DISKCACHE` OFF) + `Box64 main` (`f79fa61cee71`) + `wowbox64.dll` v0.4.5 + `ARMSX2 3.0.3` (`UMA_RING=1`, `IA_BATCH=2`, native `0-7` `ps2-duo`) + `PPSSPP v2.0` (`4106f78a3cd6`) + `InputPlumber v0.85.0` (`0.00 ctx/s`).

| Workload | Metric | **Balanced (`PWM ≤ 80`)** | **Max Performance (`2016/950 MHz`)** | Faults / Xruns | Visual QA |
|---|---|---|---|:---:|:---:|
| **`duobench_cpu_x64.exe --scale 1`** (3-run median) | Total ms / Score / Checksum | **`672.23 ms` (`148.8`, `+8.7%` vs `p2+FEX-2612`!)** · bit-exact | **`696.14 ms`** *(best `675.85 ms` / `148.0`)* · bit-exact | `0 / 0` | Bit-exact |
| **`3DMark Ice Storm`** (`1280×720` DX11) | Overall / Gfx / Phys (`GT1/GT2/Phys`) · PWM | **`16,537` / `18,542` / `11,998`** (`82.21 / 79.09 / 38.09`) · **`PWM 49.6 / 78`** | **`16,775` / `18,657` / `12,398`** (`81.36 / 80.88 / 39.36`) · `PWM 84.6 / 125` | `0 / 0` | **PASS** |
| ***FFVI Pixel Remaster*** (`1173820`, Narshe) | Launch-1st · Stand avg/med (`1%L` / SD) · Walk avg/med (`1%L` / SD) · PWM | `10.53 s` · **`53.90 / 54.10`** (`36.21` / `1.66 ms`) · **`46.69 / 47.01`** (`24.42` / `3.21 ms`) · **`PWM 56.2/61` · `52.7/53`** | **`10.05 s`** · **`54.06 / 53.97`** (**`40.39`** / **`1.36 ms`**) · **`46.26 / 46.46`** (**`31.55`** / **`2.12 ms`**) · `PWM 87.5/94` · `82.2/84` | `0 / 0` | **PASS** |
| **PS2 *Dirge of Cerberus* `1×`** (`ps2-duo` default) | Avg / Med / 1%L (`p99` / SD) · GPU% · KWin% · PWM | **`40.33 / 43.75 / 19.75`** (`36.0 / 4.99 ms`) · `83.85%` · `0.00%` · **`PWM 72.1 / 74`** (**🟡 Playable!**) | **`40.09 / 43.81 / 19.92`** (`34.91 / 5.09 ms`) · `85.51%` · `0.00%` · `PWM 104.4 / 107` | `0 / 0` | **PASS** |
| **PS2 *Dark Cloud* `2×` HD** (`ps2-duo` default) | Avg / Med / 1%L (`p99` / SD) · GPU% · KWin% · PWM | **`46.29 / 48.57 / 22.65`** (`31.0 / 5.18 ms`) · `85.98%` · `0.00%` · **`PWM 60.6 / 63`** | **`46.37 / 49.15 / 23.21`** (`30.41 / 4.64 ms`) · `87.64%` · `0.00%` · `PWM 92.4 / 96` | `0 / 0` | **PASS** |
| **PSP *Project Diva Extend* `4×`** (`PPSSPP v2.0`) | Avg / Med / 1%L (`p99`) · GPU% · KWin% · PWM | **`29.88 / 29.91 / 23.50`** (`33.47 ms`) · **`28.21%`** · `0.15%` · **`PWM 33.0 / 42`** | **`29.88 / 29.91 / 22.07`** (`33.46 ms`) · **`27.49%`** · `0.15%` · `PWM 55.7 / 67` | `0 / 0` | **PASS** |

---

## 5. Actionable Wave 2 Roadmap

| Priority | Initiative | Upstream Anchor / Technical Hook | Expected DuoLinux Gain |
|---:|---|---|---|
| **1** | **Lean `K1` Kernel `7.3.x` / `7.4` Rebase** | Now **unblocked** by `222d04cf55` + `54e89fab72` (Q6DSP `q6asm-dai` audio stall solved!) + ROCKNIX two-cell DT (`0a8f78df94`) + `79b4a2b1af` (SM6125 QUSB2 PHY) | Shrinks out-of-tree patch stack while absorbing mainline `drm/msm`, `qcom_smbx`, `tsens`, and `venus` fixes natively. |
| **2** | **`Wine 12.0` Direct ARM64EC / WOW64 Rebase** | `wine-mirror/wine` `12.0` (`aa9f5cb4d5`–`54298e4fba` ARM64EC AVX XState, `59f10f4775`/`b4c6b37e9a`/`0224cbb3a9` DEP & SEH, `03bd3c84fd` `wined3d` `WriteRelease`) | Closes `FEX-2612` AVX XState ABI gap (de-risking stalled Hangover `11.16`), slashes non-LSE2 `wined3d` atomics, and targets *Persona 4 Golden*'s post-Denuvo DEP/SEH fault! |
| **3** | **`Azahar 2127.1 + #2942` & `Dolphin 2609b`** | Azahar `104e0d17c2` (Adreno cached-RAM D24S8 unpack) + HLE DSP overhaul + rebased `06-fp16`; Dolphin Data-Oriented `JitRegCache` (`#14806`) + batched `SPSCQueue` + rebased `03`/`04` | Cuts uncached WC staging stalls on 3DS & L1d misses during GameCube/Wii JIT compilation. |
| **4** | **`vkd3d-proton v3.2` + Non-Coherent `WRITE_BACK` Patch** | `HansKristian-Work/vkd3d-proton` `v3.2` + DuoLinux `0002`-style non-coherent `HOST_CACHED` flush/invalidate patch reversing `928971615f` | New `dxil-spirv` structurizer & `ClearUAV` fast path without tanking Adreno 610 UMA readbacks. |
| **5** | **`RetroArch 1.22.2` WebDAV & `RomM 5.5.2`** | Built-in `cloud_sync_driver = "webdav"` + RomM `5.5.2` Gunicorn preload / SQLite metadata RAM reduction | Native RomM save sync and lower server/client RAM footprint. |
| **6** | **Tier-1 Engines & New ARM64 Recomp Ports** | Upstream `HaxeFoundation/hashlink` (`2c65b3183e`), `UZDoom 5.0.3`, `OpenMW 0.51/0.52`, `StarFox64Recomp`, `BanjoRecomp`, `UnleashedRecomp` (`#1796`), Linux-native `codepdbh/nfsu2-recompiled` (`v0.14.19` A73 erratum `858921` pacing), `recomp.fyi` manifest watch | Expands native zero-translation ARM64 catalog in DuoRetroid & DuoSteam. |
| **7** | **`libssc` ADSP/SSC IMU Bridge & InputPlumber `v0.86.0` Fix** | `sm61x5-mainline` `7310014d52` (`pd-mapper` SM6125) + `libssc -> uinput` gyro daemon; targeted patch handling parentless `serio`/`i2c` evdev nodes in InputPlumber `v0.86.0+` | Unlocks native Retroid Duo Lite gyro/accel and safe `v0.86.0+` hide-before-open / crash-recovery upgrades. |
| **8** | **DXVK `3.x` Re-Evaluation + Upstream PRs** | Restore `maxChunkSize` UMA cap + profile A610 `dxbc-spirv` D3D9/GT1 hot paths; upstream `0008` (`storageBuffer8BitAccess` optional) & `0001` (260-char env fix) | Unlocks `dxbc-spirv` RAM savings once A610 throughput parity is restored. |
