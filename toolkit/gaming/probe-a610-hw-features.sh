#!/usr/bin/env bash
# toolkit/gaming/probe-a610-hw-features.sh
#
# Safe, read-only runtime Adreno 610 (Qualcomm SM6125 / Turnip Mesa 26.3.1)
# silicon feature prober using Mesa's FD_DEV_FEATURES override mechanism.
#
# Every candidate property below was verified directly against Mesa 26.3.1's
# src/freedreno/common/freedreno_devices.py and generated freedreno_devices.h
# (struct fd_dev_info __info9 / FD610 + fd_dev_info_apply_dbg_options()) so
# Turnip never aborts with "Invalid feature" and every candidate tests a boolean
# hardware feature that defaults to False on FD610.
#
# Safety guarantees:
#   - 100% runtime-only (never edits /etc/, /opt/mesa-a610, or kernel files).
#   - Strict timeout + SIGKILL grace on every vkpeak / vkmark / vkcube command.
#   - Compares kernel dmesg GPU / SMMU / hangcheck fault counts BEFORE vs AFTER
#     every single probe; any fault delta immediately marks the candidate FAIL.
#   - Runs each candidate in strict isolation first, then runs a combined pass
#     ONLY over fault-free winning properties.
#   - Writes full delta table to /home/duo/.cache/s665-bench/a610_hw_feature_probe.txt.
#
# Usage:
#   toolkit/gaming/probe-a610-hw-features.sh [options]
#   toolkit/gaming/probe-a610-hw-features.sh --list
set -euo pipefail

OUT_FILE="${A610_PROBE_OUT:-/home/duo/.cache/s665-bench/a610_hw_feature_probe.txt}"
VKPEAK_BIN="${A610_PROBE_VKPEAK:-}"
VKMARK_BIN="${A610_PROBE_VKMARK:-}"
VKMARK_OPT_ROOT="${A610_PROBE_VKMARK_ROOT:-/tmp/s665-bench/opt-root}"
VKPEAK_TIMEOUT="${A610_PROBE_VKPEAK_TIMEOUT:-150}"
SANITY_TIMEOUT="${A610_PROBE_SANITY_TIMEOUT:-25}"
ONLY_FILTER=""
SKIP_COMBINED="0"
LIST_ONLY="0"
WIN_THRESHOLD_PCT="1.5"

# All 12 verified Mesa 26.3.1 GPUProps booleans (info->props.<name>) that default
# to False on FD610 (__info9) and are accepted by fd_dev_info_apply_dbg_options().
ALL_CANDIDATES=(
    "storage_16bit"
    "has_fs_tex_prefetch"
    "has_gmem_fast_clear"
    "supports_double_threadsize"
    "has_lrz_dir_tracking"
    "enable_lrz_fast_clear"
    "has_lrz_feedback"
    "has_early_preamble"
    "has_scalar_alu"
    "has_dp2acc"
    "has_z24uint_s8uint"
    "has_dp4acc"
)

describe_prop() {
    case "$1" in
        storage_16bit)              echo "16-bit SSBO/storage load-store (unlocks FP16/INT16 storage compute)" ;;
        has_fs_tex_prefetch)        echo "Fragment shader hardware texture prefetch" ;;
        has_gmem_fast_clear)        echo "Hardware GMEM tile fast-clear" ;;
        supports_double_threadsize) echo "Double wave threadsize (128 fibers/wave ALU occupancy)" ;;
        has_lrz_dir_tracking)       echo "LRZ depth-direction tracking (reduces LRZ invalidation)" ;;
        enable_lrz_fast_clear)      echo "Hardware LRZ buffer fast-clear" ;;
        has_lrz_feedback)           echo "LRZ early-Z/fragment depth feedback" ;;
        has_early_preamble)         echo "Early shader preamble execution (uniform hoisting)" ;;
        has_scalar_alu)             echo "Scalar ALU instruction issue in ir3" ;;
        has_dp2acc)                 echo "DP2A 16-bit dot-product accumulate ALU instruction" ;;
        has_z24uint_s8uint)         echo "Native Z24_UINT_S8_UINT depth-stencil sampling" ;;
        has_dp4acc)                 echo "Hardware DP4A int8 dot-product accumulate instruction" ;;
        *)                          echo "Adreno 6xx GPUProps boolean" ;;
    esac
}

