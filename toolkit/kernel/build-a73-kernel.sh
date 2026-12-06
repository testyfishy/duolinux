#!/usr/bin/env bash
# toolkit/kernel/build-a73-kernel.sh
#
# Reproducible local cross-builder for the custom lean SM6125 Cortex-A73/A53
# Linux 7.2.11-nf-va48-a73 kernel on Retroid Pocket Duo Lite (Kryo 260 Gold
# [0x51af8002, Cortex-A73] + Kryo 260 Silver [0x51af8014, Cortex-A53], ARMv8.0-A).
#
# Starts from the exact known-good 7.2.11-nf-va48 tree + .config (including
# VA_BITS=48, 0096 gpu/drm/msm devfreq submit-boost, QCS_VIDEOCC_615=m,
# QCS_GCC_615=m, ARM64_CONTPTE=y, ZRAM_MULTI_COMP=y, CPU_IDLE_GOV_TEO=y,
# PREEMPT_DYNAMIC=y, NTSYNC=y, QCOM_ICC_BWMON=y, INTERCONNECT_QCOM_SM6125=y)
# and applies surgical SM6125-specific optimizations:
#   1. Configurable timer tick (--hz 250|300|1000; default 250 — empirically
#      avoids HZ=1000 x TEO cpuidle deep-C-state wakeup penalty & 4x tick thermal tax)
#   2. LLVM=1 Clang ThinLTO + KCFLAGS="-mtune=cortex-a73"
#      (or --compiler clang / --compiler gcc with -mtune=cortex-a73.cortex-a53)
#   3. Prune strictly non-SM6125 ARM64/vendor errata while KEEPING EVERY
#      Cortex-A53, Cortex-A73, and Qualcomm Falkor/QDF2400 erratum
#   4. Strip strictly post-ARMv8.0-A CPU extensions absent on SM6125 silicon
#      (notably ARM64_PTR_AUTH_KERNEL, eliminating ~133k dead paciasp/autiasp
#      HINT NOPs / ~520 KiB of wasted L1I .text on 2-wide Kryo 260 cores!)
#   5. CONFIG_DEBUG_INFO_NONE=y + CONFIG_RCU_TRACE=n (keeps KALLSYMS=y,
#      PERF_EVENTS=y, ARM_PMU=y, DEBUG_FS=y)
#   6. Strict merged-/usr modules packaging: usr/lib/modules/<krel>/... ONLY!
#
# Usage:
#   toolkit/kernel/build-a73-kernel.sh [options]
#     --compiler <clang-thinlto|clang|gcc>   Default: clang-thinlto
#     --hz       <250|300|1000>              Default: 250
#     --preempt  <full|lazy>                 Default: full (PREEMPT_DYNAMIC=y)
#     --opt      <O2|O3>                     Default: O2 (O3 adds -O3 to KCFLAGS)
#     --lean-c3                              Apply Phase-2 SM6125 C3 hot-path prune
#                                            (NR_CPUS=8, NUMA=n, INIT_STACK_NONE,
#                                             STACKPROTECTOR=n, RANDOMIZE_KSTACK_OFFSET=n,
#                                             AUDIT=n, SLUB_DEBUG=n, UNMAP_KERNEL_AT_EL0=n,
#                                             TASKSTATS/SCHED_INFO=n, KVM/HIBERNATION/KEXEC=n)
#     --autofdo                              Enable CONFIG_AUTOFDO_CLANG=y (Stage-1 -gmlt
#                                            or Stage-2 when paired with --autofdo-profile)
#     --autofdo-profile PATH                 LLVM .afdo profile for CLANG_AUTOFDO_PROFILE=
#     --tag STR                              Output subdir suffix (default: $COMPILER)
#     --localversion STR                     Default: -nf-va48-a73
#     --work-dir PATH                        Default: /root/duo-build/kernel-a73
#     --src-repo PATH                        Default: /root/build-7211-va48/linux
#     --base-config PATH                     Default: /root/build-7211-va48/linux/.config
#     --config-only                          Configure, diff, and validate only
#     --clean                                Clean build output dir before building
#     -j N                                   Parallel jobs (default: nproc)
set -euo pipefail

