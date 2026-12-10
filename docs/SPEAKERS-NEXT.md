# Speakers: why they are quiet, and what is left

> [!NOTE]
> **Status (`2026-12-10`): Solved in production.** Both defects investigated below are now resolved on `7.2.11-nf-va48-a73-p2`: kernel patch [`0080`](../kernel/patches/7.2.11/0080-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params.patch) restores Q6DSP `POPP VOL_CTRL` gain, local `aw883xx_acf.bin` attenuation is lowered to `0x8001`, WirePlumber soft-mixer enables smooth `0–100%` volume control, and native PipeWire 3-band C biquads (`90-duo-loudness.conf`) deliver full loudness with `0` clipping and `0.0us` idle CPU. Kernel patch [`0089`](../kernel/patches/7.2.11/0089-ASoC-codecs-aw88166-check-fault-bits-on-stop.patch) also resolves `pa stop check fail:0x0330`. The remainder of this document is preserved as the original hardware root-cause investigation. See [benchmarks/AUDIO-AND-DMIC.md](benchmarks/AUDIO-AND-DMIC.md).

## Measured state (stable across reboots)

| Check | Result |
|---|---|
| Attenuation register 05 | `0x800B` = 11 (-1.4 dB), the profile's own maximum |
| Status register 01 during playback | `0x0311`: PLL locked, clocks stable |
| ACF profile | byte-identical to the vendor partition's copy; every register it lists matches the live chip |
| Route | `PRI_MI2S_RX Audio Mixer MultiMedia1` = true, speaker switches true |
| Codec digital volumes | `RX_RX0..2 Digital Volume` = 84 = 0 dB |
| Sink volume 20 % vs 100 % | **no audible difference** |
| Amp control 0 vs 1023 | control 0 silences the output, so the amps are in the path |

Two independent defects:

1. **The volume control does not reach the hardware.** Sink volume changes have
   no audible effect, and `amixer` cannot read or write any control on this card
   (`snd_ctl_elem_info` fails, rc 134) while `alsactl` can. PipeWire's mixer
   integration uses the same broken path, so it silently applies no gain.
   Fixable, but it would not add loudness: the amp is already at its maximum.
2. **The amps are at their profile maximum and it is still quiet.** Nothing in
   the mixer, the DTB or the ACF has headroom left.

## What the public search found (advisor, 2026-10-31)

- No public report or fix for "AW88166 audible but quiet" on any mainline
  platform.
- ROCKNIX's Duo Lite DTS (commit 48b98a02d7) sets `awinic,audio-channel`,
  `awinic,sync-flag` and per-amp `reset-gpios`. **Our booting DTB already has
  all three, and our driver handles all three** (channel parsed after the default
  assignment; `devm_gpiod_get_optional(dev, "reset", ...)`), so there is nothing
  to copy.
- The ROCKNIX RK3566 "start the amp once the bit clock runs" patch fixes
  PLL-lock failures at start; ours locks fine.
- Awinic's vendor driver has no boost/Class-H setting that mainline lacks.

## Where the gap must be

Stock Android's `mixer_paths.xml` sets **no** amp controls, and its
`aw883xx_dlkm.ko` computes the same `min(value + min_vol, max_vol)`, so Android's
amp is also at attenuation 11. The difference therefore lives in the **ADSP
stream path**, not in the amps:

- Android's stack (and Retroid's newer Linux topology) exposes
  `stream*.vol_ctrl*` DSP volume controls; our older `q6asm` topology exposes
  none, so the DSP applies whatever fixed gain it defaults to.
- The other candidate is ACDB calibration, which the vendor HAL applies and
  mainline has no equivalent for.

## Measured fixes (2026-11-26)

1. **`snd_ctl_elem_info` abort isolated & volume slider fixed:**
   - Scanning all `1,230` kcontrols on `/dev/snd/controlC0` directly with `SNDRV_CTL_IOCTL_ELEM_LIST` and `SNDRV_CTL_IOCTL_ELEM_INFO` returned **0 kernel errors** (`total_bad=0`), and `amixer -D hw:0 cget numid=2` succeeds (`SPK_L Fade Step`). The abort only occurs via `amixer -c 0`, and `HiFi-RetroidPocketDuoLite.conf` `SectionDevice."Speaker"` specifies `PlaybackMixer "default:${CardId}"` without a `PlaybackMixerElem` (because `SPK_L` and `SPK_R` are separate mono controls).
   - Configured WirePlumber (`/etc/wireplumber/wireplumber.conf.d/51-duo-soft-volume.conf`) with `api.alsa.soft-mixer = true` and `api.alsa.ignore-dB = true` for `~alsa_output.platform-sound.*`, plus a PipeWire `filter-chain` virtual default sink (`~/.config/pipewire/pipewire.conf.d/90-duo-loudness.conf`).
   - Verified via `pw-record` on the hardware sink monitor: setting volume to `0.25` vs `1.00` attenuates output RMS from `8456.1` to `147.9` (`-35.1 dB`, cubic PipeWire scaling).
