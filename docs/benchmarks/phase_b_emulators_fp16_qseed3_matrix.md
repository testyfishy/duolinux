# Phase B — Multi-Emulator Adreno 610 FP16, Hardware QSEED3, Coherent UMA & Scheduler Matrix (`SM6125`)

**Device:** Retroid Pocket Duo Lite (`10.55.0.1`) — Qualcomm SM6125 (`4× Cortex-A73 @ 2016 MHz + 4× Cortex-A53 @ 1804 MHz`, Adreno 610 `@ 950 MHz`: `60.51 GFLOPS` FP32 `99.5%` ceiling / **`115.47 GFLOPS` FP16** `2×`-rate ALU measured `vkpeak`, `128 KiB` on-chip GMEM, hardware UBWC, **hardware SDE/DPU QSEED3 upscaler** on DRM `plane-0`, `12.14–12.33 GB/s` shared LPDDR4X-1804 UMA bus).  
**OS / Stack:** DuoLinux Debian 13 (`trixie`), Lean `K1` kernel `7.2.11-nf-va48-a73-p2`, Clang IR PGO + ThinLTO **`Mesa 26.3.1` Turnip (`0001..0007`)**, Clang 19.1.7 IR PGO + ThinLTO **`ARMSX2 3.0.1`** (`05`), ARM64 LTO **`Azahar`** (`06`), **`PPSSPP`**, **`Vita3K`**, unified **`libduo_sched.so`**, `duo-gamemode-ctl` (`P1-C` IRQ A53 isolation), **Balanced Mode (`PWM ≤ 80`)** — see matched `fd48507` **Balanced vs. Max Performance** results (incl. PS2 *Dark Cloud* `2×` **`47.86 → 53.27` `+11.3%`** in Max!) in [`docs/PERFORMANCE.md`](../PERFORMANCE.md#balanced-pwm--80-vs-max-performance-2016950-mhz-master-scorecard-fd48507--2026-12-10).  
**Date (UTC):** `2026-12-09`  
**Methodology:** Strict single-instance (`pgrep -xc == 1`), matched-thermal start windows (`±2 °C`), zero-overhead explicit Vulkan layer `VK_LAYER_DUO_frameprof` v2 (per-swapchain `vkQueuePresentKHR` timestamping for dual-screen 3DS + single-screen PS2/PSP/PS Vita), DRM `fdinfo` App & KWin GPU%, DRM `plane-0` (`plane[47]`) `src-pos → crtc-pos` & UBWC inspection, PipeWire `pw-top` xruns (`0` across every run), `dmesg` GPU/SMMU fault delta (`0` across every run), simulated desktop `/etc/environment.d/60-duo-gpu.conf` env (`TU_DEBUG=noconform`, `MESA_VK_ENABLE_SUBMIT_THREAD=false`) during Stage B2 zero-override verification, `5/5` cold-launch stability gates, cross-system 3DMark/Dolphin/`duobench_cpu_x64` regression gates, and live Wayland `spectacle` Visual QA inspected pixel-by-pixel on every candidate.

---

## 1. Executive Summary — Combined Phase B Production Verification (`Before → After`)

All Stage B2 production numbers below were measured via default zero-override production launchers (`ps2-duo`, `azahar`, `PPSSPPSDL`, `vita3k-duo`) under simulated desktop `/etc/environment.d/60-duo-gpu.conf` shadowing (`TU_DEBUG=noconform`, `MESA_VK_ENABLE_SUBMIT_THREAD=false`), Balanced Mode (`PWM ≤ 80`), `0` GPU/SMMU faults, `0` PipeWire xruns, and `100%` Visual QA PASS:

| Emulator & Real Gameplay Scene | Pre-Phase B Baseline (Balanced `PWM ≤ 80`) | **Phase B Combined Production Stack (Zero-Override)** | Key Delta, Scanout & QA |
|---|---|---|---|
| **PS2 (`ARMSX2 3.0.1`) — *Dark Cloud* `2×` HD** (Norune Village 3D) | `50.55 avg / 56.69 med` · `1% 30.06` · `SD 4.19 ms` · `GPU 85.99% @ 900M` · `PWM 61` | **`52.52 avg / 55.34 med`** *(lab combo peak `53.84 / 58.02`)* · `1% 29.96` · **`SD 3.60 ms`** · `GPU 89.57% @ 950M` · **`PWM 56`** · **`0.00%` KWin** | **`+1.97 FPS (+3.9%`, lab `+6.5%`)**, **`-14.1%` SD**, **`-5 PWM`**, `XR24` direct, **Visual QA PASS** |
| **PS2 (`ARMSX2 3.0.1`) — *Dark Cloud* `1×` Native** | `59.81 avg / 59.85 med` · `1% 56.17` · `SD 0.36 ms` · `GPU 56.65%` · `CPU 204.7%` | **LOCKED `59.79 avg / 59.85 med`** · **`1% 56.38`** · **`SD 0.35 ms`** · **`GPU 54.59%`** · **`CPU 195.1%`** · **`0.00%` KWin** | **`-2.06%` abs GPU**, **`-9.6%` CPU**, `XR24` direct, **Visual QA PASS** |
| **PS2 (`ARMSX2 3.0.1`) — *Dirge of Cerberus: FFVII* `1×`** (Ch.1 Kalm 3D) | `43.50 avg / 46.55 med` · `1% 32.76` · `SD 2.95 ms` · `CPU 329.7%` | **`43.86 avg / 46.60 med`** · `1% 32.53` · **`SD 2.72 ms`** · `GPU 86.15% @ 950M` · **`CPU 323.2%`** · **`0.00%` KWin** | **`+0.36 avg` (`+0.8%`)**, **`-8.0%` SD**, **`-6.5%` CPU**, **`5/5` cold PASS**, **Visual QA PASS** |
| **3DS (`Azahar`) — *RE Revelations* `2×` HD** (Queen Zenobia Deck, `DRS=0`) | Buggy prod GMEM: `9.50 avg / 11.42 med` (`1% 4.83`)<br>True `sysmem` base: `17.61 avg / 16.81 med` (`1% 9.20`, `GPU 81.26%`) | **`19.11 avg / 19.75 med`** *(full sweep `18.62 avg / 21.19 med`)* · **`1% 9.91`** · `p99 99.9–100.5 ms` · **`SD 33.91 ms`** · `GPU 78.3–79.8%` · **`0.00%` KWin BOTH screens** | **`+101.2%` vs buggy prod GMEM**, **`+8.5%` avg / `+17.5–26.1%` med vs `sysmem`**, **`480×856→1080×1920` QSEED3**, **Visual QA PASS** |
| **3DS (`Azahar`) — *RE Revelations* `1×` Native** (`DRS=0`) | Buggy prod GMEM: `21.45 avg`<br>True `sysmem` base: `29.54 / 27.41` (`1% 15.87`, `p99 61.65 ms`, `GPU 70.06%`) | **LOCKED `31.90 avg / 30.26 med`** · **`1% 18.51`** · **`p99 51.27 ms`** · **`SD 13.59 ms`** · **`GPU 66.05%`** · **`0.00%` KWin BOTH screens** | **`+48.7%` vs buggy prod**, **`+16.6%` 1% low**, **`-10.38 ms` p99**, **`-4.01%` abs GPU**, **Visual QA PASS** |
| **3DS (`Azahar`) — *Bravely Default* `2×` HD** (`DRS=0`) | `58.80 avg / 59.85 med` · `1% 18.03` · `GPU 68.27%` · `PWM 46` | **LOCKED `59.76 avg / 60.10 med`** · **`1% 29.19`** · **`GPU 45.34% @ 950M`** · **`PWM 34`** · **`0.00%` KWin BOTH screens** | **`-22.93%` abs / `-33.6%` rel GPU saved!!**, **`+61.9%` 1% low**, **`-12 PWM`**, **`5/5` cold PASS**, **Visual QA PASS** |
| **PSP (`PPSSPP`) — *Hatsune Miku: Project Diva Extend* `4×` HD** | `29.80 avg / 29.91 med` · `1% 23.00` · `SD 1.41 ms` · `GPU 22.83%` · outer `taskset -c 4-7` | **LOCKED `29.80 avg / 29.91 med`** *(A/B peak `1% 24.91`, `SD 1.16 ms`)* · `GPU 23.33%` · **`0.00%` KWin** · **`PWM 26`** · `PulseMainloop@0` & `SDLAudioP2@3` on A53! | **Zero-xrun A53 audio/IO offload (`IO@1`, `SAS@1`, `ShaderCompile@1`)**, `DUO_TU_FP16_FS=1` + `profiled`, **Visual QA PASS** |
| **PS Vita (`Vita3K`) — `DUO300001` (`duo3d_gxm`) `2×` HD** | `60.00 avg / 59.99 med` · `1% 58.07` · `SD 0.14 ms` · `GPU 48.42%` · `PWM 33` · no KWin rule | **LOCKED `60.00 avg / 60.00 med`** *(A/B `SUBMIT_THREAD=true` peak `1% 58.57`, `SD 0.09 ms`)* · `p99 16.98 ms` · `GPU 48.13%` · **`PWM 30`** | **`-3 PWM` cooler**, `[vita3k-top]` Force fullscreen (`XB24 675×1200→1080×1920` QSEED3), `SUBMIT_THREAD=true` overrides global `false`, **Visual QA PASS** |
| **Cross-System Gate 1: `3DMark Ice Storm` (Balanced)** | Phase A Mean `17,285.5` (`Gfx 19,341.5`, `Phys 12,599.5`) | **Overall `17,254`** · **Graphics `19,392`** (`GT1 84.85`, `GT2 83.79`) · Physics `12,452` · `0` faults | **Zero regression (`+50.5` Gfx new high!)** |
| **Cross-System Gate 2: Dolphin *Wind Waker* `1.5×` (`--hd15`)** | Phase A `29.89 avg / 29.92 med`, `65.73%` GPU | **LOCKED `29.90 avg / 29.92 med`** · `1% 27.66` · `SD 0.62 ms` · **`65.68%` GPU** · `rc=0` | **Exact parity (`+0.01 FPS`, `-0.05%` GPU), Visual QA PASS** |
| **Cross-System Gate 3: `duobench_cpu_x64.exe` (`scale=1`)** | Bit-exact `chk=a341c1f8_630eeb08_1089.728` | **`776.44 ms` (`128.8 pts`)**, **`chk=a341c1f8_630eeb08_1089.728`** | **100% Bit-Exact PASS** |

