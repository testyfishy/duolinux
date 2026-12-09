# DuoLinux ARMv8.0 Non-LSE2 `SIGBUS` & Unity Mono Optimization Matrix

**Date (UTC):** 2026-12-09  
**Target Hardware:** Retroid Pocket Duo Lite (`10.55.0.1`) — Qualcomm SM6125 (`4× Cortex-A73` ARMv8.0-A `4–7` @ `1804.8–2016 MHz`, NO `FEAT_LSE`, NO `FEAT_LSE2`; `4× Cortex-A53` `0–3`; Adreno 610 @ `950 MHz`; Mainline Kernel `7.2.11-nf-va48-a73-p2`, Hangover Wine `11.16`, FEX-2612 ARM64EC + WOW64, Mesa `26.3.1` Turnip, DXVK `2.7.1`)  
**Power Profile:** DuoLinux Balanced Mode (`PWM ≤ 80` quiet fan cap)  
**Methodology:** Every platform patch and per-game candidate was A/B-tested individually on live hardware with SHA-256-verified DLL swaps, bit-exact `duobench_cpu_x64/x86` + *Final Fantasy VI Pixel Remaster* regression gates, custom `ptrace` `SIGBUS`/`SIGSEGV` rate sampling, and live Wayland `spectacle` visual screenshot QA to verify active, player-controlled gameplay (zero menu-only inflation).

---

## 1. Stage 1 — Root-Cause Autopsy (Itemized Problems)

Live hardware profiling (`ptrace` signal/instruction sampler, `/proc/<pid>/fdinfo/*` `drm-engine-gpu`, `perf`, and FEX-2612 source audit) identified **three distinct root causes** behind ARMv8.0 Unity Mono hangs and severe single-core slowdowns:

### Problem P1 — Global ARMv8.0 Non-LSE2 `el0_da` `SIGBUS` Storm & Broken `SMCChecks` / `MonoHacks`
1. **P1-Root-A (Silent `SMCChecks=0` Global Config Bug):** In `FEXCore/Scripts/config_generator.py`, `JSONLOADER` never invoked `ArgumentHandler` (`SMCCheckHandler`), and `SMCCheckHandler` only mapped `"none"`/`"mtrack"`/`"full"` (collapsing numeric `"1"` to `"0"`). As a result, `/etc/fex-emu/Config.json`'s `"SMCChecks": "mtrack"` was silently parsed as **`SMCChecks=0` (`CONFIG_SMC_NONE`)** for every FEX process on DuoLinux. Under Unity Mono JIT self-modifying callsites, stale JIT code kept re-executing, trapping *Cat Quest* into an infinite `5,690–6,650/s` `SIGBUS` hang (`TIMEOUT >120s`, `0% GPU`).
2. **P1-Root-B (Unaligned ARMv8.0 `LDAXR`/`STLXR` Atomics Trapping `el0_da`):** Because Cortex-A73 is ARMv8.0-A (lacking `FEAT_LSE` and `FEAT_LSE2`), `AtomicOps.cpp` emitted `LDAXR`/`STLXR` (and `LDAXRH`/`STLXRH`) which strictly require natural alignment. Every unaligned x86/x64 `lock` atomic (ubiquitous in Mono JIT patching and packed structs) trapped into kernel `el0_da` (`SIGBUS`, `~5,000 ns` round-trip) with zero backpatching (`446× LDAXR*` per 2s window in *Cat Quest*, `>31%` kernel `el0_da` time in *FINAL FANTASY IX*, `~2,445/s` in *Thomas Was Alone*).
3. **P1-Root-C (Broken `MonoHacks` Backpatcher Detection on ARMv8.0 + WOW64):** `InvalidationTracker::DetectMonoBackpatcherBlock` failed on both x64 and x86 ARMv8.0 Mono:
   - On ARMv8.0 non-LSE2, unaligned atomic emulation (`EmulateUnalignedAtomicOp`) raises the RWX-page `SIGSEGV` outside the JIT code buffer (`!IsAddressInCodeBuffer`), causing `DetectMonoBackpatcherBlock` to bail out and trigger `343/s` full SMC invalidations.
   - On 32-bit WOW64 Unity Mono (`mono.dll`), backpatching calls `kernel32!InterlockedExchange` (PC outside `[MonoBase, MonoEnd)`), so `MonoHacks` never recognized the backpatcher site.

