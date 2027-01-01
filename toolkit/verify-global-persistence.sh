#!/usr/bin/env bash
# verify-global-persistence.sh: Read-only cold-boot persistence & OS-wide propagation
# verifier for DuoLinux on SM6125 (Retroid Pocket Duo Lite, Linux 7.3.9 / 7.3.8 / 7.2.11-nf-va48).
#
# Checks 47+ GPU, CPU, Novel Wave 1 & Wave 2, cgroup/IRQ isolation, environment
# propagation, translator/emulator, and clean-idle invariants live on the device.
#
# Usage:
#   toolkit/verify-global-persistence.sh [--host root@10.55.0.1] [--key ~/.ssh/duo_key]
#   toolkit/verify-global-persistence.sh --local
set -uo pipefail

MODE="ssh"
TARGET_HOST="${DUO_ROOT_HOST:-root@10.55.0.1}"
SSH_KEY="${DUO_KEY:-}"

usage() {
    cat <<'EOF'
Usage: verify-global-persistence.sh [options]

Options:
  --local            Run checks directly on the local device (requires root for /proc/<pid>/environ)
  --host USER@HOST   SSH destination (default: root@10.55.0.1 or $DUO_ROOT_HOST)
  --key PATH         SSH private key (default: ~/.ssh/duo_key or ~/.ssh/duo_ssh_key)
  -h, --help         Show this help message
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --local) MODE="local"; shift ;;
        --host)  TARGET_HOST="${2:?--host requires an argument}"; shift 2 ;;
        --key)   SSH_KEY="${2:?--key requires an argument}"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "ERROR: Unknown argument: $1" >&2; usage >&2; exit 2 ;;
    esac
done

