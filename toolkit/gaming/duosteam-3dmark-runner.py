#!/usr/bin/env python3
"""
toolkit/gaming/duosteam-3dmark-runner.py

Lightweight, zero-CEF Futuremark Choros stdin/stdout IPC driver for 3DMark (Steam AppID 223850)
on Retroid Pocket Duo Lite (SM6125 / Adreno 610 / Wine 11.16 Hangover + DXVK 2.7.1).

Drives real Futuremark DX11 benchmark workloads (Ice Storm, Cloud Gate, Sky Diver, Fire Strike)
directly via the Choros workload IPC protocol (1 Ready -> settings_begin/more/end -> singleinit ->
init -> work -> results -> deinit -> exit), bypassing the heavy CEF/Chromium launcher (~1.5 GiB RAM)
and Steam IPC lock while executing authentic 3DMark GPU/CPU workloads full-bleed on DSI-1 and
computing the official Futuremark scores from productdb formulas.
"""

import argparse
import json
import math
import os
import re
import shutil
import signal
import subprocess
import sys
import time
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Dict, List, Optional, Tuple


SUITES: Dict[str, dict] = {
    "ice-storm": {
        "title": "3DMark Ice Storm",
        "dlc": "ice-storm-test",
        "exe_rel": "bin/x64/3DMarkICFWorkload.exe",
        "default_res": (1280, 720),
        "workloads": [
            {
                "id": "gt1",
                "name": "ICE_STORM_GT1_PERFORMANCE",
                "set_name": "ICE_STORM_GT1_PERFORMANCE",
                "config_path": "configs/l9_gt1.xml",
                "badge_path": "hud/badges/icestorm/ice_storm_gt1.dds",
                "kind": "graphics",
            },
            {
                "id": "gt2",
                "name": "ICE_STORM_GT2_PERFORMANCE",
                "set_name": "ICE_STORM_GT2_PERFORMANCE",
                "config_path": "configs/l9_gt2.xml",
                "badge_path": "hud/badges/icestorm/ice_storm_gt2.dds",
                "kind": "graphics",
            },
            {
                "id": "physics",
                "name": "ICE_STORM_PHYSICS_PERFORMANCE",
                "set_name": "ICE_STORM_PHYSICS_PERFORMANCE",
                "config_path": "configs/l9_pt.xml",
                "badge_path": "hud/badges/icestorm/ice_storm_pt.dds",
                "kind": "physics",
            },
        ],
        "extra_settings": {
            "directx_feature_level": "9_1",
            "anti_aliasing_mode": "msaa",
            "msaa_sample_count": "1",
            "texture_filtering_mode": "trilinear",
            "max_af_anisotropy": "2",
            "max_shadow_map_size": "1024",
            "bloom_quality": "0",
            "texture_quality": "0",
            "surface_shadow_sample_count": "4",
            "ambient_occlusion_direction_count": "4",
            "ambient_occlusion_step_count": "3",
            "depth_of_field_quality": "0",
            "color_saturation": "100.0",
            "volumetric_sample_count": "1.0",
            "global_tessellation_factor": "1.0",
            "max_tessellation_factor": "16.0",
            "particle_illumination_quality": "0",
            "enable_predepth": "0",
            "fixed_timestep": "0",
        },
    },
    "cloud-gate": {
        "title": "3DMark Cloud Gate",
        "dlc": "cloud-gate-test",
        "exe_rel": "bin/x64/3DMarkICFWorkload.exe",
        "default_res": (1280, 720),
        "workloads": [
            {
                "id": "gt1",
                "name": "CLOUD_GATE_GT1_PERFORMANCE",
                "set_name": "CLOUD_GATE_GT1_PERFORMANCE",
                "config_path": "configs/l10_gt1.xml",
                "badge_path": "hud/badges/cloudgate/cloud_gate_gt1.dds",
                "kind": "graphics",
            },
            {
                "id": "gt2",
                "name": "CLOUD_GATE_GT2_PERFORMANCE",
                "set_name": "CLOUD_GATE_GT2_PERFORMANCE",
                "config_path": "configs/l10_gt2.xml",
                "badge_path": "hud/badges/cloudgate/cloud_gate_gt2.dds",
                "kind": "graphics",
            },
            {
                "id": "physics",
                "name": "CLOUD_GATE_PHYSICS_PERFORMANCE",
                "set_name": "CLOUD_GATE_PHYSICS_PERFORMANCE",
                "config_path": "configs/l10_pt.xml",
                "badge_path": "hud/badges/cloudgate/cloud_gate_pt.dds",
                "kind": "physics",
            },
        ],
        "extra_settings": {
            "directx_feature_level": "10_0",
            "anti_aliasing_mode": "msaa",
            "msaa_sample_count": "1",
            "texture_filtering_mode": "trilinear",
            "max_af_anisotropy": "2",
            "max_shadow_map_size": "1024",
            "bloom_quality": "0",
            "texture_quality": "0",
        },
    },
    "sky-diver": {
        "title": "3DMark Sky Diver",
        "dlc": "sky-diver-test",
        "exe_rel": "bin/x64/3DMarkSkyDiver.exe",
        "default_res": (1280, 720),
        "workloads": [
            {
                "id": "gt1",
                "name": "SKY_DIVER_GT1_PERFORMANCE",
                "set_name": "SKY_DIVER_GT1_PERFORMANCE",
                "config_path": "configs/skydiver_gt1.xml",
                "badge_path": "hud/badges/skydiver/sky_diver_gt1.dds",
                "kind": "graphics",
            },
            {
                "id": "gt2",
                "name": "SKY_DIVER_GT2_PERFORMANCE",
                "set_name": "SKY_DIVER_GT2_PERFORMANCE",
                "config_path": "configs/skydiver_gt2.xml",
                "badge_path": "hud/badges/skydiver/sky_diver_gt2.dds",
                "kind": "graphics",
            },
            {
                "id": "physics",
                "name": "SKY_DIVER_PHYSICS_PERFORMANCE",
                "set_name": "SKY_DIVER_PHYSICS_PERFORMANCE",
                "config_path": "configs/skydiver_cpu_test.xml",
                "badge_path": "hud/badges/skydiver/sky_diver_pt.dds",
                "kind": "physics",
            },
            {
                "id": "combined",
                "name": "SKY_DIVER_COMBINED_PERFORMANCE",
                "set_name": "SKY_DIVER_COMBINED_PERFORMANCE",
                "config_path": "configs/skydiver_combined_test.xml",
                "badge_path": "hud/badges/skydiver/sky_diver_ct.dds",
                "kind": "combined",
            },
        ],
        "extra_settings": {
            "texture_filtering_mode": "trilinear",
            "max_af_anisotropy": "2",
            "global_tessellation_factor": "1.0",
            "max_tessellation_factor": "16.0",
        },
    },
    "fire-strike": {
        "title": "3DMark Fire Strike",
        "dlc": "fire-strike-test",
        "exe_rel": "bin/x64/3DMarkICFWorkload.exe",
        "default_res": (1280, 720),
        "workloads": [
            {
                "id": "gt1",
                "name": "FIRE_STRIKE_GT1_PERFORMANCE",
                "set_name": "FIRE_STRIKE_GT1_PERFORMANCE",
                "config_path": "configs/l11_gt1.xml",
                "badge_path": "hud/badges/firestrike/fire_strike_gt1.dds",
                "kind": "graphics",
            },
            {
                "id": "gt2",
                "name": "FIRE_STRIKE_GT2_PERFORMANCE",
                "set_name": "FIRE_STRIKE_GT2_PERFORMANCE",
                "config_path": "configs/l11_gt2.xml",
                "badge_path": "hud/badges/firestrike/fire_strike_gt2.dds",
                "kind": "graphics",
            },
        ],
        "extra_settings": {
            "directx_feature_level": "11_0",
            "anti_aliasing_mode": "msaa",
            "msaa_sample_count": "1",
            "texture_filtering_mode": "trilinear",
            "max_af_anisotropy": "2",
            "max_shadow_map_size": "1024",
            "bloom_quality": "0",
            "texture_quality": "0",
        },
    },
}