2. **PipeWire LV2 upgrade & digital-ceiling finding (2026-11-26):**
   - Fixed the earlier `attempt to map invalid URI` failure (`plugin = "http://lsp-plug.in/plugins/lv2/limiter_stereo"` instead of `label = limiter_stereo`) and upgraded `90-duo-loudness.conf` to chain `compressor_stereo` (`3.5:1` @ `-18 dB`, `+12 dB` makeup) → `limiter_stereo` (`g_in = 2.0`, `th = 0.944`, `alr = 1.0`).
   - Measured digitally on the PipeWire sink monitor (`ffmpeg -f pulse`, not acoustically because the built-in microphone is non-functional) using a `-24 dBFS` 1 kHz sine tone: `-27.0 dBFS` dry → `-10.9 dBFS` wet (`+16.1 dB` RMS gain, peak `0.4025`, `pwplay_rc=0`), while both AW88166 amps remained locked (`01: 0311`, `05: 800b`).
   - **Live listening result:** On real mastered music playback, the user heard **zero audible loudness increase**, proving mastered audio already saturates the `0 dBFS` digital ceiling before reaching I2S, ADSP, or the AW88166 amplifiers. Software PipeWire gain is therefore exhausted for real-world loudness.
3. **Android `persist` partition checked:**
   - Read-only inspection of `/dev/mmcblk1p9` (`persist`) confirmed there are **no `aw_cali` / AW883xx calibration files** on `persist`.

## Live AW88166 regmap snapshot (`7.2.11-nf`, `SPK_L/R = 1023`, `Profile = Music`, active playback)

| Register | Name | `0-0034` (L) | `0-0035` (R) | Notes |
|---|---|---|---|---|
| `0x00` | `ID` | `0x2066` | `0x2066` | AW88166 chip ID |
| `0x01` | `SYSST` | `0x0311` | `0x0311` | PLL locked, clocks stable |
| `0x04` | `SYSCTRL` | `0x5644` | `0x5644` | System / boost / DSP enable & mode bits |
| `0x05` | `SYSCTRL2` | `0x800b` | `0x800b` | Volume attenuation = 11 (`-1.375 dB`) |
| `0x06` | `I2SCTRL1` | `0x0808` | `0x0408` | I2S slot / channel config |
| `0x07` | `I2SCTRL2` | `0x0010` | `0x0010` | I2S sample rate / width |
| `0x08` | `I2SCTRL3` | `0x3e08` | `0x2e08` | I2S TX/RX & gain/routing bits |
| `0x09..0x0f` | `DACCFG1..7` | `99ab 0030 01e0 1c64 001b 2a05 7405` | `99ab 0030 01e0 1c64 001b 2a05 7405` | DAC & digital path config |
| `0x20` | `HAGCST` | `0x0513` | `0x0513` | HAGC / smart boost status |
| `0x21` | `VBAT` | `0x02fc` | `0x02fe` | Battery voltage telemetry |
| `0x22` | `TEMP` | `0x0033` | `0x0032` | Temperature telemetry |
| `0x23` | `PVDD_REG` | `0x027c` | `0x0276` | Boost PVDD voltage telemetry |
| `0x40`, `0x41` | DSP status/ctrl | `0x9b6a`, `0x4600` | `0x9b6a`, `0x4600` | Internal DSP state |
| `0x47` | `DSPCFG` | `0x00a0` | `0x00a0` | Internal DSP config / bypass / gain |
| `0x4a` | `DSPVCALB` | `0x1000` | `0x1000` | DSP volume calibration / scale |
| `0x4b` | `CRCCTRL` | `0x05c4` | `0x05c4` | DSP CRC / check control |
| `0x60..0x64` | `BSTCTRL1..5` | `1c1a 5b79 6440 f004 8098` | `1c1a 5b79 6440 f004 8098` | Boost converter limits, peak current, OV/UV, Class-D gain |