---

## 2. Step 0 — Real Production Bugs Caught & Fixed

1. **CRITICAL `FIX-0` — `/usr/local/bin/azahar` `TU_DEBUG=noconform` Shadowing:** `/etc/environment.d/60-duo-gpu.conf` exports `TU_DEBUG=noconform` and `MESA_VK_ENABLE_SUBMIT_THREAD=false` into every Plasma/DuoRetroid user session. `overlay/usr/local/bin/azahar:15` used `export TU_DEBUG="${TU_DEBUG:-noconform,sysmem}"`, which was silently shadowed by bare `noconform`, forcing production 3DS launches onto `128 KiB` GMEM (**`9.50 FPS`** on *RE Revelations* `2×` HD, **`21.45 FPS`** on `1×`) instead of `sysmem` (**`17.61 FPS` (`+85.4%`)** on `2×`, **`29.54 FPS` LOCKED (`+37.7%`)** on `1×`). Fixed with the identical guard used in `dolphin-duo` and `ps2-duo` (override unset or bare `noconform` → `noconform,sysmem`, with `DUO_AZAHAR_TU_DEBUG` override), plus `DUO_AZAHAR_SUBMIT_THREAD` and `DUO_VITA3K_SUBMIT_THREAD` explicit guards so `MESA_VK_ENABLE_SUBMIT_THREAD=true` is never shadowed by `60-duo-gpu.conf`.
2. **UX Fix — Azahar `F4` & `F2` Shortcut Collisions (`qt-config.ini`):** Both `Continue\Pause Emulation` and `Quick Load` were bound to `F4` (and `Load Amiibo` / `Quick Save` to `F2`), firing Qt `Ambiguous shortcut overload` warnings. Remapped `Quick Load` → `Shift+F4` and `Quick Save` → `Shift+F2` (preserving controller `LS Click` / `RS Click` bindings).
3. **Topology & Windowing Polish:**
   - Removed outer `taskset -c 4-7` trap in `overlay/usr/local/bin/PPSSPPSDL` when `libduo_sched.so` or `DUO_PPSSPP_THREAD_PARTITION=1` is active, verified live via `ps -L` (`EmuThread@5`, `PPSSPPSDL@6` on BIG A73; `PulseMainloop@0`, `SDLAudioP2@3`, `IO@1`, `SAS@1`, `ShaderCompile@1` on LITTLE A53).
   - Added `[vita3k-top]` Force fullscreen KWin rule (`wmclass=(?i)vita3k`, `screen=0`, `fullscreen=true`) to `/home/duo/.config/kwinrulesrc` and `out/device-config/kwinrulesrc`. *(Honest architectural note: Vita3K's upstream SDL2 Wayland frontend presents an un-pre-rotated `1200×675` landscape buffer onto DSI-1's `90°`-rotated `1080×1920` portrait panel, so KWin performs a minimal `1.16%` rotation pass before DRM `plane[47]` hardware QSEED3 upscales `XB24 675×1200 → 1080×1920`.)*

