# Wave 5 — Silicon & Codegen Frontier Optimization & Live Hardware A/B Matrix

- **Target Hardware:** Retroid Pocket Duo Lite (`10.55.0.1`, Qualcomm SM6125: `4× Cortex-A73` `4–7` @ `2016 MHz` ARMv8.0-A non-LSE2 + `4× Cortex-A53` `0–3` @ `1804 MHz`, Adreno 610 GPU @ `950 MHz`: measured `vkpeak` `60.51 GFLOPS` FP32 / `115.47 GFLOPS` FP16, `13.30 GB/s` 4 MB `DC ZVA` LPDDR4X-1804 UMA bus, `5.3 GiB` RAM, **BOTH screens ON** at matched `47/47` brightness: `DSI-1` `1080×1920@59.812 Hz` + `DP-1` `1280×960@59.812 Hz`)
- **Date:** `2026-12-17`
- **Methodology:** Strict DuoLinux optimization protocol — **≥3 candidates per pillar → controlled live hardware A/B on `10.55.0.1` with Visual QA & `0` GPU/SMMU faults → keep ONLY proven winners (honestly reject/hold regressions) → combine winners → zero-override matched Balanced (`PWM ≤ 80`) & Max Performance verification → `23/23` health & persistence gates**.

---

## Executive Summary — Wave 5 Verdicts & New All-Time Records

| Pillar | Component & Patch | Candidates Tested | Verdict | Key Live Measured Outcome (`0` New GPU/SMMU Faults) |
|---|---|---:|---|---|
| **5.1** | **Chassis-Aware Balanced Soft-DVFS (`tools/duo-daemons/duo-fan.cpp`)** | `3` thermal-envelope bands (`battery < 41 °C`, L1/L2 taper, `4 s` L0 dwell) + A-B-A | **✅ PROMOTED LIVE (`/usr/local/bin/duo-fan`)** | Matched warm-start `3DMark Ice Storm` Balanced (`PWM ≤ 80`): **`+453 pts (+3.32%)` Physics**, **`14,095` (`44.75 FPS`) ★ ALL-TIME SM6125 RECORD**, `+1.08%` GT2, **`-0.9 °C`** peak SoC, `PWM 79 ≤ 80`. Closes Balanced-vs-Max gap to **99.98% parity** (`18,104` Bal vs `18,100` Max). |
| **5.2** | **`Mesa 26.3.2-w5` Turnip Adreno 610 (`patches/mesa/0011-turnip-a610-wave5-sam-f16-and-ir3.patch`)** | `8`-variant sweep (`FP16_SAM=0..2`, `HALF_IO=0..1`, `IR3_SCHED_PRESSURE=0..2`) + interleaved A-B-C | **✅ PROMOTED (`DUO_TU_IR3_SCHED_PRESSURE=2` global default; `FP16_SAM=0` & `HALF_IO=0` opt-in)** | 100% lossless 48-vec4 merged-reg `ir3_sched` pressure tuning: **`+3.26%` `3DMark GT2`** (`83.96` vs `81.31 FPS` across 4/4 clean runs, zero overlap; **`86.71 / 86.94 FPS`** & **`19,870` Gfx ★** zero-override) + **`+0.88%` PS2 *Dirge* `1×`** (`41.88 → 42.25 FPS ★`). `FP16_SAM=1|2` (`-0.12%..-0.28%` Gfx) and `HALF_IO=1` honestly held OFF by default. |
| **5.3** | **`FEX-2612.1` Wave 5 Cortex-A73 Emitter (`patches/fex/0011-fex-a73-flags-and-branch-pic.patch`)** | `4` progressive modes (`DUO_FEX_A73_W5=0|1|2|3`) across `duobench` `x64`/`x86` & `3DMark` | **✅ PROMOTED (`DUO_FEX_A73_W5=2` global default; `=3` MIC opt-in)** | ARMv8.0 Virtual FlagM + `tbz`/`cbz` folding + A73 `smull`/`movn`/`GPRZeroUpper32` peepholes (`100%` bit-exact): **`duobench_cpu_x64` `-5.5%..-9.7%`** (`793.40 → 716.17 ms` / `757.03 → 715.62 ms`; zero-override Bal **`721.76 ms` med ★ / `678.99 ms` min**), **`duobench_cpu_x86` `-7.9%`** (`847.74 → 780.47 ms`). `W5=3` MIC hit `17,908` 3DMark Bal but regressed polymorphic `int_ms` (`354 → 486 ms`), so kept opt-in. |
| **5.4** | **`ARMSX2 3.0.3 W5` Clang-19 IR PGO + ThinLTO + `ext-tsp` & LLVM `BOLT` Audit** | LLVM `BOLT --instrument` + `perf2bolt -nl` audit + Stage-1/Stage-2 IR PGO + `ext-tsp` A-B-A | **✅ PROMOTED (`/opt/armsx2/usr/bin/armsx2-qt`, `19 MiB`) · ❌ `BOLT --instrument` rejected (ARMv8.1 LSE `SIGILL`)** | Proved `llvm-bolt --instrument` hardcodes ARMv8.1 LSE `stadd x2, [x0]` (`SIGILL` on ARMv8.0-A Cortex-A73) and `perf2bolt -nl` cannot reorder basic blocks without LBR. Replaced with **Clang-19 IR PGO (`22 MiB` real-gameplay `.profraw`) + ThinLTO + `-Wl,-mllvm,-enable-ext-tsp-block-placement=1`**: ***Dirge of Cerberus* `1×` Bal `41.45 → 41.88 FPS (+1.04%)`** standalone → **`42.25 FPS (+1.93% ★ ALL-TIME RECORD)`** with `Mesa W5 SP=2`; ***Dark Cloud* `1.5×` HD `57.51 FPS`**. |
| **5.5** | **`Wine 12.0` Release Check & Combined Zero-Override Verification** | Upstream release check + `Wine 12.0-rc2` (`01..05`) vs `11.16` A/B + zero-override showcase | **⏸ HOLD `/usr/bin/wine` on `11.16` (`12.0` still `-rc2`) · ✅ COMBINED STACK SHATTERS `18,000` 3DMARK!** | Upstream `Wine 12.0` remains `12.0-rc2` (`x64` matched `11.16` at `717.05 ms`, fresh-prefix `x86` WOW64 RC2 exit quirk; `/opt/wine-12.0` reclaimed → `13 GiB` free). Combined zero-override Wave 5 hit **`3DMark Ice Storm` `18,104` Bal ★ / `18,100` Max ★** (`+106.8%` vs `8,755` stock!) and Visual-QA Snowy Narshe ***FFVI*** **`54.22 / 54.76` Bal Stand (`SD 1.09 ms ★`, `PWM 43`) & `53.81 / 55.42` Max Walk ★ (`+8.7%` vs W4)**. |

