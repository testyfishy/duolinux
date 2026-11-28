# Local OpenAI-Compatible LLM Research Runner

Automated multi-track hardware/kernel reverse-engineering runner for DuoLinux. It sends repository specs, regmap snapshots, and kernel/patch sources to a local or tailnet OpenAI-compatible inference server and writes structured Markdown reports incrementally to gitignored `out/llm-findings/`.

## Endpoint discovery (no hardcoded hosts)

`run-research.py` resolves the server URL and model ID in this order:
1. `--base-url` and `--model` CLI arguments
2. `DUO_LLM_BASE_URL` / `DUO_LLM_MODEL` (or `OPENAI_BASE_URL` / `OPENAI_MODEL`) environment variables
3. `~/.config/opencode/opencode.jsonc` (reads the configured provider `baseURL` and first listed model ID; filter with `--provider <name>` if needed)

## Tracks

| Track ID | Focus |
|---|---|
| `01-aw88166-loudness-hw-re` | Decode live AW88166 regmap (`0x04–0x0f`, `0x20–0x23`, `0x40–0x4b`, `0x60–0x64`), boost/DSP/analog gain, and `q6asm` `PRI_MI2S_RX` path |
| `02-kernel-7.3.5-audio-dma-stall` | Diagnose why `MultiMedia1` stalls at `hw_ptr = 480–960` on `7.3.5-nf` while `7.2.11-nf` plays cleanly |
| `03-sm6125-interconnect-qnoc` | Diagnose empty `/sys/kernel/debug/interconnect/interconnect_summary` and plan SM6125 DDR/BIMC/SNOC/MNOC scaling |
| `04-dmic-clock-lpass` | Trace `va_macro` / `tx_macro` PDM clocks (`qcom,dmic-sample-rate`) vs vendor `bolero_dmic_clk_enable` |
| `05-venus-ar50-videocc` | Plan `AR50` + `videocc-sm6125` + Android SIDs/memory carveout (strictly excluding `AR50_LITE`) |
| `06-mesa-a610-and-dpu-cursor` | Plan Debian trixie Mesa `26.2.x` / A610 register backport and analyze DPU 5.4 cursor/SmartDMA seam stutter |
| `07-wifi-5ghz-ath10k-regdb` | Compare WCN3990 `ath10k` 5 GHz workarounds and `wireless-regdb` steps |
| `08-panel-refresh-clocks-sync` | Analyze `DSI-1` `60.000 Hz` vs `DP-1` `59.983 Hz` clock math and porch sync options |

## Usage

```powershell
# Preflight: verify /v1/models reachability and token budgets (no inference calls)
python toolkit/local-llm/run-research.py --check

# Run all 8 tracks across 2 parallel slots (uses .locks/ + incremental SUMMARY.md)
python -u toolkit/local-llm/run-research.py --concurrency 2 --skip-existing

# Run only speaker loudness and 7.3.5 audio DMA stall tracks
python -u toolkit/local-llm/run-research.py --tracks 01,02 --concurrency 2
```

Outputs:
- `out/llm-findings/SUMMARY.md` — live status & executive summaries (updated after each track)
- `out/llm-findings/<track-id>.md` — full Markdown report per track
- `out/llm-findings/_reasoning/<track-id>.reasoning.md` — separated reasoning traces (if returned by the model)
- `out/llm-findings/run.log` — timestamped execution log
