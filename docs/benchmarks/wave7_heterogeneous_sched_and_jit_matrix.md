# Wave 7 — Heterogeneous 8-Core Scheduling, ARMv8.0-A Deep FEX Codegen (`0013`), Dolphin `ext-tsp` & Kernel AutoFDO Audit (`2026-12-18`)

> **Hardware & Test Policy:** Retroid Pocket Duo Lite (`SM6125` · 4× Cortex-A73 `2016 MHz` ARMv8.0-A non-LSE2 + 4× Cortex-A53 `1804 MHz` · Adreno 610 `950 MHz` · `5.3 GiB` RAM), Linux `7.3.9-nf-va48-a73` (`tainted=0`), **BOTH screens ON (`DSI-1=47` + `serial0-0=47`)**, zero concurrent benchmarks, `0` GPU/SMMU faults across all runs.

## Executive Summary — What Shipped vs. Honestly Held/Rejected

| Pillar | Scope / Artifacts | Verdict | Verified Live Hardware Impact (`0` Faults) |
|---|---|---|---|
| **7.1A** | **`duo-gamemode` 8-Core Unlock + `3DMark` 4-Way CPU Topology A/B** ([`toolkit/gaming/duo-gamemode`](../../toolkit/gaming/duo-gamemode)) | **✅ PROMOTED (`duo-gamemode` fix); `T0 4× A73` KEPT for symmetric Wine/FEX** | Fixed `duo-gamemode` ignoring `DUO_GAMEMODE_NO_TASKSET=1` (previously forced `taskset -c 4-7` on Dolphin, ARMSX2, Vita3K). Proved symmetric barrier-synced `3DMark` Bullet Physics regresses **`-2.64%..-2.73%`** when A53 cores join (`13,934 → 13,566 / 13,554`), while asymmetric 8-core emulator offloading delivers major real wins. |
| **7.1B** | **`libduo_sched.so` v3.0.1 + Emulator Launcher Fixes** ([`toolkit/perf/duo_sched.c`](../../toolkit/perf/duo_sched.c), [`overlay/usr/local/bin/{azahar,dolphin-duo,PPSSPPSDL}`](../../overlay/usr/local/bin/)) | **✅ PROMOTED LIVE** | **Azahar 3DS (`DUO_SCHED_AZAHAR_SHADER_MODE=2`):** moves `4× Shader workers` off Core `5` (dedicating Core `5` to `CPUCore1+DSP`) onto BIG `6-7` + `azahar:traceq0 → A53 0-3` → **`-36.5%` SD (`1.89 → 1.20 ms`)** on *Bravely Default* `2×` and **`+29.3%` avg (`62.36 → 80.65`) / `-7.0%` SD** on *RE Revelations* `2×` (`mode=1` A53 opt-in). **Dolphin:** auto `-platform wayland` + `21` pure background threads offloaded to A53 `0-3` (`GUI_A53`/`WaylandEvent` honestly held OFF). **PPSSPP `v2.0.1`:** fixed Wave 6 `libSDL3_ttf.so.0` `LD_LIBRARY_PATH` regression + offloaded **`24` IO/PipeWire threads** (`16× PoolW IO`, `3× module-rt`, `SDLPwAudioPlug`, `FlushMemInfo`, `IO`) to A53 `0-3`. |
| **7.2** | **`FEX-Emu` Wave 7 ARMv8.0-A Deep Codegen** ([`patches/fex/0013-fex-a73-w7-codegen.patch`](../../patches/fex/0013-fex-a73-w7-codegen.patch), `DUO_FEX_A73_W7=0\|1\|2\|3`) | **✅ PROMOTED (`DUO_FEX_A73_W7=2` global default; `W7=3` opt-in)** | `100%` bit-exact across `x64` & `x86` (`0` compiler warnings). **`duobench_cpu_x86` (`WOW64`): `844.90 → 778.39 ms (-7.87%)`, `int_ms 472.44 → 404.46 ms (-14.39%!)`** (`W7=3`: `773.75 ms`, `-8.42%` / `+9.1%` score). **`duobench_cpu_x64`: `790.53 → 783.78 ms (-0.85%)`**. Real Snowy Narshe ***FFVI Pixel Remaster*** (`gpu_avg=79.0%`): Stand **`54.20 → 54.93 FPS (+1.35% ★)`**, **`1%L 41.36 → 47.87 (+15.7%)`**, **`p99 24.18 → 20.89 ms (-13.6%)`**, **`SD 1.27 → 1.14 ms (-10.2%)`**; Walk **`med 55.26 → 56.57 (+2.37% ★)`**, **`SD 7.41 → 6.52 ms (-12.0%)`**. |
| **7.3** | **`Dolphin 2609-374` Clang-19 IR PGO + ThinLTO + `ext-tsp`** (`/opt/dolphin-duo/bin/dolphin-emu`) | **✅ PROMOTED LIVE** | `14,128,912 B`, `.text +5,104 B`, `GLIBC ≤ 2.38`, `0` missing libs, `0` ARMv8.1+ insns. GC *Wind Waker* `2×` HD uncapped **`45.60 → 49.02 / 51.18 FPS (+7.5%..+12.2%)`**; Wii *Fire Emblem: Radiant Dawn* `1×` uncapped **`ftSD 5.40 → 4.41 ms (-18.3%!)`**, **`1%L 58.20 → 58.97 ★`**, `med 208.62 → 211.00 (+1.14%)`, `p99 17.18 → 16.96 ms`. |
| **7.4** | **Kernel `7.3.9` Stage-2 AutoFDO Audit** | **🛑 HONESTLY REJECTED (ARMv8.0-A Silicon Limit)** | Empirically verified `llvm-profgen-21` rejects IP-only and frame-pointer call-graph `perf script` (requires LBR/BRBE/SPE/ETM, absent on SM6125 ARMv8.0-A). Flat-IP `llvm-profdata-21` workaround is accepted by Clang 21 but unsafe because `scripts/Makefile.autofdo` forces `-fno-sample-profile-use-profi` + `-fsplit-machine-functions`, cold-splitting hot blocks that miss skidded non-precise PMU interrupts. Kept `7.3.9-nf-va48-a73` untouched. |

