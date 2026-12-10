# DuoLinux SM6125 CPU Architecture & 6-Stage Optimization Lab

> [!NOTE]
> **Post-M9 Continuation (`2026-12-10`, `fd48507`):** This lab documents Milestones `PRE → M9` (`2026-12-05`, culminating in `15,674` Bal / `16,183` Max 3DMark). Subsequent **Phases A–C** (`Mesa 0007` `DUO_TU_FP16_FS=1`, `TU_AUTOTUNE_ALGO=profiled`, `FEX-2612` `0005..0008`, Wine `03` NEON/`DC ZVA` CRT, `libduo_sched.so` v2, and `dxvk.maxChunkSize=32`) lifted **3DMark Ice Storm** to **`17,268` Balanced (`17,304` peak) / `17,526` Max Performance** and expanded DuoStack selftests to `12/12`. See [**`PERFORMANCE.md`**](PERFORMANCE.md) and [`benchmarks/phase_c_global_steam_runtime_matrix.md`](benchmarks/phase_c_global_steam_runtime_matrix.md) for current production figures.

> **Target Silicon:** Qualcomm Snapdragon 665 (`SM6125` / codename `trinket`, 11 nm LPP) — Heterogeneous 4+4 `ARMv8.0-A` big.LITTLE SoC (`4× Kryo 260 Gold` / Cortex-A73 `cpu4–7` @ `300–2016 MHz` + `4× Kryo 260 Silver` / Cortex-A53 `cpu0–3` @ `300–1804.8 MHz`), no L3 cache, dual-channel `5.3 GiB` LPDDR4X-1866 (`1804 MHz` max BIMC), **Lean `K1` `Linux 7.2.11-nf-va48-a73-p2`** (Clang 21.1.8 ThinLTO `-mtune=cortex-a73`, `NR_CPUS=8`, `NUMA=n`, `KVM=n`, `0` stack canaries, `0` dead `paciasp` NOPs, `VA_BITS=48`, `+COMPAT_VDSO`, `4 KB` base pages, `CONFIG_ARM64_CONTPTE=y`, `PREEMPT_DYNAMIC=lazy`, `EEVDF`, `CONFIG_HZ=250`), `Debian 13 Trixie` (`glibc 2.41-12+deb13u5`).
>
> **Companion Document:** [`docs/GLOBAL_PERFORMANCE_LAB.md`](./GLOBAL_PERFORMANCE_LAB.md) (GPU/Mesa/Display/OS umbrella). This document performs a deep, first-principles audit of **every CPU execution stage** from instruction fetch through binary translation, surveys **open-source** and **closed-source/vendor** engineering practices, evaluates **30 industry interventions (`C1-1`..`C6-5`)**, **18 novel SM6125 silicon-specific interventions (`N1-1`..`N6-3`: 10 KEPT + 8 REJECTED)**, **3 Phase 2B Boot/DTB unlocks (`C4-1`, `C1-5`, `C2-5`)**, **Phase 4: The Final 6 Silicon Levers**, **Phase 5: Final Deep Frontiers (`M8`)**, and **Phase 6: Ceiling-Breaker Investigation (`M9` — Leads A/B/C: Mesa `0006` A610 LRZ + DXVK ICF + FEX/Box64 Ceiling Proof + Lean `K1` Kernel `7.2.11-nf-va48-a73-p2`)** via live empirical A/B testing on `10.55.0.1`, and records the full **7-Way Progression (`PRE f86e01d → Industry 91c82fe → Novel 5ca184d → Phase 2B c89e400 → All-6 → Deep Frontiers M8 → Ceiling-Breaker M9`)** ([`cpu_pre_baseline.json`](benchmarks/cpu_pre_baseline.json) → [`cpu_post_m9.json`](benchmarks/cpu_post_m9.json) + [`system_post_m9.json`](benchmarks/system_post_m9.json)) verified across 2 consecutive clean cold reboots against **`verify-global-persistence.sh` (`PASS=52 FAIL=0`)**, **`duo-health-check.sh` (`PASS=23 WARN=0 FAIL=0`)**, and **`apply-global-defaults.sh --validate-only` (PASS)** (`tainted=0`, `/mnt/boot` `ro`, `0` GPU/SMMU faults).

---

## 1. End-to-End SM6125 CPU Architecture & Information Flow

Every frame, physics step, shader compile, browser layout, or translated x86 instruction traverses **six tightly coupled computational stages** on `SM6125`. A stall in any single stage (e.g., an L2 TLB miss, a BIMC DDR frequency stuck at `547 MHz`, a `621 µs` `cpu-sleep-1-0` collapse, an EL3 `SMC` Spectre v2 trap, a fallback scalar `memcpy`, or an ARMv8.0-A `DMB ISH` barrier inside a JIT block) cascades backward and starves the entire out-of-order pipeline.

### Architectural Pipeline Diagram (Mermaid)

```mermaid
flowchart TD
    S6["Stage 6: Binary Translation & JIT<br/>FEX-2612 ARM64EC / Box64 0.4.5 / Dolphin / ARMSX2 / PPSSPP / Vita3K<br/>(x86/MIPS/PPC/ARMv7 -> ARMv8.0-A, TSO barriers, Fastmem)"]
    S5["Stage 5: Userspace Runtime, libc & Compiler Codegen<br/>glibc 2.41 IFUNCs (MIDR_EL1=0 fallback) / ptmalloc vs jemalloc/mimalloc<br/>Compiler: -O2 vs -O3 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 -flto"]
    S4["Stage 4: Syscall, IPC, Sync & Security Boundary<br/>EL0->EL1 SVC / vDSO / /dev/ntsync / io_uring / futex<br/>Spectre v2 EL3 SMC (SMCCC_ARCH_WORKAROUND_1) / GICv3 IRQs & IPI1 TLB Shootdowns"]
    S3["Stage 3: Kernel Scheduler, DVFS, cpuidle & Preemption<br/>EEVDF (base_slice=1.5ms, HZ=250) / PREEMPT_DYNAMIC (full vs lazy)<br/>qcom-cpufreq-hw OSM schedutil (policy4=1000us bug) / psci_idle (menu vs TEO, 621us C1)"]
    S1["Stage 1: Silicon Core Microarchitecture, Caches & TLB<br/>BIG 4x Cortex-A73 (2-wide decode, 3-wide PRF OoO ~128w, 64K L1i / 32K L1d / 1M L2, 48 L1d/1024 L2 TLB)<br/>LITTLE 4x Cortex-A53 (2-wide in-order, 32K L1i / 32K L1d / 1M L2, 512 L2 TLB)<br/>ARMv8.0-A (no LSE/LRCPC/HAFDBS), CONT_PTE 64KB mTHP (currently OFF)"]
    S2["Stage 2: Memory Fabric, BIMC Interconnect, LPDDR4X & VM/Zram<br/>No L3 Cache -> CCI/Coherent Bus -> qnoc-sm6125 BIMC (qcom-bwmon 1b8e200.pmu)<br/>Dual-Ch LPDDR4X-1866 (547MHz floor <-> 1804MHz peak) / MGLRU (0x1) / zram0 (zstd vs lz4+zstd)"]

    S6 --> S5
    S5 --> S4
    S4 --> S3
    S3 --> S1
    S1 <--> S2
    S5 <--> S1
```

### Microarchitectural Data & Control Flow (ASCII Reference)

```text
+---------------------------------------------------------------------------------------------------+
|                           QUALCOMM SM6125 (SNAPDRAGON 665 / "trinket")                            |
+-------------------------------------------------+-------------------------------------------------+
|     GOLD CLUSTER (CPUs 4-7, capacity=1024)      |     SILVER CLUSTER (CPUs 0-3, capacity=573)     |
|     4x Kryo 260 Gold (ARM Cortex-A73 r0p2)      |     4x Kryo 260 Silver (ARM Cortex-A53 r0p4)    |
|     MIDR_EL1: 0x51af8002  (300 -> 2016 MHz)     |     MIDR_EL1: 0x51af8014  (300 -> 1804.8 MHz)   |
|  +-------------------------------------------+  |  +-------------------------------------------+  |
|  | Fetch (64B/cyc) -> 2-wide Macro-Op Decode |  |  | Fetch -> 2-wide In-Order Dual-Issue Pipe  |  |
|  | -> Rename/PRF (no classic ROB, ~128w OoO) |  |  | -> ALU / Branch / NEON-FP / Load-Store    |  |
|  | -> 3-wide Dispatch: 2xALU+1xBr+2xLS+2xFP  |  |  | L1i: 32 KiB (2-way) | L1d: 32 KiB (4-way) |  |
|  | L1i: 64 KiB 4-way VIPT (64B line)         |  |  | L1 TLB: 10uTLB      | L2 TLB: 512 entries |  |
|  | L1d: 32 KiB 8-way PIPT (3-4 cyc load)     |  |  +---------------------+---------------------+  |
|  | L1d TLB: 48-ent | L2 TLB: 1024-ent 4-way  |  |                        |                        |
|  +---------------------+---------------------+  |                        v                        |
|                        |                        |       Shared L2 Cache: 1 MiB Unified (64B)      |
|                        v                        |       (OS daemons, PipeWire, 53 SPI IRQs,       |
|       Shared L2 Cache: 1 MiB 16-way (~25 cyc)   |        workqueues 0x0f, housekeeping kthreads)  |
|       (App/Game/KWin/JIT foreground threads)    |                        |                        |
+------------------------+------------------------+------------------------+------------------------+
                         |  (NO L3 CACHE — L2 misses hit DRAM directly!)   |
                         +------------------------+------------------------+
                                                  v
               +---------------------------------------------------------------------+
               |    Cache Coherent Interconnect (CCI) -> BIMC (qnoc-sm6125)          |
               |    BWMONv4 PMU (1b8e200.pmu, GIC_SPI 421, 10 OPPs 800..7216 MB/s)   |
               |    BIMC Floor: 547.2 MHz (idle/stuck!) <-> 1804.8 MHz (peak)        |
               +----------------------------------+----------------------------------+
                                                  v
               +---------------------------------------------------------------------+
               |    Dual-Channel LPDDR4X-1866 (5.3 GiB RAM + 2.7 GiB zram0 swap)     |
               |    Peak BW: ~14.4 GB/s theoretical | ~4.93 GB/s single-stream copy  |
               +---------------------------------------------------------------------+
```

---

## 2. Executive Summary of Live Hardware Audit Findings (`10.55.0.1`)

A read-only live sysfs/debugfs/config audit of `10.55.0.1` (`Linux 7.2.11-nf-va48 #4 SMP PREEMPT_DYNAMIC`) uncovered **10 concrete, high-impact bottlenecks** that directly guide Phase 2:

| # | Stage | Live Finding on `10.55.0.1` | Root Cause | Impact |
|---|---|---|---|---|
| **1** | **Stage 1** | `CONFIG_ARM64_CONTPTE=y` (`CONT_PTE_SHIFT=4` = `64 KB`) is built in, yet **`hugepages-64kB/enabled = [never]`** and **`shmem_enabled = [never]`** | Rejected in `EXP-05` under legacy `39-bit VA`; never re-tested under `7.2.11-nf-va48` (`48-bit VA`) | Cortex-A73's `1024`-entry L2 TLB covers only **`4 MB`** instead of **`64 MB`** (`16×` loss) |
| **2** | **Stage 1** | `/sys/devices/system/cpu/cpu{0,4}/cache/index*` reports **NO `size`, `coherency_line_size`, or `ways_of_associativity`** | `sm6125.dtsi` omits `cache-size` / `cache-line-size` / `cache-sets` properties | `sysconf(_SC_LEVEL{1,2}_*CACHE_SIZE)` returns **`0`** to `glibc`, `jemalloc`, LLVM, FFmpeg, OpenBLAS |
| **3** | **Stage 2** | Under a 1.5 s CPU-only `32 MB` DRAM stream (`taskset -c 4-7`, `cpu4 = 2016 MHz`), **`apps_proc` (`1b8e200.pmu`) stayed STUCK at `peak = 1,200,000 kBps` (`547 MHz` DDR floor!)** | `qcom-bwmon` (`0093`) is pure throughput-threshold driven (`10` narrow OPPs); single-threaded / latency-bound CPU traffic never trips the `up_thres` while GPU is idle (`320 MHz`) | Severe DRAM latency & bandwidth starvation on CPU-heavy / physics / JIT / desktop bursts (`-6%` even on sustained 64 MiB `memmove`, much worse on bursty loads) |
| **4** | **Stage 2** | **`zram0`** (`2.7 GiB`) runs pure **`zstd`** despite `CONFIG_ZRAM_BACKEND_LZ4=y` and `CONFIG_ZRAM_MULTI_COMP=y` (`recomp_algorithm`) | Legacy `/etc/default/zramswap` (`ALGO=zstd`) predates multi-comp kernels | `3–5×` higher swap-in/out CPU latency under memory pressure compared to `lz4` primary + `zstd` background recompression |
| **5** | **Stage 2** | **`vm.max_map_count = 65530`**, **`vm.stat_interval = 1`**, **`vm.compaction_proactiveness = 20`**; **`lru_gen/enabled = 0x0001`** (not `7`) | Stock VM defaults; `lru_gen` `0x0001` is expected on ARMv8.0-A (no `FEAT_HAFDBS` hardware AF bit — `arch_has_hw_pte_young()` is false) | VMA exhaustion risk in Proton/Wine/FEX/browsers, 1 Hz vmstat wakeups, and unnecessary `kcompactd` L2 cache thrash |
| **6** | **Stage 3** | **`policy4/schedutil/rate_limit_us = 1000` (2× slower than `policy0 = 500`!)** despite `99-duo-mm-perf.conf` specifying `500` | **Confirmed Bug in `duo-gamemode-ctl`:** switching `policy4` `schedutil → performance → schedutil` destroys the `schedutil` sysfs node and resets `rate_limit_us` to `1000 µs` (`cpuinfo_transition_latency = 0` → `LATENCY_MULTIPLIER`) | Doubles A73 DVFS ramp latency after the very first `Max` gamemode session until reboot |
| **7** | **Stage 3** | **`cpuidle` governor = `menu`** (`teo` is compiled in!), **`PREEMPT_DYNAMIC = full`** (`lazy` is compiled in!), **`base_slice_ns = 1.5 ms`** on `HZ=250` (`4 ms`) with `NO_HRTICK` | Stock `menu` + `PREEMPT_FULL` defaults; `duo-apply-uclamp` sets `1.5 ms` slice | `cpu4` entered `621 µs` `gold-power-collapse` `965K` times; `PREEMPT_FULL` causes avoidable L1/L2 preemptions on compute/JIT threads |
| **8** | **Stage 4** | **`Spectre v2` active via EL3 `SMCCC_ARCH_WORKAROUND_1`** (`Meltdown: Not affected`, `SSBD: prctl`); **`IPI1` = `3.55–3.80M` per A73 core**; **`CPU0` serializes `IRQ 141` (`3.17M` fan) + `IRQ 132` (`1.30M` display) + `IRQ 13` (`491K` RPM)** while `CPU1` has `0` peripheral IRQs | Cortex-A73 lacks `CSV2`; 4 KB `munmap` churn fires 8-core TLB shootdowns (`IPI1`); `duo-irq-affinity` leaves `msm`/`fan`/`glink-rpm` stacked on `CPU0` | Hundreds of ns per syscall/context switch from EL3 `SMC` traps; heavy `IPI1` interrupts on A73; `CPU0` IRQ contention |
| **9** | **Stage 5** | **`glibc 2.41`** has **`glibc.cpu.name` unset** on heterogeneous `MIDR_EL1` (`0x51af8014` vs `0x51af8002` → sanitized `0` → fallback IFUNC); `duostack` (7/9 apps) & `duolite-control` compile with plain **`-O2`** (no `-march`/`-mtune`/`-flto`); `libjemalloc2 5.3.0` installed & `libmimalloc 3.0.1` in apt | Linux masks `MIDR_EL1` to `0` on heterogeneous big.LITTLE; CMake flags not propagated from `duoretroid` to sibling apps | Potential suboptimal `memcpy`/`memset` IFUNC dispatch; missed ARMv8 CRC32/Crypto/NEON/A73 scheduling in native DuoStack apps |
| **10** | **Stage 6** | **`/etc/box64.box64rc` (`30,162 B`) is 100% stock upstream** (no SM6125/A73 `[*]` defaults); `dolphin-duo`/`ps2-duo`/`vita3k-duo` use **`uclamp_min=384`** vs `640` in `PPSSPPSDL`/`azahar`/`duosteam-run` | `duosteam-run` tuned `wowbox64.dll` via env vars only, leaving native Linux `box64` on conservative defaults | Native `box64` runs slow `BIGBLOCK=1`/`CALLRET=0`/`WEAKBARRIER=0`; GC/PS2/Vita emulators ramp A73 slower than PSP/3DS |

---

## 3. Stage-by-Stage Deep Audit, Industry Survey & 30 Interventions

---

### Stage 1: Silicon Microarchitecture, Cache Hierarchy, TLB & mTHP

#### 1.1 Exact SM6125 Silicon Specifications & Live Baseline (`10.55.0.1`)

| Property | BIG Cluster (`cpu4–7`, Kryo 260 Gold) | LITTLE Cluster (`cpu0–3`, Kryo 260 Silver) | Live Verification Source |
|---|---|---|---|
| **Base Core / ISA** | ARM Cortex-A73 ("Artemis"), `ARMv8.0-A` | ARM Cortex-A53, `ARMv8.0-A` | `/proc/cpuinfo`, `lscpu` |
| **`MIDR_EL1`** | `0x0000000051af8002` (`impl=0x51, var=0xa, part=0x800, rev=2`) | `0x0000000051af8014` (`impl=0x51, var=0xa, part=0x801, rev=4`) | `/sys/devices/system/cpu/cpu{0,4}/regs/identification/midr_el1` |
| **HWCAP Flags** | `0x8ff` (`fp asimd evtstrm aes pmull sha1 sha2 crc32 cpuid`), `HWCAP2=0` | `0x8ff` (`fp asimd evtstrm aes pmull sha1 sha2 crc32 cpuid`), `HWCAP2=0` | `LD_SHOW_AUXV=1 /bin/true` |
| **Missing ARMv8.1+ Exts** | **No `FEAT_LSE`**, **No `FEAT_LRCPC`**, **No `FEAT_DotProd`**, **No `FEAT_HAFDBS`**, **No `CSV2`** | Same (`ARMv8.0-A` baseline) | `AT_HWCAP=0x8ff`, `AT_HWCAP2=0x0` |
| **Front-End / Execution** | 2-wide macro-op decode, 3-wide dispatch, Physical Register File (~128-entry OoO window, no classic ROB), 2×ALU + 1×Br + 2×LS + 2×128-bit NEON/FP | 2-wide in-order dual-issue, 8-stage pipeline, 1×64/128-bit NEON | ARM Cortex-A73 / A53 TRM |
| **L1i / L1d Cache** | `64 KiB` 4-way VIPT L1i / `32 KiB` 8-way PIPT L1d (64 B line, **3–4 cyc** load, **4–5 cyc** aligned store-to-load fwd) | `32 KiB` 2-way L1i / `32 KiB` 4-way L1d (64 B line) | TRM (sysfs **`size` missing!**) |
| **L2 Cache / L3 Cache** | **`1 MiB` 16-way shared L2** (~25 cyc) / **No L3** | **`1 MiB` shared L2** / **No L3** | sysfs `index2` (`id=256`/`0`, **`size` missing!**) |
| **TLB Geometry** | **48-entry L1d TLB**, **1024-entry 4-way Unified L2 TLB** (`4 MB` @ 4 KB pages → **`64 MB` @ 64 KB `CONT_PTE`**) | `10`-entry micro-TLB, **`512`-entry Unified L2 TLB** | ARM TRM |
| **THP / mTHP Live State** | `enabled=[madvise]`, `defrag=[defer+madvise]`, `shmem=[never]`, `2048kB=[inherit]`, **`64kB=[never]`**, **`16kB..1024kB=[never]`** | Same (kernel `CONFIG_ARM64_CONTPTE=y`, `CONT_PTE_SHIFT=4`) | `/sys/kernel/mm/transparent_hugepage/*` |
| **Frequency Range (`policy`)** | `300, 652.8, 902.4, 1056, 1401.6, 1536, 1804.8, 2016 MHz` (`capacity=1024`) | `300, 614.4, 864, 1017.6, 1305.6, 1420.8, 1612.8, 1804.8 MHz` (`capacity=573`) | `/sys/devices/system/cpu/cpufreq/policy{0,4}` |

#### 1.2 Information Flow & Where Cycles Are Lost
1. **TLB Thrash Above `4 MB` Working Set:** With `4 KB` pages and `hugepages-64kB=never`, any working set exceeding `1024 × 4 KB = 4 MB` (virtually every game heap, browser tab, FEX JIT cache, Dolphin/ARMSX2 Fastmem arena, or SQLite DB) overflows Cortex-A73's L2 TLB, triggering 4-level `VA_BITS=48` hardware page-table walks across L2 and LPDDR4X (`~80–150+` cycles per miss).
2. **2-Wide Decode & `64 KiB` L1i Pressure:** Cortex-A73's narrow 2-wide decode means instruction cache misses or bloated unrolled JIT blocks stall the front-end immediately (already proven in `EXP-19` where `FEX MaxInst=500` beat `5000` by `-7.9%`).
3. **No L3 Cache Cliff (`1 MiB` → DRAM):** Any cache miss beyond the shared `1 MiB` L2 pays the full BIMC + LPDDR4X penalty (`~75–120 ns` at `1804 MHz`, ballooning to `>160 ns` when BIMC is stuck at `547 MHz`!).
4. **Missing DT Cache Sizes:** Libraries querying `sysconf(_SC_LEVEL1_DCACHE_SIZE)` or `/sys/devices/system/cpu/cpu*/cache/index*/size` receive `0` and fall back to pessimistic generic blocking constants.

#### 1.3 Open-Source vs Closed-Source / Vendor Best Practices (Stage 1)

| Practice Area | Open-Source Best Practices | Closed-Source / Vendor Best Practices | SM6125 Applicability |
|---|---|---|---|
| **TLB Coalescing** | **Linux 6.9–7.x `CONFIG_ARM64_CONTPTE`** + **`64 KB` mTHP** (`Ryan Roberts` / Arm Ltd., Android 15/16 AOSP): maps 16 contiguous `4 KB` PTEs into 1 hardware TLB entry (`16×` TLB reach, minimal fragmentation vs `2 MiB` THP) | **Apple Silicon** (`16 KB` native pages) & **Android 15/16 OEMs** (Pixel/Samsung `64 KB` mTHP on `4 KB` kernels, achieving 3–8% launch/runtime gains with `<1%` RSS overhead) | **DIRECT WIN (`C1-1`, `C1-3`)** — `CONFIG_ARM64_CONTPTE=y` is already in our kernel! |
| **Shared Memory Hugepages** | **Linux `shmem_enabled=advise`/`within_size`**: backs `wl_shm`, Mesa/Vulkan memfds, and `/dev/shm` with hugepages when aligned | **Console / Android Gralloc & Ashmem** align large framebuffers & IPC rings to `64 KB` / `2 MB` boundaries to minimize SMMU & CPU TLB pressure | **DIRECT WIN (`C1-2`)** — zero downside with `advise` |
| **Compaction Jitter Control** | **CachyOS / Meta / Google Fleet**: set `vm.compaction_proactiveness=0` on latency-sensitive workloads so `kcompactd` doesn't trash L2 cache | **Android LMKD / Pixel**: relies on order-4 (`64 KB`) natural buddy availability rather than aggressive order-9 (`2 MB`) synchronous compaction | **DIRECT WIN (`C1-4`)** — eliminates background L2 eviction |
| **Cache Topology Exposure** | **Mainline Linux ARM64 DT (`sm8250.dtsi` / `sdm845.dtsi`)**: explicit `cache-size`, `cache-line-size`, `cache-sets` on every CPU/L2 node | **Qualcomm CAF (`trinket.dtsi`)** & **ACPI PPTT**: exposes full cache geometry so BLAS, allocators, and runtimes auto-size tile/slab footprints | **DTB PATCH (`C1-5`)** — clean 1-patch fix |

#### 1.4 Stage 1 Interventions (`C1-1`..`C1-5`)

| ID | Intervention | Exact Mechanism | Expected Gain | Risk & 1-Cmd Revert | Phase 2 Status |
|---|---|---|---|---|---|
| **`C1-1`** | **Enable ARM64 `CONT_PTE` `64 KB` mTHP** | `echo madvise` (and A/B `always`) `> /sys/kernel/mm/transparent_hugepage/hugepages-64kB/enabled` (persist in `99-duo-mm-perf.conf`) | **`-15% to -40%`** `16–64 MB` pointer-chase latency; **`+3–8%`** JIT/browser/emulator throughput via `16×` TLB reach | Low on `VA_BITS=48` (re-verify Wine/FEX vs old `EXP-05` `39-bit` result); revert: `echo never > .../hugepages-64kB/enabled` | **SELECT (Phase 2A)** |
| **`C1-2`** | **Enable `shmem` `advise` THP** | `echo advise > /sys/kernel/mm/transparent_hugepage/shmem_enabled` (A/B `advise` vs `within_size`) | Faster Wayland `wl_shm`, Mesa/DXVK shared buffers, and IPC memfds; lower `IPI1` page faults | Very low (`advise` only promotes explicit `MADV_HUGEPAGE` shmem); revert: `echo never > .../shmem_enabled` | **SELECT (Phase 2A)** |
| **`C1-3`** | **Tiered `16 KB` + `64 KB` mTHP Fallback + `khugepaged` Tune** | `hugepages-16kB/enabled = madvise`, `hugepages-64kB/enabled = madvise`, `khugepaged/max_ptes_none = 256` | Preserves order-2/order-4 hugepage allocation success after hours of uptime fragmentation with minimal RSS bloat | Very low; revert: `echo never > .../hugepages-16kB/enabled` & `511 > max_ptes_none` | **SELECT (Phase 2A)** |
| **`C1-4`** | **Eliminate Background `kcompactd` L2 Thrash** | `sysctl -w vm.compaction_proactiveness=0` + A/B `vm.extfrag_threshold=750` | Removes periodic background compaction stalls & L2 evictions during gaming/compute; improves p99 frame stability | Low (on-demand direct compaction remains active for `madvise`); revert: `20` / `500` | **SELECT (Phase 2A)** |
| **`C1-5`** | **Populate SM6125 DT L1/L2 Cache Geometry** | Add `i-cache-size`, `d-cache-size`, `cache-line-size`, `cache-sets` to `cpu0..7` & `L2_0`/`L2_1` in `sm6125.dtsi` | Fixes `sysconf(_SC_LEVEL*_CACHE_SIZE) == 0` globally for `glibc`, `jemalloc`, LLVM, FFmpeg, OpenBLAS | Zero runtime risk (requires DTB rebuild); revert: restore `dtb.bak` | **QUEUED (Phase 2B DTB)** |

---

### Stage 2: Memory Fabric, BIMC Interconnect, LPDDR4X-1866, VM & Zram

#### 2.1 Live Baseline Measurements (`10.55.0.1`)

