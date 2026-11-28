# State of the port

One page, current as of the last commit. Everything here was measured on a
Pocket Duo Lite, not inferred. Deep detail is linked per row.

## Resumed & verified (2026-11-26)

- **eMMC bootloop resolved & live kernel (`7.2.11-nf`):** The bootloop on internal eMMC (`mmcblk1p89`) was caused by a leftover Venus test DTB (`92,987 B`) auto-loading `AR50_LITE` `venus-core.ko` at udev coldplug. Restored `.dtb.audio` (`92,127 B`), added `/etc/modprobe.d/blacklist-venus.conf`, and cleared the `vfat` dirty bit on `mmcblk1p88`. After testing `7.3.5-nf`, eMMC was rolled back to `7.2.11-nf` (`0` failed units; microSD rescue card untouched).
- **Networking, clock restore & Tailscale TUN mode working:** Switched `wlan0` from colliding static IPv4 to DHCP (now auto-selecting 5 GHz 80 MHz VHT), added `duo-clock-restore.service` (`/usr/local/bin/duo-clock-restore` restoring `/var/lib/duo/lastclock` before `time-sync.target`/`tailscaled.service` and saving on clean shutdown — verified across reboot), and authenticated Tailscale in full TUN mode (`Online: True`, `Health: []`, `nft: ok`, `iptables: ok`, `--operator=duo`).
- **Systemd & journal hygiene:** Fixed the `multi-user.target` ordering cycle on `duo-padhotkeys.service`, disabled PowerDevil `/dev/i2c-*` DDC probing (`/etc/environment.d/20-duo-powerdevil.conf`), disabled Bluetooth SAP (`/etc/systemd/system/bluetooth.service.d/no-sap.conf`), and masked missing optional `modules-load.d` entries (`inputplumber-hrtimer.conf`, `pkcs8.conf`).
- **Volume sliders work; PipeWire LV2 boost exhausted on mastered music (`0 dBFS` ceiling):** Configured WirePlumber soft-mixer (`51-duo-soft-volume.conf`) and upgraded `90-duo-loudness.conf` to chain `compressor_stereo` (`3.5:1` @ `-18 dB`, `+12 dB` makeup) → `limiter_stereo` (`g_in = 2.0`, `th = 0.944`, `alr = 1.0`). Digital measurement on the PipeWire sink monitor (`ffmpeg -f pulse`) showed `+16.1 dB` RMS gain on a quiet `-24 dBFS` test tone (`-27.0 dBFS` dry → `-10.9 dBFS` wet, peak `0.4025`, `pwplay_rc=0`), but live listening on mastered music confirmed **no audible loudness increase** because real music already hits the `0 dBFS` digital ceiling. Fixing speaker loudness requires **hardware/firmware reverse engineering** below PipeWire (AW88166 boost/DSP/gain registers, `aw88166_acf.bin`, or Q6DSP `PRI_MI2S_RX`/ACDB). Also confirmed Android `persist` (`mmcblk1p9`) holds no `aw_cali` files.
- **WSL2 cross-build host ready (`Ubuntu-26.04`):** Configured `aarch64-linux-gnu-gcc 15.2.0`, Debian trixie arm64 sysroot (`/srv/duo-arm64-sysroot`), and Rust (`cargo 1.100.0` + `aarch64-unknown-linux-gnu`) for local kernel and userspace cross-builds.
- **InputPlumber `v0.85.0` live:** Cross-built `v0.85.0` with all three fork features (axis-to-wheel, source idle backoff, keyboard `needs_poll`, max `GLIBC_2.39`), deployed to `/usr/local/bin/inputplumber` (keeping `inputplumber.bak-0.82`), and verified `ProfilePath` `mouse-left.yaml`, zero `systemd-udevd` early-hide label warnings, and `4.79%` settled idle CPU.
- **Tailscale DNS/routes & Firefox resolver configured:** Enabled `tailscale set --accept-dns=true --accept-routes=true` (`CorpDNS: true`, `RouteAll: true`, `tailscale0` DNS scope active) and created Firefox `user.js` (`network.trr.mode = 5`, `media.av1.enabled = false`) so Tailscale MagicDNS/local hostnames resolve cleanly without DoH or CPU-heavy AV1 decode (verified `YouTube` HTTP `200` after reboot).
- **Kernel `7.3.5-nf` tested on eMMC & held as `.735nf`:** Built and booted `KERNEL-7.3.5-nf` (`14M`, `293` modules, `0` Venus modules, `170/170` boot-critical `=y`, `63/63` display parity, two-cell `0a8f78df` DTB). Non-audio subsystems passed (`0` failed units, dual displays, `FD610`, Wi-Fi, InputPlumber `v0.85.0`), but `MultiMedia1` Q6DSP playback stalled (`hw_ptr` frozen at `480–960` frames in `state: RUNNING`, `aplay -D hw:0,0` hung). Preserved on `mmcblk1p88` as `KERNEL.735nf` + `.dtb.735nf` and rolled live boot back to `7.2.11-nf`.
- **Venus: do not repeat the AR50_LITE attempt.** Switching `sm6125_res` to
  `VPU_VERSION_AR50_LITE` with `qcom/venus-6.0/venus.mbn` wedges the bus: no
  ping, no SSH, hang instead of a probe error. The safe state is the AR50
  resource set, where the driver binds, the nodes register, and the core simply
  never powers on. The real fix needs the vendor `videocc` table.