REMOTE_SCRIPT=$(cat <<'EOF'
#!/usr/bin/env bash
set -uo pipefail

PASS=0
FAIL=0

ok() {
    printf '[PASS] %s\n' "$1"
    PASS=$((PASS + 1))
}

fail() {
    printf '[FAIL] %s\n' "$1"
    FAIL=$((FAIL + 1))
}

read_val() {
    if [ -r "$1" ]; then
        tr -d '\0' < "$1" 2>/dev/null | tr '\n' ' ' | sed 's/[[:space:]]*$//'
    else
        echo "MISSING"
    fi
}

check_eq() {
    local label="$1" path="$2" expected="$3"
    local actual
    actual="$(read_val "$path")"
    if [ "$actual" = "$expected" ]; then
        ok "$label ($actual)"
    else
        fail "$label (expected=$expected actual=$actual path=$path)"
    fi
}

check_contains() {
    local label="$1" path="$2" needle="$3"
    local actual
    actual="$(read_val "$path")"
    if printf '%s' "$actual" | grep -qF -- "$needle"; then
        ok "$label ($needle)"
    else
        fail "$label (expected to contain '$needle', actual='$actual' path=$path)"
    fi
}

echo "=== DuoLinux Global Persistence & Propagation Audit ($(hostname), $(uname -r), up $(awk '{printf "%.0fs", $1}' /proc/uptime)) ==="

# ---------------------------------------------------------------------------
# A. Kernel, Preemption, EEVDF Scheduler, cpufreq & cpuidle
# ---------------------------------------------------------------------------
KREL="$(uname -r)"
TAINT="$(read_val /proc/sys/kernel/tainted)"
if [[ "$KREL" == 7.3.11-nf-va48* || "$KREL" == 7.3.9-nf-va48* || "$KREL" == 7.3.8-nf-va48* || "$KREL" == 7.2.11-nf-va48* ]] && [ "$TAINT" = "0" ]; then
    ok "A01 Kernel $KREL & tainted=0"
else
    fail "A01 Kernel/taint mismatch (kernel=$KREL tainted=$TAINT)"
fi

check_contains "A02 PREEMPT_LAZY active" /sys/kernel/debug/sched/preempt "(lazy)"
check_eq       "A03 EEVDF base_slice_ns" /sys/kernel/debug/sched/base_slice_ns "3000000"
check_eq       "A04 EEVDF migration_cost_ns" /sys/kernel/debug/sched/migration_cost_ns "1000000"
check_contains "A05 EEVDF NO_PLACE_LAG (N3-2)" /sys/kernel/debug/sched/features "NO_PLACE_LAG"
check_eq       "A06 cpuidle governor=teo (C3-1)" /sys/devices/system/cpu/cpuidle/current_governor "teo"

P0_GOV="$(read_val /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)"
P0_RL="$(read_val /sys/devices/system/cpu/cpufreq/policy0/schedutil/rate_limit_us)"
if [ "$P0_GOV" = "schedutil" ] && [ "$P0_RL" = "500" ]; then
    ok "A07 policy0 (A53) schedutil rate_limit_us=500"
else
    fail "A07 policy0 (A53) mismatch (gov=$P0_GOV rate_limit_us=$P0_RL)"
fi

P4_GOV="$(read_val /sys/devices/system/cpu/cpufreq/policy4/scaling_governor)"
P4_RL="$(read_val /sys/devices/system/cpu/cpufreq/policy4/schedutil/rate_limit_us)"
if [ "$P4_GOV" = "schedutil" ] && [ "$P4_RL" = "500" ]; then
    ok "A08 policy4 (A73) schedutil rate_limit_us=500"
else
    fail "A08 policy4 (A73) mismatch (gov=$P4_GOV rate_limit_us=$P4_RL)"
fi

S1_DIS="$(for c in 0 1 2 3 4 5 6 7; do cat "/sys/devices/system/cpu/cpu${c}/cpuidle/state1/disable" 2>/dev/null || echo "?"; done | tr '\n' ' ' | sed 's/ $//')"
if [ "$S1_DIS" = "0 0 0 0 0 0 0 0" ]; then
    ok "A09 cpuidle state1/disable clean idle ($S1_DIS)"
else
    fail "A09 cpuidle state1/disable stuck ($S1_DIS)"
fi

# ---------------------------------------------------------------------------
# B. Memory Management (mTHP Ladder, Shmem THP, MGLRU, Zram, Sysctl, eMMC)
# ---------------------------------------------------------------------------
THP_EN="$(read_val /sys/kernel/mm/transparent_hugepage/enabled)"
THP_DF="$(read_val /sys/kernel/mm/transparent_hugepage/defrag)"
if printf '%s' "$THP_EN" | grep -qF '[madvise]' && printf '%s' "$THP_DF" | grep -qF '[defer+madvise]'; then
    ok "B01 THP enabled=[madvise] defrag=[defer+madvise]"
else
    fail "B01 THP mismatch (enabled='$THP_EN' defrag='$THP_DF')"
fi

check_contains "B02 shmem_enabled=[within_size] (N1-3)" /sys/kernel/mm/transparent_hugepage/shmem_enabled "[within_size]"

H2M="$(read_val /sys/kernel/mm/transparent_hugepage/hugepages-2048kB/enabled)"
H512="$(read_val /sys/kernel/mm/transparent_hugepage/hugepages-512kB/enabled)"
H64="$(read_val /sys/kernel/mm/transparent_hugepage/hugepages-64kB/enabled)"
H16="$(read_val /sys/kernel/mm/transparent_hugepage/hugepages-16kB/enabled)"
if printf '%s' "$H2M" | grep -qF '[always]' && \
   printf '%s' "$H512" | grep -qF '[always]' && \
   printf '%s' "$H64" | grep -qF '[always]' && \
   printf '%s' "$H16" | grep -qF '[madvise]'; then
    ok "B03 Hybrid mTHP ladder 2048kB/512kB/64kB=[always] 16kB=[madvise] (N1-1)"
else
    fail "B03 mTHP ladder mismatch (2048=$H2M | 512=$H512 | 64=$H64 | 16=$H16)"
fi

KH_S="$(read_val /sys/kernel/mm/transparent_hugepage/khugepaged/scan_sleep_millisecs)"
KH_A="$(read_val /sys/kernel/mm/transparent_hugepage/khugepaged/alloc_sleep_millisecs)"
if [ "$KH_S" = "60000" ] && [ "$KH_A" = "60000" ]; then
    ok "B04 khugepaged scan/alloc sleep=60000ms"
else
    fail "B04 khugepaged sleep mismatch (scan=$KH_S alloc=$KH_A)"
fi

LRU_EN="$(read_val /sys/kernel/mm/lru_gen/enabled)"
LRU_TTL="$(read_val /sys/kernel/mm/lru_gen/min_ttl_ms)"
if [ "$LRU_EN" = "0x0001" ] && [ "$LRU_TTL" = "1000" ]; then
    ok "B05 MGLRU enabled=0x0001 min_ttl_ms=1000"
else
    fail "B05 MGLRU mismatch (enabled=$LRU_EN min_ttl_ms=$LRU_TTL)"
fi

ZCOMP="$(read_val /sys/block/zram0/comp_algorithm)"
ZRECOMP="$(read_val /sys/block/zram0/recomp_algorithm)"
ZSWAP="$(awk '$1 == "/dev/zram0" { print $5 }' /proc/swaps 2>/dev/null || true)"
if printf '%s' "$ZCOMP" | grep -qF '[lz4]' && printf '%s' "$ZRECOMP" | grep -qF '[zstd]' && [ "$ZSWAP" = "100" ]; then
    ok "B06 zram0 swap prio=100 comp=[lz4] recomp=[zstd]"
else
    fail "B06 zram0 mismatch (comp='$ZCOMP' recomp='$ZRECOMP' swap_prio='$ZSWAP')"
fi

if systemctl is-enabled --quiet duo-zram-recomp.timer && systemctl is-active --quiet duo-zram-recomp.timer; then
    ok "B07 duo-zram-recomp.timer enabled & active"
else
    fail "B07 duo-zram-recomp.timer not enabled/active"
fi

SYSCTL_ERRS="$(python3 - <<'PY'
import subprocess
expected = {
    "kernel.sched_energy_aware": "0",
    "kernel.sched_autogroup_enabled": "0",
    "vm.vfs_cache_pressure": "50",
    "vm.dirty_background_bytes": "33554432",
    "vm.dirty_bytes": "134217728",
    "vm.compaction_proactiveness": "0",
    "vm.extfrag_threshold": "750",
    "vm.max_map_count": "1048576",
    "vm.stat_interval": "15",
    "vm.min_free_kbytes": "65536",
    "vm.watermark_boost_factor": "0",
    "vm.watermark_scale_factor": "200",
    "vm.swappiness": "60",
    "vm.page-cluster": "0",
}
errs = []
for k, exp in expected.items():
    p = "/proc/sys/" + k.replace(".", "/")
    try:
        got = open(p).read().strip()
    except Exception as e:
        got = f"ERR:{e}"
    if got != exp:
        errs.append(f"{k}={got}(exp {exp})")
print("; ".join(errs))
PY
)"
if [ -z "$SYSCTL_ERRS" ]; then
    ok "B08 All 14 sched/VM/zram sysctl invariants match"
