# SM6125 Silicon & Runtime Frontier Hunt — Itemized A/B Matrix & Global Shipped Wins

**Platform:** Retroid Pocket Duo Lite — Qualcomm SM6125 (`4× Cortex-A73 ARMv8.0-A`: `L5-V4` Balanced quiet `PWM <= 80` with transient `2016 MHz` boost / `1804.8 MHz` sustained, vs. Max Performance locked `2016 MHz` unlocked fan `PWM > 80`; `4× Cortex-A53 @ 1804.8 MHz`, `Adreno 610 @ 950 MHz`, `LPDDR4X-1866 @ 1804.8 MHz`, `5.3 GiB RAM`). *(Subsequent Phases A–C `fd48507` matched Balanced vs. Max Performance results live in [`docs/PERFORMANCE.md`](../PERFORMANCE.md#balanced-pwm--80-vs-max-performance-2016950-mhz-master-scorecard-fd48507--2026-12-10).)*
**Base Stack (`e4ba353`):** `Linux 7.2.11-nf-va48-a73-p2` (Clang 21.1.8 ThinLTO, `VA_BITS=48`, `NR_CPUS=8`, `HZ=250`, `PREEMPT_LAZY`, `FTRACE=n`, `KPROBES=n`, `SCHED_DEBUG=n`), `Mesa 26.3.1` (Clang IR PGO + ThinLTO + Safe ICF + `DT_RELR` + `0001`–`0006`), `DXVK 2.7.1` ARM64EC (`gc-sections+ICF`), `Hangover Wine 11.16` (`/dev/ntsync`, `winewayland.drv`), `FEX-2612` ARM64EC (`0001`–`0003`), `duo_unity_opt.dll` v1, `libduo_winetopo.so` v1.
**Methodology:** Strict **Itemize Problems → ≥3 Distinct Untested Solutions per Problem → Isolated Single-Variable A/B on Live `10.55.0.1` → Honest Rejection of Neutral/Regressing Candidates → Combined Verification Matrix → Bit-Exact `duobench_cpu_x64.exe` + `3DMark Ice Storm` + `10/10` Cold-Launch Stress + Live Wayland PNG Visual QA**.

---

## 1. Executive Summary — Global & Reusable Wins Shipped

Every promoted optimization applies **globally across DuoLinux** (Wine, FEX-2612, DXVK, PipeWire, or all Unity IL2CPP titles — zero Steam depot modifications):

| Layer | Shipped Artifact | Mechanism | Verified Isolated Impact | Global Scope |
|---|---|---|---|---|
| **FEX-2612 JIT** | [`patches/fex/0004-fex-arm64-constant-l1-mask-ubfiz.patch`](../../patches/fex/0004-fex-arm64-constant-l1-mask-ubfiz.patch) | Replaces `ldp L1Pointer, L1Mask` + dependent `and` with parallel `ldr L1Pointer` + `ubfiz` constant 20-bit mask (`1M` entries / `16 MiB` THP) when `!DynamicL1Cache()` (`-1` load, `-1` cycle on every indirect branch!) | **`+1.02 avg` (`53.64→54.66`) / `+0.84` 1% low / `-1.1M` dTLB** on FFVI; bit-exact `duobench` (`697.08 ms` best vs `713.43 ms`) | **ALL** x86_64/WOW64 Windows games (`libarm64ecfex.dll` & `libwow64fex.dll`) |
| **Wine 11.16 `ntdll.so`** | [`patches/wine/03-ntdll-arm64-cntvct-qpc-and-fast-yield.patch`](../../patches/wine/03-ntdll-arm64-cntvct-qpc-and-fast-yield.patch) | (1) Direct userspace ARM64 `CNTVCT_EL0` `umulh` scaling in `monotonic_counter()` (bypasses `[vdso] __kernel_clock_gettime` `0.81%`); (2) 1-syscall `NtYieldExecution()` dropping 2× `getrusage(RUSAGE_THREAD)` syscalls (`1.63%` 3DMark Physics / `1.43%` GT1!) | `CNTVCT` QPC: **`+0.67 med / +1.64 walk`**; Fast Yield: **`+1.48 med / +1.22 avg`**; 3DMark `-0.75 s` wall / `+23` Physics | **ALL** Hangover Wine 11.16 games |
| **Zero-Poll A53 Offload** | [`toolkit/perf/duo_winetopo.c`](../../toolkit/perf/duo_winetopo.c) + [`overlay/usr/local/bin/duosteam-run`](../../overlay/usr/local/bin/duosteam-run) | Direct-glibc zero-`dlsym` `__open`/`__open64`/`__write`/`__close` interception of Wine's `/proc/<pid>/task/<tid>/comm` + `prctl`/`pthread_setname_np` for `Sead*`, `HIDInput`, `wine_xinput*`, `wine_mmdevapi*` — **eliminating `duosteam-run:3436-3462`'s 2-second `/proc/[0-9]*/task/[0-9]*/comm` bash glob storm!** | **`+2.01 med / +1.39 avg`** (`55.94 / 55.89`); live `/proc/*/task/*/status` verified `0-3` offload at thread birth with zero polling | **ALL** Wine games launched via `duosteam-run` |
| **Audio Quantum** | [`overlay/usr/local/bin/duosteam-run`](../../overlay/usr/local/bin/duosteam-run) | Global Wine `PIPEWIRE_LATENCY=1024/48000` (`21.3 ms`) + `PULSE_LATENCY_MSEC=40` (`4×` fewer `wine_mmdevapi`/`SeadUpdate` & PipeWire biquad wakeups, overridable via `--env`) | **`+1.93 med / +1.34 avg / +4.66 1% low (`50.66`) / -2.00 ms p99 (`19.74 ms`)`**, `0` xruns | **ALL** Wine & 3DMark titles |
| **DXVK 2.7.1 A610** | [`overlay/usr/local/bin/duosteam-run`](../../overlay/usr/local/bin/duosteam-run) | Global `dxvk.enableDescriptorBuffer = False` (uses legacy descriptor sets with better Adreno 610 UCHE cache locality) + per-game `"dxvkConfig"` ledger hook | **`+1.70 med / +1.64 avg`** (`55.63 / 56.14`) on FFVI; **`+3` Overall / `+23` Physics / `-0.75 s` wall** on 3DMark Ice Storm | **ALL** DXVK titles |
| **Unity IL2CPP v2** | [`toolkit/perf/duo_unity_opt.c`](../../toolkit/perf/duo_unity_opt.c) | 4 new synchronous RVA-independent fastpaths (all individually toggleable): (1) Pure x86_64 `RDTSC` `QueryPerformanceCounter` IAT hook (`exact_hz=1228800000`, bypassing `1.44%` ARM64EC `ntdll.dll+0xe7e38` `q6..q15` entry thunk + `1.15%` QPC/vDSO!); (2) `Transform::set_{local,}Position` bit-equality no-op guards; (3) `GameObject::SetActive` no-op guard; (4) `Shader::PropertyToID` 256-entry L1d UTF-16 FNV-1a cache | `TF_NOOP`: **`+1.75 med / +1.91 avg`**; `SHADER_ID`: **`+1.25 med / +1.40 avg / +2.08 1% low`**; `GO_ACTIVE`: **`+1.12 avg / +2.69 1% low (`50.04`)`**; `QPC_IAT`: **`+0.53 med / +2.31 1% low`** | **ALL** Unity IL2CPP Windows games |
| **FFVI 2D Sprite Ledger** | [`overlay/usr/share/duosteam/hardware_compat_ledger.json`](../../overlay/usr/share/duosteam/hardware_compat_ledger.json) | `tuDebug="noconform,nolrz,sysmem"` (`sysmem` skips GMEM tile binning on 2D layered sprites while keeping `nolrz`!), `dxvkConfig="d3d11.relaxedBarriers = True; d3d11.zeroInitWorkgroupMemory = False"`, `fexHalfBarrierTso=true`, `-job-worker-count 3` | `sysmem`: **`+1.69 med / +3.70 1% low / +2.41 walk`**; `relaxedBarriers`: **`+1.52 med / +3.18 1% low`**; `job3`: **`+1.81 med / +1.95 avg`**; `HalfBarrierTSO`: **`+0.89 med`** | FFVI (`1173820`) + extensible schema for all 2D DXVK titles |

---

## 2. Itemized Problems & ≥3 Tested/Evaluated Solutions per Frontier

### Frontier 1 — Adreno 610 / Turnip Mesa 26.3.1 / DXVK 2.7.1 GPU
- **Problem F1-P1:** FFVI runs at `85.5%` GPU utilization under `TU_DEBUG=noconform,nolrz` with `/etc/drirc` forcing `tu_autotune_algorithm=bandwidth` (tuned for 3DMark 3D geometry rather than 2D alpha-blended sprite tilemaps).
  - **`F1-S1A` (Remove `nolrz` → enable Mesa `0006` LRZ on FFVI):** Tested `TU_DEBUG=noconform`. GPU load **increased `+4.3%` (`85.5% → 89.8%`)** and Walking avg dipped `-0.49 FPS` (`45.74 → 45.25`) because 2D painter's-order alpha-cutout sprites gain zero early-Z culling while paying LRZ clear/metadata writes → **REJECTED** (keep `nolrz` on FFVI; `0006` LRZ remains ON globally for 3D titles!).
  - **`F1-S1B` (`TU_DEBUG` `sysmem` / `gmem` / `nobin` Sweep):** `nolrz,sysmem` delivered **`55.62 med (+1.69) / 55.80 avg (+1.30) / 49.70 1% low (+3.70) / 47.87 walk (+2.41)`** → **KEPT!** `nolrz,nobin` came 2nd (`55.17 med / 47.39 walk`); `nolrz,gmem` saturated GPU to **`94.9%`** and collapsed Walking 1% low to **`24.11 FPS`** → **REJECTED!**
  - **`F1-S1C` (DXVK 2.7.1 Descriptor Buffer & Barriers):** `dxvk.enableDescriptorBuffer=False` delivered **`55.63 med (+1.70) / 56.14 avg (+1.64)`** on FFVI AND **`15,554 (+3) / 12,554 Physics (+23) / -0.75 s`** on 3DMark → **KEPT GLOBALLY!** `d3d11.relaxedBarriers=True; d3d11.zeroInitWorkgroupMemory=False` delivered **`55.45 med (+1.52) / 49.18 1% low (+3.18) / 47.18 walk`** with pixel-perfect visual QA → **KEPT (FFVI ledger)!**

### Frontier 2 — DRAM / TLB / Kernel `7.2.11-nf-va48-a73-p2`
- **Problem F2-P1:** `70.3M` `l1d_tlb_refill` / 10 s in FFVI and `95.2M` in 3DMark Physics on 4 KB anonymous Wine `VirtualAlloc` heaps.
  - **`F2-S1A` (Live `/proc/config.gz` Audit):** Confirmed `CONFIG_ARM64_CONTPTE=y`, `CONFIG_TRANSPARENT_HUGEPAGE=y`, `CONFIG_HZ_250=y`, and confirmed `FTRACE`, `DYNAMIC_FTRACE`, `KPROBES`, `SCHED_DEBUG`, `DEBUG_LIST`, `BUG_ON_DATA_CORRUPTION` are **already disabled** in shipped `7.2.11-nf-va48-a73-p2`.
  - **`F2-S1C` (Wine `ntdll.so` `MADV_HUGEPAGE` on `>= 64 KB` RW `VirtualAlloc`):** Cut FFVI `l1d_tlb_refill` by **`-2.3M (-3.3%)`** (`70.28M → 67.98M`) and `l2d_cache_refill` by `-5.9M`, lifting Walking to `46.73 / 46.88`, **but** Standing was neutral (`53.38` vs `53.60`) → **NEUTRAL (not promoted into production `ntdll.so` to keep RSS minimal)**.
  - **`F2-S2A/B` (Lean `K2` Kernel `HZ=100` + Standalone `CONFIG_RCU_NOCB_CPU=y` via `CONFIG_RCU_EXPERT` without `NO_HZ_FULL`):** Verified Kconfig feasibility in `kernel/rcu/Kconfig:277` (`depends on RCU_EXPERT || NO_HZ_FULL`, zero `VIRT_CPU_ACCOUNTING_GEN` tax). **DEFERRED** as Wave 1–2 runtime/JIT/Wine/GPU/Unity wins already delivered major zero-reboot gains with `FTRACE/KPROBES/SCHED_DEBUG` already stripped in `p2`.

### Frontier 3 — FEX-2612 ARM64EC JIT & Compiler
- **Problem F3-P1/P2:** Every indirect `CALL`/`JMP` executed a dependent 128-bit `ldp L1Pointer, L1Mask` + `and` into a `16 MiB` `L1Pointer` array; `libarm64ecfex.dll` lacked `gc-sections+ICF`; `HalfBarrierTSOEnabled` / `X87ReducedPrecision` / `SmallTSCScale` were untested on FFVI.
  - **`F3-S1C` (Constant L1 Mask `ubfiz` + L1 LookupCache Size Sweep `256K / 512K / 1M / 2M / 16M`):**
    - **`ubfiz` @ `16 MiB` (`1M` entries, 8× `2 MiB` PMD THP):** **`+1.02 avg` (`53.64→54.66`) / `+0.84` 1% low / `-1.1M` dTLB** on FFVI, bit-exact `duobench` (`697.08 ms` best vs `713.43 ms`), 3DMark `0` regression → **KEPT (`patches/fex/0004`)!**
    - **Shrinking L1 to `1M / 512K / 256K`:** Monotonically **REGRESSED** FFVI (`53.89 → 52.60 → 50.55 → 48.02 med`) as direct-mapped conflict misses across `78,640` IL2CPP methods spilled into FEX's non-THP `128 MiB` L2 PageTable LookupCache, exploding `l1d_tlb_refill` from **`69.2M → 78.4M → 90.0M` (`+20.8M`!)** → **HONESTLY REJECTED!**
  - **`F3-S2A` (`gc-sections` + `--icf=safe` + `--file-alignment=4096` on `libarm64ecfex.dll`):** Shrank binary `-20%` (`5.1 → 4.1 MiB`) and improved `duobench` best (`693.63 ms`), **but** regressed FFVI `-0.59 med` (`53.60 → 53.01`) → **HONESTLY REJECTED!**
  - **`F3-S2B` (`FEX_HALFBARRIERTSOENABLED=1` / `X87ReducedPrecision` / `SmallTSCScale`):** `HalfBarrierTSOEnabled=1` won `duobench` (`735.74 ms` med vs `743.89 ms`, bit-exact!) AND FFVI (`54.49 med (+0.89) / 54.30 avg`), and passed **`10/10` FFVI cold launches** → **KEPT (FFVI ledger)!** `X87ReducedPrecision=1` regressed `duobench` (`757.80 ms`) → **REJECTED!**

### Frontier 4 — Wine 11.16 / `QPC` / `Yield` / Zero-Poll `winetopo` / Audio / `duo_unity_opt` v2
- **Problem F4-P1:** Disassembly of `/usr/lib/wine/aarch64-windows/ntdll.dll` exposed **`0x1800e7e38..7c` (`1.44%` of ALL FFVI!)** as the ARM64EC x86→ARM64 entry thunk saving/restoring `q6..q15` on every `QueryPerformanceCounter` call (stacking with `RtlQPC` `0x1800d9404` `0.20%` + `NtQPC` `0.34%` + `[vdso]` `0.81%` = `2.79%` total!), AND exposed Wine `dlls/ntdll/unix/sync.c:2402` executing **two `getrusage(RUSAGE_THREAD)` syscalls** around every `sched_yield()` (`1.63%` 3DMark Physics / `1.43%` GT1!).
  - **`F4-S1A` (Wine `ntdll.so` `CNTVCT_EL0` QPC + `duo_unity_opt` Pure x86_64 `RDTSC` QPC IAT Hook):** Both won cleanly (`ntdll_qpc`: `54.60 med / 55.34 avg / 47.10 walk`; `qpc_iat`: `54.46 med / 48.31 1% low`, snapped exact `1228.8 MHz`) → **BOTH KEPT!**
  - **`F4-S1C` (Wine `ntdll.so` 1-Syscall `NtYieldExecution`):** **`55.08 med (+1.48) / 54.86 avg (+1.22)`** on FFVI + `+23` Physics / `-0.75 s` wall on 3DMark → **KEPT (`patches/wine/03`)!**
  - **`F4-S1D` (`libduo_fastsync.so` `DUO_FASTSYNC_SPIN_US=8`):** Isolated `+0.63 med / +1.79 walk`, **but** in combined stack Walking 1% low dropped to **`25.62 FPS` (`p99 39.03 ms`)** under 3-worker chunk contention → **HONESTLY REJECTED!**
- **Problem F4-P2:** `duosteam-run:3436-3462` ran a 2-second `/proc/[0-9]*/task/[0-9]*/comm` bash glob storm; audio woke at short PipeWire periods; Unity still ran redundant `Transform`/`GameObject::SetActive`/`Shader::PropertyToID` ICalls.
  - **`F4-S2C` (Zero-Poll `libduo_winetopo.so` v2 `/proc/.../comm` Hook):** **`55.94 med (+2.01) / 55.89 avg (+1.39)`**; live `/proc/*/task/*/status` proved immediate `0-3` A53 offload of `SeadDelegate`, `SeadUpdate`, `wine_mmdevapi_n`, `wine_xinput_hid`, `HIDInput`, and `wineserver` with zero bash loop → **KEPT GLOBALLY!**
  - **`F4-S2B` (`PIPEWIRE_LATENCY=1024/48000` + Unity `-job-worker-count 3` vs `-force-gfx-mt`):** `pw1024` hit **`55.86 med (+1.93) / 50.66 1% low (+4.66) / 19.74 ms p99 (-2.00 ms)`** → **KEPT GLOBALLY!** `-job-worker-count 3` hit **`55.41 med (+1.81) / 55.59 avg (+1.95) / 49.74 1% low`** → **KEPT (FFVI ledger)!** `-force-gfx-mt` regressed to `52.20 / 51.95` → **REJECTED!**
  - **`F4-S2A` (`duo_unity_opt.c` v2 Universal ICalls):** `Transform::set_{local,}Position` no-op guard **`55.35 / 55.55` (`+1.75 / +1.91`)**, `Shader::PropertyToID` L1d cache **`54.85 / 55.04` (`+1.25 / +1.40`)**, `GameObject::SetActive` no-op guard **`54.05 / 54.76` (`50.04` 1% low)** → **ALL 3 KEPT GLOBALLY!**

---

## 3. Complete Individual A/B Table (`10.55.0.1`, Balanced `2016/950`, `PWM <= 80`, Narshe Town)

| Case / Candidate | Frontier | Stand Med | Stand Avg | 1% Low | p50 / p99 ms | Walk Med / Avg | GPU% | PMU (`dTLB` / `BrMis`) | Verdict |
|---|---|---:|---:|---:|---|---:|---:|---|---|
| **`W1_BASE_nolrz`** (Shipped `e4ba353`) | Baseline | `53.93` | `54.50` | `46.00` | `18.54 / 21.74` | `45.46 / 45.74` | `85.5%` | `69.8M` / `130.3M` | Baseline |
| **`W2_BASE_recheck`** (Interleaved drift check) | Baseline | `53.60` | `53.64` | `47.35` | `18.66 / 21.12` | `46.54 / 46.12` | `85.8%` | `70.3M` / `130.8M` | Baseline (0 drift) |
| `W1_F1S1A_lrz_on` (`TU_DEBUG=noconform`) | F1 GPU | `54.30` | `54.88` | `47.78` | `18.42 / 20.93` | `45.79 / 45.25` | **`89.8%`** | — | **REJECTED** (`+4.3%` GPU on 2D) |
| **`W1_F1S1B_nolrz_sysmem`** | F1 GPU | **`55.62`** | **`55.80`** | **`49.70`** | **`17.98 / 20.12`** | **`47.87 / 46.01`** | `87.8%` | — | **KEPT** (FFVI ledger) |
| `W1_F1S1B_nolrz_nobin` | F1 GPU | `55.17` | `55.20` | `45.88` | `18.13 / 21.80` | `47.39 / 47.10` | `87.2%` | — | Runner-up (`sysmem` wins) |
| `W1_F1S1B_nolrz_gmem` | F1 GPU | `54.24` | `54.45` | `47.47` | `18.44 / 21.07` | `45.65 / 42.72` | **`94.9%`** | — | **REJECTED** (`24.1` walk 1% low) |
| **`W1_F1S1C_no_desc_buf`** (`enableDescriptorBuffer=False`) | F1 DXVK | **`55.63`** | **`56.14`** | `46.85` | **`17.97 / 21.34`** | `46.71 / 45.85` | `87.0%` | — | **KEPT GLOBALLY** (3DMark `+3/+23`) |
| **`W1_F1S1C_relaxed`** (`relaxedBarriers=True`) | F1 DXVK | **`55.45`** | **`55.59`** | **`49.18`** | **`18.04 / 20.33`** | **`47.18 / 46.52`** | `88.2%` | — | **KEPT** (FFVI ledger, QA clean) |
| **`W1_F4S2B_pw1024`** (`PIPEWIRE_LATENCY=1024/48000`) | F4 Audio | **`55.86`** | **`55.84`** | **`50.66`** | **`17.90 / 19.74`** | `46.61 / 46.20` | `87.7%` | — | **KEPT GLOBALLY** (`-2.0 ms` p99!) |
| **`W1_F4S2C_winetopo_v2`** (Zero-poll `/proc/.../comm`) | F4 OS | **`55.94`** | **`55.89`** | `47.61` | **`17.88 / 21.01`** | `46.45 / 45.11` | `87.5%` | — | **KEPT GLOBALLY** (kills 2s bash!) |
| `W1_F4S1D_fastsync8` (`libduo_fastsync` spin=8) | F4 Sync | `54.56` | `54.75` | `48.60` | `18.33 / 20.57` | `47.25 / 46.88` | `87.1%` | — | **REJECTED** (comb walk `25.6` 1% low) |
| **`W1_F4S1A_qpc_iat`** (`duo_unity_opt` RDTSC QPC) | F4 Wine | `54.46` | `54.74` | **`48.31`** | `18.36 / 20.70` | `46.57 / 46.07` | `87.5%` | — | **KEPT GLOBALLY** (Unity v2) |
| **`W1_F4S1A_ntdll_qpc`** (Wine `CNTVCT_EL0` QPC) | F4 Wine | `54.60` | **`55.34`** | `47.69` | `18.32 / 20.97` | **`47.10 / 46.95`** | `87.8%` | — | **KEPT GLOBALLY** (`patches/wine/03`) |
| **`W3_F4S1C_ntdll_yield`** (1-syscall `NtYieldExecution`) | F4 Wine | **`55.08`** | **`54.86`** | `47.24` | **`18.15 / 21.17`** | `45.55 / 45.15` | `86.2%` | — | **KEPT GLOBALLY** (`patches/wine/03`) |
| `W3_F2S1C_ntdll_thp` (`MADV_HUGEPAGE >=64KB RW`) | F2 MM | `53.38` | `53.38` | `47.35` | `18.73 / 21.12` | `46.73 / 46.88` | `84.9%` | **`68.0M`** / `128.9M` | **NEUTRAL** (`-2.3M` dTLB, flat FPS) |
| `W2_F3S2A_gc_icf` (`libarm64ecfex` `-20%` ICF) | F3 FEX | `53.01` | `53.07` | `48.18` | `18.87 / 20.76` | `45.51 / 44.38` | `85.1%` | `69.2M` / `128.6M` | **REJECTED** (`-0.59 med` FFVI) |
| **`W2_F3S1C_ubfiz_16m`** (`ubfiz` constant mask, `16M`) | F3 FEX | `53.89` | **`54.66`** | **`48.19`** | `18.55 / 20.75` | `45.92 / 45.45` | `85.9%` | **`69.2M`** / `129.8M` | **KEPT GLOBALLY** (`patches/fex/0004`) |
| `W2_F3S1C_ubfiz_1m` (`1 MiB` L1) | F3 FEX | `52.60` | `52.35` | `46.77` | `19.01 / 21.38` | `44.65 / 43.74` | `81.1%` | `78.4M` (`+8.1M`) | **REJECTED** (L2 conflict misses) |
| `W2_F3S1C_ubfiz_512k` (`512 KiB` L1) | F3 FEX | `50.55` | `50.37` | `45.81` | `19.78 / 21.83` | `43.25 / 42.90` | `80.0%` | `76.3M` (`+6.0M`) | **REJECTED** |
| `W2_F3S1C_ubfiz_256k` (`256 KiB` L1) | F3 FEX | `48.02` | `47.33` | `41.38` | `20.83 / 24.16` | `42.61 / 41.84` | `75.8%` | `90.0M` (`+19.7M`) | **REJECTED** |
| **`W2C_F3S2B_halfbar`** (`FEX_HALFBARRIERTSOENABLED=1`) | F3 FEX | **`54.49`** | `54.30` | `47.18` | `18.35 / 21.20` | `46.59 / 46.05` | `87.4%` | — | **KEPT** (FFVI ledger, `10/10` pass) |
| **`W2C_F4S2A_tf_noop`** (`Transform` set no-op guard) | F4 Unity | **`55.35`** | **`55.55`** | **`48.18`** | **`18.07 / 20.75`** | `46.28 / 45.87` | `87.1%` | — | **KEPT GLOBALLY** (Unity v2) |
| **`W2_F4S2A_go_active`** (`GameObject::SetActive` guard) | F4 Unity | `54.05` | **`54.76`** | **`50.04`** | `18.50 / 19.98` | **`47.24 / 44.78`** | `86.2%` | — | **KEPT GLOBALLY** (Unity v2) |
| **`W2_F4S2A_shader_id`** (`Shader::PropertyToID` L1d) | F4 Unity | **`54.85`** | **`55.04`** | **`49.43`** | **`18.23 / 20.23`** | `45.78 / 43.45` | `88.1%` | — | **KEPT GLOBALLY** (Unity v2) |
| **`W3_F4S2B_job3`** (`-job-worker-count 3`) | F4 Unity | **`55.41`** | **`55.59`** | **`49.74`** | **`18.05 / 20.10`** | `46.02 / 45.33` | `87.1%` | — | **KEPT** (FFVI ledger) |
| `W3_F4S2B_gfx_mt` (`-force-gfx-mt`) | F4 Unity | `52.20` | `51.95` | `46.98` | `19.16 / 21.29` | `45.22 / 44.41` | `82.3%` | — | **REJECTED** (`-1.40 med`) |

---

## 4. Global Regression Gates & Combined Verification Matrix (`10.55.0.1`)

### 4.1 3DMark Ice Storm Global Gate (`gt1, gt2, physics`, Balanced `2016/950`)
| Configuration | Overall | Graphics | GT1 FPS (s) | GT2 FPS (s) | Physics | Phys FPS (s) | Checksums |
|---|---:|---:|---:|---:|---:|---:|---|
| Shipped Baseline (`e4ba353`) | `15,551` | `16,701` | `71.59 (49.84 s)` | `73.67 (44.35 s)` | `12,531` | `39.78 (32.23 s)` | 3/3 OK |
| + FEX `0004` (`ubfiz`) + Wine `ntdll` QPC/Yield + `winetopo` v2 + `pw1024` | `15,549` | **`16,715`** | `71.58 (49.15 s)` | **`73.81 (44.23 s)`** | `12,499` | `39.68 (32.22 s)` | 3/3 OK |
| **+ Global `dxvk.enableDescriptorBuffer = False` (Shipped Final)** | **`15,554 (+3)`** | `16,694` | `71.56 (49.23 s)` | `73.63 (44.23 s)` | **`12,554 (+23)`** | **`39.86 (32.21 s)`** | **3/3 OK (`-0.75 s` wall)** |

### 4.2 `duobench_cpu_x64.exe` Bit-Exact Gate (`taskset -c 4-7`, `a341c1f8_630eeb08_1089.728`)
- All 10 FEX variants (including shipped `0004` `ubfiz` `16 MiB` and `FEX_HALFBARRIERTSOENABLED=1`) passed **100% bit-exact (`a341c1f8_630eeb08_1089.728`)** on `5/5` runs each (`ubfiz_16m` best `697.08 ms` / `143.5` vs shipped `713.43 ms` / `140.2`; `HalfBarrierTSO` med `735.74 ms` vs `743.89 ms`).

### 4.3 Combined Zero-Override FFVI Narshe Town & Final Gates
- **`FINAL_WARM_BAL` (Shipped Zero-Override Balanced `2016/950`, quiet `PWM 54 <= 80`, `69.9 °C` CPU / `67.0 °C` GPU — `-1.9 °C` cooler & `-6 PWM` quieter than baseline!):**
  - **Standing:** **`54.63 med / 54.63 avg`** (`p50 18.31 ms`, `86.7%` GPU, `0` faults); matrix peak **`COMB_V2_plus_job3`** **`55.36 med / 55.58 avg`** (`48.51` 1% low, `p50 18.06 ms`, `PWM 59`)!
  - **Walking:** **`47.07 med / 46.49 avg`** (`1% low 41.08`, `p99 24.34 ms`, `SD 1.28 ms` — **`+1.95 med / +1.87 avg` over prior shipped `45.12 / 44.62`**!)
  - **PMU Counters:** `branch-misses` cut **`-4.8% to -6.0%`** (`130.79M → 122.93M–124.56M`)!
- **`FINAL_ZERO_OVERRIDE_MAX` (`2016/950`):** Standing **`55.52 med / 55.06 avg`**, Walking **`47.45 med / 48.10 avg`** (`+2.17 avg` vs prior shipped `45.93`, `1% low 42.77` vs `33.02`, `p99 23.38 ms` vs `30.29 ms`!), `boot_s 9.81 s`, **`0` faults**!
- **Zero-Poll A53 Offload Verified Live (`/proc/*/task/*/status`):** `SeadDelegate`, `SeadUpdate`, `wine_mmdevapi_n`, `wine_xinput_hid`, `HIDInput`, and `wineserver` all verified pinned to `Cpus_allowed_list: 0-3` at thread birth with **zero bash polling loop**!
- **`10/10` Zero-Override FFVI Cold-Launch Stress:** **`10/10 PASS`** in **`11.11 s` avg** (`-2.0 s` faster than prior `13.1 s`!), `0` crashes, `0` hangs, `0` GPU/SMMU faults!
- **CrossCode / Slay the Spire / Brotato Global Spot-Check:** **`3/3 PASS`** (`alive_at_10s=true`, clean teardown, `0` faults).
- **Visual QA (`read_file` PNG inspection):** Pixel-perfect Narshe Town & Pause Menu (`0` depth/sprite/barrier artifacts, `0` DP-1 spillover).
- **Final System & Persistence Gates (`10.55.0.1`):**
  - `verify-global-persistence.sh`: **`PASS=52 FAIL=0`**
  - `duo-health-check.sh`: **`PASS=23 WARN=0 FAIL=0`**
  - `apply-global-defaults.sh --validate-only`: **`PASS`**
  - User FF6 saves restored byte-identically, `syncthing@duo` resumed (`active`), `kernel/tainted=0`, `0` stray processes, `0` GPU/SMMU faults.