- **Rescue backup exists.** `toolkit/rescue/` has `usb-backup.sh`,
  `finish-backup-copy.sh` and `eject-usb.sh`. A backup was taken to a USB drive
  in `duo-backup-20261031-1935/`: eMMC boot partition, SD boot partition, and
  the rescue rootfs, with a `MANIFEST.txt` of restore commands. The USB copy is
  complete; the local copy on the PC has all but `sd-rootfs.tar.zst`, which
  stopped at 2.17 GB of 3.32 GB when the link dropped.
- **No release was published.** `v0.1` is still unbuilt. When it happens it must
  ship the `.audio` DTB, never the Venus one.
- **Waiting on Retroid.** The email went to `linux_support@goretroid.com`; the
  microphone clock and speaker loudness both end there. No reply yet.

## Subsystems

| Subsystem | Status | Why / what blocks it | Detail |
|---|---|---|---|
| Both panels, touch, 2-screen layout | **works (clocks synced at `59.9996 Hz`)** | `0082-...patch` aligns `DP-1` to `85113 kHz` (`59.999577 Hz`), matching `DSI-1` (`59.999625 Hz`, ~`5.7 h` beat vs `61.5 s` drift) | `docs/HARDWARE.md` |
| Plasma 6 desktop, KWin rules, taskbars | **works** | - | `docs/PLASMA.md` |
| Gamepad input, stick-to-mouse, mapping | **works (`v0.85.0`)** | InputPlumber `v0.85.0` fork (~4.8% idle CPU, clean udev rules); `0083-...patch` enables DPU SmartDMA + `512x512` hardware `Cursor` plane (`plane-2`) | `docs/DAILY.md` |
| On-screen keyboard (wvkbd fork) | **works** | - | `docs/PLASMA.md` |
| Wi-Fi (5 GHz 80 MHz VHT), Bluetooth | **works** | Cleared `band=bg` pin (`band=""` auto); multi-run benchmark at `-78 dBm` shows `5745 MHz` VHT 80 MHz **81.7 Mbps** med DL (`90.0` peak) & **9.8 Mbps** med UL (`30.8` peak) with `3.96 ms` med / `6.28 ms` p95 LAN RTT vs `14.9 Mbps` DL / `7.7 Mbps` UL / `34.65 ms` p95 on 2.4 GHz; `tailscaled` active | `docs/WIRELESS.md` |
| Lid suspend / resume | **works** | - | `docs/SUSPEND.md` |
| Fan curve | **works** | - | `docs/PERFORMANCE.md` |
| Chargers, battery reporting | **works** | - | `docs/HARDWARE.md` |
| Tailscale (TUN mode, survives suspend) | **works** | `--accept-dns=true --accept-routes=true` + netfilter in kernel | `docs/WIRELESS.md` |
| Streaming (Moonlight/Sunshine) | **works** | software decode only | `docs/GAMING.md` |
| Jellyfin playback | **works** | cap the stream to 6-10 Mbit/s | `docs/GAMING.md` |
| Audio playback & loudness | **works (Phase 1 + 2 verified across reboot)** | `MultiMedia1` on `7.2.11-nf`; `0080-...patch` + `q6asm-duo.conf` (`popp_topo=0x10be4 vol_gain=0xffff ch_gain=0x4500`) + `aw883xx_acf.bin` (`0x8001`, `-0.125 dB`) + PipeWire `90-duo-loudness.conf` (`180 Hz` HPF, `500/2000 Hz` EQ, compressor/limiter) verified across reboot with `0` clips | `docs/SPEAKERS-NEXT.md` |
| Volume slider | **works (software mixer)** | PipeWire filter-chain + WirePlumber `api.alsa.soft-mixer = true` scale volume smoothly (`amixer -c 0` still aborts, `-D hw:0` works) | `docs/SPEAKERS-NEXT.md` |
| Microphone | **works (`7.2.11-nf`)** | `0081-...patch` toggles VA `DMIC_CFG` (`0x0a4a0094` reset clear) + `DMIC1_CTL` (`0x05`, `2.4 MHz`); `52-duo-mic-s16.conf` forces `S16LE` on `hw:0,2`; UCM `TX_DEC0 Volume=108` (`+24 dB`); verified clean via `pw-record` post-reboot (`-27.2 dBFS` RMS / `-6.0 dBFS` peak / `0` clips) | `docs/MICROPHONE.md` |
| Hardware video (Venus) | **works (Goal 7 verified across coldplug reboot)** | `0085-...patch` + `0084-...patch` (`qnoc-sm6125`, `videocc-qcs615`, `VPU_VERSION_AR50`, stock `qcom/sm6125/venus.mdt`); `/dev/video0` (`qcom-venus-decoder`) + `/dev/video1` (`qcom-venus-encoder`) coldplug cleanly; 1080p30 H.264 decode 61–71 fps & 640x480 encode/decode round-trip pass | `docs/CPU-GPU.md` |
| Amp stop-check message | **cosmetic** | `pa stop check fail:0x0330` on every stop; playback works | `docs/HARDWARE.md` |

