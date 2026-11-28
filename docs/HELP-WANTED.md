# Help wanted

Everything below is measured on the hardware, not inferred. Each item says what
is proven, what is missing, and what would actually settle it. Details live in
the linked docs.

## 1. Microphone: no PDM clock

`docs/MICROPHONE.md`

**Proven:** the mic is powered (the `TX DMIC2 -> MIC BIAS1` route switches the
codec's bias on, which changed the capture from exact digital zeros to real
signal), the pads are muxed (`gpio127/128` = `dmic1_clk`/`dmic1_data`), the
decimator runs (`0x0400`: `0x04 -> 0x24` while capturing), and the capture path
plus transcription work.

**Missing:** the data line only produces a slow DC wander. `SWR_DMICn_CTL`
(0x00C0/0x00C4) is never programmed by mainline, and its bit 0 is read-only
status, not an enable. The vendor enables the clock through
`bolero_clk_rsc_request_clock`, a clock-resource framework mainline does not
have. Android on this device captures through the **TX** macro (`TX DMIC2`);
Retroid's Linux port for the Duo uses the **VA** macro
(`VA_CODEC_DMA_TX_0`, `qcom,dmic-sample-rate`), which we could not reproduce
because audioreach needs SPF firmware that bengal does not ship.

**Would settle it:** the vendor's SM6125 audio-kernel source, the board's
`sound` node from their Android DTS, or a working mainline DMIC sequence from
another SM6125 board.

## 2. Speakers: quiet, and the volume control is dead

`docs/SPEAKERS-NEXT.md`

**Proven:** the amps are at their profile maximum (attenuation register 05 = 11,
-1.4 dB), PLL locked (status 0x0311), codec digital volumes 0 dB, streams routed.
Android's own driver uses the same `min(value + min_vol, max_vol)` arithmetic and
its `mixer_paths.xml` sets no amp controls, so Android's maximum is the same
value - yet it is much louder.

Two separate defects:

- **Volume control does nothing.** `amixer` cannot read or write any control on
  this card (`snd_ctl_elem_info` fails, rc 134) while `alsactl` can, so PipeWire
  applies no gain and the UI slider is inert.
- **The ceiling is real.** The extra loudness is in Android's ADSP: ACDB
  calibration/compression that mainline has no equivalent for. The newer
  audioreach topology exposes `stream*.vol_ctrl*`; bengal's firmware cannot run
  it. A PipeWire limiter chain would be the workaround, but this PipeWire build
  cannot host LV2 nodes (`can't load plugin type 'lv2'`).

**Would settle it:** a working ACDB/COPP calibration path on mainline, or a
PowerWire build whose LV2 filter-chain works, or confirmation of the amp
registers Android actually uses at full volume (we could match them).

## 3. Hardware video (Venus): working on `7.2.11-nf` (`VPU_VERSION_AR50` + `videocc-qcs615`)

**Solved (`Goal 7`, 2026-11-27):** Replaced the stalled `videocc-sm6125` / `AR50_LITE` experiment with minimal provider-first `qnoc-sm6125` + upstream `videocc-qcs615` (`0084-...patch`) and `VPU_VERSION_AR50` `sm6125_res` loading stock `qcom/sm6125/venus.mdt` (`0085-...patch`), wired with Android DTB `iommus = <&apps_smmu 0x840 0x20>` and `venus_mem@52e00000`. Coldplugs on `7.2.11-nf` with `venus_gdsc on`, `/dev/video0` + `/dev/video1` active, 0 kernel/SMMU faults, 1080p30 H.264 HW decode (`90/90` frames at `61–71 fps`), and 640x480 H.264 HW encode->decode round-trip (`10.4x`). Remaining userspace quirk: Debian `ffmpeg` `h264_v4l2m2m` encoder segfaulted at 1280x720, and HEVC/VP8/VP9 container decode paths were not tested with bitstream filters.

## 4. `pa stop check fail:0x0330`

Both AW88166 amps log this whenever playback stops. Playback works, so it is
cosmetic, but it indicates the amp's interrupt status is not clean after a stop -
possibly I2S-stop ordering.

## 5. Amp volume-control semantics upstream

The upstream `aw88166` control *adds* attenuation, so the ALSA maximum mutes the
amp and PipeWire's 100 % is silence. We invert the mapping locally
(`toolkit/kernel/fix-aw88166-volume-v3.sh`); ROCKNIX fixed the same class of bug
for SM4450. One agreed upstream shape would be better than three forks.

## Also open

- **Repository history** contains a Windows username in early commits; purging
  needs `git filter-repo` and a force-push, so it is an owner decision.
- **No native Steam**: the arm64 client needs LSE atomics this SoC lacks. The
  box64 + Hangover route is untested.