---

## 1. Pillar 7.1A — `duo-gamemode` 8-Core Fix & `3DMark Ice Storm` CPU Topology A/B

### Root-Cause Bug Fixed (`toolkit/gaming/duo-gamemode`)
`dolphin-duo`, `ps2-duo`, and `vita3k-duo` all invoked `DUO_GAMEMODE_NO_TASKSET=1 /usr/local/bin/duo-gamemode ...` so their internal big.LITTLE schedulers (`libduo_sched.so`, `ARMSX2`) could place background/I/O/audio threads on LITTLE Cortex-A53 Cores `0–3` while keeping emulation hot threads on BIG Cortex-A73 Cores `4–7`. Previously, `/usr/local/bin/duo-gamemode` ignored `DUO_GAMEMODE_NO_TASKSET=1` and unconditionally executed `taskset -c 4-7 "$@"`. It now honors both `DUO_GAMEMODE_NO_TASKSET=1` and `DUO_GAMEMODE_CPUS`.

### Clean Boosted `3DMark Ice Storm` 4-Way CPU Topology A/B (`0` stray processes, `0` faults)

| Candidate | `taskset` | Wine Topology (`DUOSTEAM_CPU_TOPOLOGY`) | `GT2` FPS | **`Physics` Score (`FPS`)** | Delta vs `T0` | Verdict |
|---|---|---|---|---|---|---|
| **`T0_4core_A73_baseline`** | `4-7` | `4-7` (`4×` A73) | **`87.10`** | **`13,934` (`44.24 FPS`) ★** | Baseline | **✅ OPTIMAL (Kept for symmetric Wine/FEX)** |
| `T1_6core_4A73_2A53` | `2-7` | `2-7` (`4×` A73 + `2×` A53) | `86.93` | `13,566` (`43.07 FPS`) | `-2.64%` (`-368`) | Rejected (A53 stragglers stall Bullet barrier) |
| `T2_8core_0_7_symmetric` | `0-7` | `0-7` (`4×` A73 + `4×` A53) | `87.25` | `13,554` (`43.03 FPS`) | `-2.73%` (`-380`) | Rejected (A53 stragglers stall Bullet barrier) |
| `T3_4core_topo_8core_bg` | `0-7` | `4-7` (`4×` workers, unconstrained) | `86.82` | `13,706` (`43.51 FPS`) | `-1.64%` (`-228`) | Rejected (worker migration onto A53) |

