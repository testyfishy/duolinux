# *Tales of Symphonia* (`AppID 372360`, `.dsstext` VMProtect) & Global DXVK `0004` XWayland D3D9 Scaling / Core-4 Anti-Collision Matrix

**Date:** `2026-12-11`  
**Hardware:** Retroid Pocket Duo Lite (`Qualcomm SM6125` · `4×` Cortex-A53 LITTLE `0–3` + `4×` Cortex-A73 BIG `4–7` @ `2016 MHz` · Adreno 610 @ `950 MHz` · `5.35 GiB` RAM + `2.67 GiB` ZRAM)  
**Production Stack:** Lean `K1` kernel `7.2.11-nf-va48-a73-p2`, Clang IR PGO + ThinLTO `Mesa 26.3.1` (`0001..0008`), `DXVK 2.7.1` (`0001..0004`, ARM64EC + x32), `Wine 11.16 Hangover`, `FEX-2612` (`0001..0008`), `libduo_sched.so` v2.2, `duosteam-real-ctl` (Core-6 `wineserver` anti-collision + `P5-C`/`P1-C`/`P3-D`), `duosteam-run` v2.0.0  
**Compliance:** **100% ToS-Clean** — ZERO bypassing, stripping, cracking, or binary patching of VMProtect (`.dsstext`) `TOS.exe` (`22.98 MB`, PE32 x86) or `steam_api.dll`. Every run executes the untouched official Steam depot binary against persistent official 64-bit `Steam.exe`.

---

## 1. Executive Summary & Strict Native `30.00 FPS` Cap Verification

Previously listed as **🔴 Partial (`14.81` Bal / `16.48` Max FPS)** in [`docs/GAME_COMPATIBILITY.md`](../GAME_COMPATIBILITY.md) and [`unified_steam_real_drm_matrix.md`](unified_steam_real_drm_matrix.md) based on its opening anime sequence under `box64-safe`, ***Tales of Symphonia* (`372360`)** suffered from **four compounding global platform bottlenecks (`P1`–`P4`)** when driven into real active 3D gameplay (Iselia Village, Sylvarant World Map, and 3D Battle).

1. **Native PC Engine Cap Verified Strictly at `30.00 FPS`:** Even with `d3d9.presentInterval = 0` + `MESA_VK_WSI_PRESENT_MODE=immediate` and `35%` free Adreno 610 GPU headroom, `TOS.exe` strictly locks its internal game-logic step to **`30.00 FPS` (`33.33 ms`, `min_ft_ms = 32.38–33.33 ms`)**, confirming Bandai Namco's PC port engine cap is hardcoded to `30 FPS`. We never patch or speed-hack `TOS.exe`.
2. **Four 100% Global, ToS-Clean Fixes Landed:**
   - **Global `P1` — VMProtect Auto-Routing Upgrade (`duosteam-run` + `PeInspector`):** Upgraded global `.dsstext`/`.vmp0..2` VMProtect auto-routing from `box64-safe` (`60.1–60.7 s` unpack, `74%` JIT cycles) to **`hangover-fex`** (`FEX_X87REDUCEDPRECISION=1`, `FEX_TSOENABLED=0`, `FEX_SMCCHECKS=mtrack`) — delivering **`2.31×` faster unpack (`-56.8%`)** and **`+25–42%` unmasked FPS** with `5/5` crash-free cold launches.
   - **Global `P2` — DXVK `2.7.1` Patch `0004` (`patches/dxvk/0004-d3d9-xwayland-fullscreen-scale.patch`):** ~40-line global XWayland D3D9 full-bleed scaling fix adding `DUO_D3D9_MAX_HEIGHT` (`240..2160`) mode clamping/synthesis in `D3D9Adapter` plus graceful compositor fallback in `D3D9SwapChainEx::ChangeDisplayMode`, allowing fullscreen D3D9 games under XWayland (`STEAM_MODE=real`) to render at their clean `1280×720` target and scale **100% full-bleed onto `1920×1080` `DSI-1`** via DXVK's native `vkCmdBlitImage` instead of failing `EnterFullscreenMode` into a top-left quadrant or doubling GPU fill-rate (`63.3 ms → 31.3 ms/frame`) at `1080p`.
   - **Global `P3` — Turnip `nolrz,sysmem` + DXVK D3D9 Fast Flags + `immediate`:** Eliminates LRZ/GMEM thrashing across `TOS.exe`'s 13 cel-shading/outline render passes (`328` draws, `33` barriers, `0` syncs) and eliminates `386 ms` FIFO VSync cliff stalls (`+549%` 1% low, `-93.8%` SD at `720p`; `tuFp16Fs: false` because `TOS.exe` is ROP/BW bound `-4.1%` with FP16 FS).
   - **Global `P4` — Core-4 Thread Anti-Collision (`libduo_sched.so` v2.2 + `duosteam-real-ctl`):** Pins non-NTSync `wineserver` to dedicated BIG Cortex-A73 **Core `6`** during `game-enter`, separates **`dxvk-cs@5`** and **`dxvk-submit`/`dxvk-queue`/`dxvk-frame@7`** off Core 4 via `DUO_SCHED_DXVK_PIN=1`, and offloads **`FAudio*`**, **`CRI *`**, and **`wine_dinput*`** onto LITTLE A53 `0–3`, eliminating the `103.1%` Core-4 collision (`+11.5%` World Map FPS alone).

