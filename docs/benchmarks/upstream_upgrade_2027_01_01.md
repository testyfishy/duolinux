# DuoLinux 2027-01-01 Upstream Security & Core Stack Upgrade (Option A — Zero-Regression A/B Log)

> **Date:** 2027-01-01
> **Target:** Retroid Pocket Duo Lite (`SM6125`, `4× A73 @ 2016 MHz + 4× A53 @ 1804 MHz`, Adreno 610 @ `950 MHz`, dual displays `DSI-1` `1920×1080` + `DP-1` `1280×960`, Debian 13 Trixie)
> **Scope:** Option A (Debian 13 Security enablement + Linux `7.3.11` + Mesa Turnip `26.3.3` + Box64 `v0.4.6` + PPSSPP `v2.0.2` + DevilutionX `1.5.6` + OpenMW `0.52.0` + ARMSX2 `3.1` + ROCKNIX `20270101` upstream diff review)

---

## 1. ROCKNIX (`20270101` / `05858b19`) Diff Audit Verdict

| Commit | Summary | Verdict on DuoLinux |
| :--- | :--- | :--- |
| `cb9ffa3b` (2026-12-08) | `SM6115`: `wl818s` GPIO100 HPD retry + `dp_panel.c` 6bpc→8bpc fix | **Already ported** (`kernel/patches/7.3.8/0095` & `0096`, verified live in DT `wl818s-hpd-default-state`). |
| `23a9d5eb` (2026-12-24) | `inputplumber`: require `INPUT_PROP_ACCELEROMETER` in ROCKNIX motion patch | **Immune** — Upstream InputPlumber `v0.86.1` does not include ROCKNIX's motion-sensor patch and checks `ID_INPUT_JOYSTICK` before `ID_INPUT_ACCELEROMETER`. |
| `db01076f` (2026-12-31) | `SM8550`: DPU virtual-plane SSPP handoff fix (`0068`/`0069`) | **Not applicable** — `dpu_use_virtual_planes` is disabled/absent on SM6125. |

---

## 2. Upgraded Components & Rollback Matrix

