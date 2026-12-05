#!/usr/bin/env bash
# toolkit/bench/cpu-full-suite.sh
#
# Repeatable, end-to-end 6-stage CPU architecture benchmark suite for
# Retroid Pocket Duo Lite (SM6125: 4x Cortex-A73 4-7, 4x Cortex-A53 0-3).
#
# Measures all 6 CPU optimization layers with before/after thermal & clock
# telemetry, back-to-back iteration noise floors, and guaranteed clean idle
# restore (fan-profile=balanced, refcount=0, 0 stray procs):
#   Stage 1: Cache Hierarchy (16KB..64MB ptr-chase), TLB & Core IPC (ALU/NEON/CRC32/SGEMM)
#   Stage 2: Memory Bandwidth (STREAM 64MB 1T/4T), Page Faults (64MB) & Zram/LZ4/Zstd
#   Stage 3: Scheduler (EEVDF), DVFS (schedutil ramp), cpuidle (2ms/5ms wakeup) & Preemption
#   Stage 4: Syscall (getpid), vDSO (clock_gettime) & Futex Sync
#   Stage 5: Userspace Allocator (4T malloc/free churn), glibc SIMD IFUNC & Python/SQLite
#   Stage 6: Translation & Real-World Gaming CPU (FEX-2612, Box64 0.4.5, 3DMark Ice Storm)
#
# Usage:
#   bash toolkit/bench/cpu-full-suite.sh [options]
#     --host USER@IP            SSH target (default: root@10.55.0.1)
#     --key PATH                SSH private key (auto-detected if omitted)
#     --out PATH                Output JSON file (default: docs/benchmarks/cpu_pre_baseline.json)
#     --label TAG               Metadata label (default: pre_baseline)
#     --iterations N            Back-to-back microbench+translation iterations (default: 2)
#     --3dmark-profiles LIST    Comma list of profiles: balanced,max | balanced | max | none
#                               (default: balanced,max)
#     --cooldown-temp C         Target max A73 temp (C) before heavy stages / 3DMark (default: 58)
#     --skip-3dmark             Alias for --3dmark-profiles none
#     --keep-tmp                Keep /tmp/duo-cpu-suite on device for inspection
#     -h, --help                Show this help
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
MICROBENCH_SRC="$SCRIPT_DIR/cpu_microbench.c"

HOST="${DUO_HOST:-root@10.55.0.1}"
SSH_KEY="${DUO_KEY:-}"
OUT_JSON="$REPO_ROOT/docs/benchmarks/cpu_pre_baseline.json"
LABEL="pre_baseline"
ITERATIONS=2
THREEDMARK_PROFILES="balanced,max"
COOLDOWN_TEMP=58
KEEP_TMP=0

while [ $# -gt 0 ]; do
    case "$1" in
        --host) HOST="$2"; shift 2 ;;
        --key) SSH_KEY="$2"; shift 2 ;;
        --out) OUT_JSON="$2"; shift 2 ;;
        --label) LABEL="$2"; shift 2 ;;
        --iterations) ITERATIONS="$2"; shift 2 ;;
        --3dmark-profiles) THREEDMARK_PROFILES="$2"; shift 2 ;;
        --cooldown-temp) COOLDOWN_TEMP="$2"; shift 2 ;;
        --skip-3dmark) THREEDMARK_PROFILES="none"; shift ;;
        --keep-tmp) KEEP_TMP=1; shift ;;
        -h|--help) sed -n '2,28p' "$0"; exit 0 ;;
        *) echo "ERROR: unknown option: $1" >&2; exit 2 ;;
    esac
done

if [ ! -f "$MICROBENCH_SRC" ]; then
    echo "ERROR: missing $MICROBENCH_SRC" >&2
    exit 1
fi

resolve_ssh_key() {
    if [ -n "$SSH_KEY" ]; then return 0; fi
    for cand in /root/.ssh/duo_key "$HOME/.ssh/duo_key" "$HOME/.ssh/duo_ssh_key"; do
        if [ -f "$cand" ]; then
            SSH_KEY="$cand"
            return 0
        fi
    done
    echo "ERROR: SSH key not found (pass --key PATH)" >&2
    exit 1
}

resolve_ssh_key
SSH_OPTS=(-i "$SSH_KEY" -o BatchMode=yes -o ConnectTimeout=10 -o ServerAliveInterval=15)

ssh_run() {
    ssh "${SSH_OPTS[@]}" "$HOST" "$@"
}

scp_to() {
    scp "${SSH_OPTS[@]}" "$@"
}

REMOTE_DIR="/tmp/duo-cpu-suite"
LOCAL_TMP="$(mktemp -d /tmp/duo-cpu-suite-local.XXXXXX)"

