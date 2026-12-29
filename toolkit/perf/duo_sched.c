/*
 * duo_sched.c (Wave 7 v3.0) — Unified SM6125 Heterogeneous Scheduler & Memory Shim (libduo_sched.so)
 *
 * Wave 7 v3.0 additions over Phase C v2.4:
 *   6. Complete emulator background-thread offload from live SM6125 thread audits:
 *      - Dolphin: offloads WaylandEventThr, libusb_event/thread, Analytics, GameList Tracke,
 *        SDL Hotplug, evdev cleanup/Hotplug, Wiimote Scannin/Pool, Savestate Worke, Memcard Slot,
 *        Asset Loader, resource-worker to LITTLE A53 0-3 (fixes Asset Loader / resource-worker
 *        colliding on Core 5 with Video thread!). Also moves Dolphin Qt GUI main thread to A53 0-3
 *        once CPU thread starts (DUO_SCHED_GUI_A53=1), matching Azahar's LaunchQtFrontend isolation.
 *      - PPSSPP v2.0.1: offloads PoolW IO 8..23, SDLPw*, module-rt, FlushMemInfo, IO to A53 0-3.
 *      - Azahar: detects azahar process (defers BIG core pinning to Azahar's own Arch-3 pin table
 *        so CPUCore1_DSP stays on Core 5), offloads azahar:traceq0 to A53 0-3, and exposes
 *        DUO_SCHED_AZAHAR_SHADER_MODE=0|1|2 (0=passthrough Core 5, 1=A53 0-3, 2=BIG 6-7) to
 *        eliminate the 4x Shader workers collision on Core 5 with CPUCore1+DSP. */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

extern long __sysconf(int name);
extern FILE *_IO_fopen(const char *path, const char *mode);
extern int __open(const char *path, int oflag, ...);
extern int __open64(const char *path, int oflag, ...);
extern ssize_t __write(int fd, const void *buf, size_t count);
extern int __close(int fd);

#ifndef SCHED_FLAG_KEEP_POLICY
#define SCHED_FLAG_KEEP_POLICY 0x08
#endif
#ifndef SCHED_FLAG_KEEP_PARAMS
#define SCHED_FLAG_KEEP_PARAMS 0x10
#endif
#ifndef SCHED_FLAG_UTIL_CLAMP_MIN
#define SCHED_FLAG_UTIL_CLAMP_MIN 0x20
#endif
#ifndef SCHED_FLAG_UTIL_CLAMP_MAX
#define SCHED_FLAG_UTIL_CLAMP_MAX 0x40
#endif

struct duo_sched_attr {
    uint32_t size;
    uint32_t sched_policy;
    uint64_t sched_flags;
    int32_t  sched_nice;
    uint32_t sched_priority;
    uint64_t sched_runtime;
    uint64_t sched_deadline;
    uint64_t sched_period;
    uint32_t sched_util_min;
    uint32_t sched_util_max;
};

static volatile int g_inited = 0;
static int g_a53_offload = 1;
static int g_big_pin = 1;
static int g_dxvk_pin = 1;
static int g_main_pin = 1;
static volatile int g_main_pinned = 0;
static pthread_t g_main_pthread;
static int g_main_pthread_valid = 0;
static int g_isolate_main_core = 0;
static cpu_set_t g_worker_mask;
static int g_worker_mask_valid = 0;
static int g_remap_little = 1;
static int g_thp = 1;
static int g_timerslack = 1;
static int g_asym_uclamp = 0;
static int g_winetopo = 0;
static int g_ncpus = 4;
static char g_cpulist[64] = "4-7\n";
static cpu_set_t g_a53_mask;
static int g_a53_mask_valid = 0;
static int g_is_wine = 0;
static int g_is_dolphin = 0;
static int g_is_azahar = 0;
static int g_is_managed_mem = 0;
static int g_steam_contain = 1;
static int g_is_steam_daemon = 0;
static int g_is_wine_system = 0;
static int g_steam_uclamp_max = 384;
static int g_disable_ntsync = 0;
static int g_offload_unity_workers = 0;
static int g_shader_a53 = 0;
static int g_shader_boot_sec = 0;
static uint64_t g_start_mono_ns = 0;
static volatile int g_shader_demote_armed = 0;
static volatile int g_shader_boot_expired = 0;
static int g_gui_a53 = 0;
static volatile int g_gui_pinned_a53 = 0;
static int g_dolphin_aggr = 0;
static int g_azahar_shader_mode = 2;

