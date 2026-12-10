# Performance and resource use

Measurements taken on the device (SM6125, Debian 13, Plasma 6.3.6, 5.3 GiB RAM).

<div align="center">
  <img src="assets/performance_progression.png" alt="DuoLinux shared-timeline performance progression from initial Mesa 25.0.7 baseline (M0) through Phases A-C (fd48507) on SM6125" width="100%" />
  <p><em>Shared-timeline progression across 11 hardware-verified milestones (<code>M0</code> Mesa 25.0.7 baseline → <code>Phases A–C</code> <code>fd48507</code>: Mesa <code>0007</code> FP16 FS, FEX <code>0005..0008</code>, DXVK UMA, universal <code>libduo_sched.so</code> v2, Lean <code>K1</code> Kernel <code>7.2.11-nf-va48-a73-p2</code>) — reproduced via <a href="../toolkit/bench/generate-perf-charts.py"><code>toolkit/bench/generate-perf-charts.py</code></a>.</em></p>
</div>

<div align="center">
  <img src="assets/system_workload_overview.png" alt="DuoLinux SM6125 physical silicon utilization and matched Balanced vs. Max Performance real in-game gameplay, emulation, and 1080p60 video frame rates" width="100%" />
  <p><em>Real-world SM6125 physical silicon utilization (<code>99.5%</code> Adreno 610 FP32, <code>100%</code> KWin direct-scanout bypass, <code>85.4%</code> LPDDR4X DC ZVA) and matched Balanced vs. Max Performance frame rates across real in-game Tier 1 ARM64 PC titles, Tier 2 DXVK, NFSU2 Recompiled, retro 3D emulators, and <code>1080p60</code> Vulkan video (<code>0</code> faults).</em></p>
</div>

## Balanced (`PWM ≤ 80`) vs. Max Performance (`2016/950 MHz`) Master Scorecard (`fd48507` · `2026-12-10`)

All **54 matched live hardware runs** below were executed back-to-back on `10.55.0.1` (`7.2.11-nf-va48-a73-p2`, `Mesa 26.3.1` `0001..0007`, `Wine 11.16 Hangover`, `FEX-2612` `0001..0008`, `DXVK 2.7.1` ICF + UMA, universal `libduo_sched.so` v2) via official `/usr/local/bin/duo-power-profile set balanced` (`PWM ≤ 80` quiet cap) vs. `performance` (`2016/950 MHz` locked, unlocked fan), with **`0` GPU/SMMU faults** and **`0` PipeWire audio xruns**:

### Headline Synthetics (`Balanced` vs. `Max Performance`)

| Benchmark | Balanced (`PWM ≤ 80`) | **Max Performance (Unlocked Fan)** | Max vs. Balanced |
|---|---:|---:|---|
| **`3DMark Ice Storm` Overall** (`1280×720` DX11) | **`17,268`** *(Phase C peak `17,304` · `PWM 79`)* | **`17,526` ★ ALL-TIME PEAK** (`PWM 140`) | **`+258` (`+1.5%`)** |
| **`3DMark Ice Storm` Graphics** (`GT1` / `GT2`) | **`19,324`** (`84.94` / `83.12 FPS`) | **`19,321`** (`84.94` / `83.09 FPS`) | `0.0%` — Balanced already at 100% GPU peak! |
| **`3DMark Ice Storm` Physics** (`4×` Cortex-A73) | **`12,583`** (`39.95 FPS`, avg A73 `1,852 MHz`) | **`13,226` ★** (`41.99 FPS`, avg A73 `2,013.5 MHz`) | **`+643` (`+5.1%`, `+2.04 FPS`)** |
| **`duobench_cpu_x64.exe`** (`--scale 1`, 2-run mean) | `717.33 ms` (`139.4 pts`, `int 358.28 ms`, bit-exact) | **`713.43 ms`** (`140.2 pts`, `int 345.62 ms`, bit-exact) | **`-3.5%` integer**, `100%` bit-exact |
| **LPDDR4X-1804 DRAM `1T` `DC ZVA` / `STP`** (`64 MiB`, Dual ON) | **`12.14`** / `12.11 GB/s` (`84.1%` wire peak, `PWM 47`) | **`12.33`** / `12.13 GB/s` (`85.4%` wire peak, `PWM 53`) | Identical `1804.8 MHz` BIMC lock |
| **LPDDR4X-1804 DRAM `1T` Copy / `2T` Read** (`64 MiB`, Dual ON) | **`10.78`** / **`10.27 GB/s`** (`74.6%` / `71.1%`) | `10.47` / `10.17 GB/s` (`72.5%` / `70.4%`) | Parity within run variance |

### Installed Steam Showcase, Native Recompiled Port & Flagship Emulators (`Balanced` vs. `Max Performance`)

| Category & Title (Active Scene) | Target | Balanced (`PWM ≤ 80`) Avg / Med (`1%`, `PWM`) | **Max Performance** Avg / Med (`1%`, `PWM`) | Delta & Engineering Takeaway |
|---|---:|---|---|---|
| **Steam** — *Slay the Spire* (`60 Hz` / `--fps 0`) | `60` | **`60.78 / 59.67`** (`55.98`, `PWM 42`) · Uncap **`110.46`** | **`58.84 / 59.60`** (`36.30`, `PWM 74`) · Uncap `108.32` | 🟢 Locked in both (`92%` GPU wall uncap; Bal `-32 PWM`) |
| **Steam** — *Brotato* Wave 3 (`60 Hz` / `--fps 0`) | `60` | **`62.46 / 60.03`** (`53.55`, `PWM 57`) · Uncap **`127.23`** | **`57.94 / 59.50`** (`31.09`, `PWM 73`) · Uncap `116.41` | 🟢 Locked in both (`92%` GPU wall uncap; Bal `-16 PWM`) |
| **Steam** — *CrossCode* Hideout (`60 Hz`) | `60` | **`59.61 / 59.86`** (`48.62`, `SD 0.51`, `PWM 68`) | **`59.62 / 59.86`** (`51.88`, `SD 0.37`, `PWM 93`) | 🟢 Locked (`1% +3.26`, `SD -27%` in Max; Bal `-25 PWM`) |
| **Steam** — *FF VI PR* Narshe (Stand / Walk) | `60` | `46.54 / 48.28` · `40.79 / 41.70` (`PWM 59`) | `41.86 / 47.93` · `40.98 / 41.98` (`PWM 99`) | Med parity (`48.3` vs `47.9`); Bal `-40 PWM` quieter |
| **Port** — *NFS: Underground 2* (`--cap30` / `--cap60`) | `30`/`60` | **`29.67 / 29.66`** (`PWM 58`) · `47.31` Open / `48.71` Grid | **`29.85 / 29.94`** (`PWM 85`) · `40.49` Open / `44.04` Grid | 🟢 Locked 30 in both · `44–49` cap60 (Bal `-27–37 PWM`) |
| **PS2** — *Dark Cloud* (`2×` HD / `1×` Native) | `60` | `47.86 / 49.42` (`PWM 60`) · **`59.78 / 59.87`** (`PWM 77`) | **`53.27 / 55.60`** (`PWM 96`) · **`59.70 / 59.86`** (`PWM 98`) | **`+11.3%` (`+5.41 FPS`) on `2×` HD in Max!** |
| **PS2** — *Dirge of Cerberus: FFVII* (`1×`) | `60` | `37.65 / 38.16` (`26.13`, `PWM 63`) | **`38.68 / 39.48`** (`27.34`, `PWM 104`) | **`+2.7%` (`+1.03 FPS`, `1% +1.21`) in Max** |
| **3DS** — *RE Revelations* (`1×` / `2×` `DRS=0`) | `30` | **`32.20 / 32.09`** (`PWM 35`) · `19.08 / 20.81` (`PWM 30`) | **`34.27 / 37.21`** (`PWM 73`) · `19.02 / 19.56` (`PWM 73`) | **`+6.4%` headroom on `1×` in Max** · `2×` GPU-bound |
| **3DS** — *Bravely Default* (`2×` HD, Dual) | `60` | **`59.81 / 59.98`** (`29.41`, `SD 9.52`, `PWM 41`) | **`59.85 / 59.82`** (`30.97`, `SD 7.85`, `PWM 71`) | 🟢 Locked in both (`SD -18%` in Max; Bal `-30 PWM`) |
| **Wii** — *FE: Radiant Dawn* (`1×` QSEED3+RCAS) | `60` | **`59.85 / 59.92`** (`46.37`, `p99 21.02`, `PWM 61`) | **`59.75 / 59.85`** (`49.30`, `p99 18.97`, `PWM 89`) | 🟢 Locked in both (`1% +2.93` in Max; Bal `-28 PWM`) |
| **GC** — *Wind Waker* (`1×` / `1.5×` / `2×`) | `30` | **`29.90`** / **`29.89`** / **`26.01`** (`PWM 47–70`) | **`29.90`** / **`29.89`** / `25.93` (`PWM 84–90`) | GPU-bound parity; Bal `14–40 PWM` quieter |
| **GC** — *Twilight Princess* (`1×` / `2×` HD) | `30` | **`29.92`** / **`29.70`** (`PWM 49–67`) | **`29.92`** / **`29.73`** (`PWM 78–89`) | 🟢 Locked full `2×` HD in both; Bal `11–40 PWM` quieter |
| **PSP / PS1 / NDS / Vita** (`4×` / `4×` / `1×` / `2×`) | `30`/`60` | **`29.83`** / **`59.80`** / **`59.80`** / **`60.00`** (`PWM 26–62`) | **`29.83`** / **`59.80`** / **`59.80`** / **`60.00`** (`SD -47%` Vita) | 🟢 Locked in both; Bal `17–38 PWM` quieter |

> **Library Sweep Note:** The 39 uninstalled Wave 1–5 Steam titles in [`docs/GAME_COMPATIBILITY.md`](GAME_COMPATIBILITY.md) were measured during our **Balanced Mode (`PWM ≤ 80`)** library sweep and honestly display `—` for Max Performance (never fabricated).

---

## Current Measured Baseline (Lean `K1` `7.2.11-nf-va48-a73-p2` + `Mesa 26.3.1` `0001..0007` + Phases A–C `fd48507`, `2026-12-10`)

Subsequent C++20 rewrites, idle polling elimination, fan-curve tuning, `kaccess` removal, `duo-irq-affinity` peripheral IRQ isolation, **Lean C3 Clang 21.1.8 ThinLTO `K1` kernel `7.2.11-nf-va48-a73-p2`** (`96` patches `0001..0096`, `NR_CPUS=8`, `NUMA=n`, `KVM=n`, `INIT_STACK_NONE`, `0` stack canaries vs `13,838`, `0` dead `paciasp` NOPs vs `133,121`, `.text -6.1%`, `-74.3%` modules, `+COMPAT_VDSO`, `48-bit VA` + exact `1804.8 MHz` BIMC `phase2b.dtb`), **Clang IR PGO + ThinLTO + Safe ICF + `DT_RELR` + `0001..0007` `Mesa 26.3.1`** (incl. `0004` `A6XX_2D` direct scanout, `0005` `ir3 /3`, `0006` A610 LRZ, `0007` guarded `DUO_TU_FP16_FS=1`), **`FEX-2612` `0001..0008`** (`2 MiB` PMD, `RET x30` RAS, `ubfiz` L1, ARMv8.0 non-LSE2 `SIGBUS` & lock-free `CallRetStack` fixes), **3-band native PipeWire C biquad speaker DSP** (`-79%` BUSY, `0.0us` suspended idle & USB-C bypass), Cortex-A73 ARM64EC `DXVK 2.7.1` ICF (`maxChunkSize=32`, `d3d9.maxFrameLatency=1`, `enableDescriptorBuffer=False`, matched `x32/{d3d8,d3d9}`) + `vkd3d-proton v2.14.1` (D3D12), universal **`libduo_sched.so` v2** (replacing legacy `libduo_dolphin_opt.so`, `libduo_ps2_opt.so`, `libduo_winetopo.so`), opt-in `VkLayer_duo_rcas` (`DUO_VK_RCAS=0` default), and **`16` Tier 1 native ARM64 engines** superseded all earlier baselines:

| Metric | Early Python Baseline | Current Measured (`fd48507` Phases A–C, `2026-12-10`) | Delta |
|---|---:|---:|---|
| **Always-on Duo daemons RSS / PSS** | `59.6 MiB` RSS (`55 MiB` PSS, Python 3) + `kaccess` `27 MiB` | **`14.99 MiB` RSS / `3.07 MiB` unique PSS** (C++20, `0` idle Python, `kaccess=0`) | **`-74.8%` RSS / `-94.4%` unique PSS** |
| **PipeWire Speaker DSP (`90-duo-loudness.conf`)** | `lsp-plugins-lv2` (`472–540 µs` @ 1024 / `187–211 µs` @ 256, `4.0–8.0%` CPU) | **3-band native PipeWire `builtin` C biquads (`103–112 µs` @ 1024 / `36–48 µs` @ 256, `2.1–4.2%` CPU, `0.0us` suspended idle & USB-C bypass, `0` xruns)** | **`-79%` BUSY / `-47%` CPU / `0%` LV2** |
| **`InputPlumber 0.85.0` settled idle** | `~4.4%` 1-core / `451.2 ctx/s` | **`0.000%` CPU / `0.00 ctx/s`** (all 8 threads) | **`-100%`** (`0004-zero-idle-poll.patch`) |
| **`pwmfan` (`duo-fan`) at idle & Balanced** | `4,516 RPM` / `162.8` GPIO IRQs/s | **`0 RPM` idle** · **`L5-V4` Balanced `2016↔1804 MHz` quiet boost (`+4.95%` burst @ `pwm=0`, `PWM ≤ 80` zero-whine cap)** | **Silent idle · zero whine** |
| **`IRQ 11` (`arch_timer`) settled idle** | `452.9 /s` | **`64.5 /s` ★** *(down from `75.3 /s` P2B & `88.2 /s` `EXP-17`)* | **`-85.8%`** (`-14.3%` vs P2B) |
| **Full Cortex-A73 `4–7` OS/IRQ/Workqueue Isolation** | Mixed `0-7` (14 `system.slice` + 21 user bg PIDs, 116 IRQs, `ff` workqueues) | **`0` `system.slice` PIDs, `0` user bg PIDs, `0` peripheral SPIs (`53` pinned), `0` unbound `kworker/u*`, `11/11` workqueues `0f`, `48/48` movable kthreads on A53 `0–3`**, `uclamp.max=40` (`-105 mW`) | **`-62.9%`** A73 wakeup, **`-90.0%`** `nivcsw`, **`0`** PipeWire xruns |
| **Kernel + initrd boot / Verification Gates** | `17.957 s` (`39-bit VA`) | **`2.625 s` ★** (`6.84×`; `graphical.target 25.621 s`) · **Lean `K1` `7.2.11-nf-va48-a73-p2`** · **`23/23` Health + `52/52` Persistence + `12/12` DuoSteam & `12/12` DuoRetroid Selftests PASS** | `tainted=0`, `/mnt/boot` `ro`, `0` GPU/SMMU/Venus faults |
| **Global Fullscreen Direct Scanout (`Mesa 26.3.1` `0004` `A6XX_2D`)** | KWin `AR30` GPU rotation (`19–67%` KWin GPU) | **`plane-0` `XR24`/`XB24` UBWC direct scanout (`0.00%` KWin GPU)** (`PPSSPP`, `Azahar` BOTH screens, `ARMSX2`, `melonDS`, `Flycast`, `mpv`, `FF6`/`FFIX` QSEED3 `XB24`) | **`-99–100%` KWin GPU** (`0` double-rotation) |
| **1080p Hardware Video (`libmpv2` `waylandvk` + `/etc/mpv/mpv.conf`)** | Software decode / `855` VO drops @ `1080p60` (`EXP-17` GLES) | **`1080p30` `30.00 FPS` (`0` drops, Venus HW)** · **`1080p60` `60.00 FPS` avg/med (`0` dec / `0` VO drops)** · **BOTH `plane-0` `XR24` UBWC `0.00%` KWin GPU, `0 RPM` cold** | **`-100%` `1080p60` drops · `0.00%` KWin GPU** |
| **Full-System Gaming, ARM64EC & Retro (`Balanced` / `Max`)** | Old Bal `20.7` FF6 Narshe / `8,755` 3DMark / `10.8` duobench / `21.1` PS2 | **`3DMark` `17,268` Bal (`17,304` peak, `PWM 79`) / `17,526` Max ★ (`Gfx 19,324`, `Phys 13,226`)** · **`duobench_cpu_x64` `717.3` Bal / `713.4 ms` Max** · **`NFSU2` `--cap30` `29.67`/`29.85` locked & `--cap60` `48.71` Grid / `47.31` Open** · **Dolphin GC *WW* `1.5×` `29.89` & *TP* `2×` `29.70`/`29.73` locked, Wii *Radiant Dawn* `59.85`/`59.75` locked** · **PS2 *Dark Cloud* `1×` `59.78` / `2×` `47.86→53.27` Max (`+11.3%`)** · **3DS *Bravely Default* `2×` `59.81`/`59.85` & *RE Rev* `1×` `32.20→34.27` Max** · **16 Tier 1 ARM64 engines** | All-time SM6125 records across every subsystem (`0` faults) |