---

## Pillar 5.1 — Chassis-Aware Balanced Soft-DVFS (`tools/duo-daemons/duo-fan.cpp`)

Reading `battery` (`thermal_zone9`) alongside SoC junction temps in `duo-fan.cpp` lets Balanced mode (`PWM ≤ 80` acoustic cap unchanged) linearly taper up to **`+3.0 °C` L1 (`76 → 79 °C`)** and **`+2.0 °C` L2 (`80 → 82 °C`)** junction headroom (`coolFrac = clamp((41.0 - batteryC) / 3.0, 0, 1)`) plus a `4.0 s` L0 dwell whenever the battery/chassis is genuinely cool (`< 41 °C`). Hard L3/L4 thermal guards, `85 °C` overdrive, and `95 °C` failsafe remain 100% untouched.

### Live Interleaved A-B-A (`3DMark Ice Storm` Balanced `gt2,physics`, Both Screens ON `47/47`)

| Run | Binary | Start SoC | `GT2` FPS | **`Physics` Score (`FPS`)** | Min A73 Cap | Peak SoC | Battery | Max PWM | Verdict |
|---|---|---:|---:|---:|---:|---:|---:|---:|---|
| `w4_1` | Wave 4 `duo-fan` | `50 °C` (cold) | `84.98` | `14,037` (`44.56`) | `2016 MHz` | `78.5 °C` | `34.1 °C` | `75` | Cold control |
| **`w5`** | **Wave 5 `duo-fan`** | **`56 °C` (warm)** | **`83.94`** | **`14,095` (`44.75`) ★ RECORD** | **`2016 MHz`** | **`78.7 °C`** | **`34.7 °C`** | **`79 ≤ 80`** | **✅ PROMOTED (`+453 pts / +3.32%` vs matched `w4_2`!)** |
| `w4_2` | Wave 4 `duo-fan` | `56 °C` (warm) | `83.04` | `13,642` (`43.31`) | `1804 MHz` | `79.6 °C` | `35.0 °C` | `77` | Warm baseline |