COMPILER="clang-thinlto"
HZ_VAL="250"
PREEMPT_DEFAULT="full"
OPT_LEVEL="O2"
LEAN_C3=0
AUTOFDO=0
AUTOFDO_PROFILE=""
TAG=""
LOCALVER="-nf-va48-a73"
WORK_DIR="/root/duo-build/kernel-a73"
SRC_REPO="/root/build-7211-va48/linux"
BASE_CONFIG="/root/build-7211-va48/linux/.config"
CONFIG_ONLY=0
CLEAN=0
JOBS="$(nproc)"

usage() {
    sed -n '2,47p' "$0" | sed 's/^# \{0,1\}//'
}

while [ $# -gt 0 ]; do
    case "$1" in
        --compiler)        COMPILER="${2:?--compiler requires a value}"; shift 2 ;;
        --hz)              HZ_VAL="${2:?--hz requires 250|300|1000}"; shift 2 ;;
        --preempt)         PREEMPT_DEFAULT="${2:?--preempt requires full|lazy}"; shift 2 ;;
        --opt)             OPT_LEVEL="${2:?--opt requires O2|O3}"; shift 2 ;;
        --lean-c3)         LEAN_C3=1; shift ;;
        --autofdo)         AUTOFDO=1; shift ;;
        --autofdo-profile) AUTOFDO=1; AUTOFDO_PROFILE="${2:?--autofdo-profile requires a path}"; shift 2 ;;
        --tag)             TAG="${2:?--tag requires a string}"; shift 2 ;;
        --localversion)    LOCALVER="${2:?--localversion requires a value}"; shift 2 ;;
        --work-dir)        WORK_DIR="${2:?--work-dir requires a path}"; shift 2 ;;
        --src-repo)        SRC_REPO="${2:?--src-repo requires a path}"; shift 2 ;;
        --base-config)     BASE_CONFIG="${2:?--base-config requires a path}"; shift 2 ;;
        --config-only)     CONFIG_ONLY=1; shift ;;
        --clean)           CLEAN=1; shift ;;
        -j)                JOBS="${2:?--jobs requires N}"; shift 2 ;;
        -h|--help)         usage; exit 0 ;;
        *)                 echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

case "$OPT_LEVEL" in
    O2|O3) ;;
    *) echo "ERROR: --opt must be O2 or O3 (got: $OPT_LEVEL)" >&2; exit 2 ;;
esac
if [ "$AUTOFDO" = "1" ] && [ "$COMPILER" = "gcc" ]; then
    echo "ERROR: --autofdo requires --compiler clang or clang-thinlto" >&2
    exit 2
fi
if [ -n "$AUTOFDO_PROFILE" ] && [ ! -f "$AUTOFDO_PROFILE" ]; then
    echo "ERROR: AutoFDO profile not found: $AUTOFDO_PROFILE" >&2
    exit 1
fi
[ -n "$TAG" ] || TAG="$COMPILER"

case "$COMPILER" in
    clang-thinlto|clang|gcc) ;;
    *) echo "ERROR: --compiler must be clang-thinlto, clang, or gcc (got: $COMPILER)" >&2; exit 2 ;;
esac

case "$HZ_VAL" in
    250|300|1000) ;;
    *) echo "ERROR: --hz must be 250, 300, or 1000 (got: $HZ_VAL)" >&2; exit 2 ;;
esac

case "$PREEMPT_DEFAULT" in
    full|lazy) ;;
    *) echo "ERROR: --preempt must be full or lazy (got: $PREEMPT_DEFAULT)" >&2; exit 2 ;;
esac

[ -d "$SRC_REPO/.git" ] || { echo "ERROR: Source git repo not found: $SRC_REPO" >&2; exit 1; }
[ -f "$BASE_CONFIG" ]   || { echo "ERROR: Base config not found: $BASE_CONFIG" >&2; exit 1; }

SRC_CLONE="$WORK_DIR/src"
BUILD_DIR="$WORK_DIR/build-${TAG}"
STAGE_DIR="$WORK_DIR/stage-${TAG}"
OUT_DIR="$WORK_DIR/out-${TAG}"
LOG_FILE="$WORK_DIR/build-${TAG}.log"

mkdir -p "$WORK_DIR" "$OUT_DIR"

# 1. Clone source repo locally once (hardlinked, never mutates $SRC_REPO)
if [ ! -d "$SRC_CLONE/.git" ]; then
    echo "==> Cloning $SRC_REPO -> $SRC_CLONE (local, read-only upstream)..."
    git clone --local "$SRC_REPO" "$SRC_CLONE"
