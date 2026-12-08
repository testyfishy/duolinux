#!/usr/bin/env python3
"""
Generate the DuoLinux Game-Wise Compatibility CSV & Visual Matrix PNG
directly from docs/benchmarks/game_compatibility_dataset.json.

Outputs:
  1. docs/benchmarks/game_compatibility_dataset.csv
  2. docs/assets/game_compatibility_matrix.png

Usage:
    uv run --python 3.12 --with matplotlib python toolkit/bench/generate-game-matrix.py
"""

from __future__ import annotations

import csv
import json
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.patches as mpatches
import matplotlib.pyplot as plt


REPO_ROOT = Path(__file__).resolve().parents[2]
JSON_PATH = REPO_ROOT / "docs" / "benchmarks" / "game_compatibility_dataset.json"
CSV_PATH = REPO_ROOT / "docs" / "benchmarks" / "game_compatibility_dataset.csv"
PNG_PATH = REPO_ROOT / "docs" / "assets" / "game_compatibility_matrix.png"

# Shared DuoLinux GitHub Dark Palette
BG_FIG = "#0D1117"
BG_CARD = "#131922"
BG_ROW_ALT = "#161E29"
BG_SECTION = "#1A2332"
BG_HEADER = "#111822"
BORDER_SUBTLE = "#243040"
BORDER_STRONG = "#334358"
TRACK_BG = "#212B38"

TEXT_PRI = "#F0F6FC"
TEXT_SEC = "#B6C4D4"
TEXT_MUT = "#8293A6"
TEXT_DIM = "#68788B"
ACCENT_CYAN = "#38BDF8"

# Platform badge colors: (label, fg_hex, bg_hex)
PLATFORM_STYLES: dict[str, tuple[str, str, str]] = {
    "Steam": ("STEAM", "#38BDF8", "#10283B"),
    "SNES": ("SNES", "#A78BFA", "#231B3A"),
    "GBA": ("GBA", "#818CF8", "#1B203D"),
    "NDS": ("NDS", "#2DD4BF", "#0F2D2B"),
    "PS1": ("PS1", "#60A5FA", "#142640"),
    "PSP": ("PSP", "#34D399", "#0F2D24"),
    "3DS": ("3DS", "#F472B6", "#351829"),
    "GameCube": ("GC", "#C084FC", "#291A3B"),
    "Wii": ("WII", "#E2E8F0", "#252E3B"),
    "PS2": ("PS2", "#FB923C", "#362113"),
}

# Status pill colors: (fg_hex, bg_hex, bar_hex)
STATUS_STYLES: dict[str, tuple[str, str, str]] = {
    "Locked": ("#34D399", "#0E2D23", "#22C55E"),
    "Near-Locked": ("#38BDF8", "#10283B", "#38BDF8"),
    "Playable": ("#FBBF24", "#33260F", "#F59E0B"),
    "Partial": ("#FB7185", "#351722", "#F43F5E"),
}

CSV_COLUMNS = [
    "game",
    "platform",
    "scene_tested",
    "resolution",
    "target_fps",
    "avg_fps",
    "low_1pct_fps",
    "sd_ms",
    "pct_of_target",
    "status",
    "date_tested",
    "notes",
]


def load_dataset() -> dict:
    with JSON_PATH.open("r", encoding="utf-8") as fh:
        return json.load(fh)


def write_csv(data: dict) -> None:
    CSV_PATH.parent.mkdir(parents=True, exist_ok=True)
    with CSV_PATH.open("w", encoding="utf-8", newline="") as fh:
        writer = csv.DictWriter(fh, fieldnames=CSV_COLUMNS, lineterminator="\n")
        writer.writeheader()
        for row in data["games"]:
            out = {}
            for col in CSV_COLUMNS:
                val = row.get(col)
                out[col] = "" if val is None else val
            writer.writerow(out)


def fmt_fps(val: float) -> str:
    return f"{val:.1f}"


def fmt_sd(val: float) -> str:
    if val < 1.0:
        return f"{val:.2f}ms"
    return f"{val:.1f}ms"


def draw_rounded_box(
    ax: plt.Axes,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    facecolor: str,
    edgecolor: str = "none",
    linewidth: float = 0.0,
    radius: float = 0.004,
    zorder: int = 3,
) -> None:
    patch = mpatches.FancyBboxPatch(
        (x, y),
        w,
        h,
        boxstyle=f"round,pad=0,rounding_size={radius}",
        facecolor=facecolor,
        edgecolor=edgecolor,
        linewidth=linewidth,
        zorder=zorder,
    )
    ax.add_patch(patch)