| Metric / Knob | Live Idle State | Live 1.5 s CPU-Only Stream (`taskset -c 4-7`, `32 MB` copy) | Diagnosis |
|---|---|---|---|
| **CPU `policy4` (`A73`) / `policy0` (`A53`)** | `1536 MHz` / `300 MHz` | **`2016.0 MHz`** / `1804.8 MHz` | CPU scaled cleanly to max OPP |
| **`5900000.gpu` (`devfreq`)** | `320 MHz` (`qnm_gpu_nrt = 0`) | `320 MHz` (`qnm_gpu_nrt = 0`) | GPU remained idle |
| **`apps_proc` (`1b8e200.pmu` BWMONv4)** | `avg=0, peak=1,200,000 kBps` | **`avg=0, peak=1,200,000 kBps` (STUCK!)** | **CRITICAL:** Single-core / moderate-BW CPU DRAM access failed to trip BWMONv4 up-threshold! |
| **`ebi` (`SM6125_G_SLAVE_EBI_CH0`)** | `avg=1,267,919, peak=1,200,000 kBps` | **`avg=1,267,919, peak=1,200,000 kBps` (`547.2 MHz` floor!)** | Bus stayed at `sm6125_bimc.min_active_rate = 547.2 MHz` (`30%` of `1804.8 MHz` peak!) |
| **`zram0` (`2.7 GiB`)** | `comp_algorithm = [zstd]` (avail: `lzo-rle lzo lz4 zstd`), `recomp_algorithm` unset | `CONFIG_ZRAM_MULTI_COMP=y`, `CONFIG_ZRAM_BACKEND_LZ4=y` built in | Paying `zstd` CPU latency on hot swap paths |
| **MGLRU (`/sys/kernel/mm/lru_gen/*`)** | `enabled = 0x0001`, `min_ttl_ms = 1000` | `99-duo-mm-perf.conf` writes `7`, kernel masks to `0x0001` | Expected on ARMv8.0-A (lacks `FEAT_HAFDBS` hardware AF bit); core MGLRU IS active |
| **VM Sysctls** | `swappiness=150`, `page-cluster=0`, `vfs_cache_pressure=50`, `dirty_background_bytes=32M`, `dirty_bytes=128M`, `min_free_kbytes=45056`, `watermark_boost_factor=0`, `watermark_scale_factor=125`, **`stat_interval=1`**, **`max_map_count=65530`** | `MemTotal = 5,604,588 kB` (`5.3 GiB`), `MemAvailable = 3.8 GiB` | `max_map_count` too low; `stat_interval=1` noisy; `min_free_kbytes` tight for order-4 mTHP |

#### 2.2 Information Flow & Where Cycles Are Lost
1. **The BWMONv4 Self-Starvation Trap (`0093`):** Patch `0093` enabled dynamic `qcom-bwmon` (`1b8e200.pmu`) with `10` OPPs (`800, 1200, 1804, 2188, 2724, 3072, 4068, 5412, 6220, 7216 MB/s`) and lowered `sm6125_bimc.min_active_rate` from `1804.8 → 547.2 MHz`. While multi-threaded streaming (`64 MiB ctypes.memmove`) eventually ramps BWMON (`4,637.5 MB/s` vs `4,933.9 MB/s` fixed `-6.0%`), **pointer-chasing, single-thread copies, JIT compilation, Python, SQLite, and bursty game physics** generate high *latency-sensitivity* with *moderate aggregate bandwidth* (`<1.2–1.8 GB/s`) — trapping BIMC permanently at `547 MHz` (`3.3×` slower DRAM clock!) whenever the GPU isn't actively voting!
2. **Swap Latency Cliffs on `5.3 GiB` RAM:** Under heavy Proton/DXVK + browser + shader compile workloads, `zstd` compression on Cortex-A73/A53 costs `~4–5×` more CPU cycles per page than `lz4`, causing direct-reclaim micro-stutters.
3. **VMA Table Exhaustion & 1 Hz `vmstat` Noise:** `vm.max_map_count=65530` causes hard `ENOMEM` failures in Wine/FEX/modern games with fragmented mappings, and `vm.stat_interval=1` fires cross-core stat updates every second.

#### 2.3 Open-Source vs Closed-Source / Vendor Best Practices (Stage 2)

| Practice Area | Open-Source Best Practices | Closed-Source / Vendor Best Practices | SM6125 Applicability |
|---|---|---|---|
| **DDR/BIMC Scaling under CPU Load** | **Mainline Linux `qcom-bwmon` (`icc-bwmon.c`)** + **`qcom-memlat`** (recently upstreamed for QCOM SoCs): pairs bandwidth monitoring with **PMU cache-miss-ratio latency scaling** | **Qualcomm CAF (`trinket`) `devfreq` `bw_hwmon` + `memlat` (`arm-memlat-mon`) + PowerHAL DDR floor**: scales BIMC based on **L2 miss / instruction ratio (IPM)**, not just raw MB/s, so single-thread latency workloads immediately get `1555–1804 MHz` DDR! | **HIGHEST-IMPACT STAGE 2 FINDING (`C2-4`, `C2-5`)** |
| **Compressed RAM Swap (`zram`)** | **Linux 6.2–7.x `CONFIG_ZRAM_MULTI_COMP` + Android 14/15/16**: `lz4` primary compressor for `<5 µs` swap-in/out + `zstd` `recomp_algorithm` for idle cold pages | **ChromeOS / Android Pixel**: `lz4`/`lzo-rle` hot tier + periodic background `zstd` recompression (`echo type=idle > /sys/block/zram0/recompress`) — best of both speed & RAM density | **DIRECT WIN (`C2-1`)** — kernel support already built in! |
| **VM Limits & Housekeeping** | **SteamOS / Fedora / Ubuntu / CachyOS**: `vm.max_map_count=1048576` (or `2147483642`), `vm.stat_interval=10..30`, `vm.watermark_boost_factor=0` | **Android/Console**: pre-reserved free pool (`min_free_kbytes` ≥ 1% RAM) to avoid direct-reclaim stalls during frame rendering | **DIRECT WIN (`C2-2`, `C2-3`)** |

#### 2.4 Stage 2 Interventions (`C2-1`..`C2-5`)

| ID | Intervention | Exact Mechanism | Expected Gain | Risk & 1-Cmd Revert | Phase 2 Status |
|---|---|---|---|---|---|
| **`C2-1`** | **`zram0` `lz4` Primary + `zstd` Multi-Comp Recompression** | Configure `zram0` with `comp_algorithm=lz4` + `recomp_algorithm="algo=zstd priority=1"` (`/etc/default/zramswap` or `zram-generator.conf` + idle timer `echo type=idle > /sys/block/zram0/recompress`) | **`3–5×` faster swap compression/decompression** (`MB/s` & tail latency) while retaining `zstd` RAM savings on cold pages | Low (clean swapoff/reset/swapon during setup); revert: restore `ALGO=zstd` | **SELECT (Phase 2A)** |
| **`C2-2`** | **SteamOS/CachyOS `vm.max_map_count` & `vm.stat_interval`** | `/etc/sysctl.d/99-duo-sched.conf`: `vm.max_map_count = 1048576`, `vm.stat_interval = 15` | Zero VMA exhaustion crashes in Wine/FEX/browsers; `-93%` global `vmstat` periodic timer overhead | Zero risk; revert: `65530` / `1` | **SELECT (Phase 2A)** |
| **`C2-3`** | **Order-4 Friendly Watermarks (`min_free_kbytes` & `watermark_scale_factor`)** | A/B `vm.min_free_kbytes=65536`, `vm.watermark_scale_factor=150`, `vm.swappiness=130` vs current (`45056 / 125 / 150`) | Higher `64 KB` mTHP allocation hit rate & fewer synchronous `kswapd` direct-reclaim stalls under RAM pressure | Low (`+20 MiB` free reserve on `5.3 GiB` RAM); revert: restore `45056 / 125 / 150` | **SELECT (Phase 2A)** |
| **`C2-4`** | **Active-Gaming BIMC DDR Floor Verification & Co-Boost** | Verify live `interconnect_summary` under `duo-gamemode` `balanced` (`GPU min_freq=600 MHz` → `1555 MHz` DDR via `0095`) & `performance` (`950 MHz` → `1804 MHz` DDR), and ensure CPU-heavy gamemode phases hold at least `1555–1804 MHz` DDR even when GPU is idle (`320 MHz`) | **`+20–65%` single-thread DRAM bandwidth** & **`-25–40%` DRAM pointer-chase latency** when CPU runs without heavy GPU load | Low (only active while `duo-gamemode` `refcount > 0`; `0 mW` idle draw); revert: `duo-gamemode-ctl off` | **SELECT (Phase 2A)** |
| **`C2-5`** | **Kernel/DTB `bwmon_ddr` Thresholds + CPU-OPP→BIMC Floor (`memlat`-Equivalent)** | Patch `0093` (`sm6125.dtsi` + `qcom-cpufreq-hw`/ICC): tighten `bwmon_ddr` lowest OPP (`800/1200 → 1804 MB/s` or lower `up_thres`), or link A73 `>= 1536 MHz` OPP to `1555–1804 MHz` BIMC vote | Permanently solves the `547 MHz` CPU-only BIMC trap OS-wide (desktop, compiles, browsers, emulators) with `0 mW` idle cost (`<= 902 MHz` stays `547 MHz`) | Requires kernel/DTB rebuild; revert: restore `KERNEL`/`dtb.bak` | **QUEUED (Phase 2B Kernel/DTB)** |

---

### Stage 3: Kernel Scheduler (EEVDF), DVFS (`schedutil`), `cpuidle` & `PREEMPT_DYNAMIC`

#### 3.1 Live Baseline Measurements (`10.55.0.1`)

| Subsystem | Live Value on `10.55.0.1` | Available / Architectural Capability | Diagnosis |
|---|---|---|---|
| **Preemption Model** | **`full`** (`/sys/kernel/debug/sched/preempt: (full) lazy`) | **`full`**, **`lazy`** (`PREEMPT_LAZY` live-switchable!) | Running legacy `PREEMPT_FULL` instead of Linux 7.x `PREEMPT_LAZY` |
| **Scheduler / Tick** | **EEVDF**, `CONFIG_HZ=250` (`4 ms`), `NO_HZ_IDLE`, `NO_HRTICK` | `base_slice_ns=1,500,000` (set by `duo-apply-uclamp`), `migration_cost_ns=500,000`, `nr_migrate=32` | `1.5 ms` slice misaligned with `4 ms` tick when `NO_HRTICK`; `500 µs` migration cost low for `1 MiB` L2 |
| **Sched Features** | `PLACE_LAG PLACE_DEADLINE_INITIAL PLACE_REL_DEADLINE RUN_TO_PARITY PREEMPT_SHORT NO_NEXT_BUDDY PICK_BUDDY CACHE_HOT_BUDDY DELAY_DEQUEUE ... UTIL_EST` | `NEXT_BUDDY`, `HRTICK`, `RUN_TO_PARITY` runtime-toggleable | `NO_NEXT_BUDDY` can hurt producer-consumer IPC/pipe/compositor cache locality |
| **Cluster Topology / EAS** | `cpu0–3 capacity=573`, `cpu4–7 capacity=1024`, `sched_energy_aware=0`, `sched_autogroup_enabled=1` | `uclamp_min=60` on `session.slice`/`app.slice`, `384/512/640` in game wrappers | Good `EXP-19` isolation (`0–3` OS vs `4–7` apps); `autogroup=1` can distort multi-process game/compositor fairness |
| **`cpuidle` Governor** | **`menu`** (`psci_idle`) | **`menu`**, **`teo`** (`CONFIG_CPU_IDLE_GOV_TEO=y` live-switchable!) | `menu` over-selects `state1` (`621 µs` exit latency, `965,082` entries on `cpu4`!) |
| **`cpuidle` States** | `cpu0`: `WFI` (`1 µs`) / `cpu-sleep-0-0` (`666 µs` lat, `1182 µs` res)<br/>`cpu4`: `WFI` (`1 µs`) / `cpu-sleep-1-0` (`621 µs` lat, `1110 µs` res) | PM QoS `/dev/cpu_dma_latency=50` held ONLY during `duo-gamemode` | Outside gamemode (desktop, browsers, CLI/bench), `621 µs` exit spikes dominate p99 wake latency |
| **DVFS (`schedutil`)** | `policy0/schedutil/rate_limit_us = 500`<br/>**`policy4/schedutil/rate_limit_us = 1000` (REGRESSED!)**<br/>`cpuinfo_transition_latency = 0` (`qcom-cpufreq-hw` OSM) | Hardware OSM switches PLLs in ~`10–50 µs` | **`duo-gamemode-ctl` bug:** switching `performance → schedutil` resets `policy4` `rate_limit_us` from `500 → 1000 µs`! |

#### 3.2 Information Flow & Where Cycles Are Lost
1. **Deep C-State Wakeup Stutters (`621 µs`):** When an A73 core finishes a `2–5 ms` work burst (e.g., audio callback, Wayland commit, physics tick, browser scroll), `menu` frequently predicts a long idle and enters `cpu-sleep-1-0` (`621 µs` wakeup latency + L1 power collapse — losing the entire `64 KB` L1i + `32 KB` L1d!). Switching to `TEO` cuts mispredicted power collapses dramatically while preserving deep sleep during true idle (`>10 ms`).
2. **`PREEMPT_FULL` Cache Trashing:** Under `PREEMPT_FULL`, non-urgent `SCHED_NORMAL` background/worker wakeups preempt active A73 compute/JIT threads immediately mid-slice, evicting hot L1/L2 lines. `PREEMPT_LAZY` keeps RT/deadline/explicit-priority preemption instant while letting normal compute threads finish their quantum cleanly.
3. **`schedutil` `1000 µs` Rate-Limit Bug on `policy4`:** Because `qcom-cpufreq-hw` OSM executes DVFS transitions in hardware (`~10–50 µs`), clamping `policy4` to `1000 µs` wastes a full millisecond before reacting to sudden utilization spikes (and silently breaks `99-duo-mm-perf.conf` after any `Max` session!).

#### 3.3 Open-Source vs Closed-Source / Vendor Best Practices (Stage 3)

| Practice Area | Open-Source Best Practices | Closed-Source / Vendor Best Practices | SM6125 Applicability |
|---|---|---|---|
| **Preemption Model** | **Linux 6.13–7.x `PREEMPT_LAZY`** (Thomas Gleixner / Peter Zijlstra / Fedora / CachyOS): replaces `VOLUNTARY` & `NONE` with throughput-preserving lazy normal preemption + instant RT/wakeup preemption | **Apple XNU / Windows Game Mode / Console OSes**: longer quanta for foreground compute threads paired with immediate preemption for audio/compositor/input threads | **DIRECT WIN (`C3-2`)** — single sysfs write! |
| **Idle Governor** | **Linux `TEO` (`Timer Events Oriented`) governor** (`Rafael Wysocki` / Arm Ltd.): explicitly recommended over `menu` on ARM64 big.LITTLE SoCs with deep `>500 µs` power-collapse states | **Qualcomm CAF `lpm-levels` + Android PowerHAL**: uses strict latency-aware idle prediction + `cpu_dma_latency` QoS hints on touch/frame/audio bursts | **DIRECT WIN (`C3-1`)** — already compiled in! |
| **DVFS Rate Limiting** | **Mainline `schedutil` + `qcom-cpufreq-hw`**: `rate_limit_us = 250–500 µs` on hardware OSM clusters (zero I2C/RPM blocking latency) | **Qualcomm CAF `schedutil` (`up_rate_limit_us=500`, `down_rate_limit_us=20000`)** & **Pixel PowerHAL**: fast ramp-up, damped ramp-down via `uclamp_min` | **DIRECT WIN (`C3-3`)** — fixes live `1000 µs` bug! |
| **Scheduler Slices & Fairness** | **EEVDF tuning (CachyOS / SteamOS / `scx_lavd`)**: `base_slice_ns = 2–4 ms`, `migration_cost_ns = 1–2 ms` for shared-L2 clusters, `sched_autogroup_enabled = 0` for gaming/desktop fairness | **Nintendo Switch / Apple Game Mode**: static core partitioning (OS on E-cores, game exclusively on P-cores — already implemented in DuoLinux `EXP-19`!) + high-priority compositor/audio | **DIRECT WIN (`C3-4`, `C3-5`)** |

#### 3.4 Stage 3 Interventions (`C3-1`..`C3-5`)

| ID | Intervention | Exact Mechanism | Expected Gain | Risk & 1-Cmd Revert | Phase 2 Status |
|---|---|---|---|---|---|
| **`C3-1`** | **Switch `cpuidle` Governor `menu → teo`** | `echo teo > /sys/devices/system/cpu/cpuidle/current_governor` (persist in `99-duo-mm-perf.conf`) | **`-25% to -60%`** p95/p99 `2–5 ms` periodic wakeup jitter & fewer L1-wiping `cpu-sleep-1-0` mispredictions; identical deep-idle power | Very low (`teo` is mainline default on many ARM64 distros); revert: `echo menu > .../current_governor` | **SELECT (Phase 2A)** |
| **`C3-2`** | **Enable Linux 7.x `PREEMPT_LAZY`** | `echo lazy > /sys/kernel/debug/sched/preempt` (persist via `99-duo-mm-perf.conf` and/or boot cmdline `preempt=lazy`) | **`+2% to +7%`** compute-under-contention & JIT throughput, fewer involuntary preemptions, zero audio/UI latency regression | Very low (official Linux 7.x mode); revert: `echo full > /sys/kernel/debug/sched/preempt` | **SELECT (Phase 2A)** |
| **`C3-3`** | **Fix `duo-gamemode-ctl` `rate_limit_us` Clobber & Tune `policy4` to `250/500 µs`** | Patch `duo-gamemode-ctl` (`apply_profile_clocks` + `restore_originals`) to re-write `rate_limit_us` after setting `schedutil`; A/B `250 µs` vs `500 µs` vs `1000 µs` on `policy4` | **`-40% to -55%`** idle→peak `schedutil` ramp latency on A73; eliminates silent post-`Max` regression | Zero risk (`qcom-cpufreq-hw` switches in hardware); revert: `echo 1000 > .../rate_limit_us` | **SELECT (Phase 2A)** |
| **`C3-4`** | **EEVDF `base_slice_ns`, `migration_cost_ns` & `autogroup` A/B Sweep** | A/B `/sys/kernel/debug/sched/base_slice_ns` (`1.5` vs `3.0` vs `4.0 ms`), `migration_cost_ns` (`500 µs` vs `1.5 ms`), and `kernel.sched_autogroup_enabled` (`1` vs `0`) | Better L1/L2 cache locality (`-15–30%` cross-core migrations), faster multi-thread throughput & fairer compositor vs app scheduling | Very low (100% live sysfs/sysctl); revert: `1500000` / `500000` / `1` | **SELECT (Phase 2A)** |
| **`C3-5`** | **A/B `sched_features` (`NEXT_BUDDY`) + Interactive `uclamp_min` Calibration** | A/B `echo NEXT_BUDDY > /sys/kernel/debug/sched/features` + tune `session.slice`/`app.slice` `uclamp_min` (`60` → `128`) in `duo-apply-uclamp` | Faster pipe/futex/Wayland producer-consumer handoff (hot L1/L2 cache handoff) & snappier desktop/browser burst ramp | Low (verify zero idle power regression via `idle-audit`); revert: `NO_NEXT_BUDDY` & `60` | **SELECT (Phase 2A)** |

---

### Stage 4: Syscall, IPC, Synchronization, Interrupts & Security Boundary

#### 4.1 Live Baseline Measurements (`10.55.0.1`)

| Mechanism | Live State on `10.55.0.1` | Diagnostic Findings |
|---|---|---|
| **Syscall / vDSO / Sync** | `linux-vdso.so.1` mapped, `/dev/ntsync` (`0666`), `kernel.io_uring_disabled = 0`, `CONFIG_IO_URING_ZCRX=y`, `net.core.bpf_jit_enable = 1` | Modern fast-path IPC & Win32 sync primitives active |
| **Security Mitigations** | `Meltdown: Not affected` (KPTI auto-off)<br/>`Spec store bypass: prctl`<br/>`Spectre v1: __user pointer sanitization`<br/>**`Spectre v2: Branch predictor hardening, but not BHB`** | **HIGH COST:** On Cortex-A73 (no `CSV2`), Spectre v2 runs **`SMCCC_ARCH_WORKAROUND_1` (`SMC` trap into EL3 TrustZone)** on EL0→EL1 transitions & `switch_mm`! |
| **IPI Profile (`/proc/interrupts`)** | `IPI0` (Resched): `21–30K` on `0–3`, `198–240K` on `4–7`<br/>**`IPI1` (Func call): `2.26–2.84M` on `0–3`, `3.55–3.80M` on `4–7`!** | Massive `IPI1` volume on BIG A73 cores (TLB shootdowns from 4 KB `munmap`/`mprotect` churn & SMP calls) |
| **Peripheral IRQ Balance** | **`CPU0`:** `IRQ 141` (`fan` `3.17M`) + `IRQ 132` (`msm` `1.30M`) + `IRQ 13` (`glink-rpm` `491K`)<br/>**`CPU1`:** **`0` peripheral IRQs!**<br/>**`CPU2`:** `dwc3` (`104K`) + `mmc1` (`155K`)<br/>**`CPU3`:** `WLAN_CE_1..3` (`137K`) | All 53 SPIs are cleanly kept off A73 `4–7`, **but `CPU0` is overloaded with 3 highest-rate IRQs while `CPU1` sits idle**! |
| **Timer Tick Rate (Idle 1 s)** | `CPU0: +66/s`, `CPU1: +13/s`, `CPU2: +17/s`, `CPU3: +1/s`, `CPU4–7: 0–7/s` | `EXP-19` isolation keeps A73 quiet at idle; `TimerSlackNSec` defaults to `50 µs` on user services |

#### 4.2 Information Flow & Where Cycles Are Lost
1. **EL3 TrustZone `SMC` Penalty on Every Syscall/Context Switch:** Because Cortex-A73 lacks ARMv8.5 `CSV2`, Linux traps to Qualcomm TrustZone (EL3) via `SMCCC_ARCH_WORKAROUND_1` to invalidate the branch predictor. Every `SMC` costs hundreds of cycles (plus BTB cold-start misses afterward), heavily inflating `getpid()`, `futex()`, `ioctl(/dev/ntsync)`, Vulkan submit `ioctl`, and `pipe`/`eventfd` IPC latencies.
2. **8-Core `IPI1` TLB Shootdowns:** Every time `glibc` `munmap()`s a `>128 KB` temporary buffer or a JIT calls `mprotect()`, the kernel broadcasts `IPI1` to flush TLBs on all sibling CPUs sharing the `mm_struct`, interrupting active A73 threads (`3.8M` times per core!).
3. **`CPU0` IRQ Bottleneck:** Stacking `fan` tach (`3.17M` edge IRQs), `msm` DPU VBlank/commit (`1.30M` IRQs), and `glink-rpm` (`491K` IPC IRQs) on `CPU0` while `CPU1` handles zero peripheral IRQs increases display VBlank IRQ jitter.
4. **Default `50 µs` Kernel `timerslack`:** Non-RT threads calling `poll()`, `epoll_wait()`, `futex(TIMEOUT)`, or `clock_nanosleep()` incur up to `+50 µs` kernel coalescing slack unless `TimerSlackNSec=1us` is configured on latency-sensitive slices.

#### 4.3 Open-Source vs Closed-Source / Vendor Best Practices (Stage 4)

| Practice Area | Open-Source Best Practices | Closed-Source / Vendor Best Practices | SM6125 Applicability |
|---|---|---|---|
| **Spectre v2 on Single-User Gaming Devices** | **SteamOS / CachyOS / Embedded Linux**: benchmark exact `nospectre_v2` delta; expose opt-in security/perf tradeoff clearly (never hide security implications for web browsing) | **Dedicated Game Consoles (Switch / PlayStation / Xbox)**: omit cross-tenant Spectre v2 BTB flushes inside sandboxed single-game execution environments | **OPT-IN BENCHMARK (`C4-1`)** — measure exact ns win in Phase 2B, document security boundary |
| **TLB Shootdown Reduction** | **Linux `64 KB` mTHP + `glibc.malloc.mmap_threshold` / `trim_threshold`**: keeps allocations in `brk`/reused pools instead of `mmap`/`munmap` cycling | **Meta `jemalloc` / Microsoft `mimalloc` / Android Scudo**: aggressive dirty-page decay delay (`dirty_decay_ms`) to avoid `madvise(DONTNEED)` / `munmap` TLB shootdowns | **DIRECT WIN (`C4-2`, `C5-2`)** |
| **IRQ Spreading Across Housekeeping Cores** | **Linux `smp_affinity_list` + `irqbalance` (scoped to LITTLE `0–3`)**: separate display VBlank, storage, Wi-Fi, and sensor/fan IRQs onto distinct cores | **Qualcomm Android `init.qcom.post_boot.sh`**: explicitly pins `mdss` display IRQ, `kgsl`/`adreno` IRQ, `ufshcd`/`sdhci`, and `wlan` to separate silver cores | **DIRECT WIN (`C4-3`)** — zero-risk `duo-irq-affinity` upgrade! |
| **Timer Slack & RCU Offloading** | **Linux `systemd` `TimerSlackNSec=1us`** on interactive/audio/compositor units; `rcu_nocbs` on isolated compute cores | **Apple QoS / Android Real-Time Audio & SurfaceFlinger**: zero timer coalescing for frame-pacing & audio threads | **DIRECT WIN (`C4-4`, `C4-5`)** |

#### 4.4 Stage 4 Interventions (`C4-1`..`C4-5`)

| ID | Intervention | Exact Mechanism | Expected Gain | Risk & 1-Cmd Revert | Phase 2 Status |
|---|---|---|---|---|---|
| **`C4-1`** | **Quantify Opt-In `nospectre_v2` (EL3 SMC Removal)** | Boot A/B test adding `nospectre_v2` to `/boot/loader/entries/duolinux.conf` (measure `getpid`, `futex`, `pipe`, `duobench_cpu_x64`, `3DMark Physics`) | **`-30% to -60%`** raw syscall & context-switch latency; **`+2–6%`** syscall/Wine-heavy workloads | **Security tradeoff:** disables BTB hardening (suitable ONLY as documented opt-in gaming profile, not silent default for untrusted web browsing); revert: remove `nospectre_v2` | **OPT-IN MEASURE (Phase 2B Boot)** |
| **`C4-2`** | **Cut `IPI1` TLB Shootdowns via Allocator `mmap_threshold` + `64 KB` mTHP** | Pair `C1-1` (`64 KB` mTHP) with `GLIBC_TUNABLES=...:glibc.malloc.mmap_threshold=524288:glibc.malloc.trim_threshold=2097152` | **`-25% to -50%`** `IPI1` shootdown rate under multi-threaded allocation/JIT workloads | Low (`+2–5 MiB` RSS ceiling per heavy process); revert: unset tunables | **SELECT (Phase 2A)** |
| **`C4-3`** | **4-Core A53 IRQ Partitioning in `duo-irq-affinity`** | Spread high-rate IRQs cleanly across `0–3`: `CPU0`=`glink-rpm`+`fan`, **`CPU1`=`msm`/`dsi_isr`/`dp_display_isr`**, `CPU2`=`mmc1`/`dwc3`, `CPU3`=`WLAN_CE_*` (keeping `4–7` strictly `0` SPIs!) | Eliminates `CPU0` `fan`+`msm` IRQ serialization; tighter display VBlank & input latency | Zero risk (stays 100% inside A53 `0–3`); revert: restore `duo-irq-affinity` | **SELECT (Phase 2A)** |
| **`C4-4`** | **Low-Slack `TimerSlackNSec=1us` on Compositor, Audio & Game Slices** | Add `TimerSlackNSec=1us` to `plasma-kwin_wayland`, `pipewire`, `app.slice` (or `prctl(PR_SET_TIMERSLACK, 1000)` in `duo-gamemode`) | Eliminates up to `+50 µs` spurious timer coalescing jitter on frame-pacing & `clock_nanosleep` | Zero risk (`0` idle CPU overhead when idle); revert: remove drop-in | **SELECT (Phase 2A)** |
| **`C4-5`** | **Kernel `rcu_nocbs=4-7` Evaluation & `perf`/`io_uring` Audit** | Verify `CONFIG_RCU_NOCB_CPU` in kernel config; if compiled in, A/B `rcu_nocbs=4-7` to move RCU callback invocation off A73 `4–7` onto A53 `0–3`; verify `ntsync` zero-fallback | Fewer RCU softirq interruptions on A73 game/JIT cores | Low (requires boot param if `CONFIG_RCU_NOCB_CPU=y`); revert: remove `rcu_nocbs` | **AUDIT / QUEUED (Phase 2B)** |

---