else
    fail "B08 Sysctl mismatches: $SYSCTL_ERRS"
fi

MMC_SCHED="$(read_val /sys/block/mmcblk1/queue/scheduler)"
MMC_RA="$(read_val /sys/block/mmcblk1/queue/read_ahead_kb)"
if printf '%s' "$MMC_SCHED" | grep -qF '[none]' && [ "$MMC_RA" = "256" ]; then
    ok "B09 mmcblk1 queue scheduler=[none] read_ahead_kb=256"
else
    fail "B09 mmcblk1 queue mismatch (scheduler='$MMC_SCHED' ra='$MMC_RA')"
fi

# ---------------------------------------------------------------------------
# C. IRQ Affinity, Workqueues, A53 Isolation, uclamp & TimerSlack
# ---------------------------------------------------------------------------
if systemctl is-enabled --quiet duo-irq-affinity.service && systemctl is-active --quiet duo-irq-affinity.service; then
    ok "C01 duo-irq-affinity.service enabled & active"
else
    fail "C01 duo-irq-affinity.service not enabled/active"
fi

IRQ_AUDIT="$(python3 - <<'PY'
import os
bad_spi = []
buckets = {"gpu": [], "io": [], "wifi": []}
with open("/proc/interrupts") as f:
    for line in f:
        if "GICv3" not in line:
            continue
        if any(k in line for k in ("arch_timer", "arch_mem_timer", "arm-pmu", "arm_pmu")):
            continue
        irq = line.split(":", 1)[0].strip()
        if not irq.isdigit():
            continue
        aff_p = f"/proc/irq/{irq}/smp_affinity_list"
        if not os.path.exists(aff_p):
            continue
        aff = open(aff_p).read().strip()
        has_big = False
        for part in aff.split(","):
            if "-" in part:
                if int(part.split("-")[1]) >= 4: has_big = True
            elif part.isdigit() and int(part) >= 4:
                has_big = True
        if has_big:
            bad_spi.append(f"irq{irq}={aff}")
        if "gpu-irq" in line:
            buckets["gpu"].append(aff)
        elif any(k in line for k in ("mmc0", "mmc1", "dwc3", "qcom_geni_serial_uart")):
            buckets["io"].append(aff)
        elif "WLAN_CE_" in line:
            buckets["wifi"].append(aff)

errs = []
if bad_spi:
    errs.append("A73_SPIs:" + ",".join(bad_spi[:8]))
if not buckets["gpu"] or any(a != "1" for a in buckets["gpu"]):
    errs.append(f"gpu_cpu1={buckets['gpu']}")
if not buckets["io"] or any(a != "2" for a in buckets["io"]):
    errs.append(f"io_cpu2={buckets['io']}")
if not buckets["wifi"] or any(a != "3" for a in buckets["wifi"]):
    errs.append(f"wifi_cpu3={buckets['wifi']}")
print("OK:" + f"gpu={len(buckets['gpu'])}@1,io={len(buckets['io'])}@2,wifi={len(buckets['wifi'])}@3" if not errs else "FAIL:" + "; ".join(errs))
PY
)"
if [[ "$IRQ_AUDIT" == OK:* ]]; then
    ok "C02 Peripheral GICv3 SPIs: 0 on A73 4-7, A53 spread (${IRQ_AUDIT#OK:})"
else
    fail "C02 IRQ affinity check failed (${IRQ_AUDIT#FAIL:})"
fi

WQ_MASK="$(read_val /sys/devices/virtual/workqueue/cpumask)"
WB_MASK="$(read_val /sys/bus/workqueue/devices/writeback/cpumask)"
if [ "$WQ_MASK" = "0f" ] && [ "$WB_MASK" = "0f" ]; then
    ok "C03 workqueue/cpumask=0f & writeback/cpumask=0f"
else
    fail "C03 workqueue cpumask mismatch (wq=$WQ_MASK wb=$WB_MASK)"
fi

SYS_CPUS="$(read_val /sys/fs/cgroup/system.slice/cpuset.cpus.effective)"
SYS_UMAX="$(read_val /sys/fs/cgroup/system.slice/cpu.uclamp.max)"
if [ "$SYS_CPUS" = "0-3" ] && [ "$SYS_UMAX" = "40.00" ]; then
    ok "C04 system.slice cpuset=0-3 uclamp.max=40.00"
else
    fail "C04 system.slice mismatch (cpuset=$SYS_CPUS uclamp.max=$SYS_UMAX)"
fi

USR_BASE="/sys/fs/cgroup/user.slice/user-1000.slice/user@1000.service"
BG_CPUS="$(read_val "$USR_BASE/background.slice/cpuset.cpus.effective")"
BG_UMAX="$(read_val "$USR_BASE/background.slice/cpu.uclamp.max")"
if [ "$BG_CPUS" = "0-3" ] && [ "$BG_UMAX" = "40.00" ]; then
    ok "C05 user background.slice cpuset=0-3 uclamp.max=40.00"
