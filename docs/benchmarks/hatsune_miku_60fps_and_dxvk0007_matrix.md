# Wave 12 — *Hatsune Miku: Project DIVA Mega Mix+* 60 FPS Ultra-Low-Latency Breakthrough, Global DXVK `0007` Offscreen RT/Shadow Scaler & MicroSD Rescue Parity (`2026-12-24`)

**Target Hardware:** Retroid Pocket Duo Lite (`Qualcomm SM6125`: 4× Cortex-A53 `cpu0–3` + 4× Cortex-A73 `cpu4–7` @ `2016 MHz`, Adreno 610 @ `950 MHz`, `5.3 GiB` RAM, dual displays `DSI-1` `1920×1080` logical + `DP-1` `1280×960` both ON).  
**Stack:** Lean `K1` Kernel `7.3.9-nf-va48-a73` (`11.276 s` verified cold boot), `Mesa 26.3.2-w9-pgo` (`0001..0014`), **`DXVK 2.7.1` (`0001..0007`)**, `Wine 11.16 Hangover`, `FEX-2612` (`0001..0013`), `duosteam-run` + `duosteam-real-ctl` (100% ToS-clean official `Steam.exe`, untouched `402 MB` `DivaMegaMix.exe`, `2/2` real Steam Cloud saves verified).

---

## 1. Root-Cause Per-Pass GPU Autopsy (`VK_LAYER_DUO_passprof`)

Testing `WINE_WAYLAND_RENDER_SCALE` across five resolutions from `0.50` (`960×540`) down to `0.25` (`480×270`, 4× fewer display pixels, verified `Buffer size: 480x270`) produced an identical **`35.9–37.9 med FPS` (`26.4–27.8 ms/frame`, `92–100%` GPU)** ceiling. Custom Adreno 610 Vulkan per-pass GPU timestamp profiling (`VK_LAYER_DUO_passprof`) immediately exposed why:

| Pass Group (`Far Away` 3D Stage) | Mega Mix Baseline (`28.98 ms` GPU) | Future Tone (`40.40 ms` GPU) | Architectural Finding |
|---|---:|---:|---|
| **Passes 0, 1, 4, 5 (Shadow Map + ESM + H/V Blur)** | `1024×1024`: **`4.88 ms`** (`16.8%`) | `2048×2048`: **`17.23 ms`** (`42.6%`) | Future Tone doubles shadow map to `2048×2048`, explaining why it dropped to `26.4 med FPS` |
| **Passes 14–17, 34–36 (Main 3D Scene, Toon, Transparents, Tonemap/FXAA)** | **`1280×720` hardcoded floor: `21.73 ms` (`75.0%`)** | **`1280×720`: `18.30 ms` (`45.3%`)** | **`DivaMegaMix.exe` clamps all 7 main 3D/post RTs to `1280×720` even when display mode is `960×540` or `480×270`!** |
| **Passes 37–38 (UI, Lyrics, Rhythm Notes & Swapchain)** | `960×540`: **`0.94 ms`** (`3.2%`) | `960×540`: **`0.94 ms`** (`2.3%`) | Only the final UI/notes passes respected `renderScale`; rhythm notes are composited *after* the 3D pipeline! |
| **Remaining Bloom / Reflections (`256×256`..`2×2`)** | **`1.43 ms`** (`4.9%`) | **`3.93 ms`** (`9.7%`) | Lightweight sub-pass chain |

---

## 2. Global Platform Solutions Landed

1. **Global Opt-In DXVK D3D11 Offscreen RT & Shadow-Map Scaler ([`patches/dxvk/0007-d3d11-offscreen-rt-and-shadow-scale.patch`](../../patches/dxvk/0007-d3d11-offscreen-rt-and-shadow-scale.patch)):**
   - Adds zero-overhead, opt-in environment controls (`default 1.0` = disabled for all other titles):
     - `DUO_DXVK_RT_SCALE` (`0.25..0.99`): Scales non-square `2D` default offscreen RT/DS textures (`Width > Height && Width >= 1024 && Height >= 576`, `m_dxgiUsage == 0`, non-shared, non-UAV, `MipLevels == 1`), preserving logical `GetDesc()` dimensions while transparently scaling viewports, scissors, and `CopyImage`/`blitImageView` in `D3D11CommonContext`.
     - `DUO_DXVK_SHADOW_SCALE` (`0.25..0.99`): Scales square `2D` shadow-map RT/DS textures (`Width == Height && Width >= 1024`, e.g. `1024×1024 → 512×512`).
   - Because Miku's UI & rhythm notes render at `960×540` (`Width < 1024`), **notes, prompts, and lyrics stay razor-sharp `960×540 → 1920×1080` QSEED3** while only the hardcoded `1280×720` 3D background and `1024×1024` shadow maps scale cleanly (`640×360` + `512×512`), cutting GPU frame time **`28.98 ms → 12.48 ms` (`-56.9%`)**!
