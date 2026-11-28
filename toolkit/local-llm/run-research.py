#!/usr/bin/env python3
"""Run multi-track hardware/kernel reverse-engineering against a local OpenAI-compatible LLM.

Endpoint & model resolution order:
  1. --base-url / --model CLI flags
  2. DUO_LLM_BASE_URL / DUO_LLM_MODEL (or OPENAI_BASE_URL / OPENAI_MODEL) env vars
  3. ~/.config/opencode/opencode.jsonc (providers/provider -> settings/options -> baseURL & models)

Never hardcodes Tailscale hostnames, IPs, credentials, or usernames in source or generated reports.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import datetime as dt
import json
import os
import pathlib
import re
import sys
import threading
import time
import urllib.error
import urllib.request
from dataclasses import dataclass
from typing import Any


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
MAX_EST_PROMPT_TOKENS = 180_000
CHARS_PER_TOKEN = 4

SYSTEM_PROMPT = (
    "You are an expert Qualcomm SM6125/SM6115 Linux kernel, ASoC/Q6DSP/AW88166 audio, "
    "Adreno 610 / Freedreno / DPU, and embedded ARM64 bring-up engineer working on the "
    "Retroid Pocket Duo Lite (Qualcomm SM6125, dual display DSI-1 + DP-1 behind WL818S, "
    "two AW88166 mono Class-D amps on I2C0 0x34/0x35, Debian 13 trixie, Linux 7.2.11-nf live "
    "and 7.3.5-nf staged).\n"
    "Rules:\n"
    "1. Cite ONLY exact register addresses, bitfields, file paths, function names, struct fields, "
    "and DT properties actually present in the supplied source files or measured snapshots. "
    "Mark any inference explicitly as [INFERRED].\n"
    "2. Prioritize safe, minimal, reversible tests/patches with exact verification commands and "
    "rollback steps.\n"
    "3. Start your final report with a concise `## Executive Summary` section (3-6 bullets) "
    "followed by deep technical analysis, decoded bitfields/call-paths, and concrete action steps.\n"
    "4. Keep internal thinking concise (under ~4,000 tokens) so plenty of output budget remains "
    "for the final Markdown report."
)


@dataclass(frozen=True)
class TrackSpec:
    track_id: str
    title: str
    goal: str
    files: tuple[str, ...]
    prompts_extra: str


TRACKS: tuple[TrackSpec, ...] = (
    TrackSpec(
        track_id="01-aw88166-loudness-hw-re",
        title="AW88166 & Q6DSP Speaker Loudness Hardware/Firmware Reverse Engineering",
        goal=(
            "Explain why speakers remain quiet on Linux even when PipeWire pushes full-scale 0 dBFS PCM "
            "and AW88166 reg 0x05 is 0x800b (-1.375 dB, profile max), then rank safe hardware/firmware "
            "register/driver/ADSP experiments."
        ),
        files=(
            "docs/SPEAKERS-NEXT.md",
            "_sources/aw88166-live-regmap.txt",
            "_sources/aw88166-acf-header.txt",
            "_sources/aw88166.h",
            "_sources/aw88166.c",
            "_sources/q6asm-dai.c",
            "_sources/q6afe.c",
        ),
        prompts_extra=(
            "Focus carefully on:\n"
            "1) Decode EVERY active bitfield in the live 0-0034 / 0-0035 regmap from docs/SPEAKERS-NEXT.md "
            "(and aw88166-live-regmap.txt if present) against aw88166.h & aw88166.c:\n"
            "   - 0x04 SYSCTRL = 0x5644, 0x05 SYSCTRL2 = 0x800b, 0x06 I2SCTRL1 = 0x0808/0x0408, "
            "0x07 I2SCTRL2 = 0x0010, 0x08 I2SCTRL3 = 0x3e08/0x2e08\n"
            "   - 0x09..0x0f DACCFG1..7 = 99ab 0030 01e0 1c64 001b 2a05 7405\n"
            "   - 0x20 HAGCST = 0x0513, 0x21 VBAT = 0x02fc/0x02fe, 0x23 PVDD_REG = 0x027c/0x0276\n"
            "   - 0x40=0x9b6a, 0x41=0x4600, 0x47 DSPCFG=0x00a0, 0x4a DSPVCALB=0x1000, 0x4b CRCCTRL=0x05c4\n"
            "   - 0x60..0x64 BSTCTRL1..5 = 1c1a 5b79 6440 f004 8098\n"
            "   Calculate PVDD voltage vs VBAT, boost current/voltage headroom, PGA/Class-D analog gain, "
            "and check whether internal AW88166 DSP / limiter / HAGC / ACF profile throttles output.\n"
            "2) Inspect q6asm-dai.c and q6afe.c to determine what Q6DSP PRI_MI2S_RX / ASM stream volume or "
            "gain commands exist in mainline qdsp6, whether ASM master/stream gain defaults below unity, "
            "and what would differ vs stock Android's ADSP/ACDB/audioreach path.\n"
            "3) Produce an ordered table of reversible, speaker-safe hardware/driver/ACF experiments "
            "(explicitly warning about any thermal/DC/excursion risk) + exact commands to verify real gain."
        ),
    ),
    TrackSpec(
        track_id="02-kernel-7.3.5-audio-dma-stall",
        title="Linux 7.3.5-nf MultiMedia1 Q6DSP Audio DMA Stall Root Cause",
        goal=(
            "Find why 7.3.5-nf boots cleanly on all non-audio subsystems but MultiMedia1 PCM playback "
            "stalls in `state: RUNNING` with `hw_ptr` frozen at 480-960 frames forever while 7.2.11-nf plays cleanly."
        ),
        files=(
            "docs/STATE.md",
            "docs/COMMUNITY-LIBRARY.md",
            "_sources/q6afe.c",
            "_sources/q6asm-dai.c",
            "_sources/sm8250.c",
            "_sources/lpass-va-macro.c",
            "_sources/lpass-tx-macro.c",
            "kernel/patches/7.2.11/0034-rk-0037-ASoC-qcom-sm8250-constrain-BE-format-to-S16_.patch",
            "kernel/patches/7.2.11/0035-rk-0041-ASoC-qcom-qdsp6-q6afe-fix-clk-vote-response-.patch",
            "kernel/patches/7.2.11/0036-rk-0042-ASoC-qcom-sm8250-apply-codec_fmt-to-all-code.patch",
            "kernel/patches/7.2.11/0037-rk-0044-ASoC-qcom-sm8250-add-QUATERNARY_MI2S_RX-case.patch",
            "kernel/patches/7.2.11/0038-rk-0045-ASoC-qcom-sm8250-shut-down-MI2S-AFE-port-clo.patch",
            "kernel/patches/7.2.11/0070-rk-0080-ASoC-lpass-macro-soundwire-qcom-let-audio-pa.patch",
            "_sources/rocknix-7.3.5-patches/0037-ASoC-qcom-sm8250-constrain-BE-format-to-S16_LE.patch",
            "_sources/rocknix-7.3.5-patches/0042-ASoC-qcom-sm8250-apply-codec_fmt-to-all-codec-DAIs.patch",
            "_sources/rocknix-7.3.5-patches/0044-ASoC-qcom-sm8250-add-QUATERNARY_MI2S_RX-case.patch",
            "_sources/rocknix-7.3.5-patches/0045-ASoC-qcom-sm8250-shut-down-MI2S-AFE-port-clocks.patch",
            "_sources/rocknix-7.3.5-patches/0080-ASoC-lpass-macro-soundwire-qcom-let-audio-path-power-down.patch",
        ),
        prompts_extra=(
            "Observed failure on 7.3.5-nf:\n"
            "- `/proc/asound/card0/pcm0p/sub0/status` stays `state: RUNNING`, `hw_ptr: 480` or `960` "
            "for >115s; `pw-play` times out (`rc=124`), `aplay -D hw:0,0` hangs, `pw-top` shows `QUANT=0`.\n"
            "- `7.3.5` `q6afe.c` already includes `vote_result`, and ROCKNIX updated `0080-ASoC-lpass-macro-soundwire-qcom-let-audio-path-power-down.patch`.\n"
            "Trace the full PCM trigger -> q6asm write/ELP/EOS/period callback + AFE PRI_MI2S_RX clock/DAI startup "
            "+ LPASS macro PM runtime path across 7.2.11 patches vs 7.3.5 code & patches, pinpoint the exact "
            "bugs/regressions causing AFE/ASM not to consume period #2, and write a surgical diff + test commands."
        ),
    ),
    TrackSpec(
        track_id="03-sm6125-interconnect-qnoc",
        title="SM6125 Interconnect (qnoc) & DDR/BIMC Bandwidth Scaling",
        goal=(
            "Determine why `/sys/kernel/debug/interconnect/interconnect_summary` is completely empty on SM6125 "
            "and design the minimal safe driver + DT changes for DDR/BIMC/SNOC/MNOC scaling."
        ),
        files=(
            "docs/PERFORMANCE.md",
            "_sources/sm6115.c",
            "_sources/icc-rpm.c",
            "_sources/sm6125.dtsi",
            "_sources/sm6125-retroid-pocket-duo-lite.dts",
            "kernel/patches/7.2.11/0071-rk-0081-interconnect-qcom-icc-rpm-skip-unchanged-ban.patch",
            "_sources/rocknix-7.3.5-patches/0081-interconnect-qcom-icc-rpm-skip-unchanged-bandwidth-requests.patch",
        ),
        prompts_extra=(
            "Check `sm6115.c` compatibles, node/master/slave IDs, `icc-rpm.c` registration, and `sm6125.dtsi` "
            "interconnect providers/consumers. Identify whether SM6125 needs SM6125 RPM bus IDs/compatibles or "
            "missing DT nodes/clocks, and warn against any RPM panic risks."
        ),
    ),
    TrackSpec(
        track_id="04-dmic-clock-lpass",
        title="Built-in Microphone DMIC Clock & LPASS VA/TX Macro Bring-Up",
        goal=(
            "Trace why `va_macro` logs `qcom,dmic-sample-rate dt entry missing` and DMIC capture records zero/no clock."
        ),
        files=(
            "docs/MICROPHONE.md",
            "_sources/lpass-va-macro.c",
            "_sources/lpass-tx-macro.c",
            "_sources/sm6125-retroid-pocket-duo-lite.dts",
            "_sources/sm6125.dtsi",
            "_sources/sm8250.c",
        ),
        prompts_extra=(
            "Trace how `lpass-va-macro.c` and `lpass-tx-macro.c` parse `qcom,dmic-sample-rate`, configure "
            "DMIC dividers/pinmux/clocks, and interact with Q6AFE VA/TX macro routing. Specify exact safe "
            "DT property tests and any missing mainline clock-enable sequence."
        ),
    ),
    TrackSpec(
        track_id="05-venus-ar50-videocc",
        title="SM6125 Venus AR50 Hardware Video Power/Clock Bring-Up",
        goal=(
            "Identify the safe AR50 + videocc-sm6125 + GCC clock/IOMMU/memory sequence so `venus_gdsc` powers up "
            "without wedging the bus."
        ),
        files=(
            "docs/HELP-WANTED.md",
            "docs/STATE.md",
            "_sources/venus-core.c",
            "_sources/videocc-qcs615.c",
            "_sources/gcc-sm6125.c",
            "_sources/sc7180.dtsi",
            "_sources/sm6125.dtsi",
        ),
        prompts_extra=(
            "HARD SAFETY CONSTRAINT: NEVER suggest `VPU_VERSION_AR50_LITE` or `qcom/venus-6.0/venus.mbn` "
            "(proven to hard-wedge SM6125 on coldplug).\n"
            "Focus strictly on `AR50` resource set + `videocc-sm6125` branch clock (`VIDEO_CC_VENUS_CTL_CORE_CLK`, "
            "not just RCG) + GCC video bus clocks (`gcc-sm6125.c`) + extracting `iommus` SIDs and `pil_video_mem` "
            "from stock Android DTB."
        ),
    ),
    TrackSpec(
        track_id="06-mesa-a610-and-dpu-cursor",
        title="Mesa 26.2 + Adreno 610 Register Table & Dual-Screen DPU Cursor Seam Stutter",
        goal=(
            "Design (a) a safe Debian 13 trixie Mesa 26.2.x build/packaging plan OR a clean backport of "
            "ROCKNIX's Adreno 610 register patch onto Debian trixie Mesa 25.0.7, and (b) evaluate SM6125 "
            "DPU 5.4 cursor plane / SmartDMA / KWin dual-panel seam stutter mitigations."
        ),
        files=(
            "docs/PERFORMANCE.md",
            "docs/CPU-GPU.md",
            "_sources/0001-freedreno-a610-registers-from-the-stock-blob.patch",
            "_sources/dpu_5_4_sm6125.h",
            "_sources/dpu_6_3_sm6115.h",
            "_sources/dpu_plane.c",
            "kernel/patches/7.2.11/0076-rk-0207-drm-msm-dpu-enable-smart-dma-on-sm6115.patch.patch",
            "_sources/rocknix-7.3.5-patches/0207-drm-msm-dpu-enable-smart-dma-on-sm6115.patch",
        ),
        prompts_extra=(
            "Measured desktop state: DPU reports 3 planes (`plane-0`/`1`/`2`) and zero dedicated DRM `CURSOR` "
            "plane; `DSI-1` is 60.000 Hz while `DP-1` is 59.983 Hz (`Adaptive Sync: incapable`); two Plasma "
            "panels sit back-to-back across `y = 675` at 1.6x fractional scaling.\n"
            "Assess (1) which `dpu_5_4_sm6125.h` / `dpu_6_3_sm6115.h` SSPP planes can safely act as cursor/SmartDMA, "
            "(2) KWin/Plasma zero-rebuild mitigations, and (3) explicitly compare cleanly backporting "
            "`0001-freedreno-a610-registers-from-the-stock-blob.patch` onto Debian trixie `Mesa 25.0.7` vs "
            "building/packaging `Mesa 26.2.x` in `/opt/mesa-26` without breaking system packages."
        ),
    ),
    TrackSpec(
        track_id="07-wifi-5ghz-ath10k-regdb",
        title="WCN3990 5 GHz Wi-Fi, wireless-regdb, and ath10k Firmware Workarounds",
        goal=(
            "Determine why 5 GHz Wi-Fi linked at unusable rates (forcing `wlan0` onto 2.4 GHz `band=bg`) "
            "with `regulatory.db` missing (`-2`), and compare ROCKNIX + sm61x5-mainline `ath10k` patches."
        ),
        files=(
            "docs/STATE.md",
            "docs/PERFORMANCE.md",
            "_sources/sm61x5-ath10k-a072bc448.patch",
            "_sources/sm61x5-ath10k-ad94c39ec.patch",
            "_sources/rocknix-7.3.5-patches/0078-wifi-ath10k-wcn3990-firmware-workarounds.patch",
            "_sources/rocknix-7.3.5-patches/0079-wifi-ath10k-wcn3990-defer-sta-vdev-start-until-peer.patch",
            "_sources/ath10k-thermal.c",
            "_sources/ath10k-snoc.c",
            "_sources/sm6125.dtsi",
            "_sources/sm6125-retroid-pocket-duo-lite.dts",
        ),
        prompts_extra=(
            "Trace WCN3990 (`ath10k_snoc`) 5 GHz scan/TX/rate/power failure modes:\n"
            "1) Compare `0078-wifi-ath10k-wcn3990-firmware-workarounds.patch` and `0079-...defer-sta-vdev-start-until-peer.patch` "
            "against `sm61x5-mainline` `a072bc448` (force 5 GHz passive scan on WCN3990) and `ad94c39ec` (skip quiet mode).\n"
            "2) Separate userspace (`wireless-regdb` / CRDA / NetworkManager `band=bg` pin) from kernel `ath10k` fixes.\n"
            "3) Produce an ordered, safe A/B test plan (preserving `wlan0` SSH/Tailscale recovery)."
        ),
    ),
    TrackSpec(
        track_id="08-panel-refresh-clocks-sync",
        title="Unsynchronized Panel Refresh Clocks (DSI-1 60.000 Hz vs DP-1 59.983 Hz)",
        goal=(
            "Compute the exact pixel-clock / timing mismatch between `DSI-1` (`1080x1920`) and `DP-1` "
            "(`1280x960` via `wl818s` + `dispcc-sm6125`) and design safe porch/clock alignment options."
        ),
        files=(
            "docs/PERFORMANCE.md",
            "_sources/rocknix-7.3.5-patches/0060-gpu-drm-panel-hx83112a-add-retroid-pocket-duo-lite.patch",
            "_sources/rocknix-7.3.5-patches/0068-drm-msm-dp-add-sm6125-displayport-controller.patch",
            "_sources/rocknix-7.3.5-patches/0071-drm-panel-add-retroid-pocket-duo-lite-bottom-panel.patch",
            "_sources/rocknix-7.3.5-patches/0072-drm-bridge-add-wl818s-dp-to-mipi-bridge.patch",
            "_sources/rocknix-7.3.5-patches/0073-clk-qcom-dispcc-sm6125-fix-dp-link-clock-frequency-table.patch",
            "_sources/sm6125-retroid-pocket-duo-lite.dts",
        ),
        prompts_extra=(
            "Focus on:\n"
            "1) Exact `clock`, `hdisplay`/`hsync`/`htotal`, and `vdisplay`/`vsync`/`vtotal` math for both top "
            "(`hx83112a`, `DSI-1`, 60.000 Hz) and bottom (`wl818s` / `DP-1`, 59.983 Hz) panels.\n"
            "2) Why a ~17 mHz (0.017 Hz) vblank beat happens (`~59s` phase drift / periodic frame stutter when dragging windows or moving the software cursor across the `y = 675` seam under KWin composite).\n"
            "3) Safe porch adjustments (`vfp`/`hfp` tweaks within panel tolerances) or DP/DSI clock tweaks to lock both panels to the exact same rational vblank rate without risking blank/out-of-sync panels."
        ),
    ),
)


def strip_jsonc(raw: str) -> str:
    """Remove // line comments, /* */ block comments (outside strings), and trailing commas."""
    out: list[str] = []
    i = 0
    n = len(raw)
    in_str = False
    escape = False
    while i < n:
        ch = raw[i]
        nxt = raw[i + 1] if i + 1 < n else ""
        if in_str:
            out.append(ch)
            if escape:
                escape = False
            elif ch == "\\":
                escape = True
            elif ch == '"':
                in_str = False
            i += 1
            continue
        if ch == '"':
            in_str = True
            out.append(ch)
            i += 1
        elif ch == "/" and nxt == "/":
            i += 2
            while i < n and raw[i] not in ("\r", "\n"):
                i += 1
        elif ch == "/" and nxt == "*":
            i += 2
            while i + 1 < n and not (raw[i] == "*" and raw[i + 1] == "/"):
                i += 1
            i += 2
        else:
            out.append(ch)
            i += 1
    no_comments = "".join(out)
    # Remove trailing commas before } or ] (iterate in case of nested structures)
    prev = None
    cleaned = no_comments
    while prev != cleaned:
        prev = cleaned
        cleaned = re.sub(r",(\s*[}\]])", r"\1", cleaned)
    return cleaned