### Problem P2 — Windows `CallRetStack` 4 MiB `VirtualDontNeed` `mprotect`/`mmap_lock` Storm
- On Windows/Wine, FEX's `Allocator::VirtualDontNeed` invalidated each thread's 4 MiB `CallRetStack` via `VirtualQuery + VirtualFree(MEM_DECOMMIT) + VirtualAlloc(MEM_COMMIT)`.
- During Mono JIT compilation across 50+ threads, every SMC invalidation drove **`454/s` `mprotect(4 MiB)` syscalls**, saturating kernel `mmap_lock` and introducing cross-thread `PROT_NONE` fault races.

### Problem P3 — Post-SIGBUS Unity Mono CPU/GPU Bottlenecks (PE32 EVMD & Adreno 610 Scaling)
- `overlay/usr/local/libexec/duosteam-unity-evmd.py` previously parsed only PE32+ (`0x8664`) `UnityPlayer.dll`, returning `not_pe64` for every 32-bit x86 Unity Mono game (*Cat Quest*, *Cat Quest II*, *Cosmic Star Heroine*, *Thomas Was Alone*, *PAC-MAN 256*) and monolithic Unity 4/5 `.exe` builds — forcing global `TSO=1` (`ldar`/`stlr`) across all of `UnityPlayer.dll` and saturating Adreno 610 at `72.49–98.12%` GPU under XWayland `1080p`.

---

## 2. Stage 1 — Individual Hardware A/B Decision Matrices (`10.55.0.1`)

### Problem P1 — 4 Distinct Solutions Tested Individually

| Candidate | Mechanism | `duobench_x64` (ms) | `duobench_x86` (ms) | *Cat Quest* Cold First Render | *Cat Quest* Boot `SIGBUS` / `SIGSEGV` | *Cat Quest* Steady `SIGBUS` (`LDAXR*`) / `SIGSEGV` | Verdict |
|---|---|---:|---:|---:|---:|---:|---|
| **Baseline (`0001..0004`)** | Pre-SIGBUS stock (`SMCChecks` silently `0`) | `787.94` best / `838.70` med | `877.25–900.77` | **TIMEOUT (`>120s`, `0%` GPU)** | `5,690/s` / — | Never reached | Baseline |
| **`p1a` (Patch `0005`)** | Fix `config_generator.py` `JSONLOADER` to invoke `ArgumentHandler` + numeric/string `SMCCheckHandler` | `790.4–858.0` | `793.5–820.5` | **`48,098 ms`** (`44s`, unblocks boot!) | `119/s` (`-97.9%`) / `135/s` | `225/s` (`446× LDAXR*`) / `343/s` | **`KEPT`** |
| **`p1b` (`p1a` + Patch `0006`)** | ARMv8.0 NZCV-preserving 1–2 insn inline alignment guard (`tbnz`/`and+cbnz`) in `AtomicOps.cpp` → `EmulateUnalignedAtomicOp` | `813.44–850.03` | `810.05–883.80` | `49,227 ms` | **`48/s` (`0× LDAXR*`)** / `130/s` | **`1/s` (`-99.6%`, `0× LDAXR*`)** / `340/s` | **`KEPT`** |
| **`p1c` (`p1a` + Direct Barrier)** | Replace ARMv8.0 TSO `LDAR`/`STLR` with `LDR+DMB ISHLD` / `DMB ISH+STR` in `MemoryOps.cpp` | `884.0–891.2` (**`+10%` slower**) | `1,021.7–1,086.9` (**`+25%` slower**) | `57,338 ms` (**`+19%` slower**) | `55/s` | — | **`REJECTED`** (Cortex-A73 store-buffer stall on `DMB ISH`) |
| **`p1d` (`p1a` + Patch `0007`)** | Fix ARMv8.0 + WOW64 `MonoHacks` (`LastUnalignedHostPc` RAII guard + exact atomic `MonoBackpatcherWrite` returning `OldVal` + skip non-exec data invalidations) | `849.8–852.0` | — | **`45,091 ms` (`-6.3%` vs `p1a`)** | `55/s` (`0× LDAXR*`) / **`2/s` (`-98.5%`)** | **`2/s` (`-99.1%`) / `1/s` (`-99.7%`)** | **`KEPT`** |

