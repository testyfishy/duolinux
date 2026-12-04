#!/usr/bin/env bash
# toolkit/gaming/probe-mesa263-tuning.sh
#
# Fault-gated, non-black frame-verified A/B prober for Mesa 26.3.1 Turnip
# on Retroid Pocket Duo Lite (Qualcomm SM6125 / Adreno 610):
#   1. V-05: Turnip tu_autotune algorithms & modifier flags
#   2. O-11 / R-04: DXVK VK_EXT_graphics_pipeline_library (GPL=True vs False)
#
# Every environment variable and value below was verified directly against
# Mesa 26.3.1 source (/root/duo-build/mesa-26.3.1/src/freedreno/vulkan/):
#   - tu_autotune.cc (tu_autotune::get_env_config):
#       TU_AUTOTUNE_ALGO  in { bandwidth, profiled, profiled_imm, prefer_sysmem, prefer_gmem }
#       TU_AUTOTUNE_FLAGS in { big_gmem, tune_small, preempt_optimize } (comma-separated)
#   - 00-turnip-defaults.conf:
#       engine="DXVK|vkd3d" defaults tu_autotune_algorithm="prefer_sysmem"
#       (TU_AUTOTUNE_ALGO env var overrides drirc per tu_autotune.cc:280-283)
#   - tu_device.cc:350:
#       VK_EXT_graphics_pipeline_library = true on Turnip A610
#
# Safety guarantees:
#   - 100% runtime-only (never edits /etc/drirc, /etc/environment.d, or /opt/mesa-a610).
#   - Strict timeout + SIGKILL grace on every workload.
#   - Compares kernel dmesg GPU / SMMU / hangcheck fault counts BEFORE vs AFTER every run.
#   - Verifies non-zero FPS AND non-black frame capture (pure-Python PNG luma check)
#     to automatically catch Mesa 25.0.7-style black-swapchain regressions under GPL=True.
#   - Logs exact BEFORE/AFTER tables to /home/duo/.cache/s665-bench/mesa263_tuning_probe.txt.
#
# Usage:
#   toolkit/gaming/probe-mesa263-tuning.sh --list
#   toolkit/gaming/probe-mesa263-tuning.sh --validate-only
#   toolkit/gaming/probe-mesa263-tuning.sh [options]
set -euo pipefail

OUT_FILE="${MESA263_PROBE_OUT:-/home/duo/.cache/s665-bench/mesa263_tuning_probe.txt}"
DUOBENCH_EXE="${MESA263_PROBE_DUOBENCH:-}"
DUOBENCH_PREFIX="${MESA263_PROBE_DUOBENCH_PREFIX:-/home/duo/.local/share/duosteam/prefixes/duobench_d3d11_x64}"
THREEDMARK_RUNNER="${MESA263_PROBE_3DMARK_RUNNER:-/usr/local/bin/duosteam-3dmark-runner}"
THREEDMARK_DIR="${MESA263_PROBE_3DMARK_DIR:-/home/duo/DuoLibrary/Games/Steam/3DMark}"
THREEDMARK_TESTS="${MESA263_PROBE_3DMARK_TESTS:-gt1,gt2}"
DUOBENCH_TIMEOUT="${MESA263_PROBE_DUOBENCH_TIMEOUT:-90}"
THREEDMARK_TIMEOUT="${MESA263_PROBE_3DMARK_TIMEOUT:-240}"
SHOT_DELAY="${MESA263_PROBE_SHOT_DELAY:-8}"

# Verified Mesa 26.3.1 tu_autotune::algorithm values (tu_autotune.cc:286-295)
VALID_AUTOTUNE_ALGOS=(
    "prefer_sysmem"
    "bandwidth"
    "profiled"
    "profiled_imm"
    "prefer_gmem"
)

# Verified Mesa 26.3.1 tu_autotune::mod_flag values (tu_autotune.cc:304-309)
VALID_AUTOTUNE_FLAGS=(
    "big_gmem"
    "tune_small"
    "preempt_optimize"
)

# Verified Mesa 26.3.1 TU_DEBUG relevant flags (tu_util.cc:21-60)
BASE_TU_DEBUG="${TU_DEBUG:-noconform}"

RUN_AUTOTUNE="1"
RUN_GPL="1"
SKIP_DUOBENCH="0"
SKIP_3DMARK="0"
DO_CAPTURE="1"
LIST_ONLY="0"
VALIDATE_ONLY="0"
ALGO_FILTER=""
AUTOTUNE_FLAGS=""