static int ci_strstr(const char *hay, const char *needle) {
    if (!hay || !needle || !*needle) return 0;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i]) {
            char a = p[i];
            char b = needle[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) break;
            ++i;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

static int is_steam_daemon_name(const char *s) {
    if (!s || !*s) return 0;
    return ci_strstr(s, "steam.exe") ||
           ci_strstr(s, "steamwebhelper") ||
           ci_strstr(s, "steamservice") ||
           ci_strstr(s, "steamerrorrepor") ||
           ci_strstr(s, "gameoverlayui") ||
           ci_strstr(s, "streaming_clien") ||
           ci_strstr(s, "gldriverquery") ||
           ci_strstr(s, "vulkandriverque") ||
           ci_strstr(s, "fossilize_repla");
}

static int is_wine_system_name(const char *s) {
    if (!s || !*s) return 0;
    return ci_strstr(s, "services.exe") ||
           ci_strstr(s, "winedevice.exe") ||
           ci_strstr(s, "plugplay.exe") ||
           ci_strstr(s, "svchost.exe") ||
           ci_strstr(s, "rpcss.exe") ||
           ci_strstr(s, "explorer.exe") ||
           ci_strstr(s, "conhost.exe") ||
           ci_strstr(s, "start.exe") ||
           ci_strstr(s, "tabtip.exe") ||
           ci_strstr(s, "wineboot.exe") ||
           ci_strstr(s, "reg.exe") ||
           ci_strstr(s, "rundll32.exe");
}

static void read_self_cmdline(char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    buf[0] = '\0';
    int fd = __open("/proc/self/cmdline", O_RDONLY);
    if (fd < 0) return;
    ssize_t n = read(fd, buf, cap - 1);
    __close(fd);
    if (n <= 0) { buf[0] = '\0'; return; }
    for (ssize_t i = 0; i < n; ++i) {
        if (buf[i] == '\0') buf[i] = ' ';
    }
    buf[n] = '\0';
}

static void apply_uclamp_force(pid_t tid, uint32_t umin, uint32_t umax) {
    struct duo_sched_attr attr;
    memset(&attr, 0, sizeof(attr));
    attr.size = sizeof(attr);
    attr.sched_flags = SCHED_FLAG_KEEP_POLICY | SCHED_FLAG_KEEP_PARAMS |
                       SCHED_FLAG_UTIL_CLAMP_MIN | SCHED_FLAG_UTIL_CLAMP_MAX;
    attr.sched_util_min = umin;
    attr.sched_util_max = umax;
    syscall(SYS_sched_setattr, tid, &attr, 0U);
}

static __thread int t_offloaded_a53 = 0;
static __thread int t_is_dxvk_shader = 0;
static __thread int t_pinned_big = 0;
static __thread cpu_set_t t_big_mask;
static __thread int t_comm_fd = -1;
static __thread pid_t t_comm_tid = 0;

static int env_flag(const char *k, int defv) {
    const char *v = getenv(k);
    if (!v || !*v) return defv;
    if (v[0] == '0' || strcmp(v, "off") == 0 || strcmp(v, "false") == 0) return 0;
    return 1;
}

static int parse_cpulist(const char *s, cpu_set_t *out) {
    if (out) CPU_ZERO(out);
    int cnt = 0;
    const char *p = s;
    while (p && *p) {
        char *end = NULL;
        long a = strtol(p, &end, 10);
        if (end == p) break;
        long b = a;
        if (*end == '-') {
            char *end2 = NULL;
            b = strtol(end + 1, &end2, 10);
            if (end2 == end + 1) break;
            end = end2;
        }
        if (a < 0) a = 0;
        if (b > 7) b = 7;
        for (long c = a; c <= b; ++c) {
            if (out) CPU_SET((int)c, out);
            cnt++;
        }
        p = end;
        if (*p == ',') p++;
    }
    return cnt;
}

static inline int sw(const char *s, const char *pfx) {
    return strncmp(s, pfx, strlen(pfx)) == 0;
}

static void apply_uclamp(pid_t tid, uint32_t umin, uint32_t umax) {
    if (!g_asym_uclamp) return;
    struct duo_sched_attr attr;
    memset(&attr, 0, sizeof(attr));
    attr.size = sizeof(attr);
    attr.sched_flags = SCHED_FLAG_KEEP_POLICY | SCHED_FLAG_KEEP_PARAMS |
                       SCHED_FLAG_UTIL_CLAMP_MIN | SCHED_FLAG_UTIL_CLAMP_MAX;
    attr.sched_util_min = umin;
    attr.sched_util_max = umax;
    syscall(SYS_sched_setattr, tid, &attr, 0U);
}

static uint64_t duo_mono_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int in_shader_boot_boost(void) {
    if (!g_shader_a53 || g_shader_boot_sec <= 0 || g_is_steam_daemon || g_is_wine_system) {
        return 0;
    }
    if (__atomic_load_n(&g_shader_boot_expired, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    uint64_t now = duo_mono_ns();
    if (now == 0 || g_start_mono_ns == 0 || now < g_start_mono_ns) {
        return 0;
    }
    if ((now - g_start_mono_ns) >= (uint64_t)g_shader_boot_sec * 1000000000ULL) {
        __atomic_store_n(&g_shader_boot_expired, 1, __ATOMIC_RELEASE);
        return 0;
    }
    return 1;
}

static int shader_boot_has_expired(void) {
    if (!g_shader_a53) return 0;
    if (g_shader_boot_sec <= 0) return 1;
    return !in_shader_boot_boost();
}

static void init_sched(void) {
    if (g_inited) return;
    g_start_mono_ns = duo_mono_ns();

    char comm[32] = {0};
    char cmdline[512] = {0};
    read_self_cmdline(cmdline, sizeof(cmdline));
    if (syscall(SYS_prctl, PR_GET_NAME, (unsigned long)comm, 0UL, 0UL, 0UL) == 0) {
        if (strstr(comm, "wine") || strstr(comm, ".exe") || strstr(comm, "3DMark") ||
            ci_strstr(cmdline, ".exe") || getenv("WINEPREFIX") != NULL) {
            g_is_wine = 1;
        }
        if (strcmp(comm, "dolphin-emu") == 0 || ci_strstr(cmdline, "dolphin-emu")) {
            g_is_dolphin = 1;
        }
        if (strcmp(comm, "azahar") == 0 || ci_strstr(cmdline, "/azahar")) {
            g_is_azahar = 1;
        }
        if (strcmp(comm, "nw") == 0 || strcmp(comm, "electron") == 0 ||
            strcmp(comm, "java") == 0 || sw(comm, "chrome")) {
            g_is_managed_mem = 1;
        }
    }

    g_a53_offload = env_flag("DUO_SCHED_A53_OFFLOAD", 1);
    g_steam_contain = env_flag("DUO_SCHED_STEAM_CONTAIN", 1);
    g_disable_ntsync = env_flag("DUO_SCHED_NO_NTSYNC", 0);
    g_offload_unity_workers = env_flag("DUO_SCHED_OFFLOAD_UNITY_WORKERS", g_disable_ntsync);
    g_shader_a53 = env_flag("DUO_SCHED_SHADER_A53", 0);
    const char *sb = getenv("DUO_SCHED_SHADER_BOOT_SEC");
    if (sb && *sb) {
        int v = atoi(sb);
        if (v > 300) v = 300;
        if (v > 0) g_shader_boot_sec = v;
    }
    g_gui_a53 = env_flag("DUO_SCHED_GUI_A53", 0);
    g_dolphin_aggr = env_flag("DUO_SCHED_DOLPHIN_AGGR", 0);
    const char *az_sm = getenv("DUO_SCHED_AZAHAR_SHADER_MODE");
    if (az_sm && *az_sm) {
        int m = atoi(az_sm);
        if (m >= 0 && m <= 2) g_azahar_shader_mode = m;
    }
    g_big_pin = env_flag("DUO_SCHED_BIG_PIN", (g_is_wine || g_is_azahar) ? 0 : 1);
    g_dxvk_pin = env_flag("DUO_SCHED_DXVK_PIN", 1);
    g_main_pin = env_flag("DUO_SCHED_MAIN_PIN", g_disable_ntsync);
    g_isolate_main_core = env_flag("DUO_SCHED_ISOLATE_MAIN_CORE", g_main_pin);
    g_remap_little = env_flag("DUO_SCHED_REMAP_LITTLE", (g_is_wine || g_is_azahar) ? 0 : 1);
    g_timerslack = env_flag("DUO_SCHED_TIMERSLACK", 1);
    g_asym_uclamp = env_flag("DUO_SCHED_ASYM_UCLAMP", 0);

    const char *a53_spec = getenv("DUO_A53_OFFLOAD_CPUS");
    if (!a53_spec || !*a53_spec) a53_spec = "0-3";
    g_a53_mask_valid = parse_cpulist(a53_spec, &g_a53_mask) > 0;

    const char *wrk_spec = getenv("DUO_SCHED_WORKER_CPUS");
    if (!wrk_spec || !*wrk_spec) wrk_spec = "6-7";
    g_worker_mask_valid = parse_cpulist(wrk_spec, &g_worker_mask) > 0;

    const char *su = getenv("DUO_SCHED_STEAM_UCLAMP_MAX");
    if (su && *su) {
        int v = atoi(su);
        if (v >= 0 && v <= 1024) g_steam_uclamp_max = v;
    }

    /* Stage 1 S3-B: Contain official Steam.exe daemon & CEF helpers strictly on LITTLE A53 0-3,
     * while auto-promoting any launched game .exe spawned by Steam onto BIG Cortex-A73 4-7! */
    if (g_steam_contain && g_is_wine && g_a53_mask_valid) {
        if (is_steam_daemon_name(comm) || is_steam_daemon_name(cmdline)) {
            g_is_steam_daemon = 1;
            g_big_pin = 0;
            g_dxvk_pin = 0;
            g_remap_little = 0;
            g_timerslack = 0;
            syscall(SYS_sched_setaffinity, 0, sizeof(g_a53_mask), &g_a53_mask);
            if (g_steam_uclamp_max > 0) {
                apply_uclamp_force(0, 0, (uint32_t)g_steam_uclamp_max);
            }
        } else if (is_wine_system_name(comm) || is_wine_system_name(cmdline)) {
            g_is_wine_system = 1;
        } else if (ci_strstr(cmdline, ".exe") || ci_strstr(comm, ".exe")) {
            cpu_set_t cur;
            CPU_ZERO(&cur);
            if (syscall(SYS_sched_getaffinity, 0, sizeof(cur), &cur) >= 0) {
                int has_big = 0;
                for (int c = 4; c < 8; ++c) if (CPU_ISSET(c, &cur)) has_big = 1;
                if (!has_big) {
                    /* Child game spawned by A53-contained Steam.exe -> promote onto BIG A73 4-7
                     * (or full 0-7 hybrid when DUO_SCHED_WORKER_CPUS includes LITTLE cores 0-3)! */
                    cpu_set_t big;
                    CPU_ZERO(&big);
                    for (int c = 4; c < 8; ++c) CPU_SET(c, &big);
                    if (g_worker_mask_valid) {
                        for (int c = 0; c < 4; ++c) if (CPU_ISSET(c, &g_worker_mask)) CPU_SET(c, &big);
                    }
                    syscall(SYS_sched_setaffinity, 0, sizeof(big), &big);
                    apply_uclamp_force(0, 640, 1024);
                }
            }
        }
    }

    const char *wt = getenv("DUO_SCHED_WINETOPO");
    if (!wt || !*wt || strcmp(wt, "auto") == 0)
        g_winetopo = g_is_wine;
    else
        g_winetopo = env_flag("DUO_SCHED_WINETOPO", 0);

    /* Default THP ON for native emulators/ports, OFF for Wine/Chromium/JVM (avoid allocator bloat) */
    g_thp = env_flag("DUO_SCHED_THP", (g_is_wine || g_is_managed_mem) ? 0 : 1);

    const char *topo = getenv("DUO_WINE_TOPOLOGY_CPUS");
    if (topo && *topo) {
        int n = parse_cpulist(topo, NULL);
        if (n > 0) {
            g_ncpus = n;
            snprintf(g_cpulist, sizeof(g_cpulist), "%s\n", topo);
        }
    } else {
        cpu_set_t set;
        CPU_ZERO(&set);
        if (syscall(SYS_sched_getaffinity, 0, sizeof(set), &set) >= 0) {
            int n = CPU_COUNT(&set);
            if (n > 0 && n <= 8) {
                g_ncpus = n;
                size_t pos = 0;
                int first = 1;
                for (int c = 0; c < 8; c++) {
                    if (!CPU_ISSET(c, &set)) continue;
                    int st = c;
                    while (c + 1 < 8 && CPU_ISSET(c + 1, &set)) c++;
                    if (!first && pos < sizeof(g_cpulist) - 2) g_cpulist[pos++] = ',';
                    first = 0;
                    pos += (size_t)(st == c ? snprintf(g_cpulist + pos, sizeof(g_cpulist) - pos, "%d", st)
                                            : snprintf(g_cpulist + pos, sizeof(g_cpulist) - pos, "%d-%d", st, c));
                }
                if (pos < sizeof(g_cpulist) - 1) {
                    g_cpulist[pos++] = '\n';
                    g_cpulist[pos] = '\0';
                }
            }
        }
    }

    if ((pid_t)syscall(SYS_gettid) == getpid()) {
        g_main_pthread = pthread_self();
        g_main_pthread_valid = 1;
    }
    g_inited = 1;

    if (g_asym_uclamp && strcmp(comm, "wineserver") != 0) {
        apply_uclamp(0, 1024, 1024);
    }
    if (g_timerslack && strcmp(comm, "wineserver") != 0) {
        syscall(SYS_prctl, PR_SET_TIMERSLACK, 1UL, 0UL, 0UL, 0UL);
    }
}

__attribute__((constructor(101)))
static void duo_sched_ctor(void) {
    init_sched();
}

/* Wave 13.1: Real-time game/Wine audio feeder threads must NEVER be throttled on contended A53 0-3
 * alongside steam.exe, dxvk-shader* compilers, and background workqueues (which starved winepulse
 * 10 ms deadlines and caused audible crackling in rhythm games). Give them low-latency priority
 * (nice -10, uclamp 512..1024, 1 ns timerslack) on BIG A73 cores 6-7 (away from main@4 & dxvk-cs@5). */
static int is_realtime_audio(const char *name) {
    if (!name || !*name) return 0;
    return sw(name, "threaded-ml") || sw(name, "wine_audio") ||
           sw(name, "wine_pulse") || sw(name, "wine_alsa") ||
           sw(name, "wine_mmdevapi") || sw(name, "wine_dsound") ||
           sw(name, "FAudio") || sw(name, "XAudio") || sw(name, "FMOD") ||
           sw(name, "CRI ") || sw(name, "AudioThread") ||
           sw(name, "SDLAudio") || sw(name, "Cubeb") ||
           sw(name, "OpenAL") || sw(name, "ALSoft") ||
           sw(name, "Pulse") || sw(name, "pulse") ||
           sw(name, "PipeWire") || sw(name, "pw-") ||
           sw(name, "Audio") || sw(name, "ALSA");
}

static int is_a53_background(const char *name) {
    if (!name || !*name) return 0;
    /* Denylist: latency-critical threads NEVER go to A53 */
    if (strcmp(name, "CPU thread") == 0 || strcmp(name, "CPU Thread") == 0 ||
        strcmp(name, "Video thread") == 0 || strcmp(name, "GS") == 0 ||
        strcmp(name, "GS Back") == 0 || strcmp(name, "MTVU") == 0 ||
        strcmp(name, "game") == 0 || strcmp(name, "render") == 0 ||
        strcmp(name, "present") == 0 || strstr(name, ":gdrv") ||
        sw(name, "dxvk-submit") || sw(name, "dxvk-queue") || sw(name, "dxvk-cs") ||
        sw(name, "dxvk-frame") || sw(name, "Job.Worker") || sw(name, "UnityGfx") ||
        sw(name, "UnityMain") || strcmp(name, "wineserver") == 0 ||
        sw(name, "Emuthread") || sw(name, "EmuThread") || sw(name, "VK submission") ||
        sw(name, "LWJGL") || sw(name, "CrRendererMain") || sw(name, "CrGpuMain") ||
        is_realtime_audio(name)) {
        return 0;
    }
    /* Universal async/background/IO/shader allowlist */
    if (sw(name, "Hotkey") || sw(name, "DVD") ||
        sw(name, "CDVD") || sw(name, "QDBus") ||
        sw(name, "dxvk-cache") || sw(name, "shader") || sw(name, "disk_cache") ||
        sw(name, "gallium") || sw(name, "mesa") || sw(name, "zstd") ||
        sw(name, "Sead") || strcmp(name, "HIDInput") == 0 ||
        sw(name, "wine_xinput") || sw(name, "wine_dinput") ||
        sw(name, "SteamNetwork") ||
        sw(name, "wine_threadpool") || sw(name, "wine_rpcrt4") || sw(name, "wine_sechost") ||
        sw(name, "AsyncReadManage") || sw(name, "Preload Manager") || sw(name, "UnityWebRequest") ||
        sw(name, "Media") || sw(name, "NetworkService") || sw(name, "CacheThread") ||
        sw(name, "ThreadPoolBack") || sw(name, "inotify") || sw(name, "gdbus") ||
        sw(name, "gmain") || sw(name, "dconf") || sw(name, "Signal Dispatch") ||
        strstr(name, ":disk$") || strstr(name, ":shlo") || strstr(name, ":sh0") ||
        strstr(name, ":sh1") || strstr(name, ":sh2") || strstr(name, ":sh3") ||
        strstr(name, ":traceq") ||
        /* Wave 7 v3.0: Dolphin live-audited pure I/O/USB/hotplug/Wiimote/savestate background threads */
        sw(name, "libusb") || strcmp(name, "Analytics") == 0 ||
        sw(name, "GameList Track") || sw(name, "SDL Hotplug") || sw(name, "evdev ") ||
        sw(name, "Wiimote ") || sw(name, "Savestate Work") || sw(name, "Memcard Slot") ||
        sw(name, "Play Time") ||
        (g_dolphin_aggr && (sw(name, "WaylandEvent") || sw(name, "Asset Loader") || sw(name, "resource-worker"))) ||
        /* Wave 7 v3.0: PPSSPP v2.0.1 live-audited IO threads */
        sw(name, "PoolW IO") || sw(name, "SDLPw") || sw(name, "module-rt") ||
        sw(name, "FlushMemInfo") || strcmp(name, "IO") == 0) {
        return 1;
    }
    return 0;
}

/* Under non-NTSync pipe-IPC (DUO_SCHED_NO_NTSYNC=1, where wineserver is promoted onto BIG A73 4-7),
 * Unity's background worker pools (Worker Thread / EnlightenWorker / BackgroundWorker) generate
 * heavy sleep/wake pipe traffic; offloading them to LITTLE A53 0-3 (uclamp 0..384) reserves the
 * 4 BIG A73 cores exclusively for main + dxvk-cs + dxvk-submit + wineserver (-88% migrations,
 * -97% wineserver preemptions!). */
static int is_unity_bg_worker(const char *name) {
    if (!g_offload_unity_workers || !name || !*name) return 0;
    return sw(name, "Worker Thread") ||
           sw(name, "EnlightenWorker") ||
           sw(name, "BackgroundWork");
}

static int is_dxvk_shader_thread(const char *name) {
    if (!g_shader_a53 || !name || !*name) return 0;
    return sw(name, "dxvk-shader");
}

static void boost_dxvk_shader_tid(pid_t tid) {
    cpu_set_t bset;
    CPU_ZERO(&bset);
    for (int c = 0; c < 8; ++c) CPU_SET(c, &bset);
    syscall(SYS_sched_setaffinity, tid, sizeof(bset), &bset);
    apply_uclamp_force(tid, 640, 1024);
    setpriority(PRIO_PROCESS, (id_t)(tid ? tid : syscall(SYS_gettid)), 0);
}

static void demote_dxvk_shader_tid(pid_t tid) {
    if (g_a53_mask_valid) {
        syscall(SYS_sched_setaffinity, tid, sizeof(g_a53_mask), &g_a53_mask);
    }
    apply_uclamp_force(tid, 0, 512);
    setpriority(PRIO_PROCESS, (id_t)(tid ? tid : syscall(SYS_gettid)), 10);
}

static void demote_all_dxvk_shader_threads(void) {
    if (!g_shader_a53 || !g_a53_offload || !g_a53_mask_valid) return;
    DIR *d = opendir("/proc/self/task");
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
        pid_t tid = (pid_t)atoi(de->d_name);
        if (tid <= 0) continue;
        char cpath[64];
        char tcomm[32] = {0};
        snprintf(cpath, sizeof(cpath), "/proc/self/task/%d/comm", (int)tid);
        int cfd = __open(cpath, O_RDONLY);
        if (cfd < 0) continue;
        ssize_t cn = read(cfd, tcomm, sizeof(tcomm) - 1);
        __close(cfd);
        while (cn > 0 && (tcomm[cn - 1] == '\n' || tcomm[cn - 1] == '\r')) tcomm[--cn] = '\0';
        if (tcomm[0] && is_dxvk_shader_thread(tcomm)) {
            demote_dxvk_shader_tid(tid);
        }
    }
    closedir(d);
}

static void *shader_demote_worker(void *arg) {
    (void)arg;
    if (g_a53_mask_valid) {
        syscall(SYS_sched_setaffinity, 0, sizeof(g_a53_mask), &g_a53_mask);
    }
    uint64_t target_ns = g_start_mono_ns + (uint64_t)g_shader_boot_sec * 1000000000ULL;
    struct timespec ts;
    ts.tv_sec = (time_t)(target_ns / 1000000000ULL);
    ts.tv_nsec = (long)(target_ns % 1000000000ULL);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
        /* wait for boot-boost deadline */
    }
    __atomic_store_n(&g_shader_boot_expired, 1, __ATOMIC_RELEASE);
    demote_all_dxvk_shader_threads();
    return NULL;
}

static void arm_shader_demote_timer(void) {
    if (!in_shader_boot_boost()) return;
    if (__atomic_exchange_n(&g_shader_demote_armed, 1, __ATOMIC_ACQ_REL)) return;
    typedef int (*real_pc_t)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
    static real_pc_t real_pc = NULL;
    if (!real_pc) real_pc = (real_pc_t)dlsym(RTLD_NEXT, "pthread_create");
    if (!real_pc) {
        __atomic_store_n(&g_shader_demote_armed, 0, __ATOMIC_RELEASE);
        return;
    }
    pthread_attr_t attr;
    pthread_t th;
    if (pthread_attr_init(&attr) == 0) {
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (real_pc(&th, &attr, shader_demote_worker, NULL) != 0) {
            __atomic_store_n(&g_shader_demote_armed, 0, __ATOMIC_RELEASE);
        }
        pthread_attr_destroy(&attr);
    } else {
        __atomic_store_n(&g_shader_demote_armed, 0, __ATOMIC_RELEASE);
    }
}

/* Wave 13 v3.1: Once main_tid is pinned to Core 4 (DUO_SCHED_MAIN_PIN=1), move all existing
 * non-main BIG-core worker threads (e.g. DivaMegaMix.exe secondary workers) off Core 4 onto
 * g_worker_mask (default BIG Cores 6-7) so Core 4 stays 100% uncontested for the main loop
 * and Core 5 stays uncontested for dxvk-cs. */
static void isolate_existing_workers(pid_t main_tid, pid_t self_tid) {
    if (!g_isolate_main_core || !g_worker_mask_valid) return;
    DIR *d = opendir("/proc/self/task");
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
        pid_t tid = (pid_t)atoi(de->d_name);
        if (tid <= 0 || tid == main_tid || tid == self_tid) continue;

        char cpath[64];
        char tcomm[32] = {0};
        snprintf(cpath, sizeof(cpath), "/proc/self/task/%d/comm", (int)tid);
        int cfd = __open(cpath, O_RDONLY);
        if (cfd >= 0) {
            ssize_t cn = read(cfd, tcomm, sizeof(tcomm) - 1);
            __close(cfd);
            while (cn > 0 && (tcomm[cn - 1] == '\n' || tcomm[cn - 1] == '\r')) tcomm[--cn] = '\0';
        }
        if (tcomm[0]) {
            if (sw(tcomm, "dxvk-cs") || sw(tcomm, "dxvk-submit") ||
                sw(tcomm, "dxvk-queue") || sw(tcomm, "dxvk-frame")) {
                continue;
            }
            if (is_dxvk_shader_thread(tcomm) && g_a53_offload && g_a53_mask_valid) {
                if (in_shader_boot_boost()) {
                    boost_dxvk_shader_tid(tid);
                    arm_shader_demote_timer();
                } else {
                    demote_dxvk_shader_tid(tid);
                }
                continue;
            }
            if (is_realtime_audio(tcomm)) {
                cpu_set_t aset;
                CPU_ZERO(&aset);
                CPU_SET(6, &aset);
                CPU_SET(7, &aset);
                syscall(SYS_sched_setaffinity, tid, sizeof(aset), &aset);
                apply_uclamp_force(tid, 512, 1024);
                setpriority(PRIO_PROCESS, (id_t)tid, -10);
                continue;
            }
            if ((is_a53_background(tcomm) || is_unity_bg_worker(tcomm)) && g_a53_offload && g_a53_mask_valid) {
                continue;
            }
        }
        cpu_set_t cur;
        CPU_ZERO(&cur);
        if (syscall(SYS_sched_getaffinity, tid, sizeof(cur), &cur) < 0) continue;
        if (!CPU_ISSET(4, &cur)) continue;
        /* Only move BIG-core threads that include Core 4 onto g_worker_mask (6-7 or 0-3,6-7) */
        syscall(SYS_sched_setaffinity, tid, sizeof(g_worker_mask), &g_worker_mask);
        apply_uclamp_force(tid, 640, 1024);
    }
    closedir(d);
}

