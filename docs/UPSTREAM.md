# Upstream position

> [!NOTE]
> **Updated `2027-01-02` (`v0.5.0`):** DuoLinux runs Lean `K1` kernel **`7.3.11-nf-va48-a73`** (`121` patches, Debian 13 `trixie-security` enabled), Clang-21 IR PGO **`Mesa 26.3.3-lto`** (`patches/mesa/0001..0015`), **`DXVK 3.2.1`** (`patches/dxvk-3.2.1/0001..0009`), **`Dolphin 2612`** (`patches/dolphin/01-dolphin-2612-duolinux-a610-suite.patch`), **`ARMSX2 3.1`** (`patches/armsx2/07-armsx2-3.1-duo-dp1-gamepanels-shm.patch`), **`FEX-2612.1`** (`patches/fex/0001..0013`), **`Box64 v0.4.6`** PGO, **`PPSSPP v2.0.2`**, **`vkd3d-proton v3.2`** (`patches/vkd3d-proton/0001`), **`FFmpeg-Venus 7.1.6`**, **`InputPlumber v0.86.1`** (`patches/inputplumber/0001..0005`), opt-in **`Wine 12.0-rc3`** (`patches/wine/01..05-*-wine12.patch`), and **`hexagonrpcd`** (`patches/hexagonrpcd/0001`). **11 cleanly separated submission bundles** (`01`–`11`) are staged under [`patches/upstream-ready/`](../patches/upstream-ready/README.md).

What could be contributed, who to, and what not to bother with. Originally written after
the 7.2.11 port; the full series is published in `kernel/patches/7.2.11/`.

## Recommendation

1. **Published, done:** the rebased series lives in this repo so the work is
   reusable against future stable kernels.
2. **Send to ROCKNIX:** the `0032` conflict resolution and a 7.2.11 test report.
   They wrote the series, they carry it across kernel versions, and they have
   other device owners who can test.
3. **Mainline:** optional, slow, and only with the original authors involved.
   Start with the SoC fixes and the board DTS, not the display stack.

## Triage of the series

| Area | Upstreamable | Reality |
|---|---|---|
| sm6125 clk/pinctrl/interconnect fixes, MPM wake controller | **Yes** | Small and self-contained; usually one cycle |
| Board DTS + bindings | **Yes, with work** | `dtbs_check`, a vendor prefix, 1-3 review rounds |
| sm6125 DP controller | Probably | Weeks; must fit the msm DP per-SoC table |
| hx83112a panel variant | Likely | Only if it extends the existing upstream driver instead of copying it |
| bq256xx JEITA / OTG / iindpm | Maybe | The driver is upstream; these go as separate patches |
| cx221x fuel gauge | Maybe | New driver + binding; check for an existing Cellwise driver first |
| ADSP / LPASS audio fixes | Case by case | Real fixes yes, board hacks no |
| wl818s DP→MIPI bridge + MCU backlight | Hard | New binding, vendor prefix, undocumented MCU protocol; months if ever |
| WCN3990/3950 workarounds | Mostly no | Maintainers want a root cause, not a workaround |
| PSCI suspend fallback | No | It is a hack |
| DPU rotator / qseed / smart DMA / VBIF | **Never in this form** | Downstream design; would need a ground-up rewrite |
| rsinput gamepad | Not as-is | Needs to become a proper serdev input driver |

## Why a board DTS alone is not worth much

Without the panel, bridge and DP support, mainline boots a headless board: USB,
storage, maybe Wi-Fi. Nobody runs a handheld like that. The DTS is worth
submitting as part of a series with the SoC fixes, because it then gets built
and checked against every future change to the sm6125 dtsi - which is the churn
that breaks out-of-tree DTS files on every rebase.

## Authorship and sign-off

- Kernel code is GPLv2; redistributing it, including here, is fine.
- `Signed-off-by` (DCO) may only be added by someone entitled to sign that code.
  You cannot sign another person's patch as your own.
- 41 of the 79 source patches carry a `From:`/`Author:` line and keep it. The
  other 38 carry none: authorship is unknown, and they must not be submitted
  upstream without establishing who wrote them.

## How to reach ROCKNIX

There is no GitHub issue tracker: `ROCKNIX/distribution` has issues **disabled**
(`has_issues: false`), no discussions and no wiki. Their bug-report template says
plainly: *"Any issue created without first being discussed on our discord server
will be closed automatically"*, and points at their Discord. The only self-serve
GitHub channel is a pull request, which is not the right shape for a rebase
report.

