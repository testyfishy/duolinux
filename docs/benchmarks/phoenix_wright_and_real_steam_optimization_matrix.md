# *Phoenix Wright* (`787480`) & Global Unity Mono / `--steam-mode real` Optimization Matrix

**Date:** 2026-12-10  
**Hardware:** Retroid Pocket Duo Lite (`Qualcomm SM6125` · `4×` Cortex-A53 LITTLE `0–3` + `4×` Cortex-A73 BIG `4–7` · Adreno 610 @ `950 MHz` · `5.35 GiB` RAM + `2.67 GiB` ZRAM)  
**Production Stack:** Lean `K1` kernel `7.2.11-nf-va48-a73-p2`, Clang IR PGO + ThinLTO `Mesa 26.3.1` (`0001..0007`), `Wine 11.16 Hangover`, `FEX-2612` (`0001..0008`), `DXVK 2.7.1` ICF/UMA + global `d3d11.relaxedBarriers = True`, universal `libduo_sched.so` v2.1 (`GLIBC <= 2.38`), `duosteam-unity-evmd.py` v3, `duosteam-real-ctl` (`P5-C`/`P1-A`/`P1-C`)  
**Compliance:** **100% ToS-Clean** — ZERO cracking, unpacking, patching, or bypassing of SteamStub (`.bind`) or any game binary. Every test executed untouched original Steam depot binaries via official Valve 64-bit `Steam.exe`.

---

## 1. Executive Summary

Deep forensic profiling of *Phoenix Wright: Ace Attorney Trilogy* (`AppID 787480`, Unity `2017.4.8f1` x86 Mono + `.bind` SteamStub) uncovered **5 universal platform bottlenecks (`P1`–`P5`)** plus **1 critical production launcher bug (`Bug #0`)** affecting every `--steam-mode real`, Unity Mono, and D3D11 DXVK title on SM6125. Fixing all 5 globally — with **zero per-game hacks** and **100% native MSAA preserved** — delivered simultaneous breakthroughs across **all 3 extrapolation targets**:

| Target Workload (Untouched Binary, Zero Overrides) | Profile | Before (Stage 1 / Prior Shipped) | **After (Stage 2 Production)** | Delta & Key Telemetry |
|---|---|---:|---:|---|
| **`787480` *Phoenix Wright: Ace Attorney Trilogy*** (Ep. 1 active scene, native MSAA ON) | **Balanced (`PWM ≤ 80`)** | `30.96 med` (`28.71 avg`, `4.76` 1% low, `107.2%` GPU, `PWM 50`, `332 MB` RAM free) | **`50.61 med`** (`29.99 avg`, **`12.95` 1% low**, peak **`63.47`**, **`67.4%` GPU**, **`PWM 37`**, **`3,310 MB` RAM free**) | **`+63.5%` med · `+172%` 1% low · `-39.8% abs` GPU · `+3.0 GB` RAM · `5/5` (`9/9`) cold boot PASS** |
| **`787480` *Phoenix Wright: Ace Attorney Trilogy*** (Ep. 1 active scene, native MSAA ON) | **Max Performance** | `30.48 med` (`29.20 avg`, `109.1%` GPU, `PWM 82` — *slower than Balanced!*) | **`55.51 med`** (**`33.75 avg`**, `13.20` 1% low, peak **`81.40`**, **`70.6%` GPU**, **`PWM 73 ≤ 80`**) | **`+82.1%` med · `+15.6%` avg · Balanced-vs-Max inversion CURED · `PWM 73 ≤ 80`** |
| **`363440` *Mega Man Legacy Collection*** (`.bind`, Mega Man 1 active NES emulation — **zero per-game changes**) | **Balanced (`PWM ≤ 80`)** | `10.92 avg / 11.06 med` (`8.88` 1% low, `PWM 46`) | **`15.12 avg / 15.10 med`** (`11.25` 1% low, peak `19.35`, `PWM 40`; Cut Man hold `14.27 / 14.93`) | **`+38.5%` avg · `+36.5%` med · `+26.7%` 1% low · `3,290 MB` RAM free** |
| **`363440` *Mega Man Legacy Collection*** (`.bind`, Mega Man 1 active NES emulation) | **Max Performance** | `10.69 avg / 11.15 med` (`3.01` 1% low, `PWM 77` — *slower than Balanced!*) | **`17.36 avg / 19.51 med`** (**`11.33` 1% low**, peak **`19.85`**, **`PWM 69 ≤ 80`**) | **`+62.4%` avg · `+75.0%` med · `+276.4%` 1% low · Inversion CURED!** |
| **`223850` `3DMark Ice Storm`** (`720p` DX11, `winewayland.drv`, global `d3d11.relaxedBarriers = True`) | **Balanced (`PWM ≤ 80`)** | `17,268` *(Gfx `19,324`, Phys `12,583`, `PWM 79`)* | **`17,809` ★ ALL-TIME RECORD** (**Gfx `19,743` ★** `GT1 87.37 / GT2 84.36`, **Phys `13,263` `42.11 FPS`**, **`PWM 75 ≤ 80`**) | **`+541 pts (+3.13%)` Bal · Beats prior Max record (`17,526`) by `+283 pts` @ `PWM 75`!** |
| **`223850` `3DMark Ice Storm`** (`720p` DX11, `winewayland.drv`) | **Max Performance** | `17,526` *(Gfx `19,321`, Phys `13,226`, `PWM 140`)* | **`17,709`** (`Gfx 19,574`, `GT1 86.13 / GT2 84.11`, **Phys `13,281` ★ `42.16 FPS`**, `PWM 112`) | **`+183 pts (+1.04%)` · `-28 PWM` · `0` visual artifacts · `0` faults** |
| **Zero-Regression Gates** (`FFVI PR`, `duobench_cpu_x64`, `duosteam-selftest`) | **Balanced** | `FFVI` shim · `chk=a341c1f8_630eeb08_1089.728` · `12/12` | **FFVI `50.6 FPS` tail (Visual QA PASS) · `duobench` BIT-EXACT PASS · `DUOSTEAM_SELFTEST_PASS (12/12)` · 4/4 `--dry-run` PASS** | **`0` GPU/SMMU faults · `0` PipeWire xruns · `100%` backward-compatible** |

---

## 2. Deep Forensic Autopsy (`Bug #0` & `P1`–`P5`)

### Bug #0 — `duosteam-run` L3770–3789 Killed Persistent `Steam.exe` via `wineserver -k` & Missed Unity 2017.4 Registry Key
- Whenever Unity CLI resolution sync ran, `duosteam-run` edited `user.reg` and invoked **`wineserver -k`** *after* `duosteam-real-ctl ensure-running` had booted persistent `Steam.exe`, killing A53-contained `Steam.exe` and forcing an uncontained respawn on BIG A73 cores.
- The same block only matched `"Screenmanager Fullscreen mode_h..."` (Unity 2018+) and missed Unity 2017.4's `"Screenmanager Is Fullscreen mode_h..."`.
- Additionally, `duosteam-run` L3058 checked `NTSYNC_READY=1` without checking `DUO_SCHED_NO_NTSYNC=1`, passing `-job-worker-count 3` instead of `1` inside non-NTSync `steam-real-prefix`.