### Stage 5: Userspace Runtime, `glibc 2.41` IFUNCs, Allocators & Compiler Codegen

#### 5.1 Live Baseline Measurements (`10.55.0.1` + Local Repo)

| Component | Live Baseline State | Diagnostic Finding |
|---|---|---|
| **`glibc` Version & Tunables** | **`Debian GLIBC 2.41-12+deb13u5`**; supports `glibc.cpu.name`, `glibc.malloc.{arena_max,tcache_count,hugetlb,mmap_threshold,top_pad,trim_threshold}`, `glibc.pthread.stack_cache_size` (`0x2800000` = `40 MiB`!) | **`glibc.cpu.name` is UNSET (`""`)**; heterogeneous `MIDR_EL1` (`0x51af8014` vs `0x51af8002`) causes Linux to return `0`, forcing fallback IFUNC selection! |
| **System Allocators Available** | `glibc` `ptmalloc2` (`MALLOC_ARENA_MAX=2` in systemd user env ONLY — **NOT** in `/etc/environment` or root shells); **`libjemalloc2 5.3.0-3` installed**; **`libmimalloc-dev 3.0.1+ds-2.1` (`mimalloc 3.0`) in Debian Trixie apt** | `R-08` rightly rejected global `LD_PRELOAD` (double-wraps Wine/FEX/Chromium), leaving huge headroom in **`GLIBC_TUNABLES`** globally + **scoped `mimalloc`/`jemalloc`** for pure native apps! |
| **DuoStack CMake Flags** | `duoretroid_core` & `duosteam`: `-O2 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53`<br/>**`duofin`, `duobooks`, `duomanga`, `duoread`, `duotube`, `duospot`, `duosetup`, `duolite-control`**: plain **`-O2`** (no `-march`, no `-mtune`, no `-flto`) | 7 of 9 DuoStack apps + `duolite-control` + `duoretroid` exe miss ARMv8.0-A `+crc+crypto`, A73 pipeline scheduling, `-O3` NEON auto-vectorization, and LTO! |

#### 5.2 Information Flow & Where Cycles Are Lost
1. **Suboptimal Heterogeneous `glibc` IFUNC Dispatch:** In `glibc 2.41` (`sysdeps/aarch64/multiarch/memcpy.c`, `memset.c`, `memmove.c`), when `MIDR_EL1` is sanitized to `0` by the Linux kernel on big.LITTLE SoCs, the resolver cannot recognize `Kryo 260 Gold (Cortex-A73)`. Testing `glibc.cpu.name` across `{unset, generic, falkor, ares, neoverse-n1}` on live `4 KB / 64 KB / 4 MB` buffers exposes whether `__memcpy_simd` / `__memcpy_falkor` outperforms the default on Cortex-A73's dual 128-bit NEON load/store pipes!
2. **`ptmalloc2` Lock Contention & `mmap` Churn:** With `MALLOC_ARENA_MAX=2` on 4× A73 threads, small allocations overflow the default `7`-entry per-bin `tcache` and contend on arena mutexes, while `>128 KB` temporary buffers trigger `mmap`/`munmap` syscalls (paying both Stage 4 EL3 `SMC` and `IPI1` TLB shootdown costs!). Raising `tcache_count`, `mmap_threshold`, and enabling `glibc.malloc.hugetlb=1` (with `64 KB` mTHP!) accelerates *every* `glibc` process with zero `LD_PRELOAD` ABI risk.
3. **Wasted `40 MiB` Pthread Stack Cache:** `glibc 2.41` caches up to `40 MiB` (`0x2800000`) of exited pthread stacks per process — unnecessary bloat on `5.3 GiB` RAM.
4. **Generic `-O2` ARMv8 Codegen:** Compiling native C++20 apps with generic `-O2` misses Cortex-A73's specific dual-decode/register-forwarding schedule (`-mtune=cortex-a73.cortex-a53`), HW CRC32/AES/SHA2 instructions, and `-O3` NEON vectorization.

#### 5.3 Open-Source vs Closed-Source / Vendor Best Practices (Stage 5)

| Practice Area | Open-Source Best Practices | Closed-Source / Vendor Best Practices | SM6125 Applicability |
|---|---|---|---|
| **`glibc` AArch64 IFUNCs** | **`glibc 2.41` `sysdeps/aarch64/multiarch`**: `memcpy_advsimd` (`ares`/`neoverse-n1`), `memcpy_falkor` (Qualcomm Falkor), `memcpy_generic`, controlled via `GLIBC_TUNABLES=glibc.cpu.name=...` | **Android Bionic (`libc.so`)**: explicitly compiled per-device (`TARGET_CPU_VARIANT=cortex-a73`) with tuned A73 NEON `memcpy`/`memset`/`strcmp` assembly (no runtime `MIDR_EL1=0` ambiguity!) | **DIRECT WIN (`C5-1`)** — empirical A/B across all valid names! |
| **Memory Allocators** | **Meta `jemalloc 5.3`** (Firefox/Redis/Rust), **Microsoft `mimalloc 3.0`** (fastest multi-threaded small-object churn), and **`GLIBC_TUNABLES`** (`tcache_count`, `hugetlb=1`, `mmap_threshold`) | **Android Scudo / Apple libmalloc / Google TCMalloc**: large thread-local caches, hugepage-backed slab spans (`64 KB`/`2 MB`), delayed decommit to eliminate `munmap` TLB shootdowns | **DIRECT WIN (`C5-2`, `C5-3`)** — global `GLIBC_TUNABLES` + scoped `mimalloc`/`jemalloc` |
| **Target-Specific Compiler Flags** | **CachyOS / Gentoo / Clear Linux**: `-O3 -march=... -mtune=... -flto=auto`, PGO on hot interpreters/emulators (`EXP-03` `melonDS` already proved **`+45–63%`**!) | **Console SDKs / Apple Xcode**: target-exact CPU tuning + ThinLTO/PGO across all first-party system services and apps | **DIRECT WIN (`C5-4`)** — unify across all 9 DuoStack apps + `duolite-control` |

#### 5.4 Stage 5 Interventions (`C5-1`..`C5-5`)

| ID | Intervention | Exact Mechanism | Expected Gain | Risk & 1-Cmd Revert | Phase 2 Status |
|---|---|---|---|---|---|
| **`C5-1`** | **`glibc 2.41` `glibc.cpu.name` IFUNC Empirical Sweep** | A/B `GLIBC_TUNABLES=glibc.cpu.name={unset,generic,falkor,ares,neoverse-n1}` on `4 KB / 64 KB / 4 MB` `memcpy`/`memset`/`memcmp` on A73 `4–7` AND A53 `0–3`; promote empirical winner in `60-duo-gpu.conf` & `duo-gpu.sh` | **`+5% to +35%`** bulk `memcpy`/`memset` bandwidth on winning IFUNC (if `unset` falls back to non-optimal path) | Zero risk (uses only ARMv8.0-A + NEON instructions valid on both A73 & A53); revert: unset `glibc.cpu.name` | **SELECT (Phase 2A)** |
| **`C5-2`** | **Global `GLIBC_TUNABLES` Allocator Optimization** | A/B `GLIBC_TUNABLES="glibc.malloc.arena_max=2:glibc.malloc.tcache_count=64:glibc.malloc.mmap_threshold=524288:glibc.malloc.top_pad=262144:glibc.malloc.hugetlb=1"` (paired with `C1-1` `64 KB` mTHP) | **`+15% to +40%`** 4-thread `malloc`/`free` churn; fewer `mmap`/`munmap` syscalls & `IPI1` shootdowns; zero Wine/Chromium double-wrapping! | Very low (`hugetlb=1` simply calls `MADV_HUGEPAGE` on glibc heaps); revert: restore `MALLOC_ARENA_MAX=2` only | **SELECT (Phase 2A)** |
| **`C5-3`** | **Scoped `mimalloc 3.0` vs `jemalloc 5.3` Benchmark & Selective Preload** | Benchmark `glibc` vs `C5-2` vs `libjemalloc.so.2` vs `libmimalloc.so` (`apt install libmimalloc3`) on 4-thread `malloc` churn, Python 3, SQLite, and native emulators; apply scoped `LD_PRELOAD` ONLY to verified winners | **`1.5×–3.5×`** multi-threaded small-object allocation throughput on native C++/Python/SQLite workloads | Scoped ONLY (never global — preserves Wine/FEX/Chromium stability per `R-08`); revert: remove wrapper `LD_PRELOAD` | **SELECT (Phase 2A)** |
| **`C5-4`** | **Unify `-O3 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 -flto=auto` across DuoStack & `duolite-control`** | Add shared ARM64 optimization flags in root `duostack/CMakeLists.txt` (inherited by all 9 apps + `duo_shared` + `quickjs`) and `tools/duolite-control/CMakeLists.txt` | **`+5% to +15%`** CPU efficiency across Qt6 UI, QuickJS scripting, image/PDF/manga decode, and `duo-fan`/`duo-controller` | Zero runtime risk (verified clean build + selftests); revert: `git checkout CMakeLists.txt` | **SELECT (Phase 2A/2B)** |
| **`C5-5`** | **Propagate Allocator Env to All Shells + Trim `pthread.stack_cache_size`** | Mirror safe `GLIBC_TUNABLES` (including `glibc.pthread.stack_cache_size=8388608` = `8 MiB` vs `40 MiB`) into `/etc/profile.d/duo-gpu.sh` & `/etc/environment.d/60-duo-gpu.conf` | Reclaims up to `32 MiB`/process thread-stack cache RSS on multi-threaded apps; consistent tuning across desktop, CLI, and SSH | Zero risk; revert: restore `60-duo-gpu.conf` / `duo-gpu.sh` | **SELECT (Phase 2A)** |

---

### Stage 6: Binary Translation, JIT Compilers & Emulator CPU Backends

#### 6.1 Live Baseline Measurements (`10.55.0.1` + Local Repo)

| Engine / Runtime | Live Version & Config on `10.55.0.1` | Current SM6125 Tuning Status | Identified Gaps |
|---|---|---|---|
| **FEX-Emu (`ARM64EC` / `WOW64`)** | **`FEX-2612`** (`76adaa0f69d5`, `-DTUNE_CPU=cortex-a73`), `/etc/fex-emu/Config.json`: `DynamicL1Cache=0`, `MaxInst=500`, `VectorTSOEnabled=0`, `MemcpySetTSOEnabled=0`, `Multiblock=1`, `SMCChecks=mtrack`, `VolatileMetadata=1` | Heavily tuned in `EXP-19` (`3DMark Physics 8,408` mean / `8,608` peak; `FF6` locked `59.84 FPS`) | Not yet A/B-tested with **`64 KB` `CONT_PTE` mTHP on `VA_BITS=48`**, **`PREEMPT_LAZY` + `TEO`**, **`HalfBarrierTSOEnabled=1`**, or **`X87ReducedPrecision=1`** |
| **Box64 (Native Linux x86_64)** | **`box64 0.4.5+20261130.16bfa06-1`**, **`/etc/box64.box64rc` = stock upstream (`30,162 B`)** | **UNTUNED globally!** Only `duosteam-run` sets `BOX64_DYNAREC_*` for `wowbox64.dll` | Native Linux `box64` runs conservative defaults (`BIGBLOCK=1`, `CALLRET=0`, `WEAKBARRIER=0`, `FASTNAN=0`, `DYNACACHE=0`)! |
| **Dolphin (`dolphin-duo`)** | Debian `dolphin-emu 2503` (ARM64 JIT64 + VA48 Fastmem), `~/.config/dolphin-emu/Dolphin.ini` | `taskset -c 4-7`, **`uclampset -m 384`** | Lower `uclamp_min` (`384` vs `640`); JIT cache lacks `64 KB` mTHP |
| **ARMSX2 (`ps2-duo`)** | `/opt/armsx2` `3.0.1` (ARM64 EE/IOP/VU JIT, 4 GB VA48 Fastmem, MTVU) | `taskset -c 4-7`, **`uclampset -m 384`** | Lower `uclamp_min` (`384` vs `640`); JIT cache lacks `64 KB` mTHP |
| **Vita3K (`vita3k-duo`)** | `/opt/vita3k` (ARM64 Dynarmic JIT, extracted AppImage) | `taskset -c 4-7`, **`uclampset -m 384`** | Lower `uclamp_min` (`384` vs `640`); Dynarmic JIT lacks `64 KB` mTHP |
| **PPSSPP / Azahar / RetroArch** | Native ARM64 Cortex-A73 LTO/PGO builds (`EXP-03`) | `taskset -c 4-7`, `uclampset -m 640`, CRC32 dirty `DP-1` | Benefit automatically from Stages 1–5 (`64 KB` mTHP, `TEO`, `PREEMPT_LAZY`, `policy4 500 µs`, `glibc` IFUNC) |

#### 6.2 Information Flow & Where Cycles Are Lost
1. **ARMv8.0-A Memory-Ordering Tax (No `FEAT_LRCPC`, No `FEAT_LSE`):** Every x86 load/store under strict TSO emulation without ARMv8.3 `LDAPR` (`FEAT_LRCPC`) forces FEX/Box64 to emit `DMB ISH` barriers or `LDAR`/`STLR` sequential-consistency instructions, and every x86 `LOCK` atomic compiles into an `LDAXR`/`STLXR` LL/SC retry loop instead of single-instruction ARMv8.1 LSE atomics. Minimizing unnecessary barriers (`WEAKBARRIER`, `HalfBarrierTSOEnabled`, `VolatileMetadata`, `VectorTSO=0`) is worth `15–40%` on Cortex-A73!
2. **JIT Code Cache iTLB & L1i Pressure:** JIT engines (`FEX`, `Box64`, `Dolphin`, `ARMSX2`, `Dynarmic`, `HashLink`) jump across `32–128 MB` of dynamically generated executable code. Without `64 KB` `CONT_PTE` mTHP, frequent indirect branches across `4 KB` pages overflow A73's L2 TLB; conversely, overly aggressive block sizes (`BIGBLOCK=3` or `MaxInst=5000`) overflow A73's `64 KiB` L1i!
3. **Stock Native Box64 Defaults:** Running x86_64 Linux binaries/benchmarks/tools via `box64` without a Cortex-A73 global profile pays full jump-table lookup overhead on every `CALL`/`RET`, full NaN/rounding checks on every SSE op, and zero disk dynacache reuse.
4. **Under-Clamped Standalone Emulators (`384` vs `640`):** `dolphin-duo`, `ps2-duo`, and `vita3k-duo` clamp `uclamp_min=384` (`37.5%` capacity), allowing `schedutil` to sit at `902–1401 MHz` during uneven JIT/VU1 frames instead of snapping to `1536–1804 MHz` like `PPSSPPSDL` and `azahar` (`640`).

#### 6.3 Open-Source vs Closed-Source / Vendor Best Practices (Stage 6)

| Practice Area | Open-Source Best Practices | Closed-Source / Vendor Best Practices | SM6125 Applicability |
|---|---|---|---|
| **Box64 ARMv8.0-A Tuning** | **`ptitSeb/box64` community (SBC/RK3399/A73)**: `BIGBLOCK=2..3`, `CALLRET=1`, `FASTNAN=1`, `FASTROUND=1`, `WEAKBARRIER=1..2`, `SAFEFLAGS=1`, `NATIVEFLAGS=1`, `FORWARD=512`, `DYNACACHE=1`, keep `ALIGNED_ATOMICS=0` for safety | **Apple Rosetta 2 / Microsoft Prism**: aggressive static/cached AOT/dynacache translation + hardware TSO mode (unavailable on A73, so software barrier minimization is paramount) | **DIRECT WIN (`C6-1`)** — immediate `+15–35%` native Box64 uplift! |
| **JIT Hugepage Backing** | **FEX-Emu / JVM (`-XX:+UseTransparentHugePages`) / V8 / SpiderMonkey**: back JIT code caches with hugepages (`64 KB` `CONT_PTE` on ARM64) to slash iTLB misses | **Apple JSC / Meta HHVM / Nintendo JITs**: contiguous large-page code segments to eliminate instruction page-table walks | **DIRECT WIN (`C6-2`)** — re-test cleanly on `VA_BITS=48`! |
| **FEX ARMv8.0-A Barrier & x87 Tuning** | **FEX-Emu upstream**: `HalfBarrierTSOEnabled=1` (lighter acquire/release on non-LRCPC ARMv8.0), `X87ReducedPrecision=1` (64-bit HW FP instead of 80-bit SW emulation), `MaxInst=500` (`64 KiB` L1i fit) | **Proprietary x86-on-ARM Translators**: drop 80-bit x87 extended precision in favor of IEEE-754 double except for known legacy CAD/math apps | **DIRECT WIN (`C6-3`)** — A/B verify zero regressions! |
| **Emulator Scheduler Hints** | **Android GameManager / RetroArch / Dolphin**: pin JIT + GPU threads to BIG cluster (`4–7`) with `uclamp_min >= 512–640` and `1 µs` timer slack | **Console Emulation Layers (Switch NSO / Xbox BackCompat)**: dedicated high-clock P-core reservation + locked frame pacing | **DIRECT WIN (`C6-4`, `C6-5`)** |

#### 6.4 Stage 6 Interventions (`C6-1`..`C6-5`)

| ID | Intervention | Exact Mechanism | Expected Gain | Risk & 1-Cmd Revert | Phase 2 Status |
|---|---|---|---|---|---|
| **`C6-1`** | **SM6125 Cortex-A73 Global Native `Box64` Profile** | Add Cortex-A73 tuned defaults via `/etc/environment.d/60-duo-gpu.conf` / `/etc/box64.box64rc` (`BOX64_DYNAREC_BIGBLOCK=2` [A/B `2` vs `3`], `CALLRET=1`, `FASTNAN=1`, `FASTROUND=1`, `WEAKBARRIER=2`, `SAFEFLAGS=1`, `NATIVEFLAGS=1`, `FORWARD=512`, `DYNACACHE=1`, `ALIGNED_ATOMICS=0`) | **`+15% to +35%`** native `box64` x86_64 Linux CPU & game throughput (zero effect on `wowbox64.dll` safe mode) | Low (overridable per-binary in `box64rc` or `duosteam-run --cpu box64-safe`); revert: remove global vars | **SELECT (Phase 2A)** |
| **`C6-2`** | **`64 KB` `CONT_PTE` mTHP × JIT Code Cache A/B (`VA_BITS=48`)** | Re-benchmark `FEX-2612` (`duobench_cpu_x64` + `3DMark Ice Storm Physics`) and `Box64` with `C1-1` (`hugepages-64kB=madvise` vs `always`) on `7.2.11-nf-va48` | **`+2% to +8%`** JIT execution speed via `16×` iTLB/dTLB reach; validates whether `VA_BITS=48` resolved `EXP-05`'s `39-bit` regression | Low (immediate keep/reject via paired A/B); revert: `echo never > .../hugepages-64kB/enabled` | **SELECT (Phase 2A)** |
| **`C6-3`** | **FEX-2612 ARMv8.0-A (`HalfBarrierTSOEnabled=1`, `X87ReducedPrecision=1`, `MaxInst` fine-sweep)** | Paired A/B in `/etc/fex-emu/Config.json` on `duobench_cpu_x64`, `3DMark Physics`, and `FF6` under `PREEMPT_LAZY` + `TEO` | **`+3% to +12%`** on TSO-enabled / legacy x87 Win32 titles when scalar `TSOEnabled=1` is active | Low (verify zero visual/physics glitches; keep `DiskCache=0` per `R-07`); revert: restore `Config.json` | **SELECT (Phase 2A)** |
| **`C6-4`** | **Unify `uclamp_min=640` + `1 µs` Timer Slack on `dolphin-duo`, `ps2-duo`, `vita3k-duo`** | Raise `uclampset -m 384 → 640` in `overlay/usr/local/bin/{dolphin-duo,ps2-duo,vita3k-duo}` (matching `PPSSPPSDL`, `azahar`, `duosteam-run`) | Eliminates sub-peak `902–1401 MHz` A73 clock dips during uneven GC/PS2/Vita JIT frames; tighter 1% lows | Zero risk (respects `Balanced` `1804 MHz` cap & `74 °C` CPU-first Soft-DVFS); revert: `384` | **SELECT (Phase 2A)** |
| **`C6-5`** | **Emulator CPU/JIT Config Audit (`Dolphin.ini`, `ARMSX2`, `retroarch.cfg`)** | Verify `Dolphin` (`CPUThread=True`, `Fastmem=True`, `SyncGPU=False`), `ARMSX2` (`MTVU=True`, `InstantVU1=True`), and `RetroArch` (`audio_sync=true`, `threaded_data_runloop`) match A73 4-core budget (3 JIT/emu + 1 GPU/KWin) | Eliminates misconfigured interpreter/sync stalls across standalone emulators | Zero risk; revert: backup `.ini`/`.cfg` | **SELECT (Phase 2A)** |

---

## 4. Master Phase 2 Selection Matrix (30 Proposed → 26 Runtime Phase 2A + 4 Kernel/DTB Phase 2B)

| Stage | Phase 2A Immediate Runtime / Userspace A/B Candidates (4–5 per stage) | Phase 2B Kernel / DTB / Boot Opt-In Candidates |
|---|---|---|
| **Stage 1: Microarch / Cache / TLB** | `C1-1` (`64 KB` `CONT_PTE` mTHP), `C1-2` (`shmem=advise`), `C1-3` (`16 KB`+`64 KB` tiered mTHP), `C1-4` (`compaction_proactiveness=0`) | `C1-5` (SM6125 DT `cache-size` / `cache-line-size`) |
| **Stage 2: Memory / BIMC / VM / Zram** | `C2-1` (`zram` `lz4`+`zstd` multi-comp), `C2-2` (`max_map_count=1048576` + `stat_interval=15`), `C2-3` (`min_free_kbytes=65536` + watermarks), `C2-4` (Gaming BIMC DDR floor co-boost) | `C2-5` (`bwmon_ddr` thresholds / CPU-OPP→BIMC floor) |
| **Stage 3: Sched / DVFS / Idle / Preempt** | `C3-1` (`cpuidle` `teo`), `C3-2` (`PREEMPT_LAZY`), `C3-3` (Fix `duo-gamemode-ctl` `rate_limit_us` clobber + `250/500 µs`), `C3-4` (EEVDF `base_slice_ns`/`migration_cost_ns`/`autogroup`), `C3-5` (`NEXT_BUDDY` + `uclamp_min`) | — *(all 5 runtime-testable!)* |
| **Stage 4: Syscall / IPC / IRQ / Security** | `C4-2` (Cut `IPI1` via `mmap_threshold`+mTHP), `C4-3` (4-core A53 IRQ spread in `duo-irq-affinity`), `C4-4` (`TimerSlackNSec=1us`), `C4-5` (`ntsync`/`io_uring` audit) | `C4-1` (Opt-in `nospectre_v2` boot A/B measurement), `C4-5b` (`rcu_nocbs=4-7` if enabled) |
| **Stage 5: Userspace / `glibc` / Alloc / Build** | `C5-1` (`glibc.cpu.name` IFUNC sweep), `C5-2` (Global `GLIBC_TUNABLES` malloc/hugetlb), `C5-3` (Scoped `mimalloc 3.0`/`jemalloc 5.3`), `C5-4` (DuoStack `-O3 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 -flto=auto`), `C5-5` (Global env propagation + `8 MiB` stack cache) | — *(all 5 testable in Phase 2A!)* |
| **Stage 6: Translation / JIT / Emulators** | `C6-1` (Cortex-A73 global native `Box64` profile), `C6-2` (`64 KB` mTHP × FEX/Box64 on `VA_BITS=48`), `C6-3` (FEX `HalfBarrierTSO`/`X87ReducedPrecision`), `C6-4` (`uclamp_min=640` on GC/PS2/Vita), `C6-5` (Emulator JIT config audit) | — *(all 5 testable in Phase 2A!)* |

---

## 5. Empirical PRE vs POST Scorecard (`10.55.0.1`, `7.2.11-nf-va48`, 2026-12-05)

> [!IMPORTANT]
> **Verified Live on `10.55.0.1`:** Identical 2-iteration back-to-back runs of [`toolkit/bench/cpu-full-suite.sh`](../toolkit/bench/cpu-full-suite.sh) + `3DMark Ice Storm` (`Balanced 1804/950` and `Max 2016/950`, XWayland `--wayland 0 --mangohud 0`), matched thermal start (`53.2–54.1 °C`), **`0` GPU/SMMU/dmesg faults**, `tainted=0`, clean idle restore (`fan-profile=balanced`, `refcount=0`, `policy4/schedutil/rate_limit_us=500`), and **`toolkit/duo-health-check.sh` `PASS=23 WARN=0 FAIL=0`**.
>
> **Raw Artifacts:** [`docs/benchmarks/cpu_pre_baseline.json`](benchmarks/cpu_pre_baseline.json) (`492.74 s`, `0` faults) → [`docs/benchmarks/cpu_post_optimized.json`](benchmarks/cpu_post_optimized.json) (`435.93 s`, **`-11.5%`** total wall time, `0` faults).

### 5.1 Live Configuration Delta (PRE → POST)

| Subsystem | PRE Baseline (`cpu_pre_baseline.json`) | POST Optimized (`cpu_post_optimized.json`) |
|---|---|---|
| **ARM64 `CONT_PTE` mTHP** | `64kB=[never]`, `16kB=[never]`, `shmem=[never]` | **`64kB=[always]`**, **`16kB=[madvise]`**, **`shmem=[advise]`** |
| **VM & Compaction** | `compaction_proactiveness=20`, `extfrag=500`, `max_map_count=65530`, `stat_interval=1`, `min_free_kbytes=45056` | **`compaction_proactiveness=0`**, **`extfrag=750`**, **`max_map_count=1048576`**, **`stat_interval=15`**, **`min_free_kbytes=65536`** |
| **Zram Swap (`/dev/zram0`)** | Pure `zstd` (`2.7 GiB`) | **`lz4` primary + `zstd` idle recompression** (`duo-zram-recomp.timer`, A53 `0–3`) |
| **Preemption / Idle / EEVDF** | `PREEMPT_DYNAMIC=full`, `cpuidle=menu`, `base_slice=1.5 ms`, `mig_cost=0.5 ms`, `autogroup=1` | **`PREEMPT_DYNAMIC=lazy`**, **`cpuidle=teo`**, **`base_slice=3.0 ms`**, **`mig_cost=1.0 ms`**, **`autogroup=0`** |
| **A73 `schedutil` & Timerslack** | `policy4 rate_limit_us=1000` (clobbered post-Max); `50 µs` default timerslack | **`policy4/policy0 rate_limit_us=500`** (clobber fixed); **`TimerSlackNSec=1us`** on KWin/PipeWire |
| **A53 IRQ Balance** | `CPU0` stacked `uart2`+`glink-smem`+`bwmon`+`i2c`+`fan`+`msm` | **4-core A53 spread** (`-3.86M` / `~42%` offloaded from `CPU0`; **`0` SPIs on A73 `4–7`**) |
| **Userspace Allocator & Builds** | `GLIBC_TUNABLES=""` (`MALLOC_ARENA_MAX=2` user-only); `-O2` DuoStack/control | **Global `GLIBC_TUNABLES`** (`arena_max=4:tcache_count=64:mmap_threshold=512K:trim=1M:top_pad=256K:hugetlb=1:stack_cache=8M`); **`-O3 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 -flto=auto`** across 14 binaries |
| **Translation & Emulators** | Stock `/etc/box64.box64rc` (no `[*]`); `dolphin/ps2/vita3k-duo` `uclamp_min=384` | **Cortex-A73 `[*]` `/etc/box64.box64rc`** (before `[*setup*]`); unified **`uclamp_min=640`** across all emulators |

### 5.2 Complete 6-Stage PRE vs POST Benchmark Scorecard