## Required next phase — Hardware & firmware reverse engineering

Because mastered music already sits near `0 dBFS` digitally, fixing speaker loudness requires **hardware and firmware reverse engineering below PipeWire**:

1. **AW88166 boost converter, internal DSP & analog gain registers (`sound/soc/codecs/aw88166.*`, `aw88166_acf.bin`):**
   - Decode every bitfield of `BSTCTRL1..5` (`0x60–0x64`), `PVDD_REG` (`0x23`), `DSPCFG` (`0x47`), `DSPVCALB` (`0x4a`), `SYSCTRL` (`0x04`), `SYSCTRL2` (`0x05`), and `I2SCTRL1..3` (`0x06–0x08`) against the live regmap snapshot and compare against stock Android (`aw883xx_dlkm.ko` and stock ACF/register dumps).
2. **Qualcomm Q6DSP `PRI_MI2S_RX` / `q6asm` stream gain & ACDB calibration path:**
   - Reverse-engineer `q6asm` PP/master-gain parameters (`q6asm-dai.c` / `q6afe.c`) and stock Android ADSP/audioreach gain or ACDB calibration so we can determine whether the attenuation sits in ADSP before MI2S or inside the AW88166 boost/DSP/analog stage (and whether porting to `q6apm`/`audioreach` is viable on bengal ADSP firmware).

## Verified Android vs. DuoLinux ground truth (2026-11-27, read-only eMMC RE)

1. **`aw883xx_acf.bin` decoded & verified byte-identical (`sha256: 507e4639...`):**
   - `/lib/firmware/aw88166_acf.bin` is unused/absent; DuoLinux loads `/lib/firmware/qcom/sm6125/aw883xx_acf.bin` (`144,920` bytes, `Project='A1901' | Custom='X7'`), which is byte-identical to Android `vendor/firmware/aw883xx_acf.bin`.
   - Fixed the DDE table stride bug (`ddt_size // ddt_num`) in [decode-aw88166-acf.py](../toolkit/apps/decode-aw88166-acf.py) and decoded all `4` profiles (`chk=OK`): `profile#0` (`Music`) and `profile#10` (`Receiver`) for both Left (`idx=0`, `0-0035`) and Right (`idx=1`, `0-0034`).
   - `Music` (`profile#0`) sets `0x04 (SYSCTRL) = 0x5644` (`DSPBY=BYPASS`), `0x05 (SYSCTRL2) = 0x800b` (`-1.375 dB`), and `0x60..0x65 (BSTCTRL1..6) = 1c1a 5b79 6440 f004 8098 6a8f`. Live DuoLinux regmaps (`0-0034`/`0-0035`) already match `profile#0` verbatim. `Receiver` (`profile#10`) enables internal DSP (`0x04=0xa2c0`, `DSPBY=WORKING`) for earpiece mode, keeping `vol_code=11` (`-1.375 dB`).
2. **`aw883xx_dlkm.ko` ARM64 disassembly rules out AW88166 as the main bottleneck (`HIGH` confidence):**
   - Android's `/vendor_dlkm/lib/modules/aw883xx_dlkm.ko` (`326,032` bytes) has **zero** ADSP/APR/`q6afe`/`afe_send_data_to_dsp` transfer paths. Its multi-bin parser (`aw_dev_prof_parse_multi_bin`) writes `[AWBIN #3] DATA_TYPE_SOC_APP` (`4,024` bytes) to AW88166 internal DSP RAM over I2C (matching mainline `aw88395_lib.c`) and ignores unknown `[AWBIN #4] type=0x12` (`29,440` bytes, matching mainline).
   - `aw88166 0-0034: pa stop check fail:0x0330` in `dmesg` comes from mainline hardcoding `AW88166_BIT_SYSINT_CHECK` (`CLKI`/`NOCLKI` latched on stop) vs Android's dynamic interrupt mask; it does not mute or attenuate playback.