usage() {
    cat <<'EOF'
Usage: probe-a610-hw-features.sh [options]

Options:
  --out <path>          Report file path (default: /home/duo/.cache/s665-bench/a610_hw_feature_probe.txt)
  --vkpeak <path>       Explicit path to ARM64 vkpeak binary
  --vkmark <path>       Explicit path to vkmark binary (optional; falls back to vkcube sanity)
  --timeout <secs>      Per-test vkpeak timeout in seconds (default: 150)
  --only <p1,p2,...>    Comma-separated subset of verified candidates to probe
  --skip-combined       Skip the combined-winners verification pass
  --list                Print all 12 Mesa 26.3.1 verified FD_DEV_FEATURES candidates and exit
  -h, --help            Show this help message
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --out)
            [ $# -ge 2 ] || { echo "ERROR: --out requires a path" >&2; exit 2; }
            OUT_FILE="$2"; shift 2 ;;
        --vkpeak)
            [ $# -ge 2 ] || { echo "ERROR: --vkpeak requires a path" >&2; exit 2; }
            VKPEAK_BIN="$2"; shift 2 ;;
        --vkmark)
            [ $# -ge 2 ] || { echo "ERROR: --vkmark requires a path" >&2; exit 2; }
            VKMARK_BIN="$2"; shift 2 ;;
        --timeout)
            [ $# -ge 2 ] || { echo "ERROR: --timeout requires seconds" >&2; exit 2; }
            VKPEAK_TIMEOUT="$2"; shift 2 ;;
        --only)
            [ $# -ge 2 ] || { echo "ERROR: --only requires a comma-separated list" >&2; exit 2; }
            ONLY_FILTER="$2"; shift 2 ;;
        --skip-combined)
            SKIP_COMBINED="1"; shift ;;
        --list)
            LIST_ONLY="1"; shift ;;
        -h|--help)
            usage; exit 0 ;;
        *)
            echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

if [ "$LIST_ONLY" = "1" ]; then
    printf '%-28s %s\n' "FD_DEV_FEATURES Property" "Mesa 26.3.1 A610 Role (Default: False on FD610)"
    printf '%-28s %s\n' "----------------------------" "--------------------------------------------------------------"
    for prop in "${ALL_CANDIDATES[@]}"; do
        printf '%-28s %s\n' "$prop" "$(describe_prop "$prop")"
    done
    exit 0
fi

# Validate --only filter strictly against the verified Mesa 26.3.1 allowlist
CANDIDATES=()
if [ -n "$ONLY_FILTER" ]; then
    IFS=',' read -ra REQ_PROPS <<< "$ONLY_FILTER"
    for rp in "${REQ_PROPS[@]}"; do
        rp="${rp//[[:space:]]/}"
        [ -z "$rp" ] && continue
        valid="0"
        for ap in "${ALL_CANDIDATES[@]}"; do
            if [ "$rp" = "$ap" ]; then
                valid="1"
                break
            fi
        done
        if [ "$valid" != "1" ]; then
            echo "ERROR: '$rp' is not in the Mesa 26.3.1 verified FD610 allowlist. Run --list to view valid names." >&2
            exit 2
        fi
        CANDIDATES+=("$rp")
    done
else
    CANDIDATES=("${ALL_CANDIDATES[@]}")
fi

if [ "${#CANDIDATES[@]}" -eq 0 ]; then
    echo "ERROR: No candidates selected." >&2
    exit 2
fi

# Locate vkpeak binary
if [ -z "$VKPEAK_BIN" ]; then
    for cand in \
        "/home/duo/.cache/s665-bench/vkpeak" \
        "/tmp/s665-bench/vkpeak" \
        "/usr/local/bin/vkpeak" \
        "$(command -v vkpeak 2>/dev/null || true)"
    do
        if [ -n "$cand" ] && [ -x "$cand" ]; then
            VKPEAK_BIN="$cand"
            break
        fi
    done
fi