def discover_opencode_endpoint(provider_filter: str | None = None) -> tuple[str | None, str | None, str | None]:
    """Read OpenCode config dynamically at runtime. Returns (base_url, model_id, provider_name)."""
    candidates = [
        pathlib.Path.home() / ".config" / "opencode" / "opencode.jsonc",
        pathlib.Path.home() / ".config" / "opencode" / "opencode.json",
    ]
    for cfg_path in candidates:
        if not cfg_path.is_file():
            continue
        try:
            data = json.loads(strip_jsonc(cfg_path.read_text(encoding="utf-8")))
        except Exception:
            continue
        providers = data.get("providers") or data.get("provider") or {}
        if not isinstance(providers, dict):
            continue
        for prov_name, prov_cfg in providers.items():
            if provider_filter and prov_name != provider_filter:
                continue
            if not isinstance(prov_cfg, dict):
                continue
            opts = prov_cfg.get("settings") or prov_cfg.get("options") or {}
            base_url = opts.get("baseURL") or opts.get("baseUrl") or opts.get("base_url")
            models = prov_cfg.get("models") or {}
            model_id = next(iter(models.keys()), None) if isinstance(models, dict) else None
            if base_url:
                return str(base_url).rstrip("/"), model_id, prov_name
    return None, None, None