static void classify_and_apply(pid_t tid, const char *name) {
    if (!name || !*name) return;
    if (!g_inited) init_sched();

    int is_self = (tid == 0 || tid == (pid_t)syscall(SYS_gettid));

    /* 0. Process-level Steam daemon containment: keep ALL threads of Steam client on A53 0-3 */
    if (g_is_steam_daemon && g_a53_mask_valid) {
        syscall(SYS_sched_setaffinity, tid, sizeof(g_a53_mask), &g_a53_mask);
        if (g_steam_uclamp_max > 0)
            apply_uclamp_force(tid, 0, (uint32_t)g_steam_uclamp_max);
        return;
    }

    /* Wine sets process comm to the .exe name after startup: detect late Steam daemon or game promotion */
    if (g_steam_contain && g_is_wine && g_a53_mask_valid) {
        if (is_steam_daemon_name(name)) {
            g_is_steam_daemon = 1;
            g_big_pin = 0;
            g_dxvk_pin = 0;
            g_remap_little = 0;
            syscall(SYS_sched_setaffinity, tid, sizeof(g_a53_mask), &g_a53_mask);
            if (g_steam_uclamp_max > 0)
                apply_uclamp_force(tid, 0, (uint32_t)g_steam_uclamp_max);
            return;
        }
    }

    /* 0.5. Real-time low-latency audio feeder threads: keep off contended A53 0-3 (where steam.exe,
     *      dxvk-shader*, and kworkers run) and off main@4/dxvk-cs@5 -> pin to BIG A73 6-7 with
     *      nice -10, uclamp 512..1024, and 1 ns timerslack to prevent winepulse/WASAPI crackles! */
    if (!g_is_steam_daemon && is_realtime_audio(name)) {
        cpu_set_t aset;
        CPU_ZERO(&aset);
        CPU_SET(6, &aset);
        CPU_SET(7, &aset);
        if (syscall(SYS_sched_setaffinity, tid, sizeof(aset), &aset) == 0 && is_self) {
            t_pinned_big = 1;
            t_big_mask = aset;
        }
        apply_uclamp_force(tid, 512, 1024);
        setpriority(PRIO_PROCESS, (id_t)(tid ? tid : syscall(SYS_gettid)), -10);
        if (g_timerslack && is_self) {
            syscall(SYS_prctl, PR_SET_TIMERSLACK, 1UL, 0UL, 0UL, 0UL);
        }
        return;
    }

    /* 1. Background / async A53 offload */
    if (g_a53_offload && g_a53_mask_valid && is_unity_bg_worker(name)) {
        if (syscall(SYS_sched_setaffinity, tid, sizeof(g_a53_mask), &g_a53_mask) == 0 && is_self) {
            t_offloaded_a53 = 1;
        }
        apply_uclamp_force(tid, 0, 384);
        return;
    }
    if (g_a53_offload && g_a53_mask_valid && is_dxvk_shader_thread(name)) {
        if (is_self) {
            t_is_dxvk_shader = 1;
        }
        if (in_shader_boot_boost()) {
            boost_dxvk_shader_tid(tid);
            arm_shader_demote_timer();
        } else {
            if (is_self) {
                t_offloaded_a53 = 1;
            }
            demote_dxvk_shader_tid(tid);
        }
        return;
    }
    if (g_a53_offload && g_a53_mask_valid && is_a53_background(name)) {
        if (syscall(SYS_sched_setaffinity, tid, sizeof(g_a53_mask), &g_a53_mask) == 0 && is_self) {
            t_offloaded_a53 = 1;
        }
        apply_uclamp(tid, 0, 256);
        return;
    }

    /* 1.2. Wave 7 v3.0: Azahar Shader workers collision fix (4x threads on Core 5 with CPUCore1+DSP) */
    if (g_is_azahar && g_azahar_shader_mode > 0 && sw(name, "Shader worker")) {
        if (g_azahar_shader_mode == 1 && g_a53_mask_valid) {
            if (syscall(SYS_sched_setaffinity, tid, sizeof(g_a53_mask), &g_a53_mask) == 0 && is_self) {
                t_offloaded_a53 = 1;
            }
            apply_uclamp_force(tid, 0, 1024);
            return;
        } else if (g_azahar_shader_mode == 2) {
            cpu_set_t sset;
            CPU_ZERO(&sset);
            CPU_SET(6, &sset);
            CPU_SET(7, &sset);
            if (syscall(SYS_sched_setaffinity, tid, sizeof(sset), &sset) == 0 && is_self) {
                t_pinned_big = 1;
                t_big_mask = sset;
            }
            apply_uclamp_force(tid, 512, 1024);
            return;
        }
    }

    /* 1.5. Global DXVK thread anti-collision (keeps Core 4 uncontested for main game thread
     *      and Core 6 free for non-NTSync wineserver: dxvk-cs@5, dxvk-submit/queue/frame@7). */
    if (g_dxvk_pin && !g_is_steam_daemon) {
        int dxvk_core = -1;
        if (sw(name, "dxvk-cs")) {
            dxvk_core = 5;
            if (g_main_pin && !g_is_wine_system && !__atomic_exchange_n(&g_main_pinned, 1, __ATOMIC_ACQ_REL)) {
                pid_t main_tid = getpid();
                cpu_set_t mset;
                CPU_ZERO(&mset);
                CPU_SET(4, &mset);
                syscall(SYS_sched_setaffinity, main_tid, sizeof(mset), &mset);
                apply_uclamp_force(main_tid, 1024, 1024);
                isolate_existing_workers(main_tid, (pid_t)syscall(SYS_gettid));
            }
        } else if (sw(name, "dxvk-submit") || sw(name, "dxvk-queue") || sw(name, "dxvk-frame")) {
            dxvk_core = 7;
        }
        if (dxvk_core >= 0) {
            cpu_set_t dset;
            CPU_ZERO(&dset);
            CPU_SET(dxvk_core, &dset);
            if (syscall(SYS_sched_setaffinity, tid, sizeof(dset), &dset) == 0 && is_self) {
                t_pinned_big = 1;
                t_big_mask = dset;
            }
            if (g_timerslack && is_self) {
                syscall(SYS_prctl, PR_SET_TIMERSLACK, 1UL, 0UL, 0UL, 0UL);
            }
            apply_uclamp(tid, 1024, 1024);
            return;
        }
    }

    /* 2. Anti-collision BIG-core (4-7) hot-thread pinning */
    if (!g_big_pin) return;
    cpu_set_t set;
    CPU_ZERO(&set);
    int matched = 0;
    int hottest = 0;

    if (strcmp(name, "CPU thread") == 0 || strcmp(name, "CPU Thread") == 0 ||
        strcmp(name, "game") == 0) {
        CPU_SET(4, &set);
        matched = 1;
        hottest = 1;
        /* Wave 7 v3.0: Once Dolphin CPU thread starts, offload Qt GUI main thread off Core 4 onto A53 0-3 */
        if (g_is_dolphin && g_gui_a53 && g_a53_offload && g_a53_mask_valid &&
            !__atomic_exchange_n(&g_gui_pinned_a53, 1, __ATOMIC_ACQ_REL)) {
            pid_t main_tid = getpid();
            if (main_tid != (pid_t)syscall(SYS_gettid)) {
                syscall(SYS_sched_setaffinity, main_tid, sizeof(g_a53_mask), &g_a53_mask);
            }
        }
    } else if (strcmp(name, "Video thread") == 0 || strcmp(name, "GS") == 0 ||
               strcmp(name, "render") == 0 || sw(name, "dxvk-cs")) {
        CPU_SET(5, &set);
        matched = 1;
        hottest = 1;
    } else if (sw(name, "dxvk-submit") || sw(name, "dxvk-queue") || sw(name, "dxvk-frame")) {
        CPU_SET(7, &set);
        matched = 1;
        hottest = 1;
    } else if (sw(name, "AsyncShader") || sw(name, "DSP") || sw(name, "VK submission") ||
               sw(name, "Emuthread") || sw(name, "vk-submit") ||
               strcmp(name, "MTVU") == 0 || strcmp(name, "GS Back") == 0 ||
               strcmp(name, "IOP") == 0 || strcmp(name, "present") == 0 || strstr(name, ":gdrv")) {
        CPU_SET(6, &set);
        CPU_SET(7, &set);
        matched = 1;
    }

    if (matched) {
        if (syscall(SYS_sched_setaffinity, tid, sizeof(set), &set) == 0 && is_self) {
            t_pinned_big = 1;
            t_big_mask = set;
        }
        if (g_timerslack && is_self) {
            syscall(SYS_prctl, PR_SET_TIMERSLACK, 1UL, 0UL, 0UL, 0UL);
        }
        apply_uclamp(tid, hottest ? 1024 : 640, 1024);
    }
}

