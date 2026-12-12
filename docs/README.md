# DuoLinux Documentation Index

Structured index of engineering docs, benchmarks, bring-up records, and kernel notes for **Retroid Pocket Duo Lite** (`SM6125`, Lean `K1` kernel **`7.2.11-nf-va48-a73-p3`**, Clang IR PGO **`Mesa 26.3.2` `0001..0009`**, `Wine 11.16 Hangover` + `FEX-2612.1` `0001..0009` + `Box64 main` + `DXVK 2.7.1` `0001..0006` + `libduo_sched.so` v2.4).

- [**v0.2.0 Installation Guide**](INSTALL.md) · [**v0.2.0 Release Notes**](releases/v0.2.0.md) ([v0.1.0](releases/v0.1.0.md)) · [**Verified Game Compatibility Matrix**](GAME_COMPATIBILITY.md) · [**Community Game Submissions & Log Portal**](community/README.md) · [**DuoStack Architecture & App Guides**](../duostack/README.md) · [**Changelog**](../CHANGELOG.md)

---

## Benchmarks & Quantitative Verification (`docs/benchmarks/`)

Independent hardware benchmarks, matched **Balanced vs. Max Performance** scorecards, paired A/B comparisons, and qualitative validation reports:

- [**Master Benchmark Index**](benchmarks/README.md) — Complete summary table covering Unified Official `Steam.exe` DRM, Phases A–C, 9-Console Emulators, Unity/DRAM/CPU Labs, and Bring-Up Goals 1–13
- [**Verified Game Compatibility Matrix**](GAME_COMPATIBILITY.md) ([`game_compatibility_dataset.csv`](benchmarks/game_compatibility_dataset.csv) · [`.json`](benchmarks/game_compatibility_dataset.json)) — 59 hardware-tested titles / 72 runs (`38` Locked · `2` Near-Locked · `11` Playable · `12` Partial · `9` Unplayable · `27` matched Balanced vs. Max pairs) across Steam, Recompiled Ports, and 9 consoles
- [**Community Game Submissions & Log Portal (`docs/community/`)**](community/README.md) ([`submit-game.html`](community/submit-game.html) · [GitHub Form](https://github.com/testyfishy/duolinux/issues/new?template=game_report.yml) · [`duo-game-report`](../overlay/usr/local/bin/duo-game-report)) — Offline Midnight Slate game report builder, client-side & on-device privacy log scrubber, and automated issue triage feeding future global optimization passes
- [**Upstream OSS Wave 1 Integration & Live A/B Verification Matrix**](benchmarks/upstream_oss_wave1_integration_matrix.md) — 18-project upstream ecosystem audit & live hardware A/B promoting Lean `K1` Kernel **`7.2.11-nf-va48-a73-p3`** (`125` patches `0001..0125`, merged `phase2b+p3` DTB, DPU idle **`120.40 → 0.00 IRQ/s`**, Venus `460 MHz` **`75 → 135 fps` `+80%`**, BWMONv4 `3` **`+12.0%`** DRAM burst BW, DP-1 `8 bpc`/`gpio100` HPD, `tsens0 uplow`), **`Mesa 26.3.2` `m23`** (`0001..0009`, `preload=16`), **`FEX-2612.1`** (`0001..0009`, `duobench` **`672.23 ms`**), **`Box64 main`** (`f79fa61cee71`, `+5.0%` `wowbox64`), **`ARMSX2 3.0.3`** (`+23.5%` avg / `+37.8%` med on *Dirge of Cerberus* `1×` → promoted 🟡 Playable **`40.33`**!), **`PPSSPP v2.0`** (`-14.8%` GPU), and **`libduo_sched.so` v2.4**, while honestly holding `DXVK v3.2.1` (keeping `2.7.1`, documenting `0008` `storageBuffer8BitAccess` breakthrough) & `InputPlumber v0.86.0` (keeping `v0.85.0`)
- [**Phoenix Wright (`787480`) Pass 2 UBWC Typeless Narrowing & Global DXVK `0005`/`0006` / `libduo_sched.so` v2.3 Matrix**](benchmarks/phoenix_wright_pass2_ubwc_typeless_matrix.md) — 25 single-variable A/B runs + D3D11 RT X-ray; global DXVK `2.7.1` `0005` (always-on lazy UBWC-safe typeless narrowing **`+38.4%` standalone** + opt-in `DUO_DXVK_SDR_RT=rgba8` **`+20.9%`**), DXVK `0006` (`DUO_DXGI_MAX_HEIGHT` XWayland fullscreen fallback), `libduo_sched.so` v2.3 (scoped Core-4 main-thread anti-collision + extended A53 offload), and `duosteam-run` Unicode `user.reg` fix: promotes ***Phoenix Wright: Ace Attorney Trilogy*** from 🔴 Partial (`29.99/30.46`) → **🟢 Locked `59.64 avg / 59.94 med` Bal (`PWM 22`, uncapped `61.17–63.26`) / `59.64 avg / 60.08 med` Max (`PWM 39`)** at full `1080p` (`5/5` `.bind` ALL 🟢 Locked!), boosts installed ***FFVI Pixel Remaster*** Narshe Standing **`+11.2%` (`51.77`)** / Walking **`+8.0%` (`44.06`)**, and sets a new **`3DMark Ice Storm` Max Perf `17,780`** record (`Physics 13,437`, `0` faults)
- [**Tales of Symphonia (`372360`) VMProtect & Global DXVK `0004` XWayland D3D9 Scaling / Core-4 Anti-Collision Matrix**](benchmarks/tales_of_symphonia_vmprotect_and_d3d9_scale_matrix.md) — Global VMProtect `.dsstext` auto-routing upgrade (`box64-safe` → `hangover-fex` `x87RP=1`/`TSO=0`/`mtrack`, `-56.8%` unpack `60.73 → 26.1–26.7 s`), DXVK `2.7.1` patch `0004` (`DUO_D3D9_MAX_HEIGHT` XWayland full-bleed `vkCmdBlitImage`), Turnip `nolrz,sysmem` + D3D9 fast flags, and Core-4 anti-collision (`wineserver@6`, `dxvk-cs@5`, `dxvk-submit@7`, `FAudio/CRI/dinput@0-3` in `libduo_sched.so` v2.2): promotes ***Tales of Symphonia*** from 🔴 Partial (`14.81`) → **🟡 Playable (`21.66` Bal / `24.02` Max World Map; 🟢 Locked `29.72–30.10` Bal / `29.99–30.03` Max Iselia Village; `17.78` Bal / `18.92 med` Max 3D Battle; `5/5` cold boots, `0` faults)** with untouched `TOS.exe`
- [**Sonic Adventure 2 (`213610`) `0x008635A8` RE & Global `FEX_X87REDUCEDPRECISION` / First-Run Config Seeding Matrix**](benchmarks/sonic_adventure_2_re_and_x87_optimization_matrix.md) — Live memory-decrypted `.text` root cause of missing-`Keyboard.cfg` uninitialized-heap DIK fault (`0x008635A8` / `0x004055d0`), 17-candidate A/B lab (`5` crash + `12` City Escape 3D perf), global `fexX87ReducedPrecision` (`FEX_X87REDUCEDPRECISION=1`, **`+249% / 3.49×`** ARM64 FP64 NEON speedup), deduplicated `DXVK_CONFIG` merger (`d3d9.maxFrameLatency=3`, `d3d9.maxFrameRate=60`), and declarative non-destructive `firstRunConfigs`: promotes ***Sonic Adventure 2*** from ⚫ Unplayable (`0.00`) → **🟢 Locked `59.85` Bal / `59.81` Max (`+276.7% / 3.77×`, `5/5` `.bind` = `100%` unlocked!, `5/5` cold boots, `0` faults)** with untouched `sonic2app.exe`
- [**Mega Man Legacy Collection (`363440`) & Global Turnip `0008` / DXVK `0001`–`0003` Optimization Matrix**](benchmarks/megaman_lc_and_global_turnip_dxvk_matrix.md) — Mesa `26.3.1` Turnip patch `0008` (`tu_bo_unmap` after initial `MSM_BO_CACHED` sync fixing 32-bit `VK_EXT_map_memory_placed`), DXVK `2.7.1` patches `0001`–`0003` (`util_env.cpp` 260-char `DXVK_CONFIG` truncation fix, native non-coherent `MSM_BO_CACHED` staging textures `48×` faster readbacks, bit-exact mirror elision), UBWC OPTIMAL + FIFO VSync: promotes ***Mega Man Legacy Collection*** from 🔴 Partial (`11.28–15.12`) → **🟢 Locked `60.15` Bal / `59.95` Max (`+433% / 5.33×`, `5/5` cold boots, `0` faults)** with untouched `.bind` `Proteus.exe`
- [**FINAL FANTASY VII (2013) (`39140`) & Global Launcher / Audio / DXVK Optimization Matrix**](benchmarks/ff7_real_gameplay_optimization_matrix.md) — 17 single-variable A/B runs (`P1`–`P4`) + 5 global fixes (FIFO VSync opt-in `d3d9.presentInterval=1`, `PeInspector` required-launcher detection, KWin `[duosteam-launcher-top]` un-tiling, `duosteam-real-ctl` cold-boot `ConnectCache` recovery, `libduo_sched.so` `wine_dsound` A53 offload): promotes ***FINAL FANTASY VII (2013)*** to **🟢 100% Locked** across Sector 1 3D Field (**`30.37` Bal / `30.38` Max**), Menu (**`59.73/59.92`**, **`-18.7 °C`**), Battle (**`14.85/14.86`**), and FMV (**`14.99/15.00`**)
- [**Phoenix Wright (`787480`) & Global Unity Mono / `--steam-mode real` Optimization Matrix**](benchmarks/phoenix_wright_and_real_steam_optimization_matrix.md) — 5 global fixes (`+3.07 GB` CEF reclaim, BIG A73 `wineserver`, Unity worker A53 offload, `CrGpuMain` pause, global `d3d11.relaxedBarriers=True` w/ native MSAA ON, PE32 EVMD v3 + `5/5` cold boots, `Bug #0` live `reg add`): *Phoenix Wright* **`+63.5%` Bal / `+82.1%` Max med**, *Mega Man LC* **`+38.5%` Bal / `+62.4%` Max**, **3DMark Ice Storm Bal `17,809` ★**
- [**ToS-Clean Unified Official `Steam.exe` Runtime & Multi-Class DRM Matrix**](benchmarks/unified_steam_real_drm_matrix.md) — Single-sign-in DPAPI token bridge, Wine+NTSync Chromium fix, S3-B v2 A53 containment, global auto-DRM/CPU routing, and 7-title `.bind` + VMProtect + Denuvo hardware re-test (6/7 unlocked, `5/5` `.bind` = `100%`, + Denuvo ARM64 online activation verified)
- [**Phase C: Global Steam/DXVK UMA, Opt-In FP16 RCAS & `libduo_sched.so` v2**](benchmarks/phase_c_global_steam_runtime_matrix.md) — `dxvk.maxChunkSize=32`, `d3d9.maxFrameLatency=1`, FF IX `540p` QSEED3, NFSU2 `+61.2%` grid, RetroArch & Tier-1 unification
- [**Phase B: Multi-Emulator FP16, Hardware QSEED3 & Coherent UMA**](benchmarks/phase_b_emulators_fp16_qseed3_matrix.md) — 41 live A/B runs across PS2 `ARMSX2`, 3DS `Azahar`, PSP `PPSSPP`, and PS Vita `Vita3K`
- [**Phase A: Modern GPU FP16, Hardware QSEED3+RCAS & Unified Scheduler**](benchmarks/phase_a_modern_gpu_uma_reconstruction_matrix.md) — Mesa `0007` guarded FP16 FS, Dolphin `04` FP16 TEV + QSEED3+RCAS, `libduo_sched.so`, and `P1-C` IRQ A53 isolation
- [**Unity Mono ARMv8.0 Non-LSE2 `SIGBUS` Elimination (`FEX 0005..0008`)**](benchmarks/unity_mono_sigbus_optimization_matrix.md) — Eliminating `LDAXR*` `SIGBUS` & `CallRetStack` `mprotect` storms + PE32 EVMD
- [**9-Console Real-Gameplay Emulator Matrix**](benchmarks/emulator_9console_optimization_matrix.md) ([`emulator_9console_bench.json`](benchmarks/emulator_9console_bench.json)) — Real active gameplay across SNES, GBA, NDS, PS1, PSP, 3DS, GameCube, Wii, and PS2 (`35` bugs fixed, `0` xruns)
- [**Deep PS2 (`ARMSX2 3.0.1` & `Play!`) Matrix**](benchmarks/ps2_optimization_matrix.md) · [**GameCube & Wii Dolphin Matrix**](benchmarks/gamecube_dolphin_optimization_matrix.md) · [**Deep PS1 PLL & Heavy Retro Stress Matrix**](benchmarks/ps1_and_retro_stress_matrix.md)
- [**SM6125 LPDDR4X-1804 DRAM BW & Wine ARM64X CRT Matrix**](benchmarks/sm6125_dram_bw_optimization_matrix.md) — Exact `1804.8 MHz` BIMC DTB (`12.14` Bal / `12.33` Max GB/s `DC ZVA`), bank-colored harness, Wine NEON/`DC ZVA` CRT (`+85.3%` `4 KB`)
- [**SM6125 Frontier Hunt Matrix**](benchmarks/sm6125_frontier_hunt_matrix.md) · [**Unity Single-Core & FEX-2612 (`0002`+`0003`) Matrix**](benchmarks/unity_singlecore_optimization_matrix.md) · [**Hardware PMU Flame Report**](benchmarks/pmu_flame_report.md)
- [**6-Stage SM6125 CPU Architecture Lab (`M0 → M9`)**](CPU_ARCHITECTURE_OPTIMIZATION_LAB.md) — `211×` syscalls (`136.5 ns`), `78×` page faults, `47×` IPC, Lean `K1` kernel (`2.625 s` boot)
- [**Mesa Adreno 610 Stack (`/opt/mesa-a610`: Goal 5 `25.0.7` → Phase A–C `26.3.1` `0001..0007`)**](benchmarks/MESA-A610.md) — Measured `60.51` FP32 / `115.47` FP16 GFLOPS (`vkpeak`), `0007` FP16 FS, 3DMark `17,268` Bal / `17,526` Max
- [**Audio & Built-in DMIC (Goals 1 & 3)**](benchmarks/AUDIO-AND-DMIC.md) · [**5 GHz Wi-Fi (Goal 2)**](benchmarks/WIFI-5GHZ.md) · [**Dual-Display Sync & DPU Cursor (Goals 4 & 8a)**](benchmarks/DISPLAY-SYNC-AND-DPU.md) · [**Interconnect & Venus `AR50` Video (Goals 6 & 7)**](benchmarks/INTERCONNECT-AND-VENUS.md)
- [**System Responsiveness (Goal 9)**](benchmarks/SYSTEM-RESPONSIVENESS.md) · [**Hardware & Plasma 6 Polish (Goal 10)**](benchmarks/HARDWARE-AND-PLASMA-POLISH.md) · [**C++20 Stack Rewrite (Goal 11)**](benchmarks/CPP-DAEMONS-AND-EFFICIENCY.md) · [**Controller & 1080p Soak**](benchmarks/CONTROLLER-AND-STREAMING-SOAK.md)
- [**Final-Pass Quality Audit (Goal 12)**](benchmarks/FINAL-QUALITY-AUDIT.md) · [**Idle Efficiency & Silent Fan Curve (Goal 13)**](benchmarks/IDLE-EFFICIENCY-AND-THERMALS.md) · [**`7.3.5-nf` Audio Diff Analysis**](benchmarks/KERNEL-7.3.5-AUDIO-ANALYSIS.md)

---

## Status, Hardware & Architecture

- [**Performance & Resource Use (Master Scorecard)**](PERFORMANCE.md) — Matched `fd48507` **Balanced (`PWM ≤ 80`) vs. Max Performance** Master Scorecard (`3DMark 17,268 / 17,526`), thermal/acoustic calibration, global OS defaults, and progression charts
- [**Global Performance Lab & 44-Idea Experiment Manifesto**](GLOBAL_PERFORMANCE_LAB.md) — OS-wide propagation matrix, 44 concrete global optimization ideas, and chronological A/B decision ledger (current production `fd48507`: `3DMark 17,268` Bal / `17,526` Max, `Gfx 19,324–19,392`)
- [**3-Tier Gaming Architecture Philosophy**](ARCHITECTURE_PHILOSOPHY.md) — Flagship manifesto on DuoLinux's 3-tier umbrella gaming strategy: **16 live-verified Tier 1 native ARM64 engine families** (`0%` x86 translation), hardened Tier 2 `Wine 11.16 Hangover + FEX-2612 0001..0008 + DXVK 2.7.1 ICF/UMA + Mesa 26.3.1 0001..0007` stack, and Tier 3 declarative ledger
- [**Port Status & Open Roadmap**](STATE.md) — Current `7.2.11-nf-va48-a73-p3` subsystem ledger (`2026-12-12`), `52/52` persistence + `23/23` health status, and open items
- [**Engineering Milestones (Upcoming & Archived)**](MILESTONES.md) — Future target roadmap (ROCKNIX `7.3.x`/`7.4` kernel rebase) and completed engineering milestones
- [**Help Wanted**](HELP-WANTED.md) — Remaining upstream/kernel work (AW88166 upstreaming, `7.3.5-nf` audio diff, experimental N64/Arcade tuning)
- [**Hardware Map**](HARDWARE.md) — Pinout, I2C/SPI buses, `DSI-1`/`DP-1` panels, regulators, soundwire, speakers/DMIC, and storage layout
- [**CPU, GPU, Interconnect & Video**](CPU-GPU.md) — `cpufreq-hw`, Adreno 610 `FD610`, `/opt/mesa-a610` `Mesa 26.3.1` `0001..0007`, `qnoc-sm6125`, and Venus `AR50`

---

## Subsystem & Feature Guides

- [**Kernel Port (`7.2.11-nf-va48-a73-p3` / `7.3.5-nf`)**](KERNEL.md) — Lean `K1` Clang ThinLTO build, 125-patch series `0001..0125`, merged `phase2b+p3` DTB, boot-critical gates, install & rollback
- [**Community Kernel & Mesa Library Notes**](COMMUNITY-LIBRARY.md) — Upstream/ROCKNIX delta reference
- [**Speakers & Q6DSP / AW88166 RE**](SPEAKERS-NEXT.md) — Deep register, ACF, ACDB, and `q6asm` POPP bring-up record (resolved via `0080` + `0x8001` + native PipeWire C biquads)
- [**Built-in Microphone (DMIC)**](MICROPHONE.md) — `lpass-tx-macro` VA clock fix (`0081`/`0091`), WirePlumber `S16LE`, UCM `TX_DEC0=120`, and sweeps
- [**Wireless Setup & 5 GHz Band Tuning**](WIRELESS.md) — ADB/Wi-Fi deploy, WCN3990 roaming analysis, and `duo-wifi-band`
- [**Tailscale (TUN Mode)**](TAILSCALE.md) — Netfilter requirements, `duo-clock-restore.service`, and MagicDNS
- [**Suspend & Lid Sleep**](SUSPEND.md) — PowerDevil vs `duo-lid`, `s2idle`/deep sleep verification
- [**Plasma 6 Desktop & Input**](PLASMA.md) — User systemd desktop session, native C++20 `duo-kbd` Wayland OSK + offline `whisper.cpp` voice dictation, dual-screen layout
- [**Daily Use & InputPlumber**](DAILY.md) — KDE Plasma 6 Wayland, DuoStack, controller profiles, mouse mode, fan profiles, OSK workflows
- [**Gaming (Local Steam, Emulation, Ports & Streaming)**](GAMING.md) — DuoSteam, DuoRetroid, Recompiled Ports, and optional Moonlight/Sunshine streaming

---

## Building & Storage

- [**Image Build Guide**](BUILD.md) — `mmdebstrap` rootfs, `boot.img`, GPT image creation, cross-builds
- [**Boot Architecture & openABL**](BOOT.md) — Boot chain and kernel/DTB layout on `mmcblk1p88`
- [**First Bring-Up Notes**](BRINGUP.md) — Initial hardware bring-up record
- [**eMMC Rootfs Migration**](EMMC.md) — Dual-boot Linux eMMC layout alongside Android userdata
- [**Historical Bring-Up Fixes**](FIXES.md) — Early bring-up fixes log

---

## Upstream, Outreach & Archive

- [**Upstream Status**](UPSTREAM.md) — Mainline patch alignment notes
- [**Vendor Outreach**](OUTREACH.md) — Retroid inquiry record
- [**Archive**](archive/) — Historical point-in-time docs:
  - [`STATUS.md`](archive/STATUS.md) (2026-10-30 initial ledger)
  - [`FORUM-POST.md`](archive/FORUM-POST.md) (early Level1Techs draft)
  - [`bug-keyboard-color.md`](archive/bug-keyboard-color.md) (KDE Bug #528087 Charger LED write-up)