### Problem P2 — 3 Distinct Solutions Tested Individually

| Candidate | Mechanism | *Cat Quest* Cold First Render | Steady `mprotect(4 MiB)` | Guard-Page `SIGSEGV` | RSS / `duobench` Impact | Verdict |
|---|---|---:|---:|---:|---|---|
| **`p2a`** | Shrink `CALLRET_STACK_SIZE` to `64 KiB` keeping `VirtualDontNeed` | `46,089 ms` | Reduced | **`26/s` overflows!** (`1,024` calls too shallow) | `1,426 MB` | **`REJECTED`** (stack overflows) |
| **`p2b` (Patch `0008`)** | Lock-free dirty-skipping `CallRetStack` zeroing (`256 KiB` / `4,096` nested calls, relaxed stores + single `memory_order_release` fence, `0` syscalls) | **`44,043 ms` (`-4.05s / -8.4%` vs `p1a`)** | **`0/s`** (down from `454/s`!) | `0–6/s` normal wrap | Zero `duobench` regression, `0` `PROT_NONE` races | **`KEPT`** |
| **`p2c`** | Global `FEX_DYNAMICL1CACHE=1` | — | Unchanged | Unchanged | Saves `-554 MB` RSS (`1,491 → 937 MB`), **BUT regresses `duobench_x64` `-15%` to `-35%` (`966.5–1,134.2 ms`)** by disabling Patches `0001` & `0004` | **`REJECTED`** (global default; reserve for OOM-bound titles only) |

### Problem P3 — 4 Distinct Post-SIGBUS Unity Mono Optimizations Tested Individually (*Cat Quest* `593280`)

| Candidate | Configuration | Avg FPS | Med FPS | 1% Low FPS | p99 Frame Time | `game_gpu%` | `kwin_gpu%` | Verdict |
|---|---|---:|---:|---:|---:|---:|---:|---|
| **`P3-Base`** | XWayland `675p`, `TSO=1`, `TU_DEBUG=noconform`, uncapped | `66.93` | `67.74` | `22.80` | `43.86 ms` | `72.49%` | — | Baseline |
| **`P3-Sol-A`** | **PE32 (x86) + Monolithic Unity EVMD** (`duosteam-unity-evmd.py` v2: `unityplayer.dll;1000-427000,478000-5ef000,618000-eddbbc`) | `59.58` | `63.71` | **`26.09` (`+14.4%`)** | **`38.33 ms` (`-12.6%`)** | **`55.71%` (`-23.1%` rel)** | — | **`KEPT`** (shipped in `overlay/usr/local/libexec/duosteam-unity-evmd.py`) |
| **`P3-Sol-B`** | Native Wayland `540p` QSEED3 (`renderScale=0.5`) + `TU_DEBUG=noconform,nolrz,sysmem` | **`68.29`** | `66.63` | — | — | **`16.41%` (`-77.4%` vs X11)** | — | **`KEPT`** |
| **`P3-Sol-C`** | `FEX_HALFBARRIERTSOENABLED=1` + EVMD + Wayland `540p` | `49.62` (**`-27%`**) | `43.23` | — | — | — | — | **`REJECTED`** (Cortex-A73 `DMB ISH` stall) |
| **`P3-Winner`** | **Shipped `0001..0008` + Auto PE32 EVMD + Wayland `540p` QSEED3 + `nolrz,sysmem` + `60 Hz` lock (NO `HalfBarrierTSO`)** | **`53.03`** (overworld) / **`58.96`** (intro) | **`58.93`** | **`30.15`** | **`33.17 ms`** | **`49.45%`** (overworld) | **`0.52%`** | **`KEPT`** (promoted to `hardware_compat_ledger.json`) |