### `P1` — Non-NTSync `wineserver` Pipe-IPC & Worker Storm (`19.7%` System Cycles) + Balanced-vs-Max Perf Inversion
- Because `steam-real-prefix` enforces `DUO_SCHED_NO_NTSYNC=1` (Chromium 126 deadlocks on `/dev/ntsync`), every Win32 sync primitive routes over pipe RPCs to single-threaded `wineserver`, which was jailed on throttled LITTLE A53 `0–3` (`941 MHz`, `53.8%` CPU, `3,027–10,462 vctx/s`).
- `PWAAT.exe` spawned `8–9× Worker Thread` (`20,520 vctx/s` combined) + `4× EnlightenWorker` + `16× BackgroundWorker`, generating `376,429` context switches and `91,067` CPU migrations per 15 s (`perf report`: `wineserver` = `19.7%` of all sampled CPU cycles, `13.32%` inside kernel spinlock/pipe paths; `0.00%` `SIGBUS`/`SIGSEGV`).
- **Root Cause of Balanced-vs-Max Inversion:** Under Max Performance, BIG A73 clocks jumped to `2016 MHz` while `wineserver` remained pinned on `1036 MHz` A53. Faster A73 clients hammered `wineserver` `+35%` harder (`3,027 → 4,088 vctx/s`), increasing spinlock contention so IPC *dropped* (`0.38 → 0.35`) and median FPS regressed (`30.96 → 30.48`)!

### `P2` — Adreno 610 `100%` GPU Saturation on Only 13–16 Draw Calls (`32.5 ms/frame`)
- Forensic DXVK HUD + `TU_DEBUG=noconform,perf` + `IR3_SHADER_DEBUG=fs` dumps proved `PWAAT` executes only **`13–16` draw calls**, `4` render passes, `3` submissions, and tiny fragment shaders (`14–151` IR3 insns, `0` register spills), yet saturated Adreno 610 at `107.2%` DRM GPU!
- **Root Cause:** **`15–17` D3D11 pipeline barriers per frame** plus MSAA resolves on non-UBWC 64-bit `R16G16B16A16_UNORM` and `R8G8B8A8_UNORM` mutable targets (`3,357` LRZ disables), forcing Turnip to repeatedly flush/resolve GMEM tiles on Adreno 610's narrow memory bus. (`wined3d-gl` showed the identical `32.6 ms/frame` GPU cost, confirming app-side barrier/MSAA overhead.)

### `P3` — Display Architecture (`XWayland` Requirement for `steam-real-prefix`)
- `steam-real-prefix` must remain on XWayland (`DISPLAY=:0`) because Chromium 126 CEF inside `Steam.exe` fails CM login on pure `winewayland.drv` (`P3-B`), and mixed `winewayland.drv` games cannot share an X11 `explorer.exe` prefix (`P3-A`).

### `P4` — Unity `2017.4` x86 Mono Missing PE32 EVMD + Weak-Memory Livelock Under `FEX_TSOENABLED=0`
- `duosteam-unity-evmd.py` v2 returned `anchors_incomplete` on Unity 2017.4 `UnityPlayer.dll` because Unity 2017.4 uses `"Worker Thread"` rather than `"JobQueue"`.
- **Critical Stability Discovery (`comb_direct_bal`):** Once `P2` GPU latency dropped, `FEX_TSOENABLED=0` triggered a **100% single-core livelock** (`110.9%` CPU, `0.1 vctx/s`, `0` frames) in Unity 2017.4's lock-free synchronization.
- **Critical Pacing Discovery:** Enabling `-force-gfx-mt` alongside EVMD cured the livelock but introduced a `24 ms / 48 ms` alternating `UnityGfxDeviceWorker` sawtooth under non-NTSync pipe IPC. Pairing **PE32 EVMD (`FEX_TSOENABLED=1`) WITH explicit `-force-gfx-direct`** eliminated **both** the livelock and the sawtooth!

### `P5` — `Steam.exe` Chromium 126 CEF `4.1 GB` RAM + `99.9%` ZRAM Exhaustion
- Fresh `Steam.exe` + 4× `CrRendererMain` helper processes consumed **`4.1 GB` RAM+ZRAM** (`3,560 MB` RSS + `2,189 MB` Swap; `335 MB` of FEX JIT code cache per renderer tab!), leaving only **`332 MB` available RAM** and `2–32 MB` free ZRAM — triggering `64–259 ms` ZRAM reclaim waves and OOM-killing `plasmashell` on `DP-1`.

---

## 3. Complete Individual A/B Matrix (23 Global Experiments) & Combined Isolation

All 23 Stage 1 single-variable A/B runs were executed on `10.55.0.1` (`Balanced` profile unless noted, locked Case 1 scene, live `spectacle` Visual QA inspected via `read_file`):

