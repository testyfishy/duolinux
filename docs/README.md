# DuoLinux Documentation Index

Structured index of engineering docs, benchmarks, bring-up records, and kernel notes for **Retroid Pocket Duo Lite** (`SM6125`, `7.2.11-nf`).

- [**v0.1.0 Installation Guide**](INSTALL.md) · [**v0.1.0 Release Notes**](releases/v0.1.0.md) · [**DuoStack Architecture & App Guides**](../duostack/README.md) · [**Changelog**](../CHANGELOG.md)

---

## Benchmarks & Quantitative Verification (`docs/benchmarks/`)

Independent hardware benchmarks, paired A/B comparisons, and qualitative validation reports covering every resolved goal:

- [**Master Benchmark Index**](benchmarks/README.md) — Summary table across Goals 1–13 with citations to patches, scripts, and configs
- [**Audio & Built-in DMIC (Goals 1 & 3)**](benchmarks/AUDIO-AND-DMIC.md) — `q6asm` POPP gain (`0x4500`), `aw883xx_acf.bin` (`0x8001`), PipeWire HPF/EQ, and VA DMIC multi-frequency THD/clip sweeps
- [**5 GHz Wi-Fi (Goal 2)**](benchmarks/WIFI-5GHZ.md) — Paired multi-run throughput (`81.73` vs `14.90 Mbps`) & RTT (`3.96` vs `5.88 ms`) on `WCN3990` / `ath10k_snoc`
- [**Dual-Display Refresh Sync & DPU 5.4 Cursor Plane (Goals 4 & 8a)**](benchmarks/DISPLAY-SYNC-AND-DPU.md) — Hardware `DRM_IOCTL_WAIT_VBLANK` cadence analysis, `84848 kHz` `DP-1` alignment, SmartDMA (`_SDMA`), and `plane-2` cursor scanout
- [**Mesa `25.0.7` Adreno 610 Backport (Goal 5)**](benchmarks/MESA-A610.md) — Paired interleaved `vkcube` & `es2gears_wayland` A/B results (`/opt/mesa-a610` vs stock) and GPU devfreq health
- [**SM6125 Interconnect (`qnoc`) & Venus `AR50` Video (Goals 6 & 7)**](benchmarks/INTERCONNECT-AND-VENUS.md) — Idle vs active `qnoc-sm6125` / `videocc-qcs615` clock/BW telemetry, SW vs `h264_v4l2m2m` decode speed/CPU, and `PSNR`/`SSIM` fidelity
- [**System Responsiveness & Stall Elimination (Goal 9)**](benchmarks/SYSTEM-RESPONSIVENESS.md) — Active `BIMC`/NoC floor (`0087`, `10.6×` DRAM bandwidth), `uclamp` A73 placement, GPU/MMC tuning, and stall fixes
- [**Hardware & Plasma 6 Polish (Goal 10)**](benchmarks/HARDWARE-AND-PLASMA-POLISH.md) — `qcom_hwrng` (`4.9 MB/s`), `krunner` `42.4×` speedup, `rtkit`, `power-profiles-daemon`, and `0094` WCN3990 `204×` `hwmon` fix
- [**C++20 Stack Rewrite & System Efficiency (Goal 11)**](benchmarks/CPP-DAEMONS-AND-EFFICIENCY.md) — `-76.2%` daemon RSS (`14.2 MiB`), zero idle Python processes, `DuoLite Control` Qt6 startup, and PipeWire `1024` quantum
- [**Controller Profiles & 1080p Streaming Soak**](benchmarks/CONTROLLER-AND-STREAMING-SOAK.md) — `duo-controller-apply` trigger/scroll verification and `60 s` `1080p30` `8 Mbps` Venus HW vs SW soak (`-94.2%` CPU)
- [**Final-Pass Quality Audit & Boot Optimization (Goal 12)**](benchmarks/FINAL-QUALITY-AUDIT.md) — `2.975 s` kernel+initrd boot (`6.04×`), `0` DPU `LM_1` errors, `0` systemd perm warnings, and full hardware checklist
- [**Idle Efficiency, Zero-Poll InputPlumber & Silent Fan Curve (Goal 13)**](benchmarks/IDLE-EFFICIENCY-AND-THERMALS.md) — `InputPlumber 0.85.0` `451.2 → 0.00 ctx/s`, `pwmfan` `0 RPM` idle (`60 °C / 54 °C`), and full Cortex-A53 daemon pinning