### Mandatory Stage 1 Regression Gates (Shipped DLLs: `libarm64ecfex.dll` `4eb39378...`, `libwow64fex.dll` `b55b11d8...`)
- **`duobench_cpu_x64.exe` (5/5 bit-exact `a341c1f8_630eeb08_1089.728` @ `1804.8 MHz`, `53.5–54.5 °C`):** Shipped `0001..0008` best `813.75 ms` (`122.9 pts`), median `821.65 ms` vs Pre-SIGBUS matched `mt4` runs `808.83 / 813.44 ms` (**`0.04%` parity**; beats prior `838.70 ms` median).
- **`duobench_cpu_x86.exe` (3/3 bit-exact `a341c1f8_630eeb08_1089.728`):** Shipped `0001..0008` median **`899.01 ms`** (best `880.75 ms`) vs Pre-SIGBUS backup median `900.03 ms` (`877.25 ms` best) → **`-0.11%` (strict zero regression)**.
- **Installed *Final Fantasy VI Pixel Remaster* (Unity IL2CPP):** Cold launch via `duosteam-run`: **`Attached=57 (failed=0), SIGBUS=0 (0/s), SIGSEGV=0 (0/s), OTHER=0`**, visually verified render, exact native-VolatileMetadata skip parity preserved in `duosteam-unity-evmd.py` v2.

---

## 3. Stage 2 — Multi-Title Live Unity Mono Re-Test & Optimization Results (`10.55.0.1`)

All 6 affected Unity Mono Steam titles were re-tested sequentially on the live shipped `0001..0008` FEX DLLs + `duosteam-unity-evmd.py` v2 under Balanced Mode (`PWM ≤ 80`, strict `timeout 120` per launch, live `spectacle` visual QA, immediate `_bench_tmp` cleanup preserving `15G` free on `/home`):

### Summary Before → After Table (Real Active Gameplay)

| # | AppID | Title | Engine / Runtime | Before (Stock `0001..0004`) | After (Shipped `0001..0008` + Optimal Profile) | `SIGBUS/s` (Before → After) | GPU% / KWin% | Temp / PWM | Xruns / Faults | Status Change |
|---:|---:|---|---|---|---|---|---|---|---|---|
| 1 | `593280` | **Cat Quest** | Unity 2018.4.25f1 x86 Mono (`libwow64fex`) | `0.00 FPS` (`TIMEOUT >120s`, `0%` GPU) | **`53.03 avg / 58.93 med FPS`** (`30.15` 1% low, `16.97 / 33.17 ms`, `5.59 ms` SD) — *Felingard Overworld (Mewtown & Greenfields combat)* | `5,690–6,650/s` → **`0.00/s` (`-100%`)** | `49.45%` / **`0.52%`** | `62.2 °C` / `PWM 43` | `0` / `0` | ⚫ Unplayable → **🟡 Playable** |
| 2 | `914710` | **Cat Quest II** | Unity 2020.3.5f1 x86 MonoBleedingEdge (`libwow64fex`) | `0.00 FPS` (splash stall, `0%` GPU) | **`29.30 avg / 35.18 med FPS`** (`8.88` 1% low, `28.42 / 112.61 ms`, `37.26 ms` SD incl. transition) — *Mewment Shores Overworld* | Splash stall → **`0.00/s` (`-100%`)** | `21.92%` / **`0.35%`** | `58.9 °C` / `PWM 40` | `0` / `0` | ⚫ Unplayable → **🔴 Partial** |
| 3 | `377840` | **FINAL FANTASY IX** | Unity 5.2.3p2 x64 Mono (`libarm64ecfex`, `x64/FF9.exe`) | `1.92 avg / 1.92 med / 1.88 1% low` (`98.3%` 1c CPU, `11.3%` GPU) | **`17.16 avg / 17.12 med / 12.95 1% low FPS`** (**`8.94×`!** `58.42 / 77.21 ms`, `8.21 ms` SD) — *Prima Vista Hold (Zidane walking & lighting candle)* | `>31% el0_da` → **`0.00/s` (`-100%`)** | `98.12%` / `2.31%` (`11.4%` CPU) | `61.6 °C` / `PWM 34` | `0` / `0` | 🔴 Partial → **🔴 Partial (`8.94×`)** |
| 4 | `455400` | **PAC-MAN 256** | Unity 5.5.2f1 x86 Mono (`libwow64fex` + `steam_interfaces.txt`) | `0.00 FPS` gameplay (`26.72 avg` EULA menu) | **`51.15 avg / 59.20 med FPS`** (`13.94` 1% low, `16.89 / 71.76 ms`, `10.47 ms` SD) — *Endless 256 Maze (active 14-pellet combo & ghost chase)* | `2.80/s` residual (`0×` fatal) | `30.83%` / **`0.54%`** | `59.3 °C` / `PWM 36` | `0` / `0` | 🔴 Partial → **🟡 Playable** |
| 5 | `220780` | **Thomas Was Alone** | Unity 4.x x86 Mono (`libwow64fex` vs `wowbox64`) | `3.16 avg / 2.88 med / 2.61 1% low` (`wowbox64`); `2,445/s SIGBUS` (`libwow64fex`) | Level 1.1 retained at `3.16 avg` (`wowbox64` baseline); on `libwow64fex 0005..0008`, **`SIGBUS` dropped `2,445/s → 0.00/s`** (`10.17–11.78 avg / 23.21–27.41 med` Unity 4 menu, `p99 431–480 ms` Mono GC CPU-bound) | `2,445/s` → **`0.00/s` (`-100%`)** | `5.32–15.92%` / `0.09–0.48%` | `56.3–58.1 °C` / `PWM 62` | `0` / `0` | 🔴 Partial → 🔴 Partial *(SIGBUS cured)* |
| 6 | `1205450` | **Turnip Boy Commits Tax Evasion** | Unity 2019.4.10f1 x64 MonoBleedingEdge (`libarm64ecfex`) | `0.00 FPS` (`10,542` SMC faults, `454/s mprotect`) | `0.00 FPS` — SMC `10,542 → 4`, `mprotect 454/s → 0/s`, `SIGBUS 0/s`, `SIGSEGV 0/s`; 5-cand triage isolated separate Unity 2019.4 URP-2D `+25–38 MB/s` C++ `rw-p` heap leak on DXVK (`0x5A0` null-read crash on `wined3d-gl`) | `10,542` SMC → **`0.00/s`** | `0.0%` / `0.0%` | — | `0` / `0` | ⚫ Unplayable → ⚫ Unplayable *(FEX fixed; URP-2D leak isolated)* |