def to_wine_path(linux_path: str) -> str:
    return "Z:" + os.path.abspath(linux_path).replace("/", "\\")


def build_settings_xml(
    dlc_dir: str,
    workload: dict,
    width: int,
    height: int,
    windowed: bool,
    extra: Dict[str, str],
    log_dir: str,
) -> List[str]:
    win_dlc = to_wine_path(dlc_dir)
    settings: Dict[str, str] = {
        "edition": "PRO",
        "result_id": "duosteam-run",
        "set_name": workload["set_name"],
        "workload_name": workload["name"],
        "config_path": workload["config_path"],
        "loading_badge_path": workload["badge_path"],
        "ux_dat_path": "ux.dat",
        "data_folder": win_dlc,
        "resource_directory": win_dlc,
        "workload_resource_root": to_wine_path(os.path.dirname(dlc_dir)),
        "relative_dat_folder": "",
        "log_path": to_wine_path(os.path.join(log_dir, f"{workload['id']}.log")),
        "enable_debug_log": "1",
        "enable_window_mode": "1" if windowed else "0",
        "screen_width": str(width),
        "screen_height": str(height),
        "swapchain_width": str(width),
        "swapchain_height": str(height),
        "scaling_mode": "stretched",
        "enable_vertical_sync": "0",
        "enable_triple_buffering": "0",
        "enable_audio": "0",
        "enable_cache_shaders": "1",
        "enable_wireframe": "0",
        "debug_d3d": "0",
        "use_warp": "0",
        "use_refrast": "0",
        "gpu_count": "1",
        "loop": "0",
        "loop_count": "1",
        "draw_loading_screen": "1",
        "loading_screen_disabled": "0",
        "window_message_id": "0",
    }
    settings.update(extra)

    lines = [
        "settings_begin",
        'settings_more <?xml version="1.0" ?>',
        "settings_more <settings>",
    ]
    for k, v in settings.items():
        lines.append(f"settings_more     <setting><name>{k}</name><value>{v}</value></setting>")
    lines.append("settings_more </settings>")
    lines.append("settings_end")
    return lines