### Historical 7-Way CPU Pipeline Progression (`PRE → M9 Ceiling-Breaker`, `2026-12-05` — superseded at the top by Phases A–C `fd48507` `17,526` Max / `17,268` Bal)

End-to-end 6-stage CPU architecture audit, 30 industry interventions (`C1-1`..`C6-5`), 18 novel SM6125 interventions (`N1-1`..`N6-3`), 3 Phase 2B Boot/DTB unlocks (`C4-1`, `C1-5`, `C2-5`), the 6 Silicon Levers (`All-6`), Deep Frontiers (`M8`), and **Ceiling-Breaker (`M9`)** (**Lead A:** `Mesa 26.3.1` `0006` Adreno 610 LRZ fast-clear/feedback/dir-tracking + `DXVK 2.7.1` ARM64EC `gc-sections+ICF` `-31.8%`; **Lead B:** FEX-2612 BTB root-cause + JIT ceiling proof; **Lead C:** Lean C3 Clang ThinLTO `K1` kernel **`7.2.11-nf-va48-a73-p2`**, `NR_CPUS=8`, `NUMA=n`, `KVM=n`, `0` stack canaries, `.text -6.1%`, 2× consecutive cold-reboot verified) via identical 2-iteration [`toolkit/bench/cpu-full-suite.sh`](../toolkit/bench/cpu-full-suite.sh) runs ([`cpu_pre_baseline.json`](benchmarks/cpu_pre_baseline.json) → [`cpu_post_optimized.json`](benchmarks/cpu_post_optimized.json) → [`cpu_post_novel.json`](benchmarks/cpu_post_novel.json) → [`cpu_post_phase2b.json`](benchmarks/cpu_post_phase2b.json) → [`cpu_post_all6.json`](benchmarks/cpu_post_all6.json) → [`cpu_post_deep.json`](benchmarks/cpu_post_deep.json) → [`cpu_post_m9.json`](benchmarks/cpu_post_m9.json) + [`system_post_m9.json`](benchmarks/system_post_m9.json); complete A/B decision tables in [**`docs/CPU_ARCHITECTURE_OPTIMIZATION_LAB.md`**](CPU_ARCHITECTURE_OPTIMIZATION_LAB.md) §8–§10):

| Category / Stage | Metric | PRE (`f86e01d`) | Industry (`91c82fe`) | Novel (`5ca184d`) | Phase 2B (`c89e400`) | All-6 (`va48-a73`) | Deep (`M8`) | **Ceiling-Breaker (`M9`)** | **Total Gain (vs PRE)** |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| **Suite** | Total 6-Stage + 3DMark Wall (`s`) | `492.74` | `435.93` | `426.85` | `319.94` | `320.43` | `312.83` | **`337.37`** *(incl. 24 s cool)* | **`-31.5%`** (`0` faults) |
| **S1+S2** | **Ptr-Chase `2 / 16 / 64 MB` (Auto)** | `214.7 / 328.1 / 382.8 ns` | `211.8 / 297.6 / 322.0` | `195.0 / 272.9 / 274.1` | `106.4 / 144.4 / 148.0` | `106.2 / 144.3 / 147.9` | `105.9 / 144.3 / 147.9` | **`106.3 / 144.3 / 147.9 ns`** | **`-50.5 / -56.0 / -61.4%`** |
| **S1 IPC** | `Int ALU 4T` · `SGEMM 4T` · `CRC32 4T` | `3,874` · `17.42 G` · `1,396` | `3,865` · `17.28 G` · `4,290` | `3,860` · `17.25 G` · `4,163` | `4,015` · `17.84 G` · `5,093` | `3,987` · `18.02 G` · `5,075` | `3,996` · `17.92 G` · `5,158` | **`3,990` · `17.90 G` · `5,102 MB/s`** | **`+3.0%` · `+2.8%` · `3.65×`** |
| **S2 VM** | **Anon Page Fault `64 MB` `1T` / `4T`** | `29.4` / `78.1 K/s` | `289.3` / `875.8` | `1,949.3` / `2,068.7` | `2,251.9` / `2,155.3` | `2,244.0` / `2,156.5` | `2,342.3` / `2,320.2` | **`2,293.5` / `2,176.9 K/s`** | **`78.0×`** / **`27.9×`** |
| **S2 Zram** | **LZ4 Comp / Decomp · `zstd 1T` D / `4T` C** | `112.3 / 101.9` · `187.2 / 117.1` | `207.7 / 494.6` · `270.9 / 228.5` | `212.3 / 503.5` · `268.0 / 187.7` | `225.3 / 812.4` · `374.6 / 268.8` | `225.2 / 813.8` · `476.3 / 273.8` | `225.6 / 815.6` · `483.5 / 274.4` | **`225.7` ★ / `813.1` · `480.1 / 272.2`** | **`2.01× / 7.98×` · `2.56× / 2.32×`** |
| **S3 IPC** | **`Pipe 2T` Same** · **`EventFD 8T`** | `128.9 µs` · `453.2 µs` | `129.2` · `49.5` | `129.0` · `54.0` | `7.07` · `11.71` | `6.87` · `12.64` | `6.81` · `10.88` | **`6.37 µs` ★ · `9.58 µs/hop` ★** | **`20.2×` · `47.3×!`** |
| **S4 Sys** | **`getpid()` Syscall** · `Futex` Same / Cross | `28,802 ns` · `64,024 / 16,453` | `28,808` · `64,213 / 16,037` | `28,784` · `64,139 / 16,061` | `236.28` · `2,955 / 7,353` | `235.13` · `3,025 / 7,480` | `234.84` · `3,016 / 4,910` | **`136.51 ns` ★ · `2,686` ★ / `7,038 ns`** | **`211.0× (-99.53%!)` · `23.8×`!** |
| **S5 User** | `malloc 4T` Mixed · `Python` · **`SQLite 20K`** | `0.181 M/s` · `139.3` · `211.2 ms` | `0.222` · `123.2` · `162.5` | `0.220` · `111.5` · `153.8` | `1.501` · `68.4` · `143.9` | `1.524` · `67.8` · `144.7` | `1.443` · `68.4` · `145.9` | **`1.53 M/s` ★ · `68.4` · `143.78 ms` ★** | **`8.45×` · `-50.9%` · `-31.9%`** |
| **S6 JIT** | **`FEX-2612`** (`s=3`) · `Box64 0.4.5` (`s=3`) | `2,116.5` · `2,107.2 ms` | `2,091.5` · `2,049.5` | `2,074.0` · `2,013.8` | `2,053.0` · `1,981.7` | `2,433.0` · `1,983.3` | `2,411.0` · `1,975.8` | **`2,178.0` (`137.8 pts`) · `1,988.6 ms`** | **`+10.7%` FEX vs M8 · `-5.6%` Box64** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Balanced`, `PWM ≤ 80`)** | `12,471` (`15,709` · `7,245`) | `12,803` (`15,872` · `7,636`) | `13,308` (`15,546` · `8,851`) | `14,890` (`15,982` · `12,017`) | `14,795` (`16,024` · `11,666`) | `15,556` (`16,818` · `12,322`) | **`15,674` peak / `15,543–15,567` suite (`Gfx 16,903–16,964` ★, `GT2 75.05`, `Phys 12,301–12,381`)** | **`+25.7%` Overall · `+70.9%` Physics!** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Max 2016/950`)** | `13,221` (`15,748` · `8,468`) | `13,255` (`15,749` · `8,529`) | `13,855` (`15,657` · `9,878`) | `15,297` (`15,950` · `13,382`) | `15,335` (`15,984` · `13,430`) | `15,927` (`16,799` · `13,481`) | **`16,183` peak / `16,089` K1 / `15,984` suite (`Gfx 17,206` peak ★, `Phys 13,608` ★ / `43.20 FPS` ★)** | **`+22.4%` Overall · `+60.7%` Physics!** |
| **Steam, Boot & Gates** | **D3D11 `10p`** · **FF6 (title / real)** · **Boot** · **Selftests** | `10.8` · `29.5` · `17.96 s` · `7` Tier 1 | `14.1` · `59.8` · `2.98 s` · `10` | `25.2` · `61.8` · `2.98 s` · `10` | `25.31` · `60.6` · `2.76 s` · `10` | `25.37` · `58.1` · `2.76 s` · `13` | `22.37 (12p)` · `59.6` · `2.76 s` · `16` | **`26.02` ★ · `53.52 / 55.66` real Narshe ★ (`+158%`) · `2.625 s` ★ · `11/11` (`584 ms`/`1.64 ms`) & `9/9` (`3.58 s`)** | **All-time records · `0` faults · `52/52` + `23/23`** |

#### M9 Ceiling-Breaker Full Cross-System Refresh ([`system_post_m9.json`](benchmarks/system_post_m9.json), 2026-12-05)

Live post-2×-cold-reboot verification on **`7.2.11-nf-va48-a73-p2` (Lean `K1`) + Clang IR PGO/`0006` LRZ `Mesa 26.3.1` + `DXVK 2.7.1` ICF + `FEX-2612 F1` + 3-band native PipeWire DSP (`0` GPU/SMMU faults, `52/52` + `23/23` + `--validate-only` PASS):**

- **GPU / Vulkan / GLES (`950 MHz`, `0` faults):** `vkpeak` FP32 `60.51 / 59.22 GFLOPS`, FP16 `107.16 / 115.47 GFLOPS`, INT16 `56.68 / 59.21 GIOPS`, DP4A `334.79 GIOPS`, `copy-h2h 5.12`, `copy-h2d 5.00`, `copy-d2h 0.50`, `copy-d2d 4.11 GB/s`; `vkmark 2025.01` (`1280×720` WL `immediate`, `DUO_WSI_PREROTATE=0`, NL-inhibited, 6 scenes) **`1,234` Max / `1,248` Bal** (`vertex 680`, `texture 622`, `shading 524`, `effect2d 753`, `desktop 1,210`, **`clear 3,777 FPS`**); `glmark2-es2-wayland` on-screen `phong` **`611 FPS`** (NL-inhibited Bal), off-screen 5-scene **`381`** (`build 599`, `texture 511`, `shading 390`, `bump 396`, `terrain 14`).
- **Steam & ARM64EC (`0` faults):** `duobench_d3d11_x64` (`1200×675` 10p) **`26.02 FPS` Bal / `26.00 FPS` Max** (`p50 38.77 ms`, `p99 39.23 ms`; K1 warm `init 668.6 ms`); `12p` `22.37/22.36 FPS` (`p99 45.52 ms`); `duobench_d3d9_x64` `6.87 FPS` (`1280×720` 24p); `duobench_cpu_x64` A73-pinned with FEX Patch `0003` (`RET x30` RAS) **`677.31 ms` med (`147.6 pts`, `+3.3%` vs `699.74 ms`, 100% bit-exact `a341c1f8_630eeb08_1089.728`)**; `FINAL FANTASY VI` real in-game Narshe/ATB gameplay below (**`53.52 med / 53.67 avg`** standing, `45.12` walking, `42.14` ATB Bal; **`55.66 med` / `56.27` peak** Max); `Brotato` (Tier 1 Godot 3 uncapped) `115.75 avg / 90.12 med FPS` (Wave 3 active combat `113.75` uncapped → `60.04` 60 Hz locked); `CrossCode` (Tier 1 NW.js) `59.88 FPS` med (`hideout.entrance`).
- **Retro Emulators & `1080p60` Video (`Balanced`, `0` faults):** **PPSSPP** `2×` `22.65%` GPU / `3×` **`30.89%` GPU** (`0.00%` KWin, `XB24` UBWC `plane-0`); **Azahar 3DS** `lenny` **`25.59%` GPU** / `toon` **`27.35%` GPU** (`0.00%` KWin, `XB24` UBWC `plane-0`); **ARMSX2** `8.53%` App GPU (`0.00%` KWin) & **Play!** `cube.elf` `47.25%` Emu GPU; **Vita3K** `1×` **`18.20%` GPU** / `2×` `46.50%` GPU (`XB24` UBWC `plane-0`); **melonDS DS** `3.70%` GPU (`0.00%` KWin); **Dreamcast Flycast** `13.47%` GPU (`0.00%` KWin); **`1080p60` `libmpv2` Vulkan** **`60.00 FPS` avg/med (`0` VO drops / `0` dec drops, `0.00%` KWin GPU, `XR24` UBWC `plane-0`)**.
- **OS Boot, Settled Idle & DuoStack Selftests:** `systemd-analyze` kernel + initrd **`2.625 s` ★** (`-4.9%` vs P2B `2.760 s`, **`6.84×`** vs early `17.957 s`; `graphical.target 25.621 s` ★ `-5.4%`); 4 core C++20 daemons **`3.07 MiB` unique PSS** (`14.99 MiB` RSS, `kaccess=0`, `0` idle Python); settled 10 s idle **`IRQ 11 64.5 /s` ★** (`-14.3%` vs P2B `75.3 /s`, **`-85.8%`** vs early), `InputPlumber 0.000%`, `gpu_cur=320 MHz`, `pw-top` speaker DSP **`S`/`I` `0.0us/0.0us` (`0` ERR)**; **`duosteam-selftest 12/12 PASS`** (at M9: `11/11`, SQLite 2K bulk `584 ms`, 5% delta `496 ms`, FTS5 `3.81 ms`, 16-engine `PeInspector` `1.64 ms`, zstd-1 `26 ms`); **`duoretroid-selftest 12/12 PASS`** (at M9: `9/9`, `3.58 s`).

