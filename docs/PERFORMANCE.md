# Performance and resource use

Measurements taken on the device (SM6125, Debian 13, Plasma 6.3.6, 5.3 GiB RAM).

<div align="center">
  <img src="assets/performance_progression.png" alt="DuoLinux shared-timeline performance progression from initial Mesa 25.0.7 baseline (M0) to Deep Frontiers (M8) on SM6125" width="100%" />
  <p><em>Shared-timeline progression across 9 hardware-verified milestones (<code>M0</code> Mesa 25.0.7 baseline → <code>M8</code> Deep Frontiers: FEX 2M PMD, Mesa PGO + 0005 ir3/3, 16 Tier 1 ARM64 engines, Native PipeWire DSP) — reproduced via <a href="../toolkit/bench/generate-perf-charts.py"><code>toolkit/bench/generate-perf-charts.py</code></a>.</em></p>
</div>

## Current Measured Baseline (`7.2.11-nf-va48-a73` Clang ThinLTO + Clang IR PGO+`0005` `Mesa 26.3.1` + Deep Frontiers `M8`, 2026-12-05)

Subsequent C++20 rewrites, idle polling elimination, fan-curve tuning, `kaccess` removal, `duo-irq-affinity` peripheral IRQ isolation, lean Clang 21.1.8 ThinLTO **`7.2.11-nf-va48-a73`** (`0` dead `paciasp` NOPs, `+COMPAT_VDSO`, `48-bit VA` + `phase2b.dtb` `C4-1`/`C1-5`/`C2-5`), **Clang IR PGO + ThinLTO + Safe ICF + `DT_RELR` + `0005` (`ir3 /3` + Turnip tile-hoist) `Mesa 26.3.1`** (`.text -5.3%/-10.2%`, `.rela.dyn -94.5%`, `THREAD128` + `FP16` + `bandwidth` + `0004` `A6XX_2D` direct scanout), **`FEX-2612` `2 MiB` PMD-aligned `CodeBuffer` & `LookupCache`** (`+6.3%` CPU / `-15%` FF6 p99), **3-band native PipeWire C biquad speaker DSP** (`-79%` BUSY, zero LV2, `0.0us` suspended idle/USB-C bypass), per-game **`fexTso` ledger**, Cortex-A73 native ARM64EC `DXVK 2.7.1` (D3D8/9/10/11) + 32-bit `dxvk-2.7.1/x32` + `--gpu wined3d-vk` + `vkd3d-proton v2.14.1` (D3D12), `L5-V4` Balanced `2016 MHz` quiet boost, `L2-V1` `libduo_winetopo.so` A53 async offload, and **`16` Tier 1 native ARM64 engines** (`OpenMW 0.49.0`, `DevilutionX 1.5.5`, `GZDoom g4.14.2` `gles2` `263.6 FPS`) superseded all earlier baselines (full machine-readable snapshots in [`cpu_post_deep.json`](benchmarks/cpu_post_deep.json), [`cpu_post_all6.json`](benchmarks/cpu_post_all6.json), [`pmu_flame_report.md`](benchmarks/pmu_flame_report.md), [`cpu_post_phase2b.json`](benchmarks/cpu_post_phase2b.json), and [`system_post_phase2b.json`](benchmarks/system_post_phase2b.json), plus reports in [GLOBAL_PERFORMANCE_LAB.md](GLOBAL_PERFORMANCE_LAB.md), [CPU_ARCHITECTURE_OPTIMIZATION_LAB.md](CPU_ARCHITECTURE_OPTIMIZATION_LAB.md), [CPP-DAEMONS-AND-EFFICIENCY.md](benchmarks/CPP-DAEMONS-AND-EFFICIENCY.md), [FINAL-QUALITY-AUDIT.md](benchmarks/FINAL-QUALITY-AUDIT.md), and [IDLE-EFFICIENCY-AND-THERMALS.md](benchmarks/IDLE-EFFICIENCY-AND-THERMALS.md)):