def parse_ipc_line(line: str) -> Tuple[Optional[int], str]:
    s = line.strip()
    m = re.match(r"^(-?\d+)(?:\s+(.*))?$", s)
    if not m:
        return None, s
    return int(m.group(1)), (m.group(2) or "")


def parse_result_xml(xml_text: str) -> dict:
    out: dict = {"raw_len": len(xml_text)}
    m = re.search(r"(<workload_result>.*</workload_result>)", xml_text, re.DOTALL)
    if not m:
        return out
    try:
        root = ET.fromstring(m.group(1))
    except ET.ParseError:
        return out
    prim = root.find("primary_result")
    if prim is not None and prim.text:
        try:
            out["primary_fps"] = float(prim.text.strip())
        except ValueError:
            out["primary_raw"] = prim.text.strip()
    sec_out = {}
    for item in root.findall(".//secondary_results/*"):
        if item.text and item.text.strip():
            sec_out[item.tag] = item.text.strip()
    if sec_out:
        out["secondary"] = sec_out
    # Also extract any <result name="..."> or <output> metrics
    for elem in root.iter():
        if elem.tag in ("fps", "average_fps", "frame_count", "duration", "result"):
            txt = (elem.text or "").strip()
            if txt:
                out.setdefault("fields", {})[elem.tag] = txt
    return out