| Stage | Benchmark Metric | PRE Baseline (Median, Spread) | POST Optimized (Median, Spread) | Measured Delta | Winning Interventions |
|---|---|---:|---:|---:|---|
| **S1 Cache/TLB** | Ptr-Chase `16 KB` (L1d) / `256 KB` (L2) | `2.55` (`0.0%`) / `12.41 ns` (`0.6%`) | **`2.54`** (`1.1%`) / **`11.81 ns`** (`0.1%`) | `-0.6%` / **`-4.8%`** | `C1-1`, `C1-4`, `C3-2` |
| **S1 Cache/TLB** | Ptr-Chase `2 MB` / `16 MB` (DRAM+TLB) | `214.71` (`0.5%`) / `328.05 ns` (`0.1%`) | **`211.76`** (`0.3%`) / **`297.61 ns`** (`4.2%`) | `-1.4%` / **`-9.3%`** | `C1-1` (`64 KB` `CONT_PTE`) |
| **S1 Cache/TLB** | **Ptr-Chase `64 MB` (DRAM + L2 TLB)** | `382.81 ns` (`0.5%`) | **`322.02 ns`** (`0.2%`) *(active gaming `1804 MHz` DDR: **`159.7 ns`**)* | **`-15.9%`** *(gaming **`-58.3%`**)* | `C1-1`, `C1-3`, `C1-4`, `C2-4` |
| **S1 Cache/TLB** | Ptr-Chase `64 MB` (`MADV_HUGEPAGE` floor) | `267.50 ns` (`1.7%`) | **`264.00 ns`** (`0.1%`) | **`-1.3%`** (`14×` tighter spread) | `C1-1`, `C1-4` |
| **S1 Core IPC** | Int ALU `4T` / FP32 NEON `1T` / `4T` | `3874.26` · `7.64` / `29.64 GFLOPS` | `3864.67` · **`7.70`** / `29.05 GFLOPS` | `-0.3%` · `+0.8%` / `-2.0%` | Baseline hardware ceiling |
| **S1 Core IPC** | **CRC32+ARX `4T`** / SGEMM-128 `4T` | `1395.91 MB/s` (`2.0%`) · `17.42 GFLOPS` | **`4289.59 MB/s`** (`2.7%`) · `17.28 GFLOPS` | **`+207.3%` (`3.07×`)** · `-0.8%` | `C1-1`, `C3-2`, `C3-4` |
| **S2 Memory/VM** | STREAM `64 MB` `1T` Copy / Triad (best) | `9686.7` / `9664.8 MB/s` | `9627.8` / **`9770.6 MB/s`** | `-0.6%` / **`+1.1%`** | `C1-1`, `C2-3` |
| **S2 Memory/VM** | STREAM `64 MB` `4T` Copy / Triad (`ebi=7216M`) | `6916.2` / `6154.8 MB/s` | `6423.9` / `5851.8 MB/s` | `-7.1%` / `-4.9%` *(warm DRAM variance)* | `C2-4` (gaming DDR `1804 MHz`) |
| **S2 Memory/VM** | **Anon Page Fault `64 MB` `1T`** | `29.39 K/s` (`557.53 ms`, `0.0%`) | **`289.27 K/s`** (**`56.63 ms`**, `0.4%`) | **`+884.3%` (`9.84×`, `-89.8%` ms)** | `C1-1`, `C1-4`, `C2-3` |
| **S2 Memory/VM** | **Anon Page Fault `64 MB` `4T`** | `78.05 K/s` (`209.91 ms`, `0.5%`) | **`875.81 K/s`** (**`18.73 ms`**, `5.7%`) | **`+1022.1%` (`11.22×`, `-91.1%` ms)** | `C1-1`, `C1-4`, `C2-3` |
| **S2 Zram/Comp** | **In-proc LZ4 `32 MB` Comp / Decomp** | `112.25` / `101.90 MB/s` | **`207.65`** / **`494.55 MB/s`** | **`+85.0%`** / **`+385.3%` (`4.85×`)** | `C1-1`, `C3-2`, `C3-4`, `C5-2` |
| **S2 Zram/Comp** | **`zstd -1` `32 MB` `1T` Comp / Decomp / `4T`** | `99.56` / `187.21` / `117.13 MB/s` | **`145.40`** / **`270.89`** / **`228.48 MB/s`** | **`+46.0%`** / **`+44.7%`** / **`+95.1%`** | `C1-1`, `C3-2`, `C3-4`, `C5-2` |
| **S2 Zram/Comp** | Direct `/dev/zram0` `64 KB` O_DIRECT Write (`C2-1`) | `121.8 MB/s` (`zstd`) | **`261.7 MB/s`** (`lz4` + `zstd` idle `1.75×`) | **`+114.9%` (`2.15×`)** | `C2-1` |
| **S3 Idle/Sched** | A73 Wakeup `2 ms` / `5 ms` (**Idle Desktop `teo`**) | `381.86` (`p99 682.7`) / `538.61 µs` (`p99 786.7`) | `415.65` (`p95 574.1`) / **`514.69 µs`** (`0.2%`) | `5ms avg -4.4%`, `2ms p95 -6.5%` (`0 mW` deep sleep kept) | `C3-1` (`teo`) |
| **S3 Idle/Sched** | **A73 Wakeup `2 ms` / `5 ms` (Active Gamemode)** | `381.86` (`p99 682.7`) / `538.61 µs` (`p99 786.7`) | **`34.74` (`p99 37.94`) / `35.31 µs` (`p99 42.39`)** | **`-90.9%` / `-93.4%` avg · `-94.4%` / `-94.6%` p99 (`0` spikes `>200 µs`!)** | `C3-1` (PM QoS `50 µs`) + `C4-4` (`1 µs` slack) |
| **S3 Idle/Sched** | **EventFD `8T` Ring Context Switch** | `453.22 µs/hop` (`2.3%`) | **`49.46 µs/hop`** (`18.4%`) | **`-89.1%` (`9.16×` faster!)** | `C3-1`, `C3-2`, `C3-4` |
| **S3 Idle/Sched** | **Contention `8T` on `4C` Fairness CoV** | `38.77%` (`1058.1 Mops/s`) | **`14.64%`** (`1.6%` spread · `1046.7 Mops/s`) | **`-62.2%` scheduling jitter** | `C3-2` (`PREEMPT_LAZY`), `C3-4` (`3ms/1ms`) |
| **S3 Idle/Sched** | `schedutil` Ramp `300→2016 MHz` (`policy4`) | `68.38 ms` *(clobbered to `1000 µs` post-Max)* | **`68.57 ms`** (`1.1%` spread; **`500 µs` preserved post-Max!**) | Eliminated post-Max `2×` regression | `C3-3` |
| **S4 Syscall/IPC** | `getpid()` Syscall / `clock_gettime()` vDSO | `28,802.1 ns` / `40.13 ns` | `28,808.4 ns` / `40.14 ns` | Unchanged (`C4-1` opt-in Phase 2B) | Security default preserved |
| **S4 Syscall/IPC** | **Futex Ping-Pong Cross-Core** / Same-CPU | `16,453.1` (`2.1%`) / `64,024.0 ns/op` | **`16,037.1`** (`0.1%`) / `64,212.6 ns/op` | **`-2.5%`** (`20×` tighter spread) / `+0.3%` | `C3-2`, `C3-4`, `C4-3` |
| **S4 Syscall/IPC** | **Stage 5 `IPI1` TLB Shootdowns (A73 `4–7`)** | `11,906` (`0.8%`) | **`5,453`** (`3.6%`) | **`-54.2%` fewer TLB shootdowns!** | `C1-1`, `C4-2`, `C5-2` (`hugetlb=1`) |
| **S5 Alloc/SIMD** | **`malloc/free` `4T` Small / Medium / Mixed** | `46.57` / `5.37` / `0.181 M/s` | **`50.44`** / **`7.69`** / **`0.222 M/s`** | **`+8.3%`** / **`+43.2%`** / **`+22.4%`** | `C5-2`, `C5-5` (`GLIBC_TUNABLES`) |
| **S5 Alloc/SIMD** | `glibc` `memcpy` / `memset` / `memcmp` `4 MB` | `4.53` / `9.65` / `4.72 GB/s` | **`4.95`** / **`11.29`** / **`4.94 GB/s`** | **`+9.3%`** / **`+16.9%`** / **`+4.6%`** | `C1-1` (`64 KB` mTHP), `C5-2` |
| **S5 Userspace** | **Python 3 Startup (avg) / JSON `5K` Round-Trip** | `139.26 ms` (`7.7%`) / `109.77 ms` (`0.5%`) | **`123.24 ms`** (`0.1%`) / **`67.11 ms`** (`0.3%`) | **`-11.5%`** / **`-38.9%`** | `C1-1`, `C3-2`, `C5-2` |
| **S5 Userspace** | **SQLite `20K` In-Memory Transactions** | `211.21 ms` (`0.1%`) | **`162.51 ms`** (`2.6%`) | **`-23.1%`** | `C1-1`, `C3-2`, `C5-2` |
| **S5 Native Apps** | DuoStack (`9` apps) + `duolite-control` (`-O3`+LTO) | `-O2` (SQLite 2K `768 ms`, search `4.78 ms`) | **`-O3 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 -flto=auto`** (`741 ms`, `4.68 ms`) | **`-3.5%` SQLite · `-16.6% to -48.6%` binary L1i size** | `C5-4` (`11/11` + `9/9` PASS) |
| **S6 Translation** | **`FEX-2612` `duobench_cpu_x64` (`s=3`)** | `2116.49 ms` / `141.75 pts` (`mt4 608.7`) | **`2091.53 ms` / `143.40 pts`** (`mt4 594.6`, `0.1%`) | **`-1.18%` total (`mt4 -2.31%`, `+1.65 pts`, bit-exact)** | `C1-1`, `C3-2`, `C3-4`, `C6-2` |
| **S6 Translation** | **`Box64 0.4.5` `duobench_cpu_elf_x64` (`s=3`)** | `2107.18 ms` / `142.35 pts` (`0.1%`) | **`2049.45 ms` / `146.35 pts`** (`0.1%`) | **`-2.74%` total (`+4.00 pts`, bit-exact)** | `C6-1` (`box64.box64rc`), `C6-2` |
| **S6 Translation** | **`Box64 0.4.5` `cpu_microbench_x86_64` Elapsed** | `0.780 s` (`4T int 2747.4 Mops/s`) | **`0.706 s`** (`4T int 2783.9 Mops/s`) | **`-9.5%` wall time · `+1.3%` 4T int** | `C6-1`, `C6-2` |
| **S6 Real Gaming** | **`3DMark Ice Storm` (`Balanced 1804/950`, XWayland)** | Overall `12,471` · Gfx `15,709` · **Phys `7,245`** (`23.00 FPS`) | **Overall `12,803` · Gfx `15,872` · Phys `7,636`** (**`24.24 FPS`**, `GT1 71.09 / GT2 67.05`) | **`+2.66%` Overall · `+5.40%` Physics · `+1.04%` Gfx** *(identical `53.2 °C` start, cooler GPU `71.2 °C`, quieter `7,536 RPM`, `0` faults)* | All Stages 1–6 Combined |
| **S6 Real Gaming** | **`3DMark Ice Storm` (`Max 2016/950`, XWayland)** | Overall `13,221` · Gfx `15,748` · **Phys `8,468`** (`26.88 FPS`) | **Overall `13,255` · Gfx `15,749` · Phys `8,529`** (**`27.08 FPS`**, `GT1 70.15 / GT2 66.88`) | **`+0.26%` Overall · `+0.72%` Physics** *(cooler A73 `75.4 °C`, `0` faults)* | All Stages 1–6 Combined |

### 5.3 Complete 30-Intervention A/B Decision Log (`C1-1`..`C6-5`)

| ID | Stage | Intervention | Empirical A/B Measurement (`10.55.0.1`) | Side Effects / Faults | Verdict |
|---|---|---|---|---|---|
| **`C1-1`** | S1 | `hugepages-64kB/enabled = always` (`VA_BITS=48`) | `ptr64M 382.8→322.0 ns (-15.9%)`, `pf1T 9.84×`, `pf4T 11.22×`, `FEX -1.2%`, `Box64 -2.7%`, `154K+` allocs / `0` fallbacks (`madvise`-only gave `0%` on un-advised heaps) | `0` faults, zero Wine/FEX regression | **KEPT (`always`)** |
| **`C1-2`** | S1 | `shmem_enabled = advise` | Clean `advise`-only promotion for aligned Wayland/Mesa shared buffers | `0` faults, zero RSS bloat | **KEPT (`advise`)** |
| **`C1-3`** | S1 | `hugepages-16kB/enabled = madvise` (tiered fallback) | `ptr64M 325.1→321.5 ns`, `0` fallbacks (`16kB=always` slightly worse at `324.0 ns`) | `0` faults | **KEPT (`madvise`)** |
| **`C1-4`** | S1 | `vm.compaction_proactiveness=0` + `extfrag_threshold=750` + `defrag=defer+madvise` | `ptr64M 321.5→319.3 ns`, `pf1T 291.5 K/s`; beat `defrag=madvise` (`324.1 ns`) | Eliminates background L2 thrash | **KEPT** |
| **`C1-5`** | S1 | SM6125 DT L1/L2 `cache-size` / `cache-line-size` / `cache-sets` | Verified clean patch target in `sm6125.dtsi` + `toolkit/kernel/build-dtb.sh` (currently `sysconf` L1/L2 = `0`) | Requires DTB rebuild (`/mnt/boot` untouched) | **AUDITED (Phase 2B)** |
| **`C2-1`** | S2 | `zram0` `lz4` primary + `zstd` idle recompression (`zram-generator.conf` + `duo-zram-recomp.timer`) | Direct `64 KB` O_DIRECT write **`121.8→261.7 MB/s (2.15×)`**, `4 KB` write `+36.8%`; `zstd` idle recompress restores exact `1.75×` ratio | Runs every `15m` on A53 `0–3`; `0` faults | **KEPT** |
| **`C2-2`** | S2 | `vm.max_map_count=1048576` + `vm.stat_interval=15` | `15×` fewer `vmstat_shepherd` wakeups; eliminates VMA exhaustion risk in Wine/FEX/browsers | Zero downside | **KEPT** |
| **`C2-3`** | S2 | `vm.min_free_kbytes=65536` + `watermark_boost_factor=0` + `watermark_scale_factor=125` | `pf1T 284.0→284.6 K/s`, `stream1T 9583→9631 MB/s`, order-4 `64 KB` headroom | `+20 MiB` free reserve on `5.3 GiB` RAM | **KEPT** |
| **`C2-4`** | S2 | Active-Gaming BIMC DDR floor verification (`interconnect_summary` + `950mhz-ddrbw.dtb`) | Proven live: when GPU is active in **both** `Balanced` (`600 MHz`) & `Max` (`950 MHz`), `ebi = 7,216,000 kB/s` (`1804 MHz` DDR), cutting `ptr64M` **`382.8→159.7 ns (-58.3%)`**; `1b8e200.pmu` has no writable sysfs | `0 mW` idle cost | **PROVEN / KEPT** |
| **`C2-5`** | S2 | Kernel/DTB `bwmon_ddr` thresholds / CPU-OPP→BIMC floor (`memlat`-equivalent) | Solves remaining CPU-only non-GPU `547 MHz` DDR floor in `0093` / `sm6125.dtsi` | Requires kernel/DTB rebuild | **AUDITED (Phase 2B)** |
| **`C3-1`** | S3 | `cpuidle` `menu → teo` + existing gamemode PM QoS (`50 µs`) | Idle `EventFD 8T` **`453.2→49.5 µs/hop (-89.1%)`**, `cont cov 38.8→14.6%`; active gamemode PM QoS drops wakeup p99 **`-94.4%`** | `0 mW` idle power regression | **KEPT (`teo`)** |
| **`C3-2`** | S3 | `PREEMPT_DYNAMIC`: `full → lazy` | `EventFD -11.3%`, `cont cov -50%` (`29.2→13.8%`), `FEX` flat (`+0.2%`) | `0` PipeWire xruns | **KEPT (`lazy`)** |
| **`C3-3`** | S3 | Fix `duo-gamemode-ctl` `rate_limit_us` reset bug + `250/500/1000 µs` A/B | `on-max → off` now preserves `policy4/policy0 rate_limit_us=500` (`67.8–68.6 ms` ramp); **`250 µs` regressed `+2.4 ms` (`70.2 ms`) → REJECTED** | Zero risk | **KEPT @ `500 µs` (`250 µs` REJECTED)** |
| **`C3-4`** | S3 | EEVDF `base_slice_ns=3 ms` + `migration_cost_ns=1 ms` + `sched_autogroup_enabled=0` | `cont cov 22.7→8.9–14.6%`, `futexX -2.5%`, best `FEX` (`2090 ms`); **`4 ms` slice & `2 ms` migcost regressed `pipeX +24%` → REJECTED** | `0` audio/UI regression | **KEPT (`3ms`/`1ms`/`0`)** |
| **`C3-5`** | S3 | `NEXT_BUDDY` sched feature + interactive `uclamp_min` audit | **`NEXT_BUDDY` regressed `pipeX +24.2%` (`81.4→101.1 µs`) → REJECTED**; `session.slice`/`app.slice` `uclamp.min=60` verified active & kept | Preserves optimal pipe latency | **`NEXT_BUDDY` REJECTED; `uclamp=60` KEPT** |
| **`C4-1`** | S4 | Spectre v2 EL3 `SMC` (`nospectre_v2`) — Read-Only Audit | Confirmed `getpid() = 28.80 µs` (`28,808 ns`) EL3 `SMCCC_ARCH_WORKAROUND_1` cliff; boot entry lives on `/mnt/boot/loader/entries/duolinux.conf` (`vfat ro`) | Security tradeoff; opt-in secondary boot entry recommended | **AUDITED (Phase 2B Opt-In)** |
| **`C4-2`** | S4 | Cut `IPI1` TLB shootdowns via `64 KB` mTHP + `GLIBC_TUNABLES` (`mmap_threshold=512K`, `hugetlb=1`) | Stage 5 `IPI1` dropped **`11,906 → 5,453 (-54.2%)`** (`-34.0%` from mTHP alone + additional `-36.8%` from `GLIBC_TUNABLES`) | `0` faults | **KEPT & VERIFIED** |
| **`C4-3`** | S4 | 4-core A53 IRQ spread in `duo-irq-affinity` | Offloaded **`3.86M` (~42%)** of `CPU0` IRQs across `CPU1` (`gpu`/`venus`/`glink-smem`/`bwmon`), `CPU2` (`mmc`/`dwc3`/`uart*`), `CPU3` (`WLAN_CE`/`i2c`/`soundwire`) | **`0` peripheral SPIs on A73 `4–7`** | **KEPT** |
| **`C4-4`** | S4 | `TimerSlackNSec=1us` drop-ins (`plasma-kwin_wayland`, `pipewire`, `pipewire-pulse`) | Combined with gamemode PM QoS: `2 ms` wakeup **`381.9→34.7 µs (-90.9%)`**, `5 ms` **`538.6→35.3 µs (-93.4%)`**, **`0` spikes `>200 µs`** | `0` wakeups on idle background daemons | **KEPT** |
| **`C4-5`** | S4 | `/dev/ntsync`, `io_uring`, `vDSO` & `CONFIG_RCU_NOCB_CPU` audit | Verified `/dev/ntsync` (`0666`), `io_uring_disabled=0` (`CONFIG_IO_URING_ZCRX=y`), `vDSO=40.14 ns`; `CONFIG_RCU_NOCB_CPU` not compiled in | Clean audit | **VERIFIED** |
| **`C5-1`** | S5 | `glibc 2.41` `glibc.cpu.name` IFUNC sweep (`12` targets on A53 + A73) | `0` SIGILL; `emag` regressed `memset 4KB -24%`, `a64fx` `memcmp 4MB -13%`, `ares` A53 `memset -9.7%`; `generic`/`thunderx2t99` tied `unset` | Keeping `unset` is already optimal | **REJECTED** |
| **`C5-2`** | S5 | Global `GLIBC_TUNABLES` (`arena_max=4:tcache_count=64:mmap_threshold=512K:trim=1M:top_pad=256K:hugetlb=1`) | `malloc 4T` small **`+8.3%`** (`+177%` vs `arena2`), medium **`+43.2%`** (`+556%` vs `arena2`), mixed **`+22.4%`**, **`IPI1 -54.2%`**, Python JSON **`-38.9%`**, SQLite **`-23.1%`** | Zero Wine/FEX/Chromium regression | **KEPT** |
| **`C5-3`** | S5 | `libjemalloc2 5.3.0` vs `libmimalloc3 3.0.1` scoped `LD_PRELOAD` A/B | `jemalloc`: `mix 3.19 M/s (17.6×)`, `IPI1 34 (-99.7%)`, `+17.6 ms` startup cost; **`mimalloc 3.0` regressed `small 4T -75%` (`50.3→12.4 M/s`) on non-LSE ARMv8.0-A** | `libmimalloc3` purged; `libjemalloc2` kept pre-installed for opt-in scoped use | **`mimalloc` REJECTED; `jemalloc` OPT-IN** |
| **`C5-4`** | S5 | Unify `-O3 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 -flto=auto` across DuoStack (`9` apps) + `duolite-control` | Zero-warning ARM64 cross-build (`184/184` + `8/8`), 14 stripped binaries deployed; `duosteam` SQLite 2K **`-3.5%`**, LTO shrank binaries **`-16.6% to -48.6%`** (`64 KiB` L1i relief) | `duosteam-selftest 11/11`, `duoretroid-selftest 9/9` PASS | **KEPT & DEPLOYED** |
| **`C5-5`** | S5 | Global `GLIBC_TUNABLES` shell + systemd propagation & `pthread.stack_cache_size=8 MiB` | Reclaims up to `32 MiB`/process thread-stack cache RSS; verified live in login shells, `environment.d`, and active `systemd --user` | Zero regression | **KEPT** |
| **`C6-1`** | S6 | Cortex-A73 global `[*]` profile in `/etc/box64.box64rc` (before `[*setup*]` overrides) | `duobench_cpu_elf_x64` **`2107.2→2049.5 ms (-2.74%, 146.35 pts, bit-exact)`**, `microbench_x86_64` **`0.780→0.706 s (-9.5%)`**; **`CALLRET=1/2` (`-8..-9%`) & `BIGBLOCK=3` REJECTED** | Upstream per-app overrides preserved | **KEPT & DEPLOYED** |
| **`C6-2`** | S6 | `64 KB` `CONT_PTE` mTHP × `FEX-2612` & `Box64` synergy on `VA_BITS=48` | FEX `2116.5→2091.5 ms (-1.18%, mt4 -2.31%)`, Box64 `-2.74% / -9.5%`, **`3DMark Balanced Physics +5.40%` (`7,245→7,636`)** | 100% bit-exact, `0` faults (resolved old `39-bit` `EXP-05` issue) | **VERIFIED** |
| **`C6-3`** | S6 | `FEX-2612` extra non-LRCPC knobs (`HalfBarrierTSOEnabled`, `X87ReducedPrecision`, `ABIMerged`) | `HalfBarrierTSOEnabled=1` regressed **`+0.74%`**; `X87ReducedPrecision=1` flat/noise; `ABIMerged` not compiled in FEX-2612 | `/etc/fex-emu/Config.json` kept spotless | **REJECTED** |
| **`C6-4`** | S6 | Unify `uclamp_min=640` across `dolphin-duo`, `ps2-duo`, `vita3k-duo` | Upgraded both DuoRetroid-owned and standalone paths (`384→640`, skipping `quiet`), matching `PPSSPPSDL`, `azahar`, `duosteam-run` | `bash -n` + `apply-global-defaults.sh` PASS | **KEPT & DEPLOYED** |
| **`C6-5`** | S6 | Emulator CPU/JIT thread & affinity audit (`Dolphin`, `ARMSX2`, `Vita3K`, `PPSSPP`, `Azahar`, `RetroArch`, `DuoRetroid`) | Verified all 6 live configs: JIT64/EE/VU/Dynarmic/Fastmem/Vulkan active, zero A53 spillover or interpreter fallbacks | Clean audit | **AUDITED & CLEAN** |

### 5.4 Phase 2B Boot-Time & DTB Follow-Ups (Implemented & Verified in Section 7)

The three kernel/DTB-level opportunities characterized during Phase 2A (`C4-1`, `C1-5`, `C2-5`) were subsequently built, safely flashed to `/mnt/boot` (`ro`) with untouched hardened fallback (`duolinux-hardened.conf`), and verified across 2 consecutive cold reboots (`52/52 PASS`) — see **Section 7** below for the complete architecture, 4-way benchmark progression, and 1-command security toggle (`toolkit/kernel/toggle-spectre-v2.sh`).

---

## 6. Phase 3: 18 Novel SM6125 CPU Interventions (`N1-1`..`N6-3`), 3-Way Scorecard & 2× Cold-Reboot `49/49` Persistence Proof

Building on the `91c82fe` industry baseline, Phase 3 engineered and empirically A/B-tested **18 novel, SM6125 silicon-specific CPU optimizations** across all 6 stages (**10 KEPT, 8 honestly REJECTED**), followed by a complete global propagation & boot-persistence hardening pass verified across **2 consecutive clean cold reboots** (`sync && reboot`, zero manual runtime tweaks) and a full post-reboot re-benchmark ([`cpu_post_novel.json`](benchmarks/cpu_post_novel.json)).

### 6.1 Complete 18-Intervention Novel Decision Log (`N1-1`..`N6-3`: 10 KEPT · 8 REJECTED)

