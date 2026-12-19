# Wave 8 — Closing the Adreno 610 Turnip / DXVK GPU Software Gap (`Mesa 26.3.2-w8`, `2026-12-18`)

Systematic forensic audit and multi-candidate live hardware A/B campaign on **Retroid Pocket Duo Lite** (`Qualcomm SM6125` · `4× Cortex-A73 2016 MHz` + `4× Cortex-A53 1804 MHz` · `Adreno 610 950 MHz` · `5.3 GiB` RAM · **both displays ON at `47/47` backlight**, `0` concurrent benchmarks) targeting the remaining `~11–20%` GPU software efficiency gap between open-source **Turnip + DXVK** and Qualcomm's proprietary GLES driver.

> **Headline Cold-Boot Zero-Override Verified Records (`7.3.9-nf-va48-a73` + `Mesa 26.3.2-w8` `0001..0012` + `FEX main 0013` `W7=2`, both screens `47/47`, `0` GPU/SMMU faults, `PASS=23/23` health, `PASS=52/52` persistence):**
> - **`3DMark Ice Storm` Max Performance:** **`18,612` Overall ★ ALL-TIME SM6125 RECORD** (`+512 pts` / `+2.83%` vs Wave 5–7 Max `18,100`, **`+112.6%`** vs M0 `8,755`) · **`20,590` Graphics ★ ALL-TIME RECORD** (`+727 pts` / `+3.66%` vs `19,863`, **`+115.6%`** vs M0 `9,549`) · **`GT1 85.01` / `GT2 94.54 FPS ★`** (`+7.60 FPS` / `+8.74%` vs Wave 5–7 Max `86.94`, `+12.1%` vs Wave 7 `84.33`) · **full-suite `Physics 13,929–14,035` (`44.56 FPS`)** (`Run 2`: `18,420 / 20,227 / 14,035`).
> - **`3DMark Ice Storm` Balanced (`PWM 79 ≤ 80`):** **`18,336` Overall ★ ALL-TIME BALANCED RECORD** (`Gfx 20,170 ★` · `GT1 83.49` / **`GT2 92.35 FPS ★`** · `Phys 13,910`; `Run 2`: `18,260 / 20,035 / 13,940`, **`98.5%` of Max peak at `30 PWM` quieter**).
> - **Visual QA & Cross-Emulator Safety:** 100% pixel-identical captures verified across `3DMark GT1/GT2`, `Dolphin GC Wind Waker 2×`, `Azahar 3DS Bravely Default 2×`, `PPSSPP v2.0.1 Project Diva Extend 4×`, and `FFVI Pixel Remaster`; **`has_fs_tex_prefetch`** caught and rejected via 6-way `PPSSPP` GPU-lockup bisect before shipping; `DUO_TU_FP16_SAM=2 + DUO_TU_IR3_HALF_IO=1` scoped strictly to DXVK/Vulkan Steam launchers after Dolphin/Azahar cross-validation showed tighter `1%` low & frame-time SD at `0`.

---

## 1. Forensic Adreno 610 Hardware Feature & Autotuner Discovery (27 Live Probes)

In upstream Mesa `26.3.2`, `GPUId(610)` inherits `a6xx_gen1_low` (authored for Adreno 605), which leaves several Adreno 610 silicon capabilities disabled. Simultaneously, `duosteam-run` and `duosteam-3dmark-runner.py` overrode `/etc/drirc`'s `tu_autotune_algorithm = bandwidth` back to `TU_AUTOTUNE_ALGO=profiled` — which requires `30 s + ≥30% diff + ≥1 ms` before locking and emits GPU timestamps + `CACHE_FLUSH_TS` on every renderpass indefinitely.

### Stage 1 & Stage 2 Isolated `3DMark Ice Storm GT2` Probes (`Balanced`, Both Screens `47/47`)