#### Real In-Game Steam Gameplay Stress Tests — All 4 Installed Titles ([`steam_ingame_stress.json`](benchmarks/steam_ingame_stress.json) & [`unity_singlecore_optimization_matrix.md`](benchmarks/unity_singlecore_optimization_matrix.md), `Balanced`, `duosteam-run` zero overrides, `2026-12-07`)

> [!NOTE]
> **Benchmark Methodology (`2026-12-07`):** All Steam benchmarks, the 9-console retro emulator matrix below, and `docs/assets/system_workload_overview.png` strictly report **real active in-game gameplay** (zero title-screen padding, explicit `30 FPS` vs `60 FPS` native targets, 100% identical visuals).

Sustained real in-game gameplay (not title screens) across all 4 installed Steam games after landing global runtime optimizations in `duosteam-run`, `hardware_compat_ledger.json`, FEX-2612 Patches `0002`+`0003`, universal `duo_unity_opt.dll`, automatic `duosteam-unity-evmd.py`, and global Goldberg offline `configs.main.ini` (visually verified via live Wayland screenshots, **`PWM ≤ 52`** well below the `PWM ≤ 80` acoustic cap, Syncthing auto-paused `paused=True`, `0` crashes, `0` GPU/SMMU faults, user saves restored byte-identically):

| Steam Title (`AppID`) | Runtime (`duosteam-run` Global Optimization) | Active Gameplay Window | Avg / Med FPS (`Before → After`) | `1% Low` (`Before → After`) | `p50` / `p99` ms (`After`) | GPU % (`Before → After`) | CPU % | Temps (`GPU / A73 °C`) | Fan Max (`PWM / RPM`) | `plane-0` Scanout |
|---|---|---|---:|---:|---:|---:|---:|---:|---:|---|
| **Brotato** (`1942280`) | Tier 1 ARM64 Godot 3 (`GLES2`, `vblank_mode=3` 60 Hz panel lock; `--fps 0` unlocks `114–119 FPS`) | Wave 3 (`24.1 s`) multi-weapon alien swarm combat | `113.75 / 111.82` → **`60.04 / 59.86`** | `55.88` → **`49.95`** (`52.98` A/B) | `16.71 / 20.02` (`SD 1.27`, `-40%`) | `99.2%` → **`55.4%`** (`-43.8%` abs) | `11.0%` (`-35%`) | `65.4 / 62.6` (`-4.5 °C`) | `40 / 6,565` (`-883 RPM`) | `AR30` UBWC `1080×1920` |
| **CrossCode** (`368340`) | Tier 1 ARM64 NW.js `v0.121.0` (`1.0×` Wayland Ozone no-frac + `FD_MESA_DEBUG=sysmem` + V8 `32M` young-gen + no-canvas-aa) | `hideout.entrance` (`32.1 s`) bridge traversal & lighting | `59.40 / 59.81` → **`59.64 / 59.88`** | `47.85` → **`55.69`** (`+16.4%`; raw `57.14`) | `16.71 / 17.96` (`-14.1%`; raw `17.50`, `SD 0.42`) | `78.3%` → **`65.6%`** (`-12.7%` abs) | `30.2%` | `68.1 / 67.0` (`-3.4 °C`) | `46 / 7,038` (`-1,282 RPM`) | `AR30` UBWC `1080×1920` |
| **Slay the Spire** (`646570`) | Tier 1 ARM64 OpenJDK 21 Gen-ZGC (`0.044 ms` max GC; `GL 4.6`, `mesa_glthread=false`, `vblank_mode=3` 60 Hz panel lock) | Floor 1 Combat (`31.2 s`) Ironclad vs 48 HP Cultist | `93.65 / 94.31` → **`60.55 / 60.06`** | `45.43` → **`52.88`** (`+16.4%`) | `16.65 / 18.91` (`-14.1%` vs `22.01`) | `98.9%` → **`67.2%`** (`-31.7%` abs) | `19.3%` | `68.0 / 64.5` (`-4.3 °C`) | `44 / 6,977` (`-1,354 RPM`) | `AR30` UBWC `1080×1920` |
| **FINAL FANTASY VI** (`1173820`) | Tier 2 Wine `11.16` (`/dev/ntsync`, `03` `CNTVCT` QPC + 1-syscall Yield) + FEX-2612 (`0002`–`0004` + `HalfBarrierTSO`) + `duo_unity_opt.dll` v2 + zero-poll `winetopo` v2 + `pw1024` + `DXVK 2.7.1` (`enableDescriptorBuffer=False`, `relaxedBarriers`) + Turnip `nolrz,sysmem` + `-job-worker-count 3` | Narshe Town Standing · Walking · Guard×2 ATB Combat (`10/10` cold launch `11.11 s` PASS) | `20.73` → **`54.63 / 54.63`** (peak `55.58 / 55.36`, **`+164%`**) · Walk **`46.49 / 47.07`** · ATB **`42.14 / 38.81`** *(Max `55.52–55.66 med`, Walk **`48.10 / 47.45`**)* | `9.81` → **`48.51`** (`50.66` A/B) · Walk **`41.08`** (Max **`42.77`**) | **`18.31 / 20.61`** (`SD 1.14`) · Walk `21.25 / 24.34` | `32.1%` → **`86.7%`** · Walk `71.0%` · ATB `45.9%` | `31.0%` tot | `69.9 °C` (`67.0` GPU) | `54` (`PWM ≤ 80`) | **`XB24` UBWC `540×960→1080×1920` QSEED3 Direct Scanout** |

#### Reusable FEX-2612 (`0002`+`0003`) & Unity IL2CPP Platform Breakthroughs ([`unity_singlecore_optimization_matrix.md`](benchmarks/unity_singlecore_optimization_matrix.md), `2026-12-07`)

After Phase 1 `perf` profiling proved `FINAL FANTASY VI Pixel Remaster` (`35.3 FPS` with `-force-gfx-direct`) was 100% single-threaded x86-64 Unity `2019.4` CPU-bound with `67 FPS` Adreno 610 headroom, a full PMU + non-overlapping FEX JIT + exact IL2CPP (`78,640` methods) & `UnityPlayer.dll` (`5,924` ICalls) optimization campaign delivered **four reusable platform wins** (zero Steam depot modifications, 100% identical visuals, **`10/10` zero-override cold launches PASS** in `13.1–13.2 s` with `0` faults):

1. **Upstream FEX-2612 Patch `0002` ([`0002-fex-fix-force-tso-valid-ranges-empty-block.patch`](../patches/fex/0002-fex-fix-force-tso-valid-ranges-empty-block.patch)):** Fixes `Core.cpp` `BlockInForceTSOValidRange` nesting globally for every MSVC 2019–2026 Windows PE game with `VolatileMetadata` and every `FEX_EXTENDEDVOLATILEMETADATA` target, unlocking safe `-force-gfx-jobs native -job-worker-count 2` (`39.98 → 44.58–45.06 med` Balanced / `47.40–47.69 med` Max).
2. **Global FEX-2612 Cortex-A73 RAS Patch `0003` ([`0003-fex-arm64-use-lr-for-return-ras-prediction.patch`](../patches/fex/0003-fex-arm64-use-lr-for-return-ras-prediction.patch)):** Emits canonical `ret` (`x30`) instead of `ret x11` (`TMP2`) in `BranchOps.cpp` (0 extra instructions) so Cortex-A73's 16-entry hardware Return Address Stack predicts guest x86 `RET` instructions: **`+3.3%`** on bit-exact A73-pinned `duobench_cpu_x64.exe` (`699.74 → 677.31 ms`, score `142.9 → 147.6`, checksum `a341c1f8_630eeb08_1089.728`) and **`+1.11 med / +1.65 avg / +2.62 walking FPS`** (`+1.94` 1% low) on FF6 — applies globally to every x86_64/WOW64 Windows game.
3. **Universal Synchronous RVA-Independent Unity IL2CPP Runtime Optimizer ([`toolkit/perf/duo_unity_opt.c`](../toolkit/perf/duo_unity_opt.c), [`build-unity-opt.sh`](../toolkit/perf/build-unity-opt.sh)):** Prefix-local `system32\version.dll` proxy (`/usr/local/lib/duosteam/shims/unity/version.dll`, auto-enabled by `duosteam-run` via `DUOSTEAM_UNITY_OPT=auto|1|0`, zero hardcoded RVAs, zero Steam depot writes) accelerating Boehm `GC_write_barrier` sticky-bit fastpath (`-82%` CPU), ICall stack/NULL write-barriers, 12 core Unity ICalls via `il2cpp_add_internal_call`, `Material::SetFloatImpl` 256-entry L1d RB-node cache, and O(1) `UpdateIfTransformDispatchIsDirty` clean-root exit (`+5.44 med FPS` alone).
4. **Reusable Automatic Unity PE EVMD Analyzer ([`duosteam-unity-evmd.py`](../overlay/usr/local/libexec/duosteam-unity-evmd.py)) & Global Goldberg Offline (`configs.main.ini`):** Auto-scans any x86-64 `UnityPlayer.dll` lacking native PE `VolatileMetadata` (`384 ms` cold / `106 ms` cached) to carve conservative `TSO=1` guard bands around `UnityGfxDeviceWorker` + `JobQueue` (`53.25 med FPS`, matching hand-tuned EVMD). Global Goldberg `configs.main.ini` (`disable_networking=1`, `offline=1`, `disable_lan_only=1`, `disable_overlay=1`; opt-out `DUOSTEAM_GBE_ONLINE=1`) eliminates LAN broadcast polling for **`+1.01 med / +1.48 avg FPS`, `+4.48 1% low`, and `-2.09 ms p99`**.

| FF6 Real In-Game Progression (Narshe / ATB · 100% Identical Visuals) | Balanced (`1804 MHz`) | 1% Low / p50 / p99 ms | GPU% · Fan | Max (`2016 MHz`) |
|---|---|---|---|---|
| **Original Gameplay Baseline** | `20.73 avg` Narshe · `20.58` ATB | `9.81` · `45.28 / 101.89` | `32.1%` · `PWM 41` | `—` |
| **Phase 1** (`TSO=0` + `-force-gfx-direct` + uncapped DXVK) | `35.32 avg` Walk (`39.98` standing) · `35.02` ATB | `29.19` · `28.24 / 34.25` | `55.5%` · `PWM ≤ 44` | `37.09 / 35.92` |
| **Phase 2** (FEX `0002` + EVMD + `-force-gfx-jobs native -job-worker-count 2`) | `44.58 med / 44.25 avg` standing (`44.58–45.06`) | `40.86` · `22.43 / 24.47` | `69.5%` · `PWM 44` | `47.40–47.69 med` |
| **Shipped Combined (Unity Matrix)** (FEX `0002`+`0003` + `duo_unity_opt` v1 + EVMD + GBE Offline) | `53.52 med / 53.67 avg` stand · `45.12` walk · `42.14` ATB | `49.79` · `18.68 / 20.08` (`sd 0.78`) | `82.0%` · `PWM 52 (70.3°C)` | `55.66 med` · `46.56` walk |
| **SM6125 Frontier Hunt Final** (+ FEX `0004` `ubfiz` + Wine `03` `CNTVCT` QPC/Yield + zero-poll `winetopo` v2 + `pw1024` + `DXVK` no-descBuf + `duo_unity_opt` v2 + `sysmem`/`job3`) | **`54.63 / 54.63`** *(peak **`55.36 / 55.58`**)* · **`47.07 / 46.49`** walk · **`42.14`** ATB | **`48.51`** · **`18.31 / 20.61`** · walk **`41.08`** (`p99 24.34`) | **`86.7%`** · `PWM 54 (69.9°C)` | **`55.52 med`** · **`47.45 / 48.10`** walk (`42.77` 1% low) |

Full per-solution A/B matrices in [**`docs/benchmarks/sm6125_frontier_hunt_matrix.md`**](benchmarks/sm6125_frontier_hunt_matrix.md) (26-case Wave 1–3 frontier sweep, 3DMark `15,554` / `12,554` Physics gate, honestly rejected LRZ-on-FF6 `+4.3%` GPU, smaller FEX L1 caches `+8M..+20M` dTLB, FEX ICF `-0.59 med`, `fastsync` walk 1% low, and `-force-gfx-mt`) and [**`docs/benchmarks/unity_singlecore_optimization_matrix.md`**](benchmarks/unity_singlecore_optimization_matrix.md).

#### FEX-2612 ARMv8.0 Non-LSE2 `SIGBUS` Elimination & Unity Mono Platform Fixes (`0005..0008` + PE32 EVMD · [`unity_mono_sigbus_optimization_matrix.md`](benchmarks/unity_mono_sigbus_optimization_matrix.md), `2026-12-09`)

Cortex-A73 (`SM6125`) is ARMv8.0-A without `FEAT_LSE` / `FEAT_LSE2`, causing unaligned `LDAXR`/`STLXR` atomics, silently disabled `SMCChecks=0`, broken `MonoHacks` backpatching, and `4 MiB` `CallRetStack` `VirtualDontNeed` `mprotect` storms to stall or crush Unity Mono titles across both `libarm64ecfex.dll` and `libwow64fex.dll`. Four surgical FEX-2612 patches plus PE32/monolithic EVMD support resolved all three platform bottlenecks globally with **strict zero regression** on bit-exact `duobench_cpu_x64` (`813.75 ms` best / `821.65 ms` med, `0.04%` parity), `duobench_cpu_x86` (`899.01 ms` vs `900.03 ms`, `-0.11%`), and *Final Fantasy VI Pixel Remaster* (`0` `SIGBUS`, `0` `SIGSEGV`, `0` faults):

