# Microphone

**Status: works (verified across reboot on `7.2.11-nf`, zero `/dev/mem` workarounds).**
Built-in DMIC2 capture runs natively through PipeWire (`hw:0,2` / `MultiMedia3` <- `TX_CODEC_DMA_TX_3` <- `TX_DEC0` <- `DMIC2`) at `48000 Hz`, `S16_LE` mono, with full 16-bit resolution and `+36 dB` digital gain (`TX_DEC0 Volume = 120`, calibrated up from `108` / `+24 dB`).

## Root causes & permanent fixes (Goal 3)

Three independent issues blocked clean DMIC capture on stock `7.2.11-nf`:

1. **VA macro DMIC clock stuck in reset (`0x0a4a0094 = 0x80`, `0x0a4a0088 = 0x00`):**
   - On SM6125, DMIC clock gating (`CDC_VA_TOP_CSR_DMIC_CFG` `0x0094` bit 7 `RESET_ALL_DMICS`) and pair clock dividers (`CDC_VA_TOP_CSR_DMIC0..3_CTL` `0x0084..0x0090`) live in `va-macro` (`a4a0000.codec`), while `MSM_DMIC` capture runs through `tx-macro` (`a460000.codec`) without a VA DAI link in DT. Mainline `lpass-va-macro` never opened a stream and left `RESET_ALL_DMICS` asserted.
   - **Fix (`kernel/patches/7.2.11/0081-ASoC-codecs-lpass-tx-macro-enable-VA-DMIC-clock-on-S.patch`):** For `qcom,sm6125-lpass-tx-macro`, `lpass-tx-macro` maps the sibling `qcom,sm6125-lpass-va-macro` MMIO region via `devm_ioremap()` and symmetrically toggles `0x0094` bit 7 and the DMIC pair clock (`DIV4 = 2.4 MHz` @ `9.6 MHz` MCLK, configurable via `va_dmic_clk_div`, default `2` -> `0x05`) inside `tx_macro_enable_dec()`.
2. **PipeWire `S24_LE` negotiation causing 8-bit (`0xXX00`) quantization:**
   - `sm8250_be_hw_params_fixup` constrains `TX_CODEC_DMA_TX_3` to `S16_LE`, whereas PipeWire defaulted `hw:0,2` (`MultiMedia3`) to `S24_LE`, packing 16-bit samples into bits `[31:16]` with bits `[15:0] = 0` (`uniq_b0 = 1`).
   - **Fix (`/etc/wireplumber/wireplumber.conf.d/52-duo-mic-s16.conf`):** Matches `~alsa_input.platform-sound.*` and sets `audio.format = "S16LE"`, forcing `pcm2c` `hw_params` to `S16_LE` (`48000 Hz`, mono, `uniq_b0 = 256`).
3. **Conservative default decimator gain (`TX_DEC0 Volume = 84` -> `108` -> `120` / `+36.00 dB`):**
   - **Fix ([`HiFi-RetroidPocketDuoLite.conf`](../out/device-config/usr-share-alsa-ucm2/HiFi-RetroidPocketDuoLite.conf)):** Initially raised `SectionDevice."Mic"` from `84` (`0 dB`) to `108` (`+24 dB`), where moderate speech-band playback sat at `-34.9 dBFS`. A live full-duplex acoustic sweep (`108` / `118` / `120` / `122`) selected **`120` (`+36.00 dB`, `+12 dB` boost)** — lifting capture by `+11.9 dB` to `-23.0 dBFS` RMS (peak `-11.3 dBFS`, `0` clips) while avoiding the `+10.4 dB` noise-floor jump measured at `122` (`-28.7 dBFS` ambient). UI meters (`duo-kbd` `VoiceDictator`) compute AC-coupled RMS mapped logarithmically across `-52 dBFS` (`0%`) to `-12 dBFS` (`100%`) to ignore the brief `0–1.5s` cold PDM DC settling transient.