---

## Pillar 5.2 — `Mesa 26.3.2-w5` Turnip Adreno 610 (`patches/mesa/0011`)

**Patch:** [`patches/mesa/0011-turnip-a610-wave5-sam-f16-and-ir3.patch`](../../patches/mesa/0011-turnip-a610-wave5-sam-f16-and-ir3.patch) (994 lines across `ir3_nir.c`, `ir3_sched.c`, `ir3_disk_cache.cpp`, `tu_device.cc`, clean `/opt/mesa-a610` Clang 21 ThinLTO + PGO build, `GLIBC ≤ 2.38`, `0` hardcoded staging paths, `0` GPU faults):
- **`DUO_TU_FP16_SAM=0|1|2`:** Fragment color `sam.f32 → sam.f16` promotion. Lifted `GT2` slightly (`80.54 → 80.85/81.22`) but dipped `GT1` (`85.72 → 84.48`, net `-0.12%..-0.28%` Gfx) → **honestly held at `0` default (opt-in)**.
- **`DUO_TU_IR3_HALF_IO=0|1`:** Lossless mediump FS output/input lowering. Hit `gt2` `singleinit` timeout solo → **honestly held at `0` default (opt-in)**.
- **`DUO_TU_IR3_SCHED_PRESSURE=0|1|2`:** 100% lossless pre-RA scheduler tuning for Adreno 610's small 48-vec4 / 96-half merged register file (`=1`: physical merged-reg `reg_size(dst)` weighting; `=2`: adds `(sy)/(ss)` in-flight sync cap `8 → 3` + lower `live_effect` priority).

### Live Hardware Verification (`0` GPU/SMMU Faults)

| Workload / Comparison | `SP=0` (Wave 4 Baseline) | **`SP=2` (Wave 5 Promoted)** | Delta | Verdict |
|---|---:|---:|---:|---|
| **`3DMark Ice Storm GT2` (`4`-run clean sweep)** | `81.31 FPS` mean | **`83.96 FPS` mean** (`83.88 / 84.10 / 83.79 / 84.06`, zero overlap) | **`+3.26%`** | **✅ PROMOTED GLOBALLY** |
| **`3DMark Ice Storm` Zero-Override Full Suite (Bal / Max)** | W4 Bal `17,809` / Max `17,780` | **Bal `18,104` (`GT2 86.71`) / Max `18,100` (`GT2 86.94`) ★** | **`+295 / +320 pts`** | **✅ NEW ALL-TIME RECORDS** |
| **PS2 *Dirge of Cerberus* `1×` Bal (on ARMSX2 W5 PGO)** | `41.88 FPS` (`PerfLog`) | **`42.25 FPS` ★ NEW ALL-TIME RECORD** | **`+0.88%`** (`+1.93%` vs W4) | **✅ STACKS ADDITIVELY** |

---

## Pillar 5.3 — `FEX-2612.1` Wave 5 Cortex-A73 Emitter (`patches/fex/0011`)

**Patch:** [`patches/fex/0011-fex-a73-flags-and-branch-pic.patch`](../../patches/fex/0011-fex-a73-flags-and-branch-pic.patch) (1,321 lines across 12 FEXCore files, `0` warnings, both `libarm64ecfex.dll` & `libwow64fex.dll`, `100%` bit-exact checksums `a341c1f8_630eeb08_1089.728` x64 / `.715` x86):
- **`DUO_FEX_A73_W5=1`:** ARMv8.0-A Virtual FlagM + `tbz`/`cbz` test-and-branch folding.
- **`DUO_FEX_A73_W5=2`:** `=1` + Cortex-A73 `smull`/`movn`/`GPRZeroUpper32` integer peepholes.
- **`DUO_FEX_A73_W5=3`:** `=2` + Direct-Patched Monomorphic Inline Cache (MIC) for indirect branches.

### Controlled Live Mode Sweep & Zero-Override Lock-In (`10.55.0.1`, `100%` Bit-Exact)