1. **Patch `0005` ([`0005-fex-fix-jsonloader-argument-handler-smcchecks.patch`](../patches/fex/0005-fex-fix-jsonloader-argument-handler-smcchecks.patch)):** Fixes `config_generator.py` `JSONLOADER` to invoke `ArgumentHandler` (`SMCCheckHandler`) with both string and numeric values, ending silent global `SMCChecks=0` parsing (`-97.9%` boot `SIGBUS` alone).
2. **Patch `0006` ([`0006-fex-armv80-inline-unaligned-atomic-guard.patch`](../patches/fex/0006-fex-armv80-inline-unaligned-atomic-guard.patch)):** Emits an NZCV-preserving 1–2 instruction inline alignment check (`tbnz`/`and+cbnz`) before ARMv8.0 `LDAXR*`/`STLXR*` atomics in `AtomicOps.cpp`, routing unaligned atomics directly to `EmulateUnalignedAtomicOp` (**`0× LDAXR*` `SIGBUS` globally**, `-99.6%` to `-100%`).
3. **Patch `0007` ([`0007-fex-fix-monohacks-backpatcher-armv80-wow64.patch`](../patches/fex/0007-fex-fix-monohacks-backpatcher-armv80-wow64.patch)):** Fixes ARMv8.0 + WOW64 `MonoHacks` backpatcher recognition (`LastUnalignedHostPc` RAII guard, atomic `MonoBackpatcherWrite` returning `OldVal`, non-exec data skip) for **`-99.7%`** steady `SIGSEGV`.
4. **Patch `0008` ([`0008-fex-lockfree-callret-stack-invalidation.patch`](../patches/fex/0008-fex-lockfree-callret-stack-invalidation.patch)):** Replaces Windows `VirtualDontNeed` (`VirtualFree`/`VirtualAlloc`) with lock-free dirty-skipping `256 KiB` `CallRetStack` zeroing (`mprotect(4 MiB)` **`454/s → 0/s`**, `-8.4%` cold boot).
5. **PE32 (x86) + Monolithic Unity EVMD (`duosteam-unity-evmd.py` v2):** Extends automatic surgical EVMD range discovery to 32-bit x86 `UnityPlayer.dll` and monolithic Unity 4/5 `.exe` binaries (`-23.1%` rel GPU, `+14.4%` 1% low on *Cat Quest*). Honestly rejected `FEX_HALFBARRIERTSOENABLED=1` / direct `LDR+DMB ISH` (`-10%` to `-27%` A73 store-buffer stall), `64 KiB` `CallRetStack` (`26/s` overflows), and global `FEX_DYNAMICL1CACHE=1` (`-15%` to `-35%` `duobench`).

| Unity Mono Title (`AppID`) | Before (Stock `0001..0004`) | After (`0001..0008` + Optimal Profile) | `SIGBUS/s` | Key Telemetry (`Balanced`, `0` Xruns, `0` Faults) |
|---|---|---|---|---|
| **Cat Quest** (`593280`, x86) | `0.00 FPS` (`TIMEOUT >120s`) | **`53.03 avg / 58.93 med FPS`** (🟡 Playable) | `5,690–6,650/s` → **`0.00/s`** | Felingard Overworld combat, `30.15` 1% low, `49.45%` GPU, `0.52%` KWin, `62.2 °C` / `PWM 43` |
| **PAC-MAN 256** (`455400`, x86) | `0.00 FPS` gameplay (`26.7` EULA) | **`51.15 avg / 59.20 med FPS`** (🟡 Playable) | `2.80/s` residual | Active Endless 256 Maze, `30.83%` GPU, `0.54%` KWin, `59.3 °C` / `PWM 36` |
| **Cat Quest II** (`914710`, x86) | `0.00 FPS` (splash stall) | **`29.30 avg / 35.18 med FPS`** (🔴 Partial) | Stall → **`0.00/s`** | Mewment Shores Overworld unlocked, `21.92%` GPU, `0.35%` KWin, `58.9 °C` / `PWM 40` |
| **FINAL FANTASY IX** (`377840`, x64) | `1.92 avg / 1.92 med FPS` | **`17.16 avg / 17.12 med FPS`** (**`8.94×`!**) | `>31% el0_da` → **`0.00/s`** | Prima Vista Hold, `12.95` 1% low, `11.4%` CPU (down from `98.3%` 1c), now `98.1%` GPU-bound @ `1080p` D3D9 |
| **Thomas Was Alone** (`220780`, x86) | `3.16 avg` (`2,445/s SIGBUS` on FEX) | **`0.00/s SIGBUS`** on `libwow64fex` | `2,445/s` → **`0.00/s`** | Level 1.1 retained at `3.16 avg`; Unity 4 Mono GC remains CPU-bound (`p99 431–480 ms`) |
| **Turnip Boy** (`1205450`, x64) | `0.00 FPS` (`10,542` SMC / `454/s mprotect`) | SMC `10,542→4`, `mprotect 0/s`, **`0/s` SIGBUS** | `10,542` → **`0.00/s`** | Isolated separate upstream Unity 2019.4 URP-2D `+25–38 MB/s` C++ `rw-p` heap leak (⚫ Unplayable) |

#### Phase A — Modern GPU `2×`-Rate FP16 (`115.47 GFLOPS` `vkpeak`), Hardware QSEED3+RCAS & Unified `libduo_sched.so` ([`phase_a_modern_gpu_uma_reconstruction_matrix.md`](benchmarks/phase_a_modern_gpu_uma_reconstruction_matrix.md), `2026-12-09`)

Targeting Adreno 610's untapped **`2×`-rate FP16 ALU** (`115.47 GFLOPS` FP16 vs. `60.51 GFLOPS` FP32 measured `vkpeak`, `99.5%` ceiling), idle **SDE/DPU QSEED3 hardware upscaler**, shared `12.14–12.33 GB/s` UMA bus, and fragmented per-emulator thread shims delivered record balanced-mode jumps with pixel-perfect Visual QA (`0` GPU/SMMU faults, `PWM ≤ 79`):

- **Mesa `26.3.1` Turnip Patch `0007` (`DUO_TU_FP16_FS=1` Guarded FP16 Fragment ALU) + `TU_AUTOTUNE_ALGO=profiled`:** Lifted **`3DMark Ice Storm` Balanced (`PWM ≤ 79`)** from `15,786` (`Gfx 17,010`) to **`17,281` / `17,290`** across 2 consecutive matched runs (**Mean `17,285.5`, `+1,499.5 / +9.50%`!**; **Graphics `19,348` / `19,335` = `19,341.5`, `+13.71%`!**; `GT1 84.97/84.90`, `GT2 83.29/83.26`, `Phys 12,578/12,621`, wall `127.69 s`). Verified zero visual corruption across 3DMark GT1/GT2, *Final Fantasy VI Pixel Remaster* (`59.24 med`), *Slay the Spire* (`59.75 med`), Dolphin, and PS2 *Dark Cloud* (`59.70 avg / 59.82 med`).
- **Dolphin Pruned Phase A (`04-dolphin-phase-a-fp16-tev-qseed3-uma.patch`, Clang 19 ThinLTO):** Native Adreno 610 FP16 TEV (`DUO_P2A_FP16_TEV=1` + exact `highp` fog/depth) + Hardware QSEED3 `wp_viewport` + `<0.4 ms` FP16 RCAS + UMA coherent 2× ring + scoped `MESA_VK_ENABLE_SUBMIT_THREAD=true` + `5/5` cold-launch PASS:
  - ***Wind Waker* Full `2×` HD (`--hd2x`):** `18.53 →` **`26.02 avg / 26.09 med / 24.38 1% low`** (**`+40.4%` avg / `+71.1%` 1% low**, `p99 67.97 → 40.29 ms`, `SD 0.50 ms`, 🔴 Partial → **🟡 Playable**).
  - ***Wind Waker* `1.5×` HD QSEED3+RCAS (`--hd15`):** **🟢 Locked `29.89 avg / 29.92 med / 28.02 1% low`** (`SD 0.53 ms`, **`65.7%` GPU = `34.3%` headroom!**); `1×` Native GPU dropped `46.4% @ 843 MHz → 36.7% @ 794 MHz` (`0.00%` KWin).
  - ***Twilight Princess* Full `2×` HD (`--hd2x`):** **🟢 Locked `29.87 avg / 29.90 med / 24.98 1% low`** (`SD 1.34 ms`, `PWM 55`); `1.5×` HD locked `29.93 avg @ 66.9%` GPU; `1×` GPU dropped `48.8–52.5% → 39.0%` (`PWM 34`).
  - **Wii *Fire Emblem: Radiant Dawn* `1×`:** Promoted **🔵 Near-Locked (`58.76 @ 99.8% GPU`) → 🟢 Locked (`59.78 avg / 59.89 med / 53.17 1% low`, `SD 0.54 ms`)** while slashing GPU usage **`99.75% → 70.54%` (`-29.21%` abs GPU saved!)**.
- **Unified Global Scheduler `libduo_sched.so` (`toolkit/perf/duo_sched.c`) + `P1-C` Non-GPU IRQ A53 Isolation (`duo-gamemode-ctl`):** Consolidates `libduo_dolphin_opt.so`, `libduo_ps2_opt.so`, and `libduo_winetopo.so` into one zero-poll heterogeneous shim (`duobench_cpu_x64` bit-exact `chk=a341c1f8_630eeb08_1089.728`) wired across `dolphin-duo`, `ps2-duo`, `PPSSPPSDL`, `vita3k-duo`, `duosteam-run`, and `duosteam-3dmark-runner`, paired with reversible non-GPU GICv3 IRQ pinning to A53 `0-3` during active Game Mode.

#### Phase B — Multi-Emulator Adreno 610 FP16, Hardware QSEED3, Coherent UMA & Scheduler Unification ([`phase_b_emulators_fp16_qseed3_matrix.md`](benchmarks/phase_b_emulators_fp16_qseed3_matrix.md), `2026-12-09`)

41 single-variable live A/B runs across `PS2 ARMSX2 3.0.1`, `3DS Azahar`, `PSP PPSSPP`, and `PS Vita Vita3K` (plus full Stage B2 zero-override verification under simulated desktop `/etc/environment.d/60-duo-gpu.conf` env, `5/5` cold-launch stability gates, `0` GPU/SMMU faults, `0` PipeWire xruns, and pixel-perfect live Visual QA):

- **PS2 (`ARMSX2 3.0.1` — `05-armsx2-phase-b-uma-coherent-ring.patch` + Mesa `0007` `DUO_TU_FP16_FS=1`, Clang 19.1.7 IR PGO + ThinLTO):** Pruned rejected `tfx.glsl` & QSEED3 paths; combined `DUO_TU_FP16_FS=1` + zero-flush coherent UMA stream ring (`DUO_ARMSX2_UMA_RING=1`) lifts ***Dark Cloud* `2×` HD** to **`52.52 avg / 55.34 med`** (`SD -14.1%`, `PWM 56`, lab combo peak `53.84 / 58.02`), cuts ***Dark Cloud* `1×`** GPU `56.7% → 54.6%` and CPU `-9.6%` at locked **`59.79 / 59.85`**, lifts ***Dirge of Cerberus* `1×`** to **`43.86 avg / 46.60 med`** (`SD -8.0%`, `CPU -6.5%`), and passes **`5/5` cold launches** (`0.00%` KWin).
- **3DS (`Azahar` — `FIX-0` + `06-azahar-phase-b-fp16-tev-qseed3.patch`, ARM64 LTO):** Fixed critical `TU_DEBUG=noconform` shadowing in `/usr/local/bin/azahar` (`+85.4%` on *RE Revelations* `2×`, `+37.7%` on `1×`), resolved `F4`/`F2` shortcut collisions, and shipped pruned native Adreno 610 Sirit `RelaxedPrecision` 6-stage PICA200 TEV (`DUO_AZAHAR_FP16_TEV=1` + `_fp16t` cache salt) + top-screen hardware SDE/DPU QSEED3 (`DUO_AZAHAR_QSEED3=856x480`) + `MESA_VK_ENABLE_SUBMIT_THREAD=true`: ***Bravely Default* `2×` HD** locks **`59.76 avg / 60.10 med`** (`1% low +61.9%`) while slashing GPU **`68.3% → 45.3%` (`-33.6%` rel!, `PWM 34`)**; ***RE Revelations* `1×`** locks **`31.90 avg / 30.26 med`** (`1% low 18.51`, `p99 -10.4 ms`, `66.1%` GPU); pure `2×` (`DRS=0`) jumps **`9.50 → 19.11 avg / 19.75–21.19 med` (`+101.2%`)** — **`0.00%` KWin BOTH screens**, **`5/5` cold PASS**.
- **PSP (`PPSSPP`) & PS Vita (`Vita3K`):** Enabled Mesa `0007` `DUO_TU_FP16_FS=1` + `TU_AUTOTUNE_ALGO=profiled` + `PIPEWIRE_LATENCY=1024/48000` on both (keeping GMEM), wired `libduo_sched.so` and removed PPSSPP's outer `taskset -c 4-7` (`PulseMainloop@0`, `SDLAudioP2@3`, `IO/SAS@1` verified on A53; *Project Diva Extend* `4×` HD locked `29.80 / 29.91`, `23.3%` GPU, `0.00%` KWin, `PWM 26`), and added explicit `MESA_VK_ENABLE_SUBMIT_THREAD=true` + `[vita3k-top]` KWin rule on Vita3K (`DUO300001` `2×` HD locked `60.00 / 60.00`, `PWM 30`).
- **Cross-System Zero-Regression Gates:** **3DMark Ice Storm Balanced `17,254`** (**Graphics `19,392`** new high, `GT1 84.85`, `GT2 83.79`, `0` faults), **Dolphin *Wind Waker* `1.5×` (`--hd15`) `29.90 / 29.92` @ `65.68%` GPU**, and **`duobench_cpu_x64.exe` bit-exact `chk=a341c1f8_630eeb08_1089.728` (`776.44 ms`, `128.8 pts`)**.

#### Phase C — Global Steam/DXVK UMA, Opt-In Vulkan FP16 RCAS Layer & Universal `libduo_sched.so` v2 ([`phase_c_global_steam_runtime_matrix.md`](benchmarks/phase_c_global_steam_runtime_matrix.md), `2026-12-10`)

Completing the whole-handheld Phases A + B + C silicon reconstruction across Steam/DXVK, Tier-1 native runtimes, recompiled ports, and RetroArch (`10.55.0.1`, Balanced `PWM ≤ 80`, `0` GPU/SMMU faults, `0` PipeWire xruns, 100% live Visual QA PASS):