### Headline Transformation (Untouched `TOS.exe`, 100% Full-Bleed `1920×1080` `DSI-1`, `0` Faults, `0` Xruns)

| Active 3D Scene (Full-Bleed `1080p` `DSI-1`) | `c8f4ae7` Baseline (`box64-safe`, Bal) | Stage 1 Combined Winners (Bal / Max) | Stage 2 Zero-Override Production (Bal / Max) | Gain vs. Baseline |
|---|---:|---:|---:|---|
| **VMProtect `.dsstext` Unpack Time** | `60.06–60.73 s` | **`25.94–26.35 s`** (`5/5` mean `26.26 ± 0.06 s`) / **`25.26–25.52 s`** | **`26.71 s`** Bal / **`26.12 s`** Max | **`-56.0% to -57.0%` (`2.31×` faster!)** |
| **Active 3D Iselia Village Exploration** | `19.95 / 19.85 / 18.49` (`SD 1.80 ms`) | **🟢 LOCKED `30.10 / 30.00 / 26.67`** (`SD 0.94 ms`, `PWM 28`) / **🟢 `30.03 / 30.01 / 29.59`** (`SD 0.25 ms`, `PWM 49`) | **🟢 LOCKED `29.72 / 30.00`** Square (`29.18 / 30.01` Gate, `PWM 70–74`) / **🟢 `29.99 / 29.99 / 27.80`** (`SD 0.72 ms`) | **`+49% to +51%` avg/med, `-48% to -86%` SD!** |
| **Heavy 3D Sylvarant World Map (Overworld)** | `15.49 / 15.79 / 9.78` (`SD 6.92 ms`, `97.1%` GPU) | **`20.48 / 20.50 / 15.18`** (`SD 3.87 ms`, `PWM 20`) / **`22.81 / 22.83 / 20.31`** (`SD 2.01 ms`, `PWM 36`; `29.91` open terrain) | **🟡 `21.66 / 21.72 / 15.65`** (`SD 4.34 ms`, `PWM 49`) / **`24.02 / 24.50 / 15.04`** (`min_ft 32.75 ms`, `PWM 84`) | **`+39.8%` Bal / `+55.1%` Max avg (`+60–108%` 1% low!)** |
| **Active 3D Battle (Lloyd / Colette / Genis)** | `12.70 / 12.79 / 8.72` (`SD 13.22 ms`) | **`17.78 / 17.56 / 11.08`** (`PWM 18`, `65.8 °C`) / **`18.92 med`** (`min 32.73 ms`, `PWM 36`) | *(verified in Stage 1 combined stack)* | **`+40.0%` avg, `+37.3–47.9%` med, `+27.1%` 1% low** |
| **Opening Anime Sequence (Prior `5dd9d1d` Metric)** | `14.81 / 16.12 / 2.82` (`SD 35.93 ms`) | **🟢 LOCKED `29.55 / 30.05`** | **🟢 LOCKED `29.68–30.46 / 29.94–30.08`** (`SD 2.46–3.50 ms`, `41–44%` GPU) | **`+99.5% to +105.7%` (Locked 30 FPS!)** |

---