usage() {
    cat <<'EOF'
Usage: probe-mesa263-tuning.sh [options]

Options:
  --list                     List all Mesa 26.3.1 verified tu_autotune & DXVK GPL knobs and exit
  --validate-only            Validate script arguments, allowlists, and non-black PNG checker offline
  --out <path>               Report path (default: /home/duo/.cache/s665-bench/mesa263_tuning_probe.txt)
  --duobench <path>          Explicit path to duobench_d3d11_x64.exe
  --3dmark-runner <path>     Explicit path to duosteam-3dmark-runner (default: /usr/local/bin/duosteam-3dmark-runner)
  --3dmark-tests <csv>       3DMark Ice Storm workloads (default: gt1,gt2; use gt1,gt2,physics for full)
  --algos <csv>              Comma-separated TU_AUTOTUNE_ALGO subset (default: all 5 verified modes)
  --autotune-flags <csv>     Optional verified TU_AUTOTUNE_FLAGS (big_gmem,tune_small,preempt_optimize)
  --gpl-only                 Run only the DXVK GPL (False vs True) A/B matrix
  --autotune-only            Run only the TU_AUTOTUNE_ALGO A/B matrix
  --skip-duobench            Skip duobench_d3d11_x64 runs
  --skip-3dmark              Skip 3DMark Ice Storm runs
  --no-capture               Skip desktop screenshot non-black check
  -h, --help                 Show this help message
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --list)            LIST_ONLY="1"; shift ;;
        --validate-only)   VALIDATE_ONLY="1"; shift ;;
        --out)
            [ $# -ge 2 ] || { echo "ERROR: --out requires a path" >&2; exit 2; }
            OUT_FILE="$2"; shift 2 ;;
        --duobench)
            [ $# -ge 2 ] || { echo "ERROR: --duobench requires a path" >&2; exit 2; }
            DUOBENCH_EXE="$2"; shift 2 ;;
        --3dmark-runner)
            [ $# -ge 2 ] || { echo "ERROR: --3dmark-runner requires a path" >&2; exit 2; }
            THREEDMARK_RUNNER="$2"; shift 2 ;;
        --3dmark-tests)
            [ $# -ge 2 ] || { echo "ERROR: --3dmark-tests requires a comma list" >&2; exit 2; }
            THREEDMARK_TESTS="$2"; shift 2 ;;
        --algos)
            [ $# -ge 2 ] || { echo "ERROR: --algos requires a comma list" >&2; exit 2; }
            ALGO_FILTER="$2"; shift 2 ;;
        --autotune-flags)
            [ $# -ge 2 ] || { echo "ERROR: --autotune-flags requires a comma list" >&2; exit 2; }
            AUTOTUNE_FLAGS="$2"; shift 2 ;;
        --gpl-only)        RUN_AUTOTUNE="0"; RUN_GPL="1"; shift ;;
        --autotune-only)   RUN_AUTOTUNE="1"; RUN_GPL="0"; shift ;;
        --skip-duobench)   SKIP_DUOBENCH="1"; shift ;;
        --skip-3dmark)     SKIP_3DMARK="1"; shift ;;
        --no-capture)      DO_CAPTURE="0"; shift ;;
        -h|--help)         usage; exit 0 ;;
        *)
            echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

describe_algo() {
    case "$1" in
        prefer_sysmem) echo "Mesa 26.3.1 DXVK/vkd3d drirc default: prefers SYSMEM unless strong GMEM win" ;;
        bandwidth)     echo "Mesa 26.3.1 Turnip default (non-DXVK): estimated bandwidth model (samples metric)" ;;
        profiled)      echo "Dynamic per-renderpass GPU timestamp profiling (resolves SYSMEM vs GMEM)" ;;
        profiled_imm)  echo "Dynamic GPU timestamp profiling with immediate SYSMEM/GMEM resolution" ;;
        prefer_gmem)   echo "Prefers Adreno 610 on-chip GMEM tile-local rendering unless strong SYSMEM win" ;;
        *)             echo "Verified Mesa 26.3.1 tu_autotune algorithm" ;;
    esac
}

if [ "$LIST_ONLY" = "1" ]; then
    echo "=== Mesa 26.3.1 Verified Turnip tu_autotune Knobs (src/freedreno/vulkan/tu_autotune.cc) ==="
    echo ""
    printf '%-18s %s\n' "TU_AUTOTUNE_ALGO" "Behavior (overrides drirc tu_autotune_algorithm)"
    printf '%-18s %s\n' "----------------" "------------------------------------------------------------------------"
    for a in "${VALID_AUTOTUNE_ALGOS[@]}"; do
        printf '%-18s %s\n' "$a" "$(describe_algo "$a")"
    done
    echo ""
    echo "TU_AUTOTUNE_FLAGS (comma-separated modifiers): ${VALID_AUTOTUNE_FLAGS[*]}"
    echo "  big_gmem         : All renderpasses with >= 10 draws use GMEM"
    echo "  tune_small       : Also tune small renderpasses (<= 5 draws)"
    echo "  preempt_optimize : Minimize GPU preemption latency (when perf_cntr_selectable)"
    echo ""
    echo "=== DXVK Graphics Pipeline Library (O-11 / R-04) ==="
    echo "  Baseline : dxvk.enableGraphicsPipelineLibrary = False (Mesa 25.0.7 safe default)"
    echo "  Candidate: dxvk.enableGraphicsPipelineLibrary = True  (Mesa 26.3.1 Turnip GPL fast-link)"
    exit 0
fi

# Strictly validate --algos against Mesa 26.3.1 allowlist
SELECTED_ALGOS=()
if [ -n "$ALGO_FILTER" ]; then
    IFS=',' read -ra REQ_ALGOS <<< "$ALGO_FILTER"
    for ra in "${REQ_ALGOS[@]}"; do
        ra="${ra//[[:space:]]/}"
        [ -z "$ra" ] && continue
        ok="0"
        for va in "${VALID_AUTOTUNE_ALGOS[@]}"; do
            if [ "$ra" = "$va" ]; then ok="1"; break; fi
        done
        if [ "$ok" != "1" ]; then
            echo "ERROR: Invalid TU_AUTOTUNE_ALGO '$ra'. Valid Mesa 26.3.1 values: ${VALID_AUTOTUNE_ALGOS[*]}" >&2
            exit 2
        fi
        SELECTED_ALGOS+=("$ra")
    done