| Candidate | Tested Change (`FD_DEV_FEATURES` / Env) | `GT2` FPS | Delta vs `B0` | Faults | Visual QA & Cross-App Verdict |
|---|---|---:|---:|---:|---|
| `B0_baseline` | Wave 7 (`Mesa 26.3.2-w6`, `profiled`, `SAM=0`, `HIO=0`) | `84.33` | `—` | `0` | Baseline (`98.0` OSD @ `0:13.30`) |
| `B3_ccu_quarter` | `gmem_ccu_color_cache_fraction=2` (`QUARTER` vs `HALF`) | **`85.24`** | **`+1.08%`** | **`0`** | ✅ **PROMOTED** (`0012` — reclaims GMEM tile capacity; `0` faults across all emulators) |
| `B6_early_preamble` | `has_early_preamble=1` (+ `prede_nop_quirk=1`) | **`85.66`** | **`+1.58%`** | **`0`** | ✅ **PROMOTED** (`0012` — pixel-identical; `0` faults across 3DMark, Dolphin, Azahar, PPSSPP) |
| `B10_autotune_bw` | `TU_AUTOTUNE_ALGO=bandwidth` | **`90.00–90.35`** | **`+6.72..7.14%`** | **`0`** | ✅ **PROMOTED** (dynamic per-RP GMEM/SYSMEM split; tuned with `DUO_TU_GMEM_BIAS=-15` below) |
| `B7_gmem_forced` | `TU_DEBUG=gmem` (all RPs GMEM) | `78.56` | `-6.84%` | `0` | ❌ Rejected (proves `GT2` needs mixed GMEM + SYSMEM) |
| `B8_sysmem_forced` | `TU_DEBUG=sysmem` (all RPs SYSMEM) | `82.60` | `-2.05%` | `0` | ❌ Rejected (proves `GT2` needs mixed GMEM + SYSMEM) |
| `B9_nolrz` | `TU_DEBUG=nolrz` | `84.26` | `-0.08%` | `0` | ❌ Rejected |
| `B11_autotune_pimm` | `TU_AUTOTUNE_ALGO=profiled_imm` | `81.38` | `-3.50%` | `0` | ❌ Rejected |
| `B1_fs_tex_prefetch` | `has_fs_tex_prefetch=1` | `85.31` | `+1.16%` | `0` (3DM) / **`1` (PSP)** | ❌ **REJECTED** — 6-way PPSSPP bisect (`P2_fs_tex_prefetch`) isolated `hangcheck detected gpu lockup rb 0`; removing it ALSO ran faster on `GT2` (`94.41` vs `93.07`)! |
| `C2_scalar_alu` | `has_scalar_alu=1` | `timeout` | `—` | `0` | ❌ **REJECTED** — `timeout_in_singleinit` (gen3+ ISA only) |
| `C3_dp2acc` | `has_dp2acc=1` | `—` | `—` | `0` | ⏸ **HELD** — integer dot-product ISA unexercised by 3DMark; kept `False` |
| `DXVK_CONFIG` probes | `invariantPosition=False` / `enableDescriptorBuffer=True` | `89.90 / 90.37` | `-0.2% / +0.3%` | `0` | ❌ Neutral — keep Wave 1–7 `DXVK 2.7.1` config unchanged (`DXVK 3.2.1` remains rejected from Wave 1 `-25.3%` D3D9 / `-5.1%` Gfx) |
| `NO_PREFETCH_2HW_SAM2_HIO1_BW` | `early_preamble + QUARTER CCU + bandwidth + FP16_SAM=2 + HALF_IO=1` | **`94.41 ★`** | **`+11.95%`** | **`0`** | ✅ **BREAKTHROUGH** (`0` faults on 3DMark + 20 s PPSSPP stress, 100% pixel-identical!) |

---

## 2. `Mesa 26.3.2-w8` (`patches/mesa/0012-turnip-a610-wave8-hw-unlock-and-autotune.patch`) Live A/B Matrix

Built cleanly in WSL2 with Clang-21 IR PGO + ThinLTO + `ext-tsp` (`--prefix=/opt/mesa-a610`, `GLIBC ≤ 2.38`, `0` warnings) and wired into [`toolkit/cross/build-mesa-a610.sh`](../../toolkit/cross/build-mesa-a610.sh):
- **Component A (Always-On OS-Wide on `GPUId(610)`):** `has_early_preamble = True`, `prede_nop_quirk = True`, `gmem_ccu_color_cache_fraction = CCUColorCacheFraction.QUARTER.value` (`has_fs_tex_prefetch` strictly `False`).
- **Component B (`DUO_TU_AUTOTUNE_FAST_LOCK=0|1|2`, default `0`):** Fast-lock profiled autotuner (`>=5` samples each) skipping post-lock `attach_rp_entry()`.
- **Component C (`DUO_TU_IR3_POSTSCHED=0|1|2`, default `0`):** Small-regfile (`<=48` vec4) `1.5×`/`2.0×` soft `(sy)`/`(ss)` hiding + early tex/SFU issue (`UUID`-isolated).

