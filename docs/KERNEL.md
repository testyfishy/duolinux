# Kernel

## Current Production: Lean `K1` `7.3.11-nf-va48-a73` (`2027-01-01`, `v0.4.0` / `v0.5.0`)

Production DuoLinux runs the custom-compiled Lean `K1` kernel **`7.3.11-nf-va48-a73`** — cleanly rebased onto stable **`linux-7.3.11`** (`toolkit/kernel/build-a73-kernel.sh --lean-c3`) with **Clang `21.1.8` ThinLTO**, **`VA_BITS=48`**, `NR_CPUS=8`, `NUMA=n`, `KVM=n`, zero stack canaries (`CONFIG_STACKPROTECTOR=n`), `0` dead `paciasp` NOPs, built-in `CONFIG_QCOM_PD_MAPPER=y` & `CONFIG_QCOM_FASTRPC=y`, and **`121` patches** (`0100`/`0101` from the `7.3.8`/`7.3.9` series already upstreamed in `7.3.11`, `0` DTB diff vs `7.3.9`, `298` merged-`/usr` `.ko` modules, `tainted=0`):

| Item | Production Value (`7.3.11-nf-va48-a73`, `2027-01-01`) |
|---|---|
| Kernel | **`7.3.11-nf-va48-a73`** (`Clang 21.1.8 ThinLTO`, `KCFLAGS="-mtune=cortex-a73"`, `VA_BITS=48`, `paciasp_count=0`, `QCOM_PD_MAPPER=y`, `QCOM_FASTRPC=y`, `298` merged-`/usr` `.ko` modules, `tainted=0`) |
| Patch series | **`121` clean patches**: full SM6125/Duo Lite display, audio, Venus, interconnect, charger, and ADSP FastRPC IMU stack rebased cleanly onto `7.3.11` (`0100`/`0101` dropped as upstreamed), including unity Q6ASM audio (`0x10c68/0x2000`), DPU `0.00 IRQ/s`, BWMONv4 `zone1_thres_count=3`, `DP-1 8 bpc` + `gpio100` HPD, `tsens0 uplow GIC_SPI 275`, Venus `460 MHz` + V4L2/HFI fixes, and `0123` ADSP FastRPC (`compute-cb@3` `0x43`/`0x44`) |
| Device tree | **`sm6125-retroid-pocket-duo-lite-73-fastrpc.dtb`** — **`603` nodes** (`0` DTB diff vs `7.3.9`, natural CPU order `cpu@0..3, cpu@100..103`, `C51` caches, `C52` 4-OPP bwmon, stock `950 MHz` GPU OPPs, zero phandle renumbering) |
| Verified gates & metrics | **`getpid()` `136.45 ns`** (`211×` vs baseline, [`cpu_post_v050.json`](benchmarks/cpu_post_v050.json)), **`11.3 s` cold boot**, **Q6DSP `0` stalls / `0` xruns**, **live 9-axis `QMI8658`+`QMC6308` IMU**, **`23/23` health & `52/52` persistence PASS** |
| Initrd & rollback | External initrd contains **no modules** (all boot-critical drivers remain `=y`); atomic `.bak-739` / `.bak-738` / `.bak-7211-p3` rollbacks preserved on FAT/rootfs |

See [benchmarks/upstream_upgrade_2027_01_01.md](benchmarks/upstream_upgrade_2027_01_01.md) and [benchmarks/v0.5.0_four_pillars_ab_2027_01_01.md](benchmarks/v0.5.0_four_pillars_ab_2027_01_01.md) for the `7.3.11` verification and `cpu_post_v050.json` results.

---

## Previous 7.3 Milestone: Lean `K1` `7.3.8-nf-va48-a73` (`2026-12-12`, Wave 2/3 OSS Integration)

Production DuoLinux runs the custom-compiled Lean `K1` kernel **`7.3.8-nf-va48-a73`** — cleanly rebased onto stable **`linux-7.3.8`** (`toolkit/kernel/build-a73-kernel.sh --series 7.3.8 --lean-c3`) with **Clang `21.1.8` ThinLTO**, **`VA_BITS=48`**, `NR_CPUS=8`, `NUMA=n`, `KVM=n`, zero stack canaries (`CONFIG_STACKPROTECTOR=n`), `0` dead `paciasp` NOPs, built-in `CONFIG_QCOM_PD_MAPPER=y` & `CONFIG_QCOM_FASTRPC=y`, and **`123` patches** (`0001..0123` under [`kernel/patches/7.3.8/`](../kernel/patches/7.3.8/README.md); `7.2.11-nf-va48-a73-p3` remains archived under [`kernel/patches/7.2.11/`](../kernel/patches/7.2.11/README.md) as an intact fallback):

