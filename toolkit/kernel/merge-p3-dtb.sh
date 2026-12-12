#!/usr/bin/env bash
# toolkit/kernel/merge-p3-dtb.sh
#
# Reproducible, order-preserving Wave 1 p3 DTB merger for Retroid Pocket Duo Lite
# (SM6125, Lean K1 Linux 7.2.11-nf-va48-a73-p3).
#
# Applies ONLY the 3 surgical Wave 1 p3 DT upgrades on top of phase2b.dtb WITHOUT
# `dtc -s` node sorting (which would sort cpu@100 before cpu@2 and break policy4/serial0-0!),
# while strictly preserving:
#   - C51 Kryo-260 L1/L2 cache geometry on cpu@0..3 and cpu@100..103
#   - C52 tuned 4-OPP qcom-bwmon table on pmu@1b8e200 (224 MB/s .. 14.4 GB/s)
#   - Stock 950 MHz Adreno 610 GPU OPPs on gpu@5900000 (no stale 980/1050 MHz OC)
#
# 3 Wave 1 p3 DT upgrades applied:
#   1. WL818S bottom-screen bridge (0098): gpio100 HPD pinctrl + hpd-gpios = <&tlmm 100 ACTIVE_HIGH>
#   2. TSENS0 thermal sensor (0117): wire verified GIC_SPI 275 ("uplow") + GIC_SPI 190 ("critical")
#   3. Venus video-codec@5a00000 (0118): drop 133.33 MHz OPP, map 410 MHz -> nom_plus, add 460 MHz turbo OPP
#
# Usage:
#   toolkit/kernel/merge-p3-dtb.sh --in phase2b.dtb --out phase2b-p3-merged.dtb
set -euo pipefail

IN_DTB="${DUO_P3_IN_DTB:-/root/build-7211-va48/out/sm6125-retroid-pocket-duo-lite-phase2b.dtb}"
OUT_DTB="${DUO_P3_OUT_DTB:-/root/build-7211-va48/out/sm6125-retroid-pocket-duo-lite-p3-phase2b-merged.dtb}"

while [ $# -gt 0 ]; do
    case "$1" in
        --in)  IN_DTB="${2:?--in requires a path}"; shift 2 ;;
        --out) OUT_DTB="${2:?--out requires a path}"; shift 2 ;;
        -h|--help) sed -n '2,21p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "ERROR: Unknown argument: $1" >&2; exit 2 ;;
    esac
done

command -v dtc >/dev/null || { echo "ERROR: dtc not found" >&2; exit 1; }
command -v python3 >/dev/null || { echo "ERROR: python3 not found" >&2; exit 1; }
[ -s "$IN_DTB" ] || { echo "ERROR: Input DTB missing or empty: $IN_DTB" >&2; exit 1; }

WORK="$(mktemp -d /tmp/duo-p3-dtb.XXXXXX)"
trap 'rm -rf "$WORK"' EXIT

# CRITICAL: NEVER pass `-s` to dtc (preserves original FDT node order!)
dtc -q -I dtb -O dts -o "$WORK/in.dts" "$IN_DTB"
cp "$WORK/in.dts" "$WORK/out.dts"

python3 - "$WORK/out.dts" <<'PY'
import re, sys

path = sys.argv[1]
txt = open(path, "r", encoding="utf-8").read()

# Find max existing phandle to allocate fresh phandle cleanly for wl818s-hpd-default-state
all_ph = [int(x, 16) for x in re.findall(r'phandle = <(0x[0-9a-fA-F]+)>;', txt)]
new_ph = max(all_ph) + 1
new_ph_hex = f"0x{new_ph:x}"

# Locate tlmm phandle (for hpd-gpios) and rpmpd opp8 (level 0x140 = nom_plus) / opp9 (turbo)
tlmm_m = re.search(r'pinctrl@500000 \{.*?phandle = <(0x[0-9a-fA-F]+)>;', txt, re.S)
assert tlmm_m, "tlmm pinctrl@500000 phandle not found"
tlmm_ph = tlmm_m.group(1)

nom_plus_m = re.search(r'opp-level = <0x140>;\s*phandle = <(0x[0-9a-fA-F]+)>;', txt)
assert nom_plus_m, "rpmpd opp-level 0x140 (nom_plus) phandle not found"
nom_plus_ph = nom_plus_m.group(1)

# 1. Add wl818s-hpd-default-state right after wl818s-rst-default-state (or pinctrl-0 target)
bridge_m = re.search(r'(\tbridge \{.*?pinctrl-0 = <(0x[0-9a-fA-F]+)>;)', txt, re.S)
assert bridge_m, "bridge node with pinctrl-0 not found"
rst_ph = bridge_m.group(2)

rst_node_pat = re.compile(rf'(\t\t\twl818s-[a-z0-9-]+-state \{{[^}}]*phandle = <{rst_ph}>;\n\t\t\t\}};)', re.S)
rst_m = rst_node_pat.search(txt)
assert rst_m, f"wl818s reset pinctrl node with phandle {rst_ph} not found"
if "wl818s-hpd-default-state" not in txt:
    hpd_node = (
        f"\n\n\t\t\twl818s-hpd-default-state {{\n"
        f"\t\t\t\tpins = \"gpio100\";\n"
        f"\t\t\t\tfunction = \"gpio\";\n"
        f"\t\t\t\tdrive-strength = <0x02>;\n"
        f"\t\t\t\tbias-pull-down;\n"
        f"\t\t\t\tinput-enable;\n"
        f"\t\t\t\tphandle = <{new_ph_hex}>;\n"
        f"\t\t\t}};"
    )
    txt = txt[:rst_m.end()] + hpd_node + txt[rst_m.end():]