| ID | Stage | Novel SM6125 Intervention | Live Empirical A/B Result (`10.55.0.1`) | Verdict |
|---|---|---|---|---|
| **`N1-1`** | S1 | **Hybrid Multi-Order ARM64 mTHP Ladder** (`2048kB`+`512kB`+`64kB=always`, `16kB=madvise`, `defrag=defer+madvise`) | Paired vs `64kB`-only: `ptr_chase 64MB` **`335.6→262.6 ns (-21.7%)`**, `pf 64MB 1T` **`7.0×`** (`56.3→8.1 ms`), `4T` **`2.6×`**, `FEX-2612` `+1.7%`; `2048kB` fallbacks dropped `48→2` (`512kB` caught 149 allocs w/ `0` fallbacks); system `AnonPages` `+0.24%` | **KEPT** (`99-duo-mm-perf.conf`) |
| **`N1-2`** | S1 | `process_madvise(MADV_COLLAPSE)` Hot-Code & JIT PMD Promoter | Works standalone (`AnonHugePages` `0→64 MiB`, `FilePmdMapped=10 MiB`), but redundant on top of `N1-1` (`2048kB=always` already faults PMD pages; collapsed `0 MiB` `.text` in FEX/Wine) | **REJECTED** |
| **`N1-3`** | S1 | **A73 Shared `1 MiB` L2 Contention Study + `shmem_enabled=within_size`** | Mapped L2 cliff (`3T×512KB 22.2 ns` vs `4T×512KB 222.2 ns`, `-8.8×`; split A73+A53 `4.8×` faster, validating A53 OS isolation). `shmem=within_size` vs `advise`: `64MB` fault **`-97.2%` (`35.7×`)**, memcpy **`+26.8–69.8%`**, ptr-chase **`-52.4%`**, `0 kB` small-file bloat | **KEPT (`within_size`)** (`99-duo-mm-perf.conf`) |
| **`N2-1`** | S2 | **Dynamic BIMC/LPDDR4X Co-Booster** (`5900000.gpu/power/control=on` during active gaming + `/usr/local/bin/duo-ddr-boost`) | Locks `ebi = 7,216,000 kB/s` (`1804 MHz` LPDDR4X-1866) even under pure CPU bursts: `ptr_chase 2/16/64MB` **`-49.1% / -49.3% / -50.5%`** (`148.9 ns` post-reboot!), Python JSON `-12.6%`, SQLite `-6.6%`; `+279 mW` active ONLY (`0 mW` idle on `auto` restore; `quiet` stays `auto`) | **KEPT** (`duo-gamemode-ctl` + `duo-ddr-boost`) |
| **`N2-2`** | S2 | MGLRU `min_ttl_ms` + `vm.swappiness` Memcg Pressure Calibration | Flat across `ttl=0..4000 ms` & `swp=60..180` under pure-anon and mixed file+anon memcg pressure; baseline `1000 ms` + `150` held `0` anon swap | **REJECTED** |
| **`N2-3`** | S2 | Per-Block-Device Queue Differentiation (`mmcblk1` / `zram0`) | Baseline `none, ra=256, rq_affinity=1` beat `mq-deadline`, `kyber`, and `ra=128/rq2` on QD8 randread (`10,120 IOPS`) & SQLite WAL (`57.4 ms`); `zram0` neutral | **REJECTED** |
| **`N3-1`** | S3 | **Asymmetric A73-Only `cpuidle state1` Gating** (`cpu4..7/cpuidle/state1/disable=1`, A53 `0..3` stays `0`) | Matches global `/dev/cpu_dma_latency=50` on A73 wakeup (`2ms` **`35.6 µs` avg / `39.8 µs` p99 / `0` spikes `>200 µs`**) while preserving **`90.7%` A53 deep `state1` power-collapse** (`5,825` entries vs `0.0%` global), `-0.3 °C` cooler, eliminates `pmqos.pid` daemon | **KEPT** (`duo-gamemode-ctl`) |
| **`N3-2`** | S3 | **EEVDF `sched/features` Micro-Surgical Sweep (`NO_PLACE_LAG`)** | 3-rep paired (`3/3` zero overlap): `FEX-2612 mt4` **`-8.8%`** (`596.7→544.2 ms`), `FEX total` `-2.5%`, `EventFD 8T` `-12.0%`, `8T/4C` CoV `-29.7%`, Box64 neutral. Rejected `HRTICK`, `NO_DELAY_DEQUEUE`, `NO_RUN_TO_PARITY`, `NO_TTWU_QUEUE`, `NO_PREEMPT_SHORT` | **KEPT (`NO_PLACE_LAG`)** (`99-duo-mm-perf.conf` + `duo-apply-uclamp`) |
| **`N3-3`** | S3 | **Background `uclamp_max=40` Thermal & Power Rail Ceiling** (`system.slice` + `background.slice`) | Hits exact A53 V-F knee (`1805→1306 MHz`), cutting board power **`-105 mW`**, peak A53 temp `-2.0 °C`, peak A73 temp **`-5.5 °C` (`76.7→71.2 °C`, below 74 °C Soft-DVFS!)**, foreground A73 held `2016 MHz`, `0` PipeWire xruns | **KEPT** (`duo-apply-uclamp` + `duo-uclamp-late`) |
| **`N4-1`** | S4 | **Adaptive `WFE`/`CNTVCT_EL0` Spin-Before-Futex Micro-Shim (`libduo_fastsync.so`)** | Tailored to SM6125's `28.8 µs` EL3 SMC cliff (POSIX-safe, opt-in `/usr/local/lib/libduo_fastsync.so`, NEVER in `/etc/ld.so.preload`): 4T A73 contended mutex **`+18.3%` (`500 ns`), `+34.3%` (`2 µs`), `+59.6%` (`5 µs`), `+31.8%` (`25 µs`, `vcsw -45.9%`)** | **KEPT (Opt-In)** (`toolkit/perf/duo_fastsync.c`) |
| **`N4-2`** | S4 | `seccomp`/`audit`/`bpf_jit_harden`/`tracing` Syscall-Path Audit | Audited live: KWin/Xwayland/DBus/Plasma all `Seccomp: 0`, `auditd` inactive, `bpf_jit_harden=0`, ftrace off; `28.8 µs` floor confirmed hardware EL3 SMC | **REJECTED (Already Lean)** |
| **`N4-3`** | S4 | `AF_UNIX` Socket Buffer & `busy_poll` IPC Tuning | 3-rep A/B flat across `rmem/wmem_default=512K`, `tcp_fastopen=3`, `busy_poll=50` (`unix_stream 84.6 vs 84.8 µs`, `64K BW 1035 vs 1038 MB/s`) | **REJECTED** |
| **`N5-1`** | S5 | Cortex-A73 `STNP`/`DC ZVA` Streaming Micro-Library (`libduo_fastmem.so`) | `glibc 2.41` already uses `DC ZVA` + A73 HW write-streaming (`10,182 MB/s` zero L2 eviction vs `STNP` `8,861 MB/s -13.0%`); `STNP` regressed `-23%..-32%` on A53 | **REJECTED** |
| **`N5-2`** | S5 | **Scoped `libjemalloc 5.3` on Native ARM64 Emulators** | **`PPSSPPSDL` KEPT:** `IPI1 -3.9%`, `RSS -2.5 MiB`, `6/6` clean, locked `59.94 FPS`. **Rejected on `Play!` (`+58.9 MiB` RSS) & `Azahar` (`+55.3 MiB` RSS)** | **KEPT (`PPSSPPSDL` Only)** |
| **`N5-3`** | S5 | On-Device PGO + LTO on `duosteam` (`26` `.gcda` profiles) | 5-rep interleaved A/B flat (`SQLite 635→633 ms -0.3%`, `search 4.50→4.50 ms`, `total +0.18%`); hot cycles live inside system `libsqlite3`/`libQt6` | **REJECTED** |
| **`N6-1`** | S6 | `FEX-2612` Cortex-A73 JIT/Buffer Source Prototypes (`Align16B`, `MAX_L1_ENTRIES=64K`) | v1 `Align16B` regressed `mt4 +2.4%` (I-cache line shift); v2 `64K` L1 lookup table neutral (`+0.03%`). Stock `-mcpu=cortex-a73` `FEX-2612` is optimal | **REJECTED** |
| **`N6-2`** | S6 | **Virtualized 4-Core BIG-Only Windows Topology (`libduo_winetopo.so`)** | **HUGE WIN!** Vanilla Hangover Wine 11.16 ignores `WINE_CPU_TOPOLOGY` and exposes all 8 cores under `taskset -c 4-7`. Direct-glibc zero-`dlsym` (`__sysconf`/`_IO_fopen`, MangoHud-safe!) shim mirrors `sched_getaffinity()` (`NUMBER_OF_PROCESSORS=4`): **`3DMark Balanced` `12,471→13,308` (`Physics +22.2%` to `8,851`!)**, **`Max` `13,221→13,855` (`Physics +16.7%` to `9,878` / `31.36 FPS`!)**, `duobench` `p99 -15.1%`, cooler! | **KEPT** (`duo_winetopo.c` + `duosteam-run` + `duosteam-3dmark-runner`) |
| **`N6-3`** | S6 | **Advanced `Box64 0.4.5` Dynarec Sweep (`BOX64_DYNAREC_DF=0` + `NOBANNER=1`)** | 16-config sweep + 3-rep confirmation: `DF=0` cuts `duobench_cpu_elf_x64` **`-3.05%`** (`mt4 -7.50%`, `3/3` zero overlap, bit-exact), `DF=1` safety override kept under `[*setup*]`/`[*install*]`. Rejected `BIGBLOCK=3`, `DIRTY=1`, `PAUSE=1/3`, `WAIT=0` | **KEPT** (`/etc/box64.box64rc`) |

### 6.2 Full 3-Way Post-Reboot Scorecard (`PRE f86e01d → Industry 91c82fe → Novel Final`)

> [!IMPORTANT]
> **Genuine Post-Reboot Cold-Boot State (`10.55.0.1`):** Measured after **2 consecutive clean cold reboots** (`sync && reboot`, ZERO manual runtime tweaks) with identical 2-iteration [`cpu-full-suite.sh`](../toolkit/bench/cpu-full-suite.sh) protocol ([`cpu_pre_baseline.json`](benchmarks/cpu_pre_baseline.json) → [`cpu_post_optimized.json`](benchmarks/cpu_post_optimized.json) → [`cpu_post_novel.json`](benchmarks/cpu_post_novel.json)), `0` GPU/SMMU/dmesg faults, `tainted=0`.

| Stage | Benchmark Metric | PRE (`f86e01d`) | Industry (`91c82fe`) | Novel Final (Cold Boot #2) | Novel vs PRE | Novel vs Industry |
|---|---|---:|---:|---:|---:|---:|
| **Overall** | Total 6-Stage + 3DMark Wall Time (`s`) | `492.74` | `435.93` | **`426.85`** | **`-13.4%`** | **`-2.1%`** |
| **S1 Cache** | Ptr-Chase `16 KB` (L1d) / `256 KB` (L2) (`ns`) | `2.55` / `12.41` | `2.54` / `11.81` | **`1.84`** / **`11.43`** | **`-28.0%`** / **`-7.9%`** | **`-27.6%`** / **`-3.2%`** |
| **S1 TLB** | Ptr-Chase `16 MB` / `64 MB` (**Idle BIMC**, `ns`) | `328.05` / `382.81` | `297.61` / `322.02` | **`272.86`** / **`274.12`** | **`-16.8%`** / **`-28.4%`** | **`-8.3%`** / **`-14.9%`** |
| **S1+S2** | **Ptr-Chase `2 / 16 / 64 MB` (`duo-ddr-boost` Active `1804 MHz` BIMC)** | `214.7 / 328.1 / 382.8` | `— / — / 159.7` | **`107.6 / 145.3 / 148.9 ns`** | **`-49.9 / -55.7 / -61.1%`** | **`-6.7%`** (`64 MB`) |
| **S1 IPC** | `CRC32+ARX 4T` (`MB/s`) | `1,395.91` | `4,289.59` | **`4,163.23`** | **`2.98×` (`+198.2%`)** | `-2.9%` |
| **S2 VM** | **Anon Page Fault `64 MB` `1T` (`K/s` / `ms`)** | `29.39` (`557.5 ms`) | `289.27` (`56.6 ms`) | **`1,949.33`** (**`8.40 ms`**) | **`66.3×` (`-98.5%` ms!)** | **`6.74×` (`-85.2%` ms!)** |
| **S2 VM** | **Anon Page Fault `64 MB` `4T` (`K/s` / `ms`)** | `78.05` (`209.9 ms`) | `875.81` (`18.7 ms`) | **`2,068.68`** (**`7.92 ms`**) | **`26.5×` (`-96.2%` ms!)** | **`2.36×` (`-57.7%` ms!)** |
| **S2 Zram** | In-proc LZ4 `32 MB` Comp / Decomp (`MB/s`) | `112.25` / `101.90` | `207.65` / `494.55` | **`212.25`** / **`503.50`** | **`+89.1%`** / **`4.94×`** | **`+2.2%`** / **`+1.8%`** |
| **S3 Sched** | Active Gamemode Wakeup `2 ms` / `5 ms` (`avg` / `p99`, `µs`) | `381.9 (682.7)` / `538.6 (786.7)` | `34.7 (37.9)` / `35.3 (42.4)` | **`35.6 (39.8)` / `36.1 (48.8)`** (`0` spikes `>200 µs`, **A53 keeps `90.7%` C1 sleep!**) | **`-90.7% / -93.3%`** | Parity + `90.7%` A53 deep sleep |
| **S3 Sched** | `EventFD 8T` Ring (`µs/hop`, Idle / Gamemode) | `453.22` | `49.46` / `53.57` | **`54.04`** / **`43.97`** | **`-88.1%`** / **`-90.3%`** | **`-17.9%`** (gamemode) |
| **S4 IPC** | Stage 5 `IPI1` TLB Shootdowns (A73 `4–7`) | `11,906` | `5,453` | **`5,461`** | **`-54.1%`** | `+0.1%` |
| **S5 User** | **Python 3 Startup (avg) / JSON `5K` / SQLite `20K` (Idle BIMC)** | `139.3` / `109.8` / `211.2 ms` | `123.2` / `67.1` / `162.5 ms` | **`111.5` / `62.8` / `153.8 ms`** | **`-19.9 / -42.8 / -27.2%`** | **`-9.5 / -6.5 / -5.3%`** |
| **S5+S2** | **Python JSON `5K` / SQLite `20K` (`duo-ddr-boost` Active BIMC)** | `109.8` / `211.2 ms` | `67.1` / `162.5 ms` | **`56.41` / `146.89 ms`** | **`-48.6%` / `-30.5%`** | **`-15.9%` / `-9.6%`** |
| **S6 FEX** | **`FEX-2612` `duobench_cpu_x64` (`s=3`, total / `mt4` / score)** | `2116.5` / `608.7 ms` / `141.8` | `2091.5` / `594.6 ms` / `143.4` | **`2073.9` / `573.9 ms` / `144.7`** | **`-2.0%` (`mt4 -5.7%`)** | **`-0.8%` (`mt4 -3.5%`)** |
| **S6 Box64** | **`Box64 0.4.5` `duobench_cpu_elf_x64` (`s=3`, total / `mt4` / score)** | `2107.2` / `536.7 ms` / `142.4` | `2049.5` / `524.9 ms` / `146.4` | **`2013.8` / `497.6 ms` / `149.0`** | **`-4.4%` (`mt4 -7.3%`)** | **`-1.7%` (`mt4 -5.2%`)** |
| **S6 Game** | **`3DMark Ice Storm` (`Balanced 1804/950`, XWayland)** | **`12,471`** (`Gfx 15,709` · **`Phys 7,245`** `23.00 FPS`) | **`12,803`** (`Gfx 15,872` · **`Phys 7,636`** `24.24 FPS`) | **`13,308`** (`Gfx 15,546` · **`Phys 8,851`** **`28.10 FPS`**, `GPU 63.0 °C`) *(no-winetopo: `12,792` / `Phys 7,777`)* | **`+6.71%` Overall · `+22.17%` Physics!** | **`+3.94%` Overall · `+15.91%` Physics!** |
| **S6 Game** | **`3DMark Ice Storm` (`Max 2016/950`, XWayland)** | **`13,221`** (`Gfx 15,748` · **`Phys 8,468`** `26.88 FPS`) | **`13,255`** (`Gfx 15,749` · **`Phys 8,529`** `27.08 FPS`) | **`13,855`** (`Gfx 15,657` · **`Phys 9,878`** **`31.36 FPS`**, `GPU 63.6 °C`) *(no-winetopo: `13,402` / `Phys 8,782`)* | **`+4.80%` Overall · `+16.65%` Physics!** | **`+4.53%` Overall · `+15.82%` Physics!** |

### 6.3 2× Consecutive Cold-Reboot Global Persistence Proof (`49/49` + `23/23`)

To prove zero ephemeral drift across boots, [`toolkit/verify-global-persistence.sh`](../toolkit/verify-global-persistence.sh) asserts **49 live OS invariants** across kernel/EEVDF/`cpuidle`/`schedutil`, hybrid mTHP + `shmem=within_size` + MGLRU + `zram0` multi-comp + 14 sysctls, IRQ/workqueue/A73 isolation + `uclamp.max=40` + `TimerSlackNSec<=1us`, GPU `devfreq`/Mesa/`drirc`/`mpv`/NightLight, 15 global env vars inside `systemd --user` + login shell + `kwin_wayland` + `plasmashell`, and `FEX`/`Box64`/`libduo_winetopo.so`/`libduo_fastsync.so`/emulator wrappers:

- **Cold-Boot Race Caught & Fixed:** Initial Reboot #1 returned `48/49` (`C05` caught `user@1000.service/background.slice/cpu.uclamp.max=max` because `duo-apply-uclamp` ran before Plasma spawned `background.slice`). Added a non-blocking 12 s `duo-uclamp-late` transient timer + reinforced `debugfs`/`cpuidle`/`schedutil` ordering inside `duo-apply-uclamp` and mirrored `overlay/etc/systemd/system/user@1000.service.d/10-duo-uclamp.conf`.
- **Post-Fix Clean Reboot #1 (`up 77 s`, zero manual tweaks):** `verify-global-persistence.sh` **`PASS=49 FAIL=0`**, `duo-health-check.sh` **`PASS=23 WARN=0 FAIL=0`**.
- **Post-Fix Clean Reboot #2 (`up 82 s` & post-benchmark `up 3218 s`, zero manual tweaks):** `verify-global-persistence.sh` **`PASS=49 FAIL=0`**, `duo-health-check.sh` **`PASS=23 WARN=0 FAIL=0`**, `apply-global-defaults.sh --validate-only` **PASS**.

---

## 7. Phase 2B Boot & DTB Frontier (`C4-1`, `C1-5`, `C2-5`), 4-Way Progression Scorecard & 2× Cold-Reboot `52/52` Proof

Phase 2B unlocked the three remaining silicon- and boot-level bottlenecks previously queued out of runtime Phase 2A — eliminating SM6125's `28.8 µs` per-syscall EL3 TrustZone SMC trap, populating exact Kryo-260 L1/L2 cache topology in the DTB, and replacing the stalled `1b8e200.pmu` `qcom-bwmon` table with a decoupled responsive BIMC OPP ladder — while keeping `/mnt/boot` (`/dev/mmcblk1p88`) mounted `ro`, preserving an untouched hardened fallback boot entry (`duolinux-hardened.conf`), and providing 1-command security toggle & rollback tooling.

### 7.1 Technical Breakdown of the 3 Phase 2B Unlocks

| ID | Unlock & Artifacts | Root-Cause Architecture & Exact Mechanism | Verified Hardware Impact (`10.55.0.1`, `0` Faults) |
|---|---|---|---|
| **`C4-1`** | **EL3 TrustZone SMC Bypass (`nospectre_v2 ssbd=force-off`)**<br/>`toolkit/kernel/install-phase2b-boot.sh`, `toolkit/kernel/toggle-spectre-v2.sh` | Auditing `arch/arm64/kernel/proton-pack.c` revealed that on SM6125 Cortex-A73, `nospectre_v2` removes `ARM_SMCCC_ARCH_WORKAROUND_1` (context-switch BTB flush: `28.75 → 27.41 µs`), while the remaining `27.4 µs` per-syscall EL3 trap came from **`ARM_SMCCC_ARCH_WORKAROUND_2`** (`Spectre-v4` dynamic `ssbd=kernel` on every EL0↔EL1 entry/exit). Pairing `nospectre_v2` with `ssbd=force-off` eliminates **both** EL3 SMC traps cleanly (`spectre_v2=Vulnerable`, `spec_store_bypass=Vulnerable`). | `getpid()` **`28,802 → 236.28 ns` (`-99.18%`, `121.9×` faster!)** · `futex` same-CPU **`64,024 → 2,955 ns` (`21.7×`)** / cross-core **`16,453 → 7,353 ns` (`2.24×`)** · `pipe` 2T same-CPU **`128.9 → 7.07 µs` (`18.2×`)** / cross-core **`80.4 → 22.37 µs` (`3.60×`)** · `eventfd` 8T **`453.2 → 11.71 µs/hop` (`38.7×`, `86.3K sw/s`)** · `malloc 4T` mixed **`8.29×`** · `Python 3` startup **`-50.9%`** · `duobench` init **`-79%` (`4.7–4.9×` faster)** · **`3DMark` Physics `+35.5–35.8%` over Novel (`+58–66%` vs PRE!)** |
| **`C1-5`** | **Exact SM6125 Kryo-260 Cache Geometry in DTB**<br/>`toolkit/kernel/build-phase2b-dtb.sh` | Surgical DTB injection on top of `950mhz-ddrbw.dtb`: **`cpu@0..3` (A53)** L1D `32K` (`64B` / `4-way` / `128` sets), L1I `32K` (`64B` / `2-way` / `256` sets), shared L2 `512K` (`64B` / `16-way` / `512` sets); **`cpu@100..103` (A73)** L1D `64K` (`64B` / `4-way` / `256` sets), L1I `64K` (`64B` / `4-way` / `256` sets), shared L2 `1024K` (`64B` / `16-way` / `1024` sets). | Live sysfs `cache/index{0,1,2}/size` populated (`cpu0=32K/32K/512K`, `cpu4=64K/64K/1024K`); `lscpu` reports `L1d: 384 KiB (8)`, `L1i: 384 KiB (8)`, `L2: 1.5 MiB (2)` directly to kernel `cacheinfo`, LLVM, FEX, and `hwloc` *(Debian arm64 glibc `getconf` reads `auxv`/0 rather than sysfs)*. |
| **`C2-5`** | **Decoupled Responsive CPU→BIMC `qcom-bwmon` (`1b8e200.pmu`)**<br/>`toolkit/kernel/build-phase2b-dtb.sh` | Decouples BWMON hardware bandwidth trigger (`opp-peak-kBps`) from BIMC clock vote (`opp-avg-kBps` via `qcom_icc_calc_rate` `sum_avg / 8`): `opp-0` `peak=224,000 / avg=0` (idle `547.2 MHz`), `opp-1` `peak=352,000 / avg=12,440,000` (`1555/1804 MHz`), `opp-2` `peak=512,000 / avg=13,168,000` (`1804.8 MHz`), `opp-3` `peak=7,216,000 / avg=13,168,000` (`1804.8 MHz`). Strict round-trip DTB diff verifies `gpu@5900000` (`320..950 MHz`) is **100% byte-identical**. | **Automatic `1804.8 MHz` DDR under CPU bursts (GPU `suspended`, NO `duo-ddr-boost`!):** `ptr_chase` `2/16/64 MB` **`106.4 / 144.4 / 148.0 ns` (`-50.4 / -56.0 / -61.3%` vs PRE)** · `Python JSON 5K` **`54.10 ms` (`-50.7%`)** · `SQLite 20K` **`143.94 ms` (`-31.8%`)** · Power (`iio:device1`, both screens 255): idle settles at `547.2 MHz` (~2 IRQ/s, **`1,752–1,804 mW`**), scales to `1804.8 MHz` on demand (**`2,050 mW`**, `+246 mW` active), auto-drops in `64 ms`. |

### 7.2 Security Transparency, Hardened Fallback & 1-Command Toggle

> [!IMPORTANT]
> **Security Boundary & Reversibility (`C4-1`):** `nospectre_v2 ssbd=force-off` disables Cortex-A73 branch-predictor (`Spectre v2`) and speculative-store-bypass (`Spectre v4`) EL3 mitigations in exchange for a **`121.9×`** raw syscall speedup and **`+35.5–35.8%`** gaming Physics uplift on a single-user handheld gaming OS. Users who run untrusted browser workloads and prefer full EL3 hardening can switch back in **one command** or select the untouched hardened boot entry:
>
> - **1-Command Security Toggle:** `toolkit/kernel/toggle-spectre-v2.sh --on` (restores hardened BTB + SSBD on next reboot) · `--off` (re-enables fast syscalls) · `--status` (live sysfs + persisted entry check). Automatically handles brief `rw` remount, atomic temp swap, `sync`, SHA-256 verification, and immediate `ro` remount.
> - **Untouched Hardened Boot Entry & Original DTB Backups (`/mnt/boot`, mounted `ro`):**
>   - Active Phase 2B DTB (`sm6125-retroid-pocket-duo-lite-phase2b.dtb` & `.dtb`): `dd701cbc610be6ddaffcd7a25165233c7f8b11186ff2960c6fc46432ade62824`
>   - Untouched original `950mhz-ddrbw` DTB (`.orig` & `.bak-pre-p2b`, wired to `/mnt/boot/loader/entries/duolinux-hardened.conf` with **no** `nospectre_v2` / `ssbd=force-off`): `a4dfc17efd3292138e1d97e48348a5601d0647362a02b33f8b0a39904a9bbe7d`
>   - Full 1-command Phase 2B rollback: `toolkit/kernel/install-phase2b-boot.sh --rollback` (restores `.bak-pre-p2b` DTB & `duolinux.conf` with SHA-256 verification; zero `kexec`, clean `sync && reboot`).

### 7.3 Complete 4-Way Progression Scorecard (`PRE f86e01d → Industry 91c82fe → Novel 5ca184d → Phase 2B Final`)

> [!IMPORTANT]
> **Identical Cold-Boot Protocol Across All 4 Milestones (`10.55.0.1`):** All four JSON artifacts ([`cpu_pre_baseline.json`](benchmarks/cpu_pre_baseline.json) → [`cpu_post_optimized.json`](benchmarks/cpu_post_optimized.json) → [`cpu_post_novel.json`](benchmarks/cpu_post_novel.json) → [`cpu_post_phase2b.json`](benchmarks/cpu_post_phase2b.json)) were captured with the exact same 2-iteration [`toolkit/bench/cpu-full-suite.sh`](../toolkit/bench/cpu-full-suite.sh) harness + dual-profile `3DMark Ice Storm` (`--wayland 0 --mangohud 0`). Phase 2B was run after **2 consecutive clean cold reboots** (`sync && reboot`, zero manual runtime tweaks, `0` GPU/SMMU/dmesg faults, `tainted=0`).

| Stage | Benchmark Metric | PRE (`f86e01d`) | Industry (`91c82fe`) | Novel (`5ca184d`) | **Phase 2B Final** | **P2B vs PRE** | **P2B vs Novel** |
|---|---|---:|---:|---:|---:|---:|---:|
| **Suite** | **Total 6-Stage + 3DMark Wall Time (`s`)** | `492.74` | `435.93` | `426.85` | **`319.94`** | **`-35.1%`** | **`-25.0%`** |
| **S1 Cache** | Ptr-Chase `16 KB` (L1d) / `256 KB` (L2) (`ns`) | `2.55` / `12.41` | `2.54` / `11.81` | `1.84` / `11.43` | **`2.16` / `11.53`** | `-15.5%` / `-7.1%` | `+17.3%` / `+0.9%` |
| **S1+S2** | **Ptr-Chase `2 MB` / `16 MB` / `64 MB` (Automatic, NO `duo-ddr-boost`!)** | `214.7 / 328.1 / 382.8 ns` | `211.8 / 297.6 / 322.0 ns` | `195.0 / 272.9 / 274.1 ns` | **`106.4 / 144.4 / 148.0 ns`** | **`-50.4 / -56.0 / -61.3%`** | **`-45.4 / -47.1 / -46.0%`** |
| **S1 IPC** | Int ALU `4T` (`Mops/s`) · FP32 NEON `4T` / SGEMM-128 `4T` (`GFLOPS`) | `3,874.3` · `29.64` / `17.42` | `3,864.7` · `29.05` / `17.28` | `3,860.3` · `29.27` / `17.25` | **`4,014.7`** · **`30.35`** / **`17.84`** | **`+3.6%` · `+2.4%` / `+2.4%`** | **`+4.0%` · `+3.7%` / `+3.4%`** |
| **S1 IPC** | **`CRC32+ARX 4T` (`MB/s`)** | `1,395.91` | `4,289.59` | `4,163.23` | **`5,093.19`** | **`3.65× (+264.9%)`** | **`+22.3%`** |
| **S2 VM** | STREAM `64 MB` `1T` Copy / Triad (`MB/s`, best) | `9,686.7` / `9,664.8` | `9,627.8` / `9,770.6` | `9,621.8` / `9,847.7` | **`9,714.1` / `9,946.3`** | `+0.3%` / **`+2.9%`** | `+1.0%` / `+1.0%` |
| **S2 VM** | **Anon Page Fault `64 MB` `1T` (`K/s` / `ms`)** | `29.39` (`557.5 ms`) | `289.27` (`56.6 ms`) | `1,949.33` (`8.40 ms`) | **`2,251.85`** (**`7.28 ms`**) | **`76.6× (-98.7% ms!)`** | **`+15.5% (-13.4% ms)`** |
| **S2 VM** | **Anon Page Fault `64 MB` `4T` (`K/s` / `ms`)** | `78.05` (`209.9 ms`) | `875.81` (`18.7 ms`) | `2,068.68` (`7.92 ms`) | **`2,155.28`** (**`7.60 ms`**) | **`27.6× (-96.4% ms!)`** | **`+4.2% (-4.0% ms)`** |
| **S2 Zram** | **In-proc LZ4 `32 MB` Comp / Decomp (`MB/s`)** | `112.25` / `101.90` | `207.65` / `494.55` | `212.25` / `503.50` | **`225.30` / `812.35`** | **`2.01×` / `7.97×`** | **`+6.1%` / `+61.3%`** |
| **S2 Zram** | **`zstd -1` `32 MB` `1T` Comp / Decomp / `4T` Comp (`MB/s`)** | `99.6` / `187.2` / `117.1` | `145.4` / `270.9` / `228.5` | `143.9` / `268.0` / `187.7` | **`190.4` / `374.6` / `268.8`** | **`+91.3%` / `2.00×` / `2.30×`** | **`+32.4%` / `+39.7%` / `+43.2%`** |
| **S3 IPC** | **`Pipe 2T` Same-CPU / Cross-Core (`µs/rt`)** | `128.89` / `80.43` | `129.19` / `87.41` | `129.03` / `90.48` | **`7.07` / `22.37`** | **`-94.5% (18.2×)` / `-72.2% (3.60×)`** | **`-94.5%` / `-75.3%`** |
| **S3 IPC** | **`EventFD 8T` Ring (`µs/hop` / `K sw/s`)** | `453.22` (`2.21 K/s`) | `49.46` (`20.39 K/s`) | `54.04` (`18.85 K/s`) | **`11.71`** (**`86.32 K/s`**) | **`-97.4% (38.7×!)`** | **`-78.3% (4.6×)`** |
| **S4 Sys** | **`getpid()` Syscall (`ns`)** / `clock_gettime()` vDSO (`ns`) | `28,802.1` / `40.13` | `28,808.4` / `40.14` | `28,783.8` / `40.14` | **`236.28`** / **`39.79`** | **`-99.18% (121.9×!)`** / `-0.8%` | **`-99.18% (121.8×!)`** |
| **S4 Sync** | **`Futex` Same-CPU / Cross-Core (`ns/op`)** | `64,024.0` / `16,453.1` | `64,212.6` / `16,037.1` | `64,138.7` / `16,060.8` | **`2,955.5` / `7,353.5`** | **`-95.4% (21.7×)` / `-55.3% (2.24×)`** | **`-95.4%` / `-54.2%`** |
| **S5 Alloc** | **`malloc 4T` Small / Medium / Mixed Handoff (`M/s`)** | `46.57` / `5.37` / `0.181` | `50.44` / `7.69` / `0.222` | `50.10` / `7.38` / `0.220` | **`54.10` / `10.77` / `1.501`** | **`+16.2%` / `2.01×` / `8.29×!`** | **`+8.0%` / `+45.9%` / `6.81×!`** |
| **S5 User** | **Python 3 Startup / JSON `5K` / SQLite `20K` (`ms`, Automatic)** | `139.3` / `109.8` / `211.2` | `123.2` / `67.1` / `162.5` | `111.5` / `62.8` / `153.8` | **`68.41` / `54.10` / `143.94`** | **`-50.9% / -50.7% / -31.8%`** | **`-38.6% / -13.8% / -6.4%`** |
| **S6 FEX** | `FEX-2612` `duobench_cpu_x64` (`s=3`, `mt4` / Iter 1 total)¹ | `608.7` / `2116.5 ms` | `594.6` / `2091.5 ms` | `573.9` / `2073.9 ms` | **`504.76 ms` `mt4` (`2018.8 ms` / `148.6 pts` It1)** | **`-17.1% mt4` (`-4.6%` It1)** | **`-12.0% mt4` (`-2.7%` It1)** |
| **S6 Box64** | **`Box64 0.4.5` `duobench` (`s=3`, total / `mt4` / score) · µbench** | `2107.2` (`536.7`) / `142.4` · `0.780 s` | `2049.5` (`524.9`) / `146.4` · `0.706 s` | `2013.8` (`497.6`) / `149.0` · `0.714 s` | **`1981.7` (`480.2`) / `151.4 pts` · `0.677 s`** | **`-6.0%` (`mt4 -10.5%`) · `-13.2%`** | **`-1.6%` (`mt4 -3.5%`) · `-5.1%`** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Balanced 1804/950`, XWayland)** | `12,471` (`Gfx 15,709` · `Phys 7,245` `23.00 FPS`) | `12,803` (`Gfx 15,872` · `Phys 7,636` `24.24 FPS`) | `13,308` (`Gfx 15,546` · `Phys 8,851` `28.10 FPS`) | **`14,890`** (**`Gfx 15,982`** · **`Phys 12,017`** **`38.15 FPS`**, `GT1 70.40 / GT2 68.60`) | **`+19.40%` Overall · `+65.87%` Physics!** | **`+11.89%` Overall · `+35.77%` Physics!** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Max 2016/950`, XWayland)** | `13,221` (`Gfx 15,748` · `Phys 8,468` `26.88 FPS`) | `13,255` (`Gfx 15,749` · `Phys 8,529` `27.08 FPS`) | `13,855` (`Gfx 15,657` · `Phys 9,878` `31.36 FPS`) | **`15,297`** (**`Gfx 15,950`** · **`Phys 13,382`** **`42.48 FPS`**, `GT1 70.22 / GT2 68.50`) | **`+15.70%` Overall · `+58.03%` Physics!** | **`+10.41%` Overall · `+35.47%` Physics!** |

