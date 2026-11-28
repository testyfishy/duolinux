# Community & Upstream Reference Library (SM6125 / Duo Lite)

This page catalogs open-source projects, upstream kernel patches, and community findings relevant to the **Retroid Pocket Duo Lite (Qualcomm SM6125 / QCS6125)** so we can reuse proven fixes instead of reinventing them.

> **Privacy & scope note:** Only public upstream repositories, mailing list threads, and technical measurements are listed here. Device-specific credentials, IPs, and keys stay out of the repository.

---

## Problem Triage Matrix

| Open Problem / Goal | Relevant Upstream & Community Work | Current Status / Next Experiment |
|---|---|---|
| **Tailscale setup / friction** | Debian `tailscaled` TUN mode (`FLAGS=""` with `7.2.11-nf` netfilter) + `tailscale set --operator=duo` | **Solved on eMMC:** fixed colliding static IPv4 on `wlan0` -> DHCP, hardened `duo-clock` `/var/lib/duo/lastclock` validation, authenticated Tailscale in full TUN mode |
| **Volume slider inert (`snd_ctl_elem_info` rc 134)** | `alsa-lib` `src/control/control.c:427` (`-c 0` UCM mixer lookup aborts while `-D hw:0` & kernel `ELEM_INFO` ioctl succeed across all 1,230 controls); UCM `Speaker` lacked `PlaybackMixerElem`; WirePlumber `soft-mixer` | **Solved in userspace:** PipeWire virtual sink + WirePlumber `api.alsa.soft-mixer = true` (`51-duo-soft-volume.conf`) scales output cleanly (`0.25` vs `1.00` = `-35.1 dB` cubic attenuation) |
| **Speakers quieter than Android** | Upstream `sound/soc/codecs/aw88166.c`; Android `persist` has no `aw_cali`; PipeWire `libpipewire-module-filter-chain` with LV2 `http://lsp-plug.in/plugins/lv2/limiter_stereo` | **Workaround working:** prior `speaker-loudness-chain.sh` failed because it used `label = limiter_stereo` instead of `plugin = "<URI>"`. With `plugin = "http://lsp-plug.in/plugins/lv2/limiter_stereo"` (`g_in=3.162`, `th=0.944`), speaker output gains `+9.5 dB` RMS with zero clipping |
| **Microphone silent (no PDM clock)** | Linaro `qrb4210-rb2` (`sm6115`/`sm4250`) audio capture series (`lpass-va-macro`, `lpass_tlmm` DMIC pinctrl); mainline `lpass-va-macro.c` (`va_dmic_clk_enable` / `VA_TOP_CSR_DMIC_CFG`); Qualcomm `audio-kernel` (`bolero_dmic_clk_enable` / `bolero-clk-rsc-mngr`) | Test adding `qcom,dmic-sample-rate` DT property on `va_macro` (`dmesg` warns it is missing) and compare Qualcomm `audio-kernel` `bolero_dmic_clk_enable` against mainline `lpass-tx-macro.c` / `lpass-va-macro.c` |
| **Venus hardware video (`venus_gdsc` off)** | Model on mainline `sc7180.dtsi` / `sc7180_res` (`VPU_VERSION_AR50`, `venus-5.4/venus.mbn`), `videocc-qcs615.c` / downstream `videocc-trinket.c`, plus `gcc-sm6125.c` video clocks (`GCC_VIDEO_AXI0_CLK`, `GCC_VIDEO_THROTTLE_CORE_CLK`, `GCC_VIDEO_AHB_CLK`) | Verify `iommus` SIDs and `pil_video_mem` from stock Android DTB, fix branch clocks (`VIDEO_CC_VENUS_CTL_CORE_CLK`, not the RCG) + GCC votes, never repeat `AR50_LITE` + `venus-6.0/venus.mbn` |
| **Kernel currency & Adreno 610 / DTS fixes** | `ROCKNIX/distribution` `projects/ROCKNIX/devices/SM6115` (`960ac412` bumped SM6115 to **7.3.5**) + Mesa A610 reg table (`90cd581e`) | Stage `7.3.5-nf` build + `check-boot-critical` + DTB diff using `0a8f78df` two-cell DTS fix (`0081-icc-rpm` already in `0071`); check Debian Mesa A610 separately |

---

## 1. ROCKNIX (`ROCKNIX/distribution` & `ROCKNIX/abl`)