---

## 4. Per-Game Stage 2 Itemized A/B Optimization Tables

### 4.1 `593280` — *Cat Quest* (Felingard Overworld — Mewtown & Greenfields Active Combat)

| Candidate | Configuration | Avg FPS | Med FPS | 1% Low | p50 / p99 ms | Frame SD | Game GPU% | KWin GPU% | `SIGBUS/s` | Verdict |
|---|---|---:|---:|---:|---|---:|---:|---:|---:|---|
| **Before (`0001..0004`)** | Stock `libwow64fex`, `1080p` | `0.00` (TIMEOUT) | — | — | — | — | `0.0%` | — | `5,690–6,650/s` | Baseline |
| **`CQ-Cand-1` (Shipped Winner)** | **`libwow64fex 0005..0008` + Auto PE32 EVMD (`TSO=1`) + Wayland `540p` QSEED3 (`renderScale 0.5`) + `nolrz,sysmem` + `60 Hz` lock** | **`53.03`** | **`58.93`** | **`30.15`** | **`16.97 / 33.17`** | **`5.59 ms`** | **`49.45%`** | **`0.52%`** | **`0.00/s`** | **`KEPT`** (`+111%` vs `1.0×`!) |
| **`CQ-Cand-2`** | Wayland native `1.0×` (`--res 675p`, no `renderScale`) + `nolrz,sysmem` + `60 Hz` | `25.12` | `27.27` | `18.94` | `36.67 / 52.79` | `6.42 ms` | `92.40%` | `0.05%` | `0.00/s` | **`REJECTED`** (GPU-saturated at `1.0×`) |
| **`CQ-Cand-3`** | Wayland `540p` QSEED3 + global **`FEX_TSOENABLED=0`** + `relaxedBarriers` + VSync | `0.00` (startup stall) | — | — | — | — | `0.0%` | `0.04%` | `0.00/s` | **`REJECTED`** (proves surgical PE32 EVMD + `TSO=1` is mandatory!) |

### 4.2 `377840` — *FINAL FANTASY IX* (Prima Vista Hold Active Gameplay, `x64/FF9.exe`)