/* Remap 4-core little-only masks (0..3 with zero bits in 4..7) onto BIG A73 4..7 */
static int maybe_remap_little_to_big(size_t cpusetsize, const cpu_set_t *in, cpu_set_t *out) {
    if (!g_remap_little || !in || cpusetsize < sizeof(unsigned long)) return 0;
    int has_little = 0, has_big = 0;
    for (int c = 0; c < 4; c++) if (CPU_ISSET_S(c, cpusetsize, in)) has_little = 1;
    for (int c = 4; c < 8; c++) if (CPU_ISSET_S(c, cpusetsize, in)) has_big = 1;
    if (!has_little || has_big) return 0;
    CPU_ZERO(out);
    for (int c = 0; c < 4; c++) {
        if (CPU_ISSET_S(c, cpusetsize, in))
            CPU_SET(c + 4, out);
    }
    return 1;
}

long sysconf(int name) {
    if (!g_inited) init_sched();
    if (g_winetopo && (name == _SC_NPROCESSORS_ONLN || name == _SC_NPROCESSORS_CONF) && g_ncpus > 0)
        return (long)g_ncpus;
    return __sysconf(name);
}
int get_nprocs(void) {
    if (!g_inited) init_sched();
    return (g_winetopo && g_ncpus > 0) ? g_ncpus : (int)__sysconf(_SC_NPROCESSORS_ONLN);
}
int get_nprocs_conf(void) {
    if (!g_inited) init_sched();
    return (g_winetopo && g_ncpus > 0) ? g_ncpus : (int)__sysconf(_SC_NPROCESSORS_CONF);
}
static FILE *maybe_vcpu_file(const char *path, const char *mode) {
    if (!g_winetopo || !path || !mode || mode[0] != 'r') return NULL;
    if (strcmp(path, "/sys/devices/system/cpu/online") == 0 ||
        strcmp(path, "/sys/devices/system/cpu/present") == 0) {
        size_t len = strlen(g_cpulist);
        if (len > 0) return fmemopen(g_cpulist, len, "r");
    }
    return NULL;
}
FILE *fopen(const char *path, const char *mode) {
    if (!g_inited) init_sched();
    FILE *vf = maybe_vcpu_file(path, mode);
    return vf ? vf : _IO_fopen(path, mode);
}
FILE *fopen64(const char *path, const char *mode) {
    if (!g_inited) init_sched();
    FILE *vf = maybe_vcpu_file(path, mode);
    return vf ? vf : _IO_fopen(path, mode);
}