else
    fail "C05 user background.slice mismatch (cpuset=$BG_CPUS uclamp.max=$BG_UMAX)"
fi

SESS_UMIN="$(read_val "$USR_BASE/session.slice/cpu.uclamp.min")"
APP_UMIN="$(read_val "$USR_BASE/app.slice/cpu.uclamp.min")"
if [ "$SESS_UMIN" = "60.00" ] && [ "$APP_UMIN" = "60.00" ]; then
    ok "C06 user session.slice & app.slice uclamp.min=60.00"
else
    fail "C06 user session/app uclamp.min mismatch (session=$SESS_UMIN app=$APP_UMIN)"
fi

PID_AUDIT="$(python3 - <<'PY'
import os
bad = []
for label, cg in [
    ("system.slice", "/sys/fs/cgroup/system.slice"),
    ("background.slice", "/sys/fs/cgroup/user.slice/user-1000.slice/user@1000.service/background.slice"),
]:
    if not os.path.isdir(cg):
        bad.append(f"{label}:missing")
        continue
    for root, dirs, files in os.walk(cg):
        if "cgroup.procs" not in files:
            continue
        try:
            pids = open(os.path.join(root, "cgroup.procs")).read().split()
        except Exception:
            continue
        for pid in pids:
            try:
                st = open(f"/proc/{pid}/status").read()
                for ln in st.splitlines():
                    if ln.startswith("Cpus_allowed_list:"):
                        aff = ln.split(":", 1)[1].strip()
                        has_big = False
                        for part in aff.split(","):
                            if "-" in part:
                                if int(part.split("-")[1]) >= 4: has_big = True
                            elif part.isdigit() and int(part) >= 4:
                                has_big = True
                        if has_big:
                            comm = open(f"/proc/{pid}/comm").read().strip()
                            bad.append(f"{label}:{comm}({pid})={aff}")
            except Exception:
                pass
print("; ".join(bad[:10]))
PY
)"
if [ -z "$PID_AUDIT" ]; then
    ok "C07 Zero system.slice & user background.slice PIDs overlapping A73 4-7"
else
    fail "C07 PIDs overlapping A73 4-7: $PID_AUDIT"
fi

DROPIN_COUNT=$(find /etc/systemd/user -maxdepth 2 -name '*-duo-a53-isolate.conf' 2>/dev/null | wc -l)
TS_COUNT=$(find /etc/systemd/user -maxdepth 2 -name '20-duo-timerslack.conf' 2>/dev/null | wc -l)
if [ "$DROPIN_COUNT" -ge 21 ] && [ "$TS_COUNT" -eq 3 ]; then
    ok "C08 Systemd user drop-ins installed ($DROPIN_COUNT A53 isolation + $TS_COUNT timerslack)"
else
    fail "C08 Systemd user drop-in count mismatch (a53=$DROPIN_COUNT timerslack=$TS_COUNT)"
fi

KWIN_PID="$(pgrep -x kwin_wayland | head -n 1 || true)"
PLASMA_PID="$(pgrep -x plasmashell | head -n 1 || true)"
PW_PID="$(pgrep -x pipewire | head -n 1 || true)"
PWP_PID="$(pgrep -x pipewire-pulse | head -n 1 || true)"

KWIN_AFF="$(awk '/^Cpus_allowed_list:/ {print $2}' "/proc/${KWIN_PID:-0}/status" 2>/dev/null || echo MISSING)"
PLASMA_AFF="$(awk '/^Cpus_allowed_list:/ {print $2}' "/proc/${PLASMA_PID:-0}/status" 2>/dev/null || echo MISSING)"
if [ "$KWIN_AFF" = "4-7" ] && [ "$PLASMA_AFF" = "0-3" ]; then
    ok "C09 Live Plasma placement: kwin_wayland=$KWIN_AFF plasmashell=$PLASMA_AFF"
else
    fail "C09 Live Plasma placement mismatch (kwin=$KWIN_AFF plasmashell=$PLASMA_AFF)"
fi

KWIN_TS="$(read_val "/proc/${KWIN_PID:-0}/timerslack_ns")"
PW_TS="$(read_val "/proc/${PW_PID:-0}/timerslack_ns")"
PWP_TS="$(read_val "/proc/${PWP_PID:-0}/timerslack_ns")"
if [ -n "$KWIN_PID" ] && [ -n "$PW_PID" ] && [ -n "$PWP_PID" ] && \
   [ "$KWIN_TS" -le 1000 ] 2>/dev/null && [ "$PW_TS" -le 1000 ] 2>/dev/null && [ "$PWP_TS" -le 1000 ] 2>/dev/null; then
    ok "C10 TimerSlackNSec<=1us live (kwin=${KWIN_TS}ns pw=${PW_TS}ns pw-pulse=${PWP_TS}ns)"
else
    fail "C10 TimerSlackNSec mismatch (kwin=$KWIN_TS pw=$PW_TS pw-pulse=$PWP_TS)"
fi

if grep -q '^Hidden=true$' /etc/xdg/autostart/kaccess.desktop 2>/dev/null && \
   grep -q '^Hidden=true$' /home/duo/.config/autostart/kaccess.desktop 2>/dev/null && \
   ! pgrep -x kaccess >/dev/null 2>&1; then
    ok "C11 kaccess gated (Hidden=true) and not running"
