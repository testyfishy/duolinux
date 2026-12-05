#!/usr/bin/env python3
"""
Generate DuoLinux shared-timeline performance progression figure.

Reads verified machine-readable benchmark JSONs directly from docs/benchmarks/
(M3..M8) and pairs them with verified historical milestones from
docs/GLOBAL_PERFORMANCE_LAB.md and docs/PERFORMANCE.md (M0..M2).
Never fabricates intermediate data points: markers are drawn ONLY on verified
measurements, with dashed connectors across unmeasured intermediate milestones.

Usage:
    uv run --python 3.12 --with matplotlib --with numpy python toolkit/bench/generate-perf-charts.py
    # or with system python3 if matplotlib & numpy are installed:
    python3 toolkit/bench/generate-perf-charts.py
"""

from __future__ import annotations

import json
from pathlib import Path
from typing import Sequence

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.ticker as mticker


REPO_ROOT = Path(__file__).resolve().parents[2]
BENCH_DIR = REPO_ROOT / "docs" / "benchmarks"
OUT_PATH = REPO_ROOT / "docs" / "assets" / "performance_progression.png"


def load_json(name: str) -> dict:
    with (BENCH_DIR / name).open("r", encoding="utf-8") as fh:
        return json.load(fh)


def plot_verified_series(
    ax: plt.Axes,
    xs: Sequence[int],
    ys: Sequence[float | None],
    *,
    color: str,
    label: str,
    marker: str = "o",
    linewidth: float = 2.6,
    markersize: float = 7.2,
    zorder: int = 4,
    fill_alpha: float = 0.0,
    fill_base: float | None = None,
) -> tuple[int, float]:
    """Plot a series where None marks unmeasured milestones.

    Adjacent measured points are joined with solid lines; gaps across unmeasured
    milestones are bridged with a subtle dashed line; markers appear strictly on
    verified measurements. Returns the final (x, y) verified point.
    """
    pts = [(x, y) for x, y in zip(xs, ys) if y is not None]
    if not pts:
        raise ValueError(f"Series {label!r} has no verified points")

    for i in range(len(pts) - 1):
        x0, y0 = pts[i]
        x1, y1 = pts[i + 1]
        is_adjacent = (x1 - x0) == 1
        ls = "-" if is_adjacent else "--"
        alpha = 0.96 if is_adjacent else 0.55
        lw = linewidth if is_adjacent else max(1.6, linewidth * 0.72)
        if is_adjacent:
            ax.plot(
                [x0, x1],
                [y0, y1],
                color=color,
                linewidth=lw + 3.2,
                alpha=0.14,
                solid_capstyle="round",
                zorder=zorder - 1,
            )
        ax.plot(
            [x0, x1],
            [y0, y1],
            color=color,
            linestyle=ls,
            linewidth=lw,
            alpha=alpha,
            solid_capstyle="round",
            zorder=zorder,
        )

    if fill_alpha > 0.0 and fill_base is not None:
        px = [p[0] for p in pts]
        py = [p[1] for p in pts]
        ax.fill_between(
            px,
            [fill_base] * len(px),
            py,
            color=color,
            alpha=fill_alpha,
            zorder=zorder - 2,
        )

    px = [p[0] for p in pts]
    py = [p[1] for p in pts]
    ax.plot(
        px,
        py,
        color=color,
        linestyle="None",
        marker=marker,
        markersize=markersize,
        markerfacecolor="#0D1117",
        markeredgecolor=color,
        markeredgewidth=2.2,
        zorder=zorder + 1,
    )
    ax.plot(
        [px[-1]],
        [py[-1]],
        color=color,
        linestyle="None",
        marker=marker,
        markersize=markersize + 1.4,
        markerfacecolor=color,
        markeredgecolor="#0D1117",
        markeredgewidth=1.4,
        zorder=zorder + 2,
    )
    ax.plot(
        [],
        [],
        color=color,
        linewidth=linewidth,
        marker=marker,
        markersize=6.2,
        markerfacecolor=color,
        markeredgecolor="#0D1117",
        markeredgewidth=1.0,
        label=label,
    )
    return pts[-1]