## Verified post-reboot measurements (`7.2.11-nf`, zero `/dev/mem` writes)

See also the consolidated audio benchmark report in [benchmarks/AUDIO-AND-DMIC.md](benchmarks/AUDIO-AND-DMIC.md).

- **`dmesg`:** `tx_macro a460000.codec: mapped VA macro [mem 0x0a4a0000-0x0a4a0fff] for MSM DMIC clock`
- **Automatic VA register lifecycle:**
  - Idle / suspended: `0x0a4a0094 = 0x00000080`, `0x0a4a0088 = 0x00000000`
  - During `pw-record`: `0x0a4a0094 = 0x00000000`, `0x0a4a0088 = 0x00000005`
  - Return to idle (~6s post-close): `0x0a4a0094 = 0x00000080`, `0x0a4a0088 = 0x00000000`
- **ALSA `pcm2c` (`hw:0,2`) `hw_params` under PipeWire:** `access: MMAP_INTERLEAVED`, `format: S16_LE`, `channels: 1`, `rate: 48000`

### `TX_DEC0 Volume` sweep (`pw-record`, ambient vs 600 Hz speaker reference tone)

| `TX_DEC0` | Ambient `ac_rms` (`dBFS`) | 600 Hz Tone `ac_rms` (`dBFS`) | `uniq_b0` | Clips | `dc` | 600 Hz Spectral Purity |
|---|---|---|---|---|---|---|
| `100` (`+16 dB`) | `98.5` (`-50.4 dBFS`) | `430.3` (`-37.6 dBFS`) | `256` | `0` | `-0.9` | `92.4%` (ambient `0.3%`) |
| `108` (`+24 dB`) | `219.5` (`-43.5 dBFS`) | `1083.1` (`-29.6 dBFS`) | `256` | `0` | `-1.6` | `90.3%` (ambient `0.5%`) |
| `114` (`+30 dB`) | `584.8` (`-35.0 dBFS`) | `2166.1` (`-23.6 dBFS`) | `256` | `0` | `-11.9` | `91.0%` (ambient `0.1%`) |

### `TX_DEC0 Volume` full-duplex speech-band calibration (`pw-record` + simultaneous `pw-play`, 2026-11-29)

| `TX_DEC0` | Ambient AC RMS (`peak`) | Full-Duplex `0.65` RMS (`peak`) | Full-Duplex `0.95` RMS (`peak`) | `uniq_b0` | Clips | Verdict |
|---|---|---|---|---|---|---|
| `108` (`+24 dB`) | `108.8` / `-49.6 dBFS` (`-39.2`) | `588.4` / `-34.9 dBFS` (`2,248` / `-23.3`) | `634.3` / `-34.3 dBFS` (`3,426` / `-19.6`) | `256` | `0` | Too quiet |
| `118` (`+34 dB`) | `294.9` / `-40.9 dBFS` (`-30.2`) | `1,846.2` / `-25.0 dBFS` (`7,140` / `-13.2`) | `1,983.4` / `-24.4 dBFS` (`8,661` / `-11.6`) | `256` | `0` | Clean conservative option |
| **`120` (`+36 dB`)** *(chosen)* | `361.6` / `-39.1 dBFS` (`-28.7`) | **`2,311.5` / `-23.0 dBFS`** (`8,908` / `-11.3`) | **`2,520.5` / `-22.3 dBFS`** (`10,974` / `-9.5`) | `256` | **`0`** | **Optimal speech sensitivity + headroom** |
| `122` (`+38 dB`) | `1,210.2` / `-28.7 dBFS` (`-13.7`) | `2,964.0` / `-20.9 dBFS` (`11,468` / `-9.1`) | `3,221.2` / `-20.1 dBFS` (`13,576` / `-7.7`) | `256` | `0` | `+10.4 dB` ambient noise jump |

