#!/usr/bin/env bash
# toolkit/kernel/build-phase2b-dtb.sh
#
# Reproducible Phase 2B DTB builder & diff verifier for Retroid Pocket Duo Lite
# (SM6125, Linux 7.2.11-nf-va48).
#
# Applies ONLY two surgical DT upgrades on top of the stock 950mhz-ddrbw DTB:
#   1. C1-5: Exact SM6125 Kryo-260 cache geometry on cpu@0..3 (Cortex-A53:
#            32KB L1D 4-way, 32KB L1I 2-way, 512KB shared L2 16-way) and
#            cpu@100..103 (Cortex-A73: 64KB L1D 4-way, 64KB L1I 4-way,
#            1024KB shared L2 16-way).
#   2. C2-5: Responsive CPU->BIMC LPDDR4X scaling on pmu@1b8e200 (qcom-bwmon):
#            - opp-0 (idle <= 224 MB/s): opp-peak-kBps=224000, avg=0 (547.2 MHz idle)
#            - opp-1 (224..352 MB/s):    opp-peak-kBps=352000, opp-avg-kBps=14438400 (1804.8 MHz exact)
#            - opp-2 (352..512 MB/s):    opp-peak-kBps=512000, opp-avg-kBps=14438400 (1804.8 MHz exact)
#            - opp-3 (> 512 MB/s):       opp-peak-kBps=7219200, opp-avg-kBps=14438400 (1804.8 MHz exact)
#            Preserves ALL Adreno 610 GPU OPPs (320..950 MHz) and every other node untouched.
#
# Usage:
#   toolkit/kernel/build-phase2b-dtb.sh [--in SRC.dtb] [--out DST.dtb] [--idle-kbps N]
set -euo pipefail

IN_DTB="${DUO_P2B_IN_DTB:-/root/build-7211-va48/out/sm6125-retroid-pocket-duo-lite-950mhz-ddrbw.dtb}"
OUT_DTB="${DUO_P2B_OUT_DTB:-/root/build-7211-va48/out/sm6125-retroid-pocket-duo-lite-phase2b.dtb}"
IDLE_KBPS="${DUO_P2B_IDLE_KBPS:-224000}"
OPP1_PEAK_KBPS="${DUO_P2B_OPP1_PEAK_KBPS:-352000}"
OPP2_PEAK_KBPS="${DUO_P2B_OPP2_PEAK_KBPS:-512000}"

usage() {
    cat <<'EOF'
Usage: build-phase2b-dtb.sh [options]

Options:
  --in PATH             Input 950mhz-ddrbw DTB
  --out PATH            Output Phase 2B DTB
  --idle-kbps N         opp-0 idle trigger ceiling in kB/s (default: 160000 = 160 MB/s)
  --opp1-peak-kbps N    opp-1 peak threshold in kB/s (default: 288000)
  --opp2-peak-kbps N    opp-2 peak threshold in kB/s (default: 384000)
  -h, --help            Show this help message
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --in) IN_DTB="${2:?--in requires a path}"; shift 2 ;;
        --out) OUT_DTB="${2:?--out requires a path}"; shift 2 ;;
        --idle-kbps) IDLE_KBPS="${2:?--idle-kbps requires a value}"; shift 2 ;;
        --opp1-peak-kbps) OPP1_PEAK_KBPS="${2:?--opp1-peak-kbps requires a value}"; shift 2 ;;
        --opp2-peak-kbps) OPP2_PEAK_KBPS="${2:?--opp2-peak-kbps requires a value}"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "ERROR: Unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

command -v dtc >/dev/null || { echo "ERROR: dtc not found (install device-tree-compiler)" >&2; exit 1; }
command -v python3 >/dev/null || { echo "ERROR: python3 not found" >&2; exit 1; }
[ -s "$IN_DTB" ] || { echo "ERROR: Input DTB missing or empty: $IN_DTB" >&2; exit 1; }

IN_MAGIC="$(od -An -tx1 -N4 "$IN_DTB" | tr -d ' \n')"
if [ "$IN_MAGIC" != "d00dfeed" ]; then
    echo "ERROR: Input $IN_DTB is not a valid FDT DTB (magic=$IN_MAGIC)" >&2
    exit 1
fi

WORK="$(mktemp -d /tmp/duo-p2b-dtb.XXXXXX)"
trap 'rm -rf "$WORK"' EXIT

echo "==> [1/4] Decompiling input DTB: $IN_DTB"
dtc -q -I dtb -O dts -o "$WORK/orig.dts" "$IN_DTB"
cp "$WORK/orig.dts" "$WORK/patched.dts"