| Metric | Early Python Baseline | Current Measured (`M8` Deep Frontiers, `2026-12-05`) | Delta |
|---|---:|---:|---|
| **Always-on Duo daemons RSS / PSS** | `59.6 MiB` RSS (`55 MiB` PSS, Python 3) + `kaccess` `27 MiB` | **`14.50 MiB` RSS / `2.57 MiB` unique PSS** (C++20, `0` idle Python, `kaccess=0`) | **`-75.7%` RSS / `-95.3%` unique PSS** |
| **PipeWire Speaker DSP (`90-duo-loudness.conf`)** | `lsp-plugins-lv2` (`472–540 µs` @ 1024 / `187–211 µs` @ 256, `4.0–8.0%` CPU) | **3-band native PipeWire `builtin` C biquads (`103–112 µs` @ 1024 / `36–48 µs` @ 256, `2.1–4.2%` CPU, `0.0us` suspended idle & USB-C bypass, `0` xruns)** | **`-79%` BUSY / `-47%` CPU / `0%` LV2** |
| **`InputPlumber 0.85.0` settled idle** | `~4.4%` 1-core / `451.2 ctx/s` | **`0.000%` CPU / `0.00 ctx/s`** (all 8 threads) | **`-100%`** (`0004-zero-idle-poll.patch`) |
| **`pwmfan` (`duo-fan`) at idle & Balanced** | `4,516 RPM` / `162.8` GPIO IRQs/s | **`0 RPM` (`51.9 °C` CPU / `50.6 °C` GPU)** · **`L5-V4` Balanced `2016↔1804 MHz` quiet boost (`+4.95%` burst @ `pwm=0`, `PWM 62 <= 80`)** | **Silent idle · zero whine** |
| **`IRQ 11` (`arch_timer`) settled idle** | `452.9 /s` | **`75.3 /s`** *(down from `88.2 /s` `EXP-17` & `151.7 /s` Goal 11)* | **`-83.4%`** (`-14.6%` vs `EXP-17`) |
| **Full Cortex-A73 `4–7` OS/IRQ/Workqueue Isolation** | Mixed `0-7` (14 `system.slice` + 21 user bg PIDs, 116 IRQs, `ff` workqueues) | **`0` `system.slice` PIDs, `0` user bg PIDs, `0` peripheral SPIs (`53` pinned), `0` unbound `kworker/u*`, `11/11` workqueues `0f`, `48/48` movable kthreads on A53 `0–3`**, `uclamp.max=40` (`-105 mW`) | **`-62.9%`** A73 wakeup (`486.8→180.5 µs`), **`-90.0%`** `nivcsw`, **`0`** PipeWire xruns |
| **Kernel + initrd boot / Verification Gates** | `17.957 s` (`39-bit VA`) | **`2.760 s`** (`6.51×`) · **`7.2.11-nf-va48-a73` Clang ThinLTO** (`0` `paciasp`, `-74.3%` modules) · **`23/23` Health + `52/52` Persistence PASS** | `tainted=0`, `/mnt/boot` `ro`, `0` GPU/SMMU/Venus faults |
| **Global Fullscreen Direct Scanout (`Mesa 26.3.1` `0004` `A6XX_2D`)** | KWin `AR30` GPU rotation (`19–67%` KWin GPU) | **`plane-0` `XR24`/`XB24` UBWC direct scanout (`0.00–0.28%` KWin GPU)** (`ARMSX2` `0.00%`, `Vita3K` `0.28%`, `Azahar` `0.00%`, `PPSSPP` `0.00%`, `FF6` QSEED3 `0.20%`, `mpv` `0.00%`) | **`-99–100%` KWin GPU** (`0` double-rotation on `RetroArch`/`PPSSPP`) |
| **1080p Hardware Video (`libmpv2` `waylandvk` + `/etc/mpv/mpv.conf`)** | Software decode / `855` VO drops @ `1080p60` (`EXP-17` GLES) | **`1080p30` `30.00 FPS` (`0` drops, Venus HW, `4.79%` KWin CPU)** · **`1080p60` `60.00 FPS` med (`0` dec / `0` VO drops)** · **BOTH `plane-0` `XR24` UBWC `0.00%` KWin GPU, `0 RPM` cold** | **`-100%` `1080p60` drops · `0.00%` KWin GPU · `-37.5%` KWin CPU** |
| **Full-System Gaming, ARM64EC & Retro (`Balanced`)** | Old Bal `29.5` FF6 / `10.8` duobench (`3,991 ms` init) / `65.4` D3D9 / `41.7–52.6%` PSP / `48.2–51.1%` 3DS GPU | **`3DMark` Max `15,927` (`Gfx 16,799`, `Phys 13,481` / `42.80 FPS`) / Bal `15,556` (`Gfx 16,818`, `GT1 73.55 / GT2 72.70`, `PWM 62`!)** · **`duobench_d3d11` `25.35/25.37` (`init 605/610 ms`) / `1200×675 12p` `22.37` (`p99 45.49 ms`)** · **ARM64EC `D3D9 137.1` / `32-bit D3D11 159.1` / `D3D12 2,651 FPS`** · **FF6 `59.61 FPS` med (`XB24` QSEED3)** · **16 Tier 1 ARM64 engines (`GZDoom gles2 263.6`, `OpenMW 173/177`)** · **PPSSPP `59.82` / Azahar `59.81` (`25.08%` GPU) / ARMSX2 `59.98` / Vita3K `60.09/60.06`** | All-time SM6125 records across every subsystem (`0` faults) |