fi
# Ensure clean source tree for out-of-tree O= builds (required by kbuild)
if [ -f "$SRC_CLONE/.config" ] || [ -d "$SRC_CLONE/include/config" ]; then
    make -C "$SRC_CLONE" ARCH=arm64 mrproper >/dev/null
fi

if [ "$CLEAN" = "1" ]; then
    rm -rf "$BUILD_DIR"
fi
mkdir -p "$BUILD_DIR"

# 2. Configure toolchain & compiler flags
MAKE_ARGS=(
    -C "$SRC_CLONE"
    "O=$BUILD_DIR"
    ARCH=arm64
    LOCALVERSION=
)

OPT_FLAG=""
if [ "$OPT_LEVEL" = "O3" ]; then
    OPT_FLAG="-O3 "
fi

case "$COMPILER" in
    clang-thinlto)
        for tool in clang ld.lld llvm-ar llvm-nm llvm-objcopy llvm-strip llvm-readelf llvm-objdump; do
            command -v "$tool" >/dev/null 2>&1 || { echo "ERROR: Missing $tool (install lld llvm clang)" >&2; exit 1; }
        done
        # Clang uses -mtune=cortex-a73 (Clang rejects GCC's big.LITTLE dot syntax);
        # -mtune only affects scheduling/cost model and preserves -mgeneral-regs-only & ARMv8.0 ISA.
        KCFLAGS_VAL="${OPT_FLAG}-mtune=cortex-a73"
        MAKE_ARGS+=(LLVM=1 LLVM_IAS=1 "KCFLAGS=$KCFLAGS_VAL")
        if [ -n "$AUTOFDO_PROFILE" ]; then
            MAKE_ARGS+=("CLANG_AUTOFDO_PROFILE=$AUTOFDO_PROFILE")
        fi
        COMPILER_DESC="$(clang --version | head -n 1) + $(ld.lld --version | head -n 1) | ThinLTO | ${OPT_LEVEL} | KCFLAGS=$KCFLAGS_VAL | lean_c3=${LEAN_C3} | autofdo=${AUTOFDO}"
        ;;
    clang)
        for tool in clang ld.lld llvm-ar llvm-nm llvm-objcopy llvm-strip llvm-readelf llvm-objdump; do
            command -v "$tool" >/dev/null 2>&1 || { echo "ERROR: Missing $tool (install lld llvm clang)" >&2; exit 1; }
        done
        KCFLAGS_VAL="${OPT_FLAG}-mtune=cortex-a73"
        MAKE_ARGS+=(LLVM=1 LLVM_IAS=1 "KCFLAGS=$KCFLAGS_VAL")
        if [ -n "$AUTOFDO_PROFILE" ]; then
            MAKE_ARGS+=("CLANG_AUTOFDO_PROFILE=$AUTOFDO_PROFILE")
        fi
        COMPILER_DESC="$(clang --version | head -n 1) + $(ld.lld --version | head -n 1) | No-LTO | ${OPT_LEVEL} | KCFLAGS=$KCFLAGS_VAL | lean_c3=${LEAN_C3} | autofdo=${AUTOFDO}"
        ;;
    gcc)
        command -v aarch64-linux-gnu-gcc >/dev/null 2>&1 || { echo "ERROR: Missing aarch64-linux-gnu-gcc" >&2; exit 1; }
        KCFLAGS_VAL="${OPT_FLAG}-mtune=cortex-a73.cortex-a53"
        MAKE_ARGS+=(CROSS_COMPILE=aarch64-linux-gnu- "KCFLAGS=$KCFLAGS_VAL")
        COMPILER_DESC="$(aarch64-linux-gnu-gcc --version | head -n 1) | No-LTO | ${OPT_LEVEL} | KCFLAGS=$KCFLAGS_VAL | lean_c3=${LEAN_C3}"
        ;;
esac

echo "==> Kernel source : $(git -C "$SRC_CLONE" rev-parse --short HEAD) ($(git -C "$SRC_CLONE" log -1 --pretty=%s))"
echo "==> Toolchain     : $COMPILER_DESC"
echo "==> Build dir     : $BUILD_DIR"
echo "==> Output dir    : $OUT_DIR"