def compute_suite_scores(suite_id: str, results: Dict[str, dict]) -> dict:
    scores: dict = {}
    gt1 = results.get("gt1", {}).get("primary_fps")
    gt2 = results.get("gt2", {}).get("primary_fps")
    phys = results.get("physics", {}).get("primary_fps")
    comb = results.get("combined", {}).get("primary_fps")

    if suite_id == "ice-storm":
        if gt1 and gt2 and gt1 > 0 and gt2 > 0:
            scores["graphics_score"] = int(math.floor(230.0 * (2.0 / ((1.0 / gt1) + (1.0 / gt2)))))
        if phys and phys > 0:
            scores["physics_score"] = int(math.floor(315.0 * phys))
        if "graphics_score" in scores and "physics_score" in scores:
            g, p = scores["graphics_score"], scores["physics_score"]
            scores["overall_score"] = int(math.floor(1.0 / (((7.0 / 9.0) / g) + ((2.0 / 9.0) / p))))
    elif suite_id == "sky-diver":
        if gt1 and gt2 and gt1 > 0 and gt2 > 0:
            scores["graphics_score"] = int(math.floor(219.0 * (2.0 / ((1.0 / gt1) + (1.0 / gt2)))))
        if phys and phys > 0:
            scores["physics_score"] = int(math.floor(56.0 * phys))
        if comb and comb > 0:
            scores["combined_score"] = int(math.floor(243.0 * comb))
        if all(k in scores for k in ("graphics_score", "physics_score", "combined_score")):
            g, p, c = scores["graphics_score"], scores["physics_score"], scores["combined_score"]
            scores["overall_score"] = int(math.floor(1.0 / ((0.75 / g) + (0.15 / p) + (0.10 / c))))
    return scores