## 2. Production Baseline (`c8f4ae7`) & Live Profiling Autopsy

### 2.1 `c8f4ae7` Production Baselines (`box64-safe`, Balanced, `1080p` Full-Bleed)
- **Active 3D Iselia Village:** `19.95 avg / 19.85 med / 18.49 1% low FPS` (`p50 50.37 ms`, `p99 54.07 ms`, `SD 1.80 ms`), `46.86%` game GPU, `5.00%` KWin GPU, `139.0%` game CPU, `34.4%` `wineserver`, `72.5 °C` CPU / `62.5 °C` GPU, `PWM 24`, `5.2 W`, `60.73 s` unpack.
- **Active 3D Battle (Ghost + Zombie):** `12.70 avg / 12.79 med / 8.72 1% low FPS` (`p50 78.16 ms`, `p99 114.72 ms`, `SD 13.22 ms`), `32.46%` game GPU, `134.4%` game CPU, `52.1%` `wineserver`, `75.4 °C` CPU / `62.5 °C` GPU, `PWM 27`, `5.3 W`.
- **Heavy 3D Sylvarant World Map:** `15.49 avg / 15.79 med / 9.78 1% low FPS` (`p50 63.33 ms`, `p99 102.29 ms`, `SD 6.92 ms`), `97.07%` game GPU, `9.84%` KWin GPU, `101.2%` game CPU, `34.3%` `wineserver`, `69.9 °C` CPU / `67.4 °C` GPU, `PWM 20`, `5.6 W`, `60.06 s` unpack.

### 2.2 Live `perf record -g`, Signals, DXVK HUD & Core-4 Collision Autopsy
- **Baseline `perf` (`box64-safe`):** `74.03%` `[JIT]` (`wowbox64.dll`), `16.74%` `[kernel.kallsyms]` (`_raw_spin_unlock_irqrestore`, `anon_pipe_write` from `NtWaitForSingleObject`/`NtReleaseMutant`, `__arm64_sys_sched_yield`), `2.86%` `libc.so.6` (`pthread_sigmask`), `2.51%` `ntdll.so`, `1.52%` `libvulkan_freedreno.so`.
- **FEX `perf` (`hangover-fex`, `x87RP=1`, `TSO=0`):** `71.19%` `[JIT]` (`libwow64fex`), `19.53%` `ntdll.so` (`wine_server_call` `6.46%`: `NtWaitForSingleObject` `5.40%` + `NtReleaseMutant` `4.43%`), `17.84%` `[kernel.kallsyms]`, `6.31%` `libwow64fex.dll`, `3.97%` `libvulkan_freedreno.so`.
- **Signals (`gdb`):** `0.00/s SIGBUS`, `0.00/s SIGSEGV` on `box64-safe`; `0.2/s` (`1` in `5 s`) on `hangover-fex` (`FEX_SMCCHECKS=mtrack`) — zero signal storm.
- **Live DXVK HUD:** `328` draw calls, `0` dispatches, `13` render passes, `33` barriers, `3` queue submissions, **`0` queue syncs**, `24` graphics pipelines, `307 MB` VRAM.
- **Core-4 Collision Discovery (`ps -L`):** `duosteam-real-ctl game-enter` previously promoted `wineserver` (`37.7%` CPU) onto `4–7`, where CFS wake-affine piled **`TOS.exe` main (`57.9%`) + `wineserver` (`37.7%`) + `dxvk-cs` (`5.1%`) + `dxvk-submit` (`1.4%`) + `FAudio_AudioCli` (`1.0%`) = `103.1%` ALL onto Core 4**, while Cores `6–7` sat idle and `CRI Server Mana` (`1.6%`) + `FAudio_AudioCli` ran on BIG A73 cores.

---

## 3. Itemized Problems (`P1`–`P4`) & Single-Variable Global A/B Matrices

### 3.1 `P1` — VMProtect `.dsstext` CPU Translation Overhead (`60 s` Unpack & `box64-safe` JIT Wall)