def resolve_endpoint(args: argparse.Namespace) -> tuple[str, str, str]:
    """Resolve (base_url, model_id, source_label) from CLI -> env -> OpenCode config."""
    cfg_url, cfg_model, cfg_prov = discover_opencode_endpoint(args.provider)
    base_url = (
        args.base_url
        or os.environ.get("DUO_LLM_BASE_URL")
        or os.environ.get("OPENAI_BASE_URL")
        or cfg_url
    )
    model_id = (
        args.model
        or os.environ.get("DUO_LLM_MODEL")
        or os.environ.get("OPENAI_MODEL")
        or cfg_model
    )
    if not base_url:
        raise RuntimeError(
            "No LLM base URL configured. Pass --base-url, set DUO_LLM_BASE_URL, "
            "or configure ~/.config/opencode/opencode.jsonc."
        )
    if not model_id:
        raise RuntimeError(
            "No LLM model ID configured. Pass --model, set DUO_LLM_MODEL, "
            "or define a model in ~/.config/opencode/opencode.jsonc."
        )
    source = (
        "cli"
        if args.base_url
        else ("env" if (os.environ.get("DUO_LLM_BASE_URL") or os.environ.get("OPENAI_BASE_URL")) else f"opencode:{cfg_prov}")
    )
    return base_url.rstrip("/"), model_id, source