# Wire pinctrl-0 and hpd-gpios into /bridge
old_b = f"\t\tpinctrl-0 = <{rst_ph}>;"
new_b = f"\t\tpinctrl-0 = <{rst_ph} {new_ph_hex}>;\n\t\thpd-gpios = <{tlmm_ph} 0x64 0x00>;"
assert old_b in txt, "bridge pinctrl-0 anchor not found"
txt = txt.replace(old_b, new_b, 1)

# 2. Venus 460 MHz turbo OPP + 410 MHz -> nom_plus + drop 133.33 MHz
venus_pat = re.compile(r'(\t\tvideo-codec@5a00000 \{.*?\t\t\topp-table \{)(.*?)(\n\t\t\t\};)', re.S)
vm = venus_pat.search(txt)
assert vm, "video-codec@5a00000/opp-table not found"
vbody = vm.group(2)
vbody = re.sub(r'\n\t\t\t\topp-133333333 \{[^}]*\};\n', '\n', vbody, count=1)
opp410_pat = re.compile(r'(\t\t\t\topp-410000000 \{\n\t\t\t\t\topp-hz = <0x00 0x18701a80>;\n\t\t\t\t\trequired-opps = <(0x[0-9a-fA-F]+)>;\n\t\t\t\t\};)', re.S)
om = opp410_pat.search(vbody)
assert om, "venus opp-410000000 not found"
turbo_ph = om.group(2)
opp410_and_460 = (
    f"\t\t\t\topp-410000000 {{\n"
    f"\t\t\t\t\topp-hz = <0x00 0x18701a80>;\n"
    f"\t\t\t\t\trequired-opps = <{nom_plus_ph}>;\n"
    f"\t\t\t\t}};\n\n"
    f"\t\t\t\topp-460000000 {{\n"
    f"\t\t\t\t\topp-hz = <0x00 0x1b6b0b00>;\n"
    f"\t\t\t\t\trequired-opps = <{turbo_ph}>;\n"
    f"\t\t\t\t}};"
)
vbody = vbody[:om.start()] + opp410_and_460 + vbody[om.end():]
txt = txt[:vm.start()] + vm.group(1) + vbody + vm.group(3) + txt[vm.end():]

# 3. TSENS0 uplow GIC_SPI 275 (0x113) + critical GIC_SPI 190 (0xbe)
tsens_pat = re.compile(r'(\t\tthermal-sensor@4411000 \{.*?)(interrupts = <0x00 0xbe 0x04>;\n\t\t\tinterrupt-names = "critical";)', re.S)
tm = tsens_pat.search(txt)
assert tm, "thermal-sensor@4411000 critical-only IRQ anchor not found"
tsens_new = 'interrupts = <0x00 0x113 0x04 0x00 0xbe 0x04>;\n\t\t\tinterrupt-names = "uplow", "critical";'
txt = txt[:tm.start(2)] + tsens_new + txt[tm.end(2):]

open(path, "w", encoding="utf-8", newline="\n").write(txt)
print(f"Merged p3 DT upgrades (wl818s hpd phandle={new_ph_hex}, venus nom_plus={nom_plus_ph}/turbo={turbo_ph}, tsens0 uplow=0x113)")
PY

mkdir -p "$(dirname "$OUT_DTB")"
dtc -q -I dts -O dtb -o "$WORK/out.dtb" "$WORK/out.dts"
dtc -q -I dtb -O dts -o "$WORK/roundtrip.dts" "$WORK/out.dtb"

# Strict invariant check: C51 caches, C52 bwmon, and 950 MHz gpu@5900000 MUST be byte-identical!
python3 - "$WORK/in.dts" "$WORK/roundtrip.dts" <<'PY'
import re, sys
a = open(sys.argv[1]).read()
b = open(sys.argv[2]).read()
for pat, name in [
    (r'\t\tgpu@5900000 \{.*?\n\t\t\};', 'gpu@5900000 (950 MHz stock OPPs)'),
    (r'\t\tpmu@1b8e200 \{.*?\n\t\t\};', 'pmu@1b8e200 (C52 bwmon OPPs)'),
    (r'\t\tcpu@0 \{.*?\n\t\t\};', 'cpu@0 (C51 A53 cache geometry)'),
    (r'\t\tcpu@100 \{.*?\n\t\t\};', 'cpu@100 (C51 A73 cache geometry)'),
]:
    m1 = re.search(pat, a, re.S)
    m2 = re.search(pat, b, re.S)
    assert m1 and m2 and m1.group(0) == m2.group(0), f"INVARIANT FAILED: {name} changed!"
print("Strict invariant check PASS: C51 caches, C52 bwmon, and 950 MHz GPU OPPs 100% preserved.")
PY

cp -f "$WORK/out.dtb" "$OUT_DTB"
sha256sum "$IN_DTB" "$OUT_DTB"