int pthread_setname_np(pthread_t thread, const char *name) {
    if (!g_inited) init_sched();
    if (!name) return EINVAL;
    if (strlen(name) > 15) return ERANGE;
    if (pthread_equal(thread, pthread_self())) {
        if (syscall(SYS_prctl, PR_SET_NAME, (unsigned long)name, 0UL, 0UL, 0UL) != 0)
            return errno;
        classify_and_apply(0, name);
        return 0;
    }
    typedef int (*real_fn_t)(pthread_t, const char *);
    static real_fn_t real_fn = NULL;
    if (!real_fn) real_fn = (real_fn_t)dlsym(RTLD_NEXT, "pthread_setname_np");
    int rc = real_fn ? real_fn(thread, name) : ENOSYS;
    if (rc == 0 && (is_a53_background(name) || is_unity_bg_worker(name)) && g_a53_offload && g_a53_mask_valid) {
        typedef int (*real_aff_t)(pthread_t, size_t, const cpu_set_t *);
        static real_aff_t real_aff = NULL;
        if (!real_aff) real_aff = (real_aff_t)dlsym(RTLD_NEXT, "pthread_setaffinity_np");
        if (real_aff) real_aff(thread, sizeof(g_a53_mask), &g_a53_mask);
    } else if (rc == 0 && is_dxvk_shader_thread(name) && g_a53_offload && g_a53_mask_valid) {
        typedef int (*real_aff_t)(pthread_t, size_t, const cpu_set_t *);
        static real_aff_t real_aff = NULL;
        if (!real_aff) real_aff = (real_aff_t)dlsym(RTLD_NEXT, "pthread_setaffinity_np");
        if (in_shader_boot_boost()) {
            cpu_set_t bset;
            CPU_ZERO(&bset);
            for (int c = 0; c < 8; ++c) CPU_SET(c, &bset);
            if (real_aff) real_aff(thread, sizeof(bset), &bset);
            arm_shader_demote_timer();
        } else {
            if (real_aff) real_aff(thread, sizeof(g_a53_mask), &g_a53_mask);
        }
    } else if (rc == 0 && g_dxvk_pin && !g_is_steam_daemon) {
        int dxvk_core = -1;
        if (sw(name, "dxvk-cs")) dxvk_core = 5;
        else if (sw(name, "dxvk-submit") || sw(name, "dxvk-queue") || sw(name, "dxvk-frame")) dxvk_core = 7;
        if (dxvk_core >= 0) {
            cpu_set_t dset;
            CPU_ZERO(&dset);
            CPU_SET(dxvk_core, &dset);
            typedef int (*real_aff_t)(pthread_t, size_t, const cpu_set_t *);
            static real_aff_t real_aff = NULL;
            if (!real_aff) real_aff = (real_aff_t)dlsym(RTLD_NEXT, "pthread_setaffinity_np");
            if (real_aff) real_aff(thread, sizeof(dset), &dset);
        }
    }
    return rc;
}