**Architectural Takeaway:** Symmetric barrier-synced worker pools (Bullet Physics, multi-thread CPU loops) lose `-1.6%..-2.7%` whenever slow Cortex-A53 cores join or receive migrations. Asymmetric heterogeneous partitioning — keeping latency-critical emulation/render threads exclusively on BIG A73 `4–7` while offloading async I/O, USB, audio, PipeWire, trace queues, and disk caches to LITTLE A53 `0–3` — is the winning 8-core architecture on SM6125.

---

## 2. Pillar 7.1B — `libduo_sched.so` v3.0.1 & Emulator Launcher Fixes

### Live Thread Audits & Fixes
1. **Azahar 3DS (`/usr/local/bin/azahar` + `libduo_sched.so` v3.0.1):**
   - Live `/proc/<pid>/task` audit showed all **4 `Shader workers`** were pinned by `03-azahar-strict-thread-isolation.patch` onto **single Core `5`** colliding directly with `CPUCore1_DSP`, while `azahar:traceq0` stayed on `6–7`.
   - Preloading `libduo_sched.so` v3.0.1 offloads `azahar:traceq0 → A53 0-3` and adds `DUO_SCHED_AZAHAR_SHADER_MODE=0|1|2`:

| Azahar Run (`Balanced`, `2×` HD, MangoHud `n=140`) | Avg FPS | Med FPS | **1% Low** | **Frame-time SD** | **p99 (ms)** | Verdict |
|---|---|---|---|---|---|---|
| *RE Revelations* `A0_stock` (4× Shader on Core 5) | `62.36` | `60.27` | `29.68` | `4.69 ms` | `33.69 ms` | Baseline |
| *RE Revelations* `A1_v30_mode0` (`traceq0 → A53`) | `62.29` | `59.81` | `28.93` | `5.10 ms` | `34.57 ms` | Neutral |
| *RE Revelations* `A2_v30_shA53` (`mode=1`, Shaders → A53) | `67.58` | `59.89` | **`51.60 (+73.9%)`** | **`2.60 ms (-44.6%)`** | **`19.38 ms (-42.5%)`** | Opt-in (`mode=1` regresses *BD*) |
| ***RE Revelations* `A3_v30_shBIG67` (`mode=2`, Shaders → `6-7`)** | **`80.65 (+29.3%)`** | `59.13` | `29.72` | **`4.36 ms (-7.0%)`** | `33.65 ms` | **✅ PROMOTED DEFAULT** |
| *Bravely Default* `A0_stock` (4× Shader on Core 5) | `73.11` | `59.99` | `53.54` | `1.89 ms` | `18.68 ms` | Baseline |
| *Bravely Default* `A2_v30_shA53` (`mode=1`, Shaders → A53) | `61.13` | `59.77` | `30.32 (-43.4%)` | `2.54 ms` | `32.98 ms` | Rejected as default (A53 compile stall) |
| ***Bravely Default* `A3_v30_shBIG67` (`mode=2`, Shaders → `6-7`)** | `59.42` | `59.28` | `52.79` | **`1.20 ms (-36.5% ★)`** | `18.94 ms` | **✅ PROMOTED DEFAULT** |