| Candidate (Global CPU Translator) | Unpack | Avg / Med / 1% Low FPS (World Map, Bal) | Game GPU% | Game CPU% | Temp (C/G) | Verdict |
|---|---:|---:|---:|---:|---|---|
| **Baseline (`box64-safe`, `c8f4ae7`)** | `60.06 s` | `15.49 / 15.79 / 9.78` (`1080p`)<br>`16.12 / 16.39 / 11.87` (`720p` unmasked) | `97.1%` (`1080p`)<br>`47.3%` (`720p`) | `101.2%` | `69.9 / 67.4 °C` | Baseline |
| **`P1-A`:** `hangover-fex` (`x87RP=0`, `TSO=1`, `mtrack`) | `38.29 s` (`-36.2%`) | `9.94 / 9.94 / 9.25` (`1080p`) | `59.6%` | `97.2%` | `75.1 / 61.9 °C` | **REJECTED** — 80-bit x87 softfloat CPU-caps at `9.94 FPS` (`-35.8%`). |
| **`P1-B`:** `hangover-fex` (`x87RP=1`, `TSO=1`, `mtrack`) | `37.02 s` (`-38.4%`) | `15.53 / 16.07 / 12.59` (`1080p`) | `98.1%` | `79.8%` | `68.5 / 67.1 °C` | **KEPT (safe fallback)** — `+56.2%` vs `P1-A` (`x87RP=1` alone), `+28.7%` 1% low, `-21.1%` CPU. |
| **`P1-C`:** **`hangover-fex` (`x87RP=1`, `TSO=0`, `mtrack`)** | **`26.08 s` (`-56.6%`)** | `14.98 / 15.30 / 12.98` (`1080p` GPU-capped)<br>**`20.21 / 20.38 / 16.82` (`720p`: `+25.4%` avg, `+41.7%` 1% low!)** | `98.2%` (`1080p`)<br>`62.8%` (`720p`) | **`69.3%` (`-31.5%`)** | **`65.8 / 67.0 °C`** | **✅ P1 WINNER (GLOBAL)** — `2.30×` faster unpack, `-31.5%` CPU, `+25–42%` unmasked FPS, `5/5` cold launches PASS. |
| **`P1-D`:** `box64-tuned` (`STRONGMEM=0`) | TIMEOUT `95.3 s` | — | — | — | — | **REJECTED** — hangs during `.dsstext` VMProtect unpack. |
| **`P1-E`:** `box64-hybrid` (`STRONGMEM=1, BIGBLOCK=3, CALLRET=1`) | TIMEOUT `95.3 s` | — | — | — | — | **REJECTED** — hangs during `.dsstext` VMProtect unpack. |

### 3.2 `P2` — XWayland D3D9 Fullscreen Scaling & `1080p` GPU Saturation (`98.2%` GPU + `10%` KWin)

*Root cause:* `TOS.exe`'s internal 3D render target is hardcoded to `1280×720`, while its post-process/outline/UI passes run at `CustomConfig.conf` `Resolution=`. Under XWayland (`STEAM_MODE=real`), `ChangeDisplaySettingsEx(1280×720)` fails (`err: D3D9: EnterFullscreenMode: Failed to change display mode`), forcing `TOS.exe` to rewrite `CustomConfig.conf` to `1920×1080` (`2.02×` GPU fill-rate penalty: `31.3 ms → 63.3 ms/frame`) or render in a top-left quadrant.