if [ -z "$VKPEAK_BIN" ] || [ ! -x "$VKPEAK_BIN" ]; then
    echo "ERROR: ARM64 vkpeak binary not found (checked /home/duo/.cache/s665-bench/vkpeak, /tmp/s665-bench/vkpeak, /usr/local/bin/vkpeak, PATH)." >&2
    echo "       Pass --vkpeak /path/to/vkpeak or stage nihui/vkpeak first." >&2
    exit 1
fi

# Locate optional vkmark (native or unpacked zero-install opt-root) or vkcube fallback
SANITY_MODE="none"
VKMARK_EXTRA_LD=""
VKMARK_EXTRA_ARGS=()
if [ -n "$VKMARK_BIN" ] && [ -x "$VKMARK_BIN" ]; then
    SANITY_MODE="vkmark"
elif command -v vkmark >/dev/null 2>&1; then
    VKMARK_BIN="$(command -v vkmark)"
    SANITY_MODE="vkmark"
elif [ -x "$VKMARK_OPT_ROOT/usr/bin/vkmark" ]; then
    VKMARK_BIN="$VKMARK_OPT_ROOT/usr/bin/vkmark"
    VKMARK_EXTRA_LD="$VKMARK_OPT_ROOT/usr/lib/aarch64-linux-gnu:$VKMARK_OPT_ROOT/usr/lib/aarch64-linux-gnu/vkmark"
    VKMARK_EXTRA_ARGS=(
        --winsys-dir "$VKMARK_OPT_ROOT/usr/lib/aarch64-linux-gnu/vkmark"
        --data-dir "$VKMARK_OPT_ROOT/usr/share/vkmark"
    )
    SANITY_MODE="vkmark"
elif [ -x "/home/duo/.cache/s665-bench/opt/root/usr/bin/vkmark" ]; then
    VKMARK_OPT_ROOT="/home/duo/.cache/s665-bench/opt/root"
    VKMARK_BIN="$VKMARK_OPT_ROOT/usr/bin/vkmark"
    VKMARK_EXTRA_LD="$VKMARK_OPT_ROOT/usr/lib/aarch64-linux-gnu:$VKMARK_OPT_ROOT/usr/lib/aarch64-linux-gnu/vkmark"
    VKMARK_EXTRA_ARGS=(
        --winsys-dir "$VKMARK_OPT_ROOT/usr/lib/aarch64-linux-gnu/vkmark"
        --data-dir "$VKMARK_OPT_ROOT/usr/share/vkmark"
    )
    SANITY_MODE="vkmark"
elif command -v vkcube >/dev/null 2>&1; then
    SANITY_MODE="vkcube"
fi

# Helper: count kernel GPU / SMMU / hangcheck fault lines in dmesg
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

# Helper: extract numeric value for a vkpeak metric key (returns 0.00 if absent)
parse_vkpeak_metric() {
    local txt="$1"
    local key="$2"
    printf '%s\n' "$txt" | awk -v k="$key" '
        $1 == k && $2 == "=" {
            val = $3
            if (val ~ /^[0-9]+(\.[0-9]+)?$/) { print val; found = 1; exit }
        }
        END { if (!found) print "0.00" }
    '
}

# Helper: percentage delta (after vs before), prints "NEW" when base == 0 and after > 0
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

is_meaningful_win() {
    awk -v b="$1" -v a="$2" -v thr="$WIN_THRESHOLD_PCT" 'BEGIN {
        if (b + 0 <= 0.0001 && a + 0 > 0.5) { exit 0 }
        if (b + 0 > 0.0001 && (((a - b) / b) * 100.0) >= thr + 0) { exit 0 }
        exit 1
    }'
}

is_regression() {
    awk -v b="$1" -v a="$2" 'BEGIN {
        if (b + 0 > 0.0001 && (((a - b) / b) * 100.0) <= -2.0) { exit 0 }
        exit 1
    }'
}