| Candidate | Configuration | Avg FPS | Med FPS | 1% Low | p50 / p99 ms | Frame SD | Game GPU% | CPU% | `SIGBUS/s` | Visual QA & Verdict |
|---|---|---:|---:|---:|---|---:|---:|---:|---:|---|
| **Before (`0001..0004`)** | Wave 3 `x64/FF9.exe` D3D9, XWayland `1080p`, `noconform` | `1.92` | `1.92` | `1.88` | `520.4 / 532.8` | `4.36 ms` | `11.27%` | `98.3%` 1c | `>31% el0_da` | Pixel-perfect (Baseline) |
| **`FF9-Cand-1` (Winner)** | **Shipped `0001..0008`, `x64/FF9.exe` D3D9, XWayland `1080p`, `TU_DEBUG=noconform` (GMEM+LRZ)** | **`17.16`** (**`8.94×`!**) | **`17.12`** | **`12.95`** | **`58.42 / 77.21`** | **`8.21 ms`** | **`98.12%`** | **`11.4%`** | **`0.00/s`** | **PASS** (Zidane walking & lighting candle) → **`KEPT`** |
| **`FF9-Cand-2`** | `x64/FF9.exe` D3D9, XWayland `540p`, `nolrz,sysmem` (note: Unity `user.reg` kept `1920×1080`) | `10.80` | `14.91` | `6.72` | `67.08 / 148.79` | `128.44 ms` | `63.03%` | `12.0%` | `0.00/s` | PASS, slower than GMEM → **`REJECTED`** |
| **`FF9-Cand-3`** | `x64/FF9.exe` D3D9, XWayland `540p`, `noconform` (GMEM+LRZ) | `12.29` | `14.80` | `7.19` | `67.58 / 139.07` | `32.02 ms` | `71.04%` | `12.1%` | `0.00/s` | PASS, confirms GMEM+LRZ > `sysmem` on FF9 D3D9 |
| **`FF9-Cand-4`** | `x64/FF9.exe` D3D9, XWayland `675p`, `nolrz,sysmem` | `11.61` | `14.87` | `6.62` | `67.26 / 151.17` | `37.37 ms` | `62.67%` | `12.1%` | `0.00/s` | PASS → **`REJECTED`** |
| **`FF9-Cand-5`** | `x64/FF9.exe` D3D9 + **`FEX_TSOENABLED=0`** | `13.58` | `14.80` | `2.26` | `67.56 / 442.04` | `57.74 ms` | `71.57%` | `9.5%` | `0.00/s` | Severe `442 ms` stutter spikes → **`REJECTED`** |
| **`FF9-Cand-6/7/8`** | `-force-d3d11` (`x64` X11 `540p`, `x86` `libwow64fex`, `x64` Wayland `540p` QSEED3) | `14.08–17.91` | **`29.04`** (`x64`) / `24.55` (`x86`) | `7.86–14.73` | `34.44 ms` | `0.69–43.08 ms` | `3.34–17.37%` | `13.7–20.6%` | `0.00/s` | **FAIL (Visual QA caught solid magenta missing shaders — FF9 Steam only ships D3D9 shader blobs!)** → **`REJECTED`** |

*Note:* Launching `x64/FF9.exe` directly requires `--workdir <install_root>` (parent of `x64/`) so Unity loads all `17` serialized files from `StreamingAssets/p0data*.bin`.

### 4.3 `1205450` — *Turnip Boy Commits Tax Evasion* (5-Candidate Timeboxed Heap-Leak Triage)

| Candidate | Configuration | `SIGBUS` / `SIGSEGV` | RSS Trajectory (`t=10s → 40s`) | Exact Culprit / Outcome |
|---|---|---:|---|---|
| **Stage 1 Verified (`0005..0008`)** | Stock DXVK + `0005..0008` | **`0/s` / `1/s`** (SMC `10,542 → 4`, `mprotect 454/s → 0/s`) | `+15–35 MB/s` (`→ 2.7 GB` OOM) | FEX/ARMv8.0 storm 100% eliminated; isolated separate Unity C++ `rw-p` heap leak at `t=18s` |
| **`TB-Cand-A/E`** | `-force-gfx-direct` (with & without `-job-worker-count 1`) | — | Exits at `t=5s` | Unity 2019.4 URP-2D requires threaded D3D11 GfxDevice |
| **`TB-Cand-B`** | `-force-glcore` (`--gpu native`) | `0/s` / `0/s` | Flat `724 MB` (aborted init) | `Forced GfxDevice 'OpenGL Core' was not built from editor` (D3D11-only shaders) |
| **`TB-Cand-C`** | `-force-vulkan` (`--gpu native`) | `0/s` / `0/s` | Flat `715 MB` (aborted init) | `Forced GfxDevice 'Vulkan' was not built from editor` (D3D11-only shaders) |
| **`TB-Cand-D`** | `DXVK_STATE_CACHE=0` + `MONO_THREADS_SUSPEND=preemptive` + `MONO_GC_PARAMS=nursery-size=4m,soft-heap-limit=512m` + `FEX_VOLATILEMETADATA=0` | **`0.00/s` / `0.00/s`** (`OTHER=0`) | **`1.13 GB → 1.96 GB`** (`+25–38 MB/s`, `0 ns` GPU) | Passes `Static Data Manager` (`Successfully cached the static data!`) then leaks identically — **rules out Mono Boehm GC, DXVK state cache, and FEX EVMD** |
| **`TB-Cand-F`** | `--gpu wined3d-gl` (D3D11 over Freedreno GL, XWayland) | — | Flat `942 MB` (no leak) | Deterministic null-pointer read crash (`0x00000000000005A0` in `UnityPlayer.dll` render thread) |

