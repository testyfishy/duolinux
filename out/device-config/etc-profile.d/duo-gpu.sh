# DuoLinux SM6125 (Adreno 610 / Cortex-A73+A53) OS-wide GPU, Vulkan, allocator & FEX defaults
# for interactive login shells, SSH sessions, and non-systemd launches.
# Uses ${VAR:-default} so per-command or per-app overrides always take precedence.
export TU_DEBUG="${TU_DEBUG:-noconform}"
export MESA_SHADER_CACHE_MAX_SIZE="${MESA_SHADER_CACHE_MAX_SIZE:-2G}"
export MESA_DISK_CACHE_SINGLE_FILE="${MESA_DISK_CACHE_SINGLE_FILE:-1}"
export MESA_VK_ENABLE_SUBMIT_THREAD="${MESA_VK_ENABLE_SUBMIT_THREAD:-false}"
export MALLOC_ARENA_MAX="${MALLOC_ARENA_MAX:-2}"
export FEX_VECTORTSOENABLED="${FEX_VECTORTSOENABLED:-0}"
export FEX_MEMCPYSETTSOENABLED="${FEX_MEMCPYSETTSOENABLED:-0}"
export FEX_MULTIBLOCK="${FEX_MULTIBLOCK:-1}"
export FEX_SMCCHECKS="${FEX_SMCCHECKS:-mtrack}"
export FEX_VOLATILEMETADATA="${FEX_VOLATILEMETADATA:-1}"
export FEX_SILENTLOG="${FEX_SILENTLOG:-1}"
export FEX_DISABLETELEMETRY="${FEX_DISABLETELEMETRY:-1}"