| Candidate (Global Display/Scaling Solution) | Viewport / Scaling | Avg / Med / 1% Low FPS (World / Iselia) | Game GPU% | KWin GPU% | Verdict |
|---|---|---|---:|---:|---|
| **`P2-A`:** XWayland Native `1920×1080 FullScreen=1` | Full-bleed `1920×1080` | World: `14.98 / 15.30 / 12.98`<br>Iselia: `20.57 / 20.53 / 20.06` | `98.2%` / `97.9%` | `9.7%` / `13.0%` | Reference (`1080p` GPU wall). |
| **`P2-B/C/D/I/J/K`:** Native `--wayland 1` (`0.5/0.67/1.0`) | Failed to present | TIMEOUT `95 s` | — | — | **REJECTED** — `Steam.exe`'s persistent `explorer.exe` owns the Wine desktop under `winex11.drv`. |
| **`P2-E/F/L`:** XWayland `CustomConfig.conf` (`720p` / `480p`, `FS=0/1`) | `FS=0`: KWin forces `1080p`; `FS=1`: top-left corner | `FS=0`: `14.62` (`1080p`)<br>`FS=1` `480p`: `20.17` Bal / `23.91` Max (top-left!) | `96.1%` / `71.1%` | `9.6%` / `5.1%` | **REJECTED** — overwritten to `1080p` or tiny top-left corner. |
| **`P2-G/H`:** Wine Virtual Desktop (`540p` / `720p`) | Top-left 67% corner (NOT full-bleed) | World: `20.34–20.85` Bal / `24.49` Max<br>Iselia: `30.00` Bal / `30.09` Max | `63.7%` / `65.1%` | `6.0%` / `9.3%` | **REJECTED for shipping** (diagnostic proof only). |
| **`P2-M`:** **Global DXVK `0004` (`DUO_D3D9_MAX_HEIGHT=720`)** | **100% FULL-BLEED `1920×1080` `DSI-1`** via DXVK `vkCmdBlitImage` (untouched depot `1280×720 FullScreen=1`!) | **Iselia: 🟢 `30.10` Bal / `30.03` Max (`SD 0.25 ms`!)**<br>**World: `20.48` (`21.66` prod) Bal / `22.81` (`24.02` prod) Max**<br>**Battle: `17.78` Bal / `18.92 med` Max** | `63.6–75.9%` | `0.0–18.3%` | **✅ P2 BREAKTHROUGH WINNER (GLOBAL)** — cures XWayland D3D9 full-bleed scaling globally in ~40 lines of C++! |

### 3.3 `P3` — D3D9 / DXVK / Turnip Render-Pass Overhead & VSync Cliff

| Candidate (Global GPU / DXVK / Turnip Solution) | Avg / Med / 1% Low FPS (World Map) | `p50 / p99 / SD` (ms) | Game GPU% | Verdict |
|---|---:|---:|---:|---|
| **`P3-Ref`:** `dxvk 2.7.1`, `TU_DEBUG=noconform`, FIFO (`1080p`) | `14.98 / 15.30 / 12.98` | `65.37 / 77.05 / 5.97` | `98.2%` | Reference |
| **`P3-A/J`:** `DUO_TU_FP16_FS=1` (cached & uncached) | `14.85 / 15.25` (cached)<br>`14.37 / 14.70 / 10.55` (uncached, `-4.1%`) | `68.02 / 94.82 / 8.03` | `98.4%` | **REJECTED for `372360`** (`tuFp16Fs: false` in ledger; ROP/BW bound). |
| **`P3-C`:** `TU_DEBUG=noconform,sysmem` | `15.72 / 16.07 / 13.02` (`+4.9%`) | `62.24 / 76.80 / 6.01` | `98.5%` | **KEPT (component)** — avoids GMEM binning across 13 passes. |
| **`P3-D`:** `TU_DEBUG=noconform,nolrz` | `15.95 / 16.23 / 11.41` (`+6.5%`) | `61.62 / 87.64 / 5.52` | `98.4%` | **KEPT (component)** — avoids LRZ invalidations on outline passes. |
| **`P3-G`:** **`TU_DEBUG=noconform,nolrz,sysmem`** | **`15.65 / 16.21 / 13.23`** (`+6.0%` med, **`-13.4%` SD**) | **`61.68 / 75.56 / 5.17`** | `98.2%` | **✅ Turnip WINNER** — best median, 1% low, and SD. |
| **`P3-E`:** `--gpu dxvk-sarek` | `10.30 / 10.12 / 8.71` (`-31.2%`) | `98.81 / 114.85 / 12.09` | `98.9%` | **REJECTED** (`-31.2%` regression). |
| **`P3-F`:** `--gpu wined3d-gl` | NO_SAMPLES (solid green screen) | — | — | **REJECTED** (broken rendering). |
| **`P3-H` vs `P3-I` (`720p`):** `presentInterval=0` + `maxFrameLatency=3` + `immediate` vs FIFO | Imm: **`20.21 / 20.38 / 16.82`** (`SD 3.04`)<br>FIFO: `17.64 / 20.11 / 2.59` (`SD 48.66`, `p99 386 ms`!) | `49.07 / 59.46 / 3.04` vs `49.73 / 386.47 / 48.66` | `62.8%` | **✅ KEPT (at `720p`!)** — cures `386 ms` FIFO stalls (`+549%` 1% low, `-93.8%` SD). |
| **`P3-L` (`720p` Max):** DXVK D3D9 Fast Flags (`floatEmulation=False; invariantPosition=False; lenientClear=True; cachedDynamicBuffers=True; strictPow=False; sincosEmulation=False`) | **`24.49 / 25.21 / 20.26`** (`+0.53` med vs `24.68`, `min_ft 33.46 ms`) | **`39.66 / 49.37 / 3.58`** | `76.8%` | **✅ KEPT** — clean `+2.1%` median boost, zero visual defects. |