def resolve_track_files(track: TrackSpec, sources_dir: pathlib.Path) -> list[tuple[str, pathlib.Path]]:
    resolved: list[tuple[str, pathlib.Path]] = []
    for rel in track.files:
        if rel.startswith("_sources/"):
            p = sources_dir / rel[len("_sources/"):]
        else:
            p = REPO_ROOT / rel
        if p.is_file():
            resolved.append((rel, p))
    return resolved


def build_track_prompt(track: TrackSpec, sources_dir: pathlib.Path) -> tuple[str, list[str], int]:
    """Assemble prompt text for a track, keeping total estimated tokens <= MAX_EST_PROMPT_TOKENS."""
    header = (
        f"# Research Track: {track.track_id} — {track.title}\n\n"
        f"## Goal\n{track.goal}\n\n"
        f"## Specific Questions & Deliverables\n{track.prompts_extra}\n\n"
        "## Provided Repository Docs, Regmap Snapshots & Kernel/Patch Sources\n"
    )
    resolved = resolve_track_files(track, sources_dir)
    if not resolved:
        raise FileNotFoundError(f"No input files found for track {track.track_id} (sources_dir={sources_dir})")

    chunks: list[tuple[str, str]] = []
    missing = [rel for rel in track.files if rel not in {r for r, _ in resolved}]
    for rel, path in resolved:
        text = path.read_text(encoding="utf-8", errors="replace")
        chunks.append((rel, text))

    def render(items: list[tuple[str, str]]) -> str:
        parts = [header]
        if missing:
            parts.append(f"(Optional context files not present on disk: {', '.join(missing)})\n\n")
        for rel, content in items:
            parts.append(f"### FILE: `{rel}` ({len(content)} chars)\n```text\n{content}\n```\n\n")
        return "".join(parts)

    prompt = render(chunks)
    est_tokens = len(prompt) // CHARS_PER_TOKEN
    if est_tokens > MAX_EST_PROMPT_TOKENS:
        # Proportionally cap only the largest source files if ever needed.
        budget_chars = MAX_EST_PROMPT_TOKENS * CHARS_PER_TOKEN - len(header) - 4096
        total_file_chars = sum(len(c) for _, c in chunks)
        capped: list[tuple[str, str]] = []
        for rel, content in chunks:
            share = max(8000, int(budget_chars * (len(content) / max(1, total_file_chars))))
            if len(content) > share:
                keep = content[:share]
                content = f"{keep}\n\n... [TRUNCATED to {share}/{len(content)} chars to fit context budget] ..."
            capped.append((rel, content))
        prompt = render(capped)
        est_tokens = len(prompt) // CHARS_PER_TOKEN

    return prompt, [rel for rel, _ in resolved], est_tokens