int prctl(int option, ...) {
    va_list ap;
    va_start(ap, option);
    unsigned long a2 = va_arg(ap, unsigned long);
    unsigned long a3 = va_arg(ap, unsigned long);
    unsigned long a4 = va_arg(ap, unsigned long);
    unsigned long a5 = va_arg(ap, unsigned long);
    va_end(ap);
    int rc = (int)syscall(SYS_prctl, option, a2, a3, a4, a5);
    if (rc == 0 && option == PR_SET_NAME && a2) {
        classify_and_apply(0, (const char *)a2);
    }
    return rc;
}

int sched_setaffinity(pid_t pid, size_t cpusetsize, const cpu_set_t *mask) {
    if (!g_inited) init_sched();
    if (g_is_steam_daemon && g_a53_mask_valid) {
        return (int)syscall(SYS_sched_setaffinity, pid, sizeof(g_a53_mask), &g_a53_mask);
    }
    int is_self = (pid == 0 || pid == (pid_t)syscall(SYS_gettid));
    if (is_self) {
        if ((t_offloaded_a53 || (t_is_dxvk_shader && shader_boot_has_expired())) && g_a53_offload && g_a53_mask_valid)
            return (int)syscall(SYS_sched_setaffinity, pid, sizeof(g_a53_mask), &g_a53_mask);
        if (t_pinned_big && (g_big_pin || g_dxvk_pin || g_azahar_shader_mode == 2))
            return (int)syscall(SYS_sched_setaffinity, pid, sizeof(t_big_mask), &t_big_mask);
        if (g_main_pin && __atomic_load_n(&g_main_pinned, __ATOMIC_ACQUIRE)) {
            pid_t self_tid = (pid_t)syscall(SYS_gettid);
            if (self_tid == getpid()) {
                cpu_set_t mset;
                CPU_ZERO(&mset);
                CPU_SET(4, &mset);
                return (int)syscall(SYS_sched_setaffinity, pid, sizeof(mset), &mset);
            }
            if (g_isolate_main_core && g_worker_mask_valid && mask &&
                cpusetsize >= sizeof(unsigned long) && CPU_ISSET_S(4, cpusetsize, mask)) {
                return (int)syscall(SYS_sched_setaffinity, pid, sizeof(g_worker_mask), &g_worker_mask);
            }
        }
    } else if (g_main_pin && g_isolate_main_core && g_worker_mask_valid &&
               __atomic_load_n(&g_main_pinned, __ATOMIC_ACQUIRE) &&
               pid != getpid() && mask && cpusetsize >= sizeof(unsigned long) &&
               CPU_ISSET_S(4, cpusetsize, mask)) {
        return (int)syscall(SYS_sched_setaffinity, pid, sizeof(g_worker_mask), &g_worker_mask);
    }
    cpu_set_t remapped;
    if (maybe_remap_little_to_big(cpusetsize, mask, &remapped)) {
        return (int)syscall(SYS_sched_setaffinity, pid, sizeof(remapped), &remapped);
    }
    return (int)syscall(SYS_sched_setaffinity, pid, cpusetsize, mask);
}