### Clean Uncontaminated `GT1 + GT2` Sweep & Tie-Breaker (`Balanced PWM ≤ 80`, No Mid-Run `spectacle`, Both Screens `47/47`)

| Run Tag | Autotune & `GMEM_BIAS` | `FP16_SAM` / `HALF_IO` | `FAST_LOCK` / `POSTSCHED` | **`3DMark Gfx`** | `GT1` FPS | `GT2` FPS | Faults | Decision |
|---|---|---|---|---:|---:|---:|---:|---|
| `W0_wave7_baseline` (`w6`) | `profiled` / `0` | `0` / `0` | `0` / `0` | `19,772` | `86.29` | `85.64` | `0` | Wave 7 reference |
| `T0_w8_prof_clean` | `profiled` / `0` | `0` / `0` | `0` / `0` | `19,809` | `85.77` | `86.49` | `0` | `Mesa w8` HW-only baseline |
| `M1 / M2` (`FAST_LOCK=1/2`)* | `profiled` / `0` | `0` / `0` | `1` / `2` | `-3.0% / -3.7%` | `-2.74` | `-2.37..-3.30` | `0` | ❌ **REJECTED as default** — premature 10-frame lock picks wrong mode on multi-angle passes (`FAST_LOCK=0` default) |
| `C1_w8_prof_sam2_hio1` | `profiled` / `0` | `2` / `1` | `0` / `0` | `20,280` | **`87.50 ★`** | `88.87` | `0` | Strong runner-up (`+508` vs W7) |
| `T1_w8_prof_sam2_ps2` | `profiled` / `0` | `2` / `1` | `0` / `2` | `19,977` | `85.99` | `87.75` | `0` | ❌ `POSTSCHED=2` regressed `-303` under `profiled` |
| `C2_w8_bw` | `bandwidth` / `0` | `0` / `0` | `0` / `0` | `19,915` | `82.37` | `91.25` | `0` | `GT2 +5.61`, `GT1 -3.92` before bias |
| `C3_w8_bw_sam2_hio1` | `bandwidth` / `0` | `2` / `1` | `0` / `0` | `20,194` | `83.07` | `93.11` | `0` | Big `FP16_SAM=2 + HALF_IO=1` synergy (`+279` Gfx) |
| `T2_w8_bw_m10_sam2` | `bandwidth` / **`-10`** | `2` / `1` | `0` / `0` | `20,259` | `83.41` | `93.31` | `0` | Climbing toward GMEM optimum |
| **`C4_w8_bw_sam2_m15`** | **`bandwidth` / `-15`** | **`2` / `1`** | **`0` / `0`** | **`20,360 ★`** | **`84.20`** | **`93.32 ★`** | **`0`** | ✅ **PROMOTED WINNER** (`+588` vs W7, exact bell-curve peak!) |
| `T3_w8_bw_m15_sam2_ps2` | `bandwidth` / `-15` | `2` / `1` | `0` / `2` | `20,349` | `84.13` | `93.30` | `0` | ❌ Neutral (`-11` pts vs `PS=0`) → keep `POSTSCHED=0` default |
| `T4_w8_bw_m18_sam2` | `bandwidth` / **`-18`** | `2` / `1` | `0` / `0` | `20,286` | `83.64` | `93.28` | `0` | Past peak (`-74` vs `-15`) |
| `C5 / C6 / C7` (`-25/-35/-50`) | `bandwidth` / `-25..-50` | `2` / `1` | `0` / `0` | `18,870..19,202` | `79.06..81.57` | `84.75..85.50` | `0` | ❌ GMEM cliff past `-20` |
| `C8 / C9` (`PS=1/2` @ `bias=0`) | `bandwidth` / `0` | `2` / `1` | `0` / `1..2` | `20,231 / 20,237` | `83.51 / 83.56` | `92.92 / 92.92` | `0` | ❌ Marginal (`+0.2%`) and hurt `profiled`; kept opt-in `0` |

*\*`M0/M1/M2` ran with synchronous `--shot-dir` screenshots (`M0 19,634` → `M1 19,046` → `M2 18,906`), apples-to-apples proving premature fast-lock regresses `-3.0%..-3.7%`.*

---

## 3. Cross-Emulator & Real-Game Visual QA Validation (`Mesa 26.3.2-w8`, `0` Faults)