3. **Android `vendor_a`, `dsp_a`, and `q6_dlkm.ko` pinpoint the ADSP/COPP/ACDB gap (`HIGH` confidence missing path):**
   - Android DTBO (`aw883xx_smartpa@34/@35`) and `vendor/etc/mixer_paths_idp.xml` route speakers strictly via stereo `PRI_MI2S_RX` (`Two` channels) with **zero** mixer-level speaker volume, SKT, or MBDRC controls. `audio_effects.xml` only attaches `volume_listener` helpers (`dynamics_processing`, `loudness_enhancer`, and `audiosphere` are declared but not attached).
   - `vendor/etc/audio_platform_info.xml` maps `SND_DEVICE_OUT_SPEAKER` -> **`acdb_id=15`** (`SPEAKER_PROTECTED` -> `124`, `VOICE_SPEAKER_2_PROTECTED` -> `150`, VI feedback `151`/`152`). `dsp_a` contains `adsp/AudioSphereModule.so.1` and `adsp/SAPlusCmnModule.so.1`, and `vendor_dlkm` `q6_dlkm.ko` implements ADM/ASM calibration (`adm_send_calibration`, `q6asm_send_cal`), PP params (`adm_set_pp_params`, `q6asm_set_pp_params`), custom COPP/POPP topologies (`send_adm_custom_topology`, `send_asm_custom_topology`), and `q6asm_set_softvolume_v2`.
   - Mainline Linux `q6asm.c` / `q6routing.c` / `q6adm.c` open `ASM_NULL_POPP_TOPOLOGY` and `NULL_COPP_TOPOLOGY` with **`app_type=0, acdb_id=0`** and send zero ADSP calibration/PP/gain payloads.
4. **QACT XML & ACDB binary audit (`G1-ACDB` + `G1-I2S`):**
   - Decompressed Android's `IDP_workspaceFile.qwsp` (`1.75 MB` Qualcomm QACT XML) and cross-referenced `IDP_Speaker_cal.acdb` (`405 KB`) + `IDP_Global_cal.acdb`: Android does not use null COPP/POPP; it includes `AUDIO_PLUS_SPEAKER` (`0x10000017`), `AUDIO_RX_STEREO_COPP` (`0x1000000c`), `AUDIO_RX_STEREO_IIR_COPP_MBDRCV2` (`0x10000011`, paired directly with `acdb_id=150`), `AUDIO_RX_MONO_COPP_MBDRC_V4` (`0x10010313`), and parameters for `MODULE_ID_IIR_MBDRC` (`0x00010943`), `MCHAN_IIR_TUNING_FILTER` (`0x0001031f`), `PBE` (`0x00010c2a`), and `VOL_CTRL` (`0x00010bfe`). Mainline `q6adm.c` has no ACDB parser or `ADM_CMD_SET_PP_PARAMS_V5` APR transport to push these without porting `q6_dlkm`/ACDB loader support.
   - `I2SCTRL1..3` (`0x0408/0x0808`, `0x0010`, `0x2e08/0x3e08`) vs `PRI_MI2S_RX` `S16_LE` (`0037` fixup): Android `audio_platform_info.xml` requests `bit_width="24"`, `true_32_bit="true"`, while mainline `aw88166.c` uses ACF defaults without dynamic `hw_params` adjustment (`I2SCTRL1/2` bitfields remain unverified without AW88166 datasheet).
   - PipeWire root-cause check on the existing `90-duo-loudness.conf`: running a broadband `compressor_stereo -> limiter_stereo` (`th = 0.944` `-0.5 dBFS`, no HPF, no speaker presence EQ, plus unverified default-sink routing under user `duo`) lets sub-165 Hz bass below the micro-speaker passband hit the `0 dBFS` / `-0.5 dBFS` ceiling first, giving zero perceived SPL lift on hot mastered music.