### 6-Way Unified CPU Pipeline & Cross-System Scorecard (`PRE → Industry → Novel → Phase 2B → All-6 → Deep Frontiers M8`, 2026-12-05)

End-to-end 6-stage CPU architecture audit, 30 industry interventions (`C1-1`..`C6-5`), 18 novel SM6125 interventions (`N1-1`..`N6-3`), 3 Phase 2B Boot/DTB unlocks (`C4-1`, `C1-5`, `C2-5`), the 6 Silicon Levers (`All-6`), and **Deep Frontiers (`M8`)** (`Easy #1` 3-band native PipeWire C biquad DSP, `Easy #2` per-game `fexTso` ledger, `Complex #1` `FEX-2612` `2 MiB` PMD `CodeBuffer` + `LookupCache`, `Complex #2` Clang 21.1.8 IR PGO + ThinLTO + Safe ICF + `DT_RELR` `Mesa 26.3.1`, `Complex #3` `0005` `ir3 /3` + Turnip tile-hoist, `Complex #4` 32-bit WOW64 `dxvk-2.7.1/x32` + `--gpu wined3d-vk`, `Complex #5` `16` Tier 1 native ARM64 engines) verified on `10.55.0.1` (`verify-global-persistence.sh` **`PASS=52 FAIL=0`**, `duo-health-check.sh` **`PASS=23 WARN=0 FAIL=0`**, `apply-global-defaults.sh --validate-only` **PASS**, `tainted=0`, `/mnt/boot` `ro`, `0` GPU/SMMU faults) via identical 2-iteration [`toolkit/bench/cpu-full-suite.sh`](../toolkit/bench/cpu-full-suite.sh) runs ([`cpu_pre_baseline.json`](benchmarks/cpu_pre_baseline.json) → [`cpu_post_optimized.json`](benchmarks/cpu_post_optimized.json) → [`cpu_post_novel.json`](benchmarks/cpu_post_novel.json) → [`cpu_post_phase2b.json`](benchmarks/cpu_post_phase2b.json) → [`cpu_post_all6.json`](benchmarks/cpu_post_all6.json) → [`cpu_post_deep.json`](benchmarks/cpu_post_deep.json); complete A/B decision tables in [**`docs/CPU_ARCHITECTURE_OPTIMIZATION_LAB.md`**](CPU_ARCHITECTURE_OPTIMIZATION_LAB.md) §8–§9):