cleanup_all() {
    set +e
    echo "=== Restoring 10.55.0.1 to clean idle state ===" >&2
    ssh_run "
        pkill -9 -x cpu_microbench_arm64 2>/dev/null || true
        pkill -9 -x cpu_microbench_x86_64 2>/dev/null || true
        pkill -9 -f '[d]uobench_cpu|[3]DMarkICFWorkload|[d]uosteam-3dmark-runner' 2>/dev/null || true
        su - duo -c 'WINEPREFIX=/home/duo/.local/share/duosteam/prefixes/steam_223850 wineserver -k' 2>/dev/null || true
        if [ -x /usr/local/sbin/duo-gamemode-ctl ]; then
            while [ -f /run/duo-gamemode/refcount ] && [ \"\$(cat /run/duo-gamemode/refcount 2>/dev/null || echo 0)\" -gt 0 ]; do
                /usr/local/sbin/duo-gamemode-ctl off 2>/dev/null || break
            done
        fi
        rm -f /run/duo-gamemode/profile-override /run/duo-gamemode/fan-override 2>/dev/null || true
        if [ -x /usr/local/bin/duo-power-profile ]; then
            /usr/local/bin/duo-power-profile set balanced 2>/dev/null || true
        else
            printf 'balanced\n' > /etc/duo/fan-profile 2>/dev/null || true
        fi
        if [ '$KEEP_TMP' != '1' ]; then
            rm -rf '$REMOTE_DIR' /dev/shm/duo_zstd_32m* 2>/dev/null || true
        fi
    " >/dev/null 2>&1 || true
    rm -rf "$LOCAL_TMP" 2>/dev/null || true
}
trap cleanup_all EXIT

echo "=== [0/6] Preparing cpu_microbench (ARM64 + x86_64 for Box64) ==="
X86_BIN="$LOCAL_TMP/cpu_microbench_x86_64"
ARM_FALLBACK_BIN="$LOCAL_TMP/cpu_microbench_arm64"
HAVE_X86_BIN=0

if command -v x86_64-linux-gnu-gcc >/dev/null 2>&1; then
    x86_64-linux-gnu-gcc -std=gnu11 -O3 -msse2 -Wall -Wextra -pthread \
        "$MICROBENCH_SRC" -o "$X86_BIN" -lm
    HAVE_X86_BIN=1
    echo "  Cross-compiled x86_64 Box64 microbench kernel: OK"
else
    echo "  NOTE: x86_64-linux-gnu-gcc not found locally; Stage 6 will still run duobench_cpu_elf_x64 via Box64"
fi

ssh_run "mkdir -p '$REMOTE_DIR'"
scp_to "$MICROBENCH_SRC" "$HOST:$REMOTE_DIR/cpu_microbench.c" >/dev/null
if [ "$HAVE_X86_BIN" = "1" ]; then
    scp_to "$X86_BIN" "$HOST:$REMOTE_DIR/cpu_microbench_x86_64" >/dev/null
fi

# Compile natively on device with -O3 -mcpu=cortex-a73 (fallback to cross-compile if gcc missing)
if ! ssh_run "command -v gcc >/dev/null 2>&1 && gcc -std=gnu11 -O3 -mcpu=cortex-a73 -Wall -Wextra -pthread '$REMOTE_DIR/cpu_microbench.c' -o '$REMOTE_DIR/cpu_microbench_arm64' -lm"; then
    echo "  Device gcc unavailable; cross-compiling ARM64 locally..."
    aarch64-linux-gnu-gcc -std=gnu11 -O3 -mcpu=cortex-a73 -Wall -Wextra -pthread \
        "$MICROBENCH_SRC" -o "$ARM_FALLBACK_BIN" -lm
    scp_to "$ARM_FALLBACK_BIN" "$HOST:$REMOTE_DIR/cpu_microbench_arm64" >/dev/null
else
    echo "  Compiled ARM64 cpu_microbench natively on device (-O3 -mcpu=cortex-a73): OK"
fi

# Upload remote runner script (Python 3 orchestrator on device -> zero SSH roundtrip overhead!)
cat > "$LOCAL_TMP/remote_runner.py" <<'PYEOF'
#!/usr/bin/env python3
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import time

REMOTE_DIR = "/tmp/duo-cpu-suite"
ARM_BIN = os.path.join(REMOTE_DIR, "cpu_microbench_arm64")
X86_BIN = os.path.join(REMOTE_DIR, "cpu_microbench_x86_64")
DUOBENCH_FEX = "/opt/duosteam/benchmarks/duobench_cpu_x64.exe"
DUOBENCH_BOX64 = "/opt/duosteam/benchmarks/duobench_cpu_elf_x64"
WINE_PREFIX = "/home/duo/.local/share/duosteam/prefixes/steam_223850"


def read_text(path, default=""):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            return f.read().strip()
    except Exception:
        return default


def read_int(path, default=-1):
    s = read_text(path, "")
    try:
        return int(s)
    except Exception:
        return default


def find_fan_hwmon():
    base = "/sys/class/hwmon"
    if not os.path.isdir(base):
        return None
    for name in sorted(os.listdir(base)):
        p = os.path.join(base, name)
        if read_text(os.path.join(p, "name")) == "pwmfan":
            return p
    return None


FAN_HWMON = find_fan_hwmon()


def read_telemetry():
    a73_temps = []
    gpu_temp = None
    for i in range(0, 15):
        zp = f"/sys/class/thermal/thermal_zone{i}"
        if not os.path.isdir(zp):
            continue
        zt = read_text(os.path.join(zp, "type"))
        tv = read_int(os.path.join(zp, "temp"), -999999)
        if tv <= -999999:
            continue
        tc = round(tv / 1000.0, 2)
        if zt.startswith("cpu-1-"):
            a73_temps.append(tc)
        elif zt == "gpu-thermal":
            gpu_temp = tc

    fan_pwm = read_int(os.path.join(FAN_HWMON, "pwm1"), -1) if FAN_HWMON else -1
    fan_rpm = read_int(os.path.join(FAN_HWMON, "fan1_input"), -1) if FAN_HWMON else -1

    ipi1_a73 = -1
    try:
        for line in read_text("/proc/interrupts").splitlines():
            if line.strip().startswith("IPI1:"):
                parts = line.split()
                if len(parts) >= 9:
                    ipi1_a73 = sum(int(parts[i]) for i in range(5, 9))
                break
    except Exception:
        pass

    ebi_peak_kbps = -1
    try:
        for line in read_text("/sys/kernel/debug/interconnect/interconnect_summary").splitlines():
            parts = line.split()
            if parts and parts[0] == "ebi" and len(parts) >= 3:
                ebi_peak_kbps = int(parts[2])
                break
    except Exception:
        pass

    return {
        "ts": round(time.time(), 2),
        "a73_max_c": round(max(a73_temps), 2) if a73_temps else -1.0,
        "a73_avg_c": round(sum(a73_temps) / len(a73_temps), 2) if a73_temps else -1.0,
        "gpu_c": gpu_temp if gpu_temp is not None else -1.0,
        "a53_cur_khz": read_int("/sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq"),
        "a53_max_khz": read_int("/sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq"),
        "a73_gov": read_text("/sys/devices/system/cpu/cpufreq/policy4/scaling_governor"),
        "a73_cur_khz": read_int("/sys/devices/system/cpu/cpufreq/policy4/scaling_cur_freq"),
        "a73_min_khz": read_int("/sys/devices/system/cpu/cpufreq/policy4/scaling_min_freq"),
        "a73_max_khz": read_int("/sys/devices/system/cpu/cpufreq/policy4/scaling_max_freq"),
        "gpu_gov": read_text("/sys/class/devfreq/5900000.gpu/governor"),
        "gpu_cur_hz": read_int("/sys/class/devfreq/5900000.gpu/cur_freq"),
        "fan_pwm": fan_pwm,
        "fan_rpm": fan_rpm,
        "fan_profile": read_text("/etc/duo/fan-profile"),
        "gamemode_refcount": read_int("/run/duo-gamemode/refcount", 0),
        "ipi1_a73_total": ipi1_a73,
        "ebi_peak_kbps": ebi_peak_kbps,
    }


def wait_cooldown(target_c, max_wait_s=45):
    t0 = time.monotonic()
    last_t = read_telemetry()["a73_max_c"]
    while last_t > target_c and (time.monotonic() - t0) < max_wait_s:
        time.sleep(2.0)
        last_t = read_telemetry()["a73_max_c"]
    return round(time.monotonic() - t0, 2), last_t


def count_dmesg_faults():
    try:
        out = subprocess.check_output(
            ["dmesg"], stderr=subprocess.DEVNULL, text=True, timeout=5
        )
        pats = re.compile(
            r"a6xx_irq|gpu fault|context fault|unhandled context fault|smmu.*fault|hangcheck",
            re.IGNORECASE,
        )
        return sum(1 for line in out.splitlines() if pats.search(line))
    except Exception:
        return -1


def collect_system_info():
    mthp = {}
    thp_dir = "/sys/kernel/mm/transparent_hugepage"
    if os.path.isdir(thp_dir):
        for name in sorted(os.listdir(thp_dir)):
            if name.startswith("hugepages-"):
                mthp[name] = read_text(os.path.join(thp_dir, name, "enabled"))

    cpuidle_states = {}
    ci_dir = "/sys/devices/system/cpu/cpu4/cpuidle"
    if os.path.isdir(ci_dir):
        for name in sorted(os.listdir(ci_dir)):
            if name.startswith("state"):
                sp = os.path.join(ci_dir, name)
                cpuidle_states[name] = {
                    "name": read_text(os.path.join(sp, "name")),
                    "latency_us": read_int(os.path.join(sp, "latency")),
                    "residency_us": read_int(os.path.join(sp, "residency")),
                    "disable": read_int(os.path.join(sp, "disable")),
                }

    def cmd_out(cmd):
        try:
            return subprocess.check_output(cmd, stderr=subprocess.STDOUT, text=True, timeout=5).strip()
        except Exception:
            return ""

    fex_cfg = {}
    try:
        with open("/etc/fex-emu/Config.json", "r", encoding="utf-8") as f:
            fex_cfg = json.load(f)
    except Exception:
        pass

    return {
        "uname": cmd_out(["uname", "-a"]),
        "cmdline": read_text("/proc/cmdline"),
        "glibc_version": cmd_out(["ldd", "--version"]).splitlines()[0] if cmd_out(["ldd", "--version"]) else "",
        "box64_version": cmd_out(["box64", "--version"]),
        "preempt_mode": read_text("/sys/kernel/debug/sched/preempt"),
        "thp_enabled": read_text("/sys/kernel/mm/transparent_hugepage/enabled"),
        "mthp_enabled": mthp,
        "cpuidle_governor": read_text("/sys/devices/system/cpu/cpuidle/current_governor"),
        "cpuidle_a73_states": cpuidle_states,
        "schedutil_a73_rate_limit_us": read_int("/sys/devices/system/cpu/cpufreq/policy4/schedutil/rate_limit_us"),
        "sched_base_slice_ns": read_int("/sys/kernel/debug/sched/base_slice_ns"),
        "zramctl": cmd_out(["zramctl"]),
        "glibc_tunables_env": os.environ.get("GLIBC_TUNABLES", ""),
        "malloc_arena_max_env": os.environ.get("MALLOC_ARENA_MAX", ""),
        "fex_config": fex_cfg,
        "fan_profile": read_text("/etc/duo/fan-profile"),
    }


def run_microbench_stage(stage_num):
    tb = read_telemetry()
    proc = subprocess.Popen(
        [ARM_BIN, "--stage", str(stage_num), "--cpus", "4,5,6,7", "--idle-cpu", "0"],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    peak_ebi = tb.get("ebi_peak_kbps", -1)
    peak_a73_khz = tb.get("a73_cur_khz", -1)
    while proc.poll() is None:
        if stage_num == 2:
            t_mid = read_telemetry()
            if t_mid["ebi_peak_kbps"] > peak_ebi:
                peak_ebi = t_mid["ebi_peak_kbps"]
            if t_mid["a73_cur_khz"] > peak_a73_khz:
                peak_a73_khz = t_mid["a73_cur_khz"]
        time.sleep(0.25)
    out, err = proc.communicate(timeout=120)
    if proc.returncode != 0:
        raise RuntimeError(f"cpu_microbench stage {stage_num} failed ({proc.returncode}): {err}")
    ta = read_telemetry()
    data = json.loads(out)
    if stage_num == 2:
        data["stage2_memory_vm_zram"]["ebi_peak_kbps_during"] = peak_ebi
        data["stage2_memory_vm_zram"]["a73_peak_khz_during"] = peak_a73_khz
    return data, tb, ta


def run_zstd_32mb():
    zstd_bin = shutil.which("zstd")
    if not zstd_bin:
        return None
    import random
    raw_path = "/dev/shm/duo_zstd_32m.raw"
    zst_path = "/dev/shm/duo_zstd_32m.zst"
    dec_path = "/dev/shm/duo_zstd_32m.dec"
    # Build deterministic 32 MB realistic RAM-like buffer (~2.2x compressible)
    rng = random.Random(42)
    rand_pool = rng.randbytes(256 * 1024)
    with open(raw_path, "wb") as f:
        for i in range(8192):  # 8192 * 4KB = 32 MB
            ro = (i * 997) % (len(rand_pool) - 4096)
            m = i % 4
            if m == 0:
                f.write(b"\x00" * 2048 + rand_pool[ro:ro + 2048])
            elif m == 1:
                hdr = f'{{"id":{i},"rss":{4096 + (i % 512)},"cpu":{4 + (i % 4)},"vma":"anon_thp"}}\n'.encode()
                blk = (hdr * 40)[:2048] + rand_pool[ro:ro + 2048]
                f.write(blk)
            elif m == 2:
                f.write(b"\x00" * 3072 + rand_pool[ro:ro + 1024])
            else:
                f.write(rand_pool[ro:ro + 4096])
    try:
        t0 = time.monotonic()
        subprocess.check_call(
            ["taskset", "-c", "4-7", zstd_bin, "-1", "-T1", "-q", "-f", raw_path, "-o", zst_path],
            timeout=30,
        )
        t1 = time.monotonic()
        subprocess.check_call(
            ["taskset", "-c", "4-7", zstd_bin, "-d", "-q", "-f", zst_path, "-o", dec_path],
            timeout=30,
        )
        t2 = time.monotonic()
        comp_sz = os.path.getsize(zst_path)
        t3 = time.monotonic()
        subprocess.check_call(
            ["taskset", "-c", "4-7", zstd_bin, "-1", "-T4", "-q", "-f", raw_path, "-o", zst_path],
            timeout=30,
        )
        t4 = time.monotonic()
        return {
            "compress_1t_mb_s": round(32.0 / max(t1 - t0, 1e-6), 2),
            "decompress_1t_mb_s": round(32.0 / max(t2 - t1, 1e-6), 2),
            "compress_4t_mb_s": round(32.0 / max(t4 - t3, 1e-6), 2),
            "ratio": round((32 * 1024 * 1024) / max(comp_sz, 1), 3),
        }
    finally:
        for p in (raw_path, zst_path, dec_path):
            try:
                os.remove(p)
            except OSError:
                pass


def run_userspace_python_sqlite():
    # 5x cold python3 startup on A73
    starts = []
    for _ in range(5):
        t0 = time.monotonic()
        subprocess.check_call(["taskset", "-c", "4-7", "python3", "-c", "pass"], timeout=15)
        starts.append((time.monotonic() - t0) * 1000.0)

    # JSON + SQLite in-memory burst on A73
    code = r"""
import json, sqlite3, time
data = [
    {"id": i, "name": f"entity_{i}", "pos": [i * 0.25, i * 0.5, -i * 0.125],
     "flags": [True, False, (i % 3) == 0], "meta": {"hp": 100 + (i % 50), "tag": f"grp_{i % 16}"}}
    for i in range(5000)
]
t0 = time.monotonic()
s = json.dumps(data)
obj = json.loads(s)
json_ms = (time.monotonic() - t0) * 1000.0
assert len(obj) == 5000

t1 = time.monotonic()
con = sqlite3.connect(":memory:")
cur = con.cursor()
cur.execute("CREATE TABLE items (id INTEGER PRIMARY KEY, grp INTEGER, val REAL, name TEXT)")
cur.execute("CREATE INDEX idx_grp ON items(grp)")
cur.executemany(
    "INSERT INTO items VALUES (?, ?, ?, ?)",
    [(i, i % 64, i * 1.125, f"row_{i}") for i in range(20000)],
)
con.commit()
tot = 0.0
for g in range(64):
    cur.execute("SELECT SUM(val), COUNT(*) FROM items WHERE grp = ?", (g,))
    r = cur.fetchone()
    tot += r[0]
for i in range(0, 20000, 4):
    cur.execute("SELECT val FROM items WHERE id = ?", (i,))
    tot += cur.fetchone()[0]
con.close()
sqlite_ms = (time.monotonic() - t1) * 1000.0
print(json.dumps({"json_ms": round(json_ms, 2), "sqlite_ms": round(sqlite_ms, 2), "chk": round(tot, 1)}))
"""
    out = subprocess.check_output(["taskset", "-c", "4-7", "python3", "-c", code], text=True, timeout=30)
    res = json.loads(out.strip())
    return {
        "python3_startup_avg_ms": round(sum(starts) / len(starts), 2),
        "python3_startup_min_ms": round(min(starts), 2),
        "python3_json_5k_ms": res["json_ms"],
        "sqlite_mem_tx_ms": res["sqlite_ms"],
    }


def run_fex_duobench(scale=3):
    if not os.path.isfile(DUOBENCH_FEX):
        return None
    tb = read_telemetry()
    cmd = (
        f"WINEPREFIX={WINE_PREFIX} WINEDEBUG=-all "
        f"HODLL=libwow64fex.dll HODLL64=libarm64ecfex.dll "
        f"FEX_SILENTLOG=1 FEX_DISABLETELEMETRY=1 "
        f"FEX_TSOENABLED=0 FEX_VECTORTSOENABLED=0 FEX_MEMCPYSETTSOENABLED=0 "
        f"FEX_MULTIBLOCK=1 FEX_SMCCHECKS=mtrack FEX_VOLATILEMETADATA=1 "
        f"MALLOC_ARENA_MAX=2 "
        f"taskset -c 4-7 /usr/bin/wine {DUOBENCH_FEX} {scale}"
    )
    out = subprocess.check_output(
        ["su", "-", "duo", "-c", cmd],
        stderr=subprocess.STDOUT,
        text=True,
        timeout=90,
    )
    ta = read_telemetry()
    parsed = None
    for line in out.splitlines():
        line = line.strip()
        if line.startswith("{") and line.endswith("}"):
            try:
                parsed = json.loads(line)
                break
            except Exception:
                pass
    return {"result": parsed, "raw_tail": out.splitlines()[-5:], "telemetry_before": tb, "telemetry_after": ta}


def run_box64_benchmarks(scale=3):
    out = {}
    if os.path.isfile(DUOBENCH_BOX64) and shutil.which("box64"):
        tb = read_telemetry()
        raw = subprocess.check_output(
            ["taskset", "-c", "4-7", "box64", DUOBENCH_BOX64, str(scale)],
            stderr=subprocess.STDOUT,
            text=True,
            timeout=90,
        )
        ta = read_telemetry()
        parsed = None
        for line in raw.splitlines():
            line = line.strip()
            if line.startswith("{") and line.endswith("}"):
                try:
                    parsed = json.loads(line)
                    break
                except Exception:
                    pass
        out["duobench_cpu_elf_x64"] = {
            "result": parsed,
            "telemetry_before": tb,
            "telemetry_after": ta,
        }

    if os.path.isfile(X86_BIN) and shutil.which("box64"):
        tb = read_telemetry()
        raw = subprocess.check_output(
            ["taskset", "-c", "4-7", "box64", X86_BIN, "--stage", "box64", "--cpus", "4,5,6,7"],
            stderr=subprocess.STDOUT,
            text=True,
            timeout=90,
        )
        ta = read_telemetry()
        # Extract JSON block (box64 prints banner lines before JSON)
        idx = raw.find("{")
        ridx = raw.rfind("}")
        parsed = json.loads(raw[idx:ridx + 1]) if idx >= 0 and ridx > idx else None
        out["cpu_microbench_x86_64"] = {
            "result": parsed,
            "telemetry_before": tb,
            "telemetry_after": ta,
        }
    return out


def set_profile_and_acquire_gamemode(profile):
    """Apply clean duo-gamemode profile (balanced or performance/max)."""
    prof = "max" if profile in ("max", "performance") else "balanced"
    # Release any leftover holds first
    while read_int("/run/duo-gamemode/refcount", 0) > 0:
        subprocess.run(["/usr/local/sbin/duo-gamemode-ctl", "off"],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
    subprocess.run(["/usr/local/sbin/duo-gamemode-ctl", "on", prof],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
    time.sleep(0.5)


def release_gamemode_balanced():
    while read_int("/run/duo-gamemode/refcount", 0) > 0:
        subprocess.run(["/usr/local/sbin/duo-gamemode-ctl", "off"],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
    for f in ("/run/duo-gamemode/profile-override", "/run/duo-gamemode/fan-override"):
        try:
            os.remove(f)
        except OSError:
            pass
    subprocess.run(["/usr/local/bin/duo-power-profile", "set", "balanced"],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)


def run_3dmark_icestorm(profile, cooldown_c):
    wait_s, start_c = wait_cooldown(cooldown_c, max_wait_s=60)
    faults_before = count_dmesg_faults()
    set_profile_and_acquire_gamemode(profile)
    tb = read_telemetry()

    out_json = f"/tmp/duo_3dmark_{profile}.json"
    try:
        os.remove(out_json)
    except OSError:
        pass

    # Run via XWayland (--wayland 0 equivalent: DISPLAY=:0, WAYLAND_DISPLAY unset) & --mangohud 0
    cmd = (
        "unset WAYLAND_DISPLAY; "
        "export DISPLAY=:0 XDG_RUNTIME_DIR=/run/user/1000 "
        "DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus; "
        f"python3 /usr/local/bin/duosteam-3dmark-runner "
        f"--suite ice-storm --windowed 1 --mangohud 0 --out-json {out_json}"
    )

    peak_a73 = tb["a73_max_c"]
    peak_gpu = tb["gpu_c"]
    peak_rpm = tb["fan_rpm"]
    a73_freqs = []
    gpu_freqs = []

    proc = subprocess.Popen(
        ["su", "-", "duo", "-c", cmd],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    t0 = time.monotonic()
    while proc.poll() is None:
        tel = read_telemetry()
        if tel["a73_max_c"] > peak_a73:
            peak_a73 = tel["a73_max_c"]
        if tel["gpu_c"] > peak_gpu:
            peak_gpu = tel["gpu_c"]
        if tel["fan_rpm"] > peak_rpm:
            peak_rpm = tel["fan_rpm"]
        if tel["a73_cur_khz"] > 0:
            a73_freqs.append(tel["a73_cur_khz"])
        if tel["gpu_cur_hz"] > 0:
            gpu_freqs.append(tel["gpu_cur_hz"])
        if time.monotonic() - t0 > 300:
            proc.terminate()
            break
        time.sleep(1.0)

    stdout_txt, _ = proc.communicate(timeout=15)
    ta = read_telemetry()
    faults_after = count_dmesg_faults()
    release_gamemode_balanced()

    parsed = {}
    if os.path.isfile(out_json):
        with open(out_json, "r", encoding="utf-8") as f:
            parsed = json.load(f)
        try:
            os.remove(out_json)
        except OSError:
            pass

    return {
        "profile": profile,
        "display_mode": "xwayland (--wayland 0 --mangohud 0)",
        "cooldown_wait_s": wait_s,
        "start_a73_c": start_c,
        "rc": proc.returncode,
        "elapsed_s": round(time.monotonic() - t0, 2),
        "scores": parsed.get("scores", {}),
        "workloads": {
            k: {
                "status": v.get("status"),
                "primary_fps": v.get("primary_fps"),
                "elapsed_s": v.get("elapsed_s"),
            }
            for k, v in parsed.get("workloads", {}).items()
        },
        "peak_a73_c": peak_a73,
        "peak_gpu_c": peak_gpu,
        "peak_fan_rpm": peak_rpm,
        "a73_freq_med_khz": int(statistics.median(a73_freqs)) if a73_freqs else -1,
        "gpu_freq_med_hz": int(statistics.median(gpu_freqs)) if gpu_freqs else -1,
        "gpu_faults_delta": (faults_after - faults_before) if (faults_before >= 0 and faults_after >= 0) else -1,
        "telemetry_before": tb,
        "telemetry_after": ta,
        "log_tail": stdout_txt.splitlines()[-10:],
    }


def flatten_numeric(obj, prefix="", out=None):
    if out is None:
        out = {}
    if isinstance(obj, dict):
        for k, v in obj.items():
            if k in ("telemetry_before", "telemetry_after", "raw_tail", "log_tail", "cpus", "sink", "ts", "arch", "chk"):
                continue
            np = f"{prefix}.{k}" if prefix else k
            flatten_numeric(v, np, out)
    elif isinstance(obj, (int, float)) and not isinstance(obj, bool):
        out[prefix] = float(obj)
    return out


def compute_summary(iterations_list):
    flats = [flatten_numeric(it) for it in iterations_list]
    keys = sorted(set().union(*(f.keys() for f in flats)))
    summary = {}
    for k in keys:
        vals = [f[k] for f in flats if k in f]
        if not vals:
            continue
        mean_v = statistics.mean(vals)
        med_v = statistics.median(vals)
        spread = (max(vals) - min(vals)) if len(vals) > 1 else 0.0
        spread_pct = (spread / abs(mean_v) * 100.0) if (len(vals) > 1 and abs(mean_v) > 1e-9) else 0.0
        summary[k] = {
            "values": [round(v, 4) for v in vals],
            "mean": round(mean_v, 4),
            "median": round(med_v, 4),
            "spread_pct": round(spread_pct, 2),
        }
    return summary


def main():
    label = sys.argv[1]
    iters = int(sys.argv[2])
    profiles_arg = sys.argv[3]
    cooldown_c = float(sys.argv[4])

    t_suite_start = time.monotonic()

    # Ensure balanced idle desktop before starting
    release_gamemode_balanced()
    time.sleep(1.0)

    sys_info = collect_system_info()
    faults_start = count_dmesg_faults()
    tel_start = read_telemetry()

    iterations_out = []
    for it in range(1, iters + 1):
        print(f"=== Iteration {it}/{iters} (balanced desktop profile) ===", file=sys.stderr, flush=True)
        w_s, w_c = wait_cooldown(cooldown_c, max_wait_s=45)
        print(f"  Cooldown: waited {w_s}s, A73 max={w_c}C", file=sys.stderr, flush=True)

        it_rec = {"iteration": it, "cooldown_wait_s": w_s, "start_a73_c": w_c, "stages": {}}
        for st in (1, 2, 3, 4, 5):
            print(f"  Running Stage {st}...", file=sys.stderr, flush=True)
            data, tb, ta = run_microbench_stage(st)
            # Extract the stage payload key
            stage_key = [k for k in data.keys() if k.startswith("stage")][0]
            payload = data[stage_key]
            if st == 2:
                zstd_res = run_zstd_32mb()
                if zstd_res:
                    payload["zstd_32mb"] = zstd_res
            elif st == 5:
                payload["userspace_python_sqlite"] = run_userspace_python_sqlite()
            it_rec["stages"][stage_key] = {
                "metrics": payload,
                "elapsed_s": data.get("elapsed_s"),
                "ipi1_a73_delta": (ta["ipi1_a73_total"] - tb["ipi1_a73_total"])
                if (tb["ipi1_a73_total"] >= 0 and ta["ipi1_a73_total"] >= 0) else -1,
                "telemetry_before": tb,
                "telemetry_after": ta,
            }

        print("  Running Stage 6 (FEX-2612 + Box64 0.4.5 translation)...", file=sys.stderr, flush=True)
        fex_res = run_fex_duobench(scale=3)
        box64_res = run_box64_benchmarks(scale=3)
        it_rec["stages"]["stage6_translation_jit"] = {
            "fex_2612_duobench_s3": fex_res,
            "box64_045": box64_res,
        }
        iterations_out.append(it_rec)

    threedmark_out = {}
    if profiles_arg.lower() != "none":
        for prof in [p.strip().lower() for p in profiles_arg.split(",") if p.strip()]:
            print(f"=== Stage 6 Real Gaming: 3DMark Ice Storm ({prof}) ===", file=sys.stderr, flush=True)
            threedmark_out[prof] = run_3dmark_icestorm(prof, cooldown_c)

    release_gamemode_balanced()
    time.sleep(1.0)
    tel_end = read_telemetry()
    faults_end = count_dmesg_faults()

    report = {
        "schema_version": 1,
        "label": label,
        "timestamp_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "total_elapsed_s": round(time.monotonic() - t_suite_start, 2),
        "system_info": sys_info,
        "telemetry_start": tel_start,
        "telemetry_end": tel_end,
        "dmesg_faults_delta": (faults_end - faults_start) if (faults_start >= 0 and faults_end >= 0) else -1,
        "iterations": iterations_out,
        "summary": compute_summary(iterations_out),
        "stage6_3dmark_ice_storm": threedmark_out,
    }
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
PYEOF

scp_to "$LOCAL_TMP/remote_runner.py" "$HOST:$REMOTE_DIR/remote_runner.py" >/dev/null

echo "=== [1-6/6] Running 6-Stage CPU Benchmark Suite on $HOST (iterations=$ITERATIONS, 3dmark=$THREEDMARK_PROFILES, cooldown=${COOLDOWN_TEMP}C) ==="
mkdir -p "$(dirname "$OUT_JSON")"
ssh_run "bash -lc \"python3 '$REMOTE_DIR/remote_runner.py' '$LABEL' '$ITERATIONS' '$THREEDMARK_PROFILES' '$COOLDOWN_TEMP'\"" > "$OUT_JSON.tmp"
mv -f "$OUT_JSON.tmp" "$OUT_JSON"
echo "=== Saved benchmark report to: $OUT_JSON ==="

# Print concise summary table from the generated JSON
python3 - "$OUT_JSON" <<'PYPRINT'
import json, sys
with open(sys.argv[1], "r", encoding="utf-8") as f:
    r = json.load(f)

s = r["summary"]
def row(label, key, unit=""):
    if key not in s:
        return
    d = s[key]
    vals = " / ".join(f"{v:g}" for v in d["values"])
    print(f"| {label:<44} | {d['median']:>10.2f} {unit:<9} | {vals:<22} | {d['spread_pct']:>5.2f}% |")

print(f"\n### CPU Benchmark Summary ({r['label']}, total={r['total_elapsed_s']}s, dmesg_faults={r['dmesg_faults_delta']})\n")
print("| Metric                                       | Median               | Raw Iterations         | Spread |")
print("|----------------------------------------------|----------------------|------------------------|-------:|")
row("S1 Ptr-Chase 16 KB (L1d)", "stages.stage1_cache_tlb_ipc.metrics.ptr_chase_ns.16kb", "ns")
row("S1 Ptr-Chase 256 KB (L2)", "stages.stage1_cache_tlb_ipc.metrics.ptr_chase_ns.256kb", "ns")
row("S1 Ptr-Chase 2 MB (L2 spill/TLB)", "stages.stage1_cache_tlb_ipc.metrics.ptr_chase_ns.2mb", "ns")
row("S1 Ptr-Chase 16 MB (DRAM+TLB)", "stages.stage1_cache_tlb_ipc.metrics.ptr_chase_ns.16mb", "ns")
row("S1 Ptr-Chase 64 MB (DRAM+L2 TLB miss)", "stages.stage1_cache_tlb_ipc.metrics.ptr_chase_ns.64mb", "ns")
row("S1 Ptr-Chase 64 MB (MADV_HUGEPAGE)", "stages.stage1_cache_tlb_ipc.metrics.ptr_chase_ns.64mb_madv_hugepage", "ns")
row("S1 Int ALU 1T / 4T (4T shown)", "stages.stage1_cache_tlb_ipc.metrics.compute_4t.int_alu_mops_s", "Mops/s")
row("S1 FP32 NEON 1T", "stages.stage1_cache_tlb_ipc.metrics.compute_1t.fp32_simd_gflops", "GFLOPS")
row("S1 FP32 NEON 4T", "stages.stage1_cache_tlb_ipc.metrics.compute_4t.fp32_simd_gflops", "GFLOPS")
row("S1 CRC32+ARX 4T", "stages.stage1_cache_tlb_ipc.metrics.compute_4t.crc32_arx_mb_s", "MB/s")
row("S1 SGEMM-128 4T", "stages.stage1_cache_tlb_ipc.metrics.compute_4t.sgemm128_gflops", "GFLOPS")
row("S2 STREAM Copy 1T (best)", "stages.stage2_memory_vm_zram.metrics.stream_64mb_1t.copy_best_mb_s", "MB/s")
row("S2 STREAM Triad 1T (best)", "stages.stage2_memory_vm_zram.metrics.stream_64mb_1t.triad_best_mb_s", "MB/s")
row("S2 STREAM Copy 4T (best)", "stages.stage2_memory_vm_zram.metrics.stream_64mb_4t.copy_best_mb_s", "MB/s")
row("S2 STREAM Triad 4T (best)", "stages.stage2_memory_vm_zram.metrics.stream_64mb_4t.triad_best_mb_s", "MB/s")
row("S2 Page Fault 64 MB 1T", "stages.stage2_memory_vm_zram.metrics.page_fault_64mb.1t_k_faults_s", "K/s")
row("S2 Page Fault 64 MB 4T", "stages.stage2_memory_vm_zram.metrics.page_fault_64mb.4t_k_faults_s", "K/s")
row("S2 LZ4 32 MB Compress / Decomp (comp)", "stages.stage2_memory_vm_zram.metrics.lz4_inproc_32mb.compress_mb_s", "MB/s")
row("S2 Zstd -1 32 MB 4T Compress", "stages.stage2_memory_vm_zram.metrics.zstd_32mb.compress_4t_mb_s", "MB/s")
row("S3 Wakeup 2ms avg / p99 (avg)", "stages.stage3_sched_dvfs_idle.metrics.wakeup_2ms_us.avg", "us")
row("S3 Wakeup 2ms p99", "stages.stage3_sched_dvfs_idle.metrics.wakeup_2ms_us.p99", "us")
row("S3 Wakeup 5ms avg", "stages.stage3_sched_dvfs_idle.metrics.wakeup_5ms_us.avg", "us")
row("S3 Wakeup 5ms p99", "stages.stage3_sched_dvfs_idle.metrics.wakeup_5ms_us.p99", "us")
row("S3 Pipe 2T Same-CPU / Cross-Core (cross)", "stages.stage3_sched_dvfs_idle.metrics.ctx_switch.pipe_2t_cross_core_us", "us/rt")
row("S3 EventFD 8T Ring", "stages.stage3_sched_dvfs_idle.metrics.ctx_switch.eventfd_8t_ring_us_hop", "us/hop")
row("S3 Contention 8T on 4C", "stages.stage3_sched_dvfs_idle.metrics.contention_8t_on_4c.total_mops_s", "Mops/s")
row("S3 Schedutil Ramp Idle->Peak", "stages.stage3_sched_dvfs_idle.metrics.schedutil_ramp.ramp_avg_ms", "ms")
row("S4 getpid() syscall", "stages.stage4_syscall_ipc_futex.metrics.getpid_syscall_ns", "ns")
row("S4 clock_gettime() vDSO", "stages.stage4_syscall_ipc_futex.metrics.clock_gettime_vdso_ns", "ns")
row("S4 Futex Cross-Core Ping-Pong", "stages.stage4_syscall_ipc_futex.metrics.futex_cross_core_ns_op", "ns/op")
row("S5 Malloc 4T Small", "stages.stage5_allocator_glibc_simd.metrics.malloc_4t.small_m_allocs_s", "M/s")
row("S5 Malloc 4T Medium", "stages.stage5_allocator_glibc_simd.metrics.malloc_4t.medium_m_allocs_s", "M/s")
row("S5 Malloc 4T Mixed Handoff", "stages.stage5_allocator_glibc_simd.metrics.malloc_4t.mixed_handoff_m_allocs_s", "M/s")
row("S5 glibc memcpy 64 KB", "stages.stage5_allocator_glibc_simd.metrics.glibc_simd_gb_s.memcpy_64kb", "GB/s")
row("S5 glibc memcpy 4 MB", "stages.stage5_allocator_glibc_simd.metrics.glibc_simd_gb_s.memcpy_4mb", "GB/s")
row("S5 glibc memset 64 KB", "stages.stage5_allocator_glibc_simd.metrics.glibc_simd_gb_s.memset_64kb", "GB/s")
row("S5 Python 3 Startup (avg)", "stages.stage5_allocator_glibc_simd.metrics.userspace_python_sqlite.python3_startup_avg_ms", "ms")
row("S5 SQLite In-Memory 20K TX", "stages.stage5_allocator_glibc_simd.metrics.userspace_python_sqlite.sqlite_mem_tx_ms", "ms")
row("S6 FEX-2612 duobench_cpu_x64 s3 total", "stages.stage6_translation_jit.fex_2612_duobench_s3.result.total_ms", "ms")
row("S6 FEX-2612 duobench_cpu_x64 s3 score", "stages.stage6_translation_jit.fex_2612_duobench_s3.result.score", "pts")
row("S6 Box64 0.4.5 duobench_cpu_elf s3 total", "stages.stage6_translation_jit.box64_045.duobench_cpu_elf_x64.result.total_ms", "ms")
row("S6 Box64 0.4.5 duobench_cpu_elf s3 score", "stages.stage6_translation_jit.box64_045.duobench_cpu_elf_x64.result.score", "pts")
row("S6 Box64 0.4.5 microbench FP32 4T", "stages.stage6_translation_jit.box64_045.cpu_microbench_x86_64.result.stage1_cache_tlb_ipc.compute_4t.fp32_simd_gflops", "GFLOPS")

for prof, d in r.get("stage6_3dmark_ice_storm", {}).items():
    sc = d.get("scores", {})
    wl = d.get("workloads", {})
    print(f"\n3DMark Ice Storm [{prof}]: Overall={sc.get('overall_score')} Graphics={sc.get('graphics_score')} "
          f"Physics={sc.get('physics_score')} (GT1={wl.get('gt1',{}).get('primary_fps')} "
          f"GT2={wl.get('gt2',{}).get('primary_fps')} Phys={wl.get('physics',{}).get('primary_fps')} FPS) "
          f"start={d.get('start_a73_c')}C peak_a73={d.get('peak_a73_c')}C peak_gpu={d.get('peak_gpu_c')}C "
          f"fan_peak={d.get('peak_fan_rpm')}RPM faults={d.get('gpu_faults_delta')}")
PYPRINT