else
    fail "C11 kaccess gate broken or process running"
fi

# ---------------------------------------------------------------------------
# D. GPU, Mesa /opt/mesa-a610, Vulkan, drirc, mpv & NightLight Guard
# ---------------------------------------------------------------------------
GPU_POLL="$(read_val /sys/class/devfreq/5900000.gpu/polling_interval)"
GPU_GOV="$(read_val /sys/class/devfreq/5900000.gpu/governor)"
GPU_PM="$(read_val /sys/devices/platform/soc@0/5900000.gpu/power/control)"
if [ "$GPU_POLL" = "10" ] && [ "$GPU_GOV" = "simple_ondemand" ] && [ "$GPU_PM" = "auto" ]; then
    ok "D01 Adreno 610 devfreq poll=10ms gov=simple_ondemand idle pm=auto"
else
    fail "D01 Adreno 610 devfreq mismatch (poll=$GPU_POLL gov=$GPU_GOV pm=$GPU_PM)"
fi

if grep -qF '/opt/mesa-a610/lib/aarch64-linux-gnu' /etc/ld.so.conf.d/00-mesa-a610.conf 2>/dev/null && \
   grep -qF '/opt/mesa-a610/lib/aarch64-linux-gnu/libvulkan_freedreno.so' /usr/share/vulkan/icd.d/10_freedreno_a610.json 2>/dev/null && \
   [ -r /opt/mesa-a610/lib/aarch64-linux-gnu/libvulkan_freedreno.so ]; then
    ok "D02 /opt/mesa-a610 ld.so.conf + Turnip Vulkan ICD intact"
else
    fail "D02 /opt/mesa-a610 ld.so.conf or Turnip ICD missing"
fi

if grep -q 'tu_autotune_algorithm.*bandwidth' /etc/drirc 2>/dev/null && \
   grep -q 'mesa_glthread_app_profile.*0' /etc/drirc 2>/dev/null; then
    ok "D03 /etc/drirc Turnip bandwidth autotune + compositor glthread off"
else
    fail "D03 /etc/drirc missing expected Mesa 26.3 options"
fi

if grep -q '^gpu-context=waylandvk$' /etc/mpv/mpv.conf 2>/dev/null && \
   grep -qE '^hwdec=v4l2m2m(,v4l2m2m-copy|-copy)?$' /etc/mpv/mpv.conf 2>/dev/null && \
   grep -q '^\[duo-highfps-1080p60\]$' /etc/mpv/mpv.conf 2>/dev/null; then
    ok "D04 /etc/mpv/mpv.conf Turnip Wayland + Venus DRM PRIME + 1080p60 profile"
else
    fail "D04 /etc/mpv/mpv.conf missing expected settings"
fi

if grep -q '^duo-fullscreen-nightlightEnabled=true$' /home/duo/.config/kwinrc 2>/dev/null && \
   [ -r /usr/share/kwin/scripts/duo-fullscreen-nightlight/contents/code/main.js ] && \
   [ -r /usr/share/dbus-1/services/org.duolinux.NightLightGuard.service ] && \
   [ -x /usr/local/bin/duo-fullscreen-nightlightd ]; then
    ok "D05 Global Fullscreen NightLight Guard installed & enabled in kwinrc"
else
    fail "D05 Global Fullscreen NightLight Guard incomplete"
fi

# ---------------------------------------------------------------------------
# E. Global Environment Propagation (systemd --user, login shell, Plasma)
# ---------------------------------------------------------------------------
ENV_CHECK="$(python3 - <<'PY'
import os, subprocess

expected = {
    "TU_DEBUG": "noconform",
    "MESA_SHADER_CACHE_MAX_SIZE": "2G",
    "MESA_DISK_CACHE_SINGLE_FILE": "1",
    "MESA_VK_ENABLE_SUBMIT_THREAD": "false",
    "MALLOC_ARENA_MAX": "2",
    "GLIBC_TUNABLES": (
        "glibc.malloc.arena_max=4:glibc.malloc.tcache_count=64:"
        "glibc.malloc.mmap_threshold=524288:glibc.malloc.trim_threshold=1048576:"
        "glibc.malloc.top_pad=262144:glibc.malloc.hugetlb=1:"
        "glibc.pthread.stack_cache_size=8388608"
    ),
    "FEX_VECTORTSOENABLED": "0",
    "FEX_MEMCPYSETTSOENABLED": "0",
    "FEX_MULTIBLOCK": "1",
    "FEX_MAXINST": "500",
    "FEX_DYNAMICL1CACHE": "0",
    "FEX_SMCCHECKS": "mtrack",
    "FEX_VOLATILEMETADATA": "1",
    "FEX_SILENTLOG": "1",
    "FEX_DISABLETELEMETRY": "1",
}

def parse_kv(lines):
    d = {}
    for ln in lines:
        if "=" in ln:
            k, v = ln.split("=", 1)
            d[k] = v
    return d

def verify(name, d):
    errs = []
    for k, v in expected.items():
        if d.get(k) != v:
            errs.append(f"{k}={d.get(k)!r}")
    if "FEX_TSOENABLED" in d:
        errs.append("FORBIDDEN FEX_TSOENABLED present")
    return f"{name}:OK" if not errs else f"{name}:FAIL({','.join(errs)})"