def http_json(url: str, payload: dict[str, Any] | None = None, timeout: int = 30) -> dict[str, Any]:
    headers = {"Accept": "application/json"}
    api_key = os.environ.get("DUO_LLM_API_KEY") or os.environ.get("OPENAI_API_KEY")
    if api_key:
        headers["Authorization"] = f"Bearer {api_key}"
    data_bytes = None
    if payload is not None:
        headers["Content-Type"] = "application/json"
        data_bytes = json.dumps(payload).encode("utf-8")
    req = urllib.request.Request(url, data=data_bytes, headers=headers, method="POST" if data_bytes else "GET")
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return json.loads(resp.read().decode("utf-8", errors="replace"))


def extract_exec_summary(report_body: str) -> str:
    m = re.search(r"^##\s+Executive Summary\s*\n(.*?)(?=\n##\s|\Z)", report_body, flags=re.S | re.M)
    if m:
        lines = [ln.rstrip() for ln in m.group(1).strip().splitlines()[:8]]
        return "\n".join(lines)
    lines = [ln.rstrip() for ln in report_body.strip().splitlines() if ln.strip()][:6]
    return "\n".join(lines)


def write_summary(out_dir: pathlib.Path, results: dict[str, dict[str, Any]], model_id: str) -> None:
    lines = [
        "# DuoLinux Local LLM Hardware/Kernel Research Summary",
        "",
        f"- **Updated (UTC):** {dt.datetime.now(dt.timezone.utc).strftime('%Y-%m-%d %H:%M:%S UTC')}",
        f"- **Model:** `{model_id}`",
        "",
        "| Track | Status | Elapsed | Usage (prompt -> completion) | Report |",
        "|---|---|---|---|---|",
    ]
    for track in TRACKS:
        info = results.get(track.track_id)
        report_file = out_dir / f"{track.track_id}.md"
        if info:
            status = info["status"]
            elapsed = f"{info.get('elapsed_s', 0):.1f}s" if info.get("elapsed_s") is not None else "-"
            usage = f"{info.get('prompt_tokens', '-')} -> {info.get('completion_tokens', '-')}"
        elif report_file.is_file() and report_file.stat().st_size > 500:
            status = "existing"
            elapsed = "-"
            usage = "-"
        else:
            status = "pending"
            elapsed = "-"
            usage = "-"
        link = f"[{track.track_id}.md]({track.track_id}.md)" if report_file.is_file() else "-"
        lines.append(f"| `{track.track_id}` | {status} | {elapsed} | {usage} | {link} |")

    lines.append("")
    lines.append("## Highlights per Completed Track")
    lines.append("")
    for track in TRACKS:
        report_file = out_dir / f"{track.track_id}.md"
        if not report_file.is_file() or report_file.stat().st_size <= 500:
            continue
        raw = report_file.read_text(encoding="utf-8", errors="replace")
        # Strip metadata header before first horizontal rule if present
        body = raw.split("\n---\n", 1)[-1]
        lines.append(f"### `{track.track_id}` — {track.title}")
        lines.append("")
        lines.append(extract_exec_summary(body))
        lines.append("")

    (out_dir / "SUMMARY.md").write_text("\n".join(lines), encoding="utf-8")