| Item | Production Value (`Wave 3 7.3.8`, `2026-12-12`) |
|---|---|
| Kernel | **`7.3.8-nf-va48-a73`** (`Clang 21.1.8 ThinLTO`, `KCFLAGS="-mtune=cortex-a73"`, `VA_BITS=48`, `paciasp_count=0`, `QCOM_PD_MAPPER=y`, `QCOM_FASTRPC=y`, `298` merged-`/usr` `.ko` modules) |
| Patch series | **`123` patches (`0001..0123`)**: 8 Wave 1 patches dropped as already upstream in `7.3.8` (including mainline Q6DSP stall fixes **`222d04cf55`** + **`54e89fab72`**), refreshed ROCKNIX 7.3 board/panel/DP/charger/audio patches, Wave 2 upstream integrations (`f29b683543` Q6ASM 24-bit PCM V4/V5, `79b4a2b1af` SM6125 QUSB2 PHY, `7310014d52` built-in `qcom_pd_mapper` SM6125), folded `0083` `sm6125_res` Linux 7.3 Venus fix, **Wave 3 `0123` ADSP FastRPC + `compute-cb@3` (`0x43`/`0x44`) unlocking live 9-axis `QMI8658`+`QMC6308` IMU**, and 100% of Wave 1 DuoLinux wins preserved (`DPU 0.00 IRQ/s`, `BWMONv4 zone1_thres_count=3`, `DP-1 8 bpc` + `gpio100` HPD, `tsens0 uplow GIC_SPI 275`, `Venus 460 MHz` + 7 V4L2/HFI fixes, `qcom_smbx` thresholds) |
| Device tree | **`sm6125-retroid-pocket-duo-lite-73-fastrpc.dtb`** — **`603` nodes** (`600` base + QUSB2 + `fastrpc`/`compute-cb@3`, natural CPU order `cpu@0..3, cpu@100..103`, `C51` caches, `C52` 4-OPP bwmon, stock `950 MHz` GPU OPPs, zero phandle renumbering) |
| Boot time, Q6DSP & IMU proof | **`2.420 s`** kernel boot (`-45 ms` vs `7.2.11 p3`); **Q6DSP 32 s `S24_LE` + 5× stop/drop/restart = `0` stalls / `0` `-EBUSY` / `0` xruns**; **live 9-axis `QMI8658`+`QMC6308` IMU** (`0.00 ctx/s` `hexagonrpcd` idle, `0` SMMU/ADSP faults); `duobench_cpu_x64` **`670.89 ms` Max Perf record (`+3.2%`)**; **`23/23` health & `52/52` persistence PASS** |
| Initrd & rollback | External initrd contains **no modules** (all boot-critical drivers remain `=y`); atomic `.bak-7211-p3` + `.bak-738-preimu` DTBs & `/usr/lib/modules/7.2.11-nf-va48-a73-p3` preserved on FAT/rootfs for 1-command rollback |

See [benchmarks/upstream_oss_wave3_and_batch_a_matrix.md](benchmarks/upstream_oss_wave3_and_batch_a_matrix.md), [benchmarks/upstream_oss_wave2_integration_matrix.md](benchmarks/upstream_oss_wave2_integration_matrix.md) and [benchmarks/upstream_oss_wave1_integration_matrix.md](benchmarks/upstream_oss_wave1_integration_matrix.md) for the full Wave 1–3 live A/B matrices.

---

## Archived Fallback: Lean `K1` `7.2.11-nf-va48-a73-p3` (`2026-12-12`, Wave 1 OSS Integration)

Prior production kernel **`7.2.11-nf-va48-a73-p3`** (`125` patches `0001..0125` under [`kernel/patches/7.2.11/`](../kernel/patches/7.2.11/README.md)) remains preserved in git and on-device (`.bak-7211-p3`) as a verified fallback:

| Item | Production Value (`Wave 1 p3`, `2026-12-12`) |
|---|---|
| Kernel | **`7.2.11-nf-va48-a73-p3`** (`Clang 21.1.8 ThinLTO`, `VA_BITS=48`, `282/282` merged-`/usr` `.ko` parity) |
| Patch series | **`125` patches (`0001..0125`)**: 79 ROCKNIX SM6115 rebase + `0080..0096` DuoLinux platform + **`0097..0125` Wave 1 upstream backports** (DP-1 8 bpc + WL818S `gpio100` HPD, DPU `frame_pending` `120.40 → 0.00 IRQ/s`, BWMONv4 `zone1_thres_count=3` `+12.0%` DRAM burst BW + writable sysfs knob, `drm/msm` prio/devfreq/a6xx PM fixes, Q6DSP/Q6AFE fixes `222d04cf55`+`54e89fab72`, `qcom_smbx` charger fixes, `tsens0 uplow` `GIC_SPI 275`, Venus `460 MHz` turbo OPP `75 → 135 fps` `+80%` + 7 V4L2/HFI fixes) |
| Device tree | Order-preserving merged **`phase2b+p3` DTB** (`dtbs/qcom/sm6125-retroid-pocket-duo-lite-phase2b.dtb`, reproduced bit-for-bit via [`toolkit/kernel/merge-p3-dtb.sh`](../toolkit/kernel/merge-p3-dtb.sh): preserves `C51` Kryo-260 L1/L2 caches, `C52` 4-OPP BWMON, and `950 MHz` stock GPU OPPs while adding WL818S `gpio100` HPD, `tsens0` `uplow` `GIC_SPI 275`, and Venus `460 MHz` turbo OPP) |
| Boot time & cmdline | **`2.625 s`** kernel + userspace boot; `nospectre_v2 ssbd=force-off` + `duolinux-hardened.conf` sysctl tuning |
| Initrd | Unchanged, contains **no modules** — all boot-critical storage/display/clock drivers remain `=y` |
| Rollback images | Kept on FAT (`KERNEL.bak-p2`, `sm6125-retroid-pocket-duo-lite-phase2b.dtb.bak-p2`, `KERNEL.7211nf`, `KERNEL.720nf`, `KERNEL.720`) |

See [benchmarks/upstream_oss_wave1_integration_matrix.md](benchmarks/upstream_oss_wave1_integration_matrix.md), [CPU_ARCHITECTURE_OPTIMIZATION_LAB.md](CPU_ARCHITECTURE_OPTIMIZATION_LAB.md), and [PERFORMANCE.md](PERFORMANCE.md) for the Wave 1 `p3` A/B verification, Lean `K1` build methodology, and `VA_BITS=48` migration.

---

## Historical Base Rebase: `7.2.11-nf` (`79`-Patch Rebase from `7.2.0`)

The sections below document the initial `79`-patch rebase from stock ROCKNIX `7.2.0` onto stable `7.2.11` with netfilter enabled (before patches `0080..0096` and the Lean `K1` `VA_BITS=48` Clang ThinLTO build were layered on top).

| Item | Value |
|---|---|
| Kernel | `7.2.11-nf` (`LOCALVERSION=-nf`) |
| Image on FAT | `KERNEL` = 14,080,370 bytes (gzip `Image.gz`) |
| Module trees | `/lib/modules/7.2.11-nf` (280 modules), plus `7.2.0` and `7.2.0-nf` kept |
| Rollback images | `KERNEL.720nf` (7.2.0-nf), `KERNEL.720` (original ROCKNIX 7.2.0) |
| Initrd | unchanged, contains **no modules** |
| Device tree | unchanged, `dtbs/qcom/sm6125-retroid-pocket-duo-lite.dtb` on FAT |

The initrd carries no modules, so every symbol needed to reach the rootfs must
stay built-in (`=y`). That is the hard gate before any install: any `=y` symbol
that becomes `=m` or unset is a no-boot bug.

## Why the kernel is not from the stable series directly

ROCKNIX's SM6115 patches were generated against 7.2.0. Eight of them fail to
apply to 7.2.11 with `patch -F3`/`git apply`. Plain re-application is not safe,
because a fuzz-applied display patch that lands in the wrong place still
compiles. The port therefore replays the series as commits and lets git do a
3-way merge per patch.

## How the port works

`toolkit/kernel/port-full.sh` then `toolkit/kernel/port-7.2.11.sh`:

1. Vanilla 7.2.0 tarball becomes tag `v7.2`.
2. Each patch (package dir first, then `devices/SM6115/patches/linux`) is applied
   as one commit: `git apply` first, `patch -p1 -F3` as fallback, so the branch
   reproduces the tree that actually built the working kernel.
3. The 7.2.11 tarball is imported as a parentless commit and the branch is
   `git rebase --onto` it. Every patch is then a real 3-way merge; only genuine
   semantic changes conflict.