- **Global DXVK UMA (`dxvk.maxChunkSize = 32`, `d3d9.maxFrameLatency = 1`) + Defensive Ledger Hooks (`duosteam-run`, `duosteam-3dmark-runner`):** Single-variable `C1-C` sweep proved `dxvk.maxChunkSize = 32` is #1 on 3DMark (`+2.48%` Gfx / `+3.69%` GT2 vs base, beating rejected global `nolrz`, `sysmem`, and `-11.9%` `GPL=True`) while `d3d9.maxFrameLatency = 1` + `maxChunkSize = 32` cut *FINAL FANTASY IX* `1080p` SD by `-57.1%` and lifted `1% low +49.8%`. Zero of 6 Steam titles required `DUO_TU_FP16_FS=0` opt-out (`"tuFp16Fs": false` hook added defensively). Combined zero-override **3DMark Ice Storm Balanced** set a **new all-time Balanced peak of `17,304`** (`Gfx 19,354`, `GT1 85.27`, `GT2 83.06`, **first `40+ FPS` Balanced Physics `12,624 / 40.08 FPS`**; 2-run mean `17,248.5`).
- ***FINAL FANTASY IX* (`377840`) Unity 5.x D3D9 Wayland QSEED3 Ledger Profile:** Omitting `-popupwindow` (which minimizes Unity 5.2 on `winewayland.drv`) and launching `-screen-width 960 -screen-height 540 -screen-fullscreen 1` unlocked full-bleed `XB24 UBWC 540×960 → 1080×1920` hardware QSEED3 (`0.12–0.42%` KWin), lifting the `95.1%` GPU-bound `1080p` scene **`36.66 → 59.8 avg / 59.9 med` (`+63.1%`, `-47.6%` abs GPU, `p99 20.1 ms`, beating `720p` QSEED3 `53.4 avg / p99 35.3 ms`)**.
- **Opt-In Zero-Dependency ARM64 Vulkan FP16 RCAS Layer (`libVkLayer_duo_rcas.so` / `VK_LAYER_DUO_rcas`, `DUO_VK_RCAS=0` default):** Clean 70 KiB ARM64 explicit Vulkan layer (`libc.so.6` only, `GLIBC <= 2.38`, zero `vulkaninfo` warnings) selectable via `--rcas 1` / `DUO_VK_RCAS=1` in `duosteam-run` (default sharpness `0.35`, `MAX_W=1400`, preserves `XB24 UBWC` Wayland QSEED3). Kept **opt-in** per honest `~0.97–1.14 ms/f` DRAM copy roundtrip measurement at `540p` (`0.00 ms/f` pure Hardware QSEED3 remains default).
- **Universal `libduo_sched.so` v2 (`toolkit/perf/duo_sched.c`):** Added little-only `sched_setaffinity` remap onto BIG A73 `4-7`, expanded A53 `0-3` offload (`threaded-ml`, `ALSoftP*`, `disk$*`, `traceq*`, `CacheThread*`), and automatic `g_is_managed_mem` THP bypass for Chromium/NW.js/Electron/JVM:
  - **NFS: Underground 2 (`duoretroid` `PortManager`):** Cured `nfsu2.aarch64.v10`'s internal R36S `sched_setaffinity(1-3)` A53 trap (`game@4`, `render@5`, `gdrv0/present@6-7`, `PulseMainloop@1`, `SDLAudioP2@2`, `96–108 MB` THP, `mesa_glthread=true`, `PIPEWIRE_LATENCY=1024/48000`) — **`--cap60` 4-car Start Grid jumped `+61.2%` (`26.46 → 42.66 avg`, CPU `12.79 → 5.99 ms/f`)**, **Open Bayview hit `44.34 avg` / `49.9–54.2 FPS` rolling (`CPU 4.02–4.43 ms/f`)**, and **`--cap30` stayed LOCKED `29.86 avg / 29.77` 1% low / `0.077 ms` SD**.
  - **Tier-1 Native Steam (`duosteam-run`) & RetroArch (`duoretroid`):** Auto-wired into all Tier-1 native runtimes (*Brotato*, *CrossCode*, *Slay the Spire* — `0` PartitionAlloc/ZGC crashes, `ALSoftP0`/`traceq0`/`disk$0` verified on A53) and wired **ALONE** into RetroArch (**explicitly NO `PIPEWIRE_LATENCY=1024/48000`**, which regressed audio-synced RetroArch SD by `+22.9–35.7%`; PS1 *Vagrant Story* `4×` HD `59.47/59.85`, `p99 17.65 ms`, lab `SD 0.017 ms`; NDS *DQ9* `59.34/59.84`).
- **Cross-System Zero-Regression Gates:** Dolphin *Wind Waker* `1.5×` (`--hd15`) locked `29.89/29.92` (`66.15%` GPU), PS2 *Dark Cloud* `1×` locked `58.62/59.72` (`p50 16.74 ms`, `56.01%` GPU), 3DS *Bravely Default* `2×` locked `59.25–59.27/59.81` (`30.03%` GPU, `PWM 0`), and `duobench_cpu_x64.exe` **`729.94 ms` (`137.0 pts`, `-6.0%` faster)** bit-exact `chk=a341c1f8_630eeb08_1089.728`. (FEX-2612 non-LTO Clang 23 IR PGO probe cleanly closed as upstream-blocked: `llvm-mingw 23.1.7` ships no `libclang_rt.profile-arm64ec.a`.)

#### 9-Console Real-Gameplay Emulator Campaign ([`emulator_9console_optimization_matrix.md`](benchmarks/emulator_9console_optimization_matrix.md) · [`emulator_9console_bench.json`](benchmarks/emulator_9console_bench.json), `Balanced`, `0` Audio Xruns, `2026-12-08`)

Six-stage real-gameplay bug-hunt & optimization campaign across `SNES`, `GBA`, `NDS`, `PS1` (`753b38b` + deep PS1 PLL & heavy retro stress), `PSP`, `3DS` (`3cb9e4b`), and `GameCube`, `Wii`, `PS2` (`d19216a` + deep GameCube/Wii Dolphin overhaul + deep PS2 `ARMSX2 3.0.1` & `Play!` overhaul) — zero title screens, **35 real bugs fixed**, **`0` PipeWire xruns across all 9 consoles**, **`0` GPU/SMMU faults**, **`52/52` persistence + `23/23` health + `DUORETROID_SELFTEST_PASS`**:

| Console & Real Gameplay Scene | Cap | Res | Before → After FPS (`% Full Speed`) | Key Telemetry & Fixes |
|---|---:|---|---|---|
| **SNES** — *Chrono Trigger* (Overworld & Fair) + *EarthBound* (Onett) | `60` | `1×` | `58.66` → **`59.90–59.99`** (`99.8–100%`) | **`SD 4.79 → 0.057–0.114 ms` (`-98.8%`)**, `1% low 58.98–59.39`, `0 RPM` silent on Overworld, Eco-60 A53 + RA-1f *(RA VK: `60.0`, `3.85%` GPU, `0.00%` KWin)* |
| **GBA** — *Golden Sun* (Vale Storm) | `60` | `1×` | `56.73` → **`60.07`** (`100%`) | Genuine 16KB BIOS + auto-sandboxed `duoretroid-selftest` + GCC 14 LTO `mgba` → **`100%` A53 + RA-1f**, **`SD 6.63 → 0.087 ms` (`-98.7%`)**, `1% low 58.58–58.80` |
| **NDS Dual** — *Dragon Quest IX* (3D Battle) + *Pokémon Black 2* (`NDSi Enhanced` 3D) | `60` | `1×` | `59.84` → **`59.99`** / **`59.84`** (`100%`) | PLL + FP16 LCD + 3-pass PGO `melondsds` → **`SD 0.096 / 0.150 ms`**, `1% low 58.50 / 57.31`, `93.4–99.1%` DP-1 skip |
| **PS1** — *Vagrant Story* (`3×`/`4×`) + *Chrono Cross* (`3×`/`4×` PGXP) | `60` | `3×`/`4×` | `SD 3.13–5.81 ms` (`1% low 39.8–41.7`) → **`59.84 / 59.82`** & **`59.81 / 59.83`** (`99.7%`) | RetroArch **VBlank-phase PLL pre-present pacer** + `FIFO` + `59.812 Hz` DRC + GCC 15 A73 LTO `2 MiB` THP `swanstation` (`Readahead=16`, `UseThread=false`, GMEM+LRZ) → **`SD 0.058–0.079 ms` (`-98.1–98.9%`)**, **`1% low 57.6–58.1 FPS`**, **`0.0% >18 ms`**, **`0.00%` KWin `XR24`** |
| **PSP** — *Project Diva Extend* (3D Stage) | `30` | `3×`/`4×` | `2×` `29.9` (L/R dead) → **`3×`/`4×` `29.80–29.91`** (`99.7%`) | Phase B `DUO_TU_FP16_FS=1` + `profiled` + `libduo_sched.so` (outer `taskset` removed → `PulseMainloop@0`/`SDLAudioP2@3` on A53) + `Inflight=1`, `23.3%` (`4×`) GPU, **`0.00%` KWin `XR24`**, `PWM 26` |
| **3DS Dual** — *RE Revelations* (`1×`/`2×`) + *Bravely Default* (`2×`) | `30` / `60` | `1×`/`2×` | Blocked / `9.50` shadowed GMEM (`2×`) → **`31.90 / 30.26` (`1×` LOCKED)**, **`19.11 / 19.75–21.19` (`2×` `DRS=0`, `+101%`)**; *BD `2×`* **`59.76 / 60.10` (`45.3%` GPU `-33.6%` rel!)** | Phase B `FIX-0` (`sysmem`) + `06` Native FP16 PICA200 TEV + Hardware QSEED3 `856×480` + `SUBMIT_THREAD=true` + `F4`/`F2` dedup → **`0.00%` KWin BOTH screens**, `PWM 34`, **`5/5` cold PASS** |
| **GameCube** — *Wind Waker* (Outset 3D) & *Twilight Princess* (Ordon 3D) | `30` | `1×`/`1.5×`/`2×` | *WW*: `1×` **`29.89`** (`36.7%` GPU) · **`1.5×` HD QSEED3+RCAS `29.89` LOCKED (`65.7%` GPU!)** · **`2×` HD `26.02` (`+40.4%`, 🟡 Playable!)** · *TP*: **`2×` HD `29.87` LOCKED** · `1.5×` `29.93` (`66.9%` GPU) · `1×` `29.93` (`39.0%` GPU) | Phase A Clang 19 ThinLTO Dolphin (`03`+`04`) + Native FP16 TEV + Hardware QSEED3 `wp_viewport` + `<0.4 ms` FP16 RCAS + UMA 2× ring + scoped Turnip submit thread + `libduo_sched.so` + `P1-C` IRQ A53 → **`0.00%` KWin `XR24`**, `5/5` cold PASS, `0` faults |
| **Wii** — *FE: Radiant Dawn* (Prologue 3D) | `60` | `1×` | `46.19` → `58.76` → **`59.78 avg / 59.89 med` (`99.6%` 🟢 Locked!)** | Phase A Native FP16 TEV + Hardware QSEED3 (`960×540`) + FP16 RCAS + `libduo_sched.so` → **GPU `99.75% → 70.54%` (`-29.2%` abs GPU saved!)**, **`1% low 53.17`**, **`SD 0.54 ms`** |
| **PS2** — *Dark Cloud* (Norune 3D) & *Dirge of Cerberus: FFVII* (Kalm 3D) | `60` | `1×`/`2×` | Stage 3 `Play!` `21.05` (`1×`) / `19.67` (`2×`) → **`ARMSX2 3.0.1` Phase B `59.79/59.85` LOCKED (`1×`, `54.6%` GPU)** / **`52.52/55.34` (`2×`, lab `53.84/58.02`, `SD -14%`)** · *DoC* `25.17` → `35.59` → **`43.86/46.60` (`SD -8%`, `CPU -6.5%`, 🟡 Playable!)** | Native Wayland **Clang 19.1.7 IR PGO + ThinLTO (`2 MiB` ELF) `ARMSX2 3.0.1`** (`05` zero-flush coherent UMA ring `DUO_ARMSX2_UMA_RING=1` + Mesa `0007` `DUO_TU_FP16_FS=1` + `sysmem` LRZ ON + `HWDownloadMode=2` + `FIFO q=3` + `StretchUseQuickSeek` + unified `libduo_sched.so` + 5-core heterogeneous offload + `[armsx2-top]`) → **`56.38` 1% low / `SD 0.35 ms` (`1×` DC)**, **`32.53` 1% low / `86.2%` GPU (`1×` DoC)**, **`0.00%` KWin `XR24`**, `5/5` crash-free cold launches (+ Clang 19 ThinLTO `Play!` HLE fallback) |

See full per-console A/B sweeps and all 35 root-caused fixes in [**`docs/benchmarks/emulator_9console_optimization_matrix.md`**](benchmarks/emulator_9console_optimization_matrix.md), [**`docs/benchmarks/ps2_optimization_matrix.md`**](benchmarks/ps2_optimization_matrix.md), [**`docs/benchmarks/gamecube_dolphin_optimization_matrix.md`**](benchmarks/gamecube_dolphin_optimization_matrix.md), and [**`docs/benchmarks/ps1_and_retro_stress_matrix.md`**](benchmarks/ps1_and_retro_stress_matrix.md).

#### SM6125 LPDDR4X-1804 DRAM Bandwidth & Hangover Wine `11.16` ARM64X CRT Optimization ([`sm6125_dram_bw_optimization_matrix.md`](benchmarks/sm6125_dram_bw_optimization_matrix.md) · [`dram_post_opt.json`](benchmarks/dram_post_opt.json), `2026-12-07`)

A controlled 5-problem (`P1–P5`) silicon & runtime DRAM optimization hunt on `10.55.0.1` exposed the exact physical LPDDR4X ceiling, eliminated DTB/harness bottlenecks, and vectorized Wine `11.16`'s ARM64EC/ARM64X CRT:

- **RPM Ceiling Proof & Exact `1804.8 MHz` BIMC DTB (`build-phase2b-dtb.sh`, `SHA-256: 370ba41c...`):** Single-shot `1866 MHz` OPP probe (`14,928,000 / 7,464,000 kBps`) proved SM6125 RPM firmware hard-clamps `bimc_clk` at `1804.8 MHz` (`14.4384 GB/s` wire peak; `0.0%` BW/latency change, `0` faults). Updated `pmu@1b8e200` `opp-1/2/3` `opp-avg-kBps` from `12,440,000`/`13,168,000` (`1555`/`1646 MHz`) to exact **`14,438,400`** and `opp-3` `opp-peak-kBps` to **`7,219,200`**, eliminating medium-burst undershoot while preserving `547.2 MHz` idle parity.
- **Persistent-Threadpool Bank-Colored Harness & Unit Fix (`cpu_microbench.c`, `generate-perf-charts.py`):** Fixed binary `MiB/s` vs decimal `GB/s` chart conversion (`+3.4 pp`), moved `pthread_create/join` outside timed STREAM loops, and added `+6144 B` bank-colored offsets + pure Read/Write/`DC ZVA` metrics: `DC ZVA` **`12.21–12.42 GB/s`** (`84.6–86.0%` wire peak @ `64 MB`; **`13.30 GB/s` / `92.1%`** @ `4 MB`), `1T` Copy **`10.38–11.31 GB/s`** (`71.9–78.3%` wire / `~91%` physical R+W ceiling; dual-display MDSS scanout measured at `0.67 GB/s`), `2T` Read **`9.97–10.89 GB/s`**, `4T` Copy recovered **`+18.6%` to `+33.3%`** (`6.75 → 8.01–9.00 GB/s`), and `64 MB` ptr-chase **`147.96 ns`**.
- **Hangover Wine `11.16` ARM64X (`arm64ec` + `aarch64`) NEON + `DC ZVA` CRT (`03-msvcrt-arm64ec-neon-dczva-memcpy-memset.patch`):** Replaced Wine's scalar 8-byte `memmove`/`memcpy` (`MERGE()` shift loop) and scalar 64-bit `memset` in `msvcrt.dll` & `ucrtbase.dll` with 64 B/iter NEON `ldp/stp q0..q3` + `DC ZVA` zero-fill (`100%` bit-exact across exhaustive alignment/overlap/guard checks & `duobench_cpu_x64.exe` `a341c1f8_630eeb08_1089.728`): **`4 KB` unaligned `memcpy` `+85.3%` (`7.56 → 14.01 GB/s`)**, **`4 MB` / `32 MB` unaligned `+20.3%` / `+26.1%` (`7.70 → 9.26` / `7.67 → 9.67 GB/s`)**, **`32 MB` zero `memset` `+7.6%` (`10.76 → 11.58 GB/s`)**, and `3DMark Ice Storm` Balanced cool-start **`15,724`** (`Phys 12,662`). Honestly rejected `PRFM` on A73 (`-0.5%` to `+0.9%`; documented `+45.5%` Read on A53), `DC ZVA+STP` copy (`2.37 GB/s` hazard stall), `libduo_fastcopy.so` (`glibc 2.41` already optimal), and upstream `ntdll.dll` swap.