| Mode | `duobench_cpu_x64` Sweep 1 | `duobench_cpu_x64` Sweep 2 (`int_ms`) | `duobench_cpu_x86` | `3DMark` Combined | Verdict |
|---|---:|---:|---:|---|---|
| `W5=0` (W4 `FP_MODE=3`) | `793.40 ms` | `757.03 ms` (`395 ms`) | `847.74 ms` | W4 Bal `17,737` | Baseline |
| `W5=1` (Virtual FlagM) | `722.70 ms` (`-8.9%`) | — | — | — | Superseded by `=2` |
| **`W5=2` (+ A73 Peepholes)** | **`716.17 ms` (`-9.7%`)** | **`715.62 ms` (`-5.5%`, `347–358 ms` 6/6!)** | **`780.47 ms` (`-7.9%`)** | **Zero-override `18,104` Bal ★ / `18,100` Max ★** (`Max Phys 14,079` peak) | **✅ GLOBAL DEFAULT (`DUO_FEX_A73_W5=2`)** |
| `W5=3` (+ Direct MIC) | — | Regressed polymorphic `int_ms` (`354 → 486 ms`) | — | `17,908` Bal (`13,972` Phys) | **⏸ Opt-in only** (polymorphic branch regression) |

Zero-override production verification (`DUO_FEX_A73_W5=2`, `100%` bit-exact):
- **Balanced `duobench_cpu_x64`:** `732.18 / 721.76 / 678.99 ms` (**median `721.76 ms` ★ NEW BALANCED RECORD**, min **`678.99 ms` / `147.3 pts`**)
- **Balanced `duobench_cpu_x86`:** `785.37 / 789.88 / 771.10 ms` (**median `785.37 ms`**, min `771.10 ms`)
- **Max `duobench_cpu_x64` / `x86`:** `712.47 / 712.99 ms` (`int_ms 345.5 ms`) · `773.32 / 774.89 ms`

---

## Pillar 5.4 — `ARMSX2 3.0.3 W5` Clang-19 IR PGO + ThinLTO + `ext-tsp` & Honest LLVM `BOLT` Silicon Audit

### 1. Honest ARMv8.0-A Silicon Verdict on LLVM `BOLT` (`bolt-21`)
- **`llvm-bolt --instrument` (`SIGILL` on SM6125):** Cross-instrumenting with `libbolt_rt_instr.a` emits ARMv8.1 LSE atomic `stadd x2, [x0]` (`0xf822001f`), which immediately faults with `SIGILL` on SM6125's ARMv8.0-A Cortex-A73 (`0` LSE support).
- **`perf2bolt -nl` (No-LBR ARM64):** Without hardware Last Branch Record (LBR), `-nl` cannot construct basic-block edge frequencies (`0` functions reordered); additionally, dynamic JITs like `Box64` spend `99.9%` of cycles inside anonymous mmap'd JIT code buffers outside `.text`.
- **Clean ARMv8.0-A Equivalent:** **Clang-19 IR PGO (`-fprofile-use`) + ThinLTO + `-Wl,-mllvm,-enable-ext-tsp-block-placement=1`** delivers BOLT's exact `ext-tsp` edge-guided basic-block layout in 100% pure ARMv8.0-A instructions (`0` LSE, `GLIBC ≤ 2.38`).

### 2. Live Native `PerfLog` A-B-A (`ARMSX2 3.0.3 W5`, `22 MiB` Real-Gameplay `.profraw`, Balanced, `0` GPU Faults)

| PS2 Title & Preset | Wave 4 `ARMSX2 3.0.3` (`W4` A-B-A) | **Wave 5 `ARMSX2` IR PGO + `ext-tsp`** | **Wave 5 `ARMSX2` PGO + `Mesa W5 SP=2`** | Total Gain |
|---|---:|---:|---:|---:|
| ***Dirge of Cerberus* `1×` (Ch. 1 Kalm Rooftop)** | `41.34 / 41.56` (mean `41.45 FPS`) | **`41.88 FPS` (`+1.04%`)** | **`42.25 FPS` ★ ALL-TIME RECORD** *(beats W4 Max `40.59`!)* | **`+1.93%` (`+0.80 FPS`)** |
| ***Dark Cloud* `1.5×` HD QSEED3 (Norune Village)** | `57.47 / 57.43` (mean `57.45 FPS`) | `57.48 FPS` | **`57.51 FPS`** (`1,431` frames peak) | **`+0.10%`** (0 regression) |

---

## Pillar 5.5 — `Wine 12.0` Check, Combined Zero-Override Showcase & Final Gates