# Run a single isolated probe (baseline if fd_feat is empty)
# Outputs pipe-delimited record:
# status|fault_delta|fp32_s|fp32_v4|fp16_s|fp16_v4|int32_s|int8_dp|copy_d2d|sanity_val|note
run_single_probe() {
    local label="$1"
    local fd_feat="$2"

    local faults_before faults_after fault_delta
    faults_before="$(count_gpu_faults)"

    local tmp_out tmp_err
    tmp_out="$(mktemp)"
    tmp_err="$(mktemp)"

    local vk_rc=0
    if [ -n "$fd_feat" ]; then
        timeout -k 5 "$VKPEAK_TIMEOUT" \
            env TU_DEBUG="noconform" \
                FD_DEV_FEATURES="$fd_feat" \
                VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/10_freedreno_a610.json}" \
                "$VKPEAK_BIN" >"$tmp_out" 2>"$tmp_err" || vk_rc=$?
    else
        timeout -k 5 "$VKPEAK_TIMEOUT" \
            env -u FD_DEV_FEATURES \
                TU_DEBUG="noconform" \
                VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/10_freedreno_a610.json}" \
                "$VKPEAK_BIN" >"$tmp_out" 2>"$tmp_err" || vk_rc=$?
    fi

    local vk_out vk_err
    vk_out="$(cat "$tmp_out")"
    vk_err="$(cat "$tmp_err")"
    rm -f "$tmp_out" "$tmp_err"

    local fp32_s fp32_v4 fp16_s fp16_v4 int32_s int8_dp copy_d2d
    fp32_s="$(parse_vkpeak_metric "$vk_out" "fp32-scalar")"
    fp32_v4="$(parse_vkpeak_metric "$vk_out" "fp32-vec4")"
    fp16_s="$(parse_vkpeak_metric "$vk_out" "fp16-scalar")"
    fp16_v4="$(parse_vkpeak_metric "$vk_out" "fp16-vec4")"
    int32_s="$(parse_vkpeak_metric "$vk_out" "int32-scalar")"
    int8_dp="$(parse_vkpeak_metric "$vk_out" "int8-dotprod")"
    copy_d2d="$(parse_vkpeak_metric "$vk_out" "copy-d2d")"

    # Quick rendering sanity test (vkmark short benchmark or vkcube 30 frames)
    local sanity_rc=0 sanity_val="n/a" sanity_out=""
    if [ "$vk_rc" -eq 0 ] && [ "$SANITY_MODE" = "vkmark" ] && [ -n "${WAYLAND_DISPLAY:-}" ]; then
        local stmp_out stmp_err
        stmp_out="$(mktemp)"
        stmp_err="$(mktemp)"
        local ld_val="${LD_LIBRARY_PATH:-}"
        if [ -n "$VKMARK_EXTRA_LD" ]; then
            ld_val="${VKMARK_EXTRA_LD}${ld_val:+:${ld_val}}"
        fi
        if [ -n "$fd_feat" ]; then
            timeout -k 5 "$SANITY_TIMEOUT" \
                env TU_DEBUG="noconform" \
                    FD_DEV_FEATURES="$fd_feat" \
                    VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/10_freedreno_a610.json}" \
                    LD_LIBRARY_PATH="$ld_val" \
                    "$VKMARK_BIN" "${VKMARK_EXTRA_ARGS[@]}" \
                    --winsys wayland --size 1280x720 --present-mode immediate \
                    -b "shading:shading=phong:duration=3.0" \
                    -b "texture:texture-filter=linear:duration=3.0" \
                    >"$stmp_out" 2>"$stmp_err" || sanity_rc=$?
        else
            timeout -k 5 "$SANITY_TIMEOUT" \
                env -u FD_DEV_FEATURES \
                    TU_DEBUG="noconform" \
                    VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/10_freedreno_a610.json}" \
                    LD_LIBRARY_PATH="$ld_val" \
                    "$VKMARK_BIN" "${VKMARK_EXTRA_ARGS[@]}" \
                    --winsys wayland --size 1280x720 --present-mode immediate \
                    -b "shading:shading=phong:duration=3.0" \
                    -b "texture:texture-filter=linear:duration=3.0" \
                    >"$stmp_out" 2>"$stmp_err" || sanity_rc=$?
        fi
        sanity_out="$(cat "$stmp_out")"
        rm -f "$stmp_out" "$stmp_err"
        if [ "$sanity_rc" -eq 0 ]; then
            sanity_val="$(printf '%s\n' "$sanity_out" | awk '/vkmark Score:/ { print $3; found=1; exit } END { if (!found) print "ok" }')"
        else
            sanity_val="ERR(${sanity_rc})"
        fi
    elif [ "$vk_rc" -eq 0 ] && [ "$SANITY_MODE" = "vkcube" ] && [ -n "${WAYLAND_DISPLAY:-}" ]; then
        if [ -n "$fd_feat" ]; then
            timeout -k 5 "$SANITY_TIMEOUT" \
                env TU_DEBUG="noconform" FD_DEV_FEATURES="$fd_feat" \
                    VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/10_freedreno_a610.json}" \
                    vkcube --c 30 >/dev/null 2>&1 || sanity_rc=$?
        else
            timeout -k 5 "$SANITY_TIMEOUT" \
                env -u FD_DEV_FEATURES TU_DEBUG="noconform" \
                    VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/10_freedreno_a610.json}" \
                    vkcube --c 30 >/dev/null 2>&1 || sanity_rc=$?
        fi
        [ "$sanity_rc" -eq 0 ] && sanity_val="cube-ok" || sanity_val="ERR(${sanity_rc})"
    fi

    faults_after="$(count_gpu_faults)"
    if [ "$faults_before" -ge 0 ] && [ "$faults_after" -ge 0 ]; then
        fault_delta=$(( faults_after - faults_before ))
    else
        fault_delta=-1
    fi

    local status="PASS" note="clean"
    if printf '%s\n' "$vk_err" | grep -qi "Invalid feature"; then
        status="FAIL"
        note="invalid-feature"
    elif [ "$vk_rc" -eq 124 ] || [ "$vk_rc" -eq 137 ]; then
        status="FAIL"
        note="vkpeak-timeout(${vk_rc})"
    elif [ "$vk_rc" -ne 0 ]; then
        status="FAIL"
        note="vkpeak-exit(${vk_rc})"
    elif [ "$fault_delta" -gt 0 ]; then
        status="FAIL"
        note="dmesg-gpu-fault(+${fault_delta})"
    elif [ "$sanity_rc" -ne 0 ]; then
        status="FAIL"
        note="sanity-exit(${sanity_rc})"
    elif awk -v v="$fp32_s" 'BEGIN { exit !(v + 0 <= 0.1) }'; then
        status="FAIL"
        note="zero-fp32-output"
    fi

    printf '%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s\n' \
        "$status" "$fault_delta" "$fp32_s" "$fp32_v4" "$fp16_s" "$fp16_v4" \
        "$int32_s" "$int8_dp" "$copy_d2d" "$sanity_val" "$note"
}