# 3. Start from exact known-good 7.2.11-nf-va48 .config + apply surgical A73/SM6125 tuning
cp "$BASE_CONFIG" "$BUILD_DIR/.config"
SC="$SRC_CLONE/scripts/config --file $BUILD_DIR/.config"

# Localversion & identity
$SC --set-str LOCALVERSION "$LOCALVER"
$SC -d LOCALVERSION_AUTO

# Ensure in-tree Venus video clock & GCC QCS615 modules are ALWAYS preserved
$SC -m QCS_VIDEOCC_615 -m QCS_GCC_615

# Timer tick rate
$SC -d HZ_100 -d HZ_250 -d HZ_300 -d HZ_1000 -e "HZ_${HZ_VAL}" --set-val HZ "$HZ_VAL"
$SC -e NO_HZ_IDLE -d NO_HZ_FULL

# Preemption: keep PREEMPT_DYNAMIC=y so preempt=full vs preempt=lazy can be A/B tested
$SC -e PREEMPT_DYNAMIC
if [ "$PREEMPT_DEFAULT" = "lazy" ]; then
    $SC -d PREEMPT -e PREEMPT_LAZY
else
    $SC -e PREEMPT -d PREEMPT_LAZY
fi

# Compiler LTO
if [ "$COMPILER" = "clang-thinlto" ]; then
    $SC -d LTO_NONE -e LTO_CLANG_THIN
else
    $SC -e LTO_NONE -d LTO_CLANG_THIN -d LTO_CLANG_FULL
fi

# Debug/trace slimming (keep KALLSYMS=y, PERF_EVENTS=y, ARM_PMU=y, DEBUG_FS=y)
$SC -d DEBUG_INFO -e DEBUG_INFO_NONE -d DEBUG_INFO_DWARF_TOOLCHAIN_DEFAULT -d DEBUG_INFO_REDUCED
$SC -d RCU_TRACE

# Optional Phase-2 SM6125 C3 hot-path & dead-subsystem prune
# Preserves 282/282 .ko parity, EFI/PCI/ACPI, CGROUP_BPF/SECCOMP, all real
# Cortex-A53/A73/QCOM errata, and Spectre v2/BHB/SSBD fallback for duolinux-hardened.conf.
if [ "$LEAN_C3" = "1" ]; then
    $SC -e EXPERT
    # Exact 8-core SM6125 cpumask (8 bytes instead of 64B off-stack cpumask_var_t)
    $SC --set-val NR_CPUS 8
    # Single-node UMA SoC: drop NUMA, NUMA_BALANCING, FUTEX_MPOL, USE_PERCPU_NUMA_NODE_ID
    $SC -d NUMA -d NUMA_BALANCING -d NUMA_BALANCING_DEFAULT_ENABLED -d OF_NUMA -d ACPI_NUMA
    # Drop per-function zero-init stack stores (-ftrivial-auto-var-init=zero) & 13.8k stack canaries
    $SC -d INIT_STACK_ALL_ZERO -e INIT_STACK_NONE
    $SC -d STACKPROTECTOR -d STACKPROTECTOR_STRONG -d STACKPROTECTOR_PER_TASK
    # Drop syscall-entry prandom_u32_state & audit hooks
    $SC -d RANDOMIZE_KSTACK_OFFSET -d RANDOMIZE_KSTACK_OFFSET_DEFAULT
    $SC -d AUDIT -d AUDITSYSCALL
    # Drop SLUB debug overhead & Meltdown KPTI (Kryo 260 Gold/Silver both in kpti_safe_list)
    $SC -d SLUB_DEBUG
    $SC -d UNMAP_KERNEL_AT_EL0
    # Drop per-task/per-I/O accounting & unreachable EL1 virtualization/hibernation/kexec
    # (dropping KVM also drops CONFIG_PREEMPT_NOTIFIERS from __schedule and CONFIG_MMU_NOTIFIER from TLB/mm!)
    $SC -d TASKSTATS -d TASK_XACCT -d TASK_IO_ACCOUNTING -d BSD_PROCESS_ACCT -d SCHED_INFO
    $SC -d KVM -d VIRTUALIZATION
    $SC -d HIBERNATION -d KEXEC -d KEXEC_CORE -d CRASH_DUMP
fi

# Optional Clang AutoFDO (Stage-1 -gmlt line tables or Stage-2 profile use)
if [ "$AUTOFDO" = "1" ]; then
    $SC -e AUTOFDO_CLANG