def add_endpoint_pill(
    ax: plt.Axes,
    x: float,
    y: float,
    text: str,
    color: str,
    *,
    y_text: float | None = None,
    x_text: float = 8.26,
    fontsize: float = 9.0,
    bold: bool = True,
) -> None:
    """Draw a crisp right-margin callout pill with a subtle leader line."""
    yt = y if y_text is None else y_text
    ax.plot(
        [x + 0.06, x_text - 0.05],
        [y, yt],
        color=color,
        linewidth=1.15,
        alpha=0.68,
        zorder=5,
        clip_on=False,
    )
    ax.text(
        x_text,
        yt,
        text,
        color=color,
        fontsize=fontsize,
        fontweight="bold" if bold else "semibold",
        va="center",
        ha="left",
        zorder=7,
        clip_on=False,
        bbox=dict(
            boxstyle="round,pad=0.32,rounding_size=0.35",
            facecolor="#161B22",
            edgecolor=color,
            linewidth=1.15,
            alpha=0.97,
        ),
    )


def main() -> None:
    # Load verified machine-readable benchmark JSONs (M3..M8)
    j_pre = load_json("cpu_pre_baseline.json")
    j_ind = load_json("cpu_post_optimized.json")
    j_nov = load_json("cpu_post_novel.json")
    j_p2b = load_json("cpu_post_phase2b.json")
    j_all6 = load_json("cpu_post_all6.json")
    j_deep = load_json("cpu_post_deep.json")
    j_sys = load_json("system_post_phase2b.json")

    runs_m3_m8 = [j_pre, j_ind, j_nov, j_p2b, j_all6, j_deep]

    # Shared X-axis milestones (0..8)
    xs = list(range(9))
    milestone_labels = [
        "M0 · Dec 02\nBaseline\nMesa 25.0.7",
        "M1 · Dec 04\nMesa 26.3.1\nGlobal Defaults",
        "M2 · Dec 04\nA610 FP16/T128\nVA48 + 0096",
        "M3 · Dec 04\nWSI 0004 +\nFEX-2612 + A73",
        "M4 · Dec 04\n6-Stage CPU\nmTHP · TEO · Lazy",
        "M5 · Dec 05\n18 Novel CPU\nwinetopo · 2M THP",
        "M6 · Dec 05\nPhase 2B Boot\nSMC-off · bwmon",
        "M7 · Dec 05\nAll-6 Final\nThinLTO K+Mesa",
        "M8 · Dec 05\nDeep Frontiers\nPGO+ir3 · 2M PMD",
    ]

    # ------------------------------------------------------------------
    # Panel 1: 3DMark Ice Storm Progression (100% verified measurements)
    #   M0: GLOBAL_PERFORMANCE_LAB.md §1 / EXP-04 (v0.1.0 / Mesa 25.0.7)
    #   M1: GLOBAL_PERFORMANCE_LAB.md EXP-09 (a62e0af / cfa29d4)
    #   M2: GLOBAL_PERFORMANCE_LAB.md EXP-15 (1bf7965)
    #   M3..M8: cpu_{pre_baseline,post_optimized,post_novel,post_phase2b,post_all6,post_deep}.json
    # ------------------------------------------------------------------
    max_overall = [8755, 12561, 13319] + [
        r["stage6_3dmark_ice_storm"]["max"]["scores"]["overall_score"]
        for r in runs_m3_m8
    ]
    max_graphics = [9549, 14637, 16088] + [
        r["stage6_3dmark_ice_storm"]["max"]["scores"]["graphics_score"]
        for r in runs_m3_m8
    ]
    bal_overall = [None, None, 12344] + [
        r["stage6_3dmark_ice_storm"]["balanced"]["scores"]["overall_score"]
        for r in runs_m3_m8
    ]
    max_physics = [None, None, 8312] + [
        r["stage6_3dmark_ice_storm"]["max"]["scores"]["physics_score"]
        for r in runs_m3_m8
    ]

    # ------------------------------------------------------------------
    # Panel 2: Cross-System Speedup Multiplier vs. Baseline (1.0x)
    # ------------------------------------------------------------------
    def med(run: dict, key: str) -> float:
        return float(run["summary"][key]["median"])

    getpid_vals = [med(r, "stages.stage4_syscall_ipc_futex.metrics.getpid_syscall_ns") for r in runs_m3_m8]
    pf1t_vals = [med(r, "stages.stage2_memory_vm_zram.metrics.page_fault_64mb.1t_k_faults_s") for r in runs_m3_m8]
    evfd_vals = [med(r, "stages.stage3_sched_dvfs_idle.metrics.ctx_switch.eventfd_8t_ring_us_hop") for r in runs_m3_m8]
    ptr64_vals = [med(r, "stages.stage1_cache_tlb_ipc.metrics.ptr_chase_ns.64mb") for r in runs_m3_m8]

    syscall_mult = [None, None, None] + [getpid_vals[0] / v for v in getpid_vals]
    pf1t_mult = [None, None, None] + [v / pf1t_vals[0] for v in pf1t_vals]
    evfd_mult = [None, None, None] + [evfd_vals[0] / v for v in evfd_vals]
    ptr64_mult = [None, None, None] + [ptr64_vals[0] / v for v in ptr64_vals]

    gl_p2b = float(j_sys["gpu_benchmarks"]["glmark2_es2_wayland_2023_01"]["onscreen_phong_nightlight_inhibited_balanced_fps"])
    gl_raw = [95.0, None, 154.0, None, 154.0, 154.0, gl_p2b, 630.0, None]
    gl_mult = [None if v is None else v / gl_raw[0] for v in gl_raw]

    init_base = 3991.0
    init_raw = [None, None, None, init_base, None, None, 850.18, 605.46, None]
    init_mult = [None if v is None else init_base / v for v in init_raw]

    d3d11_raw = [12.39, 14.11, 25.41, None, 25.40, 25.20, 25.31, 25.37, None]
    d3d11_mult = [None if v is None else v / d3d11_raw[0] for v in d3d11_raw]

    # ------------------------------------------------------------------
    # Palette & Typography (GitHub Dark + DuoLinux Hero Banner aesthetic)
    # ------------------------------------------------------------------
    BG_FIG = "#0D1117"
    BG_AX = "#131922"
    GRID_COL = "#26303D"
    SPINE_COL = "#30363D"
    TEXT_PRI = "#F0F6FC"
    TEXT_SEC = "#9FB0C3"
    TEXT_MUT = "#7D8B9B"

    C_CYAN = "#38BDF8"
    C_EMERALD = "#34D399"
    C_AMBER = "#FBBF24"
    C_VIOLET = "#C084FC"
    C_ROSE = "#F472B6"
    C_ORANGE = "#FB923C"
    C_TEAL = "#2DD4BF"

    plt.rcParams.update(
        {
            "font.family": "DejaVu Sans",
            "axes.edgecolor": SPINE_COL,
            "axes.linewidth": 1.0,
            "xtick.color": TEXT_SEC,
            "ytick.color": TEXT_SEC,
            "text.color": TEXT_PRI,
        }
    )

    fig, (ax1, ax2) = plt.subplots(
        2,
        1,
        figsize=(16.5, 10.8),
        dpi=200,
        sharex=True,
        gridspec_kw={"height_ratios": [1.08, 1.0], "hspace": 0.15},
    )
    fig.patch.set_facecolor(BG_FIG)

    # Generous top header breathing room + crisp right callout margin
    fig.subplots_adjust(left=0.064, right=0.806, top=0.862, bottom=0.118)

    # Figure Header (zero collision between DuoLinux brand and title)
    fig.text(
        0.064,
        0.955,
        "DuoLinux",
        color=C_CYAN,
        fontsize=20.0,
        fontweight="bold",
        va="center",
        ha="left",
    )
    fig.text(
        0.164,
        0.955,
        "Performance Progression on Retroid Pocket Duo Lite (SM6125)",
        color=TEXT_PRI,
        fontsize=18.8,
        fontweight="bold",
        va="center",
        ha="left",
    )
    fig.text(
        0.064,
        0.919,
        "Shared-timeline progression from initial Mesa 25.0.7 baseline (M0) to Deep Frontiers (M8: FEX 2M PMD · Mesa PGO+ir3 · 16 Tier 1 · Native DSP)  ·  "
        "100% live hardware (0 faults, 52/52 + 23/23 PASS)",
        color=TEXT_SEC,
        fontsize=9.6,
        va="center",
        ha="left",
    )

    for ax in (ax1, ax2):
        ax.set_facecolor(BG_AX)
        ax.set_xlim(-0.34, 8.20)
        ax.axvspan(2.55, 8.20, color="#1C2636", alpha=0.35, zorder=0)
        for x in xs:
            ax.axvline(x, color=GRID_COL, linewidth=0.85, linestyle=":", alpha=0.8, zorder=1)
        ax.yaxis.grid(True, color=GRID_COL, linewidth=0.85, alpha=0.85, zorder=1)
        ax.set_axisbelow(True)
        ax.spines["top"].set_visible(False)
        ax.spines["right"].set_visible(False)
        ax.spines["left"].set_color(SPINE_COL)
        ax.spines["bottom"].set_color(SPINE_COL)
        ax.tick_params(axis="both", which="major", labelsize=9.4, length=4, color=SPINE_COL)

    # ==================================================================
    # TOP PANEL — 3DMark Ice Storm Progression
    # ==================================================================
    ax1.set_title(
        "3DMark Ice Storm Score Progression  (Wine 11.16 ARM64EC + FEX-2612 2M PMD + DXVK 2.7.1 + Mesa PGO/0005 · Higher is Better)",
        loc="left",
        fontsize=11.5,
        fontweight="bold",
        color=TEXT_PRI,
        pad=11,
    )
    ax1.set_ylabel("3DMark Score", fontsize=10.4, fontweight="bold", color=TEXT_SEC, labelpad=8)
    ax1.set_ylim(6400, 19300)
    ax1.yaxis.set_major_locator(mticker.MultipleLocator(2000))
    ax1.yaxis.set_major_formatter(mticker.FuncFormatter(lambda v, _: f"{int(v):,}"))

    # Era header banners cleanly placed in reserved headroom above 18,400
    ax1.text(
        1.10,
        18750,
        "GPU, MESA 26.3.1, VA48 & WSI SCANOUT WAVE",
        color=TEXT_MUT,
        fontsize=8.2,
        fontweight="bold",
        ha="center",
        va="center",
        zorder=2,
    )
    ax1.text(
        5.38,
        18750,
        "CPU ARCHITECTURE, BOOT/DTB, ALL-6 LEVERS & DEEP FRONTIERS WAVE",
        color="#8AB4E8",
        fontsize=8.2,
        fontweight="bold",
        ha="center",
        va="center",
        zorder=2,
    )

    # Subtle reference line for old M3 Max (13,221) with label in wide-open center space
    ax1.axhline(13221, color=C_AMBER, linestyle=(0, (4, 4)), linewidth=1.0, alpha=0.40, zorder=2)
    ax1.text(
        3.12,
        13720,
        "M3 Max Baseline (13,221) — surpassed by Quiet Balanced",
        color=C_AMBER,
        fontsize=8.1,
        alpha=0.90,
        ha="center",
        va="bottom",
        zorder=3,
    )

    ep_gfx = plot_verified_series(
        ax1, xs, max_graphics, color=C_EMERALD, label="Graphics Score (Max 2016/950)", marker="s", linewidth=2.5
    )
    ep_max = plot_verified_series(
        ax1,
        xs,
        max_overall,
        color=C_CYAN,
        label="Overall — Max (2016/950 MHz)",
        marker="o",
        linewidth=3.0,
        markersize=7.6,
        fill_alpha=0.06,
        fill_base=6400,
    )
    ep_bal = plot_verified_series(
        ax1, xs, bal_overall, color=C_AMBER, label="Overall — Balanced Quiet (PWM ≤ 80)", marker="D", linewidth=2.6
    )
    ep_phys = plot_verified_series(
        ax1, xs, max_physics, color=C_VIOLET, label="Physics Score — Max CPU (4× A73)", marker="^", linewidth=2.6
    )

    # Right-margin endpoint pills (cleanly spaced, zero collisions)
    pct_gfx = (ep_gfx[1] / max_graphics[0] - 1.0) * 100.0
    pct_max = (ep_max[1] / max_overall[0] - 1.0) * 100.0
    pct_phys = (ep_phys[1] / max_physics[2] - 1.0) * 100.0
    add_endpoint_pill(ax1, ep_gfx[0], ep_gfx[1], f"Graphics · {ep_gfx[1]:,.0f} (+{pct_gfx:.0f}%)", C_EMERALD, y_text=17350)
    add_endpoint_pill(ax1, ep_max[0], ep_max[1], f"Max Overall · {ep_max[1]:,.0f} (+{pct_max:.0f}%)", C_CYAN, y_text=16050)
    add_endpoint_pill(ax1, ep_bal[0], ep_bal[1], f"Balanced · {ep_bal[1]:,.0f} (PWM 62)", C_AMBER, y_text=14750)
    add_endpoint_pill(ax1, ep_phys[0], ep_phys[1], f"Physics · {ep_phys[1]:,.0f} (+{pct_phys:.0f}%)", C_VIOLET, y_text=13450)

    # Clean start-point labels (completely clear of legend and lines!)
    ax1.text(0.0, 10080, "9,549", color=C_EMERALD, fontsize=8.5, fontweight="bold", ha="center", va="bottom", zorder=6)
    ax1.text(0.0, 8250, "8,755", color=C_CYAN, fontsize=8.5, fontweight="bold", ha="center", va="top", zorder=6)
    ax1.text(2.0, 7780, "8,312", color=C_VIOLET, fontsize=8.5, fontweight="bold", ha="center", va="top", zorder=6)
    ax1.text(2.0, 11820, "12,344", color=C_AMBER, fontsize=8.5, fontweight="bold", ha="center", va="top", zorder=6)
    ax1.text(6.0, 14450, "14,890", color=C_AMBER, fontsize=8.1, fontweight="bold", ha="center", va="top", zorder=6)

    # Inflection callout annotations (strictly in open whitespace)
    ann_bbox = dict(
        boxstyle="round,pad=0.30,rounding_size=0.32",
        facecolor="#161B22",
        edgecolor="#3B4758",
        linewidth=0.95,
        alpha=0.95,
    )
    ax1.annotate(
        "Mesa 26.3.1 +\nA610 FP16 / THREAD128\n(Gfx 9,549 → 16,088)",
        xy=(2, 16088),
        xytext=(0.64, 16650),
        color=TEXT_PRI,
        fontsize=8.2,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_EMERALD, lw=1.35, connectionstyle="arc3,rad=-0.10"),
        zorder=7,
    )
    ax1.annotate(
        "libduo_winetopo.so\n4-Core BIG Topology\n(Phys 8,529 → 9,878)",
        xy=(5, 9878),
        xytext=(3.68, 10750),
        color=TEXT_PRI,
        fontsize=8.2,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_VIOLET, lw=1.35, connectionstyle="arc3,rad=0.14"),
        zorder=7,
    )
    ax1.annotate(
        "Phase 2B: nospectre_v2 +\nDecoupled bwmon DDR\n(Phys +35.5% · Bal 14,890)",
        xy=(6, 13382),
        xytext=(5.72, 11050),
        color=TEXT_PRI,
        fontsize=8.2,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_VIOLET, lw=1.35, connectionstyle="arc3,rad=-0.16"),
        zorder=7,
    )
    ax1.annotate(
        "M7: Clang ThinLTO A73\nKernel + Mesa + L5-V4",
        xy=(7, 15984),
        xytext=(4.45, 17420),
        color=TEXT_PRI,
        fontsize=8.1,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_CYAN, lw=1.30, connectionstyle="arc3,rad=-0.06"),
        zorder=7,
    )
    ax1.annotate(
        "M8 Deep Frontiers:\nMesa PGO + 0005 ir3/3 +\nFEX 2M PMD (Gfx 16,799!)",
        xy=(8, 16799),
        xytext=(6.92, 17560),
        color=TEXT_PRI,
        fontsize=8.1,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_EMERALD, lw=1.35, connectionstyle="arc3,rad=-0.12"),
        zorder=7,
    )

    # Legend in wide-open lower-right area (M4..M7, y=6400..8400 is completely clear!)
    leg1 = ax1.legend(
        loc="lower right",
        bbox_to_anchor=(0.990, 0.025),
        ncol=2,
        frameon=True,
        facecolor="#0D1117",
        edgecolor=SPINE_COL,
        framealpha=0.94,
        fontsize=8.6,
        columnspacing=1.2,
        handlelength=2.0,
    )
    for txt in leg1.get_texts():
        txt.set_color(TEXT_PRI)

    # ==================================================================
    # BOTTOM PANEL — Cross-System Speedup Multiplier (Log Scale, Shared X)
    # ==================================================================
    ax2.set_title(
        "Cross-System Speedup Multiplier vs. Baseline  (Log Scale · 1.0× = First Verified Baseline · Higher is Better)",
        loc="left",
        fontsize=11.8,
        fontweight="bold",
        color=TEXT_PRI,
        pad=11,
    )
    ax2.set_ylabel("Speedup vs. Baseline (×)", fontsize=10.4, fontweight="bold", color=TEXT_SEC, labelpad=8)
    ax2.set_yscale("log")
    ax2.set_ylim(0.82, 240)
    ax2.set_yticks([1, 2, 5, 10, 25, 50, 100, 150])
    ax2.yaxis.set_major_formatter(mticker.FuncFormatter(lambda v, _: f"{int(v)}×" if v >= 1 else f"{v:.1f}×"))
    ax2.yaxis.set_minor_locator(mticker.NullLocator())

    ax2.axhline(1.0, color=TEXT_MUT, linewidth=1.1, linestyle="-", alpha=0.55, zorder=2)

    ep_sys = plot_verified_series(
        ax2, xs, syscall_mult, color=C_CYAN, label="Syscall Speed (getpid)", marker="o", linewidth=2.6
    )
    ep_pf = plot_verified_series(
        ax2, xs, pf1t_mult, color=C_EMERALD, label="Page-Fault Throughput (64 MB 1T)", marker="s", linewidth=2.6
    )
    ep_ev = plot_verified_series(
        ax2, xs, evfd_mult, color=C_VIOLET, label="IPC / Scheduler (EventFD 8T)", marker="^", linewidth=2.5
    )
    ep_gl = plot_verified_series(
        ax2, xs, gl_mult, color=C_ROSE, label="OpenGL glmark2 (phong)", marker="D", linewidth=2.4
    )
    ep_in = plot_verified_series(
        ax2, xs, init_mult, color=C_ORANGE, label="D3D11 Launch Speed (duobench init)", marker="P", linewidth=2.4
    )
    ep_pt = plot_verified_series(
        ax2, xs, ptr64_mult, color=C_AMBER, label="DRAM Latency Speedup (64 MB Ptr)", marker="v", linewidth=2.4
    )
    ep_d3 = plot_verified_series(
        ax2, xs, d3d11_mult, color=C_TEAL, label="D3D11 Game FPS (duobench)", marker="X", linewidth=2.4
    )

    # Evenly spaced log-scale right-edge pills (clean dot separators, ZERO overlap!)
    add_endpoint_pill(ax2, ep_sys[0], ep_sys[1], f"Syscall (getpid) · {ep_sys[1]:.1f}×", C_CYAN, y_text=152.0, fontsize=8.8)
    add_endpoint_pill(ax2, ep_pf[0], ep_pf[1], f"Page Fault 1T · {ep_pf[1]:.1f}×", C_EMERALD, y_text=70.0, fontsize=8.8)
    add_endpoint_pill(ax2, ep_ev[0], ep_ev[1], f"IPC / EventFD 8T · {ep_ev[1]:.1f}×", C_VIOLET, y_text=31.0, fontsize=8.8)
    add_endpoint_pill(ax2, ep_gl[0], ep_gl[1], f"GLES phong · {ep_gl[1]:.2f}×", C_ROSE, y_text=12.2, fontsize=8.8)
    add_endpoint_pill(ax2, ep_in[0], ep_in[1], f"D3D11 Launch · {ep_in[1]:.2f}×", C_ORANGE, y_text=5.60, fontsize=8.8)
    add_endpoint_pill(ax2, ep_pt[0], ep_pt[1], f"64 MB DRAM Lat · {ep_pt[1]:.2f}×", C_AMBER, y_text=2.65, fontsize=8.8)
    add_endpoint_pill(ax2, ep_d3[0], ep_d3[1], f"D3D11 FPS · {ep_d3[1]:.2f}×", C_TEAL, y_text=1.28, fontsize=8.8)

    # Balanced inflection callouts inside bottom panel open whitespace
    ax2.annotate(
        "A610 THREAD128:\nD3D11 FPS 1.0× → 2.05×",
        xy=(2, d3d11_mult[2]),
        xytext=(1.60, 7.2),
        color=TEXT_PRI,
        fontsize=8.2,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_TEAL, lw=1.3, connectionstyle="arc3,rad=-0.12"),
        zorder=7,
    )
    ax2.annotate(
        "64K→2M mTHP +\nTEO + PREEMPT_LAZY\n(PF 66.3× · IPC 9.2×)",
        xy=(5, pf1t_mult[5]),
        xytext=(3.28, 36.0),
        color=TEXT_PRI,
        fontsize=8.2,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_EMERALD, lw=1.3, connectionstyle="arc3,rad=-0.14"),
        zorder=7,
    )
    ax2.annotate(
        "EL3 SMC Bypass (C4-1):\ngetpid 28.8 µs → 235 ns!",
        xy=(6, syscall_mult[6]),
        xytext=(4.65, 145.0),
        color=TEXT_PRI,
        fontsize=8.2,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_CYAN, lw=1.3, connectionstyle="arc3,rad=-0.08"),
        zorder=7,
    )

    leg2 = ax2.legend(
        loc="upper left",
        bbox_to_anchor=(0.010, 0.975),
        ncol=2,
        frameon=True,
        facecolor="#0D1117",
        edgecolor=SPINE_COL,
        framealpha=0.94,
        fontsize=8.2,
        columnspacing=1.1,
        handlelength=1.9,
    )
    for txt in leg2.get_texts():
        txt.set_color(TEXT_PRI)

    # Shared X-axis tick labels
    ax2.set_xticks(xs)
    ax2.set_xticklabels(milestone_labels, fontsize=8.3, color=TEXT_PRI, linespacing=1.20)
    ax2.tick_params(axis="x", pad=7)

    # Footer source note
    fig.text(
        0.064,
        0.018,
        "Sources: docs/benchmarks/cpu_{pre_baseline,post_optimized,post_novel,post_phase2b,post_all6,post_deep}.json · "
        "system_post_phase2b.json · docs/GLOBAL_PERFORMANCE_LAB.md · Dashed segments span unmeasured milestones (zero fabricated points).",
        color=TEXT_MUT,
        fontsize=8.0,
        va="center",
        ha="left",
    )

    OUT_PATH.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(OUT_PATH, dpi=200, facecolor=BG_FIG)
    plt.close(fig)
    print(f"Wrote {OUT_PATH} ({OUT_PATH.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