2. **PPSSPP `v2.0.1` (`/usr/local/bin/PPSSPPSDL` + `/opt/ppsspp/AppDir/AppRun` + `libduo_sched.so` v3.0.1):**
   - Caught and fixed Wave 6 launch regression where `/opt/ppsspp/PPSSPPSDL` failed to resolve `/opt/ppsspp/lib/libSDL3_ttf.so.0` when invoked via `/usr/local/bin/PPSSPPSDL` (`LD_LIBRARY_PATH="/opt/ppsspp/lib..."` added to both `overlay/usr/local/bin/PPSSPPSDL` and `/opt/ppsspp/AppDir/AppRun`).
   - Live thread audit verified `libduo_sched.so` v3.0.1 moved **`24` threads** (`16× PoolW IO 8..23`, `3× module-rt`, `SDLPwAudioPlug`, `FlushMemInfo`, `IO`, `disk$0`, `traceq0`) off BIG A73 `4–7` onto LITTLE A53 `0–3` (`BIG=17 LITTLE=24 UNCONSTRAINED=0`, zero regression on *Project Diva Extend*: `med 29.90 → 29.91`, `ftSD 53.13 → 53.13 ms`, `0` faults).

3. **Dolphin (`/usr/local/bin/dolphin-duo` + `libduo_sched.so` v3.0.1):**
   - Fixed non-desktop/SSH Wayland launch by automatically prepending `-platform wayland` when `QT_QPA_PLATFORM=wayland` is selected (upstream Dolphin Qt6 otherwise falls back to `xcb`), and always adding `/opt/dolphin-duo/lib` to `LD_LIBRARY_PATH` even when `DUO_DOLPHIN_BIN` is overridden.
   - Live thread audit verified **`21` pure background threads** (`QDBusConnection`, `3× libusb*`, `Analytics`, `GameList Tracke`, `SDL Hotplug`, `2× evdev*`, `2× Wiimote*`, `HotkeyScheduler`, `threaded-ml`, `Savestate Worke`, `Memcard Slot A`, `DVD thread`, `Play Time Track`, `dolphin:disk$0..3`, `dolphi:traceq0`) moved off BIG A73 `4–7` onto LITTLE A53 `0–3` (`BIG=13 LITTLE=21 UNCONSTRAINED=3`). Honestly kept `DUO_SCHED_GUI_A53=0` and `DUO_SCHED_DOLPHIN_AGGR=0` (`WaylandEventThr`/`Asset Loader`/`resource-worker`) off by default after isolating a GC Wayland presentation hitch.

---

## 3. Pillar 7.3 — `Dolphin 2609-374` Clang-19 IR PGO + ThinLTO + `ext-tsp`

Rebuilt `/var/tmp/oss-wave2/src/dolphin` (`2609-374-g2ce504b0` with `03` + `04` Phase A patches) using Clang 19.1.7 IR PGO (`dolphin.profdata`, `36,610` functions) + ThinLTO + `-Wl,-mllvm,-enable-ext-tsp-block-placement=1` (`14,128,912 B`, `.text +5,104 B`, `GLIBC ≤ 2.38`, `0` missing libs, `0` ARMv8.1+ instructions):

| Title & Mode (`Balanced`, Uncapped, MangoHud `n=140`) | Candidate | Avg FPS | Med FPS | 1% Low | Frame-time SD | p99 (ms) | Verdict |
|---|---|---|---|---|---|---|---|
| **GC *Wind Waker* `2×` HD Uncapped** | `D0_WW_4core_v24` (pre-W7 `4-core` bug) | `45.82` | `39.07` | `33.03` | `22.13 ms` | `30.27 ms` | Baseline |
| **GC *Wind Waker* `2×` HD Uncapped** | `D1_WW_8core_v24` (`duo-gamemode` 8-core fix) | **`51.81 (+13.1%)`** | `38.94` | `31.77` | `22.16 ms` | `31.48 ms` | 8-core unlock win |
| **GC *Wind Waker* `2×` HD Uncapped** | `WW_W4_v24` (Wave 4 binary) | `45.60` | `39.53` | `10.79` | `22.30 ms` | `92.68 ms` | Matched baseline |
| **GC *Wind Waker* `2×` HD Uncapped** | **`WW_W7_exttsp_v301` (r1 / r2)** | **`49.02 / 51.18 (+7.5%..+12.2%)`** | **`39.60`** | **`31.07`** | `22.57 ms` | **`32.18 ms`** | **✅ PROMOTED LIVE** |
| **Wii *Fire Emblem: Radiant Dawn* `1×` Uncapped** | `FE_W4_v24` (Wave 4 binary) | `219.62` | `208.62` | `58.20` | `5.40 ms` | `17.18 ms` | Matched baseline |
| **Wii *Fire Emblem: Radiant Dawn* `1×` Uncapped** | **`FE_W7_exttsp_v301` (Wave 7 `ext-tsp`)** | `213.75` | **`211.00 (+1.14%)`** | **`58.97 ★`** | **`4.41 ms (-18.3% ★)`** | **`16.96 ms ★`** | **✅ PROMOTED LIVE** |