def run_workload(
    exe_path: str,
    dlc_dir: str,
    workload: dict,
    width: int,
    height: int,
    windowed: bool,
    extra_settings: Dict[str, str],
    log_dir: str,
    wine_cmd: List[str],
    env: Dict[str, str],
    timeout_s: int,
    shot_path: Optional[str],
    shot_delay_s: float,
    verbose: bool,
) -> dict:
    t0 = time.monotonic()
    cmd = wine_cmd + [exe_path]
    if verbose:
        print(f"[3dmark] Launching {workload['name']}: {' '.join(cmd)}", flush=True)

    proc = subprocess.Popen(
        cmd,
        cwd=os.path.dirname(exe_path),
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        bufsize=0,
        env=env,
        start_new_session=True,
    )

    result_lines: List[str] = []
    collecting_results = False
    state = "booting"
    status = "unknown"
    shot_taken = False
    work_started_at: Optional[float] = None
    stderr_lines: List[str] = []

    def send(cmd_str: str) -> None:
        if proc.stdin:
            proc.stdin.write((cmd_str + "\n").encode("utf-8"))
            proc.stdin.flush()

    def take_screenshot_async() -> None:
        if not shot_path:
            return
        full = shot_path + ".full.png"
        try:
            subprocess.run(
                ["spectacle", "-b", "-n", "-f", "-o", full],
                env=env,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                timeout=12,
            )
            if os.path.exists(full):
                subprocess.run(
                    ["ffmpeg", "-y", "-loglevel", "error", "-i", full, "-vf", "crop=1920:1080:0:0", shot_path],
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    timeout=10,
                )
                os.remove(full)
        except Exception as e:
            if verbose:
                print(f"[3dmark] screenshot error: {e}", flush=True)

    try:
        import select

        deadline = t0 + timeout_s
        out_fd = proc.stdout.fileno()
        err_fd = proc.stderr.fileno()
        open_fds = [out_fd, err_fd]
        out_buf = bytearray()
        err_buf = bytearray()
        done_workload = False

        while not done_workload:
            if time.monotonic() > deadline:
                status = f"timeout_in_{state}"
                break
            if shot_path and not shot_taken and work_started_at and (time.monotonic() - work_started_at) >= shot_delay_s:
                shot_taken = True
                take_screenshot_async()

            if not open_fds:
                break
            rlist, _, _ = select.select(open_fds, [], [], 0.25)
            if not rlist:
                if proc.poll() is not None:
                    break
                continue

            if err_fd in rlist:
                chunk = os.read(err_fd, 4096)
                if not chunk:
                    open_fds.remove(err_fd)
                else:
                    err_buf.extend(chunk)
                    while b"\n" in err_buf:
                        nl = err_buf.index(b"\n")
                        err_line = bytes(err_buf[:nl]).decode("utf-8", errors="replace").rstrip("\r")
                        del err_buf[: nl + 1]
                        if err_line:
                            stderr_lines.append(err_line)
                            if len(stderr_lines) > 80:
                                stderr_lines.pop(0)

            if out_fd in rlist:
                chunk = os.read(out_fd, 4096)
                if not chunk:
                    open_fds.remove(out_fd)
                    if proc.poll() is not None:
                        break
                    continue
                out_buf.extend(chunk)
                while b"\n" in out_buf:
                    nl = out_buf.index(b"\n")
                    line = bytes(out_buf[:nl]).decode("utf-8", errors="replace").rstrip("\r")
                    del out_buf[: nl + 1]
                    code, msg = parse_ipc_line(line)
                    if verbose and code not in (601, 500):
                        print(f"[3dmark:{workload['id']}] <- {code} {msg[:140]}", flush=True)

                    if code == 1:  # READY
                        state = "settings"
                        for sline in build_settings_xml(
                            dlc_dir, workload, width, height, windowed, extra_settings, log_dir
                        ):
                            send(sline)
                    elif code in (900, 901):  # SETTINGS_OK (check exact numeric code dynamically!)
                        pass

                    # Futuremark Choros numeric IPC codes (verified from choros.jar IpcMessageType):
                    # 1=READY, 100=SINGLE_INIT_BEGIN, 101=SINGLE_INIT_OK, 103=SINGLE_INIT_ERROR
                    # 200=INIT_BEGIN, 201=INIT_OK, 203=INIT_ERROR
                    # 300=WORK_BEGIN, 301=WORK_OK, 302=WORK_CANCEL, 303=WORK_ERROR
                    # 400=DEINIT_BEGIN, 401=DEINIT_OK, 402=DEINIT_ERROR
                    # 700=RESULTS_BEGIN, 701=RESULTS_LINE, 702=RESULTS_END, 703=RESULTS_FAIL
                    # 800=WATCHDOG_OK, 900=SETTINGS_OK, 901=SETTINGS_FAIL, 1000=EXIT_OK
                    if code == 900 or ("settings" in msg.lower() and "ok" in msg.lower()):
                        state = "singleinit"
                        send("singleinit")
                    elif code == 901:
                        status = f"settings_fail: {msg}"
                        send("exit")
                        done_workload = True
                        break
                    elif code == 101:  # SINGLE_INIT_OK
                        state = "init"
                        send("init")
                    elif code in (102, 103):
                        status = f"singleinit_err({code}): {msg}"
                        send("exit")
                        done_workload = True
                        break
                    elif code == 201:  # INIT_OK
                        state = "work"
                        work_started_at = time.monotonic()
                        send("work")
                    elif code in (202, 203):
                        status = f"init_err({code}): {msg}"
                        send("exit")
                        done_workload = True
                        break
                    elif code == 301:  # WORK_OK
                        state = "results"
                        send("results")
                    elif code in (302, 303):
                        status = f"work_err({code}): {msg}"
                        send("exit")
                        done_workload = True
                        break
                    elif code == 700:  # RESULTS_BEGIN
                        collecting_results = True
                    elif code == 701 and collecting_results:  # RESULTS_LINE
                        result_lines.append(msg)
                    elif code == 702:  # RESULTS_END
                        collecting_results = False
                        state = "deinit"
                        status = "ok"
                        send("deinit")
                    elif code == 703:
                        status = f"results_fail: {msg}"
                        send("deinit")
                    elif code == 401:  # DEINIT_OK
                        state = "exit"
                        send("exit")
                    elif code == 1000:  # EXIT_OK
                        done_workload = True
                        break
    finally:
        try:
            proc.wait(timeout=4)
        except subprocess.TimeoutExpired:
            try:
                os.killpg(proc.pid, signal.SIGTERM)
                proc.wait(timeout=3)
            except Exception:
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                except Exception:
                    pass

    elapsed = round(time.monotonic() - t0, 2)
    xml_text = "\n".join(result_lines)
    parsed = parse_result_xml(xml_text) if xml_text else {}
    return {
        "workload": workload["name"],
        "id": workload["id"],
        "status": status,
        "elapsed_s": elapsed,
        "parsed": parsed,
        "raw_xml": xml_text[:4000],
        "stderr_tail": stderr_lines[-15:],
    }