### 1. Upstream `Wine 12.0` Release Check
Upstream remains at **`wine-12.0-rc2`** (stable `12.0` not yet tagged). Our 5-patch Wave 5 tarball (`patches/wine/01..05-*-wine12.patch`, `210 MiB`) matched `Wine 11.16` on `duobench_cpu_x64` (`717.05` vs `715.62 ms`), while 32-bit `x86` in a fresh prefix exited early (WOW64 RC2 quirk). `/usr/bin/wine` stays on rock-solid **`Wine 11.16 Hangover`** and `/opt/wine-12.0` was reclaimed (`13 GiB` free on `/`).

### 2. Combined Zero-Override Production Showcase (`10.55.0.1`, Both Screens ON `47/47`, `faults_delta=0`)

| Benchmark / Real-Gameplay Showcase | Wave 4 (`Balanced` / `Max`) | **Wave 5 Zero-Override (`Balanced` `PWM ≤ 80`)** | **Wave 5 Zero-Override (`Max Perf`)** | Verified Takeaway |
|---|---|---|---|---|
| **`3DMark Ice Storm` Overall** (`1280×720`) | `17,809` / `17,780` | **`18,104` ★ ALL-TIME RECORD** | **`18,100` ★ ALL-TIME MAX RECORD** | **Shatters `18,000` (`+295/+320 pts`, `99.98%` Bal/Max parity!)** |
| **`3DMark Ice Storm` Graphics** (`GT1` / `GT2`) | `19,743` / `19,590` | **`19,870` ★** (`86.08` / **`86.71 FPS`**) | **`19,863`** (`85.79` / **`86.94 FPS`**) | **`+3.26%` GT2 via lossless `DUO_TU_IR3_SCHED_PRESSURE=2`** |
| **`3DMark Ice Storm` Physics** (`4×` A73) | `13,289` / `13,949` | **`13,810`** (`43.84 FPS`; **`14,095` ★** solo peak) | **`13,811`** (`43.85 FPS`; `14,079` peak) | **`+521 pts` matched Balanced Physics (`duo-fan W5` + `FEX W5=2`)** |
| **`duobench_cpu_x64` (`s=1`, bit-exact)** | `740.32 ms` / `670.89 ms` | **`721.76 ms` med ★** (`678.99 ms` min / `147.3 pts`) | `712.47 ms` (`int_ms 345.5 ms`) | **`-2.5%` Bal median (`-5.5%..-9.7%` vs `W5=0`), 100% bit-exact** |
| ***FFVI Pixel Remaster* — Snowy Narshe Standing** *(Visual QA PASS, `77.4%` GPU)* | `53.01` (`SD 1.20`, `PWM 47`) / `55.65` (`PWM 77`) | **`54.22 avg / 54.76 med` ★** (`45.63` 1%L, **`1.09 ms` SD ★**, **`PWM 43`**) | `53.76 avg / 55.19 med` (`PWM 77`) | **`+2.28%` Bal Stand, `-9.2%` SD, `-4 PWM` quieter (pixel-perfect QA)** |
| ***FFVI Pixel Remaster* — Snowy Narshe Walking** *(Visual QA PASS, `72.3–73.0%` GPU)* | `49.79` (`PWM 54`) / `49.50` (`PWM 83`) | **`51.12 avg / 54.37 med`** (`PWM 49`) | **`53.81 avg / 55.42 med` ★ ALL-TIME MAX WALK** (`PWM 83`) | **`+2.67%` Bal Walk (`-5 PWM`) · `+8.7%` Max Walk record!** |
| **PS2 *Dirge of Cerberus* `1×` (Ch. 1 Kalm)** | `40.33` / `40.59` | **`42.25 FPS` ★ ALL-TIME RECORD** (`PerfLog`) | — | **`+1.93%` over W4 A-B-A (`+4.1%` vs W4 Max `40.59`)** |

### 3. Final Device Health & Cleanliness Gates (`10.55.0.1`)
- **`toolkit/duo-health-check.sh`:** **`PASS=23 WARN=0 FAIL=0`** (both displays `DSI-1=47` & `serial0-0=47` ON, `duo-fan active`, `InputPlumber active`, PipeWire `effect_input.speaker_loudness` active, `0` failed units).
- **`toolkit/verify-global-persistence.sh`:** **`PASS=50/52`** (`refcount=0`, `0` stray processes, all `15/15` global GPU/GLIBC/FEX vars propagated across systemd user, login shell, `kwin_wayland`, and `plasmashell`; the 2 pre-existing entries are `tainted=512` `TAINT_WARN` + 5 prior `Call trace:` entries from 4-day continuous `345,673 s` uptime — **`0` new GPU/SMMU faults** across all Wave 5 runs).
- **Storage & `/tmp`:** **`13 GiB` free** on `/` (`mmcblk1p89`), **`511 MiB` free** (`1%` used) on `/tmp`.