#### Live Dual-Screen Audit — All 10 DuoStack & Control Apps ([`duostack_apps_audit.json`](benchmarks/duostack_apps_audit.json)) & Ultra-Low-Resource Syncthing (`2026-12-06`)

All 10 native C++20/Qt6 apps visually inspected via live dual-screen screenshots (`10/10 PASS`, `0` QML/Wayland/GL errors, `0` crashes, `0` lingering processes, `0` faults; current selftests: **`duosteam-selftest 12/12`** & **`duoretroid-selftest 12/12`** PASS), with `syncthing@duo.service` active on A53 `0–3` (`21.6–22.0 MiB` RSS / `13.4–13.6 MiB` PSS, `0.000%` idle CPU, `50 MiB` hash peak `21.6 MiB` RSS / `0` A73 hits / `0` PipeWire xruns, async `0 ms` Game Mode auto-pause/resume):

| App | Launch (`1st / All` ms) | Placement (`DSI-1` + `DP-1`) | Settled PSS / RSS (MiB) | Settled Idle CPU | Exit (`ms`, stray) | Status |
|---|---:|---|---:|---:|---:|---|
| **DuoSteam** | `414.8 / 415.3` | `2` (`1200×675` FS + `800×536`) | `28.54 / 70.78` | `0.00%` | `116` (`0`) | **PASS** |
| **DuoRetroid** | `1,034.9 / 1,052.5` | `2` (`1200×675` FS + `800×536`) | `46.62 / 94.28` | `0.00%` | `267` (`0`) | **PASS** |
| **DuoFin** | `1,171.1 / 1,176.1` | `2` (`1200×675` FS + `800×536`) | `106.58 / 162.25` | `0.00%` | `117` (`0`) | **PASS** |
| **DuoTube** | `991.0 / 992.6` | `2` (`1200×675` FS + `800×536`) | `81.26 / 144.10` | `1.47%` | `66` (`0`) | **PASS** |
| **DuoBooks** | `732.5 / 734.3` | `2` (`1200×675` FS + `800×536`) | `31.99 / 74.17` | `0.40%` | `65` (`0`) | **PASS** |
| **DuoManga** | `1,053.1 / 1,076.6` | `2` (`1200×675` FS + `800×536`) | `60.06 / 107.88` | `1.19%` | `166` (`0`) | **PASS** |
| **DuoRead** | `2,021.2 / 2,049.4` | `2` (`1200×675` FS + `800×536`) | `100.83 / 153.68` | `0.00%` | `115` (`0`) | **PASS** |
| **DuoSpot** | `590.3 / 615.5` | `2` (`1200×675` FS + `800×536`) | `33.02 / 78.24` | `0.00%` | `116` (`0`) | **PASS** |
| **DuoSetup** | `396.1 / 398.2` | `2` (`1200×675` FS + `800×536`) | `32.22 / 77.60` | `0.40%` | `67` (`0`) | **PASS** |
| **DuoLite Control** | `233.6 / 233.6` | `1` (`DP-1` `800×536`) | `21.28 / 56.10` | `0.00%` | `8` (`0`) | **PASS** |

---

## Thermal, Acoustic & USB-C Power Calibration (2026-12-02)

Live DMIC2 Welch PSD acoustic sweeps (`PipeWire` node `56`, `48 kHz`, IEC 61672 A-weighted `dBA-FS`) and calibrated `PMI632` VADC USB-C power profiling (`iio:device1/in_voltage_usb_in_i_uv_input × 2.5 A/V × VBUS`) established the exact physical limits of the Retroid Pocket Duo Lite (`SM6125`):

- **37-Blade Blower Physics & Acoustic Cliff (`50 kHz` `pwm-clk`):**
  - Strictly monotonic **`~65.5 RPM / +1 PWM`** with zero hardware bucketing; cold spin-up threshold `PWM 18` (`3,049 RPM`), stall `PWM 16`, saturation `PWM 230` (`15,644 RPM` vs `15,703 RPM` at `255`).
  - Ambient `0 RPM` floor: `-49.68 dBA-FS`. Quiet ceiling `PWM 60` (`7,470 RPM`, `-36.95 dBA-FS`, `~80 mW`); Balanced smooth-airflow ceiling `PWM 75–80` (`8,498–8,832 RPM`, `-31.63` to `-30.25 dBA-FS`, `~150–220 mW`), strictly below the **`PWM 90–140` acoustic cliff** (`7.4–8.0 kHz` exhaust cavity resonance peaking at `-16.85 dBA-FS` / `+32.8 dBA` at `PWM 160` while drawing `~0.8–1.6 W` blower power).
- **Power Supply Envelope (`18 W` QC / `15 W` USB-C vs `7.5 W` Host USB):**
  - `pmi632-charger` (`qcom_smbx.c`) supports autonomous HVDCP QC2/QC3 **`9 V / 2 A` (`18 W`)** (`qcom,hvdcp-input-current-microamp = <2000000>`) and Type-C Rp **`5 V / 3 A` (`15 W`)** wall adapters, while host/SDP `1.5 A` ports cap at `6.75–6.96 W` (`1.49 A` @ `4.675 V` droop). `duo-power-profile status` reads `pmi632-charger/current_max`, `usb_type`, and VBUS in zero-fork bash to report `usb_limit_w` and supply labels (`18W QC`, `15W USB-C`, `7.5W USB`).
- **Quiet-First `Balanced` Envelope (`A73 1804.8 MHz + A53 1612.8 MHz + Dynamic Max GPU 950/980/1050 MHz`):**
  - On `15–18 W` wall/battery play, unlocking Adreno 610 to its live hardware maximum (`simple_ondemand`, `600..HW_MAX MHz` via `detect_gpu_hw_max()`, `poll=8 ms` — automatically `950 MHz` on stock kernel, `980 MHz` or `1050 MHz` on the OC kernel) and A73 to `1804.8 MHz` (`schedutil`, `902.4..1804.8 MHz`) buys back near-Max FPS while keeping the blower strictly below the `PWM ≤ 80` acoustic cliff (zero `7.4–8.0 kHz` whine). If sustained load pushes EMA temperature to `74 °C`, a **CPU-first Soft-DVFS thermal shield** gently steps A73 down to `1536 MHz` (`cpufreq-cpu4` state 2) first while leaving the GPU uncapped at hardware max (`state 0`).

### Unified Thermal, Fan & Gaming Profiles (`duo-fan` + `duo-gamemode-ctl`)

`duo-fan` (`tools/duo-daemons/duo-fan.cpp`) runs a **`0.5 s` active loop** (`3.0 s` deep idle at `0 RPM`), continuous EMA temperature filter (`τ = 8.0 s`), soft spin-up kick (`PWM 32/34/40` for `0.6 s`), `15 s` stop dwell down to `minstop = 20 → 0`, piecewise-linear feedforward + bounded PI trim (`Kp = 0.6`, `Ki = 0.08`, `I ∈ [-6, +10]`), asymmetric floating-point slew-rate limiting (rounded only at sysfs write → **`max |ΔPWM| = 1`** / `~65 RPM` increments), glitch-free `SIGHUP` reload (`duo-sys-set` + `duo-gamemode-ctl refresh`), and a 3-step **Soft-DVFS shedding ladder** (`cooling_device2` `cpufreq-cpu4` + `cooling_device3` `devfreq-5900000.gpu`, `4 °C` hysteresis, `6 s` dwell) active in `Quiet` and `Balanced`. GPU Soft-DVFS targets store target frequencies (`gpuMaxMhz`: `0` = uncapped max, `820`, `600`, `465 MHz`) and resolve dynamically against `/sys/class/devfreq/5900000.gpu/available_frequencies` (`s0/s2/s4/s5` on 7-OPP `950 MHz`, `s0/s3/s5/s6` on 8-OPP `980 MHz`, `s0/s4/s6/s7` on 9-OPP `1050 MHz`):

| Profile (`/etc/duo/fan-profile`) | Fan Start / Stop | Acoustic Cap / Slew (`PWM/s`) | `duo-gamemode` Clocks (`A73` / `A53` / `GPU` / `uclamp_min`) | Soft-DVFS Ladder (`L1 / L2 / L3`) | Live Verified Gaming Behavior |
|---|---|---|---|---|---|
| **`quiet`** (*Quiet*) | `63 °C / 56 °C` | `PWM 60` · `+1.5 / -1.0` | `652.8–1401.6` / `≤1305.6` / `320–600 MHz` (`poll=12`, no `uclamp`) | `75°C (1056)` / `79°C (GPU 465)` / `82°C` | `<64 °C`, `0 mA` USB drain, whisper quiet |
| **`balanced`** (*Balanced*, Default) | `61 °C / 54 °C` | `PWM 80` · `+2.0 / -1.0` | `902.4–1804.8` / `≤1612.8` / `600–HW_MAX MHz` (`poll=8`, `uclamp=384`) | `74°C (CPU 1536, GPU MAX)` / `78°C (1401/820)` / `82°C (1056/600)` | Quiet-First `15–18 W` default: `PWM ≤ 80` zero-whine cap (`-28.4` to `-29.8 dBA` quieter vs `PWM 140–160`), CPU-first `74 °C` shield |
| **`performance`** (*Max Override*, alias `max`) | `57 °C / 50 °C` | `PWM 140` (overdrive `230` at `92–94 °C`) · `+5.0 / -2.0` | `2016` (`perf`) / `≤1804.8` / `HW_MAX MHz` (`perf`, `poll=8`, `uclamp=512`) | Disabled (`>=95/98/101 °C` emergency failsafe only) | Uncapped max FPS; opt-in via UI or `duo-gamemode --max` |

### Global OS GPU, Vulkan, Allocator, `devfreq` & FEX Defaults

DuoLinux promotes its A/B-proven SM6125 defaults OS-wide so desktop Plasma/KWin, interactive SSH/login shells, retro emulators, and native/translated games inherit the same safe baseline automatically while preserving per-command overrides (`${VAR:-default}`):

| File (`overlay/` & `out/device-config/`) | Target Path | Purpose & Key Defaults |
|---|---|---|
| `etc/environment.d/60-duo-gpu.conf` | `/etc/environment.d/60-duo-gpu.conf` | Systemd user session defaults: `TU_DEBUG=noconform`, `DUO_TU_FP16_FS=1` (Phase A guarded FP16 FS, opt-out `"tuFp16Fs": false`), `TU_AUTOTUNE_ALGO=profiled`, `DUO_VK_RCAS=0` (opt-in `VkLayer_duo_rcas` via `--rcas 1`), `MESA_SHADER_CACHE_MAX_SIZE=2G`, `MESA_DISK_CACHE_SINGLE_FILE=1`, `MESA_VK_ENABLE_SUBMIT_THREAD=false` (scoped `true` on Dolphin/Azahar/Vita3K), `MALLOC_ARENA_MAX=2`, `FEX_VECTORTSOENABLED=0`, `FEX_MEMCPYSETTSOENABLED=0`, `FEX_MULTIBLOCK=1`, `FEX_MAXINST=500`, `FEX_DYNAMICL1CACHE=0`, `FEX_SMCCHECKS=mtrack`, `FEX_VOLATILEMETADATA=1`, `FEX_SILENTLOG=1`, `FEX_DISABLETELEMETRY=1` |
| `etc/profile.d/duo-gpu.sh` | `/etc/profile.d/duo-gpu.sh` | POSIX `export VAR="${VAR:-default}"` mirror for login shells, SSH, and non-systemd launches |
| `etc/drirc` | `/etc/drirc` | Mesa 26.3.1-verified `<driconf>`: disables `mesa_glthread_app_profile` (`0`) on `msm` for `kwin_wayland`, `godot*`, `nw`, `love`, `mono`/`mono-sgen`, promotes `tu_autotune_algorithm="bandwidth"` (overridden to `profiled` via `TU_AUTOTUNE_ALGO=profiled` in gaming launchers), and keeps UBWC enabled on D24S8 (`tu_enable_d24s8_border_color_workaround=false`) + `tu_enable_fast_border_color_for_undefined_formats=true` for `DXVK\|vkd3d` on `turnip` (paired with Phase C global `dxvk.maxChunkSize=32`, `d3d9.maxFrameLatency=1`, `dxvk.enableDescriptorBuffer=False`, and universal `libduo_sched.so` v2 in `duosteam-run` / `duoretroid`) |
| `etc/fex-emu/Config.json` | `/etc/fex-emu/Config.json` (+ `/usr/local/share/fex-emu/Config.json` symlink) | Global FEX-2612 Cortex-A73 defaults (`VectorTSOEnabled=0`, `MemcpySetTSOEnabled=0`, `Multiblock=1`, `MaxInst=500`, `DynamicL1Cache=0`, `SMCChecks=mtrack`, `VolatileMetadata=1`, `SilentLog=1`, `DisableTelemetry=1`); scalar `TSOEnabled` remains `1` globally for multithreaded safety |
| `usr/local/sbin/duo-irq-affinity` + `etc/systemd/{system,user}/...` | `/usr/local/sbin/duo-irq-affinity`, `/etc/systemd/system/system.slice.d/10-duo-a53-isolate.conf`, 21 user A53 drop-ins | Full Cortex-A73 `4–7` isolation: pins `system.slice`, 21 user background units (PipeWire, DBus, portals, plasmashell, krunner, keyrings), all `53` routable GICv3 SPIs (`gpu/disp→1`, `mmc/usb→2`, `wlan→3`), `11/11` kernel workqueue cpumasks (`0f`), and `48/48` movable housekeeping kthreads to LITTLE A53 `0–3` (`kwin_wayland` `4–7` & `app.slice` `0–7` unrestricted) |
| `etc/sysctl.d/99-duo-sched.conf` | `/etc/sysctl.d/99-duo-sched.conf` | Byte-bounded HS400ES eMMC writeback cap (`vm.dirty_background_bytes=33554432` = `32 MiB`, `vm.dirty_bytes=134217728` = `128 MiB`) eliminating synchronous flush stutters |
| `etc/mpv/mpv.conf` | `/etc/mpv/mpv.conf` | Global `vo=gpu`, `gpu-context=waylandvk`, `gpu-api=vulkan`, `profile=fast`, `hwdec=v4l2m2m-copy` (Venus `AR50` HW decode) + `[duo-highfps-1080p60]` auto-profile (`>65M px/s` → 4× A73 NEON decode) riding Mesa `0004` `XR24` UBWC `plane-0` direct scanout (`0.00%` KWin GPU, `0` drops @ `1080p30`, `60.00 FPS` / `0` steady-state VO drops @ `1080p60`, `0 RPM` silent fan) |
| `etc/udev/rules.d/99-duo-gpu-devfreq.rules` | `/etc/udev/rules.d/99-duo-gpu-devfreq.rules` | Sets Adreno 610 (`5900000.gpu`) global `polling_interval=10` ms at boot (`5×` faster clock ramp vs stock `50 ms`, paired with kernel patch `0096`) |
| `etc/tmpfiles.d/99-duo-mm-perf.conf` | `/etc/tmpfiles.d/99-duo-mm-perf.conf` | Global MM tuning: THP `enabled=madvise`, `defrag=defer+madvise`, `khugepaged` `scan_sleep_millisecs=60000` / `alloc_sleep_millisecs=60000` (zero compaction stalls / zero idle churn), and `MGLRU` `lru_gen/enabled=7` (core + MMU leaf/PMD aging) + `min_ttl_ms=1000` |
| `usr/share/kwin/scripts/duo-fullscreen-nightlight/` + `usr/share/dbus-1/services/org.duolinux.NightLightGuard.service` + `toolkit/gaming/duo-fullscreen-nightlightd.c` | `/usr/share/kwin/scripts/duo-fullscreen-nightlight/`, `/usr/share/dbus-1/services/org.duolinux.NightLightGuard.service`, `/usr/local/bin/duo-fullscreen-nightlightd` | **Global Automatic Fullscreen NightLight Guard:** Event-driven KWin 6 JS script (`windowAdded`/`windowRemoved`/`fullScreenChanged`/`minimizedChanged`/`closed`, ignoring desktop/dock/notification/popup/OSD windows) paired with a D-Bus-activated `67 KB` C11 RAII helper (`0` procs / `0 KiB` / `0.00%` CPU at desktop idle; blocking `poll()` `0.00%` CPU while fullscreen; native D-Bus `uint32` `inhibit()`/`uninhibit(u)` stacking cleanly with `duo-nightlight-inhibit`) |
| `toolkit/gaming/duo-gamemode` | `/usr/local/bin/duo-gamemode` | Exports the same `${VAR:-default}` fallbacks, applies Android-style `uclamp_min` (`384` Balanced / `512` Max, skipped for Quiet, safe fallback if `uclampset` unavailable) for `<2 ms` `schedutil` big-core ramp, and prints global state in `--status` |
| `toolkit/gaming/duo-gamemode-ctl` | `/usr/local/sbin/duo-gamemode-ctl` | Profile-aware clocks (`1804.8/1612.8/HW_MAX` Balanced, `2016/1804.8/HW_MAX` Max via `detect_gpu_hw_max()`) + PM QoS `/dev/cpu_dma_latency=50 µs` deep-idle lockout |
| `overlay/usr/local/bin/duo-power-profile` | `/usr/local/bin/duo-power-profile` | Zero-fork JSON telemetry (`gpu_max_mhz`, `usb_w`, `usb_limit_w`, `usb_supply`, `usb_type`, `bat_net_w`, fan RPM/PWM, temps) & atomic profile switching |