# 1. systemd --user
out1 = subprocess.check_output(
    ["sudo", "-u", "duo", "env", "XDG_RUNTIME_DIR=/run/user/1000",
     "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus",
     "systemctl", "--user", "show-environment"],
    text=True, stderr=subprocess.DEVNULL
).splitlines()
print(verify("SYSTEMD_USER", parse_kv(out1)))

# 2. fresh login shell
out2 = subprocess.check_output(
    ["sudo", "-u", "duo", "env", "-i", "PATH=/usr/local/bin:/usr/bin:/bin",
     "HOME=/home/duo", "bash", "-lc", "env"],
    text=True, stderr=subprocess.DEVNULL
).splitlines()
print(verify("LOGIN_SHELL", parse_kv(out2)))

# 3. live kwin_wayland & plasmashell
for proc in ("kwin_wayland", "plasmashell"):
    try:
        pid = subprocess.check_output(["pgrep", "-x", proc], text=True).splitlines()[0].strip()
        raw = open(f"/proc/{pid}/environ", "rb").read().decode("utf-8", "replace").split("\0")
        print(verify(f"PROC_{proc}", parse_kv(raw)))
    except Exception as e:
        print(f"PROC_{proc}:FAIL({e})")
PY
)"

for tag in SYSTEMD_USER LOGIN_SHELL PROC_kwin_wayland PROC_plasmashell; do
    line="$(printf '%s\n' "$ENV_CHECK" | grep "^${tag}:" | head -n 1 || echo "${tag}:FAIL(missing)")"
    if [ "$line" = "${tag}:OK" ]; then
        ok "E_${tag}: all 15 global GPU/GLIBC/FEX vars propagated (0 clobbers)"
    else
        fail "E_${tag}: $line"
    fi
done

KWIN_SEC="$(awk '/^Seccomp:/ {print $2}' "/proc/${KWIN_PID:-0}/status" 2>/dev/null || echo MISSING)"
PLASMA_SEC="$(awk '/^Seccomp:/ {print $2}' "/proc/${PLASMA_PID:-0}/status" 2>/dev/null || echo MISSING)"
if [ "$KWIN_SEC" = "0" ] && [ "$PLASMA_SEC" = "0" ]; then
    ok "E05 Plasma compositor & shell Seccomp=0 (zero syscall filter tax)"
else
    fail "E05 Plasma Seccomp unexpected (kwin=$KWIN_SEC plasmashell=$PLASMA_SEC)"
fi

# ---------------------------------------------------------------------------
# F. Translation, Shims, Emulators & Gamemode Stack
# ---------------------------------------------------------------------------
FEX_CHK="$(python3 - <<'PY'
import json, os
errs = []
p = "/etc/fex-emu/Config.json"
link = "/usr/local/share/fex-emu/Config.json"
if not (os.path.islink(link) and os.path.realpath(link) == os.path.realpath(p)):
    errs.append(f"symlink {link} broken")
try:
    cfg = json.load(open(p)).get("Config", {})
    exp = {
        "VectorTSOEnabled": "0", "MemcpySetTSOEnabled": "0", "Multiblock": "1",
        "MaxInst": "500", "DynamicL1Cache": "0", "SMCChecks": "mtrack",
        "VolatileMetadata": "1", "SilentLog": "1", "DisableTelemetry": "1",
    }
    for k, v in exp.items():
        if cfg.get(k) != v:
            errs.append(f"{k}={cfg.get(k)!r}")
    if "TSOEnabled" in cfg:
        errs.append("TSOEnabled must not be set")
except Exception as e:
    errs.append(str(e))
print("; ".join(errs))
PY
)"
if [ -z "$FEX_CHK" ]; then
    ok "F01 /etc/fex-emu/Config.json + /usr/local/share/fex-emu symlink valid"
else
    fail "F01 FEX Config.json check failed: $FEX_CHK"
fi

B64_CHK="$(python3 - <<'PY'
errs = []
lines = open("/etc/box64.box64rc").read().splitlines()
try:
    si = lines.index("[*]")
    ui = lines.index("[*setup*]")
    if si >= ui:
        errs.append("[*] after [*setup*]")
    kv = {}
    for ln in lines[si+1:]:
        s = ln.strip()
        if s.startswith("["): break
        if "=" in s and not s.startswith("#"):
            k, v = s.split("=", 1)
            kv[k.strip()] = v.split("#", 1)[0].strip()
    exp = {
        "BOX64_DYNAREC_BIGBLOCK": "2", "BOX64_DYNAREC_STRONGMEM": "0",
        "BOX64_DYNAREC_WEAKBARRIER": "2", "BOX64_DYNAREC_FASTNAN": "1",
        "BOX64_DYNAREC_FASTROUND": "1", "BOX64_DYNAREC_SAFEFLAGS": "0",
        "BOX64_DYNAREC_NATIVEFLAGS": "1", "BOX64_DYNAREC_DF": "0",
        "BOX64_DYNAREC_FORWARD": "512", "BOX64_DYNAREC_WAIT": "1",
        "BOX64_DYNAREC_ALIGNED_ATOMICS": "0", "BOX64_NOBANNER": "1",
    }
    for k, v in exp.items():
        if kv.get(k) != v:
            errs.append(f"{k}={kv.get(k)!r}")
    if kv.get("BOX64_DYNAREC_CALLRET") in ("1", "2"):
        errs.append("CALLRET forbidden in [*]")