### The one conflict: 0032 (bq256xx software JEITA)

7.2.11 had added, exactly where the patch inserts its JEITA init:

```c
/* Register after the power supplies so devm runs it first. */
ret = devm_add_action_or_reset(dev, bq256xx_charger_reset, bq);
...
usb_register_notifier(bq->usb2_phy, &bq->usb_nb);
usb_register_notifier(bq->usb3_phy, &bq->usb_nb);
```

Resolution keeps both, and the **order matters**:

```c
ret = devm_add_action_or_reset(dev, bq256xx_charger_reset, bq);   /* stable */
/* JEITA init here, before the notifiers */
INIT_DELAYED_WORK(&bq->jeita_work, bq256xx_jeita_work);
ret = devm_add_action_or_reset(dev, bq256xx_jeita_cleanup, bq);
if (ret) return ret;
/* then the notifiers */
```

Placing the JEITA init *before* `usb_register_notifier()` means a failing
`devm_add_action_or_reset` cannot leave notifiers registered against memory devm
is about to free. It also restores the patch's original position relative to
`bq256xx_irq_handler_thread()`, which does `mod_delayed_work(&bq->jeita_work, 0)`
on a VBUS change.

## Proving the port is faithful

- `verify-port-7.2.11.sh` - range-diff of the two series, and a commutation check
  over the 105 touched files comparing only `+`/`-` lines (context lines differ
  legitimately once the series' own code sits next to stable's hunk).
  Result: 78/79 patches identical, 105/105 files commute, 0 conflict markers.
- `compare-with-built-tree.sh` - the replayed 7.2.0 branch against the tree that
  built the running kernel, sha256 over ~77k source files: **0 differences**.
- `check-boot-critical.sh` - new `.config` vs the live `/proc/config.gz`:
  170 built-in symbols checked, 0 downgraded; 63 display symbols, 0 changed.
- `diff-config-7.2.11.sh` - `7.2.0-nf` -> `7.2.11-nf` adds only three upstream
  options (`ARM64_ERRATUM_3821522`, `ARM64_WORKAROUND_BROKEN_AMU_CONSTCNT`,
  `CC_OPT_INLINE_MEMSET`).

## Installing

`install-7.2.11.sh`, run on the device, modules first:

```
tar -C / -xzf modules-7.2.11-nf.tgz && depmod -a 7.2.11-nf
cp -p KERNEL KERNEL.720nf        # keep the previous working image
cp /tmp/KERNEL-7.2.11-nf KERNEL  # then swap
```

Modules go to their own tree, so the running kernel never sees them; the old
image and every module tree stay on disk. Rollback is
`cp KERNEL.720nf /mnt/boot/KERNEL` from the SD card rescue system.

## Verified after boot

- both panels connected (`DSI-1`, `DP-1`), backlight live
- 3/3 DPMS off/on cycles clean, 2 clean reboots, no new DRM errors
- `nft list ruleset`, `iptables`, `ip rule` all work; 18 netfilter modules
- charger hot-plug: `cc-state-change`, `vbus-change` and `attach-detach` IRQs
  counted on each transition, and charging confirmed under load: status
  `Charging`, +1.7 A, pack voltage rising, 0 errors in the JEITA path
- audio card `RetroidPocketDuoLite` present, 0 sound errors
- modem and adsp remoteprocs `running`
- 0 failed systemd units

## Quirks worth remembering

- **ABL passes the SD card's `APPEND` line** when both FAT partitions are
  labelled `ROCKNIX`, even when it boots the eMMC kernel. Harmless: `duo-init`
  ignores `root=` and resolves `LABEL=LINUXROOT` itself. Do not trust
  `/proc/cmdline` as evidence of which kernel or root is in use; check
  `findmnt -no SOURCE /` and `lsblk`.
- **The board DTB is not built here.** It lives on FAT and is loaded through
  `FDT` in `extlinux.conf`. The kernel swap does not touch it; the check that
  matters is that the new kernel's drivers still match its compatibles
  (`retroidpocket,duolite-hx83112a`, `retroidpocket,wl818s`, `qcom,sm6125-dp`,
  `qcom,sm6125-dpu`).
- **Mounting the FAT partition twice inherits `ro`.** A second mount of one block
  device shares the first mount's superblock; stale `/mnt/f` mounts made
  `/mnt/boot` read-only. Unmount every old mount before writing.
- `a630_sqe.fw` fails to load on every boot on both kernels (DPU writeback
  firmware, unused). Pre-existing, not a regression.