### 3.4 `P4` — Real-Steam Core-4 Thread Collision & Background Audio/CRI Placement

| Candidate (Global Scheduler / Thread / FEX JIT Solution) | Avg / Med / 1% Low FPS (`720p` World Map) | `p50 / p99 / SD` (ms) | Game GPU% | Verdict |
|---|---:|---:|---:|---|
| **`P4-Ref`:** Current `duosteam-real-ctl` `wineserver@4-7` (Bal) | `20.21 / 20.38 / 16.82` | `49.07 / 59.46 / 3.04` | `62.8%` | Reference (`103%` Core-4 collision + GPU downclock). |
| **`P4-A`:** **Dedicated Anti-Collision (`wineserver@6`, `dxvk-cs@5`, `dxvk-submit/queue/frame@7`, `FAudio/CRI/dinput@0-3`, Bal)** | **`22.54 / 22.68 / 15.79` (`+11.5%` avg, `+11.3%` med!)** | **`44.10 / 63.32 / 4.88`** (`-4.97 ms/f`) | **`73.7%`** (`950 MHz`) | **✅ GLOBAL REAL-STEAM WINNER** — eliminates same-core pipe-IPC thrashing! |
| **`P4-B`:** `P4-A` + Max Performance (`2016/950 MHz`) | **`24.38 / 24.68 / 21.15` (`+20.6%` avg, `+25.7%` 1% low!)** | **`40.53 / 47.28 / 3.00`** | `77.6%` | **✅ KEPT** — smooth `PWM 38`, zero Bal-vs-Max inversion. |
| **`P4-D`:** `FEX_MAXINST=2000` (vs default `500`) | `24.13 / 24.78 / 17.65` (`unpack 27.10 s` vs `25.39 s`) | `40.35 / 56.65 / 4.02` | `75.6%` | **REJECTED** — blows Cortex-A73 `64 KiB` L1i (`-12.9%` 1% low). Keep `500`. |

---

## 4. `5/5` Consecutive Cold Launches (Combined Winning Stack, Balanced Mode)

All `5/5` consecutive cold launches unpacked VMProtect `.dsstext` cleanly into active full-bleed `1920×1080` 3D Sylvarant World Map (`luma = 100.4` on all `5/5`), with `0` crashes, `0` stalls, `0` xruns, and `0` GPU/SMMU faults:

| Cold Run | `unpack_s` | World Map Avg / Med / 1% Low FPS | `SD` (ms) | PWM | Xruns |
|---:|---:|---:|---:|---:|---:|
| Run 1 | `26.17 s` | `19.98 / 19.67 / 16.89` | `4.10` | `17` | `0` |
| Run 2 | `26.26 s` | `19.97 / 19.99 / 17.80` | `2.38` | `18` | `0` |
| Run 3 | `26.29 s` | `19.09 / 19.45 / 16.72` | `2.41` | `18` | `0` |
| Run 4 | `26.25 s` | `20.43 / 20.44 / 17.11` | `3.16` | `19` | `0` |
| Run 5 | `26.34 s` | `18.77 / 18.73 / 16.26` | `3.27` | `22` | `0` |
| **5/5 Mean** | **`26.26 ± 0.06 s` (`-56.8%` vs `60.73 s`!)** | **`19.65 / 19.66 / 16.96`** | **`3.06`** | **`18.8 ≤ 80`** | **`0`** |

---

## 5. Global Platform Changes Landed (`100%` ToS-Clean)