---

## Status, Hardware & Architecture

- [**Global Performance Lab & 44-Idea Experiment Manifesto**](GLOBAL_PERFORMANCE_LAB.md) — Live-verified `Mesa 26.3.1` + `1804/950` Balanced silicon scorecard (`vkpeak 3.96×` copy-d2d / `99.6%` peak, `vkmark +42.6%`, `3DMark Ice Storm 12,561` / `Graphics 14,637`, DMIC2 `-38.29 dBA-FS` zero whine), OS-wide propagation matrix, 44 concrete global optimization ideas (11 Novel · 11 Vendor-Inspired · 11 Open-Source Community · 11 Re-Examined/Dismissed), and chronological A/B decision ledger
- [**3-Tier Gaming Architecture Philosophy**](ARCHITECTURE_PHILOSOPHY.md) — Flagship manifesto on DuoLinux's 3-tier umbrella gaming strategy: 6 live-verified Tier 1 native ARM64 engine runtimes (`0%` x86 translation), hardened Tier 2 `Wine 11.16 /dev/ntsync + FEX + DXVK 2.7.1 + Turnip` stack, Tier 3 declarative hints, and upstream alignment
- [**Port Status & Open Roadmap**](STATE.md) — Current `7.2.11-nf` subsystem ledger, Goal 8b `7.3.5-nf` audio stall diff, and open items
- [**Engineering Milestones (Upcoming & Archived)**](MILESTONES.md) — Future target roadmap (ROCKNIX `7.3.x`/`7.4` kernel rebase) and archived Priorities 1–8 verification ledger
- [**Help Wanted**](HELP-WANTED.md) — Remaining upstream/kernel work (`pa stop check fail:0x0330`, AW88166 upstreaming, `7.3.5-nf` audio)
- [**Hardware Map**](HARDWARE.md) — Pinout, I2C/SPI buses, panels, regulators, soundwire, and storage layout
- [**CPU, GPU, Interconnect & Video**](CPU-GPU.md) — `cpufreq-hw`, Freedreno `FD610`, `/opt/mesa-a610`, `qnoc-sm6125`, and Venus `AR50`
- [**Performance & Resource Use**](PERFORMANCE.md) — Per-process PSS footprint, `duo-fan` optimization, and display/bus baseline

---

## Subsystem & Feature Guides

- [**Kernel Port (`7.2.11-nf` / `7.3.5-nf`)**](KERNEL.md) — Patch rebase procedure, boot-critical gates, install & rollback
- [**Community Kernel & Mesa Library Notes**](COMMUNITY-LIBRARY.md) — Upstream/ROCKNIX delta reference
- [**Speakers & Q6DSP / AW88166 RE**](SPEAKERS-NEXT.md) — Deep register, ACF, ACDB, and `q6asm` POPP bring-up record
- [**Built-in Microphone (DMIC)**](MICROPHONE.md) — `lpass-tx-macro` VA clock fix, WirePlumber `S16LE`, UCM `+24 dB`, and sweeps
- [**Wireless Setup & 5 GHz Band Tuning**](WIRELESS.md) — ADB/Wi-Fi deploy, WCN3990 roaming analysis, and `duo-wifi-band`
- [**Tailscale (TUN Mode)**](TAILSCALE.md) — Netfilter requirements, `duo-clock-restore.service`, and MagicDNS
- [**Suspend & Lid Sleep**](SUSPEND.md) — PowerDevil vs `duo-lid`, `s2idle`/deep sleep verification
- [**Plasma 6 Desktop & Input**](PLASMA.md) — User systemd desktop session, native C++20 `duo-kbd` Wayland OSK + offline `whisper.cpp` voice dictation, dual-screen layout
- [**Daily Use & InputPlumber**](DAILY.md) — Controller mapping, mouse mode, fan profiles, OSK workflows
- [**Game Streaming (Moonlight / Sunshine)**](GAMING.md) — Streaming setup and notes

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