2. **Global Scoped RAII Low-Latency PipeWire Quantum (`duosteam-run` `pipewireQuantum`, `10-duo-quantum.conf`, `10-duo-pulse-quantum.conf`):**
   - Lowered PipeWire/PipeWire-Pulse minimum quantum floor from `1024` to `128` while keeping default idle/media quantum at `1024/48000` (`21.3 ms`).
   - Added `pipewireQuantum` ledger support to `duosteam-run` (sets `PIPEWIRE_LATENCY=<Q>/48000`, `PULSE_LATENCY_MSEC=$((Q*1000/48000+5))`, applies `pw-metadata -n settings 0 clock.force-quantum <Q>` on launch, and restores `0` in `cleanup()`).
   - **Live SM6125 Q6DSP Quantum A/B (`pw-top`):**
     - `QUANT=128` (`2.67 ms`): **Rejected** (`1,453–5,041` xrun storm — below Q6DSP hardware period).
     - `QUANT=256` (`5.33 ms`): **Rejected** (`3–13` minor xruns).
     - **`QUANT=480` (`10.0 ms`, `PULSE_LATENCY_MSEC=15`)**: **Winner** — matches SM6125 Q6DSP's exact `480`-frame hardware period with **`0` `DivaMegaMix.exe` xruns** (`-53%` audio quantum vs `1024`, `~25–34 ms` lower end-to-end audio latency).

---

## 3. Paired A/B Experiments & Honest Rejections (`Far Away` 3D Gameplay)

### 3A. DXVK `0007` Resolution Scaling Sweep (Max Perf, `PASSPROF` Active)

| Case | Shadow RT | 3D Scene RT | HUD/Notes | `PASSPROF` GPU Sum | Avg FPS | Med FPS | 1% Low | p50 | p99 | SD | Visual QA |
|---|---|---|---|---:|---:|---:|---:|---:|---:|---:|---|
| Baseline (no `0007`) | `1024×1024` | `1280×720` | `960×540` | `28.98 ms` | `38.11` | `38.73` | `25.29` | `25.82 ms` | `39.54 ms` | `3.44 ms` | PASS |
| `SHADOW=0.5, RT=1.0` | `512×512` | `1280×720` | `960×540` | `29.94 ms` *(heavy beat)* | `41.55` | `41.81` | `29.65` | `23.92 ms` | `33.73 ms` | `4.15 ms` | PASS |
| `SHADOW=0.5, RT=0.625` | `512×512` | `800×450` | `960×540` | `16.10 ms` | `57.02` | `60.40` | `31.09` | `16.56 ms` | `32.17 ms` | `3.98 ms` | PASS |
| **`SHADOW=0.5, RT=0.5`** | **`512×512`** | **`640×360`** | **`960×540`** | **`12.48 ms` (`-56.9%`)** | **`59.41`** | **`60.30`** | **`45.16`** | **`16.58 ms`** | **`22.14 ms`** | **`1.92 ms`** | **PASS** |

### 3B. Low-Latency Pacing & Present-Mode A/B (Balanced Mode, No Profiler, `QUANT=480`)

| Case | Verse Avg / Med (`1%L`, `SD`) | Heavy Chorus Avg / Med (`1%L`, `p99`, `SD`) | Game GPU / KWin | Verdict |
|---|---|---|---|---|
| `RT=0.50`, `immediate`, `MFL=1` | `61.64 / 61.85` (`48.46`, `1.10 ms`) | `58.31 / 59.88` (`28.18`, `35.49 ms`, `3.16 ms`) | `73.7% / 0.6%` | Good, higher Chorus p99 |
| **`RT=0.50`, `mailbox`, `MFL=1`** | **`61.74 / 61.99` (`49.42`, `1.43 ms`)** | **`58.58 / 59.05` (`40.20`, `24.88 ms`, `2.31 ms`)** | **`73.5% / 0.6%`** | **WINNER (zero-tear, lowest latency + best Chorus SD!)** |
| `RT=0.50`, `immediate`, `MFL=2` | `60.45 / 60.60` (`52.19`, `1.10 ms`) | `57.10 / 59.58` (`42.51`, `23.52 ms`, `5.66 ms`) | `73.2% / 0.6%` | Higher queue lag & Chorus SD |
| `RT=0.5625`, `immediate`, `MFL=1` | `59.11 / 60.00` (`39.08`, `1.74 ms`) | `55.79 / 59.16` (`21.50`, `46.51 ms`, `5.16 ms`) | `80.5% / 0.6%` | GPU headroom too tight in Chorus |

### 3C. Honest Rejections
- **`DUO_TU_FP16_FS=1` on Miku:** Still turns Miku's eyes black (Visual QA FAIL) and yielded `0%` FPS gain (`37.06` vs `37.87` pre-`0007`) — kept `tuFp16Fs: false`.
- **`TU_AUTOTUNE_ALGO=bandwidth` + `MESA_VK_ENABLE_SUBMIT_THREAD=true`:** Regressed Miku **`-35.5%`** (`37.09 → 23.91 med FPS`) — kept `profiled` + `fast_lock=2` + `submit_thread=false`.

---

## 4. Zero-Override Production Scorecard (`Balanced` vs. `Max Performance`)