- **Repository:** <https://github.com/ROCKNIX/distribution> (`projects/ROCKNIX/devices/SM6115`), bootloader <https://github.com/ROCKNIX/abl>
- **What our repo uses:** Snapshot `20261029` (kernel **7.2.0**, 79 patches), rebased in [`kernel/patches/7.2.11/`](../kernel/patches/7.2.11/README.md) onto Linux **7.2.11-nf** with netfilter enabled.
- **What changed upstream in ROCKNIX after `20261029` (verified against `ROCKNIX/distribution` `next`):**
  - **Kernel bump to 7.3.5** (`960ac412` *linux: bump SM6115 to 7.3.5*, `58e59be3` *sm6115: fix linux build*, `c42601ea` *linux: kernel config*). Adds generic `projects/ROCKNIX/packages/linux/patches/7.3/` (`0010-msm-resource-cleanup.patch`, `0013-drm-msm-dpu-fix-inline-rotation.patch`, `9998`, `9999`), drops the stray `.rej` from DPU patches, and updates `SM6115/linux/linux.aarch64.conf` (`QCOM_PAS=y`, `CRYPTO_DEV_QCE` dropped).
  - **Duo Lite 7.3 DTS fix (`0a8f78df`):** *sm6115: duo lite: use two-cell addresses for the 7.3 `sm6125.dtsi`* — converts 30 `reg`/`ranges` properties in `sm6125-retroid-pocket-duo-lite.dts` to two-cell 64-bit addresses (`0x0 <addr> ...`).
  - **Adreno 610 GPU / ICC fixes (`90cd581e`):** *sm6115: dumped regs for a610 and fix increased bw requests* — adds `0081-interconnect-qcom-icc-rpm-skip-unchanged-bandwidth-requests.patch` (already present in our `7.2.11` series as `0071`) plus userspace Mesa patch `packages/graphics/mesa/patches/SM6115/0001-freedreno-a610-registers-from-the-stock-blob.patch` (`prim_alloc_threshold = 0x3`, `highest_bank_bit = 14`, Android 14 context init regs). Note that ROCKNIX Mesa also moved through `26.1.5` -> `26.2.0` (`80f04213b`).
  - **Patch series delta (79 patches in our `7.2.11` series -> 76 patches in ROCKNIX `next`):**
    - Three patches from our `7.2.11` set were absorbed/dropped in 7.3:
      - `0007` (`rk-0007`: `gcc-sm6115.c` `gcc_vcodec0_gdsc` `HW_CTRL_TRIGGER`)
      - `0014` (`rk-0015`: `sm6115.dtsi` Venus video-codec node)
      - `0035` (`rk-0041`: `q6afe.c` clk vote response type mismatch)
    - Note: ROCKNIX's `0080-ASoC-lpass-macro-soundwire-qcom-let-audio-path-power-down.patch` and `0081-interconnect-qcom-icc-rpm-skip-unchanged-bandwidth-requests.patch` correspond to `0070` and `0071` in `7.2.11`.
  - **7.3.5 rebase checklist:**
    1. Use ROCKNIX `SM6115/patches/linux` (76 patches, no `.rej`), `SM6115/linux/dts/qcom/sm6125-retroid-pocket-duo-lite.dts` (`0a8f78df`), and evaluate `packages/linux/patches/7.3/{0010,0013}` against our DPU patches.
    2. Re-apply our AW88166 inverted-volume patch (`toolkit/kernel/fix-aw88166-volume-v3.sh`) and keep `AR50_LITE` / `venus.mbn` out of the kernel/DTB.
    3. Diff ROCKNIX `7.3.5` `linux.aarch64.conf` + our `-nf` flags (`build-nf-7.2.11.sh`) against running `/proc/config.gz` (`check-boot-critical.sh` -> zero downgraded `=y` symbols).
    4. Diff `dtc -I dtb -O dts` of the built `7.3.5` DTB against `.dtb.audio` before touching eMMC.
  - **Other SM6115 device work:** `003cda5c` (*inputplumber: sm6115 mangmi air x - make back button esc key*).

---

## 2. `sm61x5-mainline` & postmarketOS

- **Repository:** <https://codeberg.org/sm61x5-mainline/linux> (`barni2000/7.3-develop` at `cdcfb1386`, 2026-10-28, 21 commits above `Linux 7.3`; Matrix: `#sm6125-mainline:matrix.org`)
- **postmarketOS:** `linux-postmarketos-qcom-sm6125` in `pmaports` (targets SM6125 phones/tablets such as Xiaomi Mi A3 `laurel_sprout` and Redmi Note 8T `ginkgo`).
- **Relevant commits on `barni2000/7.3-develop` above `v7.3`:**
  - `610866326`: *remoteproc: qcom_q6v5_pas: Add minidump_id for SM6115*
  - `7310014d5`: *soc: qcom: pd-mapper: Add support for SM6125*
  - `a072bc448` / `ad94c39ec`: *FROMLIST ath10k* WCN3990 passive 5 GHz scan & skip quiet mode to prevent firmware crash
  - `c59db8d56` / `cee0ec590`: *cpufreq: qcom-cpufreq-hw: Add cpufreq scaling for SM6125* (`sm6125.dtsi` + driver)
  - `601d757cb` / `9e27bd08d` / `ca7bb03ba` / `cd375bcd4` / `4aea9a52b`: *arm64: dts: qcom: sm6125* cx regs, GPU clock controller & node, `dispcc-sm6125` non-parking ops, MDSS SMMU compatible
  - `0f79a6d15`: *arm64: dts: qcom: sm6125-xiaomi-laurel-sprout: Correct reserved memory regions* (preventing freezes from colliding reserved memory)
