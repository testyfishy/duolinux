# Help wanted

Everything below is measured on the hardware, not inferred. Each item says what
is proven, what is missing, and what would actually settle it. Details live in
the linked docs.

## 1. Microphone: solved on `7.2.11-nf` (`0081` + `52-duo-mic-s16.conf` + `TX_DEC0 = 108`)

**Solved (`Goal 3`, 2026-11-27):** Mapped sibling `va-macro` (`0x0a4a0000`) inside `lpass-tx-macro` ([`0081-...patch`](../kernel/patches/7.2.11/0081-ASoC-codecs-lpass-tx-macro-enable-VA-DMIC-clock-on-S.patch)) to clear `VA_DMIC_CFG` reset and program `VA_DMIC1_CTL = 0x05` (`DIV4 / 2.4 MHz`) automatically across stream open/close, forced `audio.format = "S16LE"` on `hw:0,2` via [`52-duo-mic-s16.conf`](../out/device-config/etc-wireplumber/52-duo-mic-s16.conf), and raised `TX_DEC0 Volume` to `108` (`+24 dB`). Verified post-reboot (`-27.2 dBFS` RMS / `-6.0 dBFS` peak, `0` clips, `0.1%` >12 kHz PDM noise). See [MICROPHONE.md](MICROPHONE.md) and [benchmarks/AUDIO-AND-DMIC.md](benchmarks/AUDIO-AND-DMIC.md).

## 2. Speakers: solved on `7.2.11-nf` (`0080` + `aw883xx_acf.bin` `0x8001` + `90-duo-loudness.conf`)

**Solved (`Goal 1`, 2026-11-27):** Restored in-band Q6DSP `VOL_CTRL` gain ([`0080-...patch`](../kernel/patches/7.2.11/0080-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params.patch), `popp_topo=0x10be4 vol_gain=0xffff ch_gain=0x4500`), patched local `aw883xx_acf.bin` attenuation from `0x800b` to `0x8001` ([`patch-aw88166-acf-vol0.py`](../toolkit/apps/patch-aw88166-acf-vol0.py)), enabled WirePlumber soft-mixer, and configured PipeWire `180 Hz` HPF + EQ/compressor/limiter ([`90-duo-loudness.conf`](../out/device-config/home-duo-pipewire/90-duo-loudness.conf)). Verified across reboot (`+3.87 dB` broadband RMS lift, `0` clips). Remaining minor quirk: `amixer -c 0` fails UCM `PlaybackMixerElem` lookup (`amixer -D hw:0` and PipeWire soft-mixer work). See [SPEAKERS-NEXT.md](SPEAKERS-NEXT.md) and [benchmarks/AUDIO-AND-DMIC.md](benchmarks/AUDIO-AND-DMIC.md).

## 3. Hardware video (Venus): working on `7.2.11-nf` (`VPU_VERSION_AR50` + `videocc-qcs615`)

**Solved (`Goal 7`, 2026-11-27 / `0086` buffer fix 2026-11-28):** Added provider-first `qnoc-sm6125` + `videocc-qcs615` (`0084-...patch`), `VPU_VERSION_AR50` `sm6125_res` (`0085-...patch`), and compressed encoder capture buffer sizing + `bufreq.size` clamping (`0086-...patch`). Coldplugs cleanly on `7.2.11-nf` (`/dev/video0` encoder, `/dev/video1` decoder, `0` kernel/SMMU faults): `1080p30` H.264 (`52.49 fps`, `-87.7%` CPU, `PSNR=inf`), `720p30` VP8 / HEVC(`.mp4`) / VP9 (`PSNR=inf`), and `640x480` H.264 encode (`0.9976` SSIM). Remaining userspace quirk: Debian `ffmpeg` `*_v4l2m2m` wrapper segfaults in userspace on `>=1280x720` encode despite clean kernel buffers, and `720p30` H.264/B-frame decode can log FW `4.44.10a` `h264Dec_Continue(216)` `output2` dimension mismatch. See [benchmarks/INTERCONNECT-AND-VENUS.md](benchmarks/INTERCONNECT-AND-VENUS.md).

## 4. `pa stop check fail:0x0330` — solved on `7.2.11-nf` (`0089`)

**Solved (`0089`, 2026-11-28):** `aw88166_stop()` runs on `SND_SOC_DAPM_POST_PMD` after `PRIMARY_MI2S_RX` BCLK/WCLK has already stopped, so reading `AW88166_SYSINT_REG` returns `0x0330` (`CLKI` `0x0010` | `NOCLKI` `0x0020` | switch/boost transition bits `0x0300`), which failed `AW88166_BIT_SYSINT_CHECK` (`PLLI | CLKI | NOCLKI = 0x0031`). Replaced the stop-time check mask with genuine fault bits (`AW88166_BIT_SYSINT_STOP_CHECK`: `OTHS | OCDS | BSTOCS | UVLS = 0x480a`) in [`0089-...patch`](../kernel/patches/7.2.11/0089-ASoC-codecs-aw88166-check-fault-bits-on-stop.patch). Verified post-reboot across `pw-play` speaker playback/teardown and DMIC2 capture (`0` `pa stop check` hits in `dmesg`).

## 5. Amp volume-control semantics upstream

The upstream `aw88166` control *adds* attenuation, so the ALSA maximum mutes the
amp and PipeWire's 100 % is silence. We invert the mapping locally
(`toolkit/kernel/fix-aw88166-volume-v3.sh`); ROCKNIX fixed the same class of bug
for SM4450. One agreed upstream shape would be better than three forks.

## Also open

- **Repository history** contains a Windows username in early commits; purging
  needs `git filter-repo` and a force-push, so it is an owner decision.
- **Steam & Windows PC gaming (Solved via DuoSteam + FEX-2612 + Wine 11.16):** While Valve's Linux arm64 client is unavailable on ARMv8.0-A (no LSE atomics), local Steam downloading and PC gaming are **solved in production** via **DuoSteam** (`duosteam` + `duosteam-run` + `FEX-2612` `0001..0008` + `Wine 11.16` ARM64EC/WoW64 + `DXVK 2.7.1` + `16` native Tier 1 runtime bypasses + `libduo_sched.so` v2). See [GAME_COMPATIBILITY.md](GAME_COMPATIBILITY.md) and [GAMING.md](GAMING.md) (`45` Steam titles verified on hardware). Help is still welcome for upstreaming `0080`–`0096` kernel patches, Mesa `26.3.1` A610 heuristics, and expanding tested PC/console titles.