So the report below has to go to their Discord (or a PR if it is turned into an
actual code change). It has not been sent.

## Draft message to ROCKNIX (not sent)

> Subject: SM6115 series on 7.2.11 - one conflict fix and a test report
>
> I run Debian on the Retroid Pocket Duo Lite and rebuild your
> `devices/SM6115/patches/linux` series onto current stable kernels.
> On 7.2.11, 78 of the 79 patches rebase cleanly through `git am -3`; the only
> real conflict is `0032` (bq256xx software JEITA), because 7.2.11 added
> `devm_add_action_or_reset(bq, bq256xx_charger_reset)` and the usb2/usb3
> `usb_register_notifier()` calls at the exact point where the patch inserts its
> JEITA init.
>
> I kept both, with the JEITA init *before* the notifier registration. Two
> reasons: a failing `devm_add_action_or_reset` then cannot leave notifiers
> registered against memory devm is about to free, and the JEITA init stays
> ahead of `bq256xx_irq_handler_thread()`, which calls
> `mod_delayed_work(&bq->jeita_work, 0)` on a VBUS change.
>
> Verified on the device with 7.2.11: both panels, 3 blank/unblank cycles, lid
> suspend/resume with `suspend_stats` clean, charger attach/detach plus charging
> at ~1.7 A, audio card, both remoteprocs, 0 failed units.
>
> The rebased series is published at <repo>/kernel/patches/7.2.11 with the
> original `From:`/`Date:` headers preserved. Happy to test whatever you carry
> forward.

## Staged upstream-ready patch sets (`patches/upstream-ready/`, 2026-11-29)

Clean, separated submission bundles for DuoLinux's own work (`0080`–`0094` and Mesa `25.0.7` Adreno 610) are staged under [`patches/upstream-ready/`](../patches/upstream-ready/) with DT binding headers split from drivers/DTS, commit messages wrapped `<=75` chars, `checkpatch.pl --no-tree --ignore FILE_PATH_CHANGES,MISSING_SIGN_OFF,FROM_SIGN_OFF_MISMATCH` reporting **`0` errors and `0` warnings** across all `20` upstream kernel patches (plus `4` verified `7.3.5` patches under [`kernel/patches/7.3.5/`](../kernel/patches/7.3.5/)), and `0000-cover-letter.txt` checklists in each directory (`[OWNER-SOB-REQUIRED]` — add your real `From:` / `Signed-off-by:` via `git commit -s` before `git send-email` or opening MRs; nothing has been sent or pushed automatically):