except Exception as e:
    errs.append(str(e))
print("; ".join(errs))
PY
)"
if [ -z "$B64_CHK" ]; then
    ok "F02 /etc/box64.box64rc [*] tuned (DF=0, NOBANNER=1, BIGBLOCK=2, no CALLRET)"
else
    fail "F02 /etc/box64.box64rc failed: $B64_CHK"
fi

if [ -r /usr/local/lib/libduo_winetopo.so ] && [ -r /usr/local/lib/libduo_fastsync.so ] && [ ! -e /etc/ld.so.preload ]; then
    ok "F03 libduo_winetopo.so & libduo_fastsync.so installed; /etc/ld.so.preload absent"
else
    fail "F03 Micro-shims missing or /etc/ld.so.preload unexpectedly present"
fi

if [ -x /usr/local/bin/duo-ddr-boost ] && [ -x /usr/local/bin/duo-gamemode ] && \
   [ -x /usr/local/sbin/duo-gamemode-ctl ] && \
   grep -q 'set_a73_deep_idle_disable' /usr/local/sbin/duo-gamemode-ctl && \
   grep -q 'GPU_PM_CTRL' /usr/local/sbin/duo-gamemode-ctl; then
    ok "F04 duo-ddr-boost, duo-gamemode & /usr/local/sbin/duo-gamemode-ctl (N2-1+N3-1) installed"
else
    fail "F04 duo-ddr-boost / duo-gamemode / duo-gamemode-ctl missing or stale"
fi

if [ -x /usr/local/bin/duosteam-run ] && \
   grep -q 'libduo_winetopo.so' /usr/local/bin/duosteam-run && \
   grep -q 'DUOSTEAM_CPU_TOPOLOGY' /usr/local/bin/duosteam-run; then
    ok "F05 duosteam-run synced with N6-2 libduo_winetopo.so 4-core topology"
else
    fail "F05 duosteam-run missing or lacks N6-2 libduo_winetopo.so"
fi

if [ -x /usr/local/bin/PPSSPPSDL ] && \
   grep -q 'DUO_PPSSPP_JEMALLOC' /usr/local/bin/PPSSPPSDL && \
   grep -q 'uclampset -m 640' /usr/local/bin/PPSSPPSDL; then
    ok "F06 PPSSPPSDL synced with N5-2 scoped libjemalloc + uclamp=640"
else
    fail "F06 PPSSPPSDL missing or stale"
fi

EMU_MISSING=""
for bin in /usr/local/bin/dolphin-duo /usr/local/bin/ps2-duo /usr/local/bin/vita3k-duo /usr/local/bin/azahar; do
    if [ ! -x "$bin" ] || ! grep -q 'uclampset -m 640' "$bin"; then
        EMU_MISSING="${EMU_MISSING} $(basename "$bin")"
    fi
done
if [ -z "$EMU_MISSING" ]; then
    ok "F07 dolphin-duo, ps2-duo, vita3k-duo, azahar synced with uclamp=640"
else
    fail "F07 Emulator wrappers missing/stale:$EMU_MISSING"
fi

# ---------------------------------------------------------------------------
# G. Clean Idle, Stability & Phase 2B Boot/DTB Gates
# ---------------------------------------------------------------------------
SYS_FAIL=$(systemctl list-units --state=failed --no-legend --plain 2>/dev/null | grep -Ev '^session-[a-z0-9]+\.scope[[:space:]]' | wc -l)
USR_FAIL=$(sudo -u duo env XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus systemctl --user list-units --state=failed --no-legend --plain 2>/dev/null | wc -l)
if [ "$SYS_FAIL" -eq 0 ] && [ "$USR_FAIL" -eq 0 ]; then
    ok "G01 Zero failed systemd system ($SYS_FAIL) & user ($USR_FAIL) units"
else
    fail "G01 Failed systemd units detected (system=$SYS_FAIL user=$USR_FAIL)"
fi

DMESG_FAULTS=$(dmesg | grep -iE 'smmu.*fault|context fault|gpu fault|adreno.*hang|BUG:|Oops:|Call Trace' | wc -l)
if [ "$DMESG_FAULTS" -eq 0 ]; then
    ok "G02 Zero GPU/SMMU/kernel faults in dmesg"
else
    fail "G02 Kernel/GPU/SMMU faults found in dmesg (count=$DMESG_FAULTS)"
fi

FAN_PROF="$(read_val /etc/duo/fan-profile)"
GM_REF="$(cat /run/duo-gamemode/refcount 2>/dev/null || echo 0)"
STRAY="$(pgrep -af 'wine|wineserver|FEX|box64|PPSSPP|dolphin-emu|armsx2|Play$|Vita3K|azahar|duobench' 2>/dev/null | grep -vE 'pgrep|verify-global-persistence' || true)"
if [ "$FAN_PROF" = "balanced" ] && [ "$GM_REF" = "0" ] && [ -z "$STRAY" ]; then
    ok "G03 Clean idle: fan-profile=balanced, refcount=0, 0 stray processes"
else
    fail "G03 Idle check failed (fan=$FAN_PROF refcount=$GM_REF stray='$STRAY')"
fi