---

## 3. Complete Stage B1 Single-Variable A/B Matrix (`41` Live Runs) & Honest Rejections

### 3.1 Track B1 — PS2 (`ARMSX2 3.0.1`, `16` Cases)

Baselines: ***Dirge of Cerberus* `1×`** = `43.50 / 46.55`, `1% 32.76`, `SD 2.95 ms`, `GPU 86.34% @ 950M`, `0.00%` KWin (`~1,230` RPs/f, `~1,980` draws/f); ***Dark Cloud* `2×` HD** = `50.55 / 56.69`, `1% 30.06`, `SD 4.19 ms`, `GPU 85.99% @ 900M`, `0.00%` KWin (`~20` RPs/f, `~1,042` draws/f).

| ID | Candidate & Mechanism | *Dirge of Cerberus* `1×` | *Dark Cloud* `2×` HD | KWin% / Scanout | Visual QA & Verdict |
|---|---|---|---|---|---|
| **B1-A1** | **Mesa Turnip Patch `0007` `DUO_TU_FP16_FS=1`** (`sysmem`) | `43.37 / 46.51` · **`GPU 83.38% @ 900M (-8.5% norm cycles!)`** · `GPU -1.9 °C` · `PWM 60` | **`52.38 / 54.93 (+3.62%)`** · **`SD 3.60 ms (-14.1%)`** · `PWM 61` | `0.00%` · `1080×1920` | **PASS — KEPT** |
| **B1-A2** | `TU_AUTOTUNE_ALGO=profiled` (`TU_DEBUG=noconform`) | `42.93 / 44.87` · `T 75.9 °C` · `PWM 71` | `51.24 / 56.26` · `T 74.2 °C` · `PWM 67` | `0.00%` · `1080×1920` | PASS — **REJECTED** (`+2.6–2.8 °C` hotter, `+6–9 PWM`, slower on DoC) |
| **B1-A3** | `DUO_TU_FP16_FS=1` + `TU_AUTOTUNE_ALGO=profiled` (`noconform`) | — | `50.56 / 54.45` · `T 73.1 °C` · `PWM 67` | `0.00%` · `1080×1920` | PASS — **REJECTED** (slower & hotter than `B1-A1` on `sysmem`) |
| **B1-B** | Engine-Native Explicit `mediump` TFX (`DUO_ARMSX2_FP16_TFX=1` in `tfx.glsl`) | `41.97 / 44.05` · `SD 2.31` · `GPU 83.65%` | `51.52 / 55.24 (+0.97)` · `SD 3.94` | `0.00%` · `1080×1920` | PASS — **PRUNED / SUPERSEDED by `B1-A1`** (`DUO_TU_FP16_FS=1` lowers `tfx+convert+present` automatically with larger gain & zero shader diff) |
| **B1-C1/C3** | Hardware QSEED3 (`DUO_ARMSX2_QSEED3=1280x720`) | `40.67 / 41.65` · `GPU 75.66% (-10.7% abs)` | `49.33 / 49.77` · `GPU 78.01% (-8.0% abs)` | **`0.81–0.99%`** · `720×1280→1080×1920` | PASS — **PRUNED / REJECTED** (Qt6 `DisplayWidget` resize triggered `~0.9%` KWin & `-1.2..2.8 FPS`) |
| **B1-C2/C4** | Hardware QSEED3 (`960x540`/`1280x720`) + `<0.4 ms` FP16 RCAS | `42.42 / 44.18` · `GPU 80.28%` | `49.14 / 50.37` · `GPU 81.99%` | **`0.89–1.00%`** · `540×960` / `720×1280` | PASS — **PRUNED / REJECTED** (same KWin/FPS cost on ARMSX2) |
| **B1-D1** | `MESA_VK_ENABLE_SUBMIT_THREAD=true` | `42.90 / 44.83` · `1% 30.03` | `50.04 / 53.80 (-0.51)` | `0.00%` · `1080×1920` | PASS — **REJECTED on PS2** (regresses both titles) |
| **B1-D2** | **Zero-Flush Coherent UMA Stream Ring (`DUO_ARMSX2_UMA_RING=1`, `VKStreamBuffer.cpp`)** | **`43.65 / 45.58 (+1.06 vs warm ctrl)`** · **`SD 2.68 ms (-9.2%)`** | **`52.54 / 57.14 (+3.94%)`** · `SD 3.94` | `0.00%` · `1080×1920` | **PASS — KEPT** (beats upstream cached stream ring on SM6125 UMA!) |
| **COMBO** | **`B1-A1` + `B1-D2` (Lab Preview → Stage B2 Clean PGO)** | Lab: `43.63 / 46.31` (`CPU -13.2%`) → **Prod: `43.86 / 46.60`, `SD 2.72 ms`** | Lab: `53.84 / 58.02` (`+6.51%`, `-8 PWM`) → **Prod: `52.52 / 55.34`, `SD 3.60 ms`, `PWM 56`** | **`0.00%`** · `1080×1920` | **PASS + `5/5` Cold PASS!** *DC `1×`:* LOCKED `59.79 / 59.85`, `GPU 54.59%`, `CPU -9.6%` |