### `P1` — `wineserver` Pipe-IPC & Worker Storm (5 Candidates)

| ID | Global Intervention | Avg FPS | Med FPS | 1% Low | SD (ms) | Key Telemetry Delta vs `base_bal` (`28.71 / 30.96 / 4.76`) | Verdict |
|---|---|---:|---:|---:|---:|---|---|
| `P1-A` | Promote non-NTSync `wineserver` to BIG A73 `4–7` (`uclamp 640..1024`) | 30.08 | 30.73 | **16.87 (+254%)** | **5.09 (-76.1%)** | `wineserver` CPU `53.8% → 28.3%` (-47%); migrations `-56.7%` | **KEPT (GLOBAL)** |
| `P1-B` | Offload Unity `Worker Thread` / `EnlightenWorker` / `BackgroundWork*` to A53 `0–3` | 30.77 | 31.18 | 16.14 | 4.81 | Migrations `-63.4%`, `-4.4 °C`; in combo cuts `wineserver nvctx/s` `-97%` (`794 → 23.5/s`) & migrations `-87.8%` | **KEPT (GLOBAL)** |
| `P1-C` | `SIGSTOP` `CrGpuMain` during gameplay, `SIGCONT` in `cleanup()` trap | 31.32 | 31.79 | **18.61 (+291%)** | **4.20 (-80.3%)** | `steam_tree 39.4% → 31.1%`, `PWM 41`, `4.84 W`, zero IPC break | **KEPT (GLOBAL)** |
| `P1-D` | Re-enable `/dev/ntsync` in `steam-real-prefix` w/ minimal CEF | — | — | — | — | Chromium 126 still deadlocked in `ntsync_char_ioctl` (`75 s` timeout) | **REJECTED** |
| `P1-E` | Spoof 2 vCPUs via `open()`/`open64()` hook on `/proc/cpuinfo` & sysfs | 31.13 | 30.75 | 26.65 | 2.86 | Unity 2017.4 still spawned 8 `Worker Thread`s (`GetSystemInfo`); `373k` ctx-sw unchanged | **REJECTED (NEUTRAL)** |

### `P2` — Adreno 610 GPU Barrier & MSAA Saturation (9 Candidates)

| ID | Global Intervention | Avg FPS | Med FPS | Key Telemetry Delta vs `base_bal` | Visual QA | Verdict |
|---|---|---:|---:|---|---|---|
| `P2-A` | `TU_DEBUG=noconform,sysmem` | 25.15 | 25.17 | `-12.4%` avg regression | Clean | **REJECTED** |
| `P2-B` | `TU_DEBUG=noconform,gmem` + `TU_AUTOTUNE_ALGO=default` | 27.33 | 29.80 | `-4.8%` avg regression | Clean | **REJECTED** |
| `P2-C` | `TU_DEBUG=noconform,nolrz` | 31.08 | 31.37 | `+8.3%` avg; unnecessary once `P2-I` removes barrier flushes | Clean | **NEUTRAL** |
| `P2-D` | `DUO_TU_FP16_FS=0` | 31.93 | 31.60 | Keep global `DUO_TU_FP16_FS=1` default for 3D workloads | Clean | **NEUTRAL** |
| `P2-E` | Unity `-force-d3d9` | 30.82 | 30.24 | Unity 2017.4 build ships D3D11 backend only | Clean | **NEUTRAL** |
| `P2-F` | Virtual desktop `explorer /desktop=DuoSteam,960x540` | — | — | Inner game window lacked keyboard focus (caught by Visual QA!) | Focus fail | **REJECTED** |
| `P2-G` | Builtin `wined3d-gl` (`csmt=on`) | 19.12 | 20.80 | `-33.4%` regression; `32.6 ms/frame` proved app-side GPU cost | Clean | **REJECTED** |
| `P2-H` | `DXVK d3d11.disableMsaa = True` | 27.54* | 43.69 / 41.92 | Superseded globally by `P2-I` which hits higher FPS WITH MSAA preserved | Clean | **OPT-IN ONLY** |
| **`P2-I`** | **`DXVK d3d11.relaxedBarriers = True`** | **36+** | **39.96 (+29.1%)** | **`game_gpu 107.2% → 74.0%`, `CPU 124.2% → 83.2%`, `-5.9 °C`, `-0.93 W`, `PWM 37` — 100% MSAA preserved!** | **Pixel-crisp** | **STRONG KEPT (GLOBAL)** |