| Category / Stage | Metric | PRE (`f86e01d`) | Industry (`91c82fe`) | Novel (`5ca184d`) | Phase 2B (`c89e400`) | All-6 (`va48-a73`) | **Deep Frontiers (`M8`)** | **Total Gain (vs PRE)** |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| **Suite** | Total 6-Stage + 3DMark Wall Time (`s`) | `492.74` | `435.93` | `426.85` | `319.94` | `320.43` | **`312.83`** ★ | **`-36.5%`** (`0` faults) |
| **S1+S2** | **Ptr-Chase `2 / 16 / 64 MB` (Automatic)** | `214.7 / 328.1 / 382.8 ns` | `211.8 / 297.6 / 322.0` | `195.0 / 272.9 / 274.1` | `106.4 / 144.4 / 148.0` | `106.2 / 144.3 / 147.9` | **`105.9 / 144.3 / 147.9 ns`** ★ | **`-50.7 / -56.0 / -61.4%`** |
| **S1 IPC** | `Int ALU 4T` · `SGEMM-128 4T` · **`CRC32+ARX 4T`** | `3,874` · `17.42 G` · `1,396 MB/s` | `3,865` · `17.28 G` · `4,290` | `3,860` · `17.25 G` · `4,163` | `4,015` · `17.84 G` · `5,093` | `3,987` · `18.02 G` · `5,075` | **`3,996` · `17.92 G` · `5,158 MB/s`** ★ | **`+3.2%` · `+2.9%` · `3.70×`** |
| **S2 VM** | **Anon Page Fault `64 MB` `1T` / `4T` (`K/s`)** | `29.4` / `78.1` (`558`/`210 ms`) | `289.3` / `875.8` | `1,949.3` / `2,068.7` | `2,251.9` / `2,155.3` | `2,244.0` / `2,156.5` | **`2,342.3` ★ / `2,320.2` ★** | **`79.7×`** / **`29.7×`** |
| **S2 Zram** | **LZ4 `32 MB` Comp / Decomp · `zstd 1T` Decomp / `4T` Comp** | `112.3` / `101.9` · `187.2` / `117.1` | `207.7` / `494.6` · `270.9` / `228.5` | `212.3` / `503.5` · `268.0` / `187.7` | `225.3` / `812.4` · `374.6` / `268.8` | `225.2` / `813.8` · `476.3` / `273.8` | **`225.6` / `815.6` · `483.5` / `274.4 MB/s`** ★ | **`2.01×` / `8.00×` · `2.58×` / `2.34×`** |
| **S3 IPC** | **`Pipe 2T` Same** · **`EventFD 8T`** · `8T/4C` Contention | `128.9` · `453.2 µs` · `1,058 M/s` | `129.2` · `49.5` · `1,047` | `129.0` · `54.0` · `1,058` | `7.07` · `11.71` · `1,067` | `6.87` · `12.64` · `1,070.8` | **`6.81` ★ · `10.88 µs` ★ · `1,068.9 M/s`** | **`18.9×` · `41.6×` · `+1.0%`** |
| **S4 Sys** | **`getpid()` Syscall** · `Futex` Same / **Cross** | `28,802 ns` · `64,024` / `16,453 ns` | `28,808` · `64,213` / `16,037` | `28,784` · `64,139` / `16,061` | `236.28` · `2,955` / `7,353` | `235.13` · `3,025` / `7,480` | **`234.84 ns` ★ · `3,016` / `4,910 ns` ★** | **`122.6× (-99.18%)` · `21.2×` / `3.35×`** |
| **S5 Alloc** | `malloc 4T` Small / Med / Mixed · `memcpy 64K / 4M` | `46.6` / `5.37` / `0.181` · `8.01 / 4.53` | `50.4` / `7.69` / `0.222` · `7.94 / 4.95` | `50.1` / `7.38` / `0.220` · `7.84 / 4.83` | `54.1` / `10.77` / `1.501` · `7.96 / 4.89` | `52.2` / `11.05` / `1.524` · `10.04 / 5.13` | **`51.5` / `10.80` / `1.443` · `9.91 / 5.21 GB/s` ★** | **`+10.7%` / `2.01×` / `7.97×` · `+23.7%` / `+15.0%`** |
| **S5 User** | `Python` Startup / **`JSON 5K`** / `SQLite 20K` | `139.3` / `109.8` / `211.2 ms` | `123.2` / `67.1` / `162.5` | `111.5` / `62.8` / `153.8` | `68.4` / `54.1` / `143.9` | `67.8` / `54.5` / `144.7` | **`68.4` / `53.8` ★ / `145.9 ms`** | **`-50.9%` / `-51.0%` / `-30.9%`** |
| **S6 JIT** | **`Box64 0.4.5`** (`s=3` / `mt4`) · `FEX-2612` (`2M PMD`) | `2107.2` (`536.7`) · `mt4 608.7 ms` | `2049.5` (`524.9`) · `594.6` | `2013.8` (`497.6`) · `573.9` | `1981.7` (`480.2`) · `504.8` | `1983.3` (`480.8`) · `518.6` | **`1975.8` ★ (`479.8` ★) · `518.0` (`TSO=1 +6.3%` A/B)** | **`-6.2%` (`mt4 -10.6%`) · `-14.9%` FEX `mt4`** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Balanced`, `PWM 62`)** | `12,471` (`Gfx 15,709` · `Phys 7,245`) | `12,803` (`15,872` · `7,636`) | `13,308` (`15,546` · `8,851`) | `14,890` (`15,982` · `12,017`) | `14,795` (`16,024` · `11,666`) | **`15,556` ★ (`Gfx 16,818` ★, `GT1 73.55 / GT2 72.70`, `Phys 12,322` ★ @ `PWM 62`)** | **`+24.7%` Overall · `+70.1%` Physics!** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Max 2016/950`)** | `13,221` (`Gfx 15,748` · `Phys 8,468`) | `13,255` (`15,749` · `8,529`) | `13,855` (`15,657` · `9,878`) | `15,297` (`15,950` · `13,382`) | `15,335` (`15,984` · `13,430`) | **`15,927` ★ (`Gfx 16,799` ★, `GT1 73.24 / GT2 72.85`, `Phys 13,481` ★ / `42.80 FPS`)** | **`+20.5%` Overall · `+59.2%` Physics!** |
| **Steam, DSP & Tier 1** | **FF6 (`0.5×`)** · **PipeWire DSP** · **Tier 1 Engines** · **Selftests** | `29.5` FF6 · `lsp LV2` (`540 µs`) · `7` Tier 1 · `-O2` | `59.8` · `LV2` · `10` · `-O3` | `61.8` · `LV2` · `10` · `34.1s` | `60.59` · `LV2` · `10` · `28.1s` | `58.13` · `LV2` · `13` · `11/11` / `9/9` | **`59.61 med` (`XB24` QSEED3) · `-79%` native C biquad (`0.0us` idle) · `16` Tier 1 (`GZDoom 263.6`, `OpenMW 173`) · `11/11` (`617ms`/`3.81ms`) & `9/9`** | **All-time records · `0` faults · `52/52` + `23/23`** |