def run_check(base_url: str, model_id: str, source: str, selected: list[TrackSpec], sources_dir: pathlib.Path) -> int:
    print(f"Endpoint source: {source} (model={model_id})")
    try:
        models_resp = http_json(f"{base_url}/models", timeout=15)
        avail = [m.get("id") for m in models_resp.get("data", []) if isinstance(m, dict)]
        print(f"Server reachable (/models OK); available models: {avail}")
        if avail and model_id not in avail:
            print(f"WARNING: requested model '{model_id}' not in /models list", file=sys.stderr)
    except Exception as exc:
        print(f"ERROR reaching /models: {exc}", file=sys.stderr)
        return 1

    print("\nTrack preflight:")
    all_ok = True
    for t in selected:
        try:
            _, used_files, est_toks = build_track_prompt(t, sources_dir)
            print(f"  - {t.track_id}: {len(used_files)}/{len(t.files)} files, ~{est_toks:,} est tokens")
            if est_toks > 220_000:
                print(f"    WARNING: exceeds 220k token budget", file=sys.stderr)
                all_ok = False
        except Exception as exc:
            print(f"  - {t.track_id}: ERROR {exc}", file=sys.stderr)
            all_ok = False
    return 0 if all_ok else 1


def log_line(log_path: pathlib.Path, msg: str) -> None:
    stamp = dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")
    line = f"[{stamp}] {msg}"
    print(line, flush=True)
    with log_path.open("a", encoding="utf-8") as fh:
        fh.write(line + "\n")