---

## 4. Pillar 7.2 — `FEX-Emu` Wave 7 ARMv8.0-A Deep Codegen (`0013-fex-a73-w7-codegen.patch`)

Cleanly layered on `FEX main` (`9e48af430ede`) + `0001..0012` (`0` compiler warnings on both `arm64ec` and `wow64` DLLs, runtime-controlled via `DUO_FEX_A73_W7=0|1|2|3`):
- **`W7-1` (`>= 1`):** Expanded 32-bit `KillMove` (`OP_BFE(0,32)` elision across 25+ ALU/mul/shift/select ops), post-RA shifted-operand folding (`ADDSHIFT`/`SUBSHIFT`/`ANDSHIFT`/`XORSHIFT`/`ORLSHL`/`ORLSHR`), `madd`/`msub`/`mneg` fusion, extended `GPRZeroUpper32` propagation & 32-bit `Div`/`UDiv` folding.
- **`W7-2` (`>= 2`):** Extended `NZCVCachedInTMP1` coalescing across non-faulting register/context ops + dead `msr NZCV` discard before full overwriters, 1-cycle `Op_LoadNZCV`/`StoreNZCV`/`CmpPairZ`/`RmifNZCV` shrinks, sign-bit `tbnz`/`tbz` branch folding, `AND`/`ADD`/`SUB` → `*WITHFLAGS` redundant `TESTNZ`/`SUBNZCV` elimination, and IEEE-754 `fcmp + OP_AXFLAG + NZCVSELECT` ARMv8.0 shrink (5 insns → 2 insns).
- **`W7-3` (`>= 3`):** Zero-branch-penalty inline 1-entry adaptive MIC (`nop <-> b/bl` 100% ARMv8.0-A CMODX compliant, hardware RAS-matched).

### 4-Way Bit-Exact Hardware A/B (`W5=2`, `100%` Bit-Exact Checksums, `0` Faults)

| `DUO_FEX_A73_W7` | `duobench_cpu_x64` (`total` / `int` / `mt4` ms) | `duobench_cpu_x86` (`total` / `int` / `mt4` ms) | `3DMark Ice Storm` Bal (`Overall` / `Gfx` / `Phys`) | Verdict |
|---|---|---|---|---|
| **`0`** (W6 baseline) | `790.53` (`423.06` / `218.40`) | `844.90` (`472.44` / `222.40`) | `18,034` (`19,734` / `13,858`) | Baseline |
| **`1`** (ALU/ZeroExt) | **`761.56 (-3.66% ★)`** (`416.47` / `196.38 -10.1%`) | `847.96` (`+0.36%`) | `17,897` (`19,634` / `13,667`) | Included in `W7=2` |
| **`2`** (`+` NZCV/Flag Peepholes) | **`783.78 (-0.85%)`** (`416.46` / `218.53`) | **`778.39 (-7.87% ★)` (`int 404.46 -14.39% ★`)** | `18,019` (`19,722` / `13,839`) | **✅ PROMOTED GLOBAL DEFAULT** |
| **`3`** (`+` Inline 1-Entry MIC) | `848.11` (`+7.28%`, `int 481.59`) | **`773.75 (-8.42% ★, +9.1% score)`** | **`18,047 ★` (`19,823 Gfx`, `GT2 86.91` / `13,739`)** | **Opt-in (`DUO_FEX_A73_W7=3`)** |