def generate_matrix_chart(data: dict) -> None:
    games: list[dict] = data["games"]
    steam_rows = [g for g in games if g.get("category") == "PC / Steam"]
    console_rows = [g for g in games if g.get("category") != "PC / Steam"]

    # Build render items: ("section", title) or ("row", dict, is_repeat_game)
    items: list[tuple] = []

    def append_group(section_title: str, rows: list[dict]) -> None:
        items.append(("section", section_title))
        prev_key = None
        for r in rows:
            key = (r["platform"], r["game"])
            items.append(("row", r, key == prev_key))
            prev_key = key

    steam_unique = len({g["game"] for g in steam_rows})
    console_unique = len({g["game"] for g in console_rows})
    console_platforms = len({g["platform"] for g in console_rows})

    append_group(
        f"PC / STEAM GAMES  ({steam_unique} Titles · {len(steam_rows)} Verified Scenes)",
        steam_rows,
    )
    append_group(
        f"CONSOLE GAMES  ({console_unique} Titles across {console_platforms} Consoles · {len(console_rows)} Verified Runs)",
        console_rows,
    )

    # Geometry in logical units (y goes top-to-bottom via ylim)
    header_h = 0.92
    section_h = 0.66
    row_h = 0.84
    total_table_h = header_h + sum(section_h if it[0] == "section" else row_h for it in items)

    fig_w = 18.0
    fig_h = 13.4

    plt.rcParams["font.family"] = "DejaVu Sans"
    fig = plt.figure(figsize=(fig_w, fig_h), dpi=200, facecolor=BG_FIG)

    # Top title banner
    fig.text(
        0.022,
        0.966,
        "DuoLinux",
        color=ACCENT_CYAN,
        fontsize=18.5,
        fontweight="bold",
        va="top",
        ha="left",
    )
    fig.text(
        0.112,
        0.966,
        "Verified Game Compatibility Matrix",
        color=TEXT_PRI,
        fontsize=18.5,
        fontweight="bold",
        va="top",
        ha="left",
    )
    profile_disp = data["default_profile"].replace("<=", "≤")
    fig.text(
        0.022,
        0.931,
        f"{data['device']}  ·  {profile_disp}  ·  Active In-Game Gameplay Only (No Title Screens)  ·  "
        f"{data['summary']['unique_games']} Games / {data['summary']['tested_entries']} Verified Runs",
        color=TEXT_SEC,
        fontsize=10.0,
        va="top",
        ha="left",
    )

    # Top-right compact status legend pills with counts
    status_counts = data["summary"]["status_counts"]
    legend_defs = [
        ("Locked", f"Locked ≥98% ({status_counts['Locked']})"),
        ("Near-Locked", f"Near-Locked 90–97% ({status_counts['Near-Locked']})"),
        ("Playable", f"Playable 65–89% ({status_counts['Playable']})"),
        ("Partial", f"Partial <65% ({status_counts['Partial']})"),
    ]
    leg_ax = fig.add_axes([0.535, 0.937, 0.443, 0.035])
    leg_ax.set_xlim(0, 1)
    leg_ax.set_ylim(0, 1)
    leg_ax.axis("off")
    leg_ax.set_facecolor(BG_FIG)

    pill_widths = [0.220, 0.295, 0.250, 0.205]
    gap = 0.010
    cur_x = 1.0 - (sum(pill_widths) + gap * (len(pill_widths) - 1))
    for (st, label), pw in zip(legend_defs, pill_widths):
        fg, bg, _ = STATUS_STYLES[st]
        draw_rounded_box(
            leg_ax,
            cur_x,
            0.12,
            pw,
            0.76,
            facecolor=bg,
            edgecolor=fg,
            linewidth=0.95,
            radius=0.014,
            zorder=3,
        )
        leg_ax.text(
            cur_x + pw / 2.0,
            0.50,
            label,
            color=fg,
            fontsize=8.2,
            fontweight="bold",
            va="center",
            ha="center",
            zorder=4,
        )
        cur_x += pw + gap

    # Main matrix axes
    ax = fig.add_axes([0.022, 0.042, 0.956, 0.870])
    ax.set_xlim(0.0, 1.0)
    ax.set_ylim(total_table_h, 0.0)
    ax.axis("off")
    ax.set_facecolor(BG_CARD)

    # Outer table card border
    outer = mpatches.FancyBboxPatch(
        (0.0, 0.0),
        1.0,
        total_table_h,
        boxstyle="round,pad=0,rounding_size=0.008",
        facecolor=BG_CARD,
        edgecolor=BORDER_STRONG,
        linewidth=1.1,
        zorder=1,
        clip_on=False,
    )
    ax.add_patch(outer)

    # Column anchors (0.0 -> 1.0)
    C_PLAT = 0.009
    W_PLAT = 0.056
    C_GAME = 0.075
    C_SCENE = 0.270
    C_PRESET = 0.494
    C_BAR = 0.606
    W_BAR = 0.096
    C_FPS = 0.710
    C_METRIC = 0.770
    C_STAT = 0.863
    W_STAT = 0.068
    C_DATE = 0.963  # centered

    # Column header strip
    ax.add_patch(
        mpatches.Rectangle(
            (0.0, 0.0),
            1.0,
            header_h,
            facecolor=BG_HEADER,
            edgecolor="none",
            zorder=2,
        )
    )
    ax.plot([0.0, 1.0], [header_h, header_h], color=BORDER_STRONG, linewidth=1.1, zorder=4)

    hdr_y = header_h * 0.52
    hdr_kw = dict(color=TEXT_MUT, fontsize=8.8, fontweight="bold", va="center", zorder=5)
    ax.text(C_PLAT + W_PLAT / 2.0, hdr_y, "PLATFORM", ha="center", **hdr_kw)
    ax.text(C_GAME, hdr_y, "GAME", ha="left", **hdr_kw)
    ax.text(C_SCENE, hdr_y, "TESTED GAMEPLAY SCENE", ha="left", **hdr_kw)
    ax.text(C_PRESET, hdr_y, "PRESET", ha="left", **hdr_kw)
    ax.text(C_BAR, hdr_y, "MEASURED PERFORMANCE (TARGET · 1% LOW · FRAME SD)", ha="left", **hdr_kw)
    ax.text(C_STAT + W_STAT / 2.0, hdr_y, "STATUS", ha="center", **hdr_kw)
    ax.text(C_DATE, hdr_y, "DATE", ha="center", **hdr_kw)

    y_cur = header_h
    row_stripe = 0

    for item in items:
        if item[0] == "section":
            _, sec_title = item
            ax.add_patch(
                mpatches.Rectangle(
                    (0.0, y_cur),
                    1.0,
                    section_h,
                    facecolor=BG_SECTION,
                    edgecolor="none",
                    zorder=2,
                )
            )
            ax.plot([0.0, 1.0], [y_cur, y_cur], color=BORDER_STRONG, linewidth=0.95, zorder=4)
            ax.plot(
                [0.0, 1.0],
                [y_cur + section_h, y_cur + section_h],
                color=BORDER_STRONG,
                linewidth=0.85,
                zorder=4,
            )
            ax.text(
                0.011,
                y_cur + section_h * 0.52,
                sec_title,
                color=ACCENT_CYAN,
                fontsize=8.6,
                fontweight="bold",
                va="center",
                ha="left",
                zorder=5,
            )
            y_cur += section_h
            row_stripe = 0
            continue

        _, r, is_repeat = item
        bg = BG_CARD if (row_stripe % 2 == 0) else BG_ROW_ALT
        ax.add_patch(
            mpatches.Rectangle(
                (0.0, y_cur),
                1.0,
                row_h,
                facecolor=bg,
                edgecolor="none",
                zorder=2,
            )
        )
        if row_stripe > 0:
            div_col = BORDER_SUBTLE if not is_repeat else "#1D2634"
            ax.plot([0.008, 0.992], [y_cur, y_cur], color=div_col, linewidth=0.65, zorder=3)

        yc = y_cur + row_h * 0.50

        # 1. Platform pill
        plat_label, p_fg, p_bg = PLATFORM_STYLES[r["platform"]]
        pill_h = row_h * 0.56
        draw_rounded_box(
            ax,
            C_PLAT,
            yc - pill_h / 2.0,
            W_PLAT,
            pill_h,
            facecolor=p_bg,
            edgecolor=p_fg,
            linewidth=0.85,
            radius=0.0035,
            zorder=4,
        )
        ax.text(
            C_PLAT + W_PLAT / 2.0,
            yc,
            plat_label,
            color=p_fg,
            fontsize=7.9,
            fontweight="bold",
            va="center",
            ha="center",
            zorder=5,
        )

        # 2. Game title (subtle softer shade on consecutive preset/scene rows)
        if is_repeat:
            ax.text(
                C_GAME,
                yc,
                r["game"],
                color=TEXT_MUT,
                fontsize=9.1,
                fontweight="normal",
                va="center",
                ha="left",
                zorder=5,
            )
        else:
            ax.text(
                C_GAME,
                yc,
                r["game"],
                color=TEXT_PRI,
                fontsize=9.3,
                fontweight="bold",
                va="center",
                ha="left",
                zorder=5,
            )

        # 3. Tested gameplay scene
        ax.text(
            C_SCENE,
            yc,
            r["scene_tested"],
            color=TEXT_SEC,
            fontsize=8.7,
            va="center",
            ha="left",
            zorder=5,
        )

        # 4. Preset / Resolution
        res_text = r["resolution"].replace("x", "×").replace("->", "→")
        ax.text(
            C_PRESET,
            yc,
            res_text,
            color=TEXT_PRI if ("Default" in r["notes"] or "Recommended" in r["notes"] or "1x" in r["resolution"] or "60 Hz" in r["resolution"] or "540p" in r["resolution"]) else TEXT_SEC,
            fontsize=8.6,
            va="center",
            ha="left",
            zorder=5,
        )

        # 5. Horizontal % of target bar + exact metrics
        s_fg, s_bg, s_bar = STATUS_STYLES[r["status"]]
        pct = min(max(float(r["pct_of_target"]), 0.0), 100.0)
        bar_h = row_h * 0.34
        bar_y = yc - bar_h / 2.0

        # Background track
        draw_rounded_box(
            ax,
            C_BAR,
            bar_y,
            W_BAR,
            bar_h,
            facecolor=TRACK_BG,
            edgecolor="#2C394B",
            linewidth=0.6,
            radius=0.0025,
            zorder=3,
        )
        # Filled progress bar
        fill_w = max(W_BAR * (pct / 100.0), 0.003)
        draw_rounded_box(
            ax,
            C_BAR,
            bar_y,
            fill_w,
            bar_h,
            facecolor=s_bar,
            edgecolor="none",
            radius=0.0025,
            zorder=4,
        )

        # Avg FPS / Target
        fps_str = f"{fmt_fps(r['avg_fps'])} / {r['target_fps']}"
        ax.text(
            C_FPS,
            yc,
            fps_str,
            color=TEXT_PRI,
            fontsize=8.9,
            fontweight="bold",
            va="center",
            ha="left",
            zorder=5,
        )

        # Secondary telemetry: 1% low & SD (or wall-clock % note for overlay-free 3DS)
        if r["low_1pct_fps"] is not None and r["sd_ms"] is not None:
            metric_str = f"1% {fmt_fps(r['low_1pct_fps'])}  ·  SD {fmt_sd(r['sd_ms'])}"
        else:
            pct_disp = "100%+" if r["avg_fps"] > r["target_fps"] else f"{r['pct_of_target']:.1f}%"
            metric_str = f"{pct_disp} (wall-clock)"
        ax.text(
            C_METRIC,
            yc,
            metric_str,
            color=TEXT_MUT,
            fontsize=8.2,
            va="center",
            ha="left",
            zorder=5,
        )

        # 6. Status pill
        draw_rounded_box(
            ax,
            C_STAT,
            yc - pill_h / 2.0,
            W_STAT,
            pill_h,
            facecolor=s_bg,
            edgecolor=s_fg,
            linewidth=0.85,
            radius=0.0035,
            zorder=4,
        )
        ax.text(
            C_STAT + W_STAT / 2.0,
            yc,
            r["status"],
            color=s_fg,
            fontsize=8.0,
            fontweight="bold",
            va="center",
            ha="center",
            zorder=5,
        )

        # 7. Date tested
        ax.text(
            C_DATE,
            yc,
            r["date_tested"],
            color=TEXT_MUT,
            fontsize=8.3,
            family="DejaVu Sans Mono",
            va="center",
            ha="center",
            zorder=5,
        )

        y_cur += row_h
        row_stripe += 1

    # Footer
    fig.text(
        0.022,
        0.017,
        "Data: docs/benchmarks/game_compatibility_dataset.json & .csv  ·  PS2 uses ARMSX2 3.0.1 (user BIOS; Play! HLE fallback)  ·  "
        "3DS wall-clock FPS measured without overlay overhead  ·  Dates in UTC (YYYY-MM-DD)",
        color=TEXT_DIM,
        fontsize=8.4,
        va="bottom",
        ha="left",
    )

    PNG_PATH.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(PNG_PATH, dpi=200, facecolor=BG_FIG)
    plt.close(fig)


def main() -> None:
    data = load_dataset()
    write_csv(data)
    generate_matrix_chart(data)
    print(f"Wrote {CSV_PATH} ({len(data['games'])} rows)")
    print(f"Wrote {PNG_PATH}")


if __name__ == "__main__":
    main()
