# Linux `7.3.5-nf` Rebase — `MultiMedia1` Audio Stall Analysis

This document records the direct tree diff and root-cause analysis between **working `7.2.11-nf` (`build-7211-full`)** and **stalled `7.3.5-nf` (`rocknix-nf-735`)** for Priority 2 (`MultiMedia1` / `hw:0,0` playback stalled in `state: RUNNING` with `hw_ptr` frozen at `480`–`960` frames while non-audio subsystems boot cleanly).

> **Safety constraint:** Live device verification on `10.55.0.1` remains anchored on `7.2.11-nf #11` so remote SSH availability is never risked during unattended runs. The analysis, candidate patches, and trace tooling below are validated statically (`patch --dry-run` against the `7.3.5-nf` source tree and `bash -n`).

---

## 1. Exact Diff Audit (`7.2.11-nf` vs `7.3.5-nf`)

Comparing the actual built `7.2.11-nf` source tree against the `7.3.5-nf` tree (`audio_72_vs_73.diff`, `2,041` lines across `sound/soc/qcom/` and `sound/soc/codecs/` plus `dts_72_vs_73.diff`, `510` lines) rules out several earlier suspects and narrows the runtime behavioral delta on the `MultiMedia1 -> PRIMARY_MI2S_RX -> aw88166` path:

| Component | `7.2.11-nf` vs `7.3.5-nf` Delta | Impact on `MultiMedia1` Playback Stall |
|---|---|---|
| `q6adm.c`, `q6afe-clocks.c`, `apr.c`, `smd-rpm.c` | **Zero diffs** | Eliminates APR transport, Q6ADM matrix routing, and Q6AFE clock controller logic changes |
| `sm8250.c` (`PRIMARY_MI2S_RX`) | **Zero diffs** on `PRIMARY_MI2S_RX` (`clk_count[]` present in both trees; `7.3.5` only adds `LPI_MI2S_RX_0` / `LPI_MI2S_TX_3`) | Not a `sm8250.c` `PRI_MI2S_RX` clock refcount regression vs `7.2.11-nf` |
| **`q6asm-dai.c` (`q6asm_dai_pointer()`)** | **Direct change (lines `485–492`):** changed from `ptr * runtime->period_size - 1` (`479` after period 1, `959` after period 2) to `(hw_ptr % runtime->periods) * runtime->period_size` (`480` / `960` / `...` / `0` on full lap) | **Primary fingerprint (#1 suspect):** Directly explains exact `480`/`960` period-aligned `hw_ptr` readings and ALSA ring-pointer/ack interaction around exact period boundaries |
| **`lpass-{rx,tx,va,wsa}-macro.c`** | Upstream migration to `devm_pm_clk_create()` + `of_pm_clk_add_clks()` + **`100 ms` runtime PM autosuspend** (was `3000 ms`, with initial `macro`/`dcodec` clocks held) | **#2 suspect:** If LPASS shared macro core/FSGEN/NPL clocks gate off `100 ms` after probe or stream prep, AFE/LPASS transactions can starve after the first buffered period (`~10–20 ms`) |
| `q6asm.c` (`0080` POPP `VOL_CTRL`) | `7.3.5-nf` uses `ASM_NULL_POPP_TOPOLOGY` (`0x00010C68`) without `0080` (`popp_topo`, `vol_gain`, `ch_gain`) | Affects speaker loudness once streaming works; `7.2.11-nf` also streamed `PCM` cleanly under `ASM_NULL_POPP_TOPOLOGY` |
| `aw88166.c` / `aw88166.h` | Upstream/ROCKNIX `aw_dev_ctl_to_atten()` mapping, `ctl_volume` init to `AW88166_MUTE_VOL`, and missing `0089` (`AW88166_BIT_SYSINT_STOP_CHECK`) | Explains silence/false `pa stop check fail:0x0330` at teardown; does **not** freeze `q6asm` `hw_ptr` |
| `lpass-tx-macro.c` (`0081`) & `duo-lite.dts` (`0091`) | Missing `qcom,sm6125-lpass-tx-macro` sibling VA MMIO map + DT `TX DMIC2/3` routes & `qcom,dmic-sample-rate` | Affects built-in DMIC2 capture (`hw:0,2`), not `MultiMedia1` playback |

---

## 2. Candidate Bisect & Forward-Port Patch Set

Four isolated patches were generated and syntax/dry-run checked (`patch --dry-run -p1`) against the `7.3.5-nf` tree under [`kernel/patches/7.3.5-candidates/`](../../kernel/patches/7.3.5-candidates/):

1. [`0001-ASoC-qcom-qdsp6-q6asm-dai-revert-pointer-modulo-for-bisect.patch`](../../kernel/patches/7.3.5-candidates/0001-ASoC-qcom-qdsp6-q6asm-dai-revert-pointer-modulo-for-bisect.patch) — Reverts `q6asm_dai_pointer()` back to the working `7.2.11-nf` formula (`ptr * runtime->period_size - 1`) for step-1 single-patch bisecting.
2. [`0002-ASoC-codecs-lpass-macros-increase-autosuspend-to-3000ms.patch`](../../kernel/patches/7.3.5-candidates/0002-ASoC-codecs-lpass-macros-increase-autosuspend-to-3000ms.patch) — Raises `pm_runtime_set_autosuspend_delay()` from `100 ms` to `3000 ms` across `lpass-{rx,tx,va,wsa}-macro.c` for step-2 bisecting if APR still stalls.
3. [`0003-ASoC-codecs-aw88166-check-fault-bits-on-stop-7.3.5.patch`](../../kernel/patches/7.3.5-candidates/0003-ASoC-codecs-aw88166-check-fault-bits-on-stop-7.3.5.patch) — Clean forward-port of [`0089`](../../kernel/patches/7.2.11/0089-ASoC-codecs-aw88166-check-fault-bits-on-stop.patch) (`AW88166_BIT_SYSINT_STOP_CHECK`) onto `7.3.5`.
4. [`0004-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params-7.3.5.patch`](../../kernel/patches/7.3.5-candidates/0004-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params-7.3.5.patch) — Clean forward-port of [`0080`](../../kernel/patches/7.2.11/0080-ASoC-qcom-qdsp6-q6asm-add-POPP-VOL_CTRL-gain-params.patch) (`popp_topo`, `vol_gain`, `ch_gain`) onto `7.3.5`.

---

## 3. Non-Destructive Live Trace Procedure (For Next Interactive `.735nf` Boot)

When interactively booted into `.735nf`, run [`toolkit/kernel/trace-7.3.5-audio.sh`](../../toolkit/kernel/trace-7.3.5-audio.sh) as `root`:

- Enables kernel `dynamic_debug` on `q6asm*.c`, `q6afe*.c`, and `apr.c` (capturing `0x000100f3` / `0x000100f4` APR opcodes and DSP write-done acks).
- Traces `q6asm_*`, `q6afe_*`, `sm8250_*`, `aw88166_*`, and `{rx,tx,va}_macro_*` via `ftrace` function tracer.
- Plays a generated `2 s` `440 Hz` stereo `S16_LE` WAV with `timeout 8 aplay -D hw:0,0` while sampling `/proc/asound/card0/pcm0p/sub0/{status,hw_params}`, `clk_summary`, and `lpass-*-macro` `runtime_status`.
- Cleanly restores tracing and `dynamic_debug` flags via `trap EXIT`.

### Bisect Decision Rule
- If **ftrace shows `event_handler` stops firing after `token=0` while `rx/tx/va_macro` enters `suspended`**: apply `0002` (3000 ms macro autosuspend) and test.
- If **`event_handler` fires repeatedly OR `q6asm_dai_ack` stalls right after `hw_ptr == 480`/`960`**: apply `0001` (revert `q6asm_dai_pointer()`) first.
- Once PCM flows cleanly through `aplay -D hw:0,0`, stack `0003` + `0004` (plus [`0081`](../../kernel/patches/7.2.11/0081-ASoC-codecs-lpass-tx-macro-enable-VA-DMIC-clock-on-S.patch) rebased onto `pm_clk` and Duo Lite DT fixes).

---

## 4. Live Hardware Bisect & A/B Verification (`7.3.5-nf`)

Tested live on `10.55.0.1` (`7.3.5-nf`) with known-good `KERNEL.7211nf.good` + DTB preserved and restored afterward.

### Step-by-Step Bisect & Root-Cause Results

1. **Isolated `0001` (`q6asm-dai.c` pointer formula revert) (`B1`):**
   - **Baseline (`A` — unpatched `7.3.5-nf`):** `aplay -D hw:0,0 --period-size=480 --buffer-size=1920` completed in `4.092 s` (2s WAV) with `aw88166 pa stop check fail:0x0330` teardown retries; **`--period-size=480 --buffer-size=960` (`periods=2`) failed (`rc=1`, `underrun / pcm_write: write error: Input/output error`)**. `dmesg` also logged `q6asm: unknown parameter 'popp_topo'/'vol_gain'/'ch_gain' ignored` and `va_macro a4a0000.codec: qcom,dmic-sample-rate dt entry missing`.
   - **Isolated Fix (`B1` — `0001` `q6asm-dai.ko` only):** Rebuilding `q6asm-dai.ko` with `0001` immediately resolved the 2-period low-latency failure: `--period-size=480 --buffer-size=960` exited **`0`** (`4.33 s`, including unpatched `aw88166` teardown waits). `0002` (`lpass-*-macro` `3000 ms` autosuspend) was not needed once `0001` restored pointer progress.
2. **Complete `7.3.5-nf` Audio Patch Stack (`B2` — [`kernel/patches/7.3.5/`](../../kernel/patches/7.3.5/)):**
   - Stacked verified patches `0001` (`q6asm_dai_pointer`), `0002` (`aw88166` stop fault mask `AW88166_BIT_SYSINT_STOP_CHECK`), `0003` (`q6asm` POPP `VOL_CTRL` gain params), and `0004` (`vamacro` `qcom,dmic-sample-rate = <2400000>;` DT entry) into a clean kernel + DTB + modules rebuild (`0` out-of-tree taints).

| Check (`2.00 s` `48 kHz` Stereo WAV / `3 s` DMIC2) | Baseline `A` (Unpatched `7.3.5-nf`) | Fixed `B2` (`kernel/patches/7.3.5/`) | Delta |
|---|---|---|---|
| `aplay -D hw:0,0 --period-size=480 --buffer-size=960` | **`rc=1` (`EIO` underrun, `2.218 s`)** | **`rc=0` (`2.885 s`)** | **Unstuck (`rc=1 -> 0`)** |
| `aplay -D hw:0,0 --period-size=480 --buffer-size=1920` | `rc=0` (`4.092 s`) | **`rc=0` (`2.910 s`)** | **`-1.182 s` (`-28.9%`)** |
| `aplay -D hw:0,0` (default periods) & `pw-play` | `aplay rc=0`, `pw-play rc=0` (`3.244 s`) | `aplay rc=0` (`3.441 s`), `pw-play rc=0` (`3.178 s`) | Clean |
| `pw-record` DMIC2 capture | `183,296` frames, `rms=1721.4` | `182,272` frames (`3.80 s`), `rms=1726.3`, `nonzero=11.5%` | Clean |
| `dmesg`: `aw88166 pa stop check fail` | Spammed on every stream stop | **`0`** | **Eliminated** |
| `dmesg`: `q6asm: unknown parameter` | `3` ignored (`popp_topo`/`vol_gain`/`ch_gain`) | **`0`** (`popp=0x10be4 vol_gain=0xffff ch_gain=0x4500 rc=0`) | **Restored** |
| `dmesg`: `va_macro: qcom,dmic-sample-rate dt entry missing` | Present on boot | **`0`** | **Eliminated** |
| `dmesg`: out-of-tree taint lines | `0` (`1` during `B1` `.ko` swap) | **`0`** | Clean |

> Both `KERNEL.735nf` + `.dtb.735nf` (`B2`) and the active daily-driver `7.2.11-nf` (`KERNEL.7211nf.good` + DTB) are preserved on `mmcblk1p88`, and `10.55.0.1` was restored to `7.2.11-nf`.