> *¹ **Honest Notes on Stage 5 `IPI1` & Stage 6 `FEX` Iter 2:** (a) Stage 5 `IPI1` delta increased (`5,461 → 13,102`) purely because `malloc 4T` mixed-thread handoff accelerated **`6.81×` (`8.29×` vs PRE)** in the fixed test window once EL3 futex SMCs vanished; (b) `FEX-2612` `duobench` Iter 1 set a new record (**`2018.78 ms` / `148.6 pts`**, `sse2 444.74 ms`, `mt4 510.40 ms`), while Iter 2 kept fast `sse2 444.75 ms` and `mt4 499.13 ms` (**`504.76 ms` median `-17.1%` vs PRE**) but experienced a single-thread `int_ms` `schedutil` cold-ramp outlier (`1457.91 ms`, giving raw median `2210.28 ms`).*

### 7.4 Post-Phase-2B Real Steam, Retro, Video & DuoStack Verification (`Balanced 1804/950`, `0` Faults)

| Category | Workload | Phase 2B Live Measurement (`10.55.0.1`, `0` GPU/SMMU Faults) | Delta / Highlights |
|---|---|---|---|
| **Steam Tier 2** | **`duobench_d3d11_x64`** (`1200×675`, `immediate`) | **Bal `25.31 FPS`** (`p50 39.51 ms`, `p99 40.45 ms`, **`init 850.18 ms`**) · **Max `25.31 FPS`** (`p50 39.49 ms`, `p99 40.63 ms`, **`init 787.20 ms`**) | **Init `3,991→850 ms` (`4.69×` faster, `-78.7%`!)** Bal · **`3,855→787 ms` (`4.90×` faster, `-79.6%`!)** Max · Bal `p99 -4.93 ms` |
| **Steam Tier 2** | **`FINAL FANTASY VI`** (Wayland `0.5×` + DXVK + `libduo_winetopo.so` + Mesa `0004`, early intro/title sweep) | **`60.59 FPS` med** (`p50 16.51 ms`, `plane-0` **`XB24` UBWC `540×960→1080×1920` QSEED3**, `0.59%` KWin GPU, `GPU 57.0 °C`; see `GAME_COMPATIBILITY.md` for active-gameplay `59.4`–`59.8` med) | Locked 60 Hz + HW QSEED3 direct scanout |
| **Steam Tier 1** | **`Brotato`** (Godot 3) · **`CrossCode`** (NW.js) | **Brotato `96.59` med / `116.78` avg FPS** (`p50 10.35 ms`, `p99 12.01 ms`, **`83.26` 1% low**) · **CrossCode `59.82 FPS` med** (`p50 16.72 ms`, `0.00%` KWin GPU, `GPU 59.3 °C`) | Exact `59.812 Hz` lock on CrossCode; `83+` 1% low on Brotato |
| **Retro (Bal)** | **`PPSSPP`** (`flower/EBOOT.PBP`, Vulkan + `libjemalloc` + `uclamp=640`) | **`59.82 FPS` locked** (`p50 16.72 ms`, **`p99 16.73 ms`**, **`59.76` 1% low**, `22.87%` GPU, **`0.00%` KWin**, `XB24` UBWC `plane-0`, `RSS 201.1 MiB`) | `0.01 ms` p50→p99 frame-pacing jitter |
| **Retro (Bal)** | **`Azahar 3DS`** (`2×` Vulkan) | `lenny.3dsx` **`59.91` med / `60.27` avg FPS** (`p99 17.41 ms`, `25.75%` GPU, **`0.00%` KWin**, `XB24` UBWC) · `fillrate_drs` **`59.78` med / `59.98` avg FPS** (`33.14%` GPU, `0.53%` KWin) | Display-locked + direct scanout |
| **Retro (Bal)** | **`PS2 Play!`** (`cube.elf`, `uclamp=640`) · **`RetroArch` DC** (`ridgeline.cdi`) | **Play! `59.70` med / `59.66` avg FPS** (`p99 18.19 ms`, `54.98` 1% low, `47.68%` GPU) · **DC `46.48` med FPS** (`p50 21.52 ms`, **`0.00%` KWin**, `XB24` UBWC) | `0` faults, zero regressions |
| **Video** | **`1080p60` `libmpv2`** (`12 Mbps` H.264 High@4.2, `waylandvk`) | **`60.00 FPS` avg / `60.00 FPS` med** (`0` dec drops, `plane-0` **`XR24` UBWC `1080×1920`**, **`0.00%` KWin GPU**) | Locked 60.00 FPS direct scanout |
| **DuoStack** | **`duosteam-selftest`** (`11/11`) · **`duoretroid-selftest`** (`9/9`) | **`duosteam-selftest 11/11 PASS` (`28.08 s`**, **`PeInspector 0.87 ms`**, **`zstd 31 ms`**, SQLite 2K `788 ms`, search `5.07 ms`) · **`duoretroid-selftest 9/9 PASS` (`3.68 s`)** | **`duosteam` `-17.6%` (`-6.0 s`)**, **`PeInspector 4.10×` faster (`-75.6%`)**, **`zstd -32.6%`**, **`duoretroid` `-6.7%`** |

### 7.5 2× Consecutive Cold-Reboot Global Persistence Proof (`52/52` + `23/23`)

[`toolkit/verify-global-persistence.sh`](../toolkit/verify-global-persistence.sh) was expanded with three Phase 2B boot/DTB gates (`C50` `nospectre_v2` + `ssbd=force-off` active, `C51` Kryo-260 DT cache sizes `32K/32K/512K` & `64K/64K/1024K`, `C52` `1b8e200.pmu` decoupled `bwmon` OPP table):

- **Cold Reboot #1 (`sync && reboot`, zero manual tweaks):** `verify-global-persistence.sh` **`PASS=52 FAIL=0`** · `duo-health-check.sh` **`PASS=23 WARN=0 FAIL=0`** · `/mnt/boot` mounted `ro` · `tainted=0`.
- **Cold Reboot #2 & Post-Full-Suite Verification (`up 1605 s`, zero manual tweaks):** `verify-global-persistence.sh` **`PASS=52 FAIL=0`** · `duo-health-check.sh` **`PASS=23 WARN=0 FAIL=0`** · `bash toolkit/apply-global-defaults.sh --validate-only` **PASS** · `fan-profile=balanced`, `refcount=0`, `0` stray processes, `0` GPU/SMMU/kernel faults.

---

## 8. Phase 4: The Final 6 Silicon Levers, Empirical A/B Decision Matrix & 5-Way Progression (`All-6 Final`)

Following Phase 2B (`c89e400`), six final architectural silicon levers — spanning hardware PMU flame-profiling, heterogeneous A53 async offload, native ARM64EC D3D8/9/11/12 + Clang ThinLTO+ICF+RELR Mesa, a lean Clang ThinLTO Cortex-A73 kernel, thermal-gated `Balanced` `2016 MHz` quiet boost, and 3 additional Tier 1 native ARM64 game engines (`10 → 13`) — were surveyed against both **open-source** and **closed-source/vendor** prior art, prototyped across **3–5 variants each**, empirically A/B-tested on `10.55.0.1` (`0` GPU/SMMU faults), deployed atomically with backups/rollbacks, verified across **2 consecutive clean cold reboots** (`7.2.11-nf-va48-a73`, `PASS=52 FAIL=0` + `PASS=23 WARN=0 FAIL=0`), and benchmarked end-to-end in [`cpu_post_all6.json`](benchmarks/cpu_post_all6.json).

### 8.1 Complete 6-Lever Survey & Empirical A/B Decision Matrix

#### Lever #1 — Hardware PMU Flame-Profiling ([`docs/benchmarks/pmu_flame_report.md`](benchmarks/pmu_flame_report.md))
- **Open-Source Prior Art:** `linux-perf 6.12.117` (`armv8_pmuv3` hardware counters, `perf stat -a -C 4-7` + `perf record -F 999 -a`), Brendan Gregg flame reports, FEX `jitdump`, Mesa `u_trace`/Perfetto.
- **Closed-Source / Vendor Prior Art:** Qualcomm Snapdragon/Adreno Profiler, Arm Streamline (`gatord`), Apple Instruments Counters, Valve SteamOS PMU-guided PGO/BOLT pipelines.
- **Live SM6125 PMU Findings (`L2 = LLC` on Cortex-A73):**
  - `3DMark GT1` (`71.49 FPS`): `1.11 IPC`, `1.18%` L1i, `1.31%` L1d, `3.20%` br-miss, `2.55` dTLB / `1.64` iTLB MPKI, `13.78%` L2 miss (`48.6%` FEX JIT, `25.4%` kernel, `11.5%` Wine, `1.7%` `d3d11.dll`, `2.7%` Turnip/Gallium).
  - `3DMark Physics` (`38.63 FPS`): `0.96 IPC`, **`5.16` dTLB / `3.80` iTLB MPKI**, `9.67%` L2 miss (`82.5%` FEX JIT, `11.4%` kernel, `1.9%` libc `getrusage`/`__sched_yield`).
  - `FINAL FANTASY VI` (Wayland `0.5×`+DXVK): **`0.65 IPC`**, **`28.64%` L2/LLC miss (`19.87 MPKI`, `1.22B` bus accesses/10 s)**, `3.50%` L1i, `4.64%` br-miss (`57.2%` FEX JIT, `20.2%` kernel, `9.2%` Wine, `1.2%` `d3d11.dll`, `1.9%` Turnip).
  - `PPSSPP` (`flower`) / `Play!` (`cube.elf`): `0.58 IPC`, `4.4–4.6%` L1i, `25.8–26.1%` L2 miss; PipeWire LV2 DSP = `8.7–13.5%`; top Turnip (`tu_cmd_render_tiles<6>`, `tu_update_descriptor_sets<6>`, `tu6_draw_common<6>`, `vk_dynamic_graphics_state_copy`) & kernel (`__schedule`, `el0_svc`, `finish_task_switch`, `__flush_tlb_range`, `msm_ioctl_gem_submit`) hotspots directly guided Levers #2, #3, and #4 (`P1-A..P1-D` all evaluated/handed off).

#### Lever #2 — Heterogeneous 8-Core Asymmetric A53 Offload ([`toolkit/perf/duo_winetopo.c`](../toolkit/perf/duo_winetopo.c) → `/usr/local/lib/libduo_winetopo.so`)
- **Open-Source Prior Art:** Linux EAS + `uclamp`, Mesa `util_queue` thread affinity, PPSSPP `DUO_PPSSPP_THREAD_PARTITION`, Android `TaskProfiles`.
- **Closed-Source / Vendor Prior Art:** Qualcomm Perfd/ADPF, Apple GCD QoS P/E-core steering, Windows 11 Intel Thread Director / EcoQoS.
- **Zero-`dlsym` MangoHud Safety:** All self-thread hooks (`pthread_setname_np`, `prctl`, `sched_setaffinity`, `pthread_setaffinity_np`, `fopen`, `sysconf`) invoke direct kernel syscalls / glibc internal entry points (`0` crashes with `MANGOHUD_DLSYM=1`) and clamp Mesa's `UTIL_QUEUE_INIT_SET_FULL_THREAD_AFFINITY` so `disk$0` stays locked on A53 `0–3`.

| Variant | Offload Set | `duobench_d3d11_x64` (COLD / WARM init & FPS) | `FF6` (`--mangohud 1` COLD) | `3DMark Ice Storm` (COLD) | Verdict |
|---|---|---|---|---|---|
| **Baseline (`OFF`)** | None (`disk$0` `0–7`, `traceq0` `4–7`) | `951.57 ms` / `981.61 ms`, `25.36 FPS` | `avg 52.63`, `med 58.49`, `p50 17.10 ms` | `14,785` (`Phys 11,847`), `wall 129.96 s`, `77.0 °C` | Baseline |
| **`L2-V1` (`DUO_A53_OFFLOAD=1`)** | Async helpers ONLY (`dxvk-shader*`, `shader*`, `disk_cache*`, `:disk$*`, `:shlo*`, `:sh0-3`, `:traceq*`, `zstd*`, audio); denylist locks `dxvk-submit`/`queue`/`cs`/`frame`, game workers, `wineserver` on A73 `4–7` | **`896.51 ms (-5.79%)` / `954.49 ms (-2.76%)`, `25.37 FPS`, `p50 39.32 ms`** (`9` threads → `0–3`) | **`avg 65.37 (+24.2%)`, `med 60.91 (+4.1%)`, `p50 16.42 ms (-0.68 ms)`, `0` MangoHud crashes** | `14,710` (`-0.5%`, `+0.7 °C` start), **`wall 128.92 s (-1.04 s)`, `76.7 °C (-0.3 °C)`** | **KEPT & DEPLOYED** |
| **`L2-V2` (`EXTRA=1`)** | `L2-V1` + Unity `Background Job.` / `Loading.AsyncRe` | — | `avg 51.48 (-2.2%)`, `med 57.39`, `p50 17.43 ms` | — | **REJECTED** (`EXTRA=0`) |
| **`L2-V3` (`WINESERVER=1`)** | `L2-V1` + `wineserver` pinned to A53 `0–3` | `929.20 ms (+3.6%` slower vs `L2-V1`), `25.33 FPS` | — | **`14,573 (-1.4%)`, `Phys 11,329 (-3.15%` vs `L2-V1`), `wall 131.45 s`** | **REJECTED** (`WINESERVER=0`) |
| **`L2-V4` (Auto-spill `0–7`)** | Dynamic cgroup/utilization spill to A53 | Prior `EXP-10`/`N6-2` proved `-15%..-28%` asymmetric barrier straggling | — | — | **REJECTED** |

#### Lever #3 — Native ARM64EC DXVK + `vkd3d-proton` + Clang ThinLTO+ICF+RELR `Mesa 26.3.1` + Wine LTO Audit ([`build-dxvk-arm64ec.sh`](../toolkit/cross/build-dxvk-arm64ec.sh), [`build-mesa-a610.sh`](../toolkit/cross/build-mesa-a610.sh))
- **Open-Source Prior Art:** Valve SteamOS/Proton & CachyOS Clang ThinLTO + target `-mcpu`; Wine Hangover + `doitsujin/dxvk` / `vkd3d-proton` ARM64EC PE builds via `llvm-mingw`; AOSP/ChromeOS LLD `--icf=safe --gc-sections -z pack-relative-relocs` (`DT_RELR`).
- **Closed-Source / Vendor Prior Art:** Qualcomm proprietary Snapdragon LLVM ThinLTO Adreno blobs; Microsoft Windows on ARM64 Prism native ARM64EC system D3D DLLs; Apple Rosetta 2 + `D3DMetal` native ARM64 D3D11/12 translator.

| Variant | Mechanism | BEFORE (Baseline) | AFTER (Measured, `0` Faults) | Delta | Verdict |
|---|---|---|---|---|---|
| **`3A-1a` Stock ARM64EC `d3d8`/`d3d9`** | Replace x86-64 `dxvk-sarek/x64` (via FEX) with prebuilt ARM64EC | D3D9 stress `65.36 FPS` (`p50 16.63 ms`); `duobench_d3d9` `init 1031 ms`, `7.21 FPS` | D3D9 stress `136.36 FPS` (`p50 5.91 ms`); `duobench_d3d9` `init 708 ms`, `7.31 FPS` | **`2.09× (+108.6%)`** FPS; **`-31.3%`** init | Superseded by `3A-1b` |
| **`3A-1b` Custom `-O3 -mcpu=cortex-a73` ARM64EC `DXVK 2.7.1`** (`d3d8`/`d3d9`/`d3d10core`/`d3d11`/`dxgi`) | `llvm-mingw 23.1.7` (`arm64ec-w64-mingw32-clang++ -O3 -mcpu=cortex-a73`, CHPE verified) | D3D9 stress `65.36 FPS`; `duobench_d3d9` `7.21 FPS`; `duobench_d3d11` `21.93 FPS` | D3D9 stress **`137.13 FPS` (peak `139.41`, `p50 3.56 ms`)**; `duobench_d3d9` **`7.54 FPS` (`init 744 ms`)**; `duobench_d3d11` **`22.26 FPS` (peak `22.63`)** | **`2.10× (+109.8%)` D3D9 FPS**, **`-78.6%` `p50`**; **`+4.6%` `d3d9`**; **`+1.5%` `d3d11`** | **KEPT & DEPLOYED** (`.bak-orig` preserved) |
| **`3A-2` Native ARM64EC `vkd3d-proton v2.14.1`** (`d3d12`/`d3d12core`) | `llvm-mingw 23.1.7` `-O3 -mcpu=cortex-a73` + `dxil-spirv`, CHPE verified | No ARM64EC D3D12 translator installed | Turnip Adreno 610 (`VK_EXT_descriptor_buffer` + UMA HVV), `duobench_d3d12_x64` **`1,976–2,212 FPS`** (pre-V5) → **`2,650.96 FPS` (`p50 0.339 ms`, `p99 0.662 ms`)** post-V5 `PASS` | Native `0%`-FEX D3D12→Vulkan unlocked | **KEPT & DEPLOYED** (`/opt/duosteam/vkd3d-proton/arm64ec/`) |
| **`3B-1` Mesa `26.3.1` Clang-21 `-O3` ThinLTO** | Clang 21.1.8 + LLD `-Db_lto=true -Db_lto_mode=thin` | `vkmark` ABBA `475.5`; `glmark2` on/off `585` / `330` | `vkmark` `472`; `glmark2` **`593 (+1.4%, build +8.0%)` / `334 (+1.2%)`** | Overturned GCC LTO `-6.3%` regression | Superseded by `3B-2` |
| **`3B-2` Mesa `26.3.1` Clang-21 `-O3` ThinLTO + LLD `--icf=safe` + `-z pack-relative-relocs` (`DT_RELR`)** | Same + safe ICF + glibc-safe `DT_RELR` + `--gc-sections` + `-fno-semantic-interposition` | `.rela.dyn 1,232 KB`; `vkmark` `475.5`; `glmark2` on/off `585` / `330` (`phong 405`); `3DMark GT1 51.41 s` / `wall 130.06 s` | **`.rela.dyn 67.6 KB (-94.5%!)`**; `vkmark` ABBA **`474`** (parity); `glmark2` **`590 (+0.9%)` / `336 (+1.8%, phong 417 +3.0%)`**; **`3DMark GT1 49.82 s (-1.59 s)`, `wall 128.49 s (-1.57 s)`**; `9.4 M` vs `10.3 M` | **`-94.5%` relocs**, **`+1.8..+3.0%` GLES**, **`-1.57 s` 3DMark wall**, `0` regressions | **KEPT & DEPLOYED** (`/opt/mesa-a610.bak-gcc` preserved) |
| **`3B-3` Mesa `26.3.1` Clang-21 `-O2` ThinLTO + ICF + RELR** | `-O2` compact L1i build | `vkmark` `475.5`; `glmark2` off `330` | `vkmark` `468` (`clear -7.5%`); `glmark2` off `328 (-0.6%)` | `-1.6%` `vkmark`, `-0.6%` `glmark2` | **REJECTED** |
| **`3C` Wine `11.16` Cortex-A73 `-O3 -flto=auto` Unix Libs** | Rebuild `wineserver`/`win32u.so`/`ntdll.so`/`winevulkan.so`/`winewayland.so` | `duobench` `init 731.4 ms`, `25.36 FPS`; `3DMark Phys 12,016` | `duobench` **`init 829.4 ms (+13.4% slower!)`**, `25.28 FPS`; `3DMark Phys 11,737 (-2.3%)` | Code bloat (`wineserver +15.4%`, `win32u +10%`) hurt `64 KiB` L1i | **REJECTED** (byte-identical restore) |

#### Lever #4 — Custom Lean Cortex-A73 Clang ThinLTO Kernel `7.2.11-nf-va48-a73` ([`build-a73-kernel.sh`](../toolkit/kernel/build-a73-kernel.sh), [`install-a73-kernel.sh`](../toolkit/kernel/install-a73-kernel.sh))
- **Open-Source Prior Art:** Android GKI / CachyOS (`LLVM=1` + `CONFIG_LTO_CLANG_THIN=y`), mainline Linux 7.2 `PREEMPT_DYNAMIC=lazy`, single-SoC errata/ISA pruning, HPC `NO_HZ_FULL`.
- **Closed-Source / Vendor Prior Art:** Qualcomm CAF/CLO SM6125 BSPs (Snapdragon LLVM ThinLTO + `-mtune=cortex-a73`), Nintendo Switch Horizon / Apple XNU exact-silicon builds with zero dead `pac-ret` NOPs.
- **Exact Silicon Hygiene (All Variants):** Exact `7.2.11-nf-va48` tree (`9eb8dc9ce`) + `QCS_VIDEOCC_615=m` + `QCS_GCC_615=m` (`282/282` `.ko` parity, `4.19 MiB` modules `-74.3%`), retains every Cortex-A53/A73/QCOM erratum, prunes 34 non-SM6125 errata + 17 post-ARMv8.0 features eliminating **`133,121` dead `paciasp`/`autiasp` NOPs (`520 KiB`)**, enables `+COMPAT_VDSO`, strips debug info (`DEBUG_INFO_NONE=y`, `RCU_TRACE=n`), and shrinks `#503` PMU kernel hotspots `-11%..-70.5%`.

| Variant | Toolchain / Tick / Preempt | `S4 Futex Cross` | `S6 FEX-2612` | `S1 SGEMM / CRC32 / Box64 FP32` | `S1 2MB / S2 PF4T / Triad` | `S3 Contention (CoV) / 5ms p99` | `S5 SQLite / duobench init` | Verdict |
|---|---|---|---|---|---|---|---|---|
| **`V0` (Baseline)** | `7.2.11-nf-va48` GCC 15.2 generic, `HZ=250`, `lazy`, `133,121` `paciasp` | `7028.2 ns` | `123.40 pts` (`2431 ms`) | `16.14 G / 5088 / 26.96 G` | `112.6 ns / 2091 K/s / 9423` | `1048 (44.7%) / 2365 µs` | `148.97 ms / 781 ms` | Baseline (kept as `duolinux-prev-va48.conf`) |
| **`V1`** | Clang 21.1.8 ThinLTO `-mtune=cortex-a73`, `HZ=1000`, `lazy` | `7667.5 ns (+9.1%)` | `125.70 pts` | `18.01 G / 5129 / 28.20 G` | `107.8 ns / 2111 / 9665` | `1066 (40.9%) / 686 µs` | `145.38 ms / 995 ms` | **REJECTED** (`HZ=1000` regressed Futex & init) |
| **`V2`** | Same `V1` switched live to `preempt=full` | `6015.1 ns` | `133.90 pts` | `16.14 G / 4919 / 29.27 G` | `113.3 ns / 1981 / 8374` | `958 (-8.6%!) / 616 µs` | `145.67 ms / 1032 ms` | **REJECTED** (`preempt=full` regressed ALU/STREAM/getpid) |
| **`V3`** | GCC 15.2 `-mtune=cortex-a73.cortex-a53`, `HZ=1000`, `lazy` | `5190.3 ns` | `126.20 pts` | `18.04 G / 5620 / 29.41 G` | `106.9 ns / 2112 / 9924` | `1065 (24.0%) / 807 µs` | `146.14 ms / 1032 ms` | **REJECTED** (lost to Clang ThinLTO on Pipe `-17%`, EventFD `-13%`, 3DMark `-104 pts`) |
| **`V4`** | `CONFIG_NO_HZ_FULL=y` + `RCU_NOCB_CPU=y` | — | — | — | — | — | `kernel/time/Kconfig:126` forces `VIRT_CPU_ACCOUNTING_GEN` on every `el0_svc` (`2.05%`) | **REJECTED** (source-verified) |
| **`V5` (WINNER)** | **`7.2.11-nf-va48-a73` Clang 21.1.8 ThinLTO `-mtune=cortex-a73` + `0` `paciasp` + `+COMPAT_VDSO` + `HZ=250` + `preempt=lazy`** | **`2865.4 ns (-59.2%, 2.45×!)`** | **`134.90 pts (+9.32%!)`** | **`18.18 G (+12.6%) / 5475 (+7.6%) / 29.43 G (+9.2%)`** | **`105.1 ns (-6.7%) / 2153 (+3.0%) / 9978 (+5.9%)`** | **`1063 (20.2% 2.2× fairer) / 787 µs (-66.7%)`** | **`143.99 ms (-3.3%) / 933 ms`** | **KEPT & DEPLOYED** (2× cold-reboot `52/52` + `23/23` PASS) |