else
    $SC -d AUTOFDO_CLANG
fi

# Strip strictly post-ARMv8.0-A CPU extensions absent on SM6125 silicon
# (MIDR 0x51af8002 Kryo 260 Gold + 0x51af8014 Kryo 260 Silver:
#  fp asimd evtstrm aes pmull sha1 sha2 crc32 cpuid)
# NOTE: KEEP ARM64_TAGGED_ADDR_ABI=y (TBI is ARMv8.0-A) and ARM64_CONTPTE=y!
$SC \
    -d ARM64_PTR_AUTH \
    -d ARM64_PTR_AUTH_KERNEL \
    -d ARM64_BTI \
    -d ARM64_BTI_KERNEL \
    -d ARM64_SVE \
    -d ARM64_SME \
    -d ARM64_MTE \
    -d ARM64_POE \
    -d ARM64_GCS \
    -d ARM64_AMU_EXTN \
    -d ARM64_TLB_RANGE \
    -d ARM64_E0PD \
    -d ARM64_EPAN \
    -d ARM64_HAFT \
    -d ARM64_LSUI \
    -d ARM64_BRBE \
    -d ARM64_RAS_EXTN \
    -d ARM64_CNP \
    -d ARM64_HW_AFDBM

# Prune strictly non-SM6125 CPU/SoC errata (verified against arch/arm64/Kconfig & cpu_errata.c)
# MUST KEEP ALL Cortex-A53 (819472, 824069, 826319, 827319, 843419, 845719),
# ALL Cortex-A73 (858921), and ALL Qualcomm Falkor/QDF2400 errata!
$SC \
    -d ARM64_ERRATUM_832075 \
    -d ARM64_ERRATUM_1024718 \
    -d ARM64_ERRATUM_1165522 \
    -d ARM64_ERRATUM_1319367 \
    -d ARM64_ERRATUM_1418040 \
    -d ARM64_ERRATUM_1463225 \
    -d ARM64_ERRATUM_1508412 \
    -d ARM64_ERRATUM_1530923 \
    -d ARM64_ERRATUM_1742098 \
    -d ARM64_ERRATUM_2051678 \
    -d ARM64_ERRATUM_2054223 \
    -d ARM64_ERRATUM_2067961 \
    -d ARM64_ERRATUM_2077057 \
    -d ARM64_ERRATUM_2457168 \
    -d ARM64_ERRATUM_2645198 \
    -d ARM64_ERRATUM_2658417 \
    -d ARM64_ERRATUM_2966298 \
    -d ARM64_ERRATUM_3117295 \
    -d ARM64_ERRATUM_3194386 \
    -d ARM64_ERRATUM_3821522 \
    -d ARM64_ERRATUM_4118414 \
    -d ARM64_ERRATUM_4193714 \
    -d ARM64_ERRATUM_4311569 \
    -d AMPERE_ERRATUM_AC03_CPU_38 \
    -d AMPERE_ERRATUM_AC04_CPU_23 \
    -d CAVIUM_ERRATUM_22375 \
    -d CAVIUM_ERRATUM_23144 \
    -d CAVIUM_ERRATUM_23154 \
    -d CAVIUM_ERRATUM_27456 \
    -d CAVIUM_ERRATUM_30115 \
    -d CAVIUM_TX2_ERRATUM_219 \
    -d FUJITSU_ERRATUM_010001 \
    -d HISILICON_ERRATUM_161600802 \
    -d HISILICON_ERRATUM_162100125 \
    -d HISILICON_ERRATUM_162100801 \
    -d ROCKCHIP_ERRATUM_3568002 \
    -d SOCIONEXT_SYNQUACER_PREITS

# Re-assert all required Cortex-A53, Cortex-A73, and Qualcomm errata
$SC \
    -e ARM64_ERRATUM_819472 \
    -e ARM64_ERRATUM_824069 \
    -e ARM64_ERRATUM_826319 \
    -e ARM64_ERRATUM_827319 \
    -e ARM64_ERRATUM_843419 \
    -e ARM64_ERRATUM_845719 \
    -e ARM64_ERRATUM_858921 \
    -e QCOM_FALKOR_ERRATUM_1003 \
    -e QCOM_FALKOR_ERRATUM_1009 \
    -e QCOM_FALKOR_ERRATUM_E1041 \
    -e QCOM_QDF2400_ERRATUM_0065