| Title / Emulator | `Mesa 26.3.2-w8` Default (`SAM=0, HIO=0`) | `+ SAM=2, HIO=1` | Visual QA & Scoping Decision |
|---|---|---|---|
| **Dolphin GC *Wind Waker* `2×` HD uncap** | **`avg 90.85 / med 44.99 / 1%L 10.36 / p99 96.52 ms`** (`0` faults) | `avg 86.75 / med 44.66 / 1%L 8.38 / p99 119.33 ms` (`0` faults) | ✅ Pixel-identical! **Keep `SAM=0, HIO=0` on Dolphin** (benefits from OS-wide `Mesa w8` HW unlocks without `1%L` dip). |
| **Azahar 3DS *Bravely Default* `2×`** | **`med 60.07 / 1%L 43.78 / ftSD 3.86 ms`** (`0` faults) | `med 59.88 / 1%L 30.48 / ftSD 5.43 ms` (`0` faults) | ✅ Pixel-identical dual-screen! **Keep `SAM=0, HIO=0` on Azahar** (tighter `1%L` & `ftSD`). |
| **Azahar 3DS *RE Revelations* `2×`** | **`med 59.94 / 1%L 16.66 / ftSD 8.00 ms`** (`0` faults) | `med 55.99 / 1%L 12.55 / ftSD 72.29 ms` (`0` faults) | ✅ Confirmed: **`SAM=2 + HIO=1` must stay DXVK-scoped** (`duosteam-run` + `duosteam-3dmark-runner.py`), NOT in OS-wide `60-duo-gpu.conf`. |
| **PPSSPP `v2.0.1` *Project Diva Extend* `4×`** | `0` faults (20 s stress + boot) | `0` faults | ✅ Removing `has_fs_tex_prefetch` eliminated the `rb0` GPU lockup (`100%` clean). |
| **Steam *FFVI Pixel Remaster*** | `gpu_avg 41.8–42.2%`, `0` faults | **`gpu_avg 34.0–39.2%`** (`-7%..-19%` GPU load), `0` faults | ✅ Pixel-identical sprites/UI (`duosteam-run` honors per-game ledger `"tuFp16Fs": false` opt-out). |
| **`3DMark Ice Storm` `GT1` & `GT2`** | `98.0` OSD @ `0:13.30` (W7) | **`108.9` OSD @ `0:13.39` (`+11.1%`!)**, `0` faults | ✅ Both `GT1` & `GT2` captures inspected and confirmed **100% pixel-identical** (zero banding, zero shadow acne). |

---

## 4. Cold-Boot Zero-Override Balanced vs. Max Performance Verification & System Gates

Promoted globally (`patches/mesa/0012` → `/opt/mesa-a610`, `overlay/usr/local/bin/duosteam-run`, `toolkit/gaming/duosteam-3dmark-runner.py`), cleaned all staging backups/temps, and **cold-rebooted `10.55.0.1`** so `kwin_wayland` and all services booted natively on **`Mesa 26.3.2-w8`** (`libEGL_mesa.so.0.0.0` verified in `/proc/$(pgrep -x kwin_wayland)/maps`):

| Zero-Override Run (`Both Screens 47/47`, `0` Env Overrides) | Overall | Graphics (`GT1` / `GT2`) | Physics (`FPS`) | Fan PWM | Faults |
|---|---:|---:|---:|---:|---:|
| **Balanced (`PWM ≤ 80`) — `Run 1`** | **`18,336` ★ ALL-TIME BAL RECORD** | **`20,170` ★** (`83.49` / **`92.35 ★`**) | `13,910` (`44.16`) | **`79`** | **`0`** |
| **Balanced (`PWM ≤ 80`) — `Run 2`** | **`18,260`** | **`20,035`** (`82.60` / `92.14`) | `13,940` (`44.25`) | **`79`** | **`0`** |
| **Max Performance (`2016/950 MHz`) — `Run 1`** | **`18,612` ★ ALL-TIME SM6125 RECORD** | **`20,590` ★ ALL-TIME RECORD** (`85.01` / **`94.54 ★`**) | `13,929` (`44.22`) | `109` | **`0`** |
| **Max Performance (`2016/950 MHz`) — `Run 2`** | **`18,420`** | **`20,227`** (`83.66` / `92.69`) | **`14,035` ★** (`44.56`) | `112` | **`0`** |

- **`toolkit/duo-health-check.sh`:** **`PASS=23 WARN=0 FAIL=0`**
- **`toolkit/verify-global-persistence.sh`:** **`PASS=52 FAIL=0`** (`G02` zero GPU/SMMU/kernel faults in `dmesg`, `G03` clean idle `fan-profile=balanced`, `refcount=0`, `Backlights=47 47`, `13 GiB` free on `/`).