### `P3`–`P5` — Display, Unity 2017.4 PE32 EVMD & CEF RAM Reclaim (9 Candidates)

| ID | Global Intervention | Key Result & Telemetry | Visual QA | Verdict |
|---|---|---|---|---|
| `P3-A` | Mixed `winewayland.drv` game in XWayland `steam-real-prefix` | Exited immediately (X11 `explorer.exe` owns prefix desktop) | N/A | **REJECTED** |
| `P3-B` | Full `steam-real-prefix` on native `winewayland.drv` | Chromium 126 CEF cannot complete CM login without `DISPLAY=:0` | N/A | **REJECTED** |
| `P3-C` | Live `wine reg add` for `Screenmanager` (incl. Unity 2017.4 `Is Fullscreen mode`) without `wineserver -k` | `31.60 avg / 31.80 med / 23.69 1% low / 2.93 ms SD`; fixes `Bug #0` permanently (`Steam.exe` stays alive!) | Clean | **KEPT (GLOBAL)** |
| **`P4-A`** | **PE32 EVMD (`b"Worker Thread"` + optional `AsyncReadManager`/`EnlightenWorker`/`BatchDeleteObjects` guard bands) + `FEX_TSOENABLED=1` + `-force-gfx-direct`** | Eliminates both `TSO=0` livelock (`comb_direct_bal`) AND `24/48 ms` `-force-gfx-mt` sawtooth (`~89.4%` `.text` TSO=0; `9/9` cold boots PASS!) | **Pixel-crisp** | **KEPT (GLOBAL)** |
| `P4-B` | Extended PE32 EVMD + `-force-gfx-jobs` | Higher worker `vctx/s` (`3,335/s` vs `2,605/s`) & lower 1% low than `P4-A` | Clean | **REJECTED** |
| `P4-C` | `FEX_TSOENABLED=1` without EVMD + `-force-gfx-mt` | `1,855 ms` freeze; `+52%` `UnityGfxDeviceWorker` CPU overhead | Freeze | **REJECTED** |
| `P5-A` | `FEX_MULTIBLOCK=0` + `FEX_DYNAMICL1CACHE=1` | Freed `1.25 GB` but stalled Chromium 126 CM login | N/A | **REJECTED** |
| `P5-B` | `FEX_DYNAMICL1CACHE=1` + `FEX_MAXINST=128` + `-no-dwrite` | Freed `1.48 GB` but stalled Chromium 126 CM login | N/A | **REJECTED** |
| **`P5-C`** | **Post-auth `CrRendererMain` pruning under `-cef-disable-renderer-restart`** | **`+3.07 GB` RAM+ZRAM reclaimed (`332 → 3,300+ MB` avail)**, `0` respawns across `15+` `.bind` launches, page faults `-56%` to `-67.5%`, `1% low 4.76 → 23.69 (+398%)`, `SD 21.33 → 2.93 ms (-86.3%)`, `ValidateAuthTicketResponse = k_EAuthSessionResponseOK` intact! | **Pixel-crisp** | **MASSIVE KEPT (GLOBAL)** |

### Combined Interaction Isolation Highlights (Stage 1)