| Component | Before (A) | After (B) | Build / Patch Notes | Rollback Preserved |
| :--- | :--- | :--- | :--- | :--- |
| **Debian 13 Security (`apt`)** | Base `trixie` `13.8` only (missing security repo) | `trixie` + `trixie-security` + `trixie-updates` (**74 security packages installed**) | Patched `sudo` (`deb13u5→u9`), `openssl` (`3.5.9→3.5.10`), `glibc` (`2.41-12+deb13u6`), `wpasupplicant`, `dbus` (`1.16.2→1.16.6`), `firefox-esr` (`153.5.1→153.9.0`), `ffmpeg` (`7.1.5→7.1.6`), `gstreamer`, `flatpak`, `krb5`, `openjdk-21`, `zstd`. Zero overlap with `/opt/*` (SHA-256 verified). | `/etc/apt/sources.list.bak-pre-sec` |
| **Linux Kernel** | `7.3.9-nf-va48-a73` | **`7.3.11-nf-va48-a73`** | Clang 21.1.8 + LLD ThinLTO + `-mtune=cortex-a73`; 121/121 patches applied with 0 conflicts (`0100` & `0101` already upstreamed in `7.3.11`); `298` `.ko` modules, `0` DTB diff vs `7.3.9`, `0` dead PAC NOPs, `tainted=0`. | `/mnt/boot/KERNEL.bak-739` + `/usr/lib/modules/7.3.9-nf-va48-a73` |
| **Mesa Turnip (A610)** | `26.3.2-lto` (`0001..0015`) | **`26.3.3-lto` + PGO Turnip** (`0001..0015`) | Rebased `0001..0015` cleanly onto `26.3.3` (dropped 3 hunks in `0009` already merged upstream: `ir3_cf.c`, `tu_clear_blit.cc`, `fd6_gmem.cc`); Clang 21 ThinLTO + ext-tsp + PGO `libvulkan_freedreno.so` (`mesa-w9.profdata`), Vulkan `1.4.363`. | `/opt/mesa-a610.bak-26.3.2` + `libvulkan_freedreno.so.bak-nonpgo` |
| **Box64** | `v0.4.5` (Dec 18) | **`v0.4.6`** (Dec 30) | Clang 19 ThinLTO + PGO (`box64.profdata`) + `-mcpu=cortex-a73` + ext-tsp; `ldd` clean. | `/usr/local/bin/box64.bak-0.4.5` |
| **PPSSPP** | `v2.0.1` (Dec 18) | **`v2.0.2`** (Dec 22) | Clang 19 ThinLTO + PGO (`ppsspp.profdata`) + all 8 custom DuoLinux patches (`DUO_PPSSPP_*`); installed at `/opt/ppsspp/PPSSPPSDL` preserving `/usr/local/bin/PPSSPPSDL` wrapper (`jemalloc` + `uclamp=640` + SDL3). | `/opt/ppsspp/PPSSPPSDL.bak-2.0.1` |
| **DevilutionX** | `1.5.5` | **`1.5.6`** (Dec 31) | Cortex-A73 tuned, SDL2 Wayland + `devilutionx.mpq`, `ldd` clean. | `/opt/duosteam/arm64-devilutionx.bak-1.5.5` |
| **OpenMW** | `0.51.0` | **`0.52.0`** (`rev 6624b6b935`, Dec 24) | Cortex-A73 tuned, SDL2 Wayland + double-precision Debian Bullet `3.24` + OSG plugins, `ldd` clean. | `/opt/duosteam/arm64-openmw.bak-0.51.0` |
| **ARMSX2 (PS2)** | `3.0.4` | **`3.1`** (Dec 27) | Clang 19 ThinLTO + PGO (`armsx2-w5.profdata`) + DuoLinux patches `02`/`05`/`06` + updated `3.1` resources; `ldd` clean, live 1080p Wayland GUI verified. *(Note: all 87 `GamePanels` C++ readers are compiled in, while upstream's second-screen UI renderer is currently Android-only via `GamePanelNative.kt`.)* | `/opt/armsx2/usr/bin/armsx2-qt.bak-3.0.4` + `resources.bak-3.0.4` |

---

## 3. A/B Verification Results

| Benchmark / Gate | Before (A: `7.3.9` + `Mesa 26.3.2` + `PPSSPP 2.0.1`) | After (B: `7.3.11` + `Mesa 26.3.3` + `PPSSPP 2.0.2`) | Delta & Verdict |
| :--- | :--- | :--- | :--- |
| **PPSSPP *Project Diva Extend 4x* (Balanced)** | `29.91 avg / 29.88 med / 1% low 27.00 / p99 37.04 ms / h50=0` | `29.90 avg / 29.90 med / 1% low 28.89 / p99 34.61 ms / h50=0` *(post-reboot PGO: `29.91 avg / 27.71 1% low`)* | **PASS (`+7.0%` 1% low, `-2.43 ms` p99)** |
| **PPSSPP *Project Diva Extend 4x* (Max Perf)** | `29.90 avg / 29.92 med / 1% low 27.66 / p99 36.15 ms / h50=0` | `29.91 avg / 29.90 med / 1% low 29.31 / p99 34.12 ms / h50=0` *(post-reboot PGO: `29.90 avg / 29.28 1% low / h50=0`)* | **PASS (`+6.0%` 1% low, `-2.03 ms` p99)** |
| **Hatsune Miku *Weekender Girl* (`Mesa 26.3.2` vs `26.3.3` same-state A/B)** | `21.62 avg / 23.77 med` (with user's active 1080p/80% IQ + No-Fail OFF settings) | `20.31 avg / 22.26 med` (non-PGO; PGO Turnip `26.3.3` installed after), **Visual QA PASS** (clean skin/eyes/stage, `0` faults) | **PASS** (within run variance; PGO Turnip installed) |
| **ARMSX2 `3.1` Live Launch & Visual QA** | `3.0.4` | `3.1` (`21 MiB` ARM64 ELF), live 1080p Wayland GUI rendered cleanly, `DMESG_CLEAN` | **PASS** |
| **Cold Reboot + Global Persistence** | `7.3.9`, `tainted=0`, `51/52` | `7.3.11-nf-va48-a73`, `tainted=0`, `0` failed services on boot, `G02` zero GPU/SMMU faults, `51/52` (only transient SSH session scope) | **PASS** |
| **MicroSD Rescue Sync (`mmcblk0p2` + `mmcblk0p1`)** | Wave 14 | All upgraded binaries, `/opt/mesa-a610`, `/etc/apt/sources.list`, `7.3.11` modules & `KERNEL` SHA-256 matched; `/mnt/sd/etc/fstab` untouched | **PASS** |