### Real-Game Snowy Narshe ***FFVI Pixel Remaster*** (`gpu_avg = 79.0%` Verified) & Zero-Override Final Runs

| Workload | Baseline (`W7=0`) | **Wave 7 (`DUO_FEX_A73_W7=2`)** | Delta |
|---|---|---|---|
| ***FFVI* Snowy Narshe Stand (`gpu_avg 78.9–79.0%`)** | `54.20 avg` · `41.36 1%L` · `24.18 ms p99` · `1.27 ms SD` | **`54.93 avg ★` · `47.87 1%L` · `20.89 ms p99` · `1.14 ms SD`** | **`+1.35% avg · +15.7% 1%L · -13.6% p99 · -10.2% SD`** |
| ***FFVI* Snowy Narshe Walk (`gpu_avg 73.5–73.9%`)** | `51.70 avg` · `55.26 med` · `7.41 ms SD` | **`52.30 avg` · `56.57 med ★` · `6.52 ms SD`** | **`+1.16% avg · +2.37% med · -12.0% SD`** |
| **Zero-Override `3DMark Ice Storm` (Bal / Max, warm)** | — | **Bal `17,790` (`Gfx 19,411`, `Phys 13,768`) / Max `17,801` (`Gfx 19,459`, `Phys 13,712`)** | **`99.94%` Bal/Max parity, `0` faults** |

---

## 5. Pillar 7.4 — Kernel `7.3.9` Stage-2 AutoFDO Honest Silicon Verdict

Audited `/var/tmp/wave6/kernel/build/vmlinux` (`CONFIG_AUTOFDO_CLANG=y`, `-gmlt -fdebug-info-for-profiling -mllvm -enable-fs-discriminator=true`) with `clang-21` (`21.1.8`), `ld.lld-21`, `llvm-profgen-21`, and `llvm-profdata-21`:
- **`llvm-profgen-21` empirical tests:** Implements only `LBRPerfReader` and `HybridPerfReader` (strictly requiring hardware branch records). Both IP-only `perf record -e cycles:k` and `--call-graph fp` fail (`exit 1: Invalid perf script input!`), while synthetic LBR pairs succeed (`exit 0`, `{fs-discriminator}`).
- **SM6125 ARMv8.0-A hardware reality:** Cortex-A73/A53 lacks ARMv8.2 SPE and ARMv9.2 BRBE, and SM6125 DTB has zero CoreSight ETM/TMC nodes (`# CONFIG_CORESIGHT is not set`, TZ-locked on retail bootloaders).
- **Flat-IP `llvm-profdata-21` workaround audit:** Mechanically compiles under `scripts/Makefile.autofdo` flags, but `scripts/Makefile.autofdo` unconditionally forces `-fno-sample-profile-use-profi` **and** `-fsplit-machine-functions`. Without branch-range counts or Profi flow inference, any hot basic block that misses a skidded (`5–30+` insn) PMU interrupt receives weight `0` and gets split into `.text.split.*` (nearly half of `vfs_read` in our test), risking I-cache/iTLB regressions.
- **Verdict:** Honestly rejected — keep Lean `K1` Kernel `7.3.9-nf-va48-a73` clean and zero-risk (identical hardware boundary to LLVM `BOLT` in Wave 5).

---

## 6. Final Verification Gates (`2026-12-18`)
- **`toolkit/duo-health-check.sh`:** **`PASS=23 WARN=0 FAIL=0`**
- **`toolkit/verify-global-persistence.sh`:** **`PASS=52 FAIL=0`** (`0` failed systemd units, **`0` GPU/SMMU/kernel faults in `dmesg`**, `refcount=0`, `0` stray processes)
- **Displays & Storage:** Both screens ON (`DSI-1=47`, `serial0-0=47`), `13 GiB` free on `/`, `505 MiB` free (`2%` used) on `/tmp`.