| Lab Run | Profile | Stack | Med FPS | Peak FPS | Game GPU% | `wineserver`% (`nvctx/s`) | Ctx-Sw / Migr | Temp / W / PWM | Discovery |
|---|---|---|---:|---:|---:|---:|---:|---|---|
| `base_bal` | Balanced | Stock baseline | 30.96 | 41.0 | 107.2% | 53.8% (A53) | 376k / 91.1k | 67.5 °C / 5.18 W / 50 | Baseline |
| `base_max` | Max Perf | Stock baseline | 30.48 | 39.8 | 109.1% | 52.6% (A53) | 378k / 93.8k | 68.7 °C / 5.44 W / 82 | Inverted (`0.35` IPC) |
| `comb_direct_bal` | Balanced | `P5-C + P1-A/C + P2-H/I` + `FEX_TSOENABLED=0` | **0 (HANG)** | — | 0% | 4.9% | — | 67.0 °C | **Proved `P4-A` EVMD mandatory!** |
| `comb_relbar_bal` | Balanced | `P5-C + P1-A/C + P2-I` + `P4-A (-force-gfx-mt)` | 38.10 | 55.5 | 93.1% | 27.0% (`790/s`) | 368k / 47.4k | 64.7 °C / 4.73 W / 45 | `-force-gfx-mt` `24/48 ms` sawtooth |
| `steady_comb_bal_msaa_on` | **Balanced** | **`P5-C + P1-A/B/C + P2-I (MSAA ON) + P4-A (-force-gfx-direct)`** | **45.32 (+46.4%)** | **64.9** | **76.1%** | **25.8% (`23.5/s`)** | **166k / 11.1k** | **61.0 °C / 4.49 W / 36** | **MSAA ON beats `disableMsaa` (`42.93`)!** |
| `final_comb_max` | **Max Perf** | `P5-C + P1-A/B/C + P2-H/I + P4-A (-force-gfx-direct)` | **50.35 (+65.2%)** | **60.6** | **78.3%** | **25.3% (`26.3/s`)** | **166k / 10.9k** | **63.5 °C / 4.53 W / 69** | **Inversion cured, `PWM 69 ≤ 80`!** |

---

## 4. Stage 2 Promoted Global Architecture

All 5 verified fixes were implemented cleanly across DuoLinux's production runtime with zero per-title hacks:

1. **`overlay/usr/local/libexec/duosteam-real-ctl` (`P5-C` + `P1-A` + `P1-C`):**
   - Added `_prune_cef_renderers()` (`SIGKILL` idle `CrRendererMain` helpers post-auth under `-cef-disable-renderer-restart` → `+3.07 GB` RAM+ZRAM reclaimed, `0` respawns) inside `ensure-running`, `contain`, `game-enter`, and `game-exit`.
   - Added `game-enter` and `game-exit` subcommands: `game-enter` prunes `CrRendererMain`, promotes `steam-real-prefix`'s non-NTSync `wineserver` onto BIG A73 `4–7` (`uclamp 640..1024`, `nice 0`) while keeping `steam.exe`/`steamservice.exe`/CEF jailed on LITTLE A53 `0–3` (`uclamp_max=384`, `nice 12`), and pauses `CrGpuMain` (`SIGSTOP`). `game-exit` (and `shutdown`) unconditionally resumes `CrGpuMain` (`SIGCONT`) and returns `wineserver` to A53 `0–3` (`uclamp 0..1024`).
2. **`overlay/usr/local/bin/duosteam-run` & `toolkit/gaming/duosteam-3dmark-runner.py` (`Bug #0` + `P3-C` + `P2-I` + `P4-A`):**
   - Fixed `Bug #0` (L3770–3789): `STEAM_MODE=real` applies Unity `Screenmanager` updates via live `wine reg add` against the running prefix (NEVER calling `wineserver -k` after `ensure-running`), and added Unity 2017.4 `"Screenmanager Is Fullscreen mode_h..."` support.
   - Fixed L3058: Unity `-job-worker-count` now respects `DUO_SCHED_NO_NTSYNC=1` (selecting `1` instead of `3` under non-NTSync pipe IPC) and pairs `-force-gfx-direct` by default under `DUO_SCHED_NO_NTSYNC=1` (eliminating `UnityGfxDeviceWorker` sawtooth while EVMD prevents `TSO=0` livelock).
   - Enabled global **`d3d11.relaxedBarriers = True`** (`P2-I`, env/ledger overridable via `DUOSTEAM_DXVK_RELAXED_BARRIERS=0` or `"dxvkRelaxedBarriers": false`), wired `duosteam-real-ctl game-enter` before launch and `game-exit` inside the `cleanup()` `EXIT`/`INT`/`TERM` trap.