#### Lever #5 — `Balanced` Thermal-Gated `2016 MHz` Quiet Boost ([`tools/duo-daemons/duo-fan.cpp`](../tools/duo-daemons/duo-fan.cpp), [`toolkit/gaming/duo-gamemode-ctl`](../toolkit/gaming/duo-gamemode-ctl))
- **Open-Source Prior Art:** Linux IPA (`power_allocator`), `thermald`, Android `libthermal`.
- **Closed-Source / Vendor Prior Art:** Qualcomm `thermal-engine`/`bcl`, Apple `thermalmonitord` acoustic-bounded turbo, Steam Deck OLED `<= 32 dBA` thermal-budget curves.

| Variant | Config | `3DMark` Overall / Gfx / Phys | Burst CPU (`duobench_cpu_x64 -s 3`) | Peak A73 / PWM / GPU cdev / Soak Osc | Verdict |
|---|---|---|---|---|---|
| **Baseline (`1804.8` static)** | Static `1804.8 MHz` A73 cap in `Balanced` | `15,061` / `16,189` / `12,110` (`38.45 FPS`) | `119.3 pts` (`838.12 ms`) @ `pwm=0` | `75.8 °C` / `PWM 66` / `0` / `0` | Baseline |
| **`L5-V1`** | `70/66 °C` (`6 s` dwell), stock curve | `14,956 (-0.70%)` / `16,058` / `12,061` | — | `76.7 °C` / `PWM 69` / `0` / `0` (hit `L2 1536` mid-Physics) | **REJECTED** |
| **`L5-V2`** | Per-core `cpu4-5@2016 / cpu6-7@1804` | Hardware-infeasible (`policy4` single PLL `affected_cpus=4-7`) | — | — | **REJECTED** |
| **`L5-V3`** | `73/69 °C`, proactive `PWM 80` curve | `15,057 (-0.03%)` / `16,124` / `12,227 (+0.97%)` | — | **`82.2 °C (+6.4 °C!)`** / `PWM 80` / `0` / `0` (jumped `L0→L2`) | **REJECTED** |
| **`L5-V4` (WINNER)** | **`68/64 °C` fast `2.0 s` turbo downshift + `74/70 °C` `1536 MHz` shield + non-resetting upward ramp + original quiet `PWM <= 80` curve** | **`15,004` / `16,089` / `12,140 (+0.25%` Phys, `38.54 FPS`)** | **`125.2 pts (+4.95%)`, `798.91 ms (-4.68%)`, `58.3 °C`, `pwm=0`!** | **`76.4 °C` / `PWM 68` (`12` below `80` cliff!) / `0` GPU cdev / `0` osc / `0` faults** | **KEPT & DEPLOYED** |

#### Lever #6 — Expanding DuoSteam Tier 1 Native ARM64 Engines from `10 → 13` ([`build-tier1-runtimes.sh`](../toolkit/cross/build-tier1-runtimes.sh), [`pe_inspector.cpp`](../duostack/apps/duosteam/src/pe_inspector.cpp), [`duosteam-run`](../overlay/usr/local/bin/duosteam-run))
- **Open-Source Prior Art:** Luxtorpeda (Steam Play AppID native replacements), PortMaster (per-game ARM64 wrappers), upstream `EasyRPG/Player 0.8.1.1` + `liblcf 0.8.1`, `ScummVM 2.9.0`, `adventuregamestudio/ags v3.6.3.17`.
- **Closed-Source / Vendor Prior Art:** Valve SteamOS/Proton FEX translation (pays 25–60% CPU & ~150–250 MiB Wine RSS tax), commercial console/mobile remasters, Microsoft Prism / Apple Rosetta 2.

| Variant / Engine | Comparison (BEFORE → AFTER) | Live Result on `10.55.0.1` (`0%` x86/Wine, `0` Faults) | Verdict |
|---|---|---|---|
| **`6A-1` EasyRPG `0.8.1.1` (`TestGame-2000`)** | `x11` (XWayland) → **`wayland`** (Native SDL2) | `RSS 60.3 → 53.9 MiB (-10.6%)`, **`AppCPU 16.7% → 11.7% (-29.9%)`**, `spawn 1,036 ms`, `aarch64` ELF | **KEPT** (`wayland` default) |
| **`6A-2` ScummVM `2.9.0` (`testbed`)** | `x11+opengl` / `wayland+surfacesdl` → **`wayland+opengl`** | `x11+ogl`: `125.1 MiB`, `3.3%` CPU · `wl+surfacesdl`: `15.0%` CPU (`7.5×`), `19.3%` KWin · **`wl+opengl`: `123.0 MiB`, `2.0%` CPU (`-39.4%` vs X11, `-86.7%` vs `surfacesdl`), `0.0%` KWin** | **KEPT `wayland+opengl`** (`surfacesdl` **REJECTED**) |
| **`6A-3` AGS `v3.6.3.17` (`ags3-auto-test-3.6.2`)** | `x11+ogl` / `wayland+software` → **`wayland+ogl`** | `x11+ogl`: `19,482 ms`, `53.5 MiB` · `wl+sw`: `20,477 ms (+5.1%)`, `56.7 MiB` · **`wl+ogl`: `19,534 ms (-4.6%` vs sw), `49.8 MiB (-6.9%` vs X11, `-12.2%` vs sw)**, `rc=0` | **KEPT `wayland+ogl`** (`software` **REJECTED**) |
| **`6C` Zero-False-Positive Guards** | Naive extension match → **Strict signatures + `--detect` + plugin allowlist** | Positive: `RPG_RT.exe+ldb+lmt`, `scummvm.exe+TESTBED`, `acsetup.cfg+*.ags` → native ARM64; Guards: `RGSS301.dll`, empty `scummvm.exe`, custom Win32 `.dll` AGS plugin, uncompiled `AGSQuest` → `wine-pe` | **KEPT** (`100%` pass, `0` false positives) |
| **`6D` Self-Contained `$ORIGIN` Bundles** | System `apt` rootfs drift → **`/opt/duosteam/arm64-{easyrpg,scummvm,ags}`** | `52` / `218` / `6.6 MiB`, `ldd = 0` missing libs without `LD_LIBRARY_PATH`, `GLIBC <= 2.38`, reproducible via `build-tier1-runtimes.sh` | **KEPT** |

---

### 8.2 Complete 5-Way Progression Scorecard (`PRE → Industry → Novel → Phase 2B → All-6 Final`)

> [!IMPORTANT]
> **Identical Cold-Boot Protocol Across All 5 Milestones (`10.55.0.1`):** All five JSON artifacts ([`cpu_pre_baseline.json`](benchmarks/cpu_pre_baseline.json) → [`cpu_post_optimized.json`](benchmarks/cpu_post_optimized.json) → [`cpu_post_novel.json`](benchmarks/cpu_post_novel.json) → [`cpu_post_phase2b.json`](benchmarks/cpu_post_phase2b.json) → [`cpu_post_all6.json`](benchmarks/cpu_post_all6.json)) were captured with the exact same 2-iteration [`toolkit/bench/cpu-full-suite.sh`](../toolkit/bench/cpu-full-suite.sh) harness + dual-profile `3DMark Ice Storm` (`--wayland 0 --mangohud 0`). **All-6 Final** ran on freshly 2×-cold-rebooted **`7.2.11-nf-va48-a73`** (Clang 21.1.8 ThinLTO) + Clang ThinLTO+ICF+RELR `Mesa 26.3.1` + all 6 levers active, zero manual tweaks, `0` GPU/SMMU/dmesg faults, `tainted=0`.

| Stage | Benchmark Metric | PRE (`f86e01d`) | Industry (`91c82fe`) | Novel (`5ca184d`) | Phase 2B (`c89e400`) | **All-6 Final (`7.2.11-nf-va48-a73`)** | **All-6 vs PRE** |
|---|---|---:|---:|---:|---:|---:|---:|
| **Suite** | **Total 6-Stage + 3DMark Wall Time (`s`)** | `492.74` | `435.93` | `426.85` | `319.94` | **`320.43`** (`0` faults) | **`-35.0%`** |
| **S1+S2** | **Ptr-Chase `2 / 16 / 64 MB` (Automatic)** | `214.7 / 328.1 / 382.8 ns` | `211.8 / 297.6 / 322.0 ns` | `195.0 / 272.9 / 274.1 ns` | `106.4 / 144.4 / 148.0 ns` | **`106.18 / 144.31 / 147.92 ns`** ★ | **`-50.5 / -56.0 / -61.4%`** |
| **S1 IPC** | `Int ALU 4T` · **`SGEMM-128 4T`** · `CRC32+ARX 4T` | `3,874` · `17.42 G` · `1,396 MB/s` | `3,865` · `17.28 G` · `4,290` | `3,860` · `17.25 G` · `4,163` | `4,015` · `17.84 G` · `5,093` | **`3,987` · `18.02 G` ★ · `5,075 MB/s`** | **`+2.9%` · `+3.4%` · `3.64×`** |
| **S2 VM** | **Anon Page Fault `64 MB` `1T` / `4T` (`K/s`)** | `29.4` / `78.1` (`558`/`210 ms`) | `289.3` / `875.8` | `1,949.3` / `2,068.7` | `2,251.9` / `2,155.3` | **`2,244.0` / `2,156.5` ★ (`7.30`/`7.60 ms`)** | **`76.4×` / `27.6×`** |
| **S2 Zram** | **LZ4 `32 MB` Comp / Decomp · `zstd 1T` Decomp / `4T` Comp (`MB/s`)** | `112.3` / `101.9` · `187.2` / `117.1` | `207.7` / `494.6` · `270.9` / `228.5` | `212.3` / `503.5` · `268.0` / `187.7` | `225.3` / `812.4` · `374.6` / `268.8` | **`225.2` / `813.8` ★ · `476.3` ★ / `273.8` ★** | **`2.01×` / `7.99×` · `2.54×` / `2.34×`** |
| **S3 IPC** | **`Pipe 2T` Same-CPU** · `EventFD 8T` · **`8T/4C` Contention** | `128.9 µs` · `453.2 µs` · `1,058 M/s` | `129.2` · `49.5` · `1,047` | `129.0` · `54.0` · `1,058` | `7.07` · `11.71` · `1,067` | **`6.87 µs` ★ · `12.64 µs` · `1,070.8 M/s` ★** | **`18.8×` · `35.9×` · `+1.2%`** |
| **S4 Sys** | **`getpid()` Syscall (`ns`)** · `Futex` Same / Cross (`ns`) | `28,802` · `64,024` / `16,453` | `28,808` · `64,213` / `16,037` | `28,784` · `64,139` / `16,061` | `236.28` · `2,955` / `7,353` | **`235.13 ns` ★ · `3,025` / `7,480 ns`**¹ | **`122.5× (-99.18%)` · `21.2×` / `2.20×`** |
| **S5 Alloc** | **`malloc 4T` Small / Medium / Mixed Handoff (`M/s`)** | `46.57` / `5.37` / `0.181` | `50.44` / `7.69` / `0.222` | `50.10` / `7.38` / `0.220` | `54.10` / `10.77` / `1.501` | **`52.16` / `11.05` ★ / `1.524` ★** | **`+12.0%` / `2.06×` / `8.42×!`** |
| **S5 SIMD** | **`glibc memcpy 64 KB / 4 MB` (`GB/s`)** | `8.01` / `4.53` | `7.94` / `4.95` | `7.84` / `4.83` | `7.96` / `4.89` | **`10.04` ★ / `5.13` ★** (`11.78` It1) | **`+25.3%` / `+13.2%`** |
| **S5 User** | **`Python 3` Startup** · `JSON 5K` · `SQLite 20K` (`ms`) | `139.3` · `109.8` · `211.2` | `123.2` · `67.1` · `162.5` | `111.5` · `62.8` · `153.8` | `68.41` · `54.10` · `143.94` | **`67.84` ★ · `54.52` · `144.74 ms`** | **`-51.3%` · `-50.3%` · `-31.5%`** |
| **S6 Box64** | `Box64 0.4.5` (`s=3` total / `mt4`) · **µbench elapsed / FP32 4T** | `2107.2 (536.7)` · `0.78 s` / `28.63 G` | `2049.5 (524.9)` · `0.71 s` / `27.81 G` | `2013.8 (497.6)` · `0.71 s` / `26.18 G` | `1981.7 (480.2)` · `0.68 s` / `28.61 G` | **`1983.3 (480.8)` · `0.67 s` ★ / `29.61 G` ★** | **`-5.9%` (`mt4 -10.4%`) · `-14.1%` / `+3.4%`** |
| **S6 FEX** | `FEX-2612` `duobench_cpu_x64` (`s=3`, `sse2` / `mt4`)¹ | `454.8` / `608.7 ms` | `449.8` / `594.6 ms` | `450.1` / `573.9 ms` | `444.8` / `504.8 ms` | **`445.4` / `518.6 ms`** *(see note¹)* | **`-2.1%` `sse2` · `-14.8%` `mt4`** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Balanced`, `L5-V4` `2016↔1804/950`)** | `12,471` (`Gfx 15,709` · `Phys 7,245`) | `12,803` (`Gfx 15,872` · `Phys 7,636`) | `13,308` (`Gfx 15,546` · `Phys 8,851`) | `14,890` (`Gfx 15,982` · `Phys 12,017`) | **`14,795`** (**`Gfx 16,024` ★**, `GT1 70.32 / GT2 69.04` ★, `Phys 11,666` / `37.04 FPS`, `PWM 66`)² | **`+18.6%` Overall · `+61.0%` Physics!** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Max 2016/950`)** | `13,221` (`Gfx 15,748` · `Phys 8,468`) | `13,255` (`Gfx 15,749` · `Phys 8,529`) | `13,855` (`Gfx 15,657` · `Phys 9,878`) | `15,297` (`Gfx 15,950` · `Phys 13,382`) | **`15,335` ★** (**`Gfx 15,984`**, **`Phys 13,430` ★ / `42.64 FPS` ★**, `GT1 70.20 / GT2 68.81`) | **`+16.0%` Overall · `+58.6%` Physics!** |

> *★ = New All-Time SM6125 Record in `cpu_post_all6.json`. ¹ **Honest Notes:** (a) Under active `Balanced` (`duo-gamemode`), `V5` kernel measured **`2,865 ns`** cross-core futex (`2.45×`) and **`134.90 pts`** (`+9.32%`) FEX `duobench`; in `cpu-full-suite.sh` desktop-idle mode (`300 MHz` `schedutil` cold start), `FEX` `int_ms` starts on the cold ramp (`1469 ms` → `2433 ms` total) while `sse2` (`445.4 ms`) and `mt4` (`518.6 ms`, `-14.8%` vs PRE) remain fast. (b) ² In `3DMark Balanced`, `L5-V4` delivered a new Balanced Graphics record (**`16,024`**, `GT2 69.04 FPS`) at quiet **`PWM 66`** (`9,296 RPM` peak vs `13,284 RPM` in Max) while gently engaging the `74 °C` `1536 MHz` thermal shield during 4-core Physics (`peak_a73=79.6 °C`).*

### 8.3 Post-All-6 Real Steam, ARM64EC D3D12, GPU, Retro, Video & DuoStack Verification (`0` Faults)

Verified live on `10.55.0.1` (`7.2.11-nf-va48-a73` + Clang ThinLTO+ICF+RELR `Mesa 26.3.1` + all 6 levers active, `0` GPU/SMMU faults):

| Category | Workload | Live Measurement (`All-6 Final`, `0` Faults) | Highlights / Delta |
|---|---|---|---|
| **Steam Tier 2 (`DXVK`)** | **`duobench_d3d11_x64`** (`1200×675`, custom `-mcpu=cortex-a73` ARM64EC DXVK `2.7.1` + `L2-V1` + `L5-V4`) | **Bal `25.35 FPS`** (`p50 39.49 ms`, `p99 40.73 ms`, **`init 605.46 ms` ★**) · **Max `25.37 FPS`** (`p50 39.29 ms`, `p99 40.39 ms`, **`init 609.80 ms` ★**) | **`-28.8%` faster init vs P2B (`850→605 ms`), `6.59×` faster than baseline (`3,991 ms`)!** |
| **Steam Tier 2 (`vkd3d`)** | **`duobench_d3d12_x64`** (Native ARM64EC `vkd3d-proton v2.14.1`) | **`2,650.96 FPS` ★** (`p50 0.339 ms`, `p95 0.535 ms`, `p99 0.662 ms`, `PASS`) | Native `0%`-FEX D3D12→Vulkan (`+20%` over pre-V5 `2,212 FPS`) |
| **Steam Tier 2 (`FF6`)** | **`FINAL FANTASY VI`** (Wayland `0.5×` + DXVK + `DUO_A53_OFFLOAD=1` + Clang ThinLTO Mesa `0004`, `--mangohud 1`) | **`58.13 FPS` med** (`p50 17.20 ms` across launch+intro, `0` MangoHud crashes), **`plane-0` `XB24` UBWC `540×960` QSEED3**, **`0.20%` KWin GPU** (`28.74%` game GPU) | `-66%` KWin GPU vs P2B (`0.59→0.20%`), `0` faults |
| **GPU Spot-Check** | **`glmark2-es2-wayland`** & **`vkmark 2025.01`** (Clang ThinLTO+ICF+RELR Mesa `26.3.1`, NL-inhibited) | **`glmark2` on-screen `phong 630 FPS` (`Score 629` ★)**; off-screen 5-scene `336` (full-scale ABBA `+1.8%`) / `490` (`800×600`); `vkmark` ABBA `474` (parity) / `1280×720` unscaled `1,250` Bal / `1,205` Max | New `glmark2` on-screen `phong` record (`+3.3%` vs P2B `610`) |
| **Retro (`Balanced`)** | **`PPSSPP`** (`flower`, `2×` Vulkan + `jemalloc`) · **`Azahar`** (`lenny.3dsx`, `2×` Vulkan) | **PPSSPP `59.82 FPS` locked** (`p99 16.74 ms`, **`59.75` 1% low**, **`SD 0.01 ms`**, `22.96%` GPU, **`0.00%` KWin**, `XR24` UBWC) · **Azahar `59.81` med / `59.82` avg** (`p99 17.11 ms`, **`58.43` 1% low**, **`SD 0.16 ms`**, `25.53%` GPU, **`0.00%` KWin**, `XR24` UBWC) | Azahar `SD` cut **`0.37→0.16 ms (-56.8%)`**, `1%` low `56.4→58.4` |
| **Video (`1080p60`)** | **`1080p60` `libmpv2` Vulkan** (`12 Mbps` H.264 High@4.2, `/etc/mpv/mpv.conf` `waylandvk`) | **`60.00 FPS` med (`0` dec drops, `0` VO drops**, `plane-0` **`XR24` UBWC `1080×1920`**, **`0.00%` KWin GPU**) | Perfect `60.00 FPS`, `0` drops, `0.00%` KWin GPU |
| **DuoStack Selftests** | **`duosteam-selftest`** (`13` Tier 1 engines) · **`duoretroid-selftest`** | **`duosteam-selftest 11/11 PASS` (`30.06 s`**, **`zstd 19 ms` ★** `-38.7%` vs P2B `31 ms`, SQLite `685 ms`, search `5.02 ms`, PeInspector `1.33 ms` incl. EasyRPG/ScummVM/AGS guards) · **`duoretroid-selftest 9/9 PASS` (`3.58 s` ★)** | Both selftests PASS (`0` regressions) |
| **Final Gates** | `verify-global-persistence.sh` · `duo-health-check.sh` · `apply-global-defaults.sh --validate-only` | **`PASS=52 FAIL=0`** · **`PASS=23 WARN=0 FAIL=0`** (`tainted=0`, `/mnt/boot` `ro`, `/dev/video0..1`, `0` faults) · **Validation PASS** | Clean idle (`fan-profile=balanced`, `refcount=0`, `0` stray procs) |

---

## 9. Phase 5 — Final Deep Frontiers Reassessment (`M8`, 2026-12-05)

Following All-6 (`M7`), seven targeted deep frontiers — **2 Easy wins** (PipeWire native C biquad speaker DSP & per-game `FEX_TSOENABLED` ledger) and **5 Complex frontiers** (`FEX-2612` `2 MiB` PMD-aligned `CodeBuffer`/`LookupCache`, Clang 21.1.8 IR PGO + ThinLTO + Safe ICF + `DT_RELR` on `Mesa 26.3.1`, Adreno 610 `ir3 /3` + Turnip tile-hoist `0005`, 32-bit WOW64 D3D9/D3D11 thunking matrix, and expanding Tier 1 native ARM64 engines `13 → 16`) — were empirically A/B-tested on `10.55.0.1` (`0` GPU/SMMU faults), deployed with rollback backups preserved, and captured end-to-end in [`docs/benchmarks/cpu_post_deep.json`](benchmarks/cpu_post_deep.json).

### 9.1 All 7 Deep Frontiers — Empirical A/B Kept vs. Rejected Matrix (`0` Faults)

| Frontier | Mechanism & Files | Key Empirical A/B Result (`10.55.0.1`, `0` Faults) | Kept vs. Rejected Decision |
|---|---|---|---|
| **Easy #1 — Native PipeWire C Biquad DSP** | `overlay/etc/skel/.config/pipewire/pipewire.conf.d/90-duo-loudness.conf` (+ `out/device-config/` mirrors): replaced `lsp-plugins-lv2` compressor+limiter with 3-band PipeWire `builtin` C biquads (`180 Hz` HPF, `500 Hz +2 dB`, `2000 Hz +2.5 dB`), `node.pause-on-idle=true`, `priority.session=1000` (below USB-C `1008–1009`) | `@1024`: `effect_output` BUSY **`472–540 → 102.5–111.9 µs (-79%)`**, `pipewire` CPU **`3.96% → 2.09% (-47.2%)`**, LV2 DSO **`31.8% → 0.0%`** · `@256`: **`187–211 → 35.9–48.3 µs (-79%)`**, CPU **`8.03% → 4.18% (-47.9%)`** · Idle & USB-C headphone bypass: **`S` Suspended / `0.0us`**, `0` xruns | **KEPT `1A` (3-band builtin C)**; rejected `1C` (`lsp pause=1.0`, still `210.7 µs` / `25%` LV2) |
| **Easy #2 — Per-Game `FEX_TSOENABLED` Ledger** | `overlay/usr/share/duosteam/hardware_compat_ledger.json` + `overlay/usr/local/bin/duosteam-run`: per-game `"fexTso": false\|true` (global `TSOEnabled=1` preserved safe; explicit `--env FEX_TSOENABLED=...` overrides) | `3DMark Balanced` `TSO=0` vs `1`: **`15,005` vs `11,549` (`+29.9%` Overall, `+67.1%` Phys)**; `Max`: **`15,288` vs `11,757` (`+30.0%`, `+71.1%` Phys)** -> `"fexTso": false` · `FFVI` `TSO=1` vs `0`: **`59.47` vs `44.99` avg FPS (`+32.2%`, p99 `16.8` vs `196.7 ms`!)** -> `"fexTso": true` | **KEPT per-game ledger** (`3DMark=false`, `FFVI=true`, global default `1`) |
| **Complex #1 — `FEX-2612` `2 MiB` PMD JIT Allocator** | [`patches/fex/0001-fex-2mb-pmd-aligned-codebuffer-lookupcache.patch`](../patches/fex/0001-fex-2mb-pmd-aligned-codebuffer-lookupcache.patch) + [`toolkit/cross/build-fex-arm64ec.sh`](../toolkit/cross/build-fex-arm64ec.sh): over-allocate `+2 MiB` and `AlignUp(..., 2 MiB)` `CodeBuffer::Ptr` & `LookupCache::PagePointer` | `CodeBuffer` `AnonHugePages`: `duobench` `0% → 100%`, `3DMark Phys` `90.4% → 100%`, `FF6` `92.9% → 100%` (`-1.4 MiB` RSS) · **`duobench_cpu` `TSO=1`: `142.7 → 151.7 pts (+6.3%)`, IPC `+2.0%`, BrMis `-12.9%`** · `3DMark Phys` PMU: **`42.23 → 42.77 FPS` (`iTLB -3.6%`, `L1i -8.6%`, `BrMis -4.8%`)** · `FF6` steady: **`p95 -7.2%` / `p99 111.9 → 95.2 ms (-15.0%)`** | **KEPT `F1` (`2 MiB` PMD)**; rejected `F2` (`32 MiB` init regressed Phys IPC) & `F3` (IndirBr fallthrough mixed trade-off) |
| **Complex #2 — Clang 21.1.8 IR PGO `Mesa 26.3.1`** | [`toolkit/cross/build-mesa-a610.sh`](../toolkit/cross/build-mesa-a610.sh) (`--pgo-gen` / `--pgo-use`): 19 live Adreno 610 `.profraw` (`24 MB` -> `5.7M` `profdata`, `27,018` funcs / `613.3M` counts) + ThinLTO + `--gc-sections` + `--icf=safe` + `-z pack-relative-relocs` | Tarball `9.4M → 8.9M (-5.3%)`, `libvulkan_freedreno.so` `.text -766 KB (-5.29%)`, `libgallium` `.text -2,171 KB (-10.18%)` · `vkmark +2.7%` (`525→539`), `glmark2` off `+3.4%` (`596→616`), `duobench +1.4%` (`24.88→25.22`), `3DMark Bal +0.56%` / `Max +0.29%` | **KEPT `PGO + ThinLTO + ICF + RELR`** (`/opt/mesa-a610.bak-thinlto` & `.bak-gcc` preserved) |
| **Complex #3 — Adreno 610 `ir3 /3` & Turnip Tile Hoist** | [`patches/mesa/0005-freedreno-a610-ir3-thread128-and-tile-hoist-26.3.1.patch`](../patches/mesa/0005-freedreno-a610-ir3-thread128-and-tile-hoist-26.3.1.patch): `M1b` (`ir3.c`: `regs_count*2 <= reg_size_vec4/3` -> `<=8` vec4s / `>=3` waves×128) + `M3` (hoist `use_hw_binning()`/`vsc`/`fdm_bin_patchpoints`/`tracks_tile_ts` + skip unused `tile_gpu_data` BO, 100% bit-exact PM4) | Combined **`PGO + M1b + M3`** vs `ThinLTO`: **`3DMark Bal 14,853 → 15,303 (+3.03%, Gfx 16,700 +3.87%, GT2 +4.76%)`**, **`3DMark Max 15,293 → 15,667 (+2.45%, Gfx 16,593 +3.43%, GT2 +4.75%)`**, `vkmark +1.9..+25%` (`desktop +7.3%`), `glmark2 +2.1%` off (`bump +3.0%`), **`Azahar` EmuGPU `-3.0..-5.0%` (`25.08%`)**, `PPSSPP` `0.00%` KWin intact | **KEPT `M1b` (`ir3 /3`) + `M3` (tile hoist)**; rejected `M1` (`ir3 /2`, `effect2d -9.3%`) & `M2` (`tu_autotune` `tune_small`/`big_gmem`/`13/10` all regressed) |
| **Complex #4 — 32-Bit WOW64 D3D9/D3D11 Matrix** | `overlay/usr/local/bin/duosteam-run`: 16-cell matrix (`duobench_d3d9_x86` + `duobench_d3d11_x86`, bit-exact `0xc4f61180`, `0` faults); promoted `syswow64/d3d9.dll` -> `dxvk-2.7.1/x32` + wired `--gpu wined3d-vk` (`renderer=vulkan;csmt=on`) | `wowbox64.dll` + `dxvk-2.7.1/x32` #1 for 32-bit D3D11 (**`159.11 FPS`**, `+12.1%` vs `libwow64fex`, `+13.1%` vs `wined3d-vk`); `dxvk-2.7.1/x32` beat `dxvk-sarek/x32` on D3D9 (**`+5.2%` FPS, `-33.0%` p99**); `wined3d-vk` clean native ARM64 Vulkan option (`140.66 FPS` D3D11 / `8.98` D3D9) | **KEPT `wowbox64` default + `dxvk-2.7.1/x32` `d3d9.dll` + `--gpu wined3d-vk`** (kept `dxvk-sarek/x32/{ddraw,d3d8}`) |
| **Complex #5 — Tier 1 Native ARM64 `13 → 16` Engines** | [`toolkit/cross/build-tier1-runtimes.sh`](../toolkit/cross/build-tier1-runtimes.sh), `duostack/apps/duosteam/src/{steam_models.h,pe_inspector.cpp,steam_cloud_paths.{h,cpp}}`, `tests/selftest_main.cpp`, `duosteam-run` | Added self-contained `$ORIGIN` **`OpenMW 0.49.0`** (`173.0/177.1 FPS`, ESM guard), **`DevilutionX 1.5.5`** (authentic `15 FPS` intro, MPQ guard), and **`GZDoom g4.14.2`** (**`gles2` default `263.64 FPS`, `8.32×` vs Vulkan `31.67` & `6.23×` vs GL `42.35`**, idTech6/7 guard); **`11/11` selftest** + `5/5` Steam `--dry-run` PASS | **KEPT `16` Tier 1 engines** (`gles2` default for GZDoom; Vulkan/GL overrides available) |

