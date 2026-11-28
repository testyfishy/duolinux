# Benchmark Report — Goals 1 & 3: Speaker Loudness (`q6asm` + `AW88166`) & Built-in DMIC

**Status:** Ratified & Verified Across Reboot (`7.2.11-nf`)  
**Commits:** [`affb24d`](https://github.com/testyfishy/duolinux/commit/affb24d) (Goal 1 Phase 1), [`cd3b0df`](https://github.com/testyfishy/duolinux/commit/cd3b0df) (Goal 3), [`7d4d6dd`](https://github.com/testyfishy/duolinux/commit/7d4d6dd) (Goal 1 Phase 2)  
**Primary Docs & Artifacts:** [Speakers Deep-Dive](../SPEAKERS-NEXT.md) · [Microphone Guide](../MICROPHONE.md) · [`0080-...patch`](../../kernel/patches/7.2.11/0080-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params.patch) · [`0081-...patch`](../../kernel/patches/7.2.11/0081-ASoC-codecs-lpass-tx-macro-enable-VA-DMIC-clock-on-S.patch) · [`0089-...patch`](../../kernel/patches/7.2.11/0089-ASoC-codecs-aw88166-check-fault-bits-on-stop.patch) · [`patch-aw88166-acf-vol0.py`](../../toolkit/apps/patch-aw88166-acf-vol0.py) · [`q6asm-duo.conf`](../../out/device-config/etc-modprobe.d/q6asm-duo.conf) · [`90-duo-loudness.conf`](../../out/device-config/home-duo-pipewire/90-duo-loudness.conf)

---

## 1. Goal 3 — Built-in Microphone (`DMIC2`) Clock & Capture Quality

### Root Fixes Verified
1. **VA macro DMIC clock lifecycle ([`0081-...patch`](../../kernel/patches/7.2.11/0081-ASoC-codecs-lpass-tx-macro-enable-VA-DMIC-clock-on-S.patch)):** Maps sibling `va-macro` (`0x0a4a0000`) inside `lpass-tx-macro` for `qcom,sm6125-lpass-tx-macro`, clearing `CDC_VA_TOP_CSR_DMIC_CFG` (`0x0094`) bit 7 and programming `CDC_VA_TOP_CSR_DMIC1_CTL` (`0x0088`) to `0x05` (`DIV4 = 2.4 MHz` @ `9.6 MHz` MCLK) on stream open/close without manual `/dev/mem` writes.
2. **PipeWire sample format (`52-duo-mic-s16.conf`):** Forces `audio.format = "S16LE"` on `hw:0,2` (`MultiMedia3`), eliminating the 8-bit `S24_LE` (`0xXX00`) quantization bug (`uniq_b0: 1 -> 256`).
3. **UCM decimator gain (`HiFi-RetroidPocketDuoLite.conf`):** Raised `TX_DEC0 Volume` from `84` (`0 dB`) to **`108` (`+24.00 dB`)**.

### Quantitative Capture Benchmarks (`pw-record`, `48000 Hz` `S16_LE` Mono)

#### `TX_DEC0 Volume` Gain Sweep (Ambient vs 600 Hz Reference Tone)

| `TX_DEC0` Gain | Ambient `ac_rms` (`dBFS`) | 600 Hz Tone `ac_rms` (`dBFS`) | `uniq_b0` (LSB range) | Clips | `dc` | 600 Hz Spectral Purity |
|---|---|---|---|---|---|---|
| `100` (`+16 dB`) | `98.5` (`-50.4 dBFS`) | `430.3` (`-37.6 dBFS`) | `256` | `0` | `-0.9` | `92.4%` (ambient `0.3%`) |
| **`108` (`+24 dB`)** *(chosen)* | `219.5` (`-43.5 dBFS`) | `1083.1` (`-29.6 dBFS`) | `256` | `0` | `-1.6` | `90.3%` (ambient `0.5%`) |
| `114` (`+30 dB`) | `584.8` (`-35.0 dBFS`) | `2166.1` (`-23.6 dBFS`) | `256` | `0` | `-11.9` | `91.0%` (ambient `0.1%`) |

#### Live Music Playback Capture (`9.81 s`, `454,240` Analyzed Frames)
- **Dynamic range:** `uniq_b0 = 256`, `uniq_b1 = 111`, peak `-15818 / +16384`, **`clips = 0`**, `ac_rms = 1438.3` (`-27.2 dBFS`), `peak = 16457.8` (`-6.0 dBFS`), crest factor `21.2 dB`.
- **Spectral distribution:** `<150 Hz = 4.5%` | `150–500 Hz = 2.6%` | `500–2000 Hz = 10.8%` | `2–6 kHz = 29.3%` | `6–12 kHz = 52.7%` | `12–24 kHz = 0.1%` (virtually zero ultrasonic PDM noise).
- **Qualitative ratification:** Clear speech/music capture with zero static, metallic quantization, or clipping across post-reboot `pw-record` and `arecord` checks ([Microphone Guide](../MICROPHONE.md#live-music-capture-check-981s-pw-record-brand-new-day-via-jellyfin-on-speakers)).

---

## 2. Goal 1 — Speaker Loudness (`q6asm` POPP + `AW88166` ACF + PipeWire HPF/EQ)

### Hardware/Firmware Stack ([`0080-...patch`](../../kernel/patches/7.2.11/0080-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params.patch) + [`q6asm-duo.conf`](../../out/device-config/etc-modprobe.d/q6asm-duo.conf))
- **Q6DSP ADSP in-band gain:** Replaces `ASM_NULL_POPP_TOPOLOGY` (`0x00010C68`) with `ASM_STREAM_POSTPROC_TOPO_ID_DEFAULT` (`0x00010BE4`) and applies `AUDPROC_PARAM_ID_VOL_CTRL_MASTER_GAIN` (`0x00010BFF`, `vol_gain=0xffff`) and `AUDPROC_PARAM_ID_VOL_CTRL_MULTICHANNEL_GAIN` (`0x00010713`, `ch_gain=0x4500`).
- **AW88166 firmware ceiling ([`patch-aw88166-acf-vol0.py`](../../toolkit/apps/patch-aw88166-acf-vol0.py)):** Adjusts local `/lib/firmware/qcom/sm6125/aw883xx_acf.bin` `profile#0` (`Music`) register `0x05` from `0x800b` (`-1.375 dB`) to **`0x8001` (`-0.125 dB`, `+1.25 dB` amp gain)** while keeping `EN_MPD=1` and avoiding `0x8000` (which triggers the driver's `-64 dB` attenuation fallback).
- **PipeWire protection & presence ([`90-duo-loudness.conf`](../../out/device-config/home-duo-pipewire/90-duo-loudness.conf)):** `180 Hz` `bq_highpass` (`Q=0.707`) shields the micro-speakers from sub-bass excursion, paired with `500 Hz` (`+2.0 dB`) + `2000 Hz` (`+2.5 dB`) EQ, `compressor_stereo`, and `limiter_stereo`.

### Stepped Multi-Frequency DMIC Loopback Benchmark

| Configuration | Broadband Chord RMS (`dBFS`) | Digital Peak (`int16`) | THD (`250 / 500 / 1k / 3k / 6k Hz`) | DMIC Clips | AW88166 Regmap (`0-0034`/`0-0035`) |
|---|---|---|---|---|---|
| Stock `0x800b` (`0x2000` default) | `-28.18 dBFS` | `-3981 / +4074` | Baseline | `0` | `01:0311`, `04:5644`, `05:800b` |
| **Phase 2 (`0x8001 + ch_gain=0x4500`)** | **`-24.31 dBFS` (`+3.87 dB` over `0x3000`/`0x800b`)** | **`-7064 / +6958`** | `2.59% / 1.00% / 2.15% / 1.80% / 0.20%` | **`0`** | `01:0311`, `02:0000`, `04:5644`, `05:8001`, `23:027c/0276` |

## Qualitative Ratification
- Q6DSP saturates at `ch_gain = 0x4e00` (`+0.06 dB` ceiling), so `0x4500` sits cleanly below saturation with `0` DMIC clips and low harmonic distortion across `250 Hz–6 kHz`.
- Verified persistent across reboots (`/sys/module/q6asm/parameters/`: `popp_topo=68580`, `vol_gain=65535`, `ch_gain=17664`, `effect_input.speaker_loudness` active default sink).
