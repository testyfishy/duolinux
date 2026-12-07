/*
 * toolkit/perf/duo_winetopo.c
 *
 * N6-2 + Lever #2:
 *  1) Real Virtualized 4-Core BIG-Only Windows CPU Topology micro-shim for
 *     vanilla Hangover Wine 11.16 (reports the process's actual A73 affinity
 *     count/mask, e.g. 4 CPUs 4-7, preventing 2x thread oversubscription).
 *  2) Heterogeneous 8-Core Asymmetric A53 Thread Offload (DUO_A53_OFFLOAD=1|0):
 *     Intercepts pthread_setname_np() and prctl(PR_SET_NAME) with zero-dlsym
 *     self-thread paths (100% MangoHud libMangoHud_dlsym.so safe), steering
 *     ONLY strictly asynchronous non-barrier helper threads (DXVK shader
 *     compilers, Mesa disk_cache/shader/traceq helpers, zstd/audio helpers)
 *     onto idle LITTLE Cortex-A53 cores (0-3) while guaranteeing latency-
 *     critical threads (dxvk-submit, dxvk-queue, dxvk-cs, game/physics
 *     workers) remain pinned on BIG Cortex-A73 cores (4-7).
 *
 * Env controls:
 *   DUO_WINE_TOPOLOGY_CPUS=4-7     Override reported CPU topology list
 *   DUO_A53_OFFLOAD=1|0            Enable/disable A53 async offload (default: 1)
 *   DUO_A53_OFFLOAD_CPUS=0-3       Target LITTLE cluster CPU list (default: 0-3)
 *   DUO_A53_OFFLOAD_EXTRA=0|1      Also steer Unity Background/AsyncRe threads (default: 0)
 *   DUO_A53_OFFLOAD_WINESERVER=0|1 Steer wineserver process to A53 (default: 0)
 *   DUO_A53_OFFLOAD_DEBUG=0|1      Log offloaded threads to stderr (default: 0)
 *
 * Build (ARM64):
 *   aarch64-linux-gnu-gcc -O3 -mcpu=cortex-a73 -shared -fPIC -Wall -Wextra \
 *       toolkit/perf/duo_winetopo.c -o libduo_winetopo.so -ldl -lpthread
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/sysinfo.h>
#include <unistd.h>

/*
 * Direct glibc entry points (same addresses as sysconf/fopen/fopen64 in
 * libc.so.6) — calling these avoids dlsym(RTLD_NEXT, ...) completely,
 * preventing __gnu_cxx::recursive_init_error when co-preloaded with
 * libMangoHud_dlsym.so (whose dlsym hook opens files during C++ static init).
 */
extern long __sysconf(int name);
extern FILE *_IO_fopen(const char *path, const char *mode);
extern int __open(const char *path, int oflag, ...);
extern int __open64(const char *path, int oflag, ...);
extern ssize_t __write(int fd, const void *buf, size_t count);
extern int __close(int fd);

static volatile int g_inited = 0;
static int g_ncpus = 0;
static char g_cpulist[64] = "";

static int g_a53_offload = 1;
static int g_a53_offload_extra = 0;
static int g_a53_offload_wineserver = 0;
static int g_a53_debug = 0;
static cpu_set_t g_a53_mask;
static int g_a53_mask_valid = 0;

static __thread int t_offloaded_a53 = 0;
static __thread int t_comm_fd = -1;
static __thread pid_t t_comm_tid = 0;

static int parse_cpulist_to_set(const char *s, cpu_set_t *out_set) {
    if (out_set) CPU_ZERO(out_set);
    int count = 0;
    const char *p = s;
    while (p && *p) {
        char *end = NULL;
        long a = strtol(p, &end, 10);
        if (end == p) break;
        if (*end == '-') {
            char *end2 = NULL;
            long b = strtol(end + 1, &end2, 10);
            if (end2 == end + 1) break;
            if (b >= a) {
                for (long c = a; c <= b && c < CPU_SETSIZE; c++) {
                    if (c >= 0) {
                        if (out_set) CPU_SET((int)c, out_set);
                        count++;
                    }
                }
            }
            p = end2;
        } else {
            if (a >= 0 && a < CPU_SETSIZE) {
                if (out_set) CPU_SET((int)a, out_set);
                count++;
            }
            p = end;
        }
        if (*p == ',') p++;
    }
    return count;
}

static int env_flag_enabled(const char *name, int default_val) {
    const char *v = getenv(name);
    if (!v || !*v) return default_val;
    if (strcmp(v, "0") == 0 || strcmp(v, "off") == 0 ||
        strcmp(v, "false") == 0 || strcmp(v, "no") == 0) {
        return 0;
    }
    return 1;
}