else
    SELECTED_ALGOS=("${VALID_AUTOTUNE_ALGOS[@]}")
fi

# Strictly validate --autotune-flags against Mesa 26.3.1 allowlist
if [ -n "$AUTOTUNE_FLAGS" ]; then
    IFS=',' read -ra REQ_FLAGS <<< "$AUTOTUNE_FLAGS"
    for rf in "${REQ_FLAGS[@]}"; do
        rf="${rf//[[:space:]]/}"
        [ -z "$rf" ] && continue
        ok="0"
        for vf in "${VALID_AUTOTUNE_FLAGS[@]}"; do
            if [ "$rf" = "$vf" ]; then ok="1"; break; fi
        done
        if [ "$ok" != "1" ]; then
            echo "ERROR: Invalid TU_AUTOTUNE_FLAGS token '$rf'. Valid Mesa 26.3.1 values: ${VALID_AUTOTUNE_FLAGS[*]}" >&2
            exit 2
        fi
    done
fi

# Pure-Python stdlib PNG non-black frame verifier (zero PIL/ImageMagick dependencies).
# Prints: ok|<mean_luma>|<nonblack_pct>  OR  black|<mean_luma>|<nonblack_pct>  OR  err|<reason>
check_png_nonblack() {
    local png_path="$1"
    python3 - "$png_path" <<'PY'
import os, struct, sys, zlib

path = sys.argv[1]
if not os.path.isfile(path) or os.path.getsize(path) < 64:
    print("err|missing-or-tiny")
    sys.exit(0)

try:
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        print("err|not-png")
        sys.exit(0)
    pos = 8
    w = h = bit_depth = color_type = 0
    idat = bytearray()
    while pos + 8 <= len(data):
        length, ctype = struct.unpack(">I4s", data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            w, h, bit_depth, color_type, _, _, interlace = struct.unpack(">IIBBBBB", chunk)
            if bit_depth != 8 or interlace != 0 or color_type not in (2, 6):
                print(f"err|unsupported-png-fmt(d={bit_depth},c={color_type},i={interlace})")
                sys.exit(0)
        elif ctype == b"IDAT":
            idat.extend(chunk)
        elif ctype == b"IEND":
            break

    bpp = 3 if color_type == 2 else 4
    stride = w * bpp
    raw = zlib.decompress(bytes(idat))
    if len(raw) < h * (stride + 1):
        print("err|truncated-idat")
        sys.exit(0)

    def paeth(a, b, c):
        p = a + b - c
        pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
        if pa <= pb and pa <= pc:
            return a
        return b if pb <= pc else c

    # Reconstruct scanlines (sample every 8th pixel on every 8th row after full unfilter)
    prev = bytearray(stride)
    row_step = max(1, h // 90)
    col_step = max(1, w // 120)
    luma_sum = 0.0
    nonblack = 0
    sampled = 0
    off = 0
    for y in range(h):
        ftype = raw[off]
        off += 1
        cur = bytearray(raw[off:off + stride])
        off += stride
        if ftype == 1:
            for i in range(bpp, stride):
                cur[i] = (cur[i] + cur[i - bpp]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                cur[i] = (cur[i] + prev[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                a = cur[i - bpp] if i >= bpp else 0
                cur[i] = (cur[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                a = cur[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                cur[i] = (cur[i] + paeth(a, b, c)) & 0xFF
        if y % row_step == 0:
            for x in range(0, w, col_step):
                p = x * bpp
                r, g, b = cur[p], cur[p + 1], cur[p + 2]
                luma = 0.2126 * r + 0.7152 * g + 0.0722 * b
                luma_sum += luma
                if r > 16 or g > 16 or b > 16:
                    nonblack += 1
                sampled += 1
        prev = cur

    if sampled == 0:
        print("err|empty-image")
        sys.exit(0)
    mean_luma = luma_sum / sampled
    nb_pct = (100.0 * nonblack) / sampled
    verdict = "ok" if (mean_luma >= 4.0 and nb_pct >= 2.0) else "black"
    print(f"{verdict}|{mean_luma:.1f}|{nb_pct:.1f}")
except Exception as exc:
    print(f"err|{exc}")
PY
}

if [ "$VALIDATE_ONLY" = "1" ]; then
    # Self-test pure-Python PNG non-black verifier on synthetic black + lit PNGs
    TMP_V="$(mktemp -d)"
    trap 'rm -rf "$TMP_V"' EXIT
    python3 - "$TMP_V" <<'PY'
import os, struct, sys, zlib
out = sys.argv[1]
def make_png(path, rgb):
    w, h = 16, 16
    raw = b"".join(b"\x00" + bytes(rgb) * w for _ in range(h))
    def chunk(tag, payload):
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(data)
make_png(os.path.join(out, "black.png"), (0, 0, 0))
make_png(os.path.join(out, "lit.png"), (64, 140, 220))
PY
    RES_BLK="$(check_png_nonblack "$TMP_V/black.png")"
    RES_LIT="$(check_png_nonblack "$TMP_V/lit.png")"
    [[ "$RES_BLK" == black\|* ]] || { echo "ERROR: PNG black detector failed: $RES_BLK" >&2; exit 1; }
    [[ "$RES_LIT" == ok\|* ]] || { echo "ERROR: PNG non-black detector failed: $RES_LIT" >&2; exit 1; }
    echo "Validation PASS: Mesa 26.3.1 allowlists OK (${#SELECTED_ALGOS[@]} TU_AUTOTUNE_ALGO modes, flags=${AUTOTUNE_FLAGS:-none}), PNG non-black verifier OK (black=$RES_BLK, lit=$RES_LIT)"
    exit 0
fi

# Locate duobench_d3d11_x64.exe
if [ "$SKIP_DUOBENCH" != "1" ] && [ -z "$DUOBENCH_EXE" ]; then
    for cand in \
        "/home/duo/.cache/s665-bench/duobench_d3d11_x64.exe" \
        "/tmp/s665-bench/duobench_d3d11_x64.exe" \
        "/opt/duosteam/benchmarks/duobench_d3d11_x64.exe" \
        "/home/duo/DuoLibrary/Benchmarks/duobench_d3d11_x64.exe" \
        "/opt/duosteam/bench/duobench_d3d11_x64.exe"
    do
        if [ -f "$cand" ]; then
            DUOBENCH_EXE="$cand"
            break
        fi
    done
fi

HAS_DUOBENCH="0"
if [ "$SKIP_DUOBENCH" != "1" ] && [ -n "$DUOBENCH_EXE" ] && [ -f "$DUOBENCH_EXE" ]; then
    HAS_DUOBENCH="1"
fi

HAS_3DMARK="0"
if [ "$SKIP_3DMARK" != "1" ] && [ -x "$THREEDMARK_RUNNER" ] && [ -d "$THREEDMARK_DIR/dlc/ice-storm-test" ]; then
    HAS_3DMARK="1"
fi

if [ "$HAS_DUOBENCH" != "1" ] && [ "$HAS_3DMARK" != "1" ]; then
    echo "ERROR: Neither duobench_d3d11_x64.exe nor 3DMark Ice Storm found on this host." >&2
    echo "       Pass --duobench <path> or --3dmark-runner <path>, or run on 10.55.0.1." >&2
    exit 1
fi

count_gpu_faults() {
    local raw=""
    if raw="$(dmesg 2>/dev/null)"; then
        :
    elif command -v sudo >/dev/null 2>&1 && raw="$(sudo -n dmesg 2>/dev/null)"; then
        :
    else
        echo "-1"
        return 0
    fi
    printf '%s\n' "$raw" | grep -iEc \
        'gpu fault|hangcheck|gpu lockup|arm-smmu.*fault|smmu.*unhandled|iova fault|a6xx.*fault|adreno.*fault|crashdumper|gpu reset|ringbuffer.*hang' \
        || true
}

pct_delta() {
    awk -v b="$1" -v a="$2" 'BEGIN {
        if (b + 0 <= 0.0001) {
            if (a + 0 > 0.0001) printf "NEW"
            else printf "0.0%%"
        } else {
            printf "%+.1f%%", ((a - b) / b) * 100.0
        }
    }'
}

capture_screen_async() {
    local dst_png="$1"
    local delay_s="$2"
    (
        sleep "$delay_s"
        if command -v spectacle >/dev/null 2>&1; then
            spectacle -b -n -o "$dst_png" >/dev/null 2>&1 || true
        elif command -v grim >/dev/null 2>&1; then
            grim "$dst_png" >/dev/null 2>&1 || true
        fi
    ) &
    printf '%s\n' "$!"
}

WORK_TMP="$(mktemp -d /tmp/mesa263-probe.XXXXXX)"
cleanup() {
    rm -rf "$WORK_TMP"
}
trap cleanup EXIT

# Run duobench_d3d11_x64.exe under a given (algo, gpl_bool) configuration.
# Emits: status|fault_delta|fps|p50_ms|p99_ms|frame_check|note
run_duobench_case() {
    local label="$1"
    local algo="$2"
    local gpl_bool="$3"

    local faults_before faults_after fault_delta
    faults_before="$(count_gpu_faults)"

    local out_log="$WORK_TMP/duobench_${label}.log"
    local err_log="$WORK_TMP/duobench_${label}.err"
    local shot_png="$WORK_TMP/duobench_${label}.png"
    local cache_dir="$WORK_TMP/cache_${label}"
    mkdir -p "$cache_dir/mesa" "$cache_dir/dxvk"

    local cap_pid=""
    if [ "$DO_CAPTURE" = "1" ] && [ -n "${WAYLAND_DISPLAY:-}" ]; then
        cap_pid="$(capture_screen_async "$shot_png" "$SHOT_DELAY")"
    fi

    local dxvk_cfg="dxvk.enableGraphicsPipelineLibrary = ${gpl_bool}; d3d11.cachedDynamicResources = a; dxvk.numCompilerThreads = 3"
    local env_args=(
        "WINEPREFIX=${DUOBENCH_PREFIX}"
        "WINEDEBUG=-all"
        "HODLL=libwow64fex.dll"
        "HODLL64=libarm64ecfex.dll"
        "FEX_SILENTLOG=1"
        "FEX_DISABLETELEMETRY=1"
        "FEX_TSOENABLED=0"
        "FEX_VECTORTSOENABLED=0"
        "FEX_MEMCPYSETTSOENABLED=0"
        "FEX_MULTIBLOCK=1"
        "MALLOC_ARENA_MAX=2"
        "VK_ICD_FILENAMES=${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/10_freedreno_a610.json}"
        "DXVK_FILTER_DEVICE_NAME=Turnip"
        "MESA_VK_DEVICE_SELECT=5143:6010000"
        "MESA_VK_ENABLE_SUBMIT_THREAD=false"
        "MESA_VK_WSI_PRESENT_MODE=immediate"
        "TU_DEBUG=${BASE_TU_DEBUG}"
        "DXVK_CONFIG=${dxvk_cfg}"
        "WINEDLLOVERRIDES=ddraw,d3d8,d3d9,d3d10core,d3d11,dxgi=n,b;mscoree,mshtml,winemenubuilder.exe="
        "DXVK_STATE_CACHE=1"
        "DXVK_STATE_CACHE_PATH=${cache_dir}/dxvk"
        "MESA_SHADER_CACHE_DIR=${cache_dir}/mesa"
    )
    if [ -n "$algo" ]; then
        env_args+=("TU_AUTOTUNE_ALGO=${algo}")
    fi
    if [ -n "$AUTOTUNE_FLAGS" ]; then
        env_args+=("TU_AUTOTUNE_FLAGS=${AUTOTUNE_FLAGS}")
    fi

    local rc=0
    timeout -k 5 "$DUOBENCH_TIMEOUT" \
        env -u TU_AUTOTUNE_ALGO -u TU_AUTOTUNE_FLAGS "${env_args[@]}" \
        taskset -c 4-7 /usr/bin/wine "$DUOBENCH_EXE" --width 1200 --height 675 --frames 240 >"$out_log" 2>"$err_log" || rc=$?

    if [ -n "$cap_pid" ]; then
        kill "$cap_pid" >/dev/null 2>&1 || true
        wait "$cap_pid" >/dev/null 2>&1 || true
    fi

    faults_after="$(count_gpu_faults)"
    if [ "$faults_before" -ge 0 ] && [ "$faults_after" -ge 0 ]; then
        fault_delta=$(( faults_after - faults_before ))
    else
        fault_delta=-1
    fi

    local fps="0.00" p50="n/a" p99="n/a"
    local parsed
    parsed="$(python3 - "$out_log" <<'PY'
import json, re, sys
txt = open(sys.argv[1], "r", encoding="utf-8", errors="ignore").read()
fps = p50 = p99 = None
for line in reversed(txt.splitlines()):
    s = line.strip()
    if s.startswith("{") and s.endswith("}"):
        try:
            d = json.loads(s)
            if "avg_fps" in d:
                fps = f"{float(d['avg_fps']):.2f}"
                if "p50_ms" in d: p50 = f"{float(d['p50_ms']):.2f}"
                if "p99_ms" in d: p99 = f"{float(d['p99_ms']):.2f}"
                break
        except Exception:
            pass
if fps is None:
    m_fps = re.search(r'"?(?:avg[_\s]*fps|fps)"?\s*[=:]\s*([0-9]+(?:\.[0-9]+)?)', txt, re.I)
    if not m_fps:
        m_fps = re.search(r'([0-9]+(?:\.[0-9]+)?)\s*FPS\b', txt, re.I)
    m_p50 = re.search(r'"?p50(?:_ms)?"?\s*[=:]\s*([0-9]+(?:\.[0-9]+)?)', txt, re.I)
    m_p99 = re.search(r'"?p99(?:_ms)?"?\s*[=:]\s*([0-9]+(?:\.[0-9]+)?)', txt, re.I)
    fps = m_fps.group(1) if m_fps else "0.00"
    p50 = m_p50.group(1) if m_p50 else "n/a"
    p99 = m_p99.group(1) if m_p99 else "n/a"
print(f"{fps}|{p50}|{p99}")
PY
)"
    IFS='|' read -r fps p50 p99 <<< "$parsed"

    local fchk="skipped"
    if [ "$DO_CAPTURE" = "1" ] && [ -f "$shot_png" ]; then
        local png_res
        png_res="$(check_png_nonblack "$shot_png")"
        local p_verdict p_luma p_nb
        IFS='|' read -r p_verdict p_luma p_nb <<< "$png_res"
        if [ "$p_verdict" = "ok" ]; then
            fchk="NON-BLACK(Y=${p_luma},${p_nb}%)"
        elif [ "$p_verdict" = "black" ]; then
            fchk="BLACK(Y=${p_luma},${p_nb}%)"
        else
            fchk="CAPTURE-ERR(${p_luma})"
        fi
    elif [ "$DO_CAPTURE" = "1" ]; then
        fchk="no-shot"
    fi

    local status="PASS" note="clean"
    if [ "$rc" -ne 0 ]; then
        status="FAIL"; note="exit(${rc})"
    elif [ "$fault_delta" -gt 0 ]; then
        status="FAIL"; note="dmesg-gpu-fault(+${fault_delta})"
    elif awk -v v="$fps" 'BEGIN { exit !(v + 0 <= 0.1) }'; then
        status="FAIL"; note="zero-fps"
    elif [[ "$fchk" == BLACK* ]]; then
        status="FAIL"; note="black-swapchain"
    fi

    printf '%s|%s|%s|%s|%s|%s|%s\n' "$status" "$fault_delta" "$fps" "$p50" "$p99" "$fchk" "$note"
}

# Run 3DMark Ice Storm under a given (algo, gpl_bool) configuration.
# Emits: status|fault_delta|gfx_score|gt1_fps|gt2_fps|frame_check|note
run_3dmark_case() {
    local label="$1"
    local algo="$2"
    local gpl_bool="$3"

    local faults_before faults_after fault_delta
    faults_before="$(count_gpu_faults)"

    local out_json="$WORK_TMP/3dmark_${label}.json"
    local shot_dir="$WORK_TMP/shots_${label}"
    local cache_dir="$WORK_TMP/cache3d_${label}"
    mkdir -p "$shot_dir" "$cache_dir/mesa" "$cache_dir/dxvk"

    local dxvk_cfg="dxvk.enableGraphicsPipelineLibrary = ${gpl_bool}; d3d11.cachedDynamicResources = a; dxvk.numCompilerThreads = 3"
    local env_args=(
        "TU_DEBUG=${BASE_TU_DEBUG}"
        "DXVK_CONFIG=${dxvk_cfg}"
        "DXVK_STATE_CACHE=1"
        "DXVK_STATE_CACHE_PATH=${cache_dir}/dxvk"
        "MESA_SHADER_CACHE_DIR=${cache_dir}/mesa"
    )
    if [ -n "$algo" ]; then
        env_args+=("TU_AUTOTUNE_ALGO=${algo}")
    fi
    if [ -n "$AUTOTUNE_FLAGS" ]; then
        env_args+=("TU_AUTOTUNE_FLAGS=${AUTOTUNE_FLAGS}")
    fi

    local runner_args=(
        --steam-dir "$THREEDMARK_DIR"
        --suite ice-storm
        --tests "$THREEDMARK_TESTS"
        --mangohud 0
        --out-json "$out_json"
    )
    if [ "$DO_CAPTURE" = "1" ]; then
        runner_args+=(--shot-dir "$shot_dir" --shot-delay "$SHOT_DELAY")
    fi

    local rc=0
    timeout -k 10 "$THREEDMARK_TIMEOUT" \
        env -u TU_AUTOTUNE_ALGO -u TU_AUTOTUNE_FLAGS "${env_args[@]}" \
        "$THREEDMARK_RUNNER" "${runner_args[@]}" >"$WORK_TMP/3dmark_${label}.log" 2>&1 || rc=$?

    faults_after="$(count_gpu_faults)"
    if [ "$faults_before" -ge 0 ] && [ "$faults_after" -ge 0 ]; then
        fault_delta=$(( faults_after - faults_before ))
    else
        fault_delta=-1
    fi

    local gfx_score="0" gt1_fps="0.00" gt2_fps="0.00"
    if [ -s "$out_json" ]; then
        local parsed
        parsed="$(python3 - "$out_json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1], "r", encoding="utf-8"))
sc = d.get("scores", {})
wl = d.get("workloads", {})
gfx = sc.get("graphics_score") or sc.get("graphics") or 0
gt1 = (wl.get("gt1") or {}).get("primary_fps") or 0.0
gt2 = (wl.get("gt2") or {}).get("primary_fps") or 0.0
print(f"{gfx}|{float(gt1):.2f}|{float(gt2):.2f}")
PY
)"
        IFS='|' read -r gfx_score gt1_fps gt2_fps <<< "$parsed"
    fi

    local fchk="skipped"
    if [ "$DO_CAPTURE" = "1" ]; then
        local shot_png=""
        for cand in "$shot_dir"/3dmark_ice-storm_gt1.png "$shot_dir"/3dmark_ice-storm_gt2.png; do
            if [ -f "$cand" ]; then shot_png="$cand"; break; fi
        done
        if [ -n "$shot_png" ]; then
            local png_res p_verdict p_luma p_nb
            png_res="$(check_png_nonblack "$shot_png")"
            IFS='|' read -r p_verdict p_luma p_nb <<< "$png_res"
            if [ "$p_verdict" = "ok" ]; then
                fchk="NON-BLACK(Y=${p_luma},${p_nb}%)"
            elif [ "$p_verdict" = "black" ]; then
                fchk="BLACK(Y=${p_luma},${p_nb}%)"
            else
                fchk="CAPTURE-ERR(${p_luma})"
            fi
        else
            fchk="no-shot"
        fi
    fi

    local status="PASS" note="clean"
    if [ "$rc" -ne 0 ]; then
        status="FAIL"; note="exit(${rc})"
    elif [ "$fault_delta" -gt 0 ]; then
        status="FAIL"; note="dmesg-gpu-fault(+${fault_delta})"
    elif awk -v a="$gt1_fps" -v b="$gt2_fps" 'BEGIN { exit !((a + 0 <= 0.1) && (b + 0 <= 0.1)) }'; then
        status="FAIL"; note="zero-fps"
    elif [[ "$fchk" == BLACK* ]]; then
        status="FAIL"; note="black-swapchain"
    fi

    printf '%s|%s|%s|%s|%s|%s|%s\n' "$status" "$fault_delta" "$gfx_score" "$gt1_fps" "$gt2_fps" "$fchk" "$note"
}

mkdir -p "$(dirname "$OUT_FILE")"
TIMESTAMP="$(date -u '+%Y-%m-%d %H:%M:%S UTC')"
KERNEL_REL="$(uname -r 2>/dev/null || echo unknown)"
GPU_CUR_MAX="$(cat /sys/class/devfreq/5900000.gpu/max_freq 2>/dev/null || echo unknown)"
MESA_SUMMARY="$(TU_DEBUG=noconform vulkaninfo --summary 2>/dev/null | grep -E 'driverInfo|deviceName|apiVersion' | head -n 4 | tr '\n' ' ' || echo 'vulkaninfo unavailable')"

echo "==> Mesa 26.3.1 Turnip Tuning A/B Prober (V-05 tu_autotune + O-11/R-04 DXVK GPL)"
echo "    duobench : ${HAS_DUOBENCH} (${DUOBENCH_EXE:-n/a})"
echo "    3DMark   : ${HAS_3DMARK} (${THREEDMARK_RUNNER}, tests=${THREEDMARK_TESTS})"
echo "    report   : ${OUT_FILE}"

{
    echo "# Mesa 26.3.1 Turnip Tuning A/B Probe (tu_autotune + DXVK GPL)"
    echo ""
    echo "- **Timestamp:** ${TIMESTAMP}"
    echo "- **Kernel:** \`${KERNEL_REL}\` · **GPU max_freq:** \`${GPU_CUR_MAX}\`"
    echo "- **Vulkan Driver:** ${MESA_SUMMARY}"
    echo "- **Verified Mesa 26.3.1 Knobs:** \`TU_AUTOTUNE_ALGO\` (\`prefer_sysmem|bandwidth|profiled|profiled_imm|prefer_gmem\`), \`TU_AUTOTUNE_FLAGS\` (\`${AUTOTUNE_FLAGS:-none}\`), \`dxvk.enableGraphicsPipelineLibrary\` (\`False|True\`)"
    echo ""
} > "$OUT_FILE"

# Section 1: V-05 tu_autotune A/B (with GPL=False baseline)
if [ "$RUN_AUTOTUNE" = "1" ]; then
    echo "==> [Section 1] Probing V-05 TU_AUTOTUNE_ALGO (${SELECTED_ALGOS[*]})..."
    {
        echo "## 1. Turnip \`TU_AUTOTUNE_ALGO\` A/B (\`V-05\`, \`GPL=False\`)"
        echo ""
        echo "| \`TU_AUTOTUNE_ALGO\` | \`duobench\` FPS (Delta) | \`duobench\` p50/p99 | \`3DMark\` Gfx Score | \`GT1 / GT2\` FPS | dmesg Faults | Frame Capture | Verdict |"
        echo "|---|---:|---|---:|---|---:|---|---|"
    } >> "$OUT_FILE"

    BASE_DB_FPS=""
    BASE_3D_GFX=""
    for algo in "${SELECTED_ALGOS[@]}"; do
        echo "  -> Probing TU_AUTOTUNE_ALGO=${algo} ..."
        DB_ST="n/a" DB_FLT="0" DB_FPS="0.00" DB_P50="n/a" DB_P99="n/a" DB_FCHK="skipped" DB_NOTE="skipped"
        if [ "$HAS_DUOBENCH" = "1" ]; then
            REC="$(run_duobench_case "at_${algo}" "$algo" "False")"
            IFS='|' read -r DB_ST DB_FLT DB_FPS DB_P50 DB_P99 DB_FCHK DB_NOTE <<< "$REC"
            [ -z "$BASE_DB_FPS" ] && BASE_DB_FPS="$DB_FPS"
        fi
        DM_ST="n/a" DM_FLT="0" DM_GFX="0" DM_GT1="0.00" DM_GT2="0.00" DM_FCHK="skipped" DM_NOTE="skipped"
        if [ "$HAS_3DMARK" = "1" ]; then
            REC="$(run_3dmark_case "at_${algo}" "$algo" "False")"
            IFS='|' read -r DM_ST DM_FLT DM_GFX DM_GT1 DM_GT2 DM_FCHK DM_NOTE <<< "$REC"
            [ -z "$BASE_3D_GFX" ] && BASE_3D_GFX="$DM_GFX"
        fi

        d_db="baseline"
        [ "$HAS_DUOBENCH" = "1" ] && [ -n "$BASE_DB_FPS" ] && d_db="$(pct_delta "$BASE_DB_FPS" "$DB_FPS")"
        d_3d=""
        [ "$HAS_3DMARK" = "1" ] && [ -n "$BASE_3D_GFX" ] && d_3d=" ($(pct_delta "$BASE_3D_GFX" "$DM_GFX"))"

        tot_flt="$DB_FLT"
        if [ "$DM_FLT" -gt "$tot_flt" ] 2>/dev/null; then tot_flt="$DM_FLT"; fi
        fchk="${DM_FCHK}"
        [ "$fchk" = "skipped" ] && fchk="${DB_FCHK}"

        verdict="PASS"
        if [ "$DB_ST" = "FAIL" ] || [ "$DM_ST" = "FAIL" ]; then
            verdict="**FAIL** (db=${DB_NOTE}, 3d=${DM_NOTE})"
        fi

        printf '| `%s` | `%s` (%s) | `%s / %s` | `%s`%s | `%s / %s` | `%s` | `%s` | %s |\n' \
            "$algo" "$DB_FPS" "$d_db" "$DB_P50" "$DB_P99" "$DM_GFX" "$d_3d" "$DM_GT1" "$DM_GT2" "$tot_flt" "$fchk" "$verdict" \
            >> "$OUT_FILE"
        echo "     duobench=${DB_FPS} (${d_db}) 3dmark_gfx=${DM_GFX}${d_3d} gt1/gt2=${DM_GT1}/${DM_GT2} faults=${tot_flt} frame=${fchk} [${verdict}]"
    done
    echo "" >> "$OUT_FILE"
fi

# Section 2: O-11 / R-04 DXVK GPL A/B (False vs True under default prefer_sysmem)
if [ "$RUN_GPL" = "1" ]; then
    echo "==> [Section 2] Probing O-11 / R-04 DXVK GPL (False vs True)..."
    {
        echo "## 2. DXVK \`enableGraphicsPipelineLibrary\` A/B (\`O-11 / R-04\`)"
        echo ""
        echo "| \`dxvk.enableGraphicsPipelineLibrary\` | \`duobench\` FPS (Delta) | \`duobench\` p50/p99 | \`3DMark\` Gfx Score | \`GT1 / GT2\` FPS | dmesg Faults | Frame Capture | Verdict |"
        echo "|---|---:|---|---:|---|---:|---|---|"
    } >> "$OUT_FILE"

    BASE_GPL_DB=""
    BASE_GPL_3D=""
    for gpl in False True; do
        echo "  -> Probing dxvk.enableGraphicsPipelineLibrary = ${gpl} ..."
        DB_ST="n/a" DB_FLT="0" DB_FPS="0.00" DB_P50="n/a" DB_P99="n/a" DB_FCHK="skipped" DB_NOTE="skipped"
        if [ "$HAS_DUOBENCH" = "1" ]; then
            REC="$(run_duobench_case "gpl_${gpl}" "" "$gpl")"
            IFS='|' read -r DB_ST DB_FLT DB_FPS DB_P50 DB_P99 DB_FCHK DB_NOTE <<< "$REC"
            [ "$gpl" = "False" ] && BASE_GPL_DB="$DB_FPS"
        fi
        DM_ST="n/a" DM_FLT="0" DM_GFX="0" DM_GT1="0.00" DM_GT2="0.00" DM_FCHK="skipped" DM_NOTE="skipped"
        if [ "$HAS_3DMARK" = "1" ]; then
            REC="$(run_3dmark_case "gpl_${gpl}" "" "$gpl")"
            IFS='|' read -r DM_ST DM_FLT DM_GFX DM_GT1 DM_GT2 DM_FCHK DM_NOTE <<< "$REC"
            [ "$gpl" = "False" ] && BASE_GPL_3D="$DM_GFX"
        fi

        d_db="baseline"
        [ "$HAS_DUOBENCH" = "1" ] && [ "$gpl" = "True" ] && [ -n "$BASE_GPL_DB" ] && d_db="$(pct_delta "$BASE_GPL_DB" "$DB_FPS")"
        d_3d=""
        [ "$HAS_3DMARK" = "1" ] && [ "$gpl" = "True" ] && [ -n "$BASE_GPL_3D" ] && d_3d=" ($(pct_delta "$BASE_GPL_3D" "$DM_GFX"))"

        tot_flt="$DB_FLT"
        if [ "$DM_FLT" -gt "$tot_flt" ] 2>/dev/null; then tot_flt="$DM_FLT"; fi
        fchk="${DM_FCHK}"
        [ "$fchk" = "skipped" ] && fchk="${DB_FCHK}"

        verdict="PASS"
        if [ "$DB_ST" = "FAIL" ] || [ "$DM_ST" = "FAIL" ]; then
            verdict="**FAIL** (db=${DB_NOTE}, 3d=${DM_NOTE})"
        fi

        printf '| `%s` | `%s` (%s) | `%s / %s` | `%s`%s | `%s / %s` | `%s` | `%s` | %s |\n' \
            "$gpl" "$DB_FPS" "$d_db" "$DB_P50" "$DB_P99" "$DM_GFX" "$d_3d" "$DM_GT1" "$DM_GT2" "$tot_flt" "$fchk" "$verdict" \
            >> "$OUT_FILE"
        echo "     duobench=${DB_FPS} (${d_db}) 3dmark_gfx=${DM_GFX}${d_3d} gt1/gt2=${DM_GT1}/${DM_GT2} faults=${tot_flt} frame=${fchk} [${verdict}]"
    done
    echo "" >> "$OUT_FILE"
fi

echo "==> Mesa 26.3.1 tuning probe complete. Report saved to: ${OUT_FILE}"