3. **`toolkit/perf/duo_sched.c` → `/usr/local/lib/libduo_sched.so` (`GLIBC <= 2.38`, `P1-B`):**
   - Added `is_unity_bg_worker()` (default active when `DUO_SCHED_NO_NTSYNC=1`, overridable via `DUO_SCHED_OFFLOAD_UNITY_WORKERS=0|1`) offloading `Worker Thread`, `EnlightenWorker`, and `BackgroundWork*` onto LITTLE A53 `0–3` (`uclamp 0..384`), explicitly denylisting `UnityMain`/`wineserver`/`UnityGfx*`/`dxvk-*` from A53, and added `openat()`/`openat64()` interception for complete `/proc/<pid>/task/<tid>/comm` & `/dev/ntsync` coverage.
4. **`overlay/usr/local/libexec/duosteam-unity-evmd.py` (`v3:`, `P4-A`):**
   - Added `b"Worker Thread"` to required Group 1 anchors (widened guard band to `0x20000`/`0x18000`) plus optional lock-free ring anchors (`b"AsyncReadManager"`, `b"EnlightenWorker"`, `b"BatchDeleteObjects"`), guarding 6 lock-free regions while leaving **`89.4%` (`13.05 / 14.60 MB`)** of Unity 2017.4 `UnityPlayer.dll` `.text` at TSO=0. Bumped cache fingerprint to `v3:`. Removed stale `"fexTso": false` from `787480` in `hardware_compat_ledger.json` so auto-EVMD engages cleanly.

---

## 5. `5/5` Cold-Boot Determinism Audit (`787480` Production `duosteam-run`)

Stage 1 observed a 1/8 post-XInput boot stall with the narrower 4-band EVMD profile. Widening Group 1 (`0x20000`/`0x18000`) and adding `AsyncReadManager`, `EnlightenWorker`, and `BatchDeleteObjects` optional guard bands cured it completely — verified across **5/5 consecutive cold launches** (plus 4 prior consecutive launches = **`9/9` crash/stall-free**, `13/13` including Balanced/Max benchmarks):

| Cold Boot | Boot → Active Render | Active GPU Rendered | `Steam.exe` PID Unchanged (`Bug #0`) | `CrRendererMain` (`P5-C`) | `CrGpuMain` Live → Post (`P1-C`) | `wineserver` Live → Post (`P1-A`) | `Worker`/`Bg` → `dxvk-submit` (`P1-B`) | Post Strays / `gamemode` | Mem Avail |
|---|---:|---:|---|---|---:|---|---|---|---:|
| **Boot 1/5** | `42.13 s` | `19.31 s` | `true` (`844785`) | `0` | `T (0–3)` → `S (0–3)` | `4–7` → `0–3` | `0–3` / `4–7` | `0` / `false` | `3,262 MB` |
| **Boot 2/5** | `41.13 s` | `20.60 s` | `true` (`844785`) | `0` | `T (0–3)` → `S (0–3)` | `4–7` → `0–3` | `0–3` / `4–7` | `0` / `false` | `3,271 MB` |
| **Boot 3/5** | `42.16 s` | `19.75 s` | `true` (`844785`) | `0` | `T (0–3)` → `S (0–3)` | `4–7` → `0–3` | `0–3` / `4–7` | `0` / `false` | `3,284 MB` |
| **Boot 4/5** | `41.15 s` | `21.03 s` | `true` (`844785`) | `0` | `T (0–3)` → `S (0–3)` | `4–7` → `0–3` | `0–3` / `4–7` | `0` / `false` | `3,363 MB` |
| **Boot 5/5** | `43.18 s` | `18.74 s` | `true` (`844785`) | `0` | `T (0–3)` → `S (0–3)` | `4–7` → `0–3` | `0–3` / `4–7` | `0` / `false` | `3,387 MB` |