**Post-reboot full-duplex verification (`TX_DEC0 Volume = 120`, `vol: 1.00`, `S16LE`):** `ac_rms = 2,230.7` (**`-23.3 dBFS`**), `peak = 10,750` (**`-9.7 dBFS`**), **`clips = 0`**, `uniq_b0 = 256`, `0` ALSA lockups or audio errors. Note that PDM DMIC2 shows a brief initial DC settling offset (`-2065` at `0–1s` -> `-103` by `2–3.5s`), so VU meters subtract per-chunk DC mean before mapping `-52..-12 dBFS` (`0..100%`).

### Live music capture check (9.81s `pw-record`, *Brand New Day* via Jellyfin on speakers)

- `sample format`: `48000 Hz`, `S16_LE`, mono, `454,240` analyzed frames (post-0.35s settle)
- `uniq_b0 = 256`, `uniq_b1 = 111` (full 16-bit PCM dynamic range), `min = -15818`, `max = 16384`, **`clips = 0`**, `dc = -73.81`
- `ac_rms = 1438.3` (`-27.2 dBFS`), `peak = 16457.8` (`-6.0 dBFS`), `crest = 21.2 dB`
- Spectral bands: `<150 Hz = 4.5%` | `150–500 Hz = 2.6%` | `500–2000 Hz = 10.8%` | `2–6 kHz = 29.3%` | `6–12 kHz = 52.7%` | `12–24 kHz = 0.1%` (virtually zero ultrasonic PDM noise)
- Direct listening verified clear, natural vocals and instrumentation with zero static, crackling, or robotic quantization.

## Hardware & pinmux reference

- **Power & bias:** `"TX DMIC2", "MIC BIAS1"` switches on WCD9370 `MIC BIAS1`.
- **Pinmux:** `gpio127` = `dmic1_clk`, `gpio128` = `dmic1_data` (pair 1 = TX `DMIC2`/`DMIC3`), confirmed in `/sys/kernel/debug/pinctrl/500000.pinctrl/pinmux-pins`.
- **Vendor reference:** `bolero_cdc_dlkm.ko` (`bolero_dmic_clk_enable`) clears `0x3094` bit 7 and enables `0x3084..0x3090` in the VA macro block (`qcom,tx-dmic-sample-rate = <2400000>` = MCLK/4 from `9.6 MHz` MCLK). Divider sweep (`0x03`, `0x05`, `0x09`, `0x0b`) confirmed `0x05` (`DIV4 = 2.4 MHz`) gives clean audio while `0x09`/`0x0b` inject 63–65% >4 kHz PDM noise.

## Tooling this produced

| Tool | Purpose |
|---|---|
| `toolkit/apps/pmem.py` | read/write 32-bit MMIO through `/dev/mem` (no rebuilds) |
| `toolkit/apps/parse-super.py` | parse super's LP metadata, print partition extents |
| `toolkit/apps/find-super-fs.py` | locate a filesystem by magic inside the raw partition |
| `toolkit/apps/disasm-vendor-dmic.sh`, `dump-vendor-dmic-tables.sh` | vendor `bolero` analysis |
| `toolkit/apps/dmic-*.sh`, `va-*.sh` | the sweeps and probes above |

## Volume control on this card (affects every test script)

`amixer` cannot touch this card: `cget`/`cset` abort with
`control.c:427: snd_ctl_elem_info` (rc 134) for every numid except 1, while
`alsactl` works because it uses `ELEM_READ`. All tooling drives controls through
a stored state file (`alsactl store` / edit / `restore`).

## Other details

- `arecord` on `hw:0,2` gets truncated while PipeWire holds the card; use
  `pw-record` as `duo` with `XDG_RUNTIME_DIR=/run/user/1000`, stopped with
  SIGINT (`timeout -s INT`) so the WAV header is finalised.
- Only `hw:0,2` is routed for capture; `hw:0,0` and `hw:0,1` fail with `EINVAL`.