def main() -> int:
    parser = argparse.ArgumentParser(description="Run local LLM reverse-engineering tracks for DuoLinux.")
    parser.add_argument("--base-url", help="OpenAI-compatible base URL ending in /v1")
    parser.add_argument("--model", help="Model ID exposed by the endpoint")
    parser.add_argument("--provider", help="Provider key inside ~/.config/opencode/opencode.jsonc")
    parser.add_argument("--tracks", default="01,02,03,04,05,06,07,08", help="Comma-separated track prefixes or full IDs")
    parser.add_argument("--sources-dir", type=pathlib.Path, default=REPO_ROOT / "out" / "llm-findings" / "_sources")
    parser.add_argument("--out-dir", type=pathlib.Path, default=REPO_ROOT / "out" / "llm-findings")
    parser.add_argument("--concurrency", type=int, default=0, help="Parallel slots to use (default: 1 for single track, else 2)")
    parser.add_argument("--max-tokens", type=int, default=32768)
    parser.add_argument("--temperature", type=float, default=0.7)
    parser.add_argument("--reasoning-budget", type=int, default=8192, help="CoT token budget (0 disables)")
    parser.add_argument("--timeout", type=int, default=1800)
    parser.add_argument("--skip-existing", action="store_true", help="Skip tracks whose .md output already exists (>500B)")
    parser.add_argument("--check", action="store_true", help="Check /models reachability and token budgets without running inference")
    args = parser.parse_args()

    want = [s.strip() for s in args.tracks.split(",") if s.strip()]
    selected = [t for t in TRACKS if any(t.track_id == w or t.track_id.startswith(f"{w}-") or t.track_id.startswith(w) for w in want)]
    if not selected:
        print(f"No tracks matched --tracks={args.tracks}", file=sys.stderr)
        return 2

    try:
        base_url, model_id, source = resolve_endpoint(args)
    except Exception as exc:
        print(f"Configuration error: {exc}", file=sys.stderr)
        return 2

    if args.check:
        return run_check(base_url, model_id, source, selected, args.sources_dir)

    workers = args.concurrency if args.concurrency > 0 else (1 if len(selected) == 1 else 2)
    out_dir: pathlib.Path = args.out_dir
    reasoning_dir = out_dir / "_reasoning"
    locks_dir = out_dir / ".locks"
    out_dir.mkdir(parents=True, exist_ok=True)
    reasoning_dir.mkdir(parents=True, exist_ok=True)
    locks_dir.mkdir(parents=True, exist_ok=True)
    log_path = out_dir / "run.log"

    state_lock = threading.Lock()
    results: dict[str, dict[str, Any]] = {}
    total = len(selected)

    def safe_log(msg: str) -> None:
        with state_lock:
            log_line(log_path, msg)

    def run_one(idx: int, track: TrackSpec) -> bool:
        out_file = out_dir / f"{track.track_id}.md"
        if args.skip_existing and out_file.is_file() and out_file.stat().st_size > 500:
            with state_lock:
                results[track.track_id] = {"status": "skipped-existing"}
                write_summary(out_dir, results, model_id)
            safe_log(f"[{idx}/{total}] Skipping existing {track.track_id}")
            return True

        lock_path = locks_dir / f"{track.track_id}.lock"
        try:
            fd = os.open(lock_path, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
            os.write(fd, f"{os.getpid()}\n".encode("ascii"))
            os.close(fd)
        except FileExistsError:
            safe_log(f"[{idx}/{total}] Skipping {track.track_id} (locked by active worker)")
            return True

        try:
            prompt, used_files, est_toks = build_track_prompt(track, args.sources_dir)
            safe_log(
                f"[{idx}/{total}] Running {track.track_id} ({len(used_files)} files, ~{est_toks:,} est prompt tokens)..."
            )
            payload: dict[str, Any] = {
                "model": model_id,
                "temperature": args.temperature,
                "top_p": 0.95,
                "max_tokens": args.max_tokens,
                "messages": [
                    {"role": "system", "content": SYSTEM_PROMPT},
                    {"role": "user", "content": prompt},
                ],
            }
            if args.reasoning_budget > 0:
                payload["reasoning_budget"] = args.reasoning_budget

            t0 = time.monotonic()
            resp: dict[str, Any] | None = None
            last_err: Exception | None = None
            for attempt in range(1, 3):
                try:
                    resp = http_json(f"{base_url}/chat/completions", payload=payload, timeout=args.timeout)
                    break
                except (urllib.error.URLError, TimeoutError, OSError, json.JSONDecodeError) as exc:
                    last_err = exc
                    if attempt == 1:
                        safe_log(
                            f"[{idx}/{total}] Transient error on attempt 1 for {track.track_id}: {exc}; retrying in 10s"
                        )
                        time.sleep(10)

            if resp is None:
                elapsed = time.monotonic() - t0
                safe_log(f"[{idx}/{total}] FAILED {track.track_id} after {elapsed:.1f}s: {last_err}")
                with state_lock:
                    results[track.track_id] = {"status": f"failed ({last_err})", "elapsed_s": elapsed}
                    write_summary(out_dir, results, model_id)
                return False

            choice = (resp.get("choices") or [{}])[0]
            msg = choice.get("message") or {}
            content = (msg.get("content") or "").strip()
            reasoning = (msg.get("reasoning_content") or msg.get("reasoning") or "").strip()
            usage = resp.get("usage") or {}
            p_tok = usage.get("prompt_tokens", est_toks)
            c_tok = usage.get("completion_tokens", len(content) // CHARS_PER_TOKEN)
            finish_reason = str(choice.get("finish_reason") or "")

            if reasoning:
                (reasoning_dir / f"{track.track_id}.reasoning.md").write_text(
                    f"# Reasoning Trace: {track.track_id}\n\n{reasoning}\n", encoding="utf-8"
                )

            if not content and reasoning and finish_reason == "length":
                safe_log(
                    f"[{idx}/{total}] {track.track_id} hit length during thinking ({c_tok} toks); running concise recovery pass..."
                )
                rec_payload: dict[str, Any] = {
                    "model": model_id,
                    "temperature": args.temperature,
                    "top_p": 0.95,
                    "max_tokens": args.max_tokens,
                    "messages": [
                        {"role": "system", "content": SYSTEM_PROMPT},
                        {
                            "role": "user",
                            "content": (
                                "Your previous response hit the token limit during internal reasoning before emitting "
                                "the final report. Emit ONLY the final structured Markdown report answering the original task, "
                                "starting with `## Executive Summary`. Do NOT perform extra lengthy thinking.\n\n"
                                f"### Original Task Excerpt\n```text\n{prompt[:2500]}\n```\n\n"
                                f"### Draft Notes (start + tail)\n```text\n{reasoning[:6000]}\n\n...\n\n{reasoning[-10000:]}\n```"
                            ),
                        },
                    ],
                }
                if args.reasoning_budget > 0:
                    rec_payload["reasoning_budget"] = 256
                try:
                    rec_resp = http_json(f"{base_url}/chat/completions", payload=rec_payload, timeout=args.timeout)
                    rec_choice = (rec_resp.get("choices") or [{}])[0]
                    rec_msg = rec_choice.get("message") or {}
                    content = (rec_msg.get("content") or "").strip()
                    rec_reasoning = (rec_msg.get("reasoning_content") or rec_msg.get("reasoning") or "").strip()
                    rec_usage = rec_resp.get("usage") or {}
                    c_tok += int(rec_usage.get("completion_tokens", 0))
                    finish_reason = str(rec_choice.get("finish_reason") or finish_reason)
                    if rec_reasoning:
                        (reasoning_dir / f"{track.track_id}.reasoning.md").write_text(
                            f"# Reasoning Trace: {track.track_id}\n\n{reasoning}\n\n---\n\n[Recovery Reasoning]\n{rec_reasoning}\n",
                            encoding="utf-8",
                        )
                except Exception as rec_exc:
                    safe_log(f"[{idx}/{total}] Recovery pass error for {track.track_id}: {rec_exc}")

            elapsed = time.monotonic() - t0
            if not content:
                safe_log(
                    f"[{idx}/{total}] EMPTY content for {track.track_id} (finish_reason={finish_reason})"
                )
                with state_lock:
                    results[track.track_id] = {
                        "status": "empty",
                        "elapsed_s": elapsed,
                        "prompt_tokens": p_tok,
                        "completion_tokens": c_tok,
                    }
                    write_summary(out_dir, results, model_id)
                return False

            ts_utc = dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")
            header = (
                f"# {track.track_id}: {track.title}\n\n"
                f"- **Model:** `{model_id}`\n"
                f"- **Timestamp (UTC):** {ts_utc}\n"
                f"- **Elapsed:** {elapsed:.1f}s\n"
                f"- **Tokens:** prompt={p_tok}, completion={c_tok}\n"
                f"- **Inputs ({len(used_files)}):** {', '.join(f'`{f}`' for f in used_files)}\n\n"
                f"---\n\n"
            )
            out_file.write_text(header + content + "\n", encoding="utf-8")

            with state_lock:
                results[track.track_id] = {
                    "status": "done",
                    "elapsed_s": elapsed,
                    "prompt_tokens": p_tok,
                    "completion_tokens": c_tok,
                }
                write_summary(out_dir, results, model_id)
            safe_log(
                f"[{idx}/{total}] Finished {track.track_id} in {elapsed:.1f}s (prompt={p_tok}, completion={c_tok})"
            )
            return True
        finally:
            try:
                lock_path.unlink(missing_ok=True)
            except OSError:
                pass

    safe_log(f"Starting local LLM batch ({total} tracks, concurrency={workers}, model={model_id}, source={source})")
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
        outcomes = list(pool.map(lambda pair: run_one(pair[0], pair[1]), enumerate(selected, start=1)))
    failures = sum(1 for ok in outcomes if not ok)
    safe_log(f"Batch complete ({total - failures}/{total} succeeded)")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