5. **Human `0 dBFS` check & deep `machine_dlkm` / `q6_dlkm` / `aw883xx_dlkm` binary RE (`G1-HW-Q6` + `G1-HW-AW`):**
   - **Live human listening confirmation:** Playing a raw `0 dBFS` test signal directly into `PRI_MI2S_RX` (`SPK_L/R = 1023`, bypassing software effects) still sounded **~25% of Android 100% volume (~12–20 dB quieter)** to the user's ears, confirming the attenuation sits below PipeWire. Original `90-duo-loudness.conf.bak` was quietly restored.
   - **I2S slot / BCLK mismatch candidate (`sm8250.c` vs Android `machine_dlkm.ko` + `audio_platform_info.xml`):** Mainline `sm8250.c` hardcodes `MI2S_BCLK_RATE = 1536000` (`48000 * 2 * 16`) and `0034-rk-0037` constrains BE format to `S16_LE`. Android `audio_platform_info.xml` configures `SND_DEVICE_OUT_SPEAKER` with `bit_width="24"` and `true_32_bit="true"` (`48000 * 2 * 32 = 3072000` BCLK), while `aw88166.c` uses static ACF `I2SCTRL1/2` registers with no `hw_params` adjustment.
   - **ADSP `Q6ASM`/`Q6ADM` volume & calibration (`q6_dlkm.ko`):** Android `q6_dlkm.ko` implements `q6asm_set_volume`, `q6asm_set_softvolume_v2`, `q6asm_send_cal`, `adm_open_v2`, `adm_send_calibration`, and `adm_set_pp_params`, whereas mainline `q6asm.c`/`q6adm.c` omit ASM/ADM volume & calibration payloads.
   - **AW88166 PVDD boost & profile telemetry (`G1-HW-AW`):** Live `0x21 VBAT = 0x0306/0x0308` (`~3.87–3.88 V` at inferred `5 mV` LSB) and `0x23 PVDD_REG = 0x0284/0x027e` (`~6.38–6.44 V` at inferred `10 mV` LSB) show the boost converter is active above VBAT under `profile#0` (`0x04=0x5644` DSP bypass, `0x05=0x800b`, `0x61=0x5b79`), compared to `profile#10` (`0x04=0xa2c0` DSP working, `0x05=0x000b` bit 15 cleared, `0x61=0x8b19` higher boost register target — unverified in-ears / via `0x23` readback yet).

## Goal 1 Phase 1 Breakthrough (2026-11-27)

1. **Ruled out by live hardware tests (`7.2.11-nf`):**
   - `AW88166` `Receiver` (`profile#10`): fails `aw88166` `sysst` check (`reg_val=0x0011, check:0x211 -> device start failed`), muting output (`05: 03ff`). `Music` (`profile#0`) is the valid speaker profile.
   - `PRIMARY_MI2S_RX` `S24_LE` + `3,072,000 Hz` BCLK (`sm8250.ko`): hot-swapped live; both `0-0034` and `0-0035` fail PLL/IIS signal check (`reg_val:0x0000`/`0x0020`, `mode2 check iis failed`), proving the shared `aw883xx_acf.bin` `profile#0` (`I2SCTRL1=0x0408/0x0808`) expects `1.536 MHz` BCLK (`S16_LE`).
2. **Root fix (Phase 1 persisted & verified live):**
   - Disassembly of Android `q6_dlkm.ko` (`q6asm_set_volume`, `q6asm_set_lrgain`, `q6asm_pack_and_set_pp_param_in_band`, `q6asm_set_pp_params`) confirmed the exact in-band ADSP gain path bypassed by mainline `q6asm.c`'s `ASM_NULL_POPP_TOPOLOGY` (`0x00010C68`):
     - `ASM_STREAM_POSTPROC_TOPO_ID_DEFAULT = 0x00010BE4`
     - `ASM_STREAM_CMD_SET_PP_PARAMS_V2 = 0x00010DA1`
     - `AUDPROC_MODULE_ID_VOL_CTRL = 0x00010BFE`
     - `AUDPROC_PARAM_ID_VOL_CTRL_MASTER_GAIN = 0x00010BFF` (`u16` Q13, `0x2000` = `0 dB`, `0xffff` = `+18 dB`)
     - `AUDPROC_PARAM_ID_VOL_CTRL_MULTICHANNEL_GAIN = 0x00010713` (`68 B` payload, 2 ch Q28 `(u32)gain << 15`, `0x3000` = `+3.5 dB`)
   - Exported `kernel/patches/7.2.11/0080-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params.patch` (keeps `ASM_NULL_POPP_TOPOLOGY` as code default, adds writable `/sys/module/q6asm/parameters/{popp_topo,vol_gain,ch_gain}`) and `out/device-config/etc-modprobe.d/q6asm-duo.conf` (`options q6asm popp_topo=0x10be4 vol_gain=0xffff ch_gain=0x3000`).
   - Verified across reboot on `7.2.11-nf`: `dmesg` confirms `popp=0x10be4 vol_gain=0xffff rc=0` and `ch_gain=0x3000 rc=0` (`0-0034`/`0-0035` locked `01: 0311`, `04: 5644`, `05: 800b`, `SPK_L/R = 1023`), and user confirmed clean, loud, unclipped Jellyfin playback close to Android. Marked Phase 1 complete; revisit with acoustic microphone measurement once Goal 3 (DMIC) is working.