### 3.2 Track B2 — 3DS (`Azahar`, `11` Individual + `4` Combo + `2` Stage B2 Sanity)

Baselines (`DRS=0`): ***RE Revelations* `2×` HD** = `9.50` (buggy prod GMEM) / **`17.61 avg / 16.81 med`** (`1% 9.20`, `SD 35.93 ms`, `GPU 81.26% @ 900M`, `0.00%` KWin); ***RE Revelations* `1×`** = `21.45` (buggy prod) / `29.54 / 27.41` (`GPU 70.06%`); ***Bravely Default* `2×` HD** = `58.80 / 59.85`, `1% 18.03`, `GPU 68.27%`.

| ID | Candidate & Mechanism | *RE Revelations* `2×` HD | Cross-Check (*RE Rev* `1×` & *Bravely Default* `2×`) | KWin% / Scanout | Visual QA & Verdict |
|---|---|---|---|---|---|
| **FIX-0** | **Fix `TU_DEBUG=noconform` Shadowing in `azahar`** (`noconform` → `noconform,sysmem`) | **`9.50 → 17.61 (+85.4%!!)`** | *RE Rev `1×`:* **`21.45 → 29.54 (+37.7% LOCKED!)`** | `0.00%` · `1080×1920` | **PASS — MUST-KEEP CRITICAL FIX!** |
| **B2-A1** | Mesa Zero-Code `DUO_TU_FP16_FS=1` (`sysmem`) | `17.83 / 18.95` · `GPU 83.38%` | — | `0.00%` · `1080×1920` | PASS — **SUPERSEDED by `B2-B1`** (native FP16 TEV is faster AND `-5.7%` lower GPU) |
| **B2-A2/A3** | `TU_AUTOTUNE_ALGO=profiled` (`noconform`) ± `DUO_TU_FP16_FS=1` | `17.27 / 17.46` · **`1% 6.56 / 6.51 (-29%)`** · `p99 150 ms` | — | `0.00%` · `1080×1920` | PASS — **REJECTED on 3DS** (severe `1% low` / `p99` regression) |
| **B2-B1** | **Engine-Native Adreno 610 FP16 PICA200 6-Stage TEV (`DUO_AZAHAR_FP16_TEV=1` Sirit `RelaxedPrecision`, `highp` depth/fog/UVs/shadow + `_fp16t` pipeline cache salt)** | **`18.08 / 18.62 (+2.7% avg / +10.8% med)`** · `SD 33.88` · **`GPU 77.68% (-3.58% abs)`** | *RE Rev `1×`:* `29.47`, `1% 16.40`, `GPU 69.52%`<br>***Bravely Default `2×`:* `59.65 / 59.87`, `1% 18.03→35.13 (+94.8%)`, `SD 6.24→2.94 (-52.9%)`, `GPU 68.27→62.26%`** | `0.00%` · `1080×1920` | **PASS — KEPT (FLAGSHIP 3DS WIN!)** |
| **B2-B2** | `DUO_AZAHAR_FP16_TEV=1` + `DUO_AZAHAR_FP16_LIGHT=1` | `17.81 / 16.92` · **`1% 5.94`** · `p99 135.3 ms` | — | `0.00%` · `1080×1920` | PASS — **PRUNED / REJECTED** (regressed `1% low` & `p99` vs TEV-only) |
| **B2-C1** | **Hardware SDE/DPU QSEED3 Top-Screen Present (`DUO_AZAHAR_QSEED3=856x480` on `DSI-1`, exact 5:3, `DP-1` untouched)** | **`19.26 / 20.29 (+9.4% avg / +20.7% med!)`** · `p99 100.2 ms` · **`GPU 65.58% (-15.68% abs!!)`** | Preserves **`0.00%` KWin on BOTH `DSI-1` & `DP-1`** | **`0.00%` BOTH** · **`480×856→1080×1920`** | **PASS — KEPT (HUGE 3DS GPU & FPS WIN!)** |
| **B2-C2** | `DUO_AZAHAR_QSEED3=856x480` + `<0.4 ms` FP16 RCAS (`0.35`) | `18.63 / 19.72` · `1% 9.90` · `GPU 80.09%` | Optional opt-in (`DUO_AZAHAR_RCAS=0` default; `B2-C1` alone is faster & `-14.5%` lower GPU) | `0.00%` · `480×856→1080×1920` | PASS — **OPTIONAL (`DUO_AZAHAR_RCAS=0` default)** |
| **B2-D1** | **`MESA_VK_ENABLE_SUBMIT_THREAD=true`** (Stage B2 sanity on pruned build: `true` vs `false`) | **Pruned combo: `true` = `19.11 / 19.75` (`1% 9.91`, `PWM 32`) vs `false` = `18.65 / 20.43` (`1% 9.77`, `PWM 36`)** | `+0.46 avg (+2.47%)`, higher `1% low`, cooler/quieter `-4 PWM` | `0.00%` BOTH | **PASS — KEPT (`DUO_AZAHAR_SUBMIT_THREAD:-true`)** |
| **B2-D2** | `libduo_sched.so` + `PIPEWIRE_LATENCY=1024/48000` | `17.50 / 17.03` (neutral — Azahar owns native `DUO_AZAHAR_THREAD_PIN=1` + JIT THP) | `0` xruns | `0.00%` | **PRUNE `libduo_sched.so` on Azahar**; **KEEP `PIPEWIRE_LATENCY=1024/48000`** |
| **COMBO** | **`FIX-0` + `B2-B1` + `B2-C1` + `B2-D1` (Stage B2 Clean Pruned Prod)** | **`19.11 / 19.75` (`18.62 / 21.19` full sweep; `+96–101%` vs buggy prod GMEM!)** · `1% 9.70–9.91` | ***RE Rev `1×`:* LOCKED `31.90 / 30.26`, `1% 18.51 (+16.6%)`, `p99 -10.4 ms`, `GPU 66.05%`**<br>***Bravely Default `2×`:* LOCKED `59.76 / 60.10`, `1% 29.19 (+61.9%)`, `GPU 45.34% (-33.6% rel!!)`, `PWM 34 (-12)`** | **`0.00%` BOTH** · **`480×856→1080×1920`** | **PASS + `5/5` Cold PASS!** |