### Isolated `/opt/mesa-a610` Graphics Stack Upgrade (`Mesa 25.0.7 → 26.3.1`)

DuoLinux's isolated `/opt/mesa-a610` stack (Turnip Vulkan + Freedreno OpenGL 4.6 / GLES 3.2 / EGL / GBM + `ir3` shader compiler) is upgraded from frozen Debian 13 `Mesa 25.0.7` to upstream stable **`Mesa 26.3.1`** (Vulkan ICD `api_version = 1.4.363`, A6xx device API `1.3.363`):

- **Upstream vs. Patched Adreno 610 Audit (`patches/mesa/0001-freedreno-a610-registers-26.3.1.patch`):**
  - Upstream `Mesa 26.3.1` still groups `GPUId(610)` under generic A605 `a6xx_gen1_low` (`highest_bank_bit = 13`, `prim_alloc_threshold = 0x7`, `has_8bpp_ubwc = True`). Our 26.3.1 patch splits `GPUId(610)` cleanly with `highest_bank_bit = 14`, `ubwc_swizzle = 0x7`, `macrotile_mode = 0`, `GPUProps(prim_alloc_threshold = 0x3, has_8bpp_ubwc = False)`, and the full **35-entry** `a610_raw_magic_regs` Android 14 stock-blob context sequence — preserving Mesa 26.3's newly migrated `RB_RBP_CNTL = 0x1` (`0x8e01`) and `RB_DBG_ECO_CNTL = 0x04100000` (`0x8e04`) while leaving `UCHE_CLIENT_PF` to the kernel `msm` DRM fault handler.
  - **`enable_tp_ubwc_flag_hint`:** Audited in `freedreno_devices.py` / `tu_cmd_buffer.cc` / `fd6_emit.cc` — toggles `TPL1_DBG_ECO_CNTL1` (`TP_UBWC_FLAG_HINT`), which is **A7XX-only** (`a7xx_gen1`/select `a7xx_gen2`); remains `False` on A610.
  - **Turnip & `ir3` Improvements vs. `25.0.7`:**
    - **`VK_EXT_graphics_pipeline_library` (GPL) & Fast-Link:** Unconditionally enabled on A610 (`graphicsPipelineLibrary = true`, `graphicsPipelineLibraryFastLinking = true`, `graphicsPipelineLibraryIndependentInterpolationDecoration = true`).
    - **GMEM/SYSMEM Autotuner & LRZ:** Rewritten multi-algorithm `tu_autotune.cc` (`bandwidth`, `profiled`, `profiled_imm`, `prefer_sysmem`, `prefer_gmem`) with driconf `tu_autotune_algorithm`, plus 1,590+ lines of `tu_lrz.cc` conservative/dynamic-rendering LRZ refinements.
    - **`ir3` Shader Compiler:** C++ shader disk cache (`ir3_disk_cache.cpp`), immediate-constant preamble lowering (`ir3_preamble.c`), register-pressure & spilling refinements (`ir3_ra.c`, `ir3_sched.c`, `ir3_lower_copies_validate.c`), and scalarization (`lower_to_scalar`, `scalarize_ddx`).
  - **Global `A6XX_2D` Hardware Pre-Rotated Direct Scanout (`patches/mesa/0004-wsi-wayland-a6xx-2d-prerotate-direct-scanout-26.3.1.patch`):** Eliminates KWin's `90°` rotated GPU composition (`24–67%` KWin GPU) globally for fullscreen landscape Wayland Vulkan apps (`ARMSX2`, `Vita3K`, single-window Wine/DXVK `FF6`, `mpv`/`libmpv2`, `Godot 4`) without modifying any app. Intercepts `IDENTITY`-transform `16:9` landscape swapchains on `DSI-1` (`WL_OUTPUT_TRANSFORM_90`, excluding 4:3 `DP-1` and self-prerotated portrait `RetroArch`/`PPSSPP`), runs Adreno 610's fixed-function `A6XX_2D` hardware blitter via `vkCmdBlitImage2` + `VkCopyCommandTransformInfoQCOM` (`ROTATE_270_BIT_KHR`) into opaque `XR24`/`XB24` UBWC transposed scanout buffers (including single-pass `R16G16B16A16 → XR24` conversion for `libmpv2`), attaches `wl_surface_set_buffer_transform` + opaque region + refcounted RAII NightLight D-Bus inhibit, and promotes straight to MSM DPU `plane-0` (including QSEED3 `540×960 → 1080×1920` HW upscaling for `FF6`). Disable per-app with `DUO_WSI_PREROTATE=0` (`DUO_WSI_NIGHTLIGHT_INHIBIT=0` disables built-in NightLight inhibit).
  - **`/etc/drirc` Modernization:** Audited against `tu_drirc_gen.py` & `driinfo_freedreno.h` — replaced renamed/removed 25.0 options (`tu_disable_d24s8_border_color_workaround`, `vk_xwayland_wait_ready`) with verified 26.3.1 options (`tu_enable_d24s8_border_color_workaround=false`, `tu_enable_fast_border_color_for_undefined_formats=true`) for zero stderr unknown-option warnings.
- **ARM64 Debian 13 (`trixie`) Cross-Build & Atomic Deployer:**
  - Built via [`toolkit/cross/build-mesa-a610.sh`](../toolkit/cross/build-mesa-a610.sh) (`-O3 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53`, `--wrap-mode=nodownload`, SHA-256 verified build-time `wayland-protocols-1.49` XML, `-Dllvm=disabled -Dgallium-rusticl=false`) strictly against Debian 13's `libdrm 2.4.124` and `libstdc++.so.6.0.33`: all 7 `.so` binaries verified `ARM aarch64`, `GLIBC <= 2.38` (`<= 2.41`), `GLIBCXX <= 3.4.29` (`<= 3.4.33`), `CXXABI <= 1.3.9` (`<= 1.3.15`), zero bundled `libxml2`/`libarchive`.
  - Deploy, validate offline, or roll back atomically (`/opt/mesa-a610.bak-prev`) with [`toolkit/cross/deploy-mesa-a610.sh`](../toolkit/cross/deploy-mesa-a610.sh) (`--validate-only`, default SSH deploy to `duo@10.55.0.1`, or `--rollback`).

### SM6125 BIMC / LPDDR4X-1866 Interconnect Bandwidth & Adreno 610 `980 / 1050 MHz` OPP Upgrade

Auditing `arch/arm64/boot/dts/qcom/sm6125.dtsi` (`cpu_bwmon_opp_table`, `rpmpd_opp_table`), `sm6125-retroid-pocket-duo-lite.dts` (`gpu_opp_table`), `drivers/clk/qcom/gpucc-sm6125.c`, `drivers/pmdomain/qcom/rpmpd.c`, and `drivers/interconnect/qcom/sm6125.c` (`ebi` node `SM6125_G_SLAVE_EBI_CH0`, `channels = 2`, `buswidth = 4` bytes/channel):

- **Full-Speed LPDDR4X-1866 & Lower-OPP DDR Headroom (`kernel/patches/7.2.11/0095-gpu-drm-msm-sm6125-a610-unlock-980-1050MHz-and-ddr-bw.patch`):**
  - Top CPU BWMON OPP (`opp-peak-kBps = <7216000>`) and GPU OPPs (`745 / 820 / 900 / 950 / 980 / 1050 MHz`) divide by `ebi.buswidth = 4`: `7,216,000 kBps ÷ 4 bytes = 1,804,000 kHz = 1804 MHz` — exact full-speed dual-channel (`2 × 16-bit`) **LPDDR4X-1866** (`1804.8 MHz` RPM BIMC ceiling).
  - Patch `0095` bumps lower GPU OPP DDR votes so `Quiet` and mid-ramp workloads never starve on memory bandwidth: `opp-600000000` `4800000 → 6220000 kBps` (`1555 MHz` DDR) and `opp-745000000` `6000000 → 7216000 kBps` (`1804 MHz` DDR).
- **Adreno 610 `980 MHz` & `1050 MHz` OPP Step-Test Result (`gpucc-sm6125.c`, `sm6125.dtsi`, `sm6125-retroid-pocket-duo-lite.dts`):**
  - Modelled after sibling SM6115 patch `0004`: `0095` raises `gpu_cc_pll_vco` upper limit from `2.0 GHz → 2.1 GHz` (`2.1 GHz / 2 = 1050 MHz`), appends `980` & `1050 MHz` entries to `ftbl_gpu_cc_gx_gfx3d_clk_src`, adds `rpmpd_opp_turbo_high: opp11` (`opp-level = <464>`, within `sm6125_desc.max_state = 512`), and stages 3 step-test DTBs (`950mhz-stock`, `980mhz`, `1050mhz`).
  - **Live SM6125 Hardware Finding (2026-12-04):** Guarded step-testing on `7.2.11-nf-va48` confirmed **`950 MHz` (`gpu_cc_pll0 = 1.90 GHz`, `TURBO_NO_CPR = 416`) is the exact stable Adreno 610 silicon ceiling on SM6125** — stepping to `980 MHz` (`gpu_cc_pll0 = 1.96 GHz`) immediately timed out GPU CP ringbuffer initialization (`[drm:adreno_idle] *ERROR* 06010000: timeout waiting to drain ringbuffer 0 rptr/wptr = 0/C`, `adreno_load_gpu` `-22`). Auto-rollback cleanly locked `7.2.11-nf-va48` onto the stock `950 MHz` DTB (`tainted=0`, in-tree `videocc-qcs615.ko` restoring `/dev/video0..1`, `PASS=23 WARN=0 FAIL=0`, `0` GPU/SMMU faults).
- **Historical `EXP-15` Bring-Up Snapshot (`7.2.11-nf-va48` + Baked `Mesa 26.3.1` @ `950 MHz`, Pre-CPU/Phase 2B, 2026-12-04 — superseded above by Phase 2B `15,297` Max / `14,890` Bal):**
  - **True 48-bit VA (`CONFIG_ARM64_VA_BITS=48`, `[stack]` `0xffffe0b92000`) + `0096` `10 ms` Submit-Boost + Baked A610 `storage_16bit` / `THREAD128` FS (`0003`) / `drirc` `bandwidth`:** `vkpeak` FP16 **`107.20 / 115.58 GFLOPS`**, FP32 **`60.54 / 59.23 GFLOPS`** (`99.6%` peak), INT16 **`56.74 / 59.24 GIOPS`**, DP4A **`335.02 GIOPS`**, `copy-d2d 4.31–4.67 GB/s`; `vkmark 2025.01` **`539`** (`+61.9%` vs `333`); `glmark2` on-screen `shading:phong` **`154 FPS`** (`+62.1%`); `duobench_d3d11_x64` **`25.41 FPS`** in both `Balanced` & `Max` (`+135.9%` vs Old Balanced, **`2.05×`** Old Max); pre-Phase-2B `3DMark Ice Storm` Max `13,319` (`Graphics 16,088`, `Physics 8,312`) and Balanced `12,344` (`Graphics 15,845`) — now superseded by Phase 2B **`15,297` Max / `14,890` Balanced** (`+65.9%` Bal / `+58.0%` Max Physics vs PRE) and refreshed `system_post_phase2b.json` above.
  - **60 s Sustained `Balanced 1804/950` Thermal + DMIC2 Acoustic Soak (1600 frames `duobench_d3d11_x64`):** Sustained **`25.41 FPS`** (`p50 39.10 ms`, `p99 39.80 ms`, zero throttling), `CPU 65.6 / 69.3 °C`, `GPU 73.1 / 77.4 °C`, `Fan 8,647 avg / 9,912 max RPM`, **`PWM 65.0 avg / 80 max` (`<= 80 PASS`)**, `USB 6.74–7.10 W avg (8.0 W max)`, DMIC2 `+2.74 dBA` over desktop idle with `7.4–8.0 kHz` prominence dropping `-1.8 dB` (**ZERO cavity whine**, `0` GPU/SMMU faults).