mkdir -p "$(dirname "$OUT_FILE")"

# Capture system & driver banner
TIMESTAMP="$(date -u '+%Y-%m-%d %H:%M:%S UTC')"
KERNEL_REL="$(uname -r 2>/dev/null || echo unknown)"
GPU_CUR_MAX="$(cat /sys/class/devfreq/5900000.gpu/max_freq 2>/dev/null || echo unknown)"
MESA_SUMMARY="$(TU_DEBUG=noconform vulkaninfo --summary 2>/dev/null | grep -E 'driverInfo|deviceName|apiVersion' | head -n 4 | tr '\n' ' ' || echo 'vulkaninfo unavailable')"

echo "==> Adreno 610 FD_DEV_FEATURES Runtime Silicon Prober"
echo "    vkpeak : $VKPEAK_BIN"
echo "    sanity : $SANITY_MODE (${VKMARK_BIN:-n/a})"
echo "    report : $OUT_FILE"
echo "    props  : ${#CANDIDATES[@]} verified Mesa 26.3.1 FD610 booleans"

# 1. Baseline pass
echo "==> [0/${#CANDIDATES[@]}] Running baseline (FD_DEV_FEATURES unset, TU_DEBUG=noconform)..."
BASE_REC="$(run_single_probe "baseline" "")"
IFS='|' read -r BASE_ST BASE_FLT BASE_FP32S BASE_FP32V BASE_FP16S BASE_FP16V BASE_I32S BASE_I8DP BASE_D2D BASE_SAN BASE_NOTE <<< "$BASE_REC"