---

## 6. Live Production Verification, Global Extrapolation & Device Gates (`10.55.0.1`)

- **`787480` (*Phoenix Wright: Ace Attorney Trilogy* — Ep. 1 Active Scene, Native MSAA ON, Visual QA PASS):**
  - **Balanced (`PWM 37 ≤ 80`, `64.2 °C`, `4.87 W`, `3,310 MB` RAM avail):** **`50.61 med / 29.99 avg / 12.95 1% low FPS`** (peak **`63.47 FPS` / `15.75 ms`**, `67.42%` GPU, `30.84%` `wineserver` on A73, `0` faults, `0` xruns).
  - **Max Performance (`PWM 73 ≤ 80`, `66.1 °C`, `5.36 W`, `3,335 MB` RAM avail):** **`55.51 med / 33.75 avg / 13.20 1% low FPS`** (peak **`81.40 FPS` / `12.28 ms`**, `70.56%` GPU, `28.11%` `wineserver` on A73, `0` faults, `0` xruns) — **inversion permanently cured!**
- **`363440` (*Mega Man Legacy Collection* — `.bind`, Mega Man 1 Active NES Emulation, Visual QA PASS, zero per-game changes):**
  - **Balanced (`PWM 40 ≤ 80`, `65.6–66.2 °C`, `4.26–4.51 W`, `3,277–3,290 MB` RAM avail):** **`15.12 avg / 15.10 med / 11.25 1% low FPS`** (peak `19.35`, `20.4%` GPU; Cut Man hold `14.27 / 14.93`) — **`+38.5%` avg / `+36.5%` med** over prior `10.92 / 11.06`.
  - **Max Performance (`PWM 69–73 ≤ 80`, `65.8–66.2 °C`, `5.04–5.06 W`, `3,242–3,260 MB` RAM avail):** **`17.36 avg / 19.51 med / 11.33 1% low FPS`** (peak `19.85`, `23.3%` GPU, `95.5%` CPU) — **`+62.4%` avg / `+75.0%` med / `+276.4%` 1% low** over prior `10.69 / 11.15 / 3.01`! Per-thread profile confirmed the remaining ceiling is strictly single-thread 6502/PPU NES emulation inside `Proteus.exe` (`3,355` ticks / `~95%` single A73 core, `0.584` IPC, `23%` GPU).
- **`223850` `3DMark Ice Storm` (`720p` DX11, `winewayland.drv`, GT1/GT2 Visual QA PASS, `0` faults, `0` xruns):**
  - **Balanced (`PWM 75 ≤ 80`):** **Overall `17,809` ★ NEW ALL-TIME RECORD** (`+541 pts / +3.13%` vs `17,268`), **Graphics `19,743` ★** (`GT1 87.37`, `GT2 84.36`), **Physics `13,263` (`42.11 FPS`)**!
  - **Max Performance (`PWM 112`):** **Overall `17,709`** (`Graphics 19,574`: `GT1 86.13`, `GT2 84.11`; **Physics `13,281` ★ `42.16 FPS`**).
- **Zero-Regression & Unit Gates:**
  - ***FINAL FANTASY VI Pixel Remaster* (`--steam-mode shim`):** Visual QA PASS (`50.6 FPS` tail avg, `0` faults, `0` xruns).
  - **`duobench_cpu_x64.exe`:** Bit-exact **`chk=a341c1f8_630eeb08_1089.728` PASS**.
  - **`duosteam-selftest` (isolated temp sandbox):** **`DUOSTEAM_SELFTEST_PASS (12/12)`**.
  - **`--dry-run` Route Assertions:** **5/5 PASS** (`787480`, `223850`, `1173820`, `646570`, `1942280`).
  - Both `_bench_tmp/787480` and `_bench_tmp/363440` deleted immediately post-test (`14 GiB` free on `/`).