struct duo_thr_wrap {
    void *(*fn)(void *);
    void *arg;
};

static void *duo_thr_trampoline(void *p) {
    struct duo_thr_wrap w = *(struct duo_thr_wrap *)p;
    free(p);
    if (g_isolate_main_core && g_worker_mask_valid &&
        __atomic_load_n(&g_main_pinned, __ATOMIC_ACQUIRE)) {
        cpu_set_t cur;
        CPU_ZERO(&cur);
        if (syscall(SYS_sched_getaffinity, 0, sizeof(cur), &cur) >= 0 && CPU_ISSET(4, &cur)) {
            syscall(SYS_sched_setaffinity, 0, sizeof(g_worker_mask), &g_worker_mask);
            apply_uclamp_force(0, 640, 1024);
        }
    }
    return w.fn(w.arg);
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start_routine)(void *), void *arg) {
    if (!g_inited) init_sched();
    typedef int (*real_fn_t)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
    static real_fn_t real_fn = NULL;
    if (!real_fn) real_fn = (real_fn_t)dlsym(RTLD_NEXT, "pthread_create");
    if (!real_fn) return ENOSYS;
    if (g_is_wine && !g_is_steam_daemon && !g_is_wine_system &&
        g_isolate_main_core && g_worker_mask_valid && start_routine) {
        struct duo_thr_wrap *w = (struct duo_thr_wrap *)malloc(sizeof(*w));
        if (w) {
            w->fn = start_routine;
            w->arg = arg;
            int rc = real_fn(thread, attr, duo_thr_trampoline, w);
            if (rc != 0) free(w);
            return rc;
        }
    }
    return real_fn(thread, attr, start_routine, arg);
}

int pthread_setaffinity_np(pthread_t thread, size_t cpusetsize, const cpu_set_t *cpuset) {
    if (!g_inited) init_sched();
    if (g_is_steam_daemon && g_a53_mask_valid) {
        if (pthread_equal(thread, pthread_self()))
            return syscall(SYS_sched_setaffinity, 0, sizeof(g_a53_mask), &g_a53_mask) == 0 ? 0 : errno;
        typedef int (*real_fn_t)(pthread_t, size_t, const cpu_set_t *);
        static real_fn_t real_fn = NULL;
        if (!real_fn) real_fn = (real_fn_t)dlsym(RTLD_NEXT, "pthread_setaffinity_np");
        return real_fn ? real_fn(thread, sizeof(g_a53_mask), &g_a53_mask) : ENOSYS;
    }
    if (pthread_equal(thread, pthread_self())) {
        if ((t_offloaded_a53 || (t_is_dxvk_shader && shader_boot_has_expired())) && g_a53_offload && g_a53_mask_valid)
            return syscall(SYS_sched_setaffinity, 0, sizeof(g_a53_mask), &g_a53_mask) == 0 ? 0 : errno;
        if (t_pinned_big && (g_big_pin || g_dxvk_pin || g_azahar_shader_mode == 2))
            return syscall(SYS_sched_setaffinity, 0, sizeof(t_big_mask), &t_big_mask) == 0 ? 0 : errno;
        if (g_main_pin && __atomic_load_n(&g_main_pinned, __ATOMIC_ACQUIRE)) {
            if ((pid_t)syscall(SYS_gettid) == getpid()) {
                cpu_set_t mset;
                CPU_ZERO(&mset);
                CPU_SET(4, &mset);
                return syscall(SYS_sched_setaffinity, 0, sizeof(mset), &mset) == 0 ? 0 : errno;
            }
            if (g_isolate_main_core && g_worker_mask_valid && cpuset &&
                cpusetsize >= sizeof(unsigned long) && CPU_ISSET_S(4, cpusetsize, cpuset)) {
                return syscall(SYS_sched_setaffinity, 0, sizeof(g_worker_mask), &g_worker_mask) == 0 ? 0 : errno;
            }
        }
        cpu_set_t remapped;
        if (maybe_remap_little_to_big(cpusetsize, cpuset, &remapped))
            return syscall(SYS_sched_setaffinity, 0, sizeof(remapped), &remapped) == 0 ? 0 : errno;
        return syscall(SYS_sched_setaffinity, 0, cpusetsize, cpuset) == 0 ? 0 : errno;
    }
    typedef int (*real_fn_t)(pthread_t, size_t, const cpu_set_t *);
    static real_fn_t real_fn = NULL;
    if (!real_fn) real_fn = (real_fn_t)dlsym(RTLD_NEXT, "pthread_setaffinity_np");
    if (g_main_pin && g_isolate_main_core && g_worker_mask_valid &&
        __atomic_load_n(&g_main_pinned, __ATOMIC_ACQUIRE) &&
        (!g_main_pthread_valid || !pthread_equal(thread, g_main_pthread)) &&
        cpuset && cpusetsize >= sizeof(unsigned long) && CPU_ISSET_S(4, cpusetsize, cpuset)) {
        return real_fn ? real_fn(thread, sizeof(g_worker_mask), &g_worker_mask) : ENOSYS;
    }
    cpu_set_t remapped;
    if (maybe_remap_little_to_big(cpusetsize, cpuset, &remapped))
        return real_fn ? real_fn(thread, sizeof(remapped), &remapped) : ENOSYS;
    return real_fn ? real_fn(thread, cpusetsize, cpuset) : ENOSYS;
}