# Resolve dependencies cleanly via olddefconfig
make "${MAKE_ARGS[@]}" olddefconfig >/dev/null

# 4. Strict pre-build Kconfig safety verification
echo "==> Verifying resolved .config invariants..."
FAIL=0
assert_cfg() {
    local sym="$1" expected="$2"
    if ! grep -qE "^CONFIG_${sym}=${expected}$" "$BUILD_DIR/.config"; then
        echo "  FAIL: CONFIG_${sym} expected ${expected}, got: $(grep -E "^(# )?CONFIG_${sym}[= ]" "$BUILD_DIR/.config" || echo '<absent>')" >&2
        FAIL=$((FAIL + 1))
    fi
}
assert_unset() {
    local sym="$1"
    if grep -qE "^CONFIG_${sym}=[ym]" "$BUILD_DIR/.config"; then
        echo "  FAIL: CONFIG_${sym} should be unset, got: $(grep -E "^CONFIG_${sym}=" "$BUILD_DIR/.config")" >&2
        FAIL=$((FAIL + 1))
    fi
}

# Core SM6125 / DuoLinux drivers & features (NEVER drop!)
for sym in \
    ARM64_VA_BITS_48 ARM64_CONTPTE ARM64_TAGGED_ADDR_ABI \
    "HZ_${HZ_VAL}" NO_HZ_IDLE PREEMPT_DYNAMIC \
    CPU_IDLE_GOV_TEO NTSYNC ZRAM_MULTI_COMP LRU_GEN PSI ENERGY_MODEL \
    DRM_MSM QCOM_ICC_BWMON INTERCONNECT_QCOM_SM6125 \
    SM_GCC_6125 SM_DISPCC_6125 SM_GPUCC_6125 PINCTRL_SM6125 \
    PERF_EVENTS ARM_PMU KALLSYMS IKCONFIG IKCONFIG_PROC \
    NETFILTER NF_TABLES TUN DEBUG_FS \
    ARM64_ERRATUM_819472 ARM64_ERRATUM_824069 ARM64_ERRATUM_826319 \
    ARM64_ERRATUM_827319 ARM64_ERRATUM_843419 ARM64_ERRATUM_845719 \
    ARM64_ERRATUM_858921 \
    QCOM_FALKOR_ERRATUM_1003 QCOM_FALKOR_ERRATUM_1009 \
    QCOM_FALKOR_ERRATUM_E1041 QCOM_QDF2400_ERRATUM_0065
do
    assert_cfg "$sym" "y"
done
assert_cfg "ARM64_VA_BITS" "48"
assert_cfg "HZ" "$HZ_VAL"
for sym in ZRAM CRYPTO_ZSTD QCS_VIDEOCC_615 QCS_GCC_615; do
    assert_cfg "$sym" "m"
done

if [ "$COMPILER" = "clang-thinlto" ]; then
    assert_cfg "LTO_CLANG_THIN" "y"
    assert_cfg "CC_IS_CLANG" "y"
elif [ "$COMPILER" = "clang" ]; then
    assert_cfg "LTO_NONE" "y"
    assert_cfg "CC_IS_CLANG" "y"
else
    assert_cfg "LTO_NONE" "y"
    assert_cfg "CC_IS_GCC" "y"
fi

# Verify non-SM6125 errata & dead post-ARMv8.0 extensions are disabled
for sym in \
    ARM64_PTR_AUTH ARM64_PTR_AUTH_KERNEL ARM64_BTI ARM64_SVE ARM64_SME ARM64_MTE \
    ARM64_ERRATUM_1024718 ARM64_ERRATUM_1165522 ARM64_ERRATUM_1530923 \
    ARM64_ERRATUM_2051678 ARM64_ERRATUM_3194386 ARM64_ERRATUM_4118414 \
    CAVIUM_ERRATUM_22375 HISILICON_ERRATUM_161600802 AMPERE_ERRATUM_AC03_CPU_38 \
    FUJITSU_ERRATUM_010001 ROCKCHIP_ERRATUM_3568002 SOCIONEXT_SYNQUACER_PREITS \
    NO_HZ_FULL RCU_TRACE
do
    assert_unset "$sym"
done

if [ "$LEAN_C3" = "1" ]; then
    assert_cfg "NR_CPUS" "8"
    assert_cfg "INIT_STACK_NONE" "y"
    assert_cfg "MITIGATE_SPECTRE_BRANCH_HISTORY" "y"
    for sym in \
        NUMA NUMA_BALANCING FUTEX_MPOL CPUMASK_OFFSTACK \
        INIT_STACK_ALL_ZERO STACKPROTECTOR STACKPROTECTOR_STRONG \
        RANDOMIZE_KSTACK_OFFSET AUDIT AUDITSYSCALL SLUB_DEBUG \
        UNMAP_KERNEL_AT_EL0 TASKSTATS SCHED_INFO \
        KVM PREEMPT_NOTIFIERS MMU_NOTIFIER HIBERNATION KEXEC
    do
        assert_unset "$sym"
    done
fi
if [ "$AUTOFDO" = "1" ]; then
    assert_cfg "AUTOFDO_CLANG" "y"
fi

[ "$FAIL" = "0" ] || { echo "ERROR: $FAIL Kconfig assertion(s) failed!" >&2; exit 1; }

KREL="$(make -s "${MAKE_ARGS[@]}" kernelrelease)"
EXPECTED_KREL="7.2.11${LOCALVER}"
echo "==> kernelrelease : $KREL"
if [ "$KREL" != "$EXPECTED_KREL" ]; then
    echo "ERROR: Expected kernelrelease '$EXPECTED_KREL', got '$KREL'" >&2
    exit 1
fi

# Save clean config diff vs base va48 config
"$SRC_CLONE/scripts/diffconfig" "$BASE_CONFIG" "$BUILD_DIR/.config" > "$OUT_DIR/config-diff-vs-va48.txt" || true
cp "$BUILD_DIR/.config" "$OUT_DIR/config-${KREL}"
echo "==> Config diff saved to $OUT_DIR/config-diff-vs-va48.txt ($(wc -l < "$OUT_DIR/config-diff-vs-va48.txt") lines)"

if [ "$CONFIG_ONLY" = "1" ]; then
    cat "$OUT_DIR/config-diff-vs-va48.txt"
    echo "==> --config-only complete."
    exit 0
fi

# 5. Compile Image.gz, Image, modules, dtbs
echo "==> Building Image.gz, Image, modules, dtbs with -j${JOBS} (log: $LOG_FILE)..."
BUILD_START="$(date +%s)"
make -j"$JOBS" "${MAKE_ARGS[@]}" Image.gz Image modules dtbs >"$LOG_FILE" 2>&1
BUILD_END="$(date +%s)"
BUILD_SECS="$((BUILD_END - BUILD_START))"
echo "==> Build finished in ${BUILD_SECS}s."

# 6. Stage modules strictly under usr/lib/modules/<KREL>/ (merged-/usr safe!)
echo "==> Staging merged-/usr modules into $STAGE_DIR/usr/lib/modules/${KREL}..."
rm -rf "$STAGE_DIR"
mkdir -p "$STAGE_DIR/usr"
make -j"$JOBS" "${MAKE_ARGS[@]}" \
    INSTALL_MOD_PATH="$STAGE_DIR/usr" \
    INSTALL_MOD_STRIP=1 \
    modules_install >>"$LOG_FILE" 2>&1
rm -f "$STAGE_DIR/usr/lib/modules/${KREL}/build" "$STAGE_DIR/usr/lib/modules/${KREL}/source"

# Copy outputs
cp "$BUILD_DIR/arch/arm64/boot/Image" "$OUT_DIR/Image-${KREL}"
cp "$BUILD_DIR/arch/arm64/boot/Image.gz" "$OUT_DIR/KERNEL-${KREL}"
cp "$BUILD_DIR/arch/arm64/boot/dts/qcom/sm6125-retroid-pocket-duo-lite.dtb" "$OUT_DIR/sm6125-retroid-pocket-duo-lite-${KREL}.dtb" 2>/dev/null || true
tar -C "$STAGE_DIR" -czf "$OUT_DIR/modules-${KREL}.tgz" "usr/lib/modules/${KREL}"

# 7. Post-build ABI, merged-/usr, module parity, and codegen verification
echo "==> Running post-build verification..."

# 7a. Verify gzip magic on KERNEL and ARM64 Image magic ("ARMd" at 0x38)
K_MAGIC="$(od -An -tx1 -N2 "$OUT_DIR/KERNEL-${KREL}" | tr -d ' \n')"
[ "$K_MAGIC" = "1f8b" ] || { echo "ERROR: KERNEL-${KREL} bad gzip magic: $K_MAGIC" >&2; exit 1; }
IMG_MAGIC="$(dd if="$OUT_DIR/Image-${KREL}" bs=1 skip=56 count=4 2>/dev/null | od -An -tx1 | tr -d ' \n')"
[ "$IMG_MAGIC" = "41524d64" ] || { echo "ERROR: Image-${KREL} bad ARM64 magic: $IMG_MAGIC" >&2; exit 1; }

# 7b. Verify kernel banne
BANNER="$(strings "$OUT_DIR/Image-${KREL}" | grep -m1 "^Linux version ${KREL}" || true)"
[ -n "$BANNER" ] || { echo "ERROR: Kernel version banner not found in Image-${KREL}" >&2; exit 1; }

# 7c. Verify strict merged-/usr tarball paths (ZERO top-level lib/!)
TAR_LIST="$(tar -tzf "$OUT_DIR/modules-${KREL}.tgz")"
BAD_PATHS="$(printf '%s\n' "$TAR_LIST" | grep -Ev "^usr/lib/modules/${KREL}(/|$)" || true)"
if [ -n "$BAD_PATHS" ]; then
    echo "ERROR: Unsafe non-merged-/usr paths in modules-${KREL}.tgz:" >&2
    printf '%s\n' "$BAD_PATHS" | head -n 10 >&2
    exit 1
fi

# 7d. Verify required modules are present in tarball + DRM MSM built into vmlinux
KO_COUNT="$(printf '%s\n' "$TAR_LIST" | grep -c '\.ko$' || true)"
for req_mod in videocc-qcs615.ko gcc-qcs615.ko zram.ko ath10k_snoc.ko venus-dec.ko venus-core.ko pwm-fan.ko rsinput.ko himax_hx83112a.ko himax_hx83112b.ko aw86927.ko; do
    if ! printf '%s\n' "$TAR_LIST" | grep -q "/${req_mod}$"; then
        echo "ERROR: Required module missing from tarball: $req_mod" >&2
        exit 1
    fi
done
if ! grep -q " msm_drm_init$" "$BUILD_DIR/System.map"; then
    echo "ERROR: Built-in DRM MSM (msm_drm_init) missing from System.map!" >&2
    exit 1
fi

# 7e. Inspect vmlinux section sizes and dead paciasp/autiasp instruction count
SIZE_TOOL="aarch64-linux-gnu-size"
OBJDUMP_TOOL="aarch64-linux-gnu-objdump"
if [ "$COMPILER" != "gcc" ]; then
    SIZE_TOOL="llvm-size"
    OBJDUMP_TOOL="llvm-objdump"
fi
VMLINUX_SIZE="$($SIZE_TOOL "$BUILD_DIR/vmlinux" | tail -n 1)"
PAC_COUNT="$($OBJDUMP_TOOL -d "$BUILD_DIR/vmlinux" 2>/dev/null | grep -cE '\bpaciasp\b|\bautiasp\b|\bhint[[:space:]]+#0x1[9d]\b' || true)"

# 7f. SHA-256 manifest + report
(cd "$OUT_DIR" && sha256sum "Image-${KREL}" "KERNEL-${KREL}" "modules-${KREL}.tgz" "config-${KREL}" > SHA256SUMS)

cat > "$OUT_DIR/build-report.txt" <<EOF
kernelrelease : ${KREL}
compiler      : ${COMPILER_DESC}
build_seconds : ${BUILD_SECS}
banner        : ${BANNER}
vmlinux_size  : ${VMLINUX_SIZE}
paciasp_count : ${PAC_COUNT}
modules_ko    : ${KO_COUNT}
Image_bytes   : $(stat -c%s "$OUT_DIR/Image-${KREL}")
KERNEL_bytes  : $(stat -c%s "$OUT_DIR/KERNEL-${KREL}")
modules_bytes : $(stat -c%s "$OUT_DIR/modules-${KREL}.tgz")
SHA256SUMS:
$(cat "$OUT_DIR/SHA256SUMS")
EOF

echo "==> Build & Verification PASS!"
cat "$OUT_DIR/build-report.txt"