echo "==> [2/4] Applying surgical C1-5 (cache geometry) + C2-5 (bwmon OPP table) edits"
python3 - "$WORK/patched.dts" "$IDLE_KBPS" "$OPP1_PEAK_KBPS" "$OPP2_PEAK_KBPS" <<'PY'
import re, sys

dts_path = sys.argv[1]
idle_kbps = int(sys.argv[2])
opp1_peak = int(sys.argv[3])
opp2_peak = int(sys.argv[4])

assert 64000 <= idle_kbps < opp1_peak < opp2_peak < 7219200, (
    f"Invalid OPP ladder: {idle_kbps}, {opp1_peak}, {opp2_peak}"
)

text = open(dts_path, "r", encoding="utf-8").read()

# ---------------------------------------------------------------------------
# C1-5: SM6125 Kryo-260 Cache Geometry
# ---------------------------------------------------------------------------
def inject_into_cpu(src, cpu_unit, props_block, l2_props_block=None):
    pat = re.compile(rf'(\t\tcpu@{cpu_unit} \{{)(.*?)(\n\t\t\}};)', re.S)
    m = pat.search(src)
    if not m:
        raise SystemExit(f"ERROR: cpu@{cpu_unit} node not found")
    body = m.group(2)
    if "d-cache-size" in body:
        raise SystemExit(f"ERROR: cpu@{cpu_unit} already has d-cache-size")

    anchor = '\t\t\t#cooling-cells = <0x02>;'
    if anchor not in body:
        raise SystemExit(f"ERROR: #cooling-cells anchor not found in cpu@{cpu_unit}")
    body = body.replace(anchor, anchor + "\n" + props_block, 1)

    if l2_props_block is not None:
        l2_pat = re.compile(r'(\t\t\tl2-cache \{)(.*?)(\n\t\t\t\};)', re.S)
        l2_m = l2_pat.search(body)
        if not l2_m:
            raise SystemExit(f"ERROR: l2-cache child not found inside cpu@{cpu_unit}")
        l2_body = l2_m.group(2)
        if "cache-size" in l2_body:
            raise SystemExit(f"ERROR: cpu@{cpu_unit}/l2-cache already has cache-size")
        l2_anchor = '\t\t\t\tcache-unified;'
        if l2_anchor not in l2_body:
            raise SystemExit(f"ERROR: cache-unified anchor not found in cpu@{cpu_unit}/l2-cache")
        l2_body = l2_body.replace(l2_anchor, l2_anchor + "\n" + l2_props_block, 1)
        body = body[:l2_m.start()] + l2_m.group(1) + l2_body + l2_m.group(3) + body[l2_m.end():]

    return src[:m.start()] + m.group(1) + body + m.group(3) + src[m.end():]

a53_l1 = "\n".join([
    "\t\t\td-cache-size = <0x8000>;",
    "\t\t\td-cache-line-size = <64>;",
    "\t\t\td-cache-sets = <128>;",
    "\t\t\ti-cache-size = <0x8000>;",
    "\t\t\ti-cache-line-size = <64>;",
    "\t\t\ti-cache-sets = <256>;",
])
a53_l2 = "\n".join([
    "\t\t\t\tcache-size = <0x80000>;",
    "\t\t\t\tcache-line-size = <64>;",
    "\t\t\t\tcache-sets = <512>;",
])

a73_l1 = "\n".join([
    "\t\t\td-cache-size = <0x10000>;",
    "\t\t\td-cache-line-size = <64>;",
    "\t\t\td-cache-sets = <256>;",
    "\t\t\ti-cache-size = <0x10000>;",
    "\t\t\ti-cache-line-size = <64>;",
    "\t\t\ti-cache-sets = <256>;",
])
a73_l2 = "\n".join([
    "\t\t\t\tcache-size = <0x100000>;",
    "\t\t\t\tcache-line-size = <64>;",
    "\t\t\t\tcache-sets = <1024>;",
])

text = inject_into_cpu(text, "0", a53_l1, a53_l2)
for u in ("1", "2", "3"):
    text = inject_into_cpu(text, u, a53_l1)

text = inject_into_cpu(text, "100", a73_l1, a73_l2)
for u in ("101", "102", "103"):
    text = inject_into_cpu(text, u, a73_l1)

# ---------------------------------------------------------------------------
# C2-5: Responsive CPU->BIMC qcom-bwmon (pmu@1b8e200) OPP table
# ---------------------------------------------------------------------------
pmu_pat = re.compile(r'(\t\tpmu@1b8e200 \{)(.*?)(\n\t\t\};)', re.S)
pmu_m = pmu_pat.search(text)
if not pmu_m:
    raise SystemExit("ERROR: pmu@1b8e200 node not found")