## Next steps & future goals

Prioritized work items grounded in live hardware measurements:

1. **Speaker loudness (`Goal 1 complete — Phase 1 + Phase 2 verified across reboot`):** Ruled out AW88166 `Receiver` profile and `3.072 MHz` `S24_LE` BCLK; implemented `ASM_STREAM_POSTPROC_TOPO_ID_DEFAULT` (`0x00010BE4`) + `ASM_STREAM_CMD_SET_PP_PARAMS_V2` (`0x00010DA1`) `VOL_CTRL` `MASTER_GAIN` (`0x00010BFF`) & `MULTICHANNEL_GAIN` (`0x00010713`) in `0080-...patch`. Multi-frequency DMIC sweep set safe ceiling `ch_gain=0x4500`; `patch-aw88166-acf-vol0.py` patched `aw883xx_acf.bin` from `0x800b` to `0x8001` (`+1.25 dB` amp gain while avoiding `0x8000` driver mute fallback); `90-duo-loudness.conf` adds `180 Hz` HPF, EQ, compressor, and limiter. Verified across reboot (`0-0034`/`0-0035` `05:8001`, `clips=0`).
2. **Goal 8b (`7.3.5-nf` `MultiMedia1` Q6DSP audio DMA stall diff — read-only code audit complete, 2026-11-27):** Direct tree diff between working `7.2.11-nf` and `7.3.5-nf` (`q6adm.c`, `q6afe-clocks.c`, `apr.c`, `smd-rpm.c` have **zero diffs**, and `duo-7.3.5.dts` keeps identical `apr`/`iommus`/`#sound-dai-cells = <1>`/DAI links) isolates the behavioral changes on the `MultiMedia1` -> `PRIMARY_MI2S_RX` path to four sites: (a) upstream `q6asm-dai.c` `q6asm_dai_pointer()` changed from `ptr * period_size - 1` to `(hw_ptr % runtime->periods) * period_size`; (b) `sm8250.c` added `clk_count[]` refcounting plus `sm8250_snd_shutdown()` zeroing `Q6AFE_LPASS_CLK_ID_PRI_MI2S_IBIT`, while `common.c` `qcom_snd_wcd_jack_setup()` added `PRIMARY_MI2S_RX..QUINARY_MI2S_TX` to `set_jack()`; (c) `lpass-{rx,tx,va,wsa}-macro.c` moved from always-on probe clocks to `pm_clk` + `SYSTEM_SLEEP_PM_OPS` (and `7.3.5-nf` lacks `0080`, `0081`, and DT `TX DMIC2/3` routing); (d) `aw88166.c` changed `aw_dev_set_volume()` / `AW88166_MUTE_VOL` scaling. Next step when testing a `7.3.5-nf` boot: capture APR `0x000100f3`/`0x000100f4` trace and bisect reverting `q6asm_dai_pointer()` and `sm8250_snd_shutdown` clock-zeroing. Automation: `toolkit/local-llm/run-research.py` (`01`–`08`) and `toolkit/colab/duolinux-glm-research.ipynb`.
3. **Mesa `25.0.7` A610 backport (`Goal 5 verified in /opt/mesa-a610`):** Ported ROCKNIX `0001-freedreno-a610-registers-from-the-stock-blob.patch` cleanly onto Debian trixie `Mesa 25.0.7` (`patches/mesa/0001-freedreno-a610-registers-25.0.7.patch` + `toolkit/cross/build-mesa-a610.sh`), keeping `has_8bpp_ubwc = False`, `prim_alloc_threshold = 0x3`, `highest_bank_bit = 14`, and Android 14 `a610_raw_magic_regs` + matching `magic_regs` overrides (`fd6_emit.cc` order). Deployed isolated to `/opt/mesa-a610` on Duo; verified `eglinfo`, `vulkaninfo` (`Turnip Adreno (TM) 610`), `vkcube --wsi wayland --c 300` (`5.267s / 56.96 fps` vs `5.498s / 54.57 fps`), `es2gears_wayland`, and zero GPU faults in `dmesg`.
4. **Panel refresh clocks synced (`Goal 4`) + DPU SmartDMA & hardware cursor plane (`Goal 8a` verified across reboot):** `0082-drm-panel-duolite-bottom-sync-refresh-clock.patch` aligns `DP-1` to `85113 kHz` (`59.9996 Hz`, measured `85112998 Hz`) matching `DSI-1` (`59.9996 Hz`). `0083-drm-msm-dpu-sm6125-enable-SmartDMA-and-cursor-plane.patch` enables `_SDMA` masks on `sspp_0/8/9` plus `BIT(DPU_SSPP_CURSOR)` on `sspp_9` (`2 Primary + 1 Cursor`), and `dri/0/state` confirms `kwin_wayland` uses `plane-2` as a live `512x512` hardware cursor plane with zero underruns or DPU errors.
5. **SM6125 interconnect (`Goal 6 provider-first verified across reboot`) + `videocc-qcs615` clocks:** `0084-interconnect-qcom-add-SM6125-provider-and-videocc-DT-nodes.patch` adds minimal provider-first `qnoc-sm6125.ko` (`bimc@4480000`, `config_noc@1900000`, `system_noc@1880000`, `interconnect-mmrt`, `interconnect-mmnrt`, RPM bus clock voting without unverified QoS MMIO) and `videocc@5b00000` (`qcom,qcs615-videocc`). Verified post-reboot on `7.2.11-nf`: both modules load, `interconnect_summary` exposes all 18 nodes, and `venus_gdsc`/`vcodec0_gdsc` + `video_cc_*` clocks register cleanly (ready for Venus consumer attach in Goal 7).
6. **5 GHz Wi-Fi & `wireless-regdb` (`Goal 2 done`):** Verified `wireless-regdb 2026.09.03-1~deb13u1` installed and cleared NM `band=bg` (`802-11-wireless.band ""`). Multi-run benchmark (`5×25 MB` DL, `5×10 MB` UL, `20×` LAN RTT) on `5745 MHz` VHT 80 MHz vs `2.4 GHz`: **`81.73` vs `14.90 Mbps` median DL** (`5.49x`), **`9.80` vs `7.67 Mbps` median UL** (`30.81 Mbps` peak), **`3.96` vs `5.88 ms` median LAN RTT** (`6.28` vs `34.65 ms` p95), `0.10%` TX fail, zero `ath10k` errors, `tailscaled` active. See `docs/WIRELESS.md`.
7. **Built-in DMIC (`Goal 3 done`):** Patched `lpass-tx-macro.c` (`0081-ASoC-codecs-lpass-tx-macro-enable-VA-DMIC-clock-on-S.patch`) to clear `VA_DMIC_CFG` bit 7 (`RESET_ALL_DMICS`) and enable `VA_DMIC1_CTL` (`0x05` = `DIV4 / 2.4 MHz`), added `/etc/wireplumber/wireplumber.conf.d/52-duo-mic-s16.conf` (`audio.format = "S16LE"` fixing 8-bit `S24_LE` packing on `hw:0,2`), and raised UCM `TX_DEC0 Volume` to `108` (`+24 dB`). Verified post-reboot with automatic `0x80<->0x00`/`0x00<->0x05` lifecycle and clean 16-bit `pw-record` music capture (`-27.2 dBFS` RMS, `-6.0 dBFS` peak, `0` clips, `uniq_b0=256`). See `docs/MICROPHONE.md`.
8. **Venus hardware video (`Goal 7 done — verified across coldplug reboot`):** Derived `iommus = <&apps_smmu 0x840 0x20>`, `venus_mem` (`0x52e00000`, `0x500000`), virtual address pools, and `133.3M`–`410M Hz` OPPs from stock Android DTB; added `sm6125_res` (`VPU_VERSION_AR50`, `qcom/sm6125/venus.mdt`) and `video-codec@5a00000` in `0085-media-qcom-venus-enable-SM6125-AR50-and-DT-node.patch`. Unblacklisted and coldplug-verified on `7.2.11-nf`: `venus_gdsc on`, zero kernel/SMMU faults, 1080p30 H.264 decode (`90/90` frames, `61–71 fps`), and `640x480` H.264 encode->remux->decode round-trip (`10.4x`). See `docs/CPU-GPU.md` and `docs/HELP-WANTED.md`.
9. **Live user validation (Jellyfin & Firefox YouTube over Tailscale) & InputPlumber patch hygiene:** Validate Tailscale Jellyfin playback, isolate `PopUpOFF` / `Privacy Badger` / `uBlock Origin` overlap on YouTube if needed, and split duplicated `mouse.rs` hunks out of `out/inputplumber-fork/0003-needs-poll.patch`.