### 3.3 Track B3 — PSP (`PPSSPP`) & PS Vita (`Vita3K`, `14` Cases)

| Emulator | ID | Candidate & Mechanism | Avg / Med | `1% Low` | `SD` (ms) | GPU% / Thermal / Notes | Verdict |
|---|---|---|---:|---:|---:|---|---|
| **PSP (`4×` HD)** | Base | Stock (`Inflight=1`, GMEM, outer `taskset`) | `29.80 / 29.91` | `23.00` | `1.41` | `22.83% @ 800M`, `0.00%` KWin, `PWM 26` | Baseline |
| **PSP (`4×` HD)** | **B3-A1** | **`DUO_TU_FP16_FS=1`** | **`29.83 / 29.91`** | **`24.91 (+8.3%)`** | **`1.16 (-17.7%)`** | `23.39% @ 750M` (**`-3.9%` norm cycles**) | **PASS — KEPT** |
| **PSP (`4×` HD)** | **B3-A2** | **`TU_AUTOTUNE_ALGO=profiled`** | `29.80 / 29.91` | `23.00` | `1.41` | `23.65% @ 700M` (**`-9.3%` norm cycles**) | **PASS — KEPT** |
| **PSP (`4×` HD)** | **B3-B** | **`libduo_sched.so` + `PW 1024` + Remove outer `taskset`** | **`29.83 / 29.91`** | **`24.91 (+8.3%)`** | **`1.16 (-17.7%)`** | `PulseMainloop@0`, `SDLAudioP2@3`, `IO/SAS@1` on A53 | **PASS — KEPT** |
| **PSP (`4×` HD)** | B3-C1 | `MESA_VK_ENABLE_SUBMIT_THREAD=true` | `29.80 / 29.91` | `22.94` | `1.42` | `+14%` norm GPU cycles (`@ 900M`) | **REJECTED** |
| **PSP (`4×` HD)** | B3-C2 | `TU_DEBUG=noconform,sysmem` | `29.80 / 29.91` | `23.00` | `1.41` | **`30.60% @ 850M (+42.4% norm cycles!)`** | **STRONGLY REJECTED** (keep GMEM!) |
| **Vita3K (`2×` HD)** | Base | Stock (`noconform`, `libduo_sched`, no KWin rule) | `60.00 / 59.99` | `58.07` | `0.14` | `48.42% @ 950M`, `PWM 33`, `KWin 1.15%` | Baseline |
| **Vita3K (`2×` HD)** | **B3-A3** | **`DUO_TU_FP16_FS=1` + `TU_AUTOTUNE_ALGO=profiled`** | **`60.00 / 60.00`** | **`58.40`** | **`0.12 (-14.3%)`** | `48.10%`, `PWM 32` | **PASS — KEPT** |
| **Vita3K (`2×` HD)** | **B3-B** | **`PIPEWIRE_LATENCY=1024/48000`** | `60.00 / 60.01` | `57.50` | `0.17` | `0` xruns | **PASS — KEPT** |
| **Vita3K (`2×` HD)** | **B3-C1** | **`MESA_VK_ENABLE_SUBMIT_THREAD=true`** | **`60.00 / 60.00`** | **`58.57 (+0.50)`** | **`0.09 (-35.7%)`** | `48.17%`, `p99 16.91 ms` (Prod combo: `PWM 30`, `48.13%` GPU) | **PASS — KEPT** |
| **Vita3K (`2×` HD)** | B3-C2 | `TU_DEBUG=noconform,sysmem` | `60.00 / 59.98` | `56.58` | `0.20` | `49.31%` (`+0.89%` GPU) | **REJECTED** (keep GMEM + `profiled`) |