static pid_t parse_comm_tid(const char *path) {
    if (!path || path[0] != '/' || path[1] != 'p' || strncmp(path, "/proc/", 6) != 0) return 0;
    const char *p = path + 6;
    if (*p < '0' || *p > '9') return 0;
    while (*p >= '0' && *p <= '9') p++;
    if (strncmp(p, "/task/", 6) != 0) return 0;
    p += 6;
    if (*p < '0' || *p > '9') return 0;
    pid_t tid = 0;
    while (*p >= '0' && *p <= '9') { tid = tid * 10 + (*p - '0'); p++; }
    return (strcmp(p, "/comm") == 0) ? tid : 0;
}

int open(const char *path, int oflag, ...) {
    if (!g_inited) init_sched();
    if (__builtin_expect(g_disable_ntsync && path && strcmp(path, "/dev/ntsync") == 0, 0)) {
        errno = ENOENT;
        return -1;
    }
    mode_t mode = 0;
    if (oflag & (O_CREAT | O_TMPFILE)) {
        va_list ap; va_start(ap, oflag); mode = (mode_t)va_arg(ap, int); va_end(ap);
    }
    int fd = __open(path, oflag, mode);
    if (__builtin_expect(fd >= 0 && ((oflag & O_ACCMODE) != O_RDONLY) && path[0] == '/' && path[1] == 'p', 0)) {
        pid_t tid = parse_comm_tid(path);
        if (tid > 0) { t_comm_fd = fd; t_comm_tid = tid; }
    }
    return fd;
}
int open64(const char *path, int oflag, ...) {
    if (!g_inited) init_sched();
    if (__builtin_expect(g_disable_ntsync && path && strcmp(path, "/dev/ntsync") == 0, 0)) {
        errno = ENOENT;
        return -1;
    }
    mode_t mode = 0;
    if (oflag & (O_CREAT | O_TMPFILE)) {
        va_list ap; va_start(ap, oflag); mode = (mode_t)va_arg(ap, int); va_end(ap);
    }
    int fd = __open64(path, oflag, mode);
    if (__builtin_expect(fd >= 0 && ((oflag & O_ACCMODE) != O_RDONLY) && path[0] == '/' && path[1] == 'p', 0)) {
        pid_t tid = parse_comm_tid(path);
        if (tid > 0) { t_comm_fd = fd; t_comm_tid = tid; }
    }
    return fd;
}
int openat(int dirfd, const char *path, int oflag, ...) {
    if (!g_inited) init_sched();
    if (__builtin_expect(g_disable_ntsync && path && strcmp(path, "/dev/ntsync") == 0, 0)) {
        errno = ENOENT;
        return -1;
    }
    mode_t mode = 0;
    if (oflag & (O_CREAT | O_TMPFILE)) {
        va_list ap; va_start(ap, oflag); mode = (mode_t)va_arg(ap, int); va_end(ap);
    }
    int fd = (int)syscall(SYS_openat, dirfd, path, oflag, mode);
    if (__builtin_expect(fd >= 0 && path && ((oflag & O_ACCMODE) != O_RDONLY) && path[0] == '/' && path[1] == 'p', 0)) {
        pid_t tid = parse_comm_tid(path);
        if (tid > 0) { t_comm_fd = fd; t_comm_tid = tid; }
    }
    return fd;
}
int openat64(int dirfd, const char *path, int oflag, ...) {
    if (!g_inited) init_sched();
    if (__builtin_expect(g_disable_ntsync && path && strcmp(path, "/dev/ntsync") == 0, 0)) {
        errno = ENOENT;
        return -1;
    }
    mode_t mode = 0;
    if (oflag & (O_CREAT | O_TMPFILE)) {
        va_list ap; va_start(ap, oflag); mode = (mode_t)va_arg(ap, int); va_end(ap);
    }
    int fd = (int)syscall(SYS_openat, dirfd, path, oflag, mode);
    if (__builtin_expect(fd >= 0 && path && ((oflag & O_ACCMODE) != O_RDONLY) && path[0] == '/' && path[1] == 'p', 0)) {
        pid_t tid = parse_comm_tid(path);
        if (tid > 0) { t_comm_fd = fd; t_comm_tid = tid; }
    }
    return fd;
}
ssize_t write(int fd, const void *buf, size_t count) {
    ssize_t rc = __write(fd, buf, count);
    if (__builtin_expect(fd >= 0 && fd == t_comm_fd && rc > 0 && buf != NULL, 0)) {
        pid_t tid = t_comm_tid;
        t_comm_fd = -1; t_comm_tid = 0;
        char name[32];
        size_t n = count < sizeof(name) - 1 ? count : sizeof(name) - 1;
        memcpy(name, buf, n);
        name[n] = '\0';
        while (n > 0 && (name[n - 1] == '\n' || name[n - 1] == '\r' || name[n - 1] == '\0')) name[--n] = '\0';
        classify_and_apply(tid, name);
    }
    return rc;
}
int close(int fd) {
    if (__builtin_expect(fd >= 0 && fd == t_comm_fd, 0)) { t_comm_fd = -1; t_comm_tid = 0; }
    return __close(fd);
}

void *mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offset) {
    void *p = (void *)syscall(SYS_mmap, addr, length, prot, flags, fd, offset);
    if ((uintptr_t)p > (uintptr_t)-4096UL) {
        errno = (int)-(intptr_t)p;
        return MAP_FAILED;
    }
    if (g_inited && g_thp) {
        if ((prot & PROT_EXEC) && length >= (2u << 20)) {
            syscall(SYS_madvise, p, length, MADV_HUGEPAGE);
        } else if ((prot & PROT_WRITE) && !(prot & PROT_EXEC) &&
                   length >= (8u << 20) && length <= (256u << 20)) {
            syscall(SYS_madvise, p, length, MADV_HUGEPAGE);
        }
    }
    return p;
}