## Out of scope

Stated so the open rows read as known limits rather than unfinished work:

- **Replacing signed vendor DSP firmware blobs.** The DSP firmware is signed and
  cannot be replaced; however, reverse-engineering AW88166 I2C registers,
  `aw88166_acf.bin` profiles, and mainline `q6asm`/DT/driver parameters for
  speaker loudness, microphone clocking, and ADSP/ACDB behaviour is actively
  in scope.
- **Other devices.** This port targets the Duo Lite (SM6125) only.
- **OTA updates, package repositories, CI.** One image, one device.
- **Support.** It is a hobby port; see `docs/HELP-WANTED.md` if you want to pick
  something up.

## Rebuilding from scratch

1. Windows 11 + WSL2 (Ubuntu 26.04), or any Linux with the package list in
   `docs/BUILD.md`.
2. `duo setup --native` - cross toolchain and image tools.
3. `duo fetch` - pins the ROCKNIX nightly and Tailscale release from `duo.json`,
   so the base is reproducible; the file records the version and URL.
4. `duo kernel` - copies the ROCKNIX kernel/DTB/modules into `out/kernel/`.
5. `duo rootfs` - `mmdebstrap` Debian 13 arm64 rootfs with
   `configs/rootfs/packages.list`.
6. `duo image` - initramfs, `boot.img`, GPT image:
   `out/duolinux-duol.img`.

Kernel from source instead of the prebuilt base:
`toolkit/kernel/build-nf-7.2.11.sh` (see `docs/KERNEL.md`); the patch series is
in `kernel/patches/7.2.11/`.

Cross-compiled components (wvkbd, whisper.cpp) build on the PC:
`toolkit/cross/` - see `docs/BUILD.md`.

## If you pick this up

With both the DMIC clock (`0081`) and Venus AR50 / `videocc-qcs615` (`0084`/`0085`) now solved on `7.2.11-nf`, the highest-value open items are upstreaming the SM6125 kernel/Mesa/AW88166 patches and finishing the `7.3.5-nf` Q6DSP audio rebase (`02` above) plus investigating `pa stop check fail:0x0330` (`docs/HELP-WANTED.md`).