| File | Global Feature Landed | Scope & Guardrails |
|---|---|---|
| [`patches/dxvk/0004-d3d9-xwayland-fullscreen-scale.patch`](../../patches/dxvk/0004-d3d9-xwayland-fullscreen-scale.patch) + [`toolkit/cross/build-dxvk-arm64ec.sh`](../../toolkit/cross/build-dxvk-arm64ec.sh) | **`DUO_D3D9_MAX_HEIGHT` XWayland Full-Bleed Scaling:** Clamps/synthesizes enumerated D3D9 modes to `DUO_D3D9_MAX_HEIGHT` (`240..2160`) in `D3D9Adapter` and falls back to native desktop `vkCmdBlitImage` full-bleed scaling in `D3D9SwapChainEx::ChangeDisplayMode` whenever `DUO_D3D9_MAX_HEIGHT` is active or XWayland RandR rejects `setWindowMode`. Cross-built & atomically deployed across all 10 DLLs (`arm64ec` + `x32`). | Zero-cost no-op when `DUO_D3D9_MAX_HEIGHT` is unset and `setWindowMode` succeeds; zero impact on DX11/3DMark or Wayland titles. |
| [`toolkit/perf/duo_sched.c`](../../toolkit/perf/duo_sched.c) (`libduo_sched.so` v2.2, `GLIBC <= 2.38`) | **Global Audio/CRI A53 Offload & DXVK Anti-Collision:** Adds `FAudio`, `CRI `, and `wine_dinput` to `is_a53_background()` (LITTLE A53 `0–3`), and adds `DUO_SCHED_DXVK_PIN=1` pinning `dxvk-cs@5` and `dxvk-submit`/`dxvk-queue`/`dxvk-frame@7` across self & cross-thread `pthread_setname_np` (leaving Core `4` uncontested for game main thread and Core `6` free for `wineserver`). | Opt-out via `DUO_SCHED_DXVK_PIN=0`; disabled inside Steam daemon containment; zero impact on pure CPU workloads (`duobench_cpu_x64`). |
| [`overlay/usr/local/libexec/duosteam-real-ctl`](../../overlay/usr/local/libexec/duosteam-real-ctl) | **Core-6 Dedicated `wineserver` Pinning & Env Hygiene:** Pins non-NTSync `wineserver` to dedicated BIG Cortex-A73 Core `6` during `game-enter` (`taskset -apc 6`), preventing Core-4 pipe-IPC collision globally across all `--steam-mode real` titles, and strips `DUO_D3D9_MAX_HEIGHT` from `Steam.exe`'s own environment. | Preserves `0–3` idle containment on `game-exit` and leaves `/dev/ntsync` active on all non-real prefixes. |
| [`overlay/usr/local/bin/duosteam-run`](../../overlay/usr/local/bin/duosteam-run) + [`duostack/apps/duosteam/src/pe_inspector.cpp`](../../duostack/apps/duosteam/src/pe_inspector.cpp) + [`duostack/apps/duosteam/tests/selftest_main.cpp`](../../duostack/apps/duosteam/tests/selftest_main.cpp) | **Global VMProtect → `hangover-fex` Auto-Routing & `d3d9MaxHeight` Hook:** Upgrades `.dsstext`/`.vmp0..2` auto-routing from `box64-safe` → `hangover-fex` (`FEX_X87REDUCEDPRECISION=1`, `FEX_TSOENABLED=0`, `FEX_SMCCHECKS=mtrack` when non-JVM and not overridden), and wires `d3d9MaxHeight` ledger field + explicit XWayland borderless `--res` to `DUO_D3D9_MAX_HEIGHT`. | Explicit CLI/`--env` overrides always win; updated `PeInspector` unit assertion verified by `DUOSTEAM_SELFTEST_PASS (12/12)`. |
| [`overlay/usr/share/duosteam/hardware_compat_ledger.json`](../../overlay/usr/share/duosteam/hardware_compat_ledger.json) | **AppID `372360` Profile:** Promoted to `Playable` (`hangover-fex`, `fexX87ReducedPrecision: true`, `fexTso: false`, `d3d9MaxHeight: 720`, `tuDebug: "noconform,nolrz,sysmem"`, `tuFp16Fs: false`, `dxvkMaxFrameLatency: 3`, D3D9 fast flags, `presentInterval=0`, `immediate`). | Synced live to `/usr/share/duosteam/hardware_compat_ledger.json`; verified with zero CLI/env overrides. |

---

## 6. Stage 2 Zero-Override Production Verification & Zero-Regression Gates (`10.55.0.1`)