#### Post-Phase-2B GPU, Boot/Idle, Heavy Retro & Video Refresh ([`system_post_phase2b.json`](benchmarks/system_post_phase2b.json), 2026-12-05)

Live post-Phase-2B (`C4-1`/`C1-5`/`C2-5` + Mesa `26.3.1` `0004` + `uclamp=640`, `0` GPU/SMMU faults) verification of every remaining GPU, OS, emulator, and video metric:

- **GPU / Vulkan / GLES (`950 MHz`, `0` faults):** `vkpeak` FP32 `60.50 / 59.19 GFLOPS`, FP16 `107.13 / 115.53 GFLOPS`, INT16 `56.72 / 59.21 GIOPS`, DP4A `334.79 GIOPS`, **`copy-h2h 5.23 GB/s` (`+13.4%` vs `4.61`)**, **`copy-h2d 5.02 GB/s` (`+10.8%` vs `4.53`)**, **`copy-d2h 0.51 GB/s` (`2.13×` vs `0.24`)**, `copy-d2d 4.37 GB/s`; `vkmark 2025.01` (`1280×720` Wayland `immediate`, `DUO_WSI_PREROTATE=0`, NL-inhibited) **`clear` jumped `601 → 822–851 FPS` (`+36.8–41.6%` via `C4-1` syscalls)**, overall `454` Max / `443` Bal; `glmark2-es2-wayland` (`2400×1250` on-screen `phong`) **`596–610 FPS` (NightLight inhibited)** / **`154 FPS` (NightLight active)**, off-screen 5-scene `390`.
- **OS Boot & Settled Idle (`0 RPM`, `320 MHz` GPU):** `systemd-analyze` kernel + initrd **`2.760 s`** (`-7.2%` vs `2.975 s`, `6.51×` vs `17.957 s`; `graphical.target 27.091 s`), `lscpu` Kryo-260 caches `L1d 384 KiB / L1i 384 KiB / L2 1.5 MiB`, 4 core C++20 daemons **`2.57 MiB` unique PSS (`14.50 MiB` RSS)**, `kaccess=0`, `0` idle Python, settled 10 s idle **`IRQ 11 75.3 /s`** (`-14.6%` vs `88.2 /s`, `-83.4%` vs early), `InputPlumber 0.000% / 0.00 ctx/s`, **`CPU 51.9 °C` (`A73 max 52.2 °C`) / `GPU 50.6 °C`**, `0 RPM`.
- **Heavy Retro & Video (`Balanced 1804/950`, `0` faults):** **PPSSPP** `2×`/`3×` locked **`59.82 FPS`** (`p99 16.75–16.76 ms`, **`59.66/59.69` 1% low**, **`SD 0.01 ms`**, `22.53%/31.09%` GPU, `0.00%` KWin, `190.8 MiB` RSS); **Azahar 3DS** `lenny` `59.88` (`25.87%` GPU, `0.00%` KWin) & `toon_shading` `59.95` (`27.59%` GPU, `0.00%` KWin) — **`-33–34%` total GPU vs `EXP-17`**; **melonDS DS** `60.86/60.34 FPS` (`3.81%` GPU, `0.00%` KWin); **ARMSX2 3.0.1** `59.98` med (`SD 0.20 ms`, **`21.76%` GPU `-35.9%`**, **`0.00%` KWin**, **`6.99%` KWin CPU `-56%`**); **Vita3K r4518** `1×` `60.09` med (`59.15` 1% low, `SD 0.09 ms`, **`19.11%` GPU `-47.2%`**, **`0.28%` KWin `-98.7%`**) & `2×` `60.06` med (`59.15` 1% low, `SD 0.09 ms`, **`46.26%` GPU `-23.3%`**, **`0.28%` KWin `-98.8%`**) on **`XB24` UBWC `plane-0`**; **Dreamcast `Flycast`** `0.00%` KWin across `1×`/`OIT`/`2×`; **`1080p30` `libmpv2`** `30.00 FPS` (`0` drops, **`4.79%` KWin CPU `-37.5%`**, `0.00%` KWin GPU, `56.1 °C`) & **`1080p60`** `60.00` med (`0` dec drops, `0.00%` KWin GPU, `59.6 °C`).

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
| `etc/environment.d/60-duo-gpu.conf` | `/etc/environment.d/60-duo-gpu.conf` | Systemd user session defaults: `TU_DEBUG=noconform`, `MESA_SHADER_CACHE_MAX_SIZE=2G`, `MESA_DISK_CACHE_SINGLE_FILE=1`, `MESA_VK_ENABLE_SUBMIT_THREAD=false`, `MALLOC_ARENA_MAX=2`, `FEX_VECTORTSOENABLED=0`, `FEX_MEMCPYSETTSOENABLED=0`, `FEX_MULTIBLOCK=1`, `FEX_MAXINST=500`, `FEX_DYNAMICL1CACHE=0`, `FEX_SMCCHECKS=mtrack`, `FEX_VOLATILEMETADATA=1`, `FEX_SILENTLOG=1`, `FEX_DISABLETELEMETRY=1` |
| `etc/profile.d/duo-gpu.sh` | `/etc/profile.d/duo-gpu.sh` | POSIX `export VAR="${VAR:-default}"` mirror for login shells, SSH, and non-systemd launches |
| `etc/drirc` | `/etc/drirc` | Mesa 26.3.1-verified `<driconf>`: disables `mesa_glthread_app_profile` (`0`) on `msm` for `kwin_wayland`, `godot*`, `nw`, `love`, `mono`/`mono-sgen`, promotes `tu_autotune_algorithm="bandwidth"` globally, and keeps UBWC enabled on D24S8 (`tu_enable_d24s8_border_color_workaround=false`) + `tu_enable_fast_border_color_for_undefined_formats=true` for `DXVK\|vkd3d` on `turnip` |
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
  - Added `/opt/duosteam/arm64-renpy` (**Ren'Py `8.6.2`** + Py2→Wine guard), `/opt/duosteam/arm64-electron` (**Electron `35.7.5`** + unpacked & `app.asar` `.node`→Wine guard), and `/opt/duosteam/arm64-hashlink` (**HashLink `2.0.0`** AArch64 IR-JIT + custom `.hdll`→Wine guard), reproducible via `toolkit/cross/build-tier1-runtimes.sh`. Verified live via **`11/11 PASS`** `duosteam-selftest`, 3 real Wayland/JIT E2E proofs, and `0` regressions on installed Steam titles.

---

## Historical Early Baseline (Pre-C++20 Rewrite)

### Where the memory actually is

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

## duo-fan: the one real waste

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

## Decisions taken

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

## Still on the table (not done)

- **Discover notifier** - 31 MiB PSS for an update badge. Disable with a
  `~/.config/autostart` override (`Hidden=true`) if updates are checked manually.
- **kaccess** - 27 MiB for accessibility shortcuts. Only worth removing if those
  features are unused; the on-screen keyboard does not need it.

These are the two biggest cheap wins left, and neither is ours to break.

## Measured hardware baseline & larger optimization targets (2026-11-26)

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
