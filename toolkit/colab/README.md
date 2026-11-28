# DuoLinux Overnight Reverse-Engineering on Google Colab (GLM)

Run an open-weight **GLM** model on a rented Google Colab GPU to analyze the Duo Lite (`SM6125` / Retroid Pocket Duo Lite) open hardware problems against real upstream kernel, ROCKNIX, and Mesa source code, and export structured Markdown reports + concrete candidate patches for Antigravity to review and test safely.

## Which Colab GPU & Model to Pick

| Colab GPU | VRAM | Recommended Config in Notebook |
|---|---|---|
| **A100 80 GB** | 80 GB | `MODEL_MODE = "auto"` → loads `zai-org/GLM-4.7-Flash` via `vLLM` (BF16/FP8) or `Q8_0` GGUF |
| **A100 40 GB** | 40 GB | `MODEL_MODE = "auto"` → loads `unsloth/GLM-4.7-Flash-GGUF` (`Q4_K_M` / `Q6_K`) with long context via `llama-server` |
| **L4 24 GB** | 24 GB | `MODEL_MODE = "auto"` → loads `unsloth/GLM-4.7-Flash-GGUF` (`*Q4_K_M*.gguf`) via `llama-server` (budget-friendly overnight option) |
| **T4 16 GB** *(free tier)* | 16 GB | Too small for full 30B-class MoE without heavy CPU offload; switch `GGUF_REPO` / `GGUF_FILE_PATTERN` to a smaller model or upgrade runtime to **L4** / **A100** |

> If you want to swap in any other Hugging Face model ID (for example an unrestricted GGUF or Transformers checkpoint), just change `GGUF_REPO` / `GGUF_FILE_PATTERN` or `VLLM_MODEL` in **Cell 2**.

## Step-by-Step Usage

1. Open [Google Colab](https://colab.research.google.com/) and upload `duolinux-glm-research.ipynb`.
2. Go to **Runtime → Change runtime type** and select **L4** (minimum recommended) or **A100**.
3. Optional: add an `HF_TOKEN` secret in Colab's left-hand **Secrets** panel if using gated models or faster Hugging Face downloads.
4. Edit **Cell 2** if you want to customize `DUOLINUX_REPO_URL`, `MODEL_MODE`, or `TRACKS_TO_RUN`, then choose **Runtime → Run all**.
   - **Tip (no laptop sleep needed):** Colab runs in Google's cloud; keeping the browser tab open (or enabling `SAVE_TO_DRIVE = True`) ensures outputs land safely in `/MyDrive/duolinux-colab-findings/`.
5. When it finishes, download `colab-findings.zip` (generated in **Cell 6**, also saved to Google Drive if enabled) and extract it into `out/colab-findings/` in this repo (gitignored).
6. Tell Antigravity `"read out/colab-findings/"` — we can review the concrete findings, check every patch statically in WSL2, and test fixes safely on the Duo Lite one by one.

## Research Tracks Covered (`01`–`05`)

| Output File | Target Problem | Sources Fed to the Model |
|---|---|---|
| `01-aw88166-loudness.md` | Speaker loudness still quiet at 100% (`SPK_L/R=1023`, no `aw_cali` in `persist`) | Linux `7.3.5` `aw88166.c`/`.h`, live regmap dump (`00..0f`), PipeWire LV2 measurements |
| `02-sm6125-interconnect-qnoc.md` | Empty `interconnect_summary` on SM6125 (`qnoc-sm6115` unbound) | Linux `7.3.5` `drivers/interconnect/qcom/` (`icc-rpm*`, `sm6115.c`), `sm6125.dtsi`, `sm61x5-mainline` |
| `03-dmic-clock-lpass.md` | Silent microphone (`va_macro`: `qcom,dmic-sample-rate dt entry missing`) | `lpass-va-macro.c`, `lpass-tx-macro.c`, `sm6125-retroid-pocket-duo-lite.dts`, ROCKNIX `0080` |
| `04-venus-ar50-videocc.md` | Hardware video decode (`venus_gdsc` off; never repeat `AR50_LITE`) | `drivers/media/platform/qcom/venus/`, `videocc-qcs615.c`, `gcc-sm6125.c`, `sc7180.dtsi` |
| `05-mesa-a610-and-dpu-cursor.md` | UI/browser lag (`Mesa 25.0.7`) & top/bottom cursor seam (`3` DRM planes, no cursor plane) | ROCKNIX `0001-freedreno-a610-registers-from-the-stock-blob.patch`, `dpu_hw_catalog` / `dpu_plane.c` |