### 9.2 Final Unified 6-Way Progression Scorecard (`PRE → Industry → Novel → Phase 2B → All-6 → Deep Frontiers M8`)

Identical 2-iteration [`toolkit/bench/cpu-full-suite.sh`](../toolkit/bench/cpu-full-suite.sh) + dual-profile `3DMark Ice Storm` (`--wayland 0 --mangohud 0`) measurements on `10.55.0.1` (`0` GPU/SMMU/dmesg faults, `tainted=0`, `/mnt/boot` `ro`):

| Stage | Benchmark Metric | PRE (`f86e01d`) | Industry (`91c82fe`) | Novel (`5ca184d`) | Phase 2B (`c89e400`) | All-6 (`va48-a73`) | **Deep Frontiers (`cpu_post_deep.json`)** | **Total vs PRE** |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| **Suite** | **Total 6-Stage + 3DMark Wall Time (`s`)** | `492.74` | `435.93` | `426.85` | `319.94` | `320.43` | **`312.83`** ★ (`0` faults) | **`-36.5%`** |
| **S1+S2** | **Ptr-Chase `2 / 16 / 64 MB` (Automatic)** | `214.7 / 328.1 / 382.8 ns` | `211.8 / 297.6 / 322.0` | `195.0 / 272.9 / 274.1` | `106.4 / 144.4 / 148.0` | `106.2 / 144.3 / 147.9` | **`105.89 / 144.25 / 147.89 ns`** ★ | **`-50.7 / -56.0 / -61.4%`** |
| **S1 IPC** | `Int ALU 4T` · `SGEMM-128 4T` · **`CRC32+ARX 4T`** | `3,874` · `17.42 G` · `1,396` | `3,865` · `17.28 G` · `4,290` | `3,860` · `17.25 G` · `4,163` | `4,015` · `17.84 G` · `5,093` | `3,987` · `18.02 G` · `5,075` | **`3,996` · `17.92 G` · `5,158.4 MB/s`** ★ | **`+3.2%` · `+2.9%` · `3.70×`** |
| **S2 BW** | **STREAM `64 MB` Copy `1T` / Triad `1T` / Copy `4T` (`MB/s`)** | `9,687 / 9,665 / 6,916` | `9,628 / 9,771 / 6,424` | `9,622 / 9,848 / 5,826` | `9,714 / 9,946 / 6,508` | `9,640 / 9,897 / 6,881` | **`10,144 / 10,098 / 7,443 MB/s`** ★ | **`+4.7% / +4.5% / +7.6%`** |
| **S2 VM** | **Anon Page Fault `64 MB` `1T` / `4T` (`K/s`)** | `29.4` / `78.1` | `289.3` / `875.8` | `1,949.3` / `2,068.7` | `2,251.9` / `2,155.3` | `2,244.0` / `2,156.5` | **`2,342.3` ★ / `2,320.2` ★** | **`79.7×` / `29.7×`** |
| **S2 Zram** | **LZ4 `32 MB` Comp / Decomp · `zstd 1T` D / `4T` C (`MB/s`)** | `112.3 / 101.9` · `187.2 / 117.1` | `207.7 / 494.6` · `270.9 / 228.5` | `212.3 / 503.5` · `268.0 / 187.7` | `225.3 / 812.4` · `374.6 / 268.8` | `225.2 / 813.8` · `476.3 / 273.8` | **`225.6 / 815.6` ★ · `483.5 / 274.4`** ★ | **`2.01× / 8.00×` · `2.58× / 2.34×`** |
| **S3 IPC** | **`Pipe 2T` Same** · **`EventFD 8T`** · `8T/4C` Contention | `128.9 µs` · `453.2 µs` · `1,058` | `129.2` · `49.5` · `1,047` | `129.0` · `54.0` · `1,058` | `7.07` · `11.71` · `1,067` | `6.87` · `12.64` · `1,070.8` | **`6.81 µs` ★ · `10.88 µs` ★ · `1,068.9`** | **`18.9×` · `41.6×` · `+1.0%`** |
| **S4 Sys** | **`getpid()` Syscall** · `Futex` Same / **Cross (`ns`)** | `28,802` · `64,024` / `16,453` | `28,808` · `64,213` / `16,037` | `28,784` · `64,139` / `16,061` | `236.28` · `2,955` / `7,353` | `235.13` · `3,025` / `7,480` | **`234.84 ns` ★ · `3,016` / `4,910 ns` ★** | **`122.6× (-99.18%)` · `21.2× / 3.35×`** |
| **S5 User** | `Python 3` Startup · **`JSON 5K`** · `SQLite 20K` (`ms`) | `139.3` · `109.8` · `211.2` | `123.2` · `67.1` · `162.5` | `111.5` · `62.8` · `153.8` | `68.41` · `54.10` · `143.94` | `67.84` · `54.52` · `144.74` | **`68.36` · `53.84` ★ · `145.92 ms`** | **`-50.9%` · `-51.0%` · `-30.9%`** |
| **S6 Box64** | **`Box64 0.4.5`** (`s=3` total / `mt4` `ms`) | `2107.2` (`536.7`) | `2049.5` (`524.9`) | `2013.8` (`497.6`) | `1981.7` (`480.2`) | `1983.3` (`480.8`) | **`1975.8` ★ (`479.8` ★, `151.9 pts`)** | **`-6.2%` (`mt4 -10.6%`)** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Balanced`, `PWM 62 <= 80`)** | `12,471` (`Gfx 15,709` · `Phys 7,245`) | `12,803` (`15,872` · `7,636`) | `13,308` (`15,546` · `8,851`) | `14,890` (`15,982` · `12,017`) | `14,795` (`16,024` · `11,666`) | **`15,556` ★ (`Gfx 16,818` ★, `GT1 73.55 / GT2 72.70`, `Phys 12,322` ★ / `39.12 FPS` @ `PWM 62`)** | **`+24.7%` Overall · `+70.1%` Physics!** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Max 2016/950`)** | `13,221` (`Gfx 15,748` · `Phys 8,468`) | `13,255` (`15,749` · `8,529`) | `13,855` (`15,657` · `9,878`) | `15,297` (`15,950` · `13,382`) | `15,335` (`15,984` · `13,430`) | **`15,927` ★ (`Gfx 16,799` ★, `GT1 73.24 / GT2 72.85`, `Phys 13,481` ★ / `42.80 FPS`)** | **`+20.5%` Overall · `+59.2%` Physics!** |

### 9.3 Post-Deep-Frontiers Live App, Audio DSP & Verification Gates (`0` Faults)
- **`duobench_d3d11_x64` (`1200×675`, 12 passes):** Balanced **`22.36 FPS`** (`p50 45.02 ms`, `p99 45.51 ms`) / Max **`22.37 FPS`** (`p50 45.07 ms`, `p99 45.49 ms`, `init 804.49 ms`, `0.42 ms` p50→p99 jitter, `0` faults).
- **`FINAL FANTASY VI` (Balanced, Wayland `0.5×` + `DUO_A53_OFFLOAD=1` + ledger `"fexTso": true` + `PGO+0005` Mesa):** Confirmed `FEX_TSOENABLED=1` via ledger & `plane-0` `XB24` UBWC `540×960` QSEED3 direct scanout; full-run **`55.77 avg / 59.61 med FPS` (`p50 16.78 ms`)**, steady-state **`59.51 med FPS` (`p50 16.81 ms`)**, `0` MangoHud crashes, `0` faults.
- **DuoStack Selftests:** **`duosteam-selftest 11/11 PASS`** (SQLite 2K bulk **`617 ms`** / 5% delta **`497 ms`** / FTS5 search **`3.81 ms`**, 16-engine `PeInspector` **`1.98 ms`**, zstd-1 **`26 ms`** `315.8×`, `duosteam-run` contract incl. `openmw`/`devilutionx`/`gzdoom`) & **`duoretroid-selftest 9/9 PASS`**.
- **PipeWire Idle & Final 3 Gates:** `pw-top` confirmed `effect_input.speaker_loudness` `S` / `effect_output.speaker_loudness` `I` **`0.0us / 0.0us`** (`0` ERR) / `Speaker__sink` `S`; clean idle (`fan-profile=balanced`, `refcount=0`, `a73_max=2016000`, `0` stray procs, `tainted=0`, `/mnt/boot` `ro`, `0` GPU/SMMU faults); **`verify-global-persistence.sh` `PASS=52 FAIL=0`**, **`duo-health-check.sh` `PASS=23 WARN=0 FAIL=0`**, **`apply-global-defaults.sh --validate-only` PASS**.

---

## 10. Phase 6 — Ceiling-Breaker Investigation (`M9`, Leads A/B/C, 2026-12-05)

To rigorously test whether SM6125 had any remaining silicon headroom beyond `M8`, three parallel breakthrough tracks — **Lead A (Adreno 610 GPU / Mesa / DXVK)**, **Lead B (CPU / FEX-2612 / Box64 JIT Ceiling)**, and **Lead C (SoC Bus / SMMU / Lean `K1` Kernel + AutoFDO)** — executed hypothesis-driven source audits, hardware probes, and controlled A/B tests on `10.55.0.1` (`0` GPU/SMMU faults across every kept and rejected candidate). Only strictly faster, visually & stability-verified winners were deployed and 2× cold-reboot verified (`52/52` + `23/23` + `--validate-only` PASS), with full final retest artifacts captured in [`cpu_post_m9.json`](benchmarks/cpu_post_m9.json) and [`system_post_m9.json`](benchmarks/system_post_m9.json).

### 10.1 Lead A — Adreno 610 GPU Ceiling (`Mesa 0006` LRZ + `DXVK 2.7.1` ICF — KEPT vs. Rejected)
- **A2 — Adreno 610 LRZ Fast-Clear + Feedback + GPU Dir-Tracking ([`patches/mesa/0006-freedreno-a610-lrz-fast-clear-feedback-dir-tracking-26.3.1.patch`](../patches/mesa/0006-freedreno-a610-lrz-fast-clear-feedback-dir-tracking-26.3.1.patch), KEPT):** Upstream Mesa left `GPUId(610)` with `enable_lrz_fast_clear=False`, `has_lrz_feedback=False`, and `has_lrz_dir_tracking=False`, forcing full 2D LRZ clear blits and setting `force_lrz_write_dis=true` in SYSMEM passes. Pixel-exact Vulkan hardware verification (`lrz_probe.c` run live on Adreno 610 in **both** `TU_DEBUG=gmem` and `TU_DEBUG=sysmem`) proved `PASS2_LRZ_FAST_CLEAR` (`R=0 G=255 B=0`), `PASS3_LRZ_DIR_FLIP` (`R=0 G=0 B=255`), and `PASS4_LRZ_Z_OCCLUDE` (`R=255 G=0 B=0`) 100% silicon-accurate. Controlled `3DMark GT1+GT2` A/B (`±11` pts std dev): `L0_baseline` `16,427–16,471` → `L1_fast_clear` `16,762 (+2.04%)` → `L3_feedback` `16,559 (+0.80%)` → **`L5_lrz_all3_quirk` (`0006`) `16,821 (+2.40% / +394 pts)`** (second paired session `16,594 → 16,930`, **`GT2 71.75 → 74.80 FPS +4.25%`**!). Rebuilt cleanly into `/opt/mesa-a610` with Clang 21.1.8 IR PGO (`0` hash mismatches); visual PNG inspection confirmed zero Z-fighting/depth artifacts on `3DMark`, `PPSSPP`, and `Azahar`.
- **A3 — `DXVK 2.7.1` ARM64EC `gc-sections + safe ICF` ([`toolkit/cross/build-dxvk-arm64ec.sh`](../toolkit/cross/build-dxvk-arm64ec.sh), KEPT):** LLVM-MinGW 23.1.7 ThinLTO (`__gxx_personality_seh0`) and PGO (`__llvm_profile_runtime`) lack `arm64ec` runtime symbols, while **`-ffunction-sections -fdata-sections -Wl,--gc-sections -Wl,--icf=safe`** built cleanly across all 5 CHPE DLLs, shrinking total footprint **`-31.8%` (`12.04 → 8.21 MB`)** (`d3d11 -19.1%`, `d3d9 -24.8%`, `dxgi -60.3%`, `d3d8 -36.5%`, `d3d10core -24.3%`) and lifting `duobench_d3d11` `+1.2%`. Combined with `0006` LRZ, cool-start `3DMark Max` broke BOTH `16K` and `17K`: **`16,183` Overall / `17,206` Graphics (`GT1 74.11 / GT2 75.53 FPS`)**!
- **A4 — `libdrm_freedreno` Audit:** `readelf -d` confirmed Mesa `26.3.1` uses internal `libfreedreno_drm` (already under Clang IR PGO + ThinLTO + Safe ICF + `DT_RELR`).
- **Honestly Rejected Lead A Candidates (`0` Faults):**
  - `A1` Fragment `FP16`/`mediump` lowering (`ir3_nir_lower_fs_fp16`): `vkmark` `+1.9–2.2%`, but `3DMark GT1 +0.16%` (ROP/mem-bound) and `GT2` timed out in `singleinit` (`184.1 s`) → reverted cleanly.
  - `has_fs_tex_prefetch=true` (regressed combined `L6 16,699` vs `L5 16,821`), `has_gmem_fast_clear=true` (`16,454`), `TU_DEBUG=forcebin` (`16,443`), `disable_conservative_lrz=true` (`16,460`), `ir3` `th128x10` (`effect2d -12.3%`) & `th128alu` (`3DMark -0.84%`).
  - `dxvk.conf` sweep (`enableDescriptorBuffer`, `relaxedBarriers`, `invariantPosition=False`, `maxFrameLatency=1` `-2.3%`, `maxFrameLatency=3`, `cachedDynamicResources=vi/c`, `useRawSsbo`, `enableGraphicsPipelineLibrary=True` `-11.1%`) → existing defaults kept untouched.

### 10.2 Lead B — CPU / JIT Ceiling Challenge (`FEX-2612` & `Box64` — Root-Caused & Honestly Audited)
- **Mystery #1 (`FEX_TSOENABLED=0` `duobench_cpu` `int_ms` Slowdown) 100% Root-Caused:** Live `/proc/<pid>/mem` JIT disassembly proved emitted ARM64 machine code for `<L1>` and `<step_logic>` is **100% bit-for-bit identical** under `TSO=1` and `TSO=0`. Disabling TSO shrinks earlier startup blocks, shifting `<step_logic>` by `-0x420` bytes into a quantized 3-level Cortex-A73 BTB/branch-history resonance cliff (`+52M..+72M` extra branch-misses despite `-2.1%` fewer instructions; pinning `F1` `TSO=0` onto `wineserver`'s core breaks resonance to `695.39 vs 695.52 ms = 0.0%` delta). Real-world `3DMark Physics` (`TSO=0`) is completely unaffected (`43.20 FPS`, `+71%` over `TSO=1`).
- **Mystery #2 (`msvcrt.dll` & `ntdll.dll` ARM64EC Audit):** All 5 Wine core DLLs verified native ARM64EC (`pei-aarch64-little`). PMU `nm`-resolved histogram (`9,092` GT1 samples) exposed Wine 11.16 `msvcrt.dll` `memmove` (`1.29%` of ALL GT1!) used a strict-alignment scalar C loop instead of unaligned NEON `ldp/stp q*` *(subsequently shipped in production as Wine `03` NEON/`DC ZVA` CRT optimization)*.
- **Honestly Rejected Neutral JIT Prototypes (No Bloat Kept):**
  - `FEX-2612` `V1` (`ColdRetLookup`, `-14.1%` branches), `V2` (`ColdRet+ColdSusp`, `-42.4%` branches, Physics `+0.08%` noise), `V4/V5` (`ret x30`, `-0.30%`), `V6` (`EL0+BHB+ICF`, `-19%` size, GT1 `-0.7%`) → `F1` (`2 MiB` PMD) remains winner (`0` repo changes).
  - Custom Clang 21.1.8 ThinLTO + PGO `-O3 -mcpu=cortex-a73` `Box64 0.4.5` (`21 MiB` `-25%`, minor faults `-50.9%`, L1i misses `-5.4%`, cold wall `-1.28%`, `duobench_cpu_elf_x64` 6-rep ABBA `1,963.99 vs 1,964.83 ms = -0.04%` tie because `99%+` cycles run in hand-assembled Dynarec JIT buffers) → stock `/usr/local/bin/box64` kept untouched.

### 10.3 Lead C — SoC Interconnect / SMMU Audit & Lean `K1` Kernel (`7.2.11-nf-va48-a73-p2`, 2× Reboot Verified)
- **C1/C2 Hardware Ceilings Proven from Source & Live DebugFS:** (a) Neither CPU (`apps_proc → ebi`) nor GPU (`qnm_gpu_nrt → ebi`) traverses `SNOC` (`bus_2_clk`, `200 MHz`); `CNOC` (`75 MHz`) is already maxed; `C2-6` DTB (`opp-600000000` `6,220 → 7,216 MB/s`) measured **`0.00%` delta** (`16.32 vs 16.32 FPS`) because Phase 2B `C2-5` `1b8e200.pmu` already lifts `ebi` to `1804.8 MHz` under active loads → reverted to Phase 2B DTB (`dd701cbc...` at M9; later updated to exact-1804.8 MHz `phase2b.dtb` `370ba41c...`). (b) `59a0000.iommu` already programs `ACTLR = PREFETCH_DEEP | CPRE | CMTLB`; `drivers/gpu/drm/msm/msm_iommu.c:567` intentionally clamps Turnip `VM_BIND` to `4 KB` because `io-pgtable-arm` removed split-on-unmap (`0` faults preserved; legacy OpenGL already uses `2 MiB` via `shmem_enabled=within_size`).
- **C3/C4 — Lean `K1` Kernel (`7.2.11-nf-va48-a73-p2`, KEPT) vs. Stage-2 AutoFDO (`K1-AFDO`, REJECTED):** Pruning generic Debian ARM64 server config (`CONFIG_NR_CPUS=512→8` + inline `u64` cpumask, `NUMA=n`, `KVM=n` removing `PREEMPT_NOTIFIERS`/`MMU_NOTIFIER`, `INIT_STACK_NONE=y`, `STACKPROTECTOR=n` eliminating **`13,838`** `__stack_chk_fail` sites, `RANDOMIZE_KSTACK_OFFSET=n`, `AUDIT=n`, `SLUB_DEBUG=n`, `UNMAP_KERNEL_AT_EL0=n` while preserving Spectre fallback & `282/282` `.ko`) shrank `vmlinux` `.text -6.12%` (`22.17→20.81M`), `.bss -35.0%` (`653→424K`), `el0_svc_common` `-42.0%`, `handle_mm_fault` `-23.3%`, and `__kmalloc_cache` `-38.8%`:

| Benchmark / Metric (Post-Lead-A `0006` LRZ + `DXVK ICF`, `0` Faults) | Baseline (`7.2.11-nf-va48-a73`) | **`K1` (`7.2.11-nf-va48-a73-p2`) — KEPT** | `K1-AFDO` (`-p2-afdo`, Rej.) | `K1` vs Base |
|---|---:|---:|---:|---:|
| **`vmlinux` `.text` / `.bss` / Total** | `22.17M` / `653K` / `32.65M` | **`20.81M` / `424K` / `30.61M`** | `21.09M` / `424K` / `30.88M` | **`-6.1% / -35.0% / -6.2%`** |
| **`S4 getpid()` Syscall Latency** | `235.37 ns` | **`136.16 ns`** | `135.04 ns` | **`-42.15%` (`1.73×` faster!)** |
| **`S4 Futex` Same-CPU / Cross-Core** | `3,077.6` / `21,702.8 ns` | **`2,712.2` / `15,710.2 ns`** | `2,943.3` / `22,742.2 ns` | **`-11.9%` / `-27.6%`** |
| **`S3 Pipe 2T` Same-CPU / `EventFD 8T`** | `7.14` / `11.90 µs` | **`6.24` / `11.12 µs`** | `6.14` / `11.44 µs` | **`-12.6%` / `-6.5%`** |
| **`duobench_d3d11_x64` (`1200×675` Max)** | `24.85 FPS` (`init 850.5`, `p99 56.61 ms`) | **`25.71 FPS` (`init 668.6`, `p99 39.19 ms`)** | `24.79 FPS` (`init 681.9`, `p99 67.23 ms`) | **`+3.46%` (`init -21.4%`, `p99 -30.8%`)** |
| **`3DMark Ice Storm Max` / `Balanced`** | `16,001` / `15,641` | **`16,089` (`Phys 13,554`) / `15,674` (`Phys 12,381`)** | `15,979` / `15,634` | **`+88` / `+33 pts`** |

> **AutoFDO Note (`toolkit/kernel/gen-kernel-autofdo.py`):** Non-LBR `armv8_pmuv3` KASLR-corrected Stage-2 Clang AutoFDO + `-fsplit-machine-functions` built and cold-booted cleanly (`32,158` live samples → `287` `.cold` splits), but without LBR/SPE/BRBE edge weights `.cold` splitting (`+272 KiB` `.text`) trailed `K1` on `3DMark Max` (`15,979` vs `16,089`) and `duobench_d3d11` (`24.79` vs `25.71 FPS`) → honestly rejected & cleanly uninstalled; `K1` verified across **2 consecutive clean cold reboots** (`52/52` + `23/23` PASS, preserved fallbacks `duolinux-prev-a73.conf`, `duolinux-prev-va48.conf`, `duolinux-hardened.conf`).

### 10.4 Final Unified 7-Way Progression Scorecard (`PRE → M9 Ceiling-Breaker`, `cpu_post_m9.json` & `system_post_m9.json`)

| Stage | Benchmark Metric | PRE (`f86e01d`) | Industry | Novel | Phase 2B | All-6 (`M7`) | Deep (`M8`) | **Ceiling-Breaker (`M9`)** | **Total vs PRE** |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| **S1+S2** | **Ptr-Chase `2 / 16 / 64 MB` (Auto)** | `214.7 / 328.1 / 382.8 ns` | `211.8 / 297.6 / 322.0` | `195.0 / 272.9 / 274.1` | `106.4 / 144.4 / 148.0` | `106.2 / 144.3 / 147.9` | `105.9 / 144.3 / 147.9` | **`106.3 / 144.3 / 147.9 ns`** | **`-50.5 / -56.0 / -61.4%`** |
| **S2 VM** | **Anon Page Fault `64 MB` `1T` / `4T` (`K/s`)** | `29.4` / `78.1` | `289.3` / `875.8` | `1,949.3` / `2,068.7` | `2,251.9` / `2,155.3` | `2,244.0` / `2,156.5` | `2,342.3` / `2,320.2` | **`2,293.5` / `2,176.9 K/s`** | **`78.0×` / `27.9×`** |
| **S3 IPC** | **`Pipe 2T` Same** · **`EventFD 8T`** | `128.9 µs` · `453.2 µs` | `129.2` · `49.5` | `129.0` · `54.0` | `7.07` · `11.71` | `6.87` · `12.64` | `6.81` · `10.88` | **`6.37 µs` ★ · `9.58 µs/hop` ★** | **`20.2×` · `47.3×!`** |
| **S4 Sys** | **`getpid()` Syscall** · `Futex` Same / Cross | `28,802` · `64,024 / 16,453` | `28,808` · `64,213 / 16,037` | `28,784` · `64,139 / 16,061` | `236.28` · `2,955 / 7,353` | `235.13` · `3,025 / 7,480` | `234.84` · `3,016 / 4,910` | **`136.51 ns` ★ · `2,686` ★ / `7,038 ns`** | **`211.0× (-99.53%!)` · `23.8×`** |
| **S5 User** | `malloc 4T` Mixed · `Python` · **`SQLite 20K`** | `0.181` · `139.3` · `211.2` | `0.222` · `123.2` · `162.5` | `0.220` · `111.5` · `153.8` | `1.501` · `68.4` · `143.9` | `1.524` · `67.8` · `144.7` | `1.443` · `68.4` · `145.9` | **`1.53 M/s` ★ · `68.4` · `143.78 ms` ★** | **`8.45×` · `-50.9%` · `-31.9%`** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Balanced`, `PWM ≤ 80`)** | `12,471` (`15,709` · `7,245`) | `12,803` (`15,872` · `7,636`) | `13,308` (`15,546` · `8,851`) | `14,890` (`15,982` · `12,017`) | `14,795` (`16,024` · `11,666`) | `15,556` (`16,818` · `12,322`) | **`15,674` peak / `15,543–15,567` suite (`Gfx 16,903–16,964` ★, `GT2 75.05`, `Phys 12,301–12,381`)** | **`+25.7%` Overall · `+70.9%` Physics!** |
| **S6 3DMark** | **`3DMark Ice Storm` (`Max 2016/950`)** | `13,221` (`15,748` · `8,468`) | `13,255` (`15,749` · `8,529`) | `13,855` (`15,657` · `9,878`) | `15,297` (`15,950` · `13,382`) | `15,335` (`15,984` · `13,430`) | `15,927` (`16,799` · `13,481`) | **`16,183` peak / `16,089` K1 / `15,984` suite (`Gfx 17,206` peak ★, `Phys 13,608` ★ / `43.20 FPS` ★)** | **`+22.4%` Overall · `+60.7%` Physics!** |
| **Boot / Idle** | **`systemd-analyze`** · **`IRQ 11` Idle** · **Selftests** | `17.96 s` · `452.9 /s` | `2.98 s` · `151.7 /s` | `2.98 s` · `88.2 /s` | `2.76 s` · `75.3 /s` | `2.76 s` · `75.3 /s` | `2.76 s` · `75.3 /s` | **`2.625 s` ★ (`25.62 s` GUI) · `64.5 /s` ★ · `11/11` (`584 ms`) & `9/9` (`3.58 s`)** | **`6.84×` boot · `-85.8%` IRQ 11 · `52/52` + `23/23`** |