| Bundle | Scope & Source Commits | Target | Submission Readiness |
|---|---|---|---|
| [`01-sm6125-interconnect-venus/`](../patches/upstream-ready/01-sm6125-interconnect-venus/) (`11` patches) | `0084`, `0085`, `0086`, `0087`, `0090`, `0093` split into dt-bindings headers, `sm6125`/`icc-rpm` drivers, `venus` AR50 + buffer fix, `sm6125.dtsi`, and Duo Lite DTS | `linux-arm-msm`, `linux-pm`, `linux-media`, `devicetree` | `0007` (`venc` capture buffer fix) & `0006` (`sm6125_res`) are standalone upstreamable; `0001`–`0005` & `0008`–`0011` need companion DT binding YAML docs + `make dtbs_check` |
| [`02-asoc-aw88166-lpass/`](../patches/upstream-ready/02-asoc-aw88166-lpass/) (`3` patches) | `0089` (`aw88166` stop-check mask `0x480a`), `0080` (`q6asm` POPP gain RFC), `0081` (`lpass-tx-macro` VA-DMIC RFC) + AW88166 volume alignment & `7.3.5` `q6asm-dai` bisect notes | `alsa-devel`, `linux-arm-msm` | **`0001` (`0089`) ready for mainline submission**; `0002`–`0003` marked `[RFC]` (upstream will prefer mixer controls / proper clock consumer links) |
| [`03-power-display-and-board/`](../patches/upstream-ready/03-power-display-and-board/) (`5` patches) | `0088` (`qcom_smbx` charge limits), `0091` (Duo Lite TRNG + VA DMIC rate DT), `0083` (DPU SmartDMA/cursor RFC), `0092` (`pwm_bl` RFC), `0082` (bottom panel clock RFC) | `linux-pm`, `linux-arm-msm`, `dri-devel` | `0001`–`0002` align with mainline interfaces; `0003`–`0005` marked `[RFC]` for board/downstream coordination |
| [`04-mesa-25.0.7-a610/`](../patches/upstream-ready/04-mesa-25.0.7-a610/) (`1` patch) | [`0001-freedreno-a610-registers-25.0.7.patch`](../patches/mesa/0001-freedreno-a610-registers-25.0.7.patch) (`GPUId(610)` `highest_bank_bit=14`, `has_8bpp_ubwc=False`, `a610_raw_magic_regs`) | Mesa / Freedreno MR | Ready after renaming `A7XX_VFD_UNKNOWN_A600` to current mainline `a6xx.xml` naming (`VFD_DBG_ECO_CNTL`) |
| [`05-rocknix-report/`](../patches/upstream-ready/05-rocknix-report/0000-rocknix-7.2.11-report.txt) | Updated `7.2.11` + `0032` + `0080`–`0094` + InputPlumber `v0.85.0` + resolved `7.3.5` audio bisect summary | ROCKNIX Discord / PR | Draft report ready for manual posting |
| [`06-wifi-ath10k-wcn3990/`](../patches/upstream-ready/06-wifi-ath10k-wcn3990/) (`1` patch) | `0094` (`ath10k_thermal_register()` skips `ath10k_hwmon` on `QCA_REV_WCN3990(ar)`) | `ath10k@lists.infradead.org`, `linux-wireless` | Standalone bugfix ready for upstream submission |
| [`07-mesa-26.3.2-a610/`](../patches/upstream-ready/07-mesa-26.3.2-a610/) (`3` patches) | `tu_bo_unmap` cached BO fix (`0008`, 32-bit Wine `<4 GiB` `VK_EXT_map_memory_placed`), A610 CS wave quirk (`0003`), LRZ fast-clear/feedback/dir-tracking (`0006`) | `mesa/mesa` GitLab MR | **`0001` (`tu_bo_unmap`) is a slam-dunk standalone bugfix MR**; `0002`+`0003` silicon-verified on A610 |
| [`08-dxvk-util-env-truncation/`](../patches/upstream-ready/08-dxvk-util-env-truncation/) (`1` patch) | Dynamic `GetEnvironmentVariableW` buffer fixing silent 260-char `DXVK_CONFIG` truncation (`patches/dxvk/0001`) | `doitsujin/dxvk` PR | Pure standalone bugfix — verified still unfixed in upstream `v3.2.1` |
| [`09-vkd3d-proton-non-coherent-writeback/`](../patches/upstream-ready/09-vkd3d-proton-non-coherent-writeback/) (`1` patch) | Non-coherent `HOST_CACHED` `WRITE_BACK`/`READBACK` heaps with explicit invalidate/flush (`8.1–12.3×` faster on Adreno 610 UMA, `0/0/0` mismatches) | `HansKristian-Work/vkd3d-proton` PR | Ready with full live ARM64EC + x32 UMA benchmark data |
| [`10-inputplumber-zero-idle-and-v086-hide-fix/`](../patches/upstream-ready/10-inputplumber-zero-idle-and-v086-hide-fix/) (`5` patches) | `0005` (`v0.86.0` `HIDE_DEVICES_FROM_ROOT=1` + `/sys` devpath fix, `0` errors) + `0001..0004` (`AsyncFd` epoll `0.00 ctx/s` idle + axis-to-wheel) | `ShadowBlip/InputPlumber` PRs | **`0005` ready immediately** as `v0.86.0` regression fix; `0001..0004` as idle-power PR |
| [`11-sm6125-738-venus-fastrpc-and-hexagonrpcd/`](../patches/upstream-ready/11-sm6125-738-venus-fastrpc-and-hexagonrpcd/) (`2` patches) | SM6125 ADSP FastRPC `compute-cb@3` DT node (`0x43`/`0x44`) + `hexagonrpcd` `QMI8658` persist sensor mappings (live 9-axis IMU) + Linux `7.3` Venus note | `linux-msm/hexagonrpc`, ROCKNIX, `linux-arm-msm` | Verified live on `7.3.8` (`QMI8658` + `QMC6308` streaming, `0` SMMU faults) |

## Not doing

- submitting the DPU rotator, the PSCI fallback or the Wi-Fi workarounds
- rewriting rsinput
- submitting patches whose author cannot be established
- keeping the port private