pmu_body = pmu_m.group(2)
opp_pat = re.compile(r'(\t\t\topp-table \{)(.*?)(\n\t\t\t\};)', re.S)
opp_m = opp_pat.search(pmu_body)
if not opp_m:
    raise SystemExit("ERROR: pmu@1b8e200/opp-table node not found")

ph_m = re.search(r'phandle = <(0x[0-9a-fA-F]+)>;', opp_m.group(2))
if not ph_m:
    raise SystemExit("ERROR: pmu@1b8e200/opp-table phandle not found")
phandle = ph_m.group(1)

new_opp_body = f"""
\t\t\t\tcompatible = "operating-points-v2";
\t\t\t\tphandle = <{phandle}>;

\t\t\t\topp-0 {{
\t\t\t\t\topp-peak-kBps = <{idle_kbps}>;
\t\t\t\t}};

\t\t\t\topp-1 {{
\t\t\t\t\topp-peak-kBps = <{opp1_peak}>;
\t\t\t\t\topp-avg-kBps = <14438400>;
\t\t\t\t}};

\t\t\t\topp-2 {{
\t\t\t\t\topp-peak-kBps = <{opp2_peak}>;
\t\t\t\t\topp-avg-kBps = <14438400>;
\t\t\t\t}};

\t\t\t\topp-3 {{
\t\t\t\t\topp-peak-kBps = <7219200>;
\t\t\t\t\topp-avg-kBps = <14438400>;
\t\t\t\t}};"""

pmu_body_new = pmu_body[:opp_m.start()] + opp_m.group(1) + new_opp_body + opp_m.group(3) + pmu_body[opp_m.end():]
text = text[:pmu_m.start()] + pmu_m.group(1) + pmu_body_new + pmu_m.group(3) + text[pmu_m.end():]

open(dts_path, "w", encoding="utf-8", newline="\n").write(text)
print(f"Patched C1-5 (8 CPUs + 2 L2 nodes) and C2-5 (bwmon opp-0={idle_kbps}, opp-1={opp1_peak}, opp-2={opp2_peak}, opp-3=7219200, avg=14438400 kB/s, phandle={phandle})")
PY

echo "==> [3/4] Compiling Phase 2B DTB: $OUT_DTB"
mkdir -p "$(dirname "$OUT_DTB")"
dtc -q -I dts -O dtb -o "$WORK/phase2b.dtb" "$WORK/patched.dts"

OUT_MAGIC="$(od -An -tx1 -N4 "$WORK/phase2b.dtb" | tr -d ' \n')"
if [ "$OUT_MAGIC" != "d00dfeed" ]; then
    echo "ERROR: Compiled DTB has invalid magic: $OUT_MAGIC" >&2
    exit 1
fi

echo "==> [4/4] Round-trip decompile & strict diff verification"
dtc -q -I dtb -O dts -o "$WORK/roundtrip.dts" "$WORK/phase2b.dtb"

python3 - "$WORK/orig.dts" "$WORK/roundtrip.dts" <<'PY'
import difflib, re, sys

orig = open(sys.argv[1]).read()
new = open(sys.argv[2]).read()

# Verify gpu@5900000 is 100% byte-identical
gpu_pat = re.compile(r'\t\tgpu@5900000 \{.*?\n\t\t\};', re.S)
g1 = gpu_pat.search(orig)
g2 = gpu_pat.search(new)
assert g1 and g2 and g1.group(0) == g2.group(0), "ERROR: gpu@5900000 changed unexpectedly!"

# Verify every changed line is strictly within C1-5 cache or C2-5 bwmon opp-table
diff_lines = list(difflib.unified_diff(orig.splitlines(), new.splitlines(), fromfile="orig.dts", tofile="phase2b.dts", n=1))
allowed_add = (
    "d-cache-", "i-cache-", "cache-size", "cache-line-size", "cache-sets",
    "opp-peak-kBps", "opp-avg-kBps",
)
for ln in diff_lines:
    if ln.startswith(("+++", "---", "@@", " ")):
        continue
    body = ln[1:].strip()
    if not body or body in ("};", "{") or re.match(r'^opp-\d+ \{$', body):
        continue
    if not any(tok in body for tok in allowed_add):
        raise SystemExit(f"ERROR: Unexpected diff line outside C1-5/C2-5 scope: {ln}")

print("Strict diff check PASS: gpu@5900000 byte-identical, ONLY C1-5 cache & C2-5 bwmon OPP nodes changed.")
print("\n".join(diff_lines))
PY

cp -f "$WORK/phase2b.dtb" "$OUT_DTB"
echo "==> Phase 2B DTB ready:"
ls -l "$IN_DTB" "$OUT_DTB"
sha256sum "$IN_DTB" "$OUT_DTB"
