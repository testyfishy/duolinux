# DuoLinux SM6125 (Adreno 610 / Cortex-A73+A53) OS-wide GPU, Vulkan, allocator & FEX defaults
# for interactive login shells, SSH sessions, and non-systemd launches.
# Uses ${VAR:-default} so per-command or per-app overrides always take precedence.
export TU_DEBUG="${TU_DEBUG:-noconform}"
export MESA_SHADER_CACHE_MAX_SIZE="${MESA_SHADER_CACHE_MAX_SIZE:-2G}"
export MESA_DISK_CACHE_SINGLE_FILE="${MESA_DISK_CACHE_SINGLE_FILE:-1}"
export MESA_VK_ENABLE_SUBMIT_THREAD="${MESA_VK_ENABLE_SUBMIT_THREAD:-false}"
export MALLOC_ARENA_MAX="${MALLOC_ARENA_MAX:-2}"
export GLIBC_TUNABLES="${GLIBC_TUNABLES:-glibc.malloc.arena_max=4:glibc.malloc.tcache_count=64:glibc.malloc.mmap_threshold=524288:glibc.malloc.trim_threshold=1048576:glibc.malloc.top_pad=262144:glibc.malloc.hugetlb=1:glibc.pthread.stack_cache_size=8388608}"
export FEX_VECTORTSOENABLED="${FEX_VECTORTSOENABLED:-0}"
export FEX_MEMCPYSETTSOENABLED="${FEX_MEMCPYSETTSOENABLED:-0}"
export FEX_MULTIBLOCK="${FEX_MULTIBLOCK:-1}"
export FEX_MAXINST="${FEX_MAXINST:-500}"
export FEX_DYNAMICL1CACHE="${FEX_DYNAMICL1CACHE:-0}"
export FEX_SMCCHECKS="${FEX_SMCCHECKS:-mtrack}"
export FEX_VOLATILEMETADATA="${FEX_VOLATILEMETADATA:-1}"
export FEX_SILENTLOG="${FEX_SILENTLOG:-1}"
export FEX_DISABLETELEMETRY="${FEX_DISABLETELEMETRY:-1}"