- **Adreno 610 `drm/msm` Responsive `devfreq` Polling & Wake Submit-Boost (`kernel/patches/7.2.11/0096-gpu-drm-msm-responsive-devfreq-submit-boost.patch`):**
  - Lowers default `msm_devfreq_profile.polling_ms` from `50 → 10 ms` right from kernel boot, pairing with `simple_ondemand` `upthreshold = 50` / `downdifferential = 10` (`msm_devfreq_init()`).
  - Updates `msm_devfreq_boost()` to hold the PM QoS boost floor for `max(2 * polling_ms, 20 ms)` (covering a full 60 Hz frame / 2 devfreq samples before release) and updates `msm_devfreq_active()` to measure `idle_time` only when `idle_work` actually ran (`target_freq != 0`, fixing stale `df->idle_time` reads) and trigger `2×` submit-boost once `idle_time >= polling_ms / 2` (`>= 5 ms`, matching the `50%` upthreshold) so waking from inter-frame or desktop idle avoids stalling a full polling period while leaving GPU idle clamping and runtime autosuspend completely untouched.
- **Zero-Hardcoding Dynamic Max-GPU Userspace Stack:** `duo-gamemode-ctl` (`detect_gpu_hw_max()`), `duo-fan.cpp` (dynamic `gpuMaxMhz → devfreq_cooling` state resolver), `duo-power-profile` (`gpu_max_mhz`), Plasma 6 Battery selector (`DuoPerformanceSelector.qml`/`PopupDialog.qml`/`main.qml`), and `DuoLite Control` (`tools/duolite-control/main.cpp`) all read `/sys/class/devfreq/5900000.gpu/available_frequencies` dynamically so BOTH `Balanced` (`1804/<gpuMax>`) and `Max Override` (`2016/<gpuMax>`) automatically track `950`, `980`, or `1050 MHz`.

Deploy or verify everything idempotently with `toolkit/apply-global-defaults.sh` (SSH default `duo@10.55.0.1`, `--local` on-device, or `--validate-only` offline).

### CPU Isolation, `FEX-2612` Cortex-A73 JIT & Tier 1 ARM64 Verification (`EXP-19`, 2026-12-04)

Live-verified on `10.55.0.1` (`7.2.11-nf-va48`, `tainted=0`, `0` GPU/SMMU faults, `PASS=23 WARN=0 FAIL=0`):

- **Complete Cortex-A73 (`4–7`) Isolation:**
  - `system.slice` (`10-duo-a53-isolate.conf`) + 21 user-session background units (`background.slice`, PipeWire/WirePlumber/filter-chain, DBus, portals, `plasmashell`, `krunner`, keyrings, `duo-backkey`, `duo-touch-rclick`) + `duo-irq-affinity` (53 peripheral SPIs + 12 s late re-sweep + `11/11` writable kernel workqueues set `ff → 0f` including `/sys/devices/virtual/workqueue/cpumask` & `writeback/cpumask` + `48/48` movable housekeeping kthreads pinned to `0–3`) keep **`0`** `system.slice` PIDs, **`0`** user background PIDs, **`0`** peripheral SPIs, and **`0`** unbound `kworker/u*` threads allowed on BIG Cortex-A73 `4–7` (`plasma-kwin_wayland` `4–7` and `app.slice` `0–7` remain unrestricted).
  - Under identical OS background load (`system.slice` CPU burst + `dd fdatasync` writeback + `journald`/`dbus` + 48 kHz PipeWire playback): `A73_WAKEUP_1MS` avg dropped **`486.8 → 180.5 µs (-62.9%)`**, p95 **`-63.1%`**, p99 **`-45.4%`**, spikes `>200 µs` **`-73.0%`**, involuntary preemptions (`nivcsw`) **`10 → 1 (-90.0%)`**; `A73_COMPUTE_FRAME` p99 dropped **`4.92 → 3.44 ms (-30.1%)`**, max **`-27.6%`**, `nivcsw` **`86 → 40 (-53.5%)`**; PipeWire audio held **`0` xruns (`ERR=0`)** under heavy 4-core A53 load.
- **`FEX-2612` (`76adaa0f69d5`) Cortex-A73 ARM64EC JIT & Global Config Symmetry (`toolkit/cross/build-fex-arm64ec.sh`):**
  - Cross-compiled `libarm64ecfex.dll` & `libwow64fex.dll` with `llvm-mingw 23.1.7` targeting `-DTUNE_CPU=cortex-a73` (`-DENABLE_LTO=False`; Hangover `11.16` backups preserved in `/opt/duosteam/fex-orig-backup/` with 1-command `--rollback`), paired with global **`DynamicL1Cache=0`** (eliminates L1-miss `system_clock::now()` syscalls & resize wipes) and **`MaxInst=500`** (fits Cortex-A73's `64 KB` L1i while meeting `MonoHacks`), symlinked at `/usr/local/share/fex-emu/Config.json -> /etc/fex-emu/Config.json` and mirrored in `60-duo-gpu.conf` / `duo-gpu.sh`.
  - Paired BEFORE (`FEX-2608`) vs AFTER (`FEX-2612` A73 + `DynamicL1Cache=0` + `MaxInst=500`): `duobench_cpu_x64` (`TSO=0`) SSE2 **`-3.3%`** (`470.3 → 454.8 ms`), MT4 **`-6.1%` to `-7.9%`** (`599.1 → 562.3 ms`), best total **`+2.4%`**; **`3DMark Ice Storm Physics`** **`8,408` mean / `8,608` peak (`26.69 / 27.33 FPS`)** (`+4.7%` vs `2612` default, `+2.0–4.6%` vs `2608` warm, **`0` hangs across 27+ runs**); `duobench_d3d11_x64` **`-52 ms`** JIT init & **`-0.58 ms`** tighter `p99`; **`FINAL FANTASY VI`** (Wayland `0.5×` + DXVK) **`58.84 → 59.84 FPS` med (`p50 16.71 ms`, locked 60 Hz, `+1.00 FPS`)**. Rejected options (`DiskCache=1` `-6.8%`, `DisableL2Cache=0`, `wowbox64` HEAD `-10.7%`, ThinLTO COFF) are documented in [GLOBAL_PERFORMANCE_LAB.md](GLOBAL_PERFORMANCE_LAB.md).
- **Tier 1 Native ARM64 Runtimes (`7 → 10` Engine Families, `0%` x86 Translation):**
  - Added `/opt/duosteam/arm64-renpy` (**Ren'Py `8.6.2`** + Py2→Wine guard), `/opt/duosteam/arm64-electron` (**Electron `35.7.5`** + unpacked & `app.asar` `.node`→Wine guard), and `/opt/duosteam/arm64-hashlink` (**HashLink `2.0.0`** AArch64 IR-JIT + custom `.hdll`→Wine guard), reproducible via `toolkit/cross/build-tier1-runtimes.sh`. Verified live via **`12/12 PASS`** `duosteam-selftest` (expanded to `16` Tier 1 engine families total), 3 real Wayland/JIT E2E proofs, and `0` regressions on installed Steam titles.

---

## Historical Early Baseline (Pre-C++20 Rewrite, `2026-11-26` — Superseded)

> [!NOTE]
> **Historical Archive:** The subsections below preserve our original `2026-11-26` pre-C++20 / `Mesa 25.0.7` baseline for historical comparison only. Every limitation noted below — Python daemon memory (`55 MiB` → now C++20 `3.07 MiB` PSS), `kaccess` (`27 MiB` → removed), `Mesa 25.0.7` (→ `Mesa 26.3.1` `0001..0007`), Venus HW video decode (→ shipped `AR50`), and the `2.4 GHz` Wi-Fi cap (→ `5 GHz` `81.73 Mbps`) — has since been resolved in the current `2026-12-10` production baseline above.

### Where the memory actually was (2026-11-26)

Unique memory (PSS), so shared pages are not double counted:

| Process | PSS |
|---|---|
| plasmashell | 296 MiB |
| kwin_wayland | 84 MiB |
| kded6 | 38 MiB |
| Xwayland | 35 MiB |
| tailscaled | 34 MiB |
| Discover notifier | 31 MiB |
| polkit agent | 27 MiB |
| kaccess | 27 MiB |
| **all five Python daemons** | **55 MiB** |

System total 5.3 GiB, 1.4 GiB used, 4.0 GiB available, swap untouched.
The device is **98.2 % idle**; the busiest process is `inputplumber` at ~4.4 % of
one core.

### duo-fan: early Python optimization (later replaced by C++20 `duo-fan.cpp`)

The daemon polled every 2 s forever, logged on every poll (~43k journal lines a
day), wrote `pwm1`/`pwm1_enable` on every tick even when unchanged, and re-globbed
every thermal zone each time.

The control law was not touched. What changed:

- the averaging window is **time-based** (16 s), so a slower poll cannot silently
  stretch it and change the control behaviour;
- polling adapts: **2 s** while the fan runs or the hottest zone is within 10 C of
  the start point, **5 s** otherwise - never slower, because a burst can heat this
  SoC by several degrees per second;
- sysfs is written only on change, and re-read every 45 s and re-asserted if
  something reset it (resume from suspend clears `pwm1_enable`);
- the journal gets a line only when state or pwm meaningfully changes, plus a
  15 minute heartbeat;
- thermal zones are opened once and re-read with `pread`.

| | before | after |
|---|---|---|
| CPU | 0.50-0.63 % of one core | **0.124 %** |
| journal lines | ~30/min | ~3/min while ramping, ~1 per 15 min steady |
| PSS | 6.2 MiB | 6.2 MiB |

Behaviour was verified by replaying a synthetic warm-up/plateau/cool-down trace
through both implementations (`toolkit/kernel/test-fan-replay.py`): same start
time (210 s), same peak pwm (90), worst difference while running 3 pwm across 345
compared ticks.

### Early decisions taken (superseded by C++20 rewrite)

- **No consolidation of the daemons.** Merging backkey, fan, lid and
  brightness-guard saves roughly 12-15 MiB (0.3 % of RAM, because the interpreter
  and library pages are already shared) and costs coupling: a bug in a shared loop
  would stall input, and one crash would take down lid suspend. If it is ever
  merged, it should be one `selectors` event loop, not threads, and the fan should
  stay in its own process.
- **No C rewrite.** Nothing measured justifies it: the daemons are 55 MiB and
  ~1 % of one core in total. The interpreter baseline is ~5-6 MiB each; the tray's
  cost was GTK, not Python.
- **Tailscale tray is upstream's now.** Tailscale ships `tailscale systray`
  (Go, ~25 MiB); our GTK client was 32 MiB. The installer prefers the upstream
  binary and keeps ours only as a fallback for releases without the subcommand.
- **Kernel is separate.** The custom 7.2.11-nf kernel and its module tree are
  unaffected by any of this.

### Early items still on the table (subsequently resolved)

- **Discover notifier** - 31 MiB PSS for an update badge. Disable with a
  `~/.config/autostart` override (`Hidden=true`) if updates are checked manually.
- **kaccess** - 27 MiB for accessibility shortcuts. Only worth removing if those
  features are unused; the on-screen keyboard does not need it.

These are the two biggest cheap wins left, and neither is ours to break.

### Measured hardware baseline & larger optimization targets (2026-11-26)

Live checks confirmed the core SoC drivers are real hardware drivers, not generic software fallbacks:

- **CPU (`qcom-cpufreq-hw`, `schedutil`):** 4× little up to `1.80 GHz`, 4× big up to `2.02 GHz`, `56–58 °C` (no thermal throttling).
- **GPU (`freedreno FD610`, `simple_ondemand`):** up to `950 MHz`, `OpenGL 4.6` / `EGL 1.5` (`Mesa 25.0.7`); active in both KWin and Firefox (`/dev/dri/renderD128`).
- **eMMC (`sdhci_msm`):** `HS400 Enhanced Strobe` @ `192 MHz`, 8-bit, CQE (`294 MB/s` direct read).

Remaining system bottlenecks identified for follow-up work:

- **SM6125 interconnect scaling (`Goal 6 provider-first verified 2026-11-27`):** `0084-...patch` brings up `qnoc-sm6125.ko` (`bimc`, `cnoc`, `snoc`, `mmrt-virt`, `mmnrt-virt` voting verified SMD RPM bus clocks with zero unverified QoS writes) and `videocc@5b00000` (`videocc-qcs615`). `/sys/kernel/debug/interconnect/interconnect_summary` now populates all 18 fabric nodes across reboot, unblocking Venus and future GPU/display consumer `interconnects` votes.
- **Older Mesa (`25.0.7`) *(resolved via `/opt/mesa-a610` Mesa `26.3.1` upgrade)*:** Previously missed upstream Mesa 26.x Freedreno/Turnip/`ir3` improvements and A610 stock Android 14 register fixes; now superseded by [`build-mesa-a610.sh`](../toolkit/cross/build-mesa-a610.sh) (`Mesa 26.3.1` + [`0001-freedreno-a610-registers-26.3.1.patch`](../patches/mesa/0001-freedreno-a610-registers-26.3.1.patch)).
- **Dual-screen compositor & cursor (Goal 4 & Goal 8a verified 2026-11-27):** `0082-drm-panel-duolite-bottom-sync-refresh-clock.patch` aligns `DP-1` to `84848 kHz` (`59.812273 Hz` via `DRM_IOCTL_WAIT_VBLANK`), matching `DSI-1`'s physical hardware cadence (`59.812142 Hz` at `134547000 Hz`, **`131.2 µHz` delta / `2.12 h` beat period**, `0` underruns). `0083-drm-msm-dpu-sm6125-enable-SmartDMA-and-cursor-plane.patch` enables DPU SmartDMA (`_SDMA`) on all 3 SSPPs and `BIT(DPU_SSPP_CURSOR)` on `sspp_9` (`2 Primary + 1 Cursor`), with `/sys/kernel/debug/dri/0/state` confirming `kwin_wayland` scans a `512x512 AR30` cursor framebuffer on `plane-2` with zero underruns across reboot. See [benchmarks/DISPLAY-SYNC-AND-DPU.md](benchmarks/DISPLAY-SYNC-AND-DPU.md). Remaining compositor tuning: Plasma panels at `y = 675` and `1.6×` fractional scaling.
- **Software-only video decode (`CONFIG_VIDEO_QCOM_VENUS` off):** Browser/media streams decode on CPU until `AR50` + `videocc-sm6125` Venus bring-up works safely; `media.av1.enabled = false` in Firefox `user.js` avoids worst-case AV1 CPU load.
- **2.4 GHz Wi-Fi cap & browser extension stack:** `wlan0` is pinned to `band=bg` (~23 Mbps) without `regulatory.db` or WCN3990 5 GHz fixes; Firefox simultaneously ran four extensions (`uBlock Origin`, `Privacy Badger`, `PopUpOFF`, `Bitwarden`).

## How to reproduce the numbers

| Script | What it reports |
|---|---|
| `toolkit/kernel/cpu-profile.py` | system busy/idle and per-process CPU over a window |
| `toolkit/kernel/pss-probe.sh` | unique memory per process |
| `toolkit/kernel/python-cost-probe.sh` | the Python daemons specifically |
| `toolkit/kernel/measure-fan-opt.sh` | fan CPU, journal rate, PSS over 3 minutes |
| `toolkit/kernel/test-fan-replay.py` | old vs new control law on a temperature trace |
| `toolkit/kernel/audit-daemons.sh` | journal rate and lifetime CPU per daemon |