# Phase 2B Boot/DTB Gates (C50..C52)
CMDLINE_VAL="$(read_val /proc/cmdline)"
SPECTRE_V2="$(read_val /sys/devices/system/cpu/vulnerabilities/spectre_v2)"
SPECTRE_V4="$(read_val /sys/devices/system/cpu/vulnerabilities/spec_store_bypass)"
if printf '%s\n' "$CMDLINE_VAL" | grep -Eq '(^|[[:space:]])nospectre_v2([[:space:]]|$)' && \
   printf '%s\n' "$CMDLINE_VAL" | grep -Eq '(^|[[:space:]])ssbd=force-off([[:space:]]|$)' && \
   printf '%s\n' "$SPECTRE_V2" | grep -qi 'Vulnerable' && \
   printf '%s\n' "$SPECTRE_V4" | grep -qi 'Vulnerable'; then
    ok "C50 C4-1 nospectre_v2 + ssbd=force-off active (spectre_v2=$SPECTRE_V2, v4=$SPECTRE_V4)"
else
    fail "C50 C4-1 EL3 SMC bypass not active (spectre_v2='$SPECTRE_V2' v4='$SPECTRE_V4')"
fi

C0_L1D="$(read_val /sys/devices/system/cpu/cpu0/cache/index0/size)"
C0_L1I="$(read_val /sys/devices/system/cpu/cpu0/cache/index1/size)"
C0_L2="$(read_val /sys/devices/system/cpu/cpu0/cache/index2/size)"
C4_L1D="$(read_val /sys/devices/system/cpu/cpu4/cache/index0/size)"
C4_L1I="$(read_val /sys/devices/system/cpu/cpu4/cache/index1/size)"
C4_L2="$(read_val /sys/devices/system/cpu/cpu4/cache/index2/size)"
if [ "$C0_L1D" = "32K" ] && [ "$C0_L1I" = "32K" ] && [ "$C0_L2" = "512K" ] && \
   [ "$C4_L1D" = "64K" ] && [ "$C4_L1I" = "64K" ] && [ "$C4_L2" = "1024K" ]; then
    ok "C51 C1-5 Kryo-260 DT cache geometry active (cpu0=32K/32K/512K, cpu4=64K/64K/1024K)"
else
    fail "C51 C1-5 DT cache geometry mismatch (cpu0=${C0_L1D}/${C0_L1I}/${C0_L2} cpu4=${C4_L1D}/${C4_L1I}/${C4_L2})"
fi

BWMON_CHK="$(python3 - <<'PY'
import glob, os, struct

base = "/sys/firmware/devicetree/base/soc@0/pmu@1b8e200/opp-table"
if not os.path.isdir(base):
    print("FAIL:opp-table missing")
    raise SystemExit(0)

opps = []
for d in sorted(glob.glob(os.path.join(base, "opp-*"))):
    pf = os.path.join(d, "opp-peak-kBps")
    af = os.path.join(d, "opp-avg-kBps")
    if not os.path.isfile(pf):
        continue
    peak = struct.unpack(">I", open(pf, "rb").read()[:4])[0]
    avg = struct.unpack(">I", open(af, "rb").read()[:4])[0] if os.path.isfile(af) else 0
    opps.append((os.path.basename(d), peak, avg))

if not opps:
    print("FAIL:no OPPs parsed")
else:
    opps.sort(key=lambda x: x[1])
    min_peak = opps[0][1]
    max_peak = opps[-1][1]
    max_avg = max(x[2] for x in opps)
    if min_peak <= 320000 and 7216000 <= max_peak <= 7219200 and max_avg >= 12000000:
        print(f"OK:n={len(opps)},idle_peak={min_peak},max_peak={max_peak},max_avg={max_avg}")
    else:
        print(f"FAIL:min_peak={min_peak},max_peak={max_peak},max_avg={max_avg}")
PY
)"
if [[ "$BWMON_CHK" == OK:* ]]; then
    ok "C52 C2-5 1b8e200.pmu tuned bwmon OPP table active (${BWMON_CHK#OK:})"
else
    fail "C52 C2-5 1b8e200.pmu OPP table mismatch (${BWMON_CHK#FAIL:})"
fi

echo "=== PERSISTENCE SUMMARY: PASS=$PASS FAIL=$FAIL ==="
[ "$FAIL" -eq 0 ]
EOF
)

if [ "$MODE" = "local" ]; then
    printf '%s\n' "$REMOTE_SCRIPT" | bash -s
    exit $?
fi

if [ -z "$SSH_KEY" ]; then
    if [ -f "$HOME/.ssh/duo_key" ]; then
        SSH_KEY="$HOME/.ssh/duo_key"
    elif [ -f "$HOME/.ssh/duo_ssh_key" ]; then
        SSH_KEY="$HOME/.ssh/duo_ssh_key"
    fi
fi

SSH_OPTS=(-o ConnectTimeout=5 -o BatchMode=yes)
if [ -n "$SSH_KEY" ]; then
    [ -f "$SSH_KEY" ] || { echo "ERROR: SSH key not found: $SSH_KEY" >&2; exit 1; }
    SSH_OPTS+=(-i "$SSH_KEY")
fi

B64=$(printf '%s\n' "$REMOTE_SCRIPT" | base64 -w0)
ssh "${SSH_OPTS[@]}" "$TARGET_HOST" "echo '$B64' | base64 -d | bash -s"