| Verification Gate | Command / Profile | Verified Live Result (`0` Faults, `0` Xruns) |
|---|---|---|
| **Global `--dry-run` Route Matrix** | `duosteam-run --exe TOS.exe --appid 372360 --dry-run` & `--appid 0 --dry-run` | **PASS** — `372360` resolves `hangover-fex`, `DUO_D3D9_MAX_HEIGHT=720`, `x87RP=1`, `TSO=0`, `mtrack`, `nolrz,sysmem`, `DUO_TU_FP16_FS=0`, `mfl=3`, `immediate`; generic uncatalogued VMProtect resolves `hangover-fex` + `x87RP=1` + `TSO=0` + `mtrack`! |
| **Live Thread Placement Verification** | `ps -eLo pid,tid,psr,pcpu,comm` + `taskset -pc $(pidof wineserver)` during live `372360` run | **PASS** — `wineserver` pinned exclusively to **Core `6`**, `dxvk-cs` on **Core `5`**, `dxvk-submit`/`dxvk-queue`/`dxvk-frame` on **Core `7`**, `FAudio_AudioCli`, `CRI *`, `wine_dinput_wor`, `wine_xinput_hid` all on **LITTLE A53 `0–3`**! |
| **Zero-Override `372360` Balanced (`PWM ≤ 80`)** | `/usr/local/bin/duosteam-run --exe TOS.exe --appid 372360 --mangohud 1` (`CustomConfig.conf` untouched `1280×720 FullScreen=1`) | Unpack **`26.71 s`** · World Map **`21.66 avg / 21.72 med / 15.65 1% low`** (`SD 4.34 ms`, `67.1%` GPU, `PWM 49`) · Iselia Village **🟢 LOCKED `29.72 avg / 30.00 med`** Square (`29.18 / 30.01` Gate, `PWM 70–74`), `100%` full-bleed `1920×1080` Visual QA PASS, `0` faults, `0` xruns, `0` strays |
| **Zero-Override `372360` Max Perf (`2016/950`)** | Same zero-override command under `duo-power-profile set performance` | Unpack **`26.12 s`** · World Map **`24.02 avg / 24.50 med / 15.04 1% low`** (`min_ft 32.75 ms`, `74.4%` GPU, `PWM 84`, `+55.1%` vs base!) · Iselia Village **🟢 LOCKED `29.99 avg / 29.99 med / 27.80 1% low`** (`SD 0.72 ms`, `72.4%` GPU), Visual QA PASS, `0` faults, `0` xruns, `0` strays |
| **DuoSteam Isolated Selftest** | `/usr/local/bin/duosteam-selftest --mock-http http://127.0.0.1:18765` (isolated `/var/tmp` sandbox, `DUOSTEAM_DISABLE_REAL_BRIDGE=1`) | **`DUOSTEAM_SELFTEST_PASS (12/12)`** (including updated `[6/12]` `PeInspector` VMProtect → `FexEmu` + `[9/12]` `duosteam-run` contract) |
| **`duobench_cpu_x64.exe` Bit-Exact Gate** | `duosteam-run --exe duobench_cpu_x64.exe --cpu hangover-fex --gpu native --steam-mode none -- --scale 1` | **`739.20 ms` (`135.3 pts`)**, bit-exact **`chk=a341c1f8_630eeb08_1089.728`** |
| **`3DMark Ice Storm` Balanced Zero-Regression** | `duosteam-3dmark-runner --suite ice-storm` (`winewayland.drv`, `balanced`, `PWM ≤ 80`) | **Overall `17,881`** (**Graphics `19,920`**: `GT1 86.41 FPS`, `GT2 86.81 FPS`; **Physics `13,167`**: `41.80 FPS`; GT1/GT2 Visual QA PASS, `0` faults — exceeds `>= 17,200` gate by `+681 pts`!) |
| **Device Hygiene, Health & Persistence Gates** | `_bench_tmp/372360` deleted (`14 GiB` free on `/`), `Steam.exe` clean shutdown, `duo-power-profile set balanced`, `duo-health-check.sh` & `verify-global-persistence.sh` | **`duo-health-check.sh PASS=23 WARN=0 FAIL=0`** · **`verify-global-persistence.sh PASS=52 FAIL=0`** · `refcount=0` · `0` strays · `syncthing@duo` active · `session.vault` (`0600`) & 5 original Steam games untouched · `0` GPU/SMMU faults |