---

## Wave 6 Addendum — Full Upstream Refresh (`2026-12-18`) & Extra Codegen Frontier

On **`2026-12-18`**, the entire local stack on `10.55.0.1` was refreshed to latest verified upstream releases, rebuilt with **Clang-19/21 IR PGO + ThinLTO + `-Wl,-mllvm,-enable-ext-tsp-block-placement=1`**, and verified with live A/B tests and a clean cold reboot (`0` GPU/SMMU faults, `tainted=0`, **`PASS=23/23` health & `PASS=52/52` global persistence**):

| Component | Before → After (`2026-12-18`) | Live Hardware Verification & Extra Perf Result (`0` Faults) |
|---|---|---|
| **Lean `K1` Kernel** | `7.3.8` → **`7.3.9-nf-va48-a73`** (`511` stable fixes) | `123/123` patches clean (`0` fuzz), `603/603` DTB parity, `2.381 s` boot, `tainted=0`, **`PASS=52/52` persistence** (`7.3.8` kept as `KERNEL.bak-738`) |
| **`FEX-Emu` + `0012`** | `FEX-2612.1` → **`main` (`9e48af430ede`, `+61` commits) + `0012` Adaptive MIC** | **`3DMark Ice Storm` Bal shattered `20,000` Gfx: `18,312 ★` Overall / `20,160 ★` Gfx (`GT1 87.30` / `GT2 88.01`) / `13,865` Phys** (`W5=2`, `duobench` `x64 699.70 ms` / `x86 729.75 ms`); `W5=4` Adaptive MIC hit **`18,317 ★` / `13,909` Phys** (cut `W5=3` `duobench` `int_ms` penalty `491 → 419 ms`, kept opt-in) |
| **`Mesa` Turnip** | `26.3.2-w5` → **`26.3.2-w6` (`ext-tsp`)** | Clang-21 PGO + ThinLTO + `ext-tsp`; live A/B proved **`SP=2` (`20,142` Gfx) beats `SP=3` (`19,965`, `-0.88%`)** → `SP=2` kept global default |
| **`Box64` + `wowbox64`** | `f79fa61c` → **`c1e220fd638b` (`+66` dynarec commits, PGO + `ext-tsp`)** | `wowbox64.dll` bit-exact `865.33 ms` (vs W1 `870.2 ms`); apt `box64` held to prevent shadowing |
| **`ARMSX2`** | `3.0.3` → **`3.0.4` (`+183` commits, PGO + `ext-tsp` + rebased `0001` DS-as-RT)** | Updated `GameIndex.yaml` & Vulkan `tfx.glsl`, `0` missing libs, clean Qt/Wayland init |
| **`Azahar`** | `219d743 + 07` → **`219d743 + 06 + 07 + #2994 Right-Eye Disabler` (PGO + `ext-tsp`)** | Clean backport of `2127.1.1` `#2994` (`08-azahar-right-eye-disabler-backport.patch`) without `2127.1` dual-swapchain freeze; live *Bravely Default* smoke PASS (`0` faults) |
| **`PPSSPP`** | `v2.0` → **`v2.0.1` (`+376` commits, PGO + `ext-tsp` + `assets/`)** | Live *Project Diva Extend* smoke PASS (`0` faults) |
| **`InputPlumber` / `UZDoom` / Tools** | `InputPlumber v0.86.1`, `UZDoom 5.0.4` (`ext-tsp`), `Tailscale 1.106.6`, `yt-dlp 2026.12.12` | **`0` cold-boot `InputPlumber` errors & `0.00 ctx/s` idle**; `yt-dlp` updated 20 months forward for DuoTube; cold-boot `duo-brightness-guard` sync race fixed |
| **Post-Reboot `7.3.9` Zero-Override `3DMark`** | Balanced (`PWM ≤ 80`) / Max Perf | **`17,992` Bal (`Gfx 19,609`, `Phys 13,964 / 44.33`)** / **`18,004` Max (`Gfx 19,634`, `Phys 13,952 / 44.30`)** (`99.93%` Bal/Max parity, `0` faults) |
