# SM6125 Cortex-A73 Hardware PMU Flame-Profiling Report (Lever #1)

> **Device:** Retroid Pocket Duo Lite (`10.55.0.1`, Qualcomm SM6125 / Kryo 260: `4× Cortex-A73 @ 2016 MHz` + `4× Cortex-A53 @ 1804.8 MHz`, Adreno 610 @ `950 MHz`)  
> **Kernel:** `Linux 7.2.11-nf-va48 #4 SMP PREEMPT_DYNAMIC aarch64` (`nospectre_v2 ssbd=force-off`, `VA_BITS=48`, `64 KB` `CONT_PTE` mTHP)  
> **Tooling:** `linux-perf 6.12.117-1` (`armv8_pmuv3` hardware counters, `perf stat -a -C 4-7` + `perf record -F 999 -e cycles --call-graph fp -a`, `kernel.perf_event_paranoid=-1` during capture and restored to `2` afterward; `kptr_restrict=0`)  
> **Profile:** `Balanced` (`duo-gamemode-ctl on balanced`, `A73 902.4–1804.8 MHz`, `GPU 600–950 MHz`, `PWM <= 80`)

---

## 1. Prior Art Survey: Open-Source vs. Closed-Source / Vendor PMU Profiling

| Category | Methodology / Tooling | How It Addresses ARM64 SoC Profiling | Relevance to SM6125 (`armv8_pmuv3`) |
|---|---|---|---|
| **Open-Source** | **Linux `perf` (`armv8_pmuv3`) + Brendan Gregg FlameGraphs / `perf report`** | Hardware-counter multiplexed `perf stat` (`cycles`, `inst_retired`, `l1i/l1d/l2d_cache_refill`, `l1i/l1d_tlb_refill`, `br_mis_pred`, `bus_access`) + `999 Hz` cycle-sampled call-graph profiling across kernel + userspace + JIT anonymous maps. | Zero-instrumentation native ARMv8.0-A PMU support on `7.2.11-nf-va48`; works on production Wine/FEX/Turnip binaries without rebuilds. |
| **Open-Source** | **Linux `perf inject --jit` (`jitdump`) / FEX `ProfileStats` / Mesa `u_trace` + Perfetto** | Correlates anonymous JIT code blocks (FEX/Box64/MIPS dynarecs) and GPU command-stream timelines (`u_trace`) with CPU PMU samples. | Ideal follow-up for attributing individual x86-64 guest functions inside the `43–82%` FEX `[JIT]` slice. |
| **Closed-Source / Vendor** | **Qualcomm Snapdragon Profiler / Adreno Profiler + Arm Streamline (DS-5 / Development Studio `gatord`)** | Captures synchronized Kryo PMU counters, L2/BIMC bus counters, Adreno 610 hardware performance counters (GMEM tile bins, ALU/tex stall cycles), and thread-migration timelines in a unified GUI. | Industry reference on Snapdragon handhelds (Android/Switch/Steam Deck equivalents); requires proprietary `gatord`/QDSS drivers unavailable on mainline Linux 7.2, so `perf` + `armv8_pmuv3` + `msm` DRM telemetry is the exact mainline equivalent. |
| **Closed-Source / Vendor** | **Apple Instruments (Time Profiler / Counters) & Valve SteamOS `perf`/MangoHud + BOLT/PGO pipelines** | Uses production hardware PMU sampling (`cycles` + `L1i`/`iTLB` misses) directly to drive compiler PGO/BOLT hot-function layout and asymmetric BIG/LITTLE thread QoS steering. | Directly inspires our PMU-driven feedback loop to Mesa Turnip ThinLTO/PGO (`@mesa-wine-arm64ec`), lean A73 kernel (`@lean-a73-kernel`), and `libduo_winetopo.so` A53 offload (Lever #2). |

---

## 2. Hardware PMU Counter Summary (`perf stat -a -C 4-7`, Cortex-A73 Cluster)

> **Note on LLC on SM6125:** `LLC-load-misses` is `<not supported>` as a generic alias on Cortex-A73 `armv8_pmuv3`; instead, Cortex-A73's shared `1 MiB` L2 cache **is** the cluster Last-Level Cache, measured directly via `armv8_pmuv3/l2d_cache/` and `armv8_pmuv3/l2d_cache_refill/`.

| Workload (Balanced `1804/950`) | Window | Cycles | Instructions | **IPC** | **L1i Miss % (MPKI)** | **L1d Miss % (MPKI)** | **Branch Miss % (MPKI)** | **dTLB Misses (MPKI)** | **iTLB Misses (MPKI)** | **L2/LLC Miss % (MPKI)** | **Bus Accesses** |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| **`3DMark Ice Storm` — Graphics (`gt1`, `71.49 FPS`)** | `8.01 s` | `15.15B` | `16.75B` | **`1.11`** | `1.18%` (`3.94`) | `1.31%` (`5.55`) | `3.20%` (`5.31`) | `42.76M` (`2.55`) | `27.54M` (`1.64`) | `13.78%` (`2.93`) | `127.23M` |
| **`3DMark Ice Storm` — Physics (`38.63 FPS`)** | `8.01 s` | `19.26B` | `18.46B` | **`0.96`** | `1.33%` (`4.85`) | `1.35%` (`6.74`) | `2.91%` (`4.55`) | **`95.21M` (`5.16`)** | **`70.13M` (`3.80`)** | `9.67%` (`3.59`) | `149.56M` |
| **`FINAL FANTASY VI` (Wayland `0.5×` + DXVK + `winetopo`)** | `10.01 s` | `42.09B` | `27.39B` | **`0.65`** | **`3.50%` (`9.19`)** | `1.88%` (`7.02`) | **`4.64%` (`6.35`)** | `95.22M` (`3.48`) | `20.77M` (`0.76`) | **`28.64%` (`19.87`)** | **`1,223.51M`** |
| **`PPSSPP` (`flower` native ARM64 MIPS JIT + Turnip `2×`)** | `10.00 s` | `3.94B` | `2.30B` | **`0.58`** | **`4.58%` (`19.51`)** | `1.95%` (`8.18`) | **`5.61%` (`8.66`)** | `10.80M` (`4.70`) | `5.66M` (`2.47`) | **`25.84%` (`14.06`)** | `64.47M` |
| **`Play!` PS2 (`cube.elf` native ARM64 MIPS JIT + Turnip)** | `10.01 s` | `6.18B` | `3.56B` | **`0.58`** | **`4.40%` (`18.03`)** | `1.76%` (`8.09`) | `3.50%` (`7.23`) | `13.50M` (`3.80`) | `6.58M` (`1.85`) | **`26.14%` (`12.71`)** | `92.45M` |

### Key Microarchitectural Findings
1. **3DMark Physics (`0.96 IPC`) is TLB + JIT-Code-Cache Bound:** `dTLB` (`5.16 MPKI`, `95.21M`) and `iTLB` (`3.80 MPKI`, `70.13M`) misses jump **`2.0–2.3×`** vs GT1, while `82.35%` of all cycles execute inside FEX `[JIT]` anonymous code pages. Even with `64 KB` `CONT_PTE` mTHP enabled globally, anonymous JIT executable mappings and Bullet physics arenas saturate Cortex-A73's `1024`-entry L2 TLB.
2. **FINAL FANTASY VI (`0.65 IPC`) is L2/DRAM + L1i + Branch Bound:** Unity IL2CPP (`GameAssembly.dll` + `UnityPlayer.dll`) under FEX hits a **`28.64%` L2/LLC miss rate** (`19.87 MPKI`, `1.22B` bus accesses in 10s — nearly `10×` GT1's bus rate!) and **`3.50%` L1i miss rate** (`9.19 MPKI`) + **`4.64%` branch miss rate**, driven by `Loading.Preload` (`21.34%`), `Background Job.` (`4.07%`), and `FINAL FANTASY VI` main thread (`43.35%`).
3. **Native ARM64 Emulators (`PPSSPP` / `Play!`) Hit `4.4–4.6%` L1i Misses & `25.8–26.1%` L2 Misses:** Because VSync-locked `60 FPS` frames wake up frequently across small render bursts (`PPSSPP`, `Play!`, `kwin_wayland`, PipeWire `data-loop.0`), L1i (`64 KiB`) and L2 (`1 MiB`) thrash across context switches (`0.58 IPC`). Notably, PipeWire LV2 speaker EQ (`lsp-plugins-lv2.so` + `libspa-audioconvert.so` + `libspa-filter-graph.so`) accounts for **`13.54%`** of total sampled CPU cycles during `PPSSPP` and **`8.71%`** during `Play!` — and `Play!` spends **`17.01%`** in `kwin_wayland` + `Xwayland` + `libgallium` because it runs via XCB/XWayland rather than native Wayland direct scanout!

---

## 3. Subsystem Cycle Attribution (`perf record -F 999 -e cycles -a`)

| Subsystem / Layer | `3DMark GT1` | `3DMark Physics` | `FINAL FANTASY VI` | `PPSSPP (flower)` | `Play! PS2 (cube.elf)` |
|---|---:|---:|---:|---:|---:|
| **JIT / Binary Translation (`[JIT]` + `libarm64ecfex.dll` / Emu binary)** | **`48.58%`** (`43.39%` JIT + `5.19%` FEX) | **`82.53%`** (`82.35%` JIT + `0.18%` FEX) | **`57.19%`** (`51.72%` JIT + `5.47%` FEX) | **`25.62%`** (`21.49%` JIT + `4.13%` bin) | **`18.85%`** (`16.28%` bin + `2.57%` JIT) |
| **Linux Kernel (`[kernel.kallsyms]`, incl. `swapper` idle)** | **`25.37%`** (`~20.5%` active) | **`11.38%`** (`~11.0%` active) | **`20.17%`** (`~13.8%` active) | **`40.99%`** (`~26.7%` active) | **`38.07%`** (`~25.4%` active) |
| **Wine PE + Unix (`ntdll`/`msvcrt`/`win32u`/`wineserver`)** | **`11.47%`** | **`1.39%`** | **`9.24%`** | `0.00%` | `0.00%` |
| **DXVK (`d3d11.dll`)** | **`1.68%`** | `0.31%` | **`1.20%`** | `0.00%` | `0.00%` |
| **Mesa Turnip + Gallium (`libvulkan_freedreno` + `libgallium`)** | **`2.66%`** (`1.63%` + `1.03%`) | `0.71%` (`0.33%` + `0.38%`) | **`1.91%`** (`1.15%` + `0.76%`) | **`3.45%`** (Turnip) | **`10.29%`** (`4.77%` Turnip + `5.52%` KWin Gallium) |
| **`libc.so.6` + `[vdso]`** | `4.24%` | `1.90%` | `3.13%` | `4.01%` | `5.90%` |
| **KWin / Qt6 / Wayland / XWayland** | `~2.91%` | `~1.00%` | `~2.49%` | `~8.15%` | **`~12.53%`** |
| **PipeWire Audio DSP (`lsp-plugins-lv2`, `spa-audioconvert`, `spa-filter-graph`)** | `<0.2%` | `<0.1%` | **`1.09%`** | **`13.54%`** | **`8.71%`** |

---

## 4. Top-20 Hot Functions / DSOs per Workload

### 4.1 `3DMark Ice Storm` — Graphics (`gt1`)

| Rank | Overhead | Process / Comm | DSO | Symbol / Hot Site |
|---:|---:|---|---|---|
| 1 | `3.26%` | `swapper` | `[kernel.kallsyms]` | `[k] cpuidle_enter_state` |
| 2 | `2.80%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] __schedule` |
| 3 | `1.73%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] el0_svc` |
| 4 | `1.60%` | `swapper` | `[kernel.kallsyms]` | `[k] finish_task_switch.isra.0` |
| 5 | `1.10%` | `3DMarkICFWorklo` | `msvcrt.dll` | `[.] 0x00000000000cc0e4` (PE runtime memcpy/CRT loop) |
| 6 | `0.96%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] _raw_spin_unlock_irqrestore` |
| 7 | `0.87%` | `3DMarkICFWorklo` | `libc.so.6` | `[.] getrusage` |
| 8 | `0.69%` | `3DMarkICFWorklo` | `msvcrt.dll` | `[.] 0x00000000000cc0f0` |
| 9 | `0.59%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] __arch_copy_to_user` |
| 10 | `0.56%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] __pi_memset_generic` |
| 11 | `0.51%` | `3DMarkICFWorklo` | `libc.so.6` | `[.] __sched_yield` |
| 12 | `0.39%` | `3DMarkICFWorklo` | `[JIT] tid 21155` | `[.] 0x00007ffffee36690` (FEX translated hot loop) |
| 13 | `0.38%` | `3DMarkICFWorklo` | `win32u.so` | `[.] NtUserPeekMessage` |
| 14 | `0.37%` | `swapper` | `[kernel.kallsyms]` | `[k] handle_softirqs` |
| 15 | `0.36%` | `3DMarkICFWorklo` | `[JIT] tid 21155` | `[.] 0x00007ffffee36680` |
| 16 | `0.35%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] __pi_dcache_clean_poc_nosync` |
| 17 | `0.35%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] __flush_tlb_range.isra.0` |
| 18 | `0.30%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] getrusage` (total `getrusage` path = `1.43%`!) |
| 19 | `0.29%` | `3DMarkICFWorklo` | `libc.so.6` | `[.] pthread_mutex_lock` |
| 20 | `0.27%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] do_sched_yield` |

- **Top Mesa Turnip (`libvulkan_freedreno.so`, `1.63%` DSO total):** `tu_update_descriptor_sets<(chip)6>` (`0.10%`), `tu6_draw_common<(chip)6>` (`0.07%`), `tu6_init_static_regs<(chip)6>` (`0.04%`), `vk_dynamic_graphics_state_copy` (`0.04%`), `tu_emit_draw_state<(chip)6>` (`0.04%`), `tu_bind_descriptor_sets<(chip)6>` (`0.04%`), `tu_cs_reset` (`0.04%`), `tu6_emit_descriptor_sets<(chip)6>` (`0.04%`), `tu_setup_dynamic_render_pass` (`0.03%`), `queue_submit` (`0.03%`), `tu_CmdBindPipeline` (`0.03%`).
- **Top Wine Unix (`win32u.so` `2.06%` + `ntdll.so` `1.85%`):** `NtUserPeekMessage` (`0.38%`), `NtQueryPerformanceCounter` (`0.21%`), `NtYieldExecution` (`0.18%`), `ntdll.so` syscall dispatcher `0x397a0..0x398d4` (`~0.35%`), `PsGetCurrentThreadId` (`0.08%`).

### 4.2 `3DMark Ice Storm` — Physics (`physics`)

| Rank | Overhead | Process / Comm | DSO | Symbol / Hot Site |
|---:|---:|---|---|---|
| 1 | `2.16%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] __schedule` |
| 2 | `2.08%` | `3DMarkICFWorklo` | `[JIT] tid 21380` | `[.] 0x00007fffff76193c` (Bullet rigid-body solver) |
| 3 | `2.05%` | `3DMarkICFWorklo` | `[JIT] tid 21380` | `[.] 0x00007fffff76148c` |
| 4 | `2.05%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] el0_svc` |
| 5 | `1.98%` | `3DMarkICFWorklo` | `[JIT] tid 21380` | `[.] 0x00007fffff76161c` |
| 6 | `1.95%` | `3DMarkICFWorklo` | `[JIT] tid 21380` | `[.] 0x00007fffff7617ac` |
| 7 | `1.00%` | `3DMarkICFWorklo` | `[JIT] tid 21380` | `[.] 0x00007fffff761784` |
| 8 | `0.92%` | `3DMarkICFWorklo` | `libc.so.6` | `[.] getrusage` (`1.63%` total incl. kernel + `ns_to_kernel_old_timeval`) |
| 9 | `0.91%` | `3DMarkICFWorklo` | `[JIT] tid 21380` | `[.] 0x00007fffff7615f4` |
| 10 | `0.90%` | `3DMarkICFWorklo` | `[JIT] tid 21380` | `[.] 0x00007fffff761914` |
| 11 | `0.81%` | `3DMarkICFWorklo` | `[JIT] tid 21380` | `[.] 0x00007fffff76195c` |
| 12 | `0.80%` | `3DMarkICFWorklo` | `[JIT] tid 21380` | `[.] 0x00007fffff7617cc` |
| 13 | `0.80%` | `3DMarkICFWorklo` | `[JIT] tid 21380` | `[.] 0x00007fffff7614ac` |
| 14 | `0.49%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] _raw_spin_unlock_irqrestore` |
| 15 | `0.48%` | `3DMarkICFWorklo` | `libc.so.6` | `[.] __sched_yield` (`0.93%` total incl. `NtYieldExecution` + `do_sched_yield`) |
| 16 | `0.40%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] __pi_memset_generic` |
| 17 | `0.33%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] mmput` (paired with `get_task_mm` `0.15%`) |
| 18 | `0.32%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] getrusage` |
| 19 | `0.28%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] do_sched_yield` |
| 20 | `0.26%` | `3DMarkICFWorklo` | `[kernel.kallsyms]` | `[k] __arch_copy_to_user` |

### 4.3 `FINAL FANTASY VI` (Wayland `0.5×` + DXVK + `libduo_winetopo.so`)

| Rank | Overhead | Process / Comm | DSO | Symbol / Hot Site |
|---:|---:|---|---|---|
| 1 | `3.22%` | `Loading.Preload` | `[JIT] tid 21784` | `[.] 0x00007ff14b9ebd90` (Unity asset preload/decompress) |
| 2 | `3.22%` | `swapper` | `[kernel.kallsyms]` | `[k] cpuidle_enter_state` |
| 3 | `2.55%` | `swapper` | `[kernel.kallsyms]` | `[k] finish_task_switch.isra.0` |
| 4 | `0.81%` | `FINAL FANTASY V` | `[vdso]` | `[.] __kernel_clock_gettime` |
| 5 | `0.67%` | `FINAL FANTASY V` | `ntdll.dll` | `[.] 0x00000000000e7e7c` (ARM64EC thunk / lock path) |
| 6 | `0.53%` | `FINAL FANTASY V` | `ntdll.dll` | `[.] 0x00000000000e7e78` |
| 7 | `0.40%` | `FINAL FANTASY V` | `[kernel.kallsyms]` | `[k] _raw_spin_unlock_irqrestore` |
| 8 | `0.34%` | `FINAL FANTASY V` | `ntdll.so` | `[.] NtQueryPerformanceCounter` |
| 9 | `0.33%` | `Background Job.` | `libarm64ecfex.dll` | `[.] 0x000000000001b0b8` (FEX ARM64EC JIT dispatcher) |
| 10 | `0.33%` | `FINAL FANTASY V` | `[JIT] tid 21784` | `[.] 0x00007ff14bc14428` |
| 11 | `0.31%` | `swapper` | `[kernel.kallsyms]` | `[k] handle_softirqs` |
| 12 | `0.31%` | `Background Job.` | `libarm64ecfex.dll` | `[.] 0x000000000001b09c` |
| 13 | `0.30%` | `Background Job.` | `[JIT] tid 21784` | `[.] 0x00007ff14bf32930` |
| 14 | `0.25%` | `Loading.Preload` | `[JIT] tid 21784` | `[.] 0x00007ff14bda2bc0` |
| 15 | `0.25%` | `swapper` | `[kernel.kallsyms]` | `[k] sched_balance_update_blocked_averages` |
| 16 | `0.24%` | `FINAL FANTASY V` | `[kernel.kallsyms]` | `[k] finish_task_switch.isra.0` |
| 17 | `0.24%` | `FINAL FANTASY V` | `ntdll.dll` | `[.] 0x00000000000e7e74` |
| 18 | `0.21%` | `FINAL FANTASY V` | `libc.so.6` | `[.] cfree` |
| 19 | `0.20%` | `FINAL FANTASY V` | `ntdll.dll` | `[.] 0x00000000000d940c` |
| 20 | `0.18%` | `gpu-worker` | `[kernel.kallsyms]` | `[k] _raw_spin_unlock_irqrestore` |

- **Top Mesa Turnip (`libvulkan_freedreno.so`, `1.15%` DSO total):** `tu_reset_cmd_buffer` (`0.03%`), `queue_submit` (`0.03%`), `vk_dynamic_graphics_state_copy` (`0.03%`), `tu_emit_input_attachments<(chip)6>` (`0.03%`), `tu_cs_reset` (`0.03%`), `tu_update_descriptor_sets<(chip)6>` (`0.02%`), `msm_device_check_status` (`0.02%`), `tu_CmdBindPipeline` (`0.02%`), `tu6_init_static_regs<(chip)6>` (`0.02%`), `tu_cmd_render<(chip)6>` (`0.02%`), `u_trace_fini` (`0.02%`), `tu_barrier` (`0.02%`).
- **Top Active Threads (Crucial for Lever #2 A53 Offload!):** `FINAL FANTASY V` (`43.35%`), `Loading.Preload` (`21.34%`), `kwin_wayland` (`6.24%`), `Background Job.` (`4.07%`), `data-loop.0` (`2.00%`), `dxvk-cs` (`1.65%`), `dxvk-submit` (`1.61%`), `wineserver` (`1.61%`), `winedevice.exe` (`1.38%`), `Loading.AsyncRe` (`0.90%`), `Job.Worker 0/1/2` (`2.51%`), `dxvk-queue` (`0.64%`), `SeadUpdate` (`0.61%`).

### 4.4 Native ARM64 Emulators (`PPSSPP` `flower` & `Play!` PS2 `cube.elf`)

| Rank | `PPSSPP` Top-20 (`comm` / `dso` / `symbol`) | `Play!` PS2 Top-20 (`comm` / `dso` / `symbol`) |
|---:|---|---|
| 1 | `8.60%` `swapper` `[k] cpuidle_enter_state` | `7.65%` `swapper` `[k] cpuidle_enter_state` |
| 2 | `4.18%` `swapper` `[k] finish_task_switch.isra.0` | `3.75%` `swapper` `[k] finish_task_switch.isra.0` |
| 3 | `1.47%` `swapper` `[k] handle_softirqs` | `1.24%` `swapper` `[k] handle_softirqs` |
| 4 | `1.33%` `data-loop.0` `libspa-audioconvert.so` `0x4e3b0` | **`0.92%` `Play` `libvulkan_freedreno.so` `tu_cmd_render_tiles<(chip)6>`** |
| 5 | `0.94%` `swapper` `[k] sched_balance_update_blocked_averages` | `0.84%` `swapper` `[k] sched_balance_update_blocked_averages` |
| 6 | `0.73%` `data-loop.0` `libspa-audioconvert.so` `0x4e3b8` | `0.68%` `data-loop.0` `[k] _raw_spin_unlock_irqrestore` |
| 7 | `0.70%` `data-loop.0` `libspa-audioconvert.so` `0x4e390` | `0.51%` `Play` `libc.so.6` `pthread_mutex_lock` |
| 8 | `0.61%` `data-loop.0` `[k] _raw_spin_unlock_irqrestore` | `0.49%` `ALSoftP0` `libspa-audioconvert.so` `0x4e3b4` |
| 9 | `0.47%` `data-loop.0` `libspa-filter-graph.so` `0x12adc` | `0.49%` `kwin_wayland` `[k] _raw_spin_unlock_irqrestore` |
| 10 | `0.46%` `data-loop.0` `libspa-filter-graph.so` `0x12ac8` | `0.46%` `swapper` `[k] _raw_spin_unlock_irqrestore` |
| 11 | `0.42%` `SDLAudioP2` `[k] rt_mutex_slowlock_block` | `0.45%` `gpu-worker` `[k] _raw_spin_unlock_irqrestore` |
| 12 | `0.40%` `data-loop.0` `[k] _raw_spin_unlock_irq` | `0.42%` `kwin_wayland` `libc.so.6` `cfree` |
| 13 | `0.39%` `swapper` `[k] _raw_spin_unlock_irqrestore` | `0.42%` `data-loop.0` `lsp-plugins-lv2.so` `0x382234` |
| 14 | `0.37%` `PPSSPPSDL` `[k] finish_task_switch.isra.0` | `0.35%` `data-loop.0` `libspa-filter-graph.so` `0x12ac8` |
| 15 | `0.35%` `PPSSPPSDL` `[k] el0_svc` | `0.33%` `data-loop.0` `[k] _raw_spin_unlock_irq` |
| 16 | `0.34%` `PulseMainloop` `[k] finish_task_switch.isra.0` | `0.31%` `swapper` `[k] update_sd_lb_stats` |
| 17 | `0.34%` `EmuThread` `[JIT] tid 22144` `0xffffb7a20070` | `0.24%` `data-loop.0` `libspa-filter-graph.so` `0x12adc` |
| 18 | `0.29%` `data-loop.0` `lsp-plugins-lv2.so` `0x382234` | `0.22%` `kwin_wayland` `libQt6Core.so` `QObject::eventFilter` |
| 19 | `0.29%` `kwin_wayland` `[k] _raw_spin_unlock_irqrestore` | `0.22%` `data-loop.0` `lsp-plugins-lv2.so` `0x2e1120` |
| 20 | `0.28%` `EmuThread` `[JIT] tid 22144` `0xffffb7a20098` | **`0.20%` `Play` `libvulkan_freedreno.so` `tu_cs_emit_pkt7`** |

- **Top Mesa Turnip (`libvulkan_freedreno.so`) in Emulators:** `tu_cmd_render_tiles<(chip)6>` (`0.92%` Play!, `0.21%` PPSSPP), `tu_cs_emit_pkt7` (`0.20%`), `vk_dynamic_graphics_state_copy` (`0.13%`/`0.10%`), `tu6_emit_bin_size<(chip)6>` (`0.11%`), `tu6_draw_common<(chip)6>` (`0.10%`/`0.10%`), `tu_CmdBindPipeline` (`0.10%`/`0.06%`), `use_hw_binning` (`0.09%`), `tu_calc_bin_visibility` (`0.08%`), `tu_update_descriptor_sets<(chip)6>` (`0.08%`), `tu_emit_draw_state<(chip)6>` (`0.07%`).

---

## 5. Novel SM6125-Specific PMU-Guided Optimization Variants Evaluated

| Variant | Hypothesis & Mechanism | Target Owner | Evidence / Verdict |
|---|---|---|---|
| **P1-A: Turnip Hot-Path ThinLTO + PGO (`tu_cmd_render_tiles<6>`, `tu_update_descriptor_sets<6>`, `tu6_draw_common<6>`, `vk_dynamic_graphics_state_copy`)** | `4.4–4.6%` L1i miss rate and `3.5–5.6%` branch miss rate on Turnip hot draw/tiling paths stem from cold/hot code interleaving across `tu_cmd_buffer.cc` and `tu_descriptor_set.cc`. | `@mesa-wine-arm64ec` | **RECOMMENDED & HANDED OFF** — top 12 exact symbols delivered to `@mesa-wine-arm64ec` for PGO/ThinLTO training. |
| **P1-B: Native ARM64EC DXVK (`d3d11.dll`/`dxgi.dll`) + Wine Unix LTO (`ntdll.so`/`win32u.so`)** | Wine + DXVK + FEX dispatcher consume `18.3%` of GT1 (`11.47%` Wine + `1.68%` `d3d11.dll` + `5.19%` `libarm64ecfex.dll`) and `15.9%` of FF6; native ARM64EC DXVK bypasses FEX translation and cuts L1i/iTLB pressure on every D3D11 call. | `@mesa-wine-arm64ec` | **RECOMMENDED & HANDED OFF** — `NtUserPeekMessage`, `NtQueryPerformanceCounter`, `NtYieldExecution`, and `__wine_syscall_dispatcher` identified as top Wine Unix targets. |
| **P1-C: Lean A73 Kernel (`PREEMPT_LAZY` + Clang ThinLTO + `-mtune=cortex-a73` + debug strip)** | Kernel accounts for `11.4–25.4%` active cycles across gaming workloads (`__schedule`, `el0_svc`, `_raw_spin_unlock_irqrestore`, `__arch_copy_to_user`, `__pi_memset_generic`, `__pi_dcache_clean_poc_nosync`, `__flush_tlb_range`, `msm_ioctl_gem_submit`). | `@lean-a73-kernel` | **RECOMMENDED & HANDED OFF** — top 15 active kernel symbols delivered to `@lean-a73-kernel`. |
| **P1-D: PMU-Guided Asymmetric A53 Offload (`libduo_winetopo.so`) + `Balanced` `2016 MHz` Reclaim (`duo-fan`)** | PMU thread snapshots expose non-barrier background threads (`3DMarkI:disk$0`, `3DMark:traceq0`, `dxvk-shader*`, Unity `Loading.Preload` / `Background Job.` / `Loading.AsyncRe`) competing on A73 `4-7` while A53 `0-3` sit idle; meanwhile A73 `4-7` run `11 °C` below the `74 °C` cliff in `Balanced`. | `@pmu-flame-and-bal2016` (Levers #5 & #2) | **DIRECTLY IMPLEMENTED & A/B-TESTED** in Levers #5 and #2. |