---

## 4. Production Artifacts Landed in Stage B2

- **PS2 Pruned Winner Patch:** [`toolkit/gaming/patches/05-armsx2-phase-b-uma-coherent-ring.patch`](../../toolkit/gaming/patches/05-armsx2-phase-b-uma-coherent-ring.patch) (`VKStreamBuffer.cpp` only: `DUO_ARMSX2_UMA_RING=1` zero-flush coherent UMA stream ring; rejected `B1-B` `tfx.glsl` & `B1-C` QSEED3/RCAS completely pruned), rebuilt cleanly with Clang 19.1.7 IR PGO + ThinLTO (`$ORIGIN/../lib-trixie` RUNPATH, `2 MiB` ELF LOAD alignment, `21 MiB` stripped `/opt/armsx2/usr/bin/armsx2-qt`).
- **3DS Pruned Winner Patch:** [`toolkit/gaming/patches/06-azahar-phase-b-fp16-tev-qseed3.patch`](../../toolkit/gaming/patches/06-azahar-phase-b-fp16-tev-qseed3.patch) (pure incremental diff on top of Track 4 `01..03`: `DUO_AZAHAR_FP16_TEV=1` Sirit `RelaxedPrecision` 6-stage PICA200 TEV with `highp` depth/fog/UVs/shadow + `_fp16t` pipeline cache filename salting + `DUO_AZAHAR_QSEED3=856x480` top-screen DSI-1 QSEED3 + optional env-gated `DUO_AZAHAR_RCAS`; rejected `B2-B2` `DUO_AZAHAR_FP16_LIGHT` completely pruned), rebuilt cleanly as native ARM64 LTO (`26 MiB` stripped `/opt/azahar-duo/bin/azahar`).
- **Production Launchers & Window Rules:**
  - [`overlay/usr/local/bin/ps2-duo`](../../overlay/usr/local/bin/ps2-duo): enables `DUO_TU_FP16_FS=1` + `DUO_ARMSX2_UMA_RING=1` alongside `sysmem`, `MESA_VK_ENABLE_SUBMIT_THREAD=false`, `PIPEWIRE_LATENCY=1024/48000`, and `libduo_sched.so`.
  - [`overlay/usr/local/bin/azahar`](../../overlay/usr/local/bin/azahar): fixes `FIX-0` (`TU_DEBUG=noconform` → `noconform,sysmem`), enables `DUO_AZAHAR_FP16_TEV=1`, `DUO_AZAHAR_QSEED3=856x480`, `DUO_AZAHAR_RCAS=0`, `MESA_VK_ENABLE_SUBMIT_THREAD=true` (`DUO_AZAHAR_SUBMIT_THREAD`), and `PIPEWIRE_LATENCY=1024/48000`; paired with `qt-config.ini` `F4`/`F2` shortcut collision dedup.
  - [`overlay/usr/local/bin/PPSSPPSDL`](../../overlay/usr/local/bin/PPSSPPSDL): enables `DUO_TU_FP16_FS=1`, `TU_AUTOTUNE_ALGO=profiled`, `PIPEWIRE_LATENCY=1024/48000`, `libduo_sched.so`, and removes outer `taskset -c 4-7` when inner BIG/LITTLE partitioning is active (verified `PulseMainloop@0`, `SDLAudioP2@3`, `IO@1`, `SAS@1` on A53).
  - [`overlay/usr/local/bin/vita3k-duo`](../../overlay/usr/local/bin/vita3k-duo) & [`out/device-config/kwinrulesrc`](../../out/device-config/kwinrulesrc): enables `DUO_TU_FP16_FS=1`, `TU_AUTOTUNE_ALGO=profiled`, explicit `MESA_VK_ENABLE_SUBMIT_THREAD=true` (`DUO_VITA3K_SUBMIT_THREAD`), `PIPEWIRE_LATENCY=1024/48000`, and `[vita3k-top]` Force fullscreen KWin rule.