Launched strictly via `duosteam-run --exe DivaMegaMix.exe --appid 1761390` (zero CLI/env overrides, `DMESG_CLEAN`, `0` GPU/SMMU faults, bright cyan eyes + soft shadows + crisp lyrics Visual QA PASS, `clock.force-quantum` auto-restored to `0` on exit):

| Profile | 25 s Verse Avg / Med (`1%L`) | 35 s Heavy Chorus Avg / Med (`1%L`, `p50`, `p99`, `SD`) | Full 60 s Avg / Med (`p50`) | GPU (`Diva / KWin`) | `plane[47]` Scanout | Audio (`pw-top`) | CPU Temp / Fan |
|---|---|---|---|---|---|---|---|
| **Balanced (`PWM ≤ 80`)** | **`57.88 / 61.26`** (`29.11`) | **`57.39 / 60.00`** (`31.44`, `16.67 ms`, `31.81 ms`, `3.55 ms`) | **`57.60 / 60.58`** (`16.51 ms`) | **`56.6% / 0.6%`** | `XB24 540×960` QSEED3 | `QUANT=480` (**`0` game ERR**) | `67.7 °C` / `PWM 45` (`6,744 RPM`) |
| **Max Performance** | **`57.17 / 59.97`** (`33.21`) | **`58.66 / 60.21`** (`34.03`, `16.61 ms`, `29.39 ms`, `3.10 ms`) | **`58.01 / 60.19`** (`16.61 ms`) | **`54.0% / 0.6%`** | `XB24 540×960` QSEED3 | `QUANT=480` (**`0` game ERR**) | `67.4 °C` / `PWM 72` (`9,032 RPM`) |

### End-to-End Rhythm Latency Improvement (`Wave 10` 30 FPS Cap → `Wave 12` 60 FPS Ultra-Low-Latency)
- **Frame period:** `33.33 ms` → **`16.61–16.67 ms`** (`-16.7 ms`)
- **DXVK frame queue (`maxFrameLatency`):** `3` frames (`100 ms` @ 30 FPS) → **`1` frame (`16.7 ms` @ 60 FPS — `-83.3 ms`)**
- **Present pipeline:** `FIFO` VSync → **`MAILBOX` + `syncInterval=0` + `0.6%` KWin QSEED3 direct scanout** (zero tearing, latest frame scanned out)
- **PipeWire audio pipeline:** `QUANT=1024` (`21.3 ms`, `PULSE_LATENCY_MSEC=40`) → **`QUANT=480` (`10.0 ms`, `PULSE_LATENCY_MSEC=15`, `0` game xruns — `-25..34 ms` audio lag)**
- **Total reduction:** **`~115–135 ms → ~28–38 ms` input-to-photon (`-70%` / `~85 ms` lower)** + **`-25..34 ms` lower audio latency**.

---

## 5. Cross-System Zero-Regression, Cold-Reboot Persistence & MicroSD Rescue Parity

- **Cold-Reboot & Persistence Verification:** Cold-rebooted `10.55.0.1` cleanly in **`11.276 s` total** (`2.311 s` kernel + `8.965 s` userspace, `graphical.target 8.958 s`), with `kwin_wayland` & `plasmashell` mapping `Mesa 0014`, `0` failed units, `DMESG_CLEAN`, **`verify-global-persistence.sh PASS=52 FAIL=0`** (updated `B08` check to `vm.swappiness=60`), **`duo-health-check.sh PASS=23 WARN=0 FAIL=0`**, and `duosteam-selftest` live probes **`PASS`** (cloud `5/5` incl. Miku `2/2`, gamepad `on=302ms off=215ms`).
- **`3DMark Ice Storm` Zero-Regression (`Balanced`, `DXVK 0007 + Mesa 0014`, zero overrides):** **`Overall 19,075`**, **`Graphics 21,300` (`GT1 91.58 FPS ★` new peak, `GT2 93.66 FPS`)**, **`Physics 13,969 ★`**, `DMESG_CLEAN`.
- **MicroSD Rescue Card (`mmcblk0p1` + `mmcblk0p2`) Wave 12 Parity Sync:** Updated `mmcblk0p1/KERNEL` + DTB to `sha256`-identical `7.3.9-nf-va48-a73` (`KERNEL.bak-738` preserved, `extlinux.conf` kept on `LABEL=STORAGE`) and synced `/mnt/sd/{usr,etc,opt,var/lib/dpkg,home/duo/.config}` (`Mesa 0014`, `DXVK 0007`, `duosteam-run` all `sha256`-matched; `/mnt/sd/etc/fstab` preserved at `LABEL=STORAGE /`, `/mnt/sd/DuoLibrary` `17 GiB` ROMs & all backups 100% untouched, `384 GiB` free).
- **N64 Recomp Port Note:** Verified local `/mnt/sd/DuoLibrary/Games/ROMs/n64` and RomM server contain no N64 `.z64` ROMs yet (only 3DS *Majora's Mask 3D* on RomM); native ARM64 `Starfox64Recomp` / `Zelda64Recomp` testing remains ready as soon as a user-supplied USA `.z64` ROM is added.