if [ "$BASE_ST" != "PASS" ]; then
    echo "ERROR: Baseline probe failed ($BASE_ST / $BASE_NOTE, faults=$BASE_FLT). Aborting safely." >&2
    exit 1
fi

{
    echo "# Adreno 610 (SM6125) Runtime FD_DEV_FEATURES Silicon Probe"
    echo ""
    echo "- **Timestamp:** $TIMESTAMP"
    echo "- **Kernel:** \`$KERNEL_REL\` · **GPU max_freq:** \`$GPU_CUR_MAX\`"
    echo "- **Vulkan Driver:** $MESA_SUMMARY"
    echo "- **Probes:** \`$VKPEAK_BIN\` (timeout \`${VKPEAK_TIMEOUT}s\`) + sanity \`$SANITY_MODE\` (timeout \`${SANITY_TIMEOUT}s\`)"
    echo ""
    echo "| Candidate (\`FD_DEV_FEATURES\`) | Status | dmesg Faults | fp32-scalar (GFLOPS) | fp32-vec4 (GFLOPS) | fp16-scalar / vec4 | int32-scalar (GIOPS) | int8-dotprod (GIOPS) | copy-d2d (GB/s) | Sanity ($SANITY_MODE) | Verdict / Note |"
    echo "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---|"
    printf '| **baseline (default FD610)** | `%s` | `%s` | `%s` | `%s` | `%s / %s` | `%s` | `%s` | `%s` | `%s` | %s |\n' \
        "$BASE_ST" "$BASE_FLT" "$BASE_FP32S" "$BASE_FP32V" "$BASE_FP16S" "$BASE_FP16V" \
        "$BASE_I32S" "$BASE_I8DP" "$BASE_D2D" "$BASE_SAN" "$BASE_NOTE"
} > "$OUT_FILE"

WINNERS=()
SAFE_PASS=()
FAILED=()

idx=0
for prop in "${CANDIDATES[@]}"; do
    idx=$(( idx + 1 ))
    echo "==> [${idx}/${#CANDIDATES[@]}] Probing FD_DEV_FEATURES=${prop}=true ..."
    REC="$(run_single_probe "$prop" "${prop}=true")"
    IFS='|' read -r ST FLT FP32S FP32V FP16S FP16V I32S I8DP D2D SAN NOTE <<< "$REC"

    d_fp32s="$(pct_delta "$BASE_FP32S" "$FP32S")"
    d_fp32v="$(pct_delta "$BASE_FP32V" "$FP32V")"
    d_i32s="$(pct_delta "$BASE_I32S" "$I32S")"
    d_i8dp="$(pct_delta "$BASE_I8DP" "$I8DP")"
    d_d2d="$(pct_delta "$BASE_D2D" "$D2D")"

    verdict="$NOTE"
    if [ "$ST" = "PASS" ]; then
        SAFE_PASS+=("$prop")
        win_flag="0"
        reg_flag="0"
        if is_meaningful_win "$BASE_FP32S" "$FP32S" || \
           is_meaningful_win "$BASE_FP32V" "$FP32V" || \
           is_meaningful_win "$BASE_FP16S" "$FP16S" || \
           is_meaningful_win "$BASE_FP16V" "$FP16V" || \
           is_meaningful_win "$BASE_I32S" "$I32S" || \
           is_meaningful_win "$BASE_I8DP" "$I8DP" || \
           is_meaningful_win "$BASE_D2D" "$D2D"; then
            win_flag="1"
        fi
        if [[ "$SAN" =~ ^[0-9]+$ ]] && [[ "$BASE_SAN" =~ ^[0-9]+$ ]]; then
            if is_meaningful_win "$BASE_SAN" "$SAN"; then
                win_flag="1"
            fi
            if is_regression "$BASE_SAN" "$SAN"; then
                reg_flag="1"
            fi
        fi
        if is_regression "$BASE_FP32S" "$FP32S" || is_regression "$BASE_FP32V" "$FP32V" || is_regression "$BASE_D2D" "$D2D"; then
            reg_flag="1"
        fi

        if [ "$win_flag" = "1" ] && [ "$reg_flag" = "0" ]; then
            verdict="**PASS (WIN)**"
            WINNERS+=("$prop")
        elif [ "$reg_flag" = "1" ]; then
            verdict="PASS (REGRESS)"
        else
            verdict="PASS (NEUTRAL)"
        fi
    else
        verdict="**FAIL** ($NOTE)"
        FAILED+=("$prop:$NOTE")
    fi

    printf '| `%s=true` | `%s` | `%s` | `%s` (%s) | `%s` (%s) | `%s / %s` | `%s` (%s) | `%s` (%s) | `%s` (%s) | `%s` | %s |\n' \
        "$prop" "$ST" "$FLT" "$FP32S" "$d_fp32s" "$FP32V" "$d_fp32v" \
        "$FP16S" "$FP16V" "$I32S" "$d_i32s" "$I8DP" "$d_i8dp" "$D2D" "$d_d2d" "$SAN" "$verdict" \
        >> "$OUT_FILE"
    echo "    -> $ST (faults=$FLT) fp32s=$FP32S ($d_fp32s) fp32v4=$FP32V ($d_fp32v) fp16=$FP16S/$FP16V d2d=$D2D ($d_d2d) sanity=$SAN [$verdict]"