## Goal 1 Phase 2 Complete (2026-11-27)

See also the dedicated benchmark summary in [benchmarks/AUDIO-AND-DMIC.md](benchmarks/AUDIO-AND-DMIC.md).

1. **6-Frequency Stepped Sweep (`250, 500, 1000, 3000, 6000 Hz @ -6 dBFS` + `-3 dBFS` chord via DMIC):**
   - Swept `q6asm` `ch_gain` upward while monitoring AW88166 regmap and DMIC capture (`TX_DEC0 = 104`). Q6DSP digital saturation (`0x00010713`) hit a hard stop at `ch_gain = 0x4e00` (`+0.06 dB` over `0x4500`).
   - Verified linear ceiling `0x3d00` and loudest clean ceiling `0x4500` (`+17664` linear -> `0` digital clips, AW88166 `01:0311`, `02:0000`, `23:027a/0274`).
2. **AW88166 Hardware Headroom Audit & `aw883xx_acf.bin` `0x8001` Patch:**
   - Analyzed AW88166 driver & register limits: `DACCFG/BSTCTRL2/CDACTRL2/DSPVCALB` are already at rated maxima (`PVDD ~6.34 V`, `SET_GAIN 6.75 V/V`); `SYSCTRL2` `0x8000` (`EN_MPD=1`) outperforms `0x0000` (`EN_MPD=0` lost `3.3 dB` at `6 kHz`). Stock Android `Music` (`profile#0`) applied `-1.375 dB` (`0x800b`, `init_volume=11`).
   - Built-in `aw88166` driver (`CONFIG_SND_SOC_AW88166=y`) triggers a `512` (`0x8200`, `-64 dB`) attenuation fallback when `init_volume=0` (`0x8000`), whereas `init_volume=1` (`0x8001`, `-0.125 dB`, `+1.25 dB` gain over stock) bypasses the fallback cleanly.
   - Added [`toolkit/apps/patch-aw88166-acf-vol0.py`](../toolkit/apps/patch-aw88166-acf-vol0.py) (default `--val 0x8001`, updates `crc8_lsb`) to patch `/lib/firmware/qcom/sm6125/aw883xx_acf.bin` locally (firmware binaries stay gitignored via `*.bin`).
   - Measured improvement (`0x8001 + ch_gain=0x4500` vs stock `0x800b`): broadband chord `+3.87 dB` (`-28.18 -> -24.31 dBFS`), peak `-7064/+6958` (up from `-3981/+4074`), `0` DMIC clips, clean THD across all bands (`250 Hz` `2.59%`, `500 Hz` `1.00%`, `1 kHz` `2.15%`, `3 kHz` `1.80%`, `6 kHz` `0.20%`).
3. **PipeWire Protective HPF + EQ (`90-duo-loudness.conf`):**
   - Configured [`out/device-config/home-duo-pipewire/90-duo-loudness.conf`](../out/device-config/home-duo-pipewire/90-duo-loudness.conf) as default `effect_input.speaker_loudness` sink: `180 Hz` `bq_highpass` (`Q=0.707`) to protect micro-speakers from sub-bass excursion, `500 Hz` (`+2.0 dB`, `Q=0.9`) + `2000 Hz` (`+2.5 dB`, `Q=1.0`) peaking filters, `compressor_stereo` (`cr=3.0, mk=2.51`), and `limiter_stereo` (`g_in=1.5, th=0.944`). Verified `0` clips via DMIC loopback.
4. **Post-Reboot Verification (`7.2.11-nf`):**
   - [`out/device-config/etc-modprobe.d/q6asm-duo.conf`](../out/device-config/etc-modprobe.d/q6asm-duo.conf) updated to `options q6asm popp_topo=0x10be4 vol_gain=0xffff ch_gain=0x4500`.
   - Verified across clean reboot: `systemctl --failed` `0`, `q6asm` sysfs (`popp_topo=68580`, `vol_gain=65535`, `ch_gain=17664`), `dmesg` `ch_gain=0x4500 rc=0`, `effect_input.speaker_loudness` active default sink, steady-state `0-0034` & `0-0035` regmaps locked (`01: 0311`, `02: 0000`, `04: 5644`, `05: 8001`, `23: 027c/0276`), `TX_DEC0` `108` (`+24.00 dB`), DMIC loopback `clips=0`.