- **Important reality check:** Both audio (codec/DMIC) and hardware video (Venus/`videocc`) are still listed as incomplete/WIP in `sm61x5-mainline` as well, so any working SM6125 `videocc` or DMIC fix we prove will benefit the wider SM6125 community too.

---

## 3. RetroidPocket Official GitHub Organization

- **Repositories (<https://github.com/RetroidPocket>):**
  - `RetroidPocket/linux` (branch `retroidpocket/v7.3`)
  - `RetroidPocket/alsa-ucm-conf` (branch `retroidpocket/v1.2.16`)
  - `RetroidPocket/audioreach-topology` (branch `retroidpocket/v1.0.5`)
  - `RetroidPocket/Retroid_Dual_Screen_Add-on_Support`
- **Important distinction:** Retroid's Linux repos target **QCS8550 / SM8550** ("Eliza" / RP6 / Nova / flagship Duo), **not** the SM6125 Duo Lite. They use AudioReach (`q6apm` / SPF) whereas SM6125/SM6115 bengal firmware uses the older Q6DSP (`q6asm`/`q6afe`) topology.
- **How it still helps:** Good reference for Retroid's UCM2 conventions, dual-screen quirks, and `RetroidPocket/linux` DTS structure if we compare how Retroid configures WCD/DMIC or panel bindings on newer hardware.

---

## 4. Upstream Linux Kernel, Linaro & Qualcomm Sources Mapped to Open Bugs

### A. Inert Volume Slider (`snd_ctl_elem_info` abort in `alsa-lib`)
- **Symptom on Duo Lite:** `amixer -c 0 cget numid=2` aborts in `control.c:427: snd_ctl_elem_info` (`rc 134`), while `alsactl` works.
- **Root cause verified on hardware:** Raw `SNDRV_CTL_IOCTL_ELEM_LIST` + `SNDRV_CTL_IOCTL_ELEM_INFO` across all `1,230` controls on `/dev/snd/controlC0` succeeded with **0 kernel errors** (`total_bad=0`), and `amixer -D hw:0 cget numid=2` also works cleanly (`SPK_L Fade Step`). The crash is a userspace `alsa-lib` CTL / UCM lookup issue with `-c 0`, compounded by UCM `HiFi-RetroidPocketDuoLite.conf` (`SectionDevice."Speaker"`) having `PlaybackMixer "default:${CardId}"` without a `PlaybackMixerElem` (because `SPK_L` and `SPK_R` are separate mono controls).
- **Working fix:** WirePlumber `api.alsa.soft-mixer = true` (`51-duo-soft-volume.conf`) plus a PipeWire `filter-chain` virtual sink (`90-duo-loudness.conf`) provides clean, working software volume control across `0–100%`.

### B. Speaker Loudness (`aw88166` & PipeWire `filter-chain`)
- **Upstream `aw88166` (`sound/soc/codecs/aw88166.c` / `aw883xx`):**
  - Mainline added *device-specific firmware* support for `aw88166` in early 2026 (`broonie/sound.git`), plus refactored helper APIs (`snd_kcontrol_chip()`).
  - Read-only inspection of the Android `persist` partition (`/dev/mmcblk1p9`) confirmed **no `aw_cali` files** live there (only Qualcomm RFS/WLAN/sensor calibration).
- **PipeWire `filter-chain` LV2 fix:**
  - `toolkit/apps/speaker-loudness-chain.sh` failed earlier (`attempt to map invalid URI`) because it specified `label = limiter_stereo` instead of `plugin = "http://lsp-plug.in/plugins/lv2/limiter_stereo"`.
  - Both `libspa-filter-graph-plugin-lv2.so`, `liblilv-0-0`, and `lsp-plugins-lv2` are installed; using the full URI with `g_in = 3.162` (`+10 dB`) and `th = 0.944` (`-0.5 dB` ceiling) loads cleanly with zero PipeWire errors and yields `+9.5 dB` RMS output gain without clipping.

### C. Microphone DMIC Clock (`lpass-va-macro` / `lpass-tx-macro` / `qrb4210-rb2`)
- **Linaro RB2 / SM6115 audio series:** Alexey Klimov's `qrb4210-rb2: add wsa audio playback and capture support` series demonstrates mainline DMIC capture on SM6115/SM4250 via `lpass-va-macro` and `lpass_tlmm` pinctrl.
- **Mainline vs Qualcomm `audio-kernel`:**
  - Mainline `sound/soc/codecs/lpass-va-macro.c` and `lpass-tx-macro.c` parse the DT property **`qcom,dmic-sample-rate`** (`600000`, `2400000`, or `4800000` Hz), and live `dmesg` logs `va_macro a4a0000.codec: qcom,dmic-sample-rate dt entry missing`.
  - Mainline `lpass-va-macro.c` implements `va_dmic_clk_enable()` (`VA_TOP_CSR_DMIC_CFG` + `DMIC0..3_CTL` at `0x3084..0x3090`).
  - Vendor Android (`bolero_cdc_dlkm.ko`) uses `bolero_dmic_clk_enable()` and `bolero-clk-rsc-mngr` (`compatible = "qcom,bolero-clk-rsc-mngr"`) from Qualcomm's open-source `audio-kernel` (`vendor/qcom/opensource/audio-kernel/legacy/asoc/...`). Next step: add `qcom,dmic-sample-rate` on `va_macro` / inspect `bolero_dmic_clk_enable` callers in `audio-kernel` to see what mux or clock-gate sequence `lpass-tx-macro` / `lpass-va-macro` misses.

### D. Venus Hardware Video (`videocc-sm6125` & `gcc-sm6125`)
- **Upstream & community findings:**
  - Model SM6125 Venus on mainline `sc7180.dtsi` / `sc7180_res` (`VPU_VERSION_AR50`, `qcom/venus-5.4/venus.mbn`), **never** `VPU_VERSION_AR50_LITE` + `venus-6.0/venus.mbn` (wedges the bus).
  - Our local `7.2.11` patch `0014` (`rk-0015`) only adds Venus to `sm6115.dtsi` (where GDSCs/clocks live in GCC), not `sm6125.dtsi` (where `venus_gdsc`/`vcodec0_gdsc` live in `videocc` and bus clocks like `GCC_VIDEO_AXI0_CLK`, `GCC_VIDEO_THROTTLE_CORE_CLK`, `GCC_VIDEO_AHB_CLK`, `GCC_VIDEO_XO_CLK` live in `drivers/clk/qcom/gcc-sm6125.c`).
  - **Key DT pitfalls to check on next attempt:**
    1. `core` clock must be the `videocc` **branch** gate (`VIDEO_CC_VENUS_CTL_CORE_CLK`), not the RCG `video_cc_venus_clk_src` (which explains `video_cc_venus_clk_src` reading 19.2 MHz and never enabling).
    2. `iommus` SIDs (`0x860/0x880` from bengal) and `pil_video_mem` reserved memory must come from the stock Android Duo Lite DTB, and `GCC_VIDEO_AXI0_CLK` + `GCC_VIDEO_THROTTLE_CORE_CLK` must be voted on before `qcom_scm_pas_auth_and_reset`.

---

## 5. Handheld Userspace Ecosystem

- **InputPlumber (<https://github.com/ShadowBlip/InputPlumber>):** Our repo carries a custom 3-patch fork (`out/inputplumber-fork/` for axis-to-wheel, source idle backoff, and keyboard `needs_poll`) built against `v0.82.0`. Upstream `v0.85.0` (`0f4b199`, 2026-11-20) adds `bf05d53` (removes dangling `GOTO="inputplumber_hide_{name}_late"` from generated `-early.rules` and scopes hidraw hide rules with `KERNELS`), `fb59bbd` (monitors input devices via udev instead of inotify), `1f63552` (restores node ownership on unhide), `22e64dd`, `8ceeeea`, and `3ccecf3`. Our fork patches map cleanly onto `v0.85.0` (`0003-needs-poll.patch` already embeds `0001`'s `mouse.rs` hunks, while `0001`'s `capability_map.rs` + `value.rs` and `0002`'s `source/mod.rs` apply cleanly).
- **On-screen keyboard:** Stock `wvkbd` (`jjsullivan5196/wvkbd`) relies on `zwp_virtual_keyboard_v1`, which KWin 6.3 does not support — hence our `uinput` + `--output` fork (`out/wvkbd-0.15/`). Upstream KDE introduced `plasma-keyboard` for newer Plasma releases (relevant when Debian `forky` / Plasma 6.6+ arrives in 2027).