done

# 2. Combined winners pass (only if >= 2 fault-free winners exist)
if [ "$SKIP_COMBINED" != "1" ] && [ "${#WINNERS[@]}" -ge 2 ]; then
    COMBO_EXPR=""
    for w in "${WINNERS[@]}"; do
        COMBO_EXPR="${COMBO_EXPR:+${COMBO_EXPR}:}${w}=true"
    done
    echo "==> Running combined winners pass: FD_DEV_FEATURES=${COMBO_EXPR}"
    CREC="$(run_single_probe "combined-winners" "$COMBO_EXPR")"
    IFS='|' read -r CST CFLT CFP32S CFP32V CFP16S CFP16V CI32S CI8DP CD2D CSAN CNOTE <<< "$CREC"
    cd_fp32s="$(pct_delta "$BASE_FP32S" "$CFP32S")"
    cd_fp32v="$(pct_delta "$BASE_FP32V" "$CFP32V")"
    cd_i32s="$(pct_delta "$BASE_I32S" "$CI32S")"
    cd_i8dp="$(pct_delta "$BASE_I8DP" "$CI8DP")"
    cd_d2d="$(pct_delta "$BASE_D2D" "$CD2D")"
    printf '| **combined winners** (`%s`) | `%s` | `%s` | `%s` (%s) | `%s` (%s) | `%s / %s` | `%s` (%s) | `%s` (%s) | `%s` (%s) | `%s` | %s |\n' \
        "$COMBO_EXPR" "$CST" "$CFLT" "$CFP32S" "$cd_fp32s" "$CFP32V" "$cd_fp32v" \
        "$CFP16S" "$CFP16V" "$CI32S" "$cd_i32s" "$CI8DP" "$cd_i8dp" "$CD2D" "$cd_d2d" "$CSAN" "$CNOTE" \
        >> "$OUT_FILE"
    echo "    -> COMBINED $CST (faults=$CFLT) fp32s=$CFP32S ($cd_fp32s) fp32v4=$CFP32V ($cd_fp32v) d2d=$CD2D ($cd_d2d) sanity=$CSAN"
fi

{
    echo ""
    echo "## Summary"
    echo ""
    echo "- **Fault-free PASS (${#SAFE_PASS[@]}/${#CANDIDATES[@]}):** ${SAFE_PASS[*]:-none}"
    echo "- **Measured Winners (${#WINNERS[@]}):** ${WINNERS[*]:-none}"
    echo "- **Failed / Unsupported (${#FAILED[@]}):** ${FAILED[*]:-none}"
    if [ "${#WINNERS[@]}" -gt 0 ]; then
        REC_EXPR=""
        for w in "${WINNERS[@]}"; do
            REC_EXPR="${REC_EXPR:+${REC_EXPR}:}${w}=true"
        done
        echo "- **Candidate \`FD_DEV_FEATURES\` for further 3DMark / game A/B:** \`FD_DEV_FEATURES=${REC_EXPR}\`"
    fi
} >> "$OUT_FILE"

echo "==> Probe complete. Report saved to: $OUT_FILE"