static int starts_with(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

static int should_offload_a53(const char *name) {
    if (!name || !*name) return 0;

    /* Explicit denylist FIRST: latency-critical GPU/frame/worker threads stay on A73 4-7 */
    if (starts_with(name, "dxvk-submit") ||
        starts_with(name, "dxvk-queue") ||
        starts_with(name, "dxvk-cs") ||
        starts_with(name, "dxvk-frame") ||
        starts_with(name, "Job.Worker") ||
        starts_with(name, "UnityGfx") ||
        starts_with(name, "EmuThread")) {
        return 0;
    }

    /* Conservative allowlist: strictly async non-barrier background helpers */
    if (starts_with(name, "dxvk-shader") ||
        starts_with(name, "shader") ||
        starts_with(name, "disk_cache") ||
        starts_with(name, "gallium") ||
        starts_with(name, "mesa") ||
        starts_with(name, "zstd") ||
        starts_with(name, "wine_audio") ||
        starts_with(name, "wine_pulse") ||
        starts_with(name, "wine_alsa") ||
        starts_with(name, "ALSoft") ||
        starts_with(name, "SDLAudio") ||
        starts_with(name, "Sead") ||
        strcmp(name, "HIDInput") == 0 ||
        starts_with(name, "wine_xinput") ||
        starts_with(name, "wine_mmdevapi")) {
        return 1;
    }

    /* Mesa util_queue threads use "<app_prefix>:disk$0", ":shlo0", ":sh0", ":traceq0" */
    if (strstr(name, ":disk$") != NULL ||
        strstr(name, ":shlo") != NULL ||
        strstr(name, ":sh0") != NULL ||
        strstr(name, ":sh1") != NULL ||
        strstr(name, ":sh2") != NULL ||
        strstr(name, ":sh3") != NULL ||
        strstr(name, ":traceq") != NULL) {
        return 1;
    }

    /* Optional extended allowlist (DUO_A53_OFFLOAD_EXTRA=1) for A/B testing */
    if (g_a53_offload_extra) {
        if (starts_with(name, "Background Job") ||
            starts_with(name, "Loading.Async")) {
            return 1;
        }
    }

    return 0;
}

static void steer_self_to_a53(const char *reason_name) {
    if (!g_a53_offload || !g_a53_mask_valid) return;
    long rc = syscall(SYS_sched_setaffinity, 0, sizeof(g_a53_mask), &g_a53_mask);
    if (rc == 0) {
        t_offloaded_a53 = 1;
        if (g_a53_debug) {
            fprintf(stderr, "[duo_winetopo] A53 offload tid=%ld name='%s'\n",
                    (long)syscall(SYS_gettid), reason_name ? reason_name : "?");
        }
    }
}

static void init_topology(void) {
    if (g_inited) return;

    g_a53_offload = env_flag_enabled("DUO_A53_OFFLOAD", 1);
    g_a53_offload_extra = env_flag_enabled("DUO_A53_OFFLOAD_EXTRA", 0);
    g_a53_offload_wineserver = env_flag_enabled("DUO_A53_OFFLOAD_WINESERVER", 0);
    g_a53_debug = env_flag_enabled("DUO_A53_OFFLOAD_DEBUG", 0);

    const char *a53_cpus = getenv("DUO_A53_OFFLOAD_CPUS");
    if (!a53_cpus || !*a53_cpus) a53_cpus = "0-3";
    g_a53_mask_valid = (parse_cpulist_to_set(a53_cpus, &g_a53_mask) > 0);

    const char *env_list = getenv("DUO_WINE_TOPOLOGY_CPUS");
    if (env_list && *env_list) {
        int n = parse_cpulist_to_set(env_list, NULL);
        if (n > 0 && n <= 64) {
            snprintf(g_cpulist, sizeof(g_cpulist), "%s\n", env_list);
            g_ncpus = n;
            g_inited = 1;
            goto maybe_wineserver;
        }
    }

    cpu_set_t set;
    CPU_ZERO(&set);
    if (syscall(SYS_sched_getaffinity, 0, sizeof(set), &set) >= 0) {
        int n = CPU_COUNT(&set);
        if (n > 0 && n <= 64) {
            /* Format compact CPU list matching Linux sysfs format (e.g. "4-7\n") */
            size_t pos = 0;
            int first = 1;
            for (int c = 0; c < 64; c++) {
                if (!CPU_ISSET(c, &set)) continue;
                int start = c;
                while (c + 1 < 64 && CPU_ISSET(c + 1, &set)) c++;
                if (!first && pos < sizeof(g_cpulist) - 2) g_cpulist[pos++] = ',';
                first = 0;
                if (start == c) {
                    pos += (size_t)snprintf(g_cpulist + pos, sizeof(g_cpulist) - pos, "%d", start);
                } else {
                    pos += (size_t)snprintf(g_cpulist + pos, sizeof(g_cpulist) - pos, "%d-%d", start, c);
                }
            }
            if (pos < sizeof(g_cpulist) - 1) {
                g_cpulist[pos++] = '\n';
                g_cpulist[pos] = '\0';
            }
            g_ncpus = n;
            g_inited = 1;
            goto maybe_wineserver;
        }
    }

    g_ncpus = 4;
    strcpy(g_cpulist, "4-7\n");
    g_inited = 1;

maybe_wineserver:
    if (g_a53_offload && g_a53_offload_wineserver && g_a53_mask_valid) {
        char comm[32] = {0};
        if (syscall(SYS_prctl, PR_GET_NAME, (unsigned long)comm, 0UL, 0UL, 0UL) == 0) {
            if (strcmp(comm, "wineserver") == 0) {
                steer_self_to_a53("wineserver");
            }
        }
    }
}

__attribute__((constructor(101)))
static void winetopo_ctor(void) {
    init_topology();
}

long sysconf(int name) {
    if (!g_inited) init_topology();
    if ((name == _SC_NPROCESSORS_ONLN || name == _SC_NPROCESSORS_CONF) && g_ncpus > 0) {
        return (long)g_ncpus;
    }
    return __sysconf(name);
}

int get_nprocs(void) {
    if (!g_inited) init_topology();
    return g_ncpus > 0 ? g_ncpus : 4;
}

int get_nprocs_conf(void) {
    if (!g_inited) init_topology();
    return g_ncpus > 0 ? g_ncpus : 4;
}

static FILE *maybe_virtual_cpu_file(const char *path, const char *mode) {
    if (!path || !mode || mode[0] != 'r') return NULL;
    if (strcmp(path, "/sys/devices/system/cpu/online") == 0 ||
        strcmp(path, "/sys/devices/system/cpu/present") == 0) {
        size_t len = strlen(g_cpulist);
        if (len > 0) {
            return fmemopen(g_cpulist, len, "r");
        }
    }
    return NULL;
}

FILE *fopen(const char *path, const char *mode) {
    if (!g_inited) init_topology();
    FILE *vf = maybe_virtual_cpu_file(path, mode);
    if (vf) return vf;
    return _IO_fopen(path, mode);
}

FILE *fopen64(const char *path, const char *mode) {
    if (!g_inited) init_topology();
    FILE *vf = maybe_virtual_cpu_file(path, mode);
    if (vf) return vf;
    return _IO_fopen(path, mode);
}

int pthread_setname_np(pthread_t thread, const char *name) {
    if (!g_inited) init_topology();
    if (strlen(name) > 15) return ERANGE;

    if (pthread_equal(thread, pthread_self())) {
        /* Direct kernel prctl — zero dlsym() so MangoHud co-preload cannot recurse */
        if (syscall(SYS_prctl, PR_SET_NAME, (unsigned long)name, 0UL, 0UL, 0UL) != 0) {
            return errno;
        }
        if (g_a53_offload && should_offload_a53(name)) {
            steer_self_to_a53(name);
        }
        return 0;
    }

    typedef int (*real_fn_t)(pthread_t, const char *);
    static real_fn_t real_fn = NULL;
    if (!real_fn) {
        real_fn = (real_fn_t)dlsym(RTLD_NEXT, "pthread_setname_np");
    }
    return real_fn ? real_fn(thread, name) : ENOSYS;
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
    if (rc == 0 && option == PR_SET_NAME && a2 != 0) {
        if (!g_inited) init_topology();
        const char *name = (const char *)a2;
        if (g_a53_offload && should_offload_a53(name)) {
            steer_self_to_a53(name);
        }
    }
    return rc;
}

int sched_setaffinity(pid_t pid, size_t cpusetsize, const cpu_set_t *mask) {
    if (!g_inited) init_topology();
    if (t_offloaded_a53 && g_a53_offload && g_a53_mask_valid &&
        (pid == 0 || pid == (pid_t)syscall(SYS_gettid))) {
        /* Prevent Mesa UTIL_QUEUE_INIT_SET_FULL_THREAD_AFFINITY from pulling disk$0 back onto A73 */
        return (int)syscall(SYS_sched_setaffinity, pid, sizeof(g_a53_mask), &g_a53_mask);
    }
    return (int)syscall(SYS_sched_setaffinity, pid, cpusetsize, mask);
}

int pthread_setaffinity_np(pthread_t thread, size_t cpusetsize, const cpu_set_t *cpuset) {
    if (!g_inited) init_topology();
    if (pthread_equal(thread, pthread_self())) {
        if (t_offloaded_a53 && g_a53_offload && g_a53_mask_valid) {
            if (syscall(SYS_sched_setaffinity, 0, sizeof(g_a53_mask), &g_a53_mask) != 0)
                return errno;
            return 0;
        }
        if (syscall(SYS_sched_setaffinity, 0, cpusetsize, cpuset) != 0)
            return errno;
        return 0;
    }

    typedef int (*real_fn_t)(pthread_t, size_t, const cpu_set_t *);
    static real_fn_t real_fn = NULL;
    if (!real_fn) {
        real_fn = (real_fn_t)dlsym(RTLD_NEXT, "pthread_setaffinity_np");
    }
    return real_fn ? real_fn(thread, cpusetsize, cpuset) : ENOSYS;
}

/*
 * Zero-poll Wine thread-name interception: Wine's ntdll/unix/thread.c sets
 * Windows thread names via open("/proc/<pid>/task/<tid>/comm", O_WRONLY) +
 * write(fd, name, len). Tracking that fd in thread-local storage via direct
 * glibc __open/__write/__close (zero dlsym, 100% MangoHud safe) offloads
 * Sead*, HIDInput, wine_xinput*, and wine_mmdevapi* to LITTLE A53 0-3
 * instantaneously at thread birth, eliminating duosteam-run's 2-second /proc glob loop.
 */
static pid_t parse_proc_task_comm_tid(const char *path) {
    if (!path || path[0] != '/' || path[1] != 'p' || strncmp(path, "/proc/", 6) != 0)
        return 0;
    const char *p = path + 6;
    if (*p < '0' || *p > '9') return 0;
    while (*p >= '0' && *p <= '9') p++;
    if (strncmp(p, "/task/", 6) != 0) return 0;
    p += 6;
    if (*p < '0' || *p > '9') return 0;
    pid_t tid = 0;
    while (*p >= '0' && *p <= '9') {
        tid = tid * 10 + (*p - '0');
        p++;
    }
    if (strcmp(p, "/comm") != 0) return 0;
    return tid;
}

static void steer_tid_to_a53(pid_t tid, const char *reason_name) {
    if (!g_a53_offload || !g_a53_mask_valid || tid <= 0) return;
    long rc = syscall(SYS_sched_setaffinity, tid, sizeof(g_a53_mask), &g_a53_mask);
    if (rc == 0) {
        if (tid == (pid_t)syscall(SYS_gettid)) t_offloaded_a53 = 1;
        if (g_a53_debug) {
            fprintf(stderr, "[duo_winetopo] A53 offload (comm) tid=%ld name='%s'\n",
                    (long)tid, reason_name ? reason_name : "?");
        }
    }
}

int open(const char *path, int oflag, ...) {
    mode_t mode = 0;
    if (oflag & (O_CREAT | O_TMPFILE)) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    int fd = __open(path, oflag, mode);
    if (__builtin_expect(fd >= 0 && ((oflag & O_ACCMODE) != O_RDONLY) &&
                         path[0] == '/' && path[1] == 'p', 0)) {
        pid_t tid = parse_proc_task_comm_tid(path);
        if (tid > 0) {
            t_comm_fd = fd;
            t_comm_tid = tid;
        }
    }
    return fd;
}

int open64(const char *path, int oflag, ...) {
    mode_t mode = 0;
    if (oflag & (O_CREAT | O_TMPFILE)) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    int fd = __open64(path, oflag, mode);
    if (__builtin_expect(fd >= 0 && ((oflag & O_ACCMODE) != O_RDONLY) &&
                         path[0] == '/' && path[1] == 'p', 0)) {
        pid_t tid = parse_proc_task_comm_tid(path);
        if (tid > 0) {
            t_comm_fd = fd;
            t_comm_tid = tid;
        }
    }
    return fd;
}

ssize_t write(int fd, const void *buf, size_t count) {
    ssize_t rc = __write(fd, buf, count);
    if (__builtin_expect(fd >= 0 && fd == t_comm_fd && rc > 0 && buf != NULL, 0)) {
        pid_t tid = t_comm_tid;
        t_comm_fd = -1;
        t_comm_tid = 0;
        if (!g_inited) init_topology();
        char name[32];
        size_t n = count < sizeof(name) - 1 ? count : sizeof(name) - 1;
        memcpy(name, buf, n);
        name[n] = '\0';
        while (n > 0 && (name[n - 1] == '\n' || name[n - 1] == '\r' || name[n - 1] == '\0')) {
            name[--n] = '\0';
        }
        if (g_a53_offload && should_offload_a53(name)) {
            steer_tid_to_a53(tid, name);
        }
    }
    return rc;
}

int close(int fd) {
    if (__builtin_expect(fd >= 0 && fd == t_comm_fd, 0)) {
        t_comm_fd = -1;
        t_comm_tid = 0;
    }
    return __close(fd);
}