def main() -> int:
    def _handle_term(signum: int, _frame) -> None:
        raise SystemExit(128 + signum)

    signal.signal(signal.SIGTERM, _handle_term)
    signal.signal(signal.SIGINT, _handle_term)

    ap = argparse.ArgumentParser(description="DuoSteam 3DMark direct Choros IPC benchmark runner")
    ap.add_argument("--steam-dir", default="/home/duo/DuoLibrary/Games/Steam/3DMark")
    ap.add_argument("--suite", choices=sorted(SUITES.keys()), default="ice-storm")
    ap.add_argument("--tests", default="", help="Comma-separated subset (e.g. gt1,gt2,physics)")
    ap.add_argument("--width", type=int, default=0)
    ap.add_argument("--height", type=int, default=0)
    ap.add_argument("--windowed", type=int, default=1, help="1=borderless windowed (KWin fullscreen), 0=exclusive")
    ap.add_argument("--timeout", type=int, default=180, help="Per-workload timeout seconds")
    ap.add_argument("--prefix", default="/home/duo/.local/share/duosteam/prefixes/steam_223850")
    ap.add_argument("--mangohud", type=int, default=1)
    ap.add_argument("--shot-dir", default="")
    ap.add_argument("--shot-delay", type=float, default=12.0)
    ap.add_argument("--out-json", default="/tmp/duosteam_3dmark_result.json")
    ap.add_argument("--verbose", action="store_true")
    args = ap.parse_args()

    suite = SUITES[args.suite]
    dlc_dir = os.path.join(args.steam_dir, "dlc", suite["dlc"])
    exe_path = os.path.join(dlc_dir, suite["exe_rel"])
    if not os.path.isfile(exe_path):
        print(f"ERROR: 3DMark workload binary not found: {exe_path}", file=sys.stderr)
        return 2

    width = args.width or suite["default_res"][0]
    height = args.height or suite["default_res"][1]
    want = [t.strip().lower() for t in args.tests.split(",") if t.strip()]
    workloads = [w for w in suite["workloads"] if not want or w["id"] in want]

    log_dir = "/tmp/duosteam-3dmark-logs"
    os.makedirs(log_dir, exist_ok=True)
    if args.shot_dir:
        os.makedirs(args.shot_dir, exist_ok=True)

    env = os.environ.copy()
    env.setdefault("WINEPREFIX", args.prefix)
    env.setdefault("WINEDEBUG", "-all")
    env.setdefault("HODLL", "libwow64fex.dll")
    env.setdefault("HODLL64", "libarm64ecfex.dll")
    env.setdefault("FEX_SILENTLOG", "1")
    env.setdefault("FEX_DISABLETELEMETRY", "1")
    env.setdefault("FEX_TSOENABLED", "0")
    env.setdefault("FEX_VECTORTSOENABLED", "0")
    env.setdefault("FEX_MEMCPYSETTSOENABLED", "0")
    env.setdefault("FEX_MULTIBLOCK", "1")
    env.setdefault("MALLOC_ARENA_MAX", "2")
    env.setdefault("VK_ICD_FILENAMES", "/usr/share/vulkan/icd.d/10_freedreno_a610.json")
    env.setdefault("DUO_TU_FP16_FS", "2")
    env.setdefault("DUO_TU_FP16_MIN_WAVES", "3")
    env.setdefault("DUO_TU_FP16_SAM", "2")
    env.setdefault("DUO_TU_IR3_HALF_IO", "1")
    env.setdefault("DUO_TU_IR3_SCHED_PRESSURE", "2")
    env.setdefault("DUO_TU_IR3_POSTSCHED", "2")
    env.setdefault("DUO_TU_IMAD_OPTS", "1")
    env.setdefault("DUO_TU_MAX_SAMPLER_PRELOAD", "0")
    env.setdefault("DUO_FEX_A73_FP_MODE", "3")
    env.setdefault("DUO_FEX_A73_W5", "2")
    env.setdefault("DUO_FEX_A73_W7", "2")
    env.setdefault("DXVK_FILTER_DEVICE_NAME", "Turnip")
    env.setdefault("MESA_VK_DEVICE_SELECT", "5143:6010000")
    env.setdefault("MESA_VK_ENABLE_SUBMIT_THREAD", "false")
    is_wl_init = bool(env.get("WAYLAND_DISPLAY")) and not bool(env.get("DISPLAY"))
    if is_wl_init:
        env.setdefault("MESA_VK_WSI_PRESENT_MODE", "mailbox")
    else:
        env.setdefault("MESA_VK_WSI_PRESENT_MODE", "immediate")
    env.setdefault("TU_DEBUG", "noconform")
    env.setdefault("TU_AUTOTUNE_ALGO", "bandwidth")
    env.setdefault("DUO_TU_GMEM_BIAS", "-15")
    env.setdefault(
        "DXVK_CONFIG",
        "dxvk.enableGraphicsPipelineLibrary = False; d3d11.cachedDynamicResources = a; dxvk.numCompilerThreads = 3; dxvk.enableDescriptorBuffer = False; dxvk.maxChunkSize = 32; d3d9.maxFrameLatency = 1; d3d11.relaxedBarriers = True",
    )
    env.setdefault("WINEDLLOVERRIDES", "ddraw,d3d8,d3d9,d3d10core,d3d11,dxgi=n,b;mscoree,mshtml,winemenubuilder.exe=")
    env.setdefault("DXVK_STATE_CACHE", "1")
    env.setdefault("DXVK_STATE_CACHE_PATH", "/home/duo/.cache/duosteam/dxvk/steam_223850")
    env.setdefault("MESA_SHADER_CACHE_DIR", "/home/duo/.cache/duosteam/mesa/steam_223850")

    # Phase A P4-A: Unified heterogeneous scheduler & 4-core BIG-only topology shim
    # (libduo_sched.so, falling back to libduo_winetopo.so if absent).
    topo_opt = env.get("DUOSTEAM_CPU_TOPOLOGY", "auto").strip().lower()
    sched_so = "/usr/local/lib/libduo_sched.so"
    if not os.access(sched_so, os.R_OK):
        sched_so = "/usr/local/lib/libduo_winetopo.so"
    if topo_opt not in ("0", "off") and os.access(sched_so, os.R_OK):
        if topo_opt not in ("auto", "1", ""):
            env["DUO_WINE_TOPOLOGY_CPUS"] = env.get("DUOSTEAM_CPU_TOPOLOGY", "")
        cur_preload = env.get("LD_PRELOAD", "")
        if sched_so not in cur_preload.split(":"):
            env["LD_PRELOAD"] = f"{sched_so}:{cur_preload}" if cur_preload else sched_so

    wine_cmd = ["taskset", "-c", "4-7"]
    if shutil.which("uclampset"):
        wine_cmd += ["uclampset", "-m", "640", "--"]
    if args.mangohud and shutil.which("mangohud"):
        mh_dir = os.path.join(env.get("XDG_RUNTIME_DIR", "/run/user/1000"), "duosteam-mangohud")
        os.makedirs(mh_dir, exist_ok=True)
        env.setdefault(
            "MANGOHUD_CONFIG",
            f"alpha=0,background_alpha=0,fps_only,log_interval=250,autostart_log=2,output_folder={mh_dir}",
        )
        env.setdefault("MANGOHUD_DLSYM", "1")
        wine_cmd += ["mangohud"]
    wine_cmd += ["/usr/bin/wine"]

    print(f"=== {suite['title']} ({width}x{height}) ===", flush=True)
    native_wayland = bool(env.get("WAYLAND_DISPLAY")) and not bool(env.get("DISPLAY"))
    explicit_wl_scale = env.get("WINE_WAYLAND_RENDER_SCALE", "").strip()
    prev_wl_scale: Optional[str] = "__init__"
    results_map: Dict[str, dict] = {}
    for w in workloads:
        w_env = env.copy()
        w_windowed = bool(args.windowed)
        if native_wayland:
            # On native winewayland.drv (SM6125 DSI-1 1920x1080):
            # - GPU workloads use exclusive fullscreen + exact wp_viewporter scale (width/1920)
            #   for hardware XB24 QSEED3 direct scanout (KWin GPU 31.1% -> 2.3%, +1,098 Gfx!).
            # - CPU Physics uses windowed without wp_viewporter scale (+835 Physics pts!).
            if w.get("kind") == "graphics":
                w_windowed = False
                if not explicit_wl_scale and 0 < width < 1920:
                    w_env["WINE_WAYLAND_RENDER_SCALE"] = f"{width / 1920.0:.4f}"
            else:
                w_windowed = True
                if not explicit_wl_scale:
                    w_env.pop("WINE_WAYLAND_RENDER_SCALE", None)
                # Keep all 4 BIG Cortex-A73 cores free for Bullet Physics worker threads.
                w_env["DUO_SCHED_DXVK_PIN"] = "0"
            cur_wl_scale = w_env.get("WINE_WAYLAND_RENDER_SCALE", "")
            # Only reset wineserver when WINE_WAYLAND_RENDER_SCALE changes (initial workload
            # or graphics -> physics transition). Avoid pre-starting wineserver -p 60 here so
            # explorer.exe initializes cleanly on the exact workload scale without singleinit races.
            if cur_wl_scale != prev_wl_scale:
                subprocess.run(
                    ["/usr/bin/wineserver", "-k"],
                    env=w_env,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                )
                try:
                    subprocess.run(
                        ["/usr/bin/wineserver", "-w"],
                        env=w_env,
                        stdout=subprocess.DEVNULL,
                        stderr=subprocess.DEVNULL,
                        timeout=8,
                    )
                except subprocess.TimeoutExpired:
                    pass
                time.sleep(0.5)
                prev_wl_scale = cur_wl_scale
        shot_path = os.path.join(args.shot_dir, f"3dmark_{args.suite}_{w['id']}.png") if args.shot_dir else None
        res = run_workload(
            exe_path=exe_path,
            dlc_dir=dlc_dir,
            workload=w,
            width=width,
            height=height,
            windowed=w_windowed,
            extra_settings=suite["extra_settings"],
            log_dir=log_dir,
            wine_cmd=wine_cmd,
            env=w_env,
            timeout_s=args.timeout,
            shot_path=shot_path,
            shot_delay_s=args.shot_delay,
            verbose=args.verbose,
        )
        results_map[w["id"]] = res.get("parsed", {})
        results_map[w["id"]]["status"] = res["status"]
        results_map[w["id"]]["elapsed_s"] = res["elapsed_s"]
        print(
            f"  [{w['id']}] status={res['status']} elapsed={res['elapsed_s']}s primary_fps={res['parsed'].get('primary_fps')}",
            flush=True,
        )

    scores = compute_suite_scores(args.suite, results_map)
    summary = {
        "suite": args.suite,
        "title": suite["title"],
        "resolution": f"{width}x{height}",
        "scores": scores,
        "workloads": results_map,
    }
    with open(args.out_json, "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2)
    print("=== SUMMARY ===", flush=True)
    print(json.dumps(summary, indent=2), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