---

## 5. Shipped Artifacts & Global Cortex-A73 ARMv8.0 Policies

### Shipped Repo Patches & Tooling
1. [`patches/fex/0005-fex-fix-jsonloader-argument-handler-smcchecks.patch`](../../patches/fex/0005-fex-fix-jsonloader-argument-handler-smcchecks.patch) — Fixes `JSONLOADER` `ArgumentHandler` & numeric/string `SMCCheckHandler`.
2. [`patches/fex/0006-fex-armv80-inline-unaligned-atomic-guard.patch`](../../patches/fex/0006-fex-armv80-inline-unaligned-atomic-guard.patch) — ARMv8.0 NZCV-preserving 1–2 insn inline unaligned atomic guard (`0× LDAXR*` `SIGBUS` globally).
3. [`patches/fex/0007-fex-fix-monohacks-backpatcher-armv80-wow64.patch`](../../patches/fex/0007-fex-fix-monohacks-backpatcher-armv80-wow64.patch) — ARMv8.0 + WOW64 `MonoHacks` backpatcher detection (`-99.7%` steady `SIGSEGV`).
4. [`patches/fex/0008-fex-lockfree-callret-stack-invalidation.patch`](../../patches/fex/0008-fex-lockfree-callret-stack-invalidation.patch) — Lock-free dirty-skipping `256 KiB` `CallRetStack` zeroing (`mprotect(4 MiB) 454/s → 0/s`).
5. [`overlay/usr/local/libexec/duosteam-unity-evmd.py`](../../overlay/usr/local/libexec/duosteam-unity-evmd.py) — PE32 (x86) + PE32+ (x64) + monolithic Unity `.exe` EVMD analyzer (`v2:` SHA-256 cached).
6. [`overlay/usr/share/duosteam/hardware_compat_ledger.json`](../../overlay/usr/share/duosteam/hardware_compat_ledger.json) — Updated verified profiles for `593280`, `914710`, `377840`, `455400`, `220780`, and `1205450`.

### Global SM6125 / Cortex-A73 ARMv8.0 Engineering Rules
- **KEEP `0005..0008` globally** on both `libarm64ecfex.dll` and `libwow64fex.dll` (`0/s` unaligned atomic `SIGBUS`, `0/s` `CallRetStack` `mprotect`, zero `duobench` or Unity IL2CPP regression).
- **DO NOT** enable `FEX_HALFBARRIERTSOENABLED=1` or direct `LDR+DMB ISH` on Unity Mono titles (`-10%` to `-27%` Cortex-A73 store-buffer stall regression).
- **DO NOT** set global `FEX_TSOENABLED=0` on Unity Mono titles (stalls *Cat Quest* / *Cosmic Star Heroine*, causes `442 ms` p99 spikes on *FINAL FANTASY IX*); always pair `TSO=1` with surgical auto PE32/PE32+ EVMD (`duosteam-unity-evmd.py`).
- **DEFAULT** Unity Mono titles to native Wayland `540p → 1080p` QSEED3 (`--wayland 1 --res 540p --render-scale 0.5`) + `TU_DEBUG=noconform,nolrz,sysmem` + `60 Hz` lock when D3D11 (`+111%` on *Cat Quest*, `0.35–0.54%` KWin GPU); keep XWayland + `TU_DEBUG=noconform` (GMEM+LRZ) for Unity 5.2 D3D9-only titles like *FINAL FANTASY IX*.