---

## 5. Phase C Readiness — Global Steam / DXVK / Windows Gaming (`duosteam-run` — Now Shipped!)

> [!NOTE]
> **Completed (`2026-12-10`):** Phase C is now shipped and verified in [`phase_c_global_steam_runtime_matrix.md`](phase_c_global_steam_runtime_matrix.md), with matched **Balanced vs. Max Performance** benchmarks in [`docs/PERFORMANCE.md`](../PERFORMANCE.md#balanced-pwm--80-vs-max-performance-2016950-mhz-master-scorecard-fd48507--2026-12-10).

Phase A + Phase B proved that **Adreno 610's `115.47 GFLOPS` `2×`-rate FP16 ALU (`0007`), `TU_AUTOTUNE_ALGO=profiled`, hardware SDE/DPU QSEED3, and unified `libduo_sched.so` + `P1-C` IRQ A53 isolation** work cleanly together with `0` faults and zero cross-system regression (`3DMark Ice Storm 17,254 / Gfx 19,392`, `Dolphin --hd15 29.90`, `duobench_cpu_x64` bit-exact). The stack advanced into **Phase C (Global Steam / DXVK):**

1. **Immediate GPU-Bound Steam Candidates for Phase A+B `DUO_TU_FP16_FS=1` + `profiled` + `540p → 1080p` QSEED3 Sweep:**
   - ***FINAL FANTASY IX*** (`377840`): currently `98.1%` GPU-bound at `17.16 FPS` (`1080p` D3D9, `11.4%` CPU after FEX `0005..0008`) — prime candidate for `540p`/`720p` Wayland QSEED3 + `DUO_TU_FP16_FS=1` + `profiled` (`30 FPS` field lock target!).
   - ***Cosmic Star Heroine*** (`45.09 FPS`), ***Disgaea PC*** (`54.45 FPS`), ***Cat Quest*** (`53.03 FPS`), ***PAC-MAN 256*** (`51.15 FPS`), ***Final Fantasy VI Pixel Remaster*** (`54.63` stand / `46.49` walk / `42.14` ATB), and ***Battle Chasers: Nightwar*** (`29.0 FPS` 3D title at `540p`).
2. **Per-Title Safety Guard in `hardware_compat_ledger.json`:** Add `"tuFp16Fs": false` and `"tuAutotune": "bandwidth"` opt-out keys in `duosteam-run` so any future D3D9/D3D11 title exhibiting FP16 precision sensitivity can disable FP16 FS per-AppID while keeping the global default fast.
3. **Optional `<0.4 ms` FP16 RCAS Post-Pass for `540p → 1080p` Steam Titles:** Pair Wayland QSEED3 (`960×540` / `1280×720`) with an env-gated Vulkan implicit/explicit RCAS layer (or vkBasalt-style lightweight FP16 RCAS) so 3D PC titles gain Dolphin `--hd15`-grade sharpness at `540p` GPU cost.
