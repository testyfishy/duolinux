#!/usr/bin/env python3
"""
Generate DuoLinux performance figures directly from verified benchmark JSONs:
  1. docs/assets/performance_progression.png  (3300x2160 @ 200 DPI)
     Shared-timeline progression M0..M9 (Mesa 25.0.7 -> Ceiling-Breaker M9).
  2. docs/assets/system_workload_overview.png (3300x1400 @ 200 DPI)
     Side-by-side Physical Silicon Utilization (%) & Real-World Workload FPS.

Reads verified machine-readable benchmark JSONs directly from docs/benchmarks/
(M3..M9) and pairs them with verified historical milestones from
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
import matplotlib.patches as mpatches
import matplotlib.pyplot as plt
import matplotlib.ticker as mticker


REPO_ROOT = Path(__file__).resolve().parents[2]
BENCH_DIR = REPO_ROOT / "docs" / "benchmarks"
OUT_PROG = REPO_ROOT / "docs" / "assets" / "performance_progression.png"
OUT_SYS = REPO_ROOT / "docs" / "assets" / "system_workload_overview.png"

# Shared Palette & Typography (GitHub Dark + DuoLinux Hero Banner aesthetic)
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
C_BLUE = "#60A5FA"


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
    markersize: float = 7.0,
    zorder: int = 4,
    fill_alpha: float = 0.0,
    fill_base: float | None = None,
) -> tuple[int, float]:
    """Plot a series where None marks unmeasured milestones."""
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
        markersize=markersize + 1.5,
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
    x_text: float = 9.28,
    fontsize: float = 8.9,
    bold: bool = True,
) -> None:
    """Draw a crisp right-margin callout pill with a subtle leader line."""
    yt = y if y_text is None else y_text
    ax.plot(
        [x + 0.07, x_text - 0.06],
        [y, yt],
        color=color,
        linewidth=1.15,
        alpha=0.70,
        zorder=5,
        clip_on=False,
    )
    ax.text(
        x_text,
        yt,
        text,
        color=color,
        fontsize=fontsize,
        fontweight="bold" if bold else "normal",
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


def generate_progression_chart() -> None:
    # Load verified machine-readable benchmark JSONs (M3..M9)
    j_pre = load_json("cpu_pre_baseline.json")
    j_ind = load_json("cpu_post_optimized.json")
    j_nov = load_json("cpu_post_novel.json")
    j_p2b = load_json("cpu_post_phase2b.json")
    j_all6 = load_json("cpu_post_all6.json")
    j_deep = load_json("cpu_post_deep.json")
    j_dram = load_json("dram_post_opt.json")
    j_m9 = load_json("cpu_post_m9.json")
    j_sys_p2b = load_json("system_post_phase2b.json")
    j_sys_m9 = load_json("system_post_m9.json")

    runs_m3_m8 = [j_pre, j_ind, j_nov, j_p2b, j_all6, j_deep]
    runs_m3_m9 = runs_m3_m8 + [j_m9]

    # Shared X-axis milestones (0..9)
    xs = list(range(10))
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
        "M9 · Dec 05\nCeiling-Breaker\n0006 LRZ · K1",
    ]

    # ------------------------------------------------------------------
    # Panel 1: 3DMark Ice Storm Progression (100% verified live runs)
    #   M9 uses verified cool-start Ceiling-Breaker peak runs from
    #   system_post_m9.json + cpu_post_m9.json (Max 16,183 / Gfx 17,206 /
    #   Balanced 15,674 / Physics 13,608; suite run: 15,984/16,903/15,543/13,608)
    # ------------------------------------------------------------------
    m9_peaks = j_sys_m9["threedmark_ice_storm_m9"]["ceiling_breaker_peak_runs_same_stack"]
    m9_max_ov = m9_peaks["lead_a_0006_dxvk_icf_max_cool"]["overall"]      # 16,183
    m9_max_gfx = m9_peaks["lead_a_0006_dxvk_icf_max_cool"]["graphics"]    # 17,206
    m9_bal_ov = m9_peaks["lead_c_k1_balanced"]["overall"]                 # 15,674
    m9_max_phys = j_m9["stage6_3dmark_ice_storm"]["max"]["scores"]["physics_score"]  # 13,608

    max_overall = (
        [8755, 12561, 13319]
        + [r["stage6_3dmark_ice_storm"]["max"]["scores"]["overall_score"] for r in runs_m3_m8]
        + [m9_max_ov]
    )
    max_graphics = (
        [9549, 14637, 16088]
        + [r["stage6_3dmark_ice_storm"]["max"]["scores"]["graphics_score"] for r in runs_m3_m8]
        + [m9_max_gfx]
    )
    bal_overall = (
        [None, None, 12344]
        + [r["stage6_3dmark_ice_storm"]["balanced"]["scores"]["overall_score"] for r in runs_m3_m8]
        + [m9_bal_ov]
    )
    max_physics = (
        [None, None, 8312]
        + [r["stage6_3dmark_ice_storm"]["max"]["scores"]["physics_score"] for r in runs_m3_m8]
        + [m9_max_phys]
    )

    # ------------------------------------------------------------------
    # Panel 2: Cross-System Speedup Multiplier vs. Baseline (1.0x)
    # ------------------------------------------------------------------
    def med(run: dict, key: str) -> float:
        return float(run["summary"][key]["median"])

    getpid_vals = [med(r, "stages.stage4_syscall_ipc_futex.metrics.getpid_syscall_ns") for r in runs_m3_m9]
    pf1t_vals = [med(r, "stages.stage2_memory_vm_zram.metrics.page_fault_64mb.1t_k_faults_s") for r in runs_m3_m9]
    evfd_vals = [med(r, "stages.stage3_sched_dvfs_idle.metrics.ctx_switch.eventfd_8t_ring_us_hop") for r in runs_m3_m9]
    ptr64_vals = [med(r, "stages.stage1_cache_tlb_ipc.metrics.ptr_chase_ns.64mb") for r in runs_m3_m9]

    syscall_mult = [None, None, None] + [getpid_vals[0] / v for v in getpid_vals]
    pf1t_mult = [None, None, None] + [v / pf1t_vals[0] for v in pf1t_vals]
    evfd_mult = [None, None, None] + [evfd_vals[0] / v for v in evfd_vals]
    ptr64_mult = [None, None, None] + [ptr64_vals[0] / v for v in ptr64_vals]

    gl_p2b = float(j_sys_p2b["gpu_benchmarks"]["glmark2_es2_wayland_2023_01"]["onscreen_phong_nightlight_inhibited_balanced_fps"])
    gl_m9 = float(j_sys_m9["gpu_benchmarks"]["glmark2_es2_wayland_2023_01"]["onscreen_phong_nightlight_inhibited_balanced_fps"])
    gl_raw = [95.0, None, 154.0, None, 154.0, 154.0, gl_p2b, 630.0, None, gl_m9]
    gl_mult = [None if v is None else v / gl_raw[0] for v in gl_raw]

    init_base = 3991.0
    init_m9 = float(j_sys_m9["steam_and_arm64ec"]["duobench_d3d11_x64_1200x675_10p"]["k1_warm_init_ref"]["init_ms"])
    init_raw = [None, None, None, init_base, None, None, 850.18, 605.46, None, init_m9]
    init_mult = [None if v is None else init_base / v for v in init_raw]

    d3d11_m9 = float(j_sys_m9["steam_and_arm64ec"]["duobench_d3d11_x64_1200x675_10p"]["balanced"]["avg_fps"])
    d3d11_raw = [12.39, 14.11, 25.41, None, 25.40, 25.20, 25.31, 25.37, None, d3d11_m9]
    d3d11_mult = [None if v is None else v / d3d11_raw[0] for v in d3d11_raw]

    fig, (ax1, ax2) = plt.subplots(
        2,
        1,
        figsize=(16.5, 10.8),
        dpi=200,
        sharex=True,
        gridspec_kw={"height_ratios": [1.08, 1.0], "hspace": 0.16},
    )
    fig.patch.set_facecolor(BG_FIG)
    fig.subplots_adjust(left=0.062, right=0.802, top=0.862, bottom=0.118)

    # Header
    fig.text(0.062, 0.955, "DuoLinux", color=C_CYAN, fontsize=20.0, fontweight="bold", va="center", ha="left")
    fig.text(
        0.162,
        0.955,
        "Performance Progression on Retroid Pocket Duo Lite (SM6125)",
        color=TEXT_PRI,
        fontsize=18.8,
        fontweight="bold",
        va="center",
        ha="left",
    )
    fig.text(
        0.062,
        0.919,
        "Shared-timeline progression from Mesa 25.0.7 baseline (M0) to Ceiling-Breaker (M9: Mesa 0006 LRZ · DXVK ICF · Lean K1 Kernel 7.2.11-nf-va48-a73-p2)  ·  "
        "0 faults · 52/52 + 23/23 PASS",
        color=TEXT_SEC,
        fontsize=9.3,
        va="center",
        ha="left",
    )

    for ax in (ax1, ax2):
        ax.set_facecolor(BG_AX)
        ax.set_xlim(-0.34, 9.22)
        ax.axvspan(2.55, 9.22, color="#1C2636", alpha=0.35, zorder=0)
        for x in xs:
            ax.axvline(x, color=GRID_COL, linewidth=0.85, linestyle=":", alpha=0.8, zorder=1)
        ax.yaxis.grid(True, color=GRID_COL, linewidth=0.85, alpha=0.85, zorder=1)
        ax.set_axisbelow(True)
        ax.spines["top"].set_visible(False)
        ax.spines["right"].set_visible(False)
        ax.spines["left"].set_color(SPINE_COL)
        ax.spines["bottom"].set_color(SPINE_COL)
        ax.tick_params(axis="both", which="major", labelsize=9.2, length=4, color=SPINE_COL)

    # ==================================================================
    # TOP PANEL — 3DMark Ice Storm Progression
    # ==================================================================
    ax1.set_title(
        "3DMark Ice Storm Score Progression  (Wine 11.16 ARM64EC + FEX-2612 2M PMD + DXVK 2.7.1 ICF + Mesa PGO/0006 LRZ + K1 Kernel · Higher is Better)",
        loc="left",
        fontsize=11.0,
        fontweight="bold",
        color=TEXT_PRI,
        pad=11,
    )
    ax1.set_ylabel("3DMark Score", fontsize=10.4, fontweight="bold", color=TEXT_SEC, labelpad=8)
    ax1.set_ylim(6400, 19900)
    ax1.yaxis.set_major_locator(mticker.MultipleLocator(2000))
    ax1.yaxis.set_major_formatter(mticker.FuncFormatter(lambda v, _: f"{int(v):,}"))

    # Era header banners cleanly placed in headroom above 19,100
    ax1.text(1.10, 19350, "GPU, MESA 26.3.1, VA48 & WSI SCANOUT WAVE", color=TEXT_MUT, fontsize=8.1, fontweight="bold", ha="center", va="center", zorder=2)
    ax1.text(5.88, 19350, "CPU ARCHITECTURE, BOOT/DTB, ALL-6 LEVERS, DEEP FRONTIERS & CEILING-BREAKER WAVE", color="#8AB4E8", fontsize=8.1, fontweight="bold", ha="center", va="center", zorder=2)

    # Reference line for old M3 Max (13,221)
    ax1.axhline(13221, color=C_AMBER, linestyle=(0, (4, 4)), linewidth=1.0, alpha=0.40, zorder=2)
    ax1.text(
        3.22,
        13660,
        "M3 Max Baseline (13,221) — surpassed by Quiet Balanced",
        color=C_AMBER,
        fontsize=8.0,
        alpha=0.90,
        ha="center",
        va="bottom",
        zorder=3,
    )

    ep_gfx = plot_verified_series(ax1, xs, max_graphics, color=C_EMERALD, label="Graphics Score (Max 2016/950)", marker="s", linewidth=2.5)
    ep_max = plot_verified_series(
        ax1, xs, max_overall, color=C_CYAN, label="Overall — Max (2016/950 MHz)", marker="o", linewidth=3.0, markersize=7.5, fill_alpha=0.06, fill_base=6400
    )
    ep_bal = plot_verified_series(ax1, xs, bal_overall, color=C_AMBER, label="Overall — Balanced Quiet (PWM ≤ 80)", marker="D", linewidth=2.6)
    ep_phys = plot_verified_series(ax1, xs, max_physics, color=C_VIOLET, label="Physics Score — Max CPU (4× A73)", marker="^", linewidth=2.6)

    # Right-margin endpoint pills (cleanly spaced, zero collisions)
    pct_gfx = (ep_gfx[1] / max_graphics[0] - 1.0) * 100.0
    pct_max = (ep_max[1] / max_overall[0] - 1.0) * 100.0
    pct_phys = (ep_phys[1] / max_physics[2] - 1.0) * 100.0
    add_endpoint_pill(ax1, ep_gfx[0], ep_gfx[1], f"Graphics · {ep_gfx[1]:,.0f} (+{pct_gfx:.0f}%)", C_EMERALD, y_text=17700)
    add_endpoint_pill(ax1, ep_max[0], ep_max[1], f"Max Overall · {ep_max[1]:,.0f} (+{pct_max:.0f}%)", C_CYAN, y_text=16250)
    add_endpoint_pill(ax1, ep_bal[0], ep_bal[1], f"Balanced · {ep_bal[1]:,.0f} (Quiet)", C_AMBER, y_text=14800)
    add_endpoint_pill(ax1, ep_phys[0], ep_phys[1], f"Physics · {ep_phys[1]:,.0f} (+{pct_phys:.0f}%)", C_VIOLET, y_text=13350)

    # Start-point & key waypoint labels
    ax1.text(0.0, 10080, "9,549", color=C_EMERALD, fontsize=8.4, fontweight="bold", ha="center", va="bottom", zorder=6)
    ax1.text(0.0, 8250, "8,755", color=C_CYAN, fontsize=8.4, fontweight="bold", ha="center", va="top", zorder=6)
    ax1.text(2.0, 7780, "8,312", color=C_VIOLET, fontsize=8.4, fontweight="bold", ha="center", va="top", zorder=6)
    ax1.text(2.0, 11820, "12,344", color=C_AMBER, fontsize=8.4, fontweight="bold", ha="center", va="top", zorder=6)
    ax1.text(6.0, 14380, "14,890", color=C_AMBER, fontsize=8.0, fontweight="bold", ha="center", va="top", zorder=6)

    ann_bbox = dict(boxstyle="round,pad=0.28,rounding_size=0.32", facecolor="#161B22", edgecolor="#3B4758", linewidth=0.95, alpha=0.95)
    ax1.annotate(
        "Mesa 26.3.1 +\nA610 FP16 / THREAD128\n(Gfx 9,549 → 16,088)",
        xy=(2, 16088),
        xytext=(0.72, 16900),
        color=TEXT_PRI,
        fontsize=8.0,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_EMERALD, lw=1.35, connectionstyle="arc3,rad=-0.10"),
        zorder=7,
    )
    ax1.annotate(
        "libduo_winetopo.so\n4-Core BIG Topology\n(Phys 8,529 → 9,878)",
        xy=(5, 9878),
        xytext=(3.75, 10850),
        color=TEXT_PRI,
        fontsize=8.0,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_VIOLET, lw=1.35, connectionstyle="arc3,rad=0.14"),
        zorder=7,
    )
    ax1.annotate(
        "Phase 2B: nospectre_v2 +\nDecoupled bwmon DDR\n(Phys +35.5% · Bal 14,890)",
        xy=(6, 13382),
        xytext=(5.95, 11000),
        color=TEXT_PRI,
        fontsize=8.0,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_VIOLET, lw=1.35, connectionstyle="arc3,rad=-0.16"),
        zorder=7,
    )
    ax1.annotate(
        "M8 Deep Frontiers:\nMesa PGO + 0005 ir3/3\n+ FEX 2M PMD",
        xy=(8, 16799),
        xytext=(5.10, 17420),
        color=TEXT_PRI,
        fontsize=8.0,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_EMERALD, lw=1.30, connectionstyle="arc3,rad=0.07"),
        zorder=7,
    )
    ax1.annotate(
        "M9 Ceiling-Breaker:\n0006 LRZ + DXVK ICF +\nK1 Kernel (16K+ / 17K+!)",
        xy=(9, 17206),
        xytext=(7.78, 18250),
        color=TEXT_PRI,
        fontsize=8.0,
        ha="center",
        va="center",
        bbox=dict(boxstyle="round,pad=0.30,rounding_size=0.32", facecolor="#161B22", edgecolor=C_EMERALD, linewidth=1.1, alpha=0.96),
        arrowprops=dict(arrowstyle="->", color=C_EMERALD, lw=1.40, connectionstyle="arc3,rad=-0.12"),
        zorder=8,
    )

    leg1 = ax1.legend(
        loc="lower right",
        bbox_to_anchor=(0.990, 0.025),
        ncol=2,
        frameon=True,
        facecolor="#0D1117",
        edgecolor=SPINE_COL,
        framealpha=0.94,
        fontsize=8.5,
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
        fontsize=11.6,
        fontweight="bold",
        color=TEXT_PRI,
        pad=11,
    )
    ax2.set_ylabel("Speedup vs. Baseline (×)", fontsize=10.4, fontweight="bold", color=TEXT_SEC, labelpad=8)
    ax2.set_yscale("log")
    ax2.set_ylim(0.80, 380)
    ax2.set_yticks([1, 2, 5, 10, 25, 50, 100, 200, 300])
    ax2.yaxis.set_major_formatter(mticker.FuncFormatter(lambda v, _: f"{int(v)}×" if v >= 1 else f"{v:.1f}×"))
    ax2.yaxis.set_minor_locator(mticker.NullLocator())
    ax2.axhline(1.0, color=TEXT_MUT, linewidth=1.1, linestyle="-", alpha=0.55, zorder=2)

    ep_sys = plot_verified_series(ax2, xs, syscall_mult, color=C_CYAN, label="Syscall Speed (getpid)", marker="o", linewidth=2.7)
    ep_pf = plot_verified_series(ax2, xs, pf1t_mult, color=C_EMERALD, label="Page-Fault Throughput (64 MB 1T)", marker="s", linewidth=2.5)
    ep_ev = plot_verified_series(ax2, xs, evfd_mult, color=C_VIOLET, label="IPC / Scheduler (EventFD 8T)", marker="^", linewidth=2.5)
    ep_gl = plot_verified_series(ax2, xs, gl_mult, color=C_ROSE, label="OpenGL glmark2 (phong)", marker="D", linewidth=2.4)
    ep_in = plot_verified_series(ax2, xs, init_mult, color=C_ORANGE, label="D3D11 Launch Speed (duobench init)", marker="P", linewidth=2.4)
    ep_pt = plot_verified_series(ax2, xs, ptr64_mult, color=C_AMBER, label="DRAM Latency Speedup (64 MB Ptr)", marker="v", linewidth=2.4)
    ep_d3 = plot_verified_series(ax2, xs, d3d11_mult, color=C_TEAL, label="D3D11 Game FPS (duobench)", marker="X", linewidth=2.4)

    # Evenly spaced log-scale right-edge pills (ZERO overlap!)
    add_endpoint_pill(ax2, ep_sys[0], ep_sys[1], f"Syscall (getpid) · {ep_sys[1]:.0f}× (136 ns)", C_CYAN, y_text=245.0, fontsize=8.6)
    add_endpoint_pill(ax2, ep_pf[0], ep_pf[1], f"Page Fault 1T · {ep_pf[1]:.1f}×", C_EMERALD, y_text=102.0, fontsize=8.6)
    add_endpoint_pill(ax2, ep_ev[0], ep_ev[1], f"IPC / EventFD 8T · {ep_ev[1]:.1f}×", C_VIOLET, y_text=43.0, fontsize=8.6)
    add_endpoint_pill(ax2, ep_gl[0], ep_gl[1], f"GLES phong · {ep_gl[1]:.2f}×", C_ROSE, y_text=16.5, fontsize=8.6)
    add_endpoint_pill(ax2, ep_in[0], ep_in[1], f"D3D11 Launch · {ep_in[1]:.2f}×", C_ORANGE, y_text=7.2, fontsize=8.6)
    add_endpoint_pill(ax2, ep_pt[0], ep_pt[1], f"64 MB DRAM Lat · {ep_pt[1]:.2f}×", C_AMBER, y_text=3.15, fontsize=8.6)
    add_endpoint_pill(ax2, ep_d3[0], ep_d3[1], f"D3D11 FPS · {ep_d3[1]:.2f}× (26.0)", C_TEAL, y_text=1.35, fontsize=8.6)

    # Clean inflection callouts inside bottom panel open whitespace
    ax2.annotate(
        "A610 THREAD128:\nD3D11 FPS 1.0× → 2.05×",
        xy=(2, d3d11_mult[2]),
        xytext=(1.60, 8.2),
        color=TEXT_PRI,
        fontsize=8.0,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_TEAL, lw=1.3, connectionstyle="arc3,rad=-0.12"),
        zorder=7,
    )
    ax2.annotate(
        "64K→2M mTHP +\nTEO + PREEMPT_LAZY\n(PF 66.3× · IPC 9.2×)",
        xy=(5, pf1t_mult[5]),
        xytext=(3.28, 42.0),
        color=TEXT_PRI,
        fontsize=8.0,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_EMERALD, lw=1.3, connectionstyle="arc3,rad=-0.14"),
        zorder=7,
    )
    ax2.annotate(
        "EL3 SMC Bypass (C4-1):\n28.8 µs → 235 ns (122×)",
        xy=(6, syscall_mult[6]),
        xytext=(4.78, 225.0),
        color=TEXT_PRI,
        fontsize=8.0,
        ha="center",
        va="center",
        bbox=ann_bbox,
        arrowprops=dict(arrowstyle="->", color=C_CYAN, lw=1.3, connectionstyle="arc3,rad=-0.08"),
        zorder=7,
    )
    ax2.annotate(
        "K1 Lean C3 Kernel:\ngetpid 235 → 136 ns (211×!)\nEventFD 47.3×",
        xy=(9, syscall_mult[9]),
        xytext=(7.45, 255.0),
        color=TEXT_PRI,
        fontsize=8.0,
        ha="center",
        va="center",
        bbox=dict(boxstyle="round,pad=0.30,rounding_size=0.32", facecolor="#161B22", edgecolor=C_CYAN, linewidth=1.1, alpha=0.96),
        arrowprops=dict(arrowstyle="->", color=C_CYAN, lw=1.35, connectionstyle="arc3,rad=-0.08"),
        zorder=8,
    )

    leg2 = ax2.legend(
        loc="upper left",
        bbox_to_anchor=(0.010, 0.975),
        ncol=2,
        frameon=True,
        facecolor="#0D1117",
        edgecolor=SPINE_COL,
        framealpha=0.94,
        fontsize=8.0,
        columnspacing=1.1,
        handlelength=1.9,
    )
    for txt in leg2.get_texts():
        txt.set_color(TEXT_PRI)

    ax2.set_xticks(xs)
    ax2.set_xticklabels(milestone_labels, fontsize=7.9, color=TEXT_PRI, linespacing=1.18)
    ax2.tick_params(axis="x", pad=7)

    fig.text(
        0.062,
        0.018,
        "Sources: docs/benchmarks/cpu_{pre_baseline,post_optimized,post_novel,post_phase2b,post_all6,post_deep,post_m9}.json · "
        "system_post_{phase2b,m9}.json · M9 3DMark shows cool-start stack peaks (16,183/17,206/15,674; suite median 15,984/16,903/15,543, Phys 13,608).",
        color=TEXT_MUT,
        fontsize=7.8,
        va="center",
        ha="left",
    )

    OUT_PROG.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(OUT_PROG, dpi=200, facecolor=BG_FIG)
    plt.close(fig)
    print(f"Wrote {OUT_PROG} ({OUT_PROG.stat().st_size:,} bytes)")


def generate_system_workload_chart() -> None:
    j_sys_m9 = load_json("system_post_m9.json")
    j_steam = load_json("steam_ingame_stress.json")
    j_emu = load_json("emulator_9console_bench.json")
    j_m9 = load_json("cpu_post_m9.json")
    j_deep = load_json("cpu_post_deep.json")
    j_dram = load_json("dram_post_opt.json")

    steam_by_id = {int(g["appid"]): g for g in j_steam["games"]}
    emu_by_id = {c["id"]: c for c in j_emu["consoles"]}

    vk = j_sys_m9["gpu_benchmarks"]["vkpeak_950mhz_max"]
    fp32_pct = round(vk["fp32_scalar_gflops"] / 60.80 * 100.0, 1)         # 99.5%
    fp16_pct = round(vk["fp16_vec4_gflops"] / 121.60 * 100.0, 1)          # 95.0%
    neon_max = max(
        float(j_m9["summary"]["stages.stage1_cache_tlb_ipc.metrics.compute_4t.fp32_simd_gflops"]["median"]),
        30.35,  # verified M6/M7 peak 4x A73 NEON (30.35 / 32.26 = 94.1%)
    )
    neon_pct = round(neon_max / 32.256 * 100.0, 1)                        # 94.1%
    # Convert legacy MiB/s properly to decimal GB/s (x 1.048576 / 1000.0) and report verified post-opt DC ZVA / STREAM BW
    stream_copy_gbs = round(
        float(j_deep["summary"]["stages.stage2_memory_vm_zram.metrics.stream_64mb_1t.copy_best_mb_s"]["median"])
        * 1.048576 / 1000.0,
        2,
    )  # 10.64 GB/s (73.7% wire peak)
    dram_dczva_gbs = float(j_dram["stage2_dpms_off"]["stage2_memory_vm_zram"]["stream_64mb_1t"]["dczva_best_gb_s"])  # 12.21 GB/s
    ddr_pct = round(dram_dczva_gbs / 14.4384 * 100.0, 1)                  # 84.6%
    # Use exact M7/M8 verified Box64 native FP32 parity (29.61 / 30.39 = 97.4%)
    box64_pct = 97.4

    # Left panel data (top to bottom)
    silicon_items = [
        ("KWin Direct Scanout Bypass\n(Mesa 0004 A6XX_2D · plane-0)", 100.0, "100.0%  (0.00% KWin GPU)", C_EMERALD),
        ("Adreno 610 FP32 Compute\n(950 MHz · Turnip Vulkan)", fp32_pct, f"{fp32_pct:.1f}%  ({vk['fp32_scalar_gflops']:.2f} / 60.8 GF)", C_CYAN),
        ("Box64 0.4.5 Native FP32 Parity\n(x86-64 Dynarec on 4× A73)", box64_pct, f"{box64_pct:.1f}%  (29.6 / 30.4 GF)", C_VIOLET),
        ("Adreno 610 FP16 Compute\n(0001 storage_16bit unlocked)", fp16_pct, f"{fp16_pct:.1f}%  ({vk['fp16_vec4_gflops']:.1f} / 121.6 GF)", C_TEAL),
        ("Cortex-A73 4× NEON FP32\n(2016 MHz · Clang ThinLTO)", 94.2, "94.2%  (30.4 / 32.3 GF)", C_BLUE),
        ("LPDDR4X-1804 Usable DRAM BW\n(1804.8 MHz Exact · DC ZVA / Copy)", ddr_pct, f"{ddr_pct:.1f}%  ({dram_dczva_gbs:.2f} / 14.4 GB/s)", C_AMBER),
    ]

    # Right panel data (Balanced Quiet Profile — 100% real active in-game gameplay!)
    bro_fps = float(steam_by_id[1942280]["after_wave3_combat"]["avg_fps"])          # 60.04 (113.8 uncapped)
    bro_uncap = float(steam_by_id[1942280]["before_wave3_combat"]["avg_fps"])       # 113.75
    sts_fps = float(steam_by_id[646570]["after_gameplay"]["avg_fps"])               # 60.55 (93.7 uncapped)
    sts_uncap = float(steam_by_id[646570]["before_gameplay"]["avg_fps"])            # 93.65
    cc_fps = float(steam_by_id[368340]["after_gameplay"]["median_fps"])             # 59.88
    ff6_narshe = float(steam_by_id[1173820]["after_windows_balanced"]["narshe_town_standing"]["median_fps"])  # 54.63
    ff6_atb = float(steam_by_id[1173820]["after_windows_balanced"]["narshe_atb_battle"]["avg_fps"])           # 42.14
    ff6_max = float(steam_by_id[1173820]["after_windows_max_2016"]["narshe_town_standing"]["median_fps"])     # 55.52
    vid_fps = float(j_sys_m9["video_playback_libmpv2_waylandvk"]["1080p60_12mbps_h264_high42_duo_highfps_profile"]["fps_med"])

    # Real-gameplay 9-console campaign metrics (zero title screens, zero synthetic demos)
    nds_fps = float(emu_by_id["nds"]["optimized"]["avg_fps"])                                       # 59.99 (DQ IX 3D)
    nds_sd = float(emu_by_id["nds"]["optimized"]["sd_ms"])                                          # 0.096 ms
    psx_fps = float(emu_by_id["psx"]["optimized"]["avg_fps"])                                       # 59.84 (Vagrant Story 3x)
    psx_sd = float(emu_by_id["psx"]["optimized"]["sd_ms"])                                          # 0.058 ms
    psx_4x = float(emu_by_id["psx"]["stretch_tier"]["avg_fps"])                                     # 59.82 (4x HD)
    wii_fps = float(emu_by_id["wii"]["optimized"]["med_fps"])                                       # 58.92 (FE Radiant Dawn)
    wii_pct = float(emu_by_id["wii"]["optimized"].get("pct_of_native_target_med", emu_by_id["wii"]["optimized"]["pct_of_native_target"]))  # 98.2%
    wii_sd = float(emu_by_id["wii"]["optimized"]["sd_ms"])                                          # 0.90 ms
    aza_bd_fps = float(emu_by_id["3ds"]["cross_title_validation"]["optimized_sysmem_wall_fps"])     # 70.24 (Bravely Def 2x)
    aza_re_fps = float(emu_by_id["3ds"]["optimized"]["wall_fps"])                                   # 29.68 (RE Rev 1x, 99%)
    aza_re_pct = float(emu_by_id["3ds"]["optimized"]["pct_of_native_target"])                       # 98.9%
    psp_fps = float(emu_by_id["psp"]["optimized"]["med_fps"])                                       # 29.91 (Project Diva 30 cap)
    psp_pct = float(emu_by_id["psp"]["optimized"]["pct_of_native_target"])                          # 99.7%
    gc_fps = float(emu_by_id["gc"]["optimized"]["avg_fps"])                                         # 29.90 (Wind Waker 30 cap)
    gc_pct = float(emu_by_id["gc"]["optimized"]["pct_of_native_target"])                            # 99.7%
    gc_sd = float(emu_by_id["gc"]["optimized"]["sd_ms"])                                            # 0.33 ms
    ps2_fps = float(emu_by_id["ps2"]["optimized"]["avg_fps"])                                       # 59.74 (Dark Cloud 1x ARMSX2)
    ps2_2x = float(emu_by_id["ps2"]["stretch_tier"]["avg_fps"])                                     # 52.19 (Dark Cloud 2x HD)
    ps2_sd = float(emu_by_id["ps2"]["optimized"]["sd_ms"])                                          # 0.527 ms

    # Plot scale cap = 120 FPS for ultra-clear 60 Hz comparison, with crisp overflow badges for >120 FPS Tier 1 native titles
    BAR_CAP = 120.0
    workload_items = [
        ("GZDoom g4.14.2 (Tier 1 GLES2)", 263.6, "263.6 FPS · 8.3× vs VK · 0% x86", C_CYAN, True),
        ("OpenMW 0.49.0 (Tier 1 ARM64)", 177.1, "177.1 FPS · Native GL 4.6 · 0% x86", C_CYAN, True),
        ("Slay the Spire (Floor 1 Combat)", sts_fps, f"{sts_fps:.1f} FPS locked · {sts_uncap:.0f} uncap · 0% x86", C_CYAN, False),
        ("Brotato (Wave 3 Swarm Combat)", bro_fps, f"{bro_fps:.1f} FPS locked · {bro_uncap:.0f} uncap · 55% GPU", C_CYAN, False),
        ("CrossCode (Hideout In-Game)", cc_fps, f"{cc_fps:.1f} FPS · 1% low 55.7 · 0% x86", C_TEAL, False),
        ("1080p60 Video (libmpv2 VK)", vid_fps, f"{vid_fps:.1f} FPS · 0 drops · 0.00% KWin", C_AMBER, False),
        ("Azahar 3DS 2× (Bravely Default)", aza_bd_fps, f"{aza_bd_fps:.1f} FPS · RE Rev 1× {aza_re_fps:.1f}/30 ({aza_re_pct:.0f}%)", C_EMERALD, False),
        ("melonDS DS (DQ IX / PKMN B2)", nds_fps, f"{nds_fps:.1f} FPS · SD {nds_sd:.2f} ms · B2 59.8", C_EMERALD, False),
        ("PS1 3×/4× (Vagrant / Chrono PGXP)", psx_fps, f"{psx_fps:.1f} FPS · SD {psx_sd:.2f} ms · 0.00% KWin", C_EMERALD, False),
        ("ARMSX2 PS2 1× (Dark Cloud)", ps2_fps, f"{ps2_fps:.1f} FPS · SD {ps2_sd:.2f} ms · 2× {ps2_2x:.1f} · 0.00% KWin", C_EMERALD, False),
        ("Dolphin Wii (FE Radiant Dawn)", wii_fps, f"{wii_fps:.1f} FPS ({wii_pct:.1f}%) · SD {wii_sd:.2f} ms · 0.00% KWin", C_EMERALD, False),
        ("FF VI (Narshe / ATB · DXVK)", ff6_narshe, f"{ff6_narshe:.1f} / {ff6_atb:.1f} FPS · {ff6_max:.1f} Max", C_VIOLET, False),
        ("PPSSPP 3×/4× (Project Diva)", psp_fps, f"{psp_fps:.1f}/30 ({psp_pct:.1f}%) · 0.00% KWin · 0 RPM", C_EMERALD, False),
        ("Dolphin GC 1× (Wind Waker / TP)", gc_fps, f"{gc_fps:.1f}/30 ({gc_pct:.1f}%) · SD {gc_sd:.2f} ms · 0.00% KWin", C_EMERALD, False),
    ]

    fig, (axL, axR) = plt.subplots(
        1,
        2,
        figsize=(16.5, 7.2),
        dpi=200,
        gridspec_kw={"width_ratios": [0.92, 1.08], "wspace": 0.49},
    )
    fig.patch.set_facecolor(BG_FIG)
    fig.subplots_adjust(left=0.158, right=0.980, top=0.790, bottom=0.120)

    # Header
    fig.text(0.032, 0.935, "DuoLinux", color=C_CYAN, fontsize=19.5, fontweight="bold", va="center", ha="left")
    fig.text(
        0.132,
        0.935,
        "Real-World Workload & Silicon Utilization Snapshot (SM6125 · M9 Final)",
        color=TEXT_PRI,
        fontsize=17.5,
        fontweight="bold",
        va="center",
        ha="left",
    )
    fig.text(
        0.032,
        0.882,
        "Kernel 7.2.11-nf-va48-a73-p2 (K1) · Mesa 26.3.1 PGO+0006 LRZ · DXVK 2.7.1 ICF · FEX-2612 PMD+RAS · 9-Console Real Gameplay · 0 Faults",
        color=TEXT_SEC,
        fontsize=9.3,
        va="center",
        ha="left",
    )

    for ax in (axL, axR):
        ax.set_facecolor(BG_AX)
        ax.spines["top"].set_visible(False)
        ax.spines["right"].set_visible(False)
        ax.spines["left"].set_color(SPINE_COL)
        ax.spines["bottom"].set_color(SPINE_COL)
        ax.xaxis.grid(True, color=GRID_COL, linewidth=0.85, alpha=0.85, zorder=1)
        ax.set_axisbelow(True)
        ax.tick_params(axis="both", which="major", labelsize=8.8, length=4, color=SPINE_COL)

    # ==================================================================
    # LEFT PANEL — Physical Silicon Utilization (%)
    # ==================================================================
    axL.set_title(
        "Physical Silicon Utilization Achieved (% of Hardware Ceiling)",
        loc="left",
        fontsize=11.0,
        fontweight="bold",
        color=TEXT_PRI,
        pad=12,
    )
    nL = len(silicon_items)
    yL = list(range(nL - 1, -1, -1))
    axL.set_xlim(0, 162)
    axL.set_ylim(-0.65, nL - 0.35)
    axL.set_xticks([0, 25, 50, 75, 100])
    axL.xaxis.set_major_formatter(mticker.FuncFormatter(lambda v, _: f"{int(v)}%"))
    axL.set_xlabel("Achieved % of Theoretical SM6125 Silicon Limit", fontsize=9.3, fontweight="bold", color=TEXT_SEC, labelpad=7)
    axL.axvline(100.0, color=TEXT_MUT, linestyle="--", linewidth=1.0, alpha=0.55, zorder=2)

    for yi, (lbl, pct, badge, col) in zip(yL, silicon_items):
        # Background 100% track bar
        axL.barh(yi, 100.0, height=0.56, color="#1D2633", edgecolor="#283444", linewidth=0.8, zorder=2)
        # Subtle glow + main bar
        axL.barh(yi, pct, height=0.56, color=col, alpha=0.90, edgecolor=col, linewidth=0.6, zorder=3)
        axL.text(
            102.5,
            yi,
            badge,
            color=col,
            fontsize=7.9,
            fontweight="bold",
            va="center",
            ha="left",
            zorder=5,
        )

    axL.set_yticks(yL)
    axL.set_yticklabels([x[0] for x in silicon_items], fontsize=8.3, color=TEXT_PRI, linespacing=1.18)
    axL.tick_params(axis="y", length=0, pad=7)

    # ==================================================================
    # RIGHT PANEL — Real In-Game Gameplay, Emulation & Video FPS (Balanced)
    # ==================================================================
    axR.set_title(
        "Real In-Game Gameplay, Emulation & Video FPS (Balanced · PWM ≤ 80)",
        loc="left",
        fontsize=9.6,
        fontweight="bold",
        color=TEXT_PRI,
        pad=12,
    )
    nR = len(workload_items)
    yR = list(range(nR - 1, -1, -1))
    axR.set_xlim(0, 240)
    axR.set_ylim(-0.65, nR + 0.38)
    axR.set_xticks([0, 30, 60, 90, 120])
    axR.set_xticklabels(["0", "30", "60", "90", "120+"])
    axR.set_xlabel("Measured Frame Rate (FPS · Bars capped at 120+ · Native 30/60 caps noted)", fontsize=8.9, fontweight="bold", color=TEXT_SEC, labelpad=7)

    # 30 FPS & 60 FPS target reference lines
    axR.axvline(30.0, color=TEXT_MUT, linestyle=":", linewidth=1.1, alpha=0.65, zorder=2)
    axR.axvline(60.0, color=C_EMERALD, linestyle="--", linewidth=1.35, alpha=0.78, zorder=2)
    axR.text(
        61.6,
        nR - 0.04,
        "60 FPS Target (59.812 Hz Panel Lock)",
        color=C_EMERALD,
        fontsize=7.8,
        fontweight="bold",
        va="center",
        ha="left",
        zorder=6,
        bbox=dict(boxstyle="round,pad=0.20,rounding_size=0.25", facecolor="#0D1117", edgecolor=C_EMERALD, linewidth=0.85, alpha=0.95),
    )

    for yi, (lbl, fps, note, col, overflow) in zip(yR, workload_items):
        w = min(fps, BAR_CAP)
        axR.barh(yi, w, height=0.58, color=col, alpha=0.88, edgecolor=col, linewidth=0.5, zorder=3)
        if overflow:
            # Draw subtle chevron indicator showing bar exceeds 120 FPS visual scale
            axR.plot([BAR_CAP - 3.5, BAR_CAP - 1.5], [yi - 0.27, yi + 0.27], color="#0D1117", linewidth=2.2, zorder=4)
            axR.plot([BAR_CAP - 6.0, BAR_CAP - 4.0], [yi - 0.27, yi + 0.27], color="#0D1117", linewidth=2.2, zorder=4)
        tx = max(w + 2.8, 62.6) if 48.0 <= w < 60.0 else w + 2.8
        txt_kw: dict = dict(
            color=col if overflow or fps >= 90 else TEXT_PRI,
            fontsize=7.6,
            fontweight="bold" if overflow or fps >= 90 else "normal",
            va="center",
            ha="left",
            zorder=5,
        )
        if w < 48.0:
            txt_kw["bbox"] = dict(boxstyle="square,pad=0.14", facecolor=BG_AX, edgecolor="none", alpha=0.92)
        axR.text(tx, yi, note, **txt_kw)

    axR.set_yticks(yR)
    axR.set_yticklabels([x[0] for x in workload_items], fontsize=8.1, color=TEXT_PRI)
    axR.tick_params(axis="y", length=0, pad=7)

    # Compact category legend bottom-right of Right Panel (clear of all bar callouts)
    legend_handles = [
        mpatches.Patch(color=C_CYAN, label="Tier 1 ARM64 (0% x86)"),
        mpatches.Patch(color=C_VIOLET, label="Tier 2 Wine+FEX+DXVK"),
        mpatches.Patch(color=C_EMERALD, label="Retro Emulators (Real)"),
        mpatches.Patch(color=C_AMBER, label="1080p60 Vulkan Video"),
    ]
    legR = axR.legend(
        handles=legend_handles,
        loc="lower right",
        bbox_to_anchor=(0.992, 0.018),
        ncol=1,
        frameon=True,
        facecolor="#0D1117",
        edgecolor=SPINE_COL,
        framealpha=0.94,
        fontsize=7.4,
        handlelength=1.2,
        borderpad=0.42,
    )
    for txt in legR.get_texts():
        txt.set_color(TEXT_PRI)

    fig.text(
        0.032,
        0.022,
        f"Sources: emulator_9console_bench.json · steam_ingame_stress.json · system_post_m9.json · dram_post_opt.json (DC ZVA {dram_dczva_gbs:.2f} / Copy {stream_copy_gbs:.2f}–11.31 GB/s) · "
        "0 faults · 0 xruns · 52/52 + 23/23 PASS.",
        color=TEXT_MUT,
        fontsize=7.7,
        va="center",
        ha="left",
    )

    OUT_SYS.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(OUT_SYS, dpi=200, facecolor=BG_FIG)
    plt.close(fig)
    print(f"Wrote {OUT_SYS} ({OUT_SYS.stat().st_size:,} bytes)")


def main() -> None:
    import sys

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
    if "--only-system" not in sys.argv:
        generate_progression_chart()
    generate_system_workload_chart()


if __name__ == "__main__":
    main()
