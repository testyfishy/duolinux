// duo_ps2_opt_v2.c: SM6125 LD_PRELOAD helper for ARMSX2 3.0.1 & Play! (PS2).
// - Applies 2 MiB THP (MADV_HUGEPAGE) to large anonymous mmap/mprotect arenas (>= 2 MiB).
// - Offloads AudioStretch/Cubeb/PipeWire/SDL/CDVD/DBus background threads to LITTLE A53 cpu0-3.
// - Applies 1 us PR_SET_TIMERSLACK to CPU Thread, GS, GS Back, and IOP for low-jitter pacing.
// - Supports env-controlled 4-core A73 topology offload:
//     DUO_PS2_IOP_CPU=<cpulist>       (e.g. "7", "5", "5,7" -> overrides ARMSX2 SlowCoresMask 0x0f!)
//     DUO_PS2_VKSUBMIT_CPU=<cpulist>  (e.g. "7", "5" -> pins Mesa Turnip vk_queue_submit_thread off GS@6!)
//     DUO_PS2_GSBACK_CPU=<cpulist>    (e.g. "7")
//     DUO_PS2_GS_CPU=<cpulist>        (e.g. "6")
//     DUO_PS2_EE_CPU=<cpulist>        (e.g. "4")
//     DUO_PS2_MTVU_CPU=<cpulist>      (e.g. "5")
#define _GNU_SOURCE
#include <dlfcn.h>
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
#include <sys/syscall.h>
#include <unistd.h>

static int env_enabled(const char *key, int defv) {
    const char *e = getenv(key);
    if (!e || !*e)
        return defv;
    return e[0] != '0';
}

static int parse_cpulist(const char *spec, cpu_set_t *set) {
    if (!spec || !*spec)
        return 0;
    CPU_ZERO(set);
    int count = 0;
    const char *p = spec;
    while (*p) {
        char *end = NULL;
        long a = strtol(p, &end, 10);
        if (end == p)
            break;
        long b = a;
        if (*end == '-') {
            p = end + 1;
            b = strtol(p, &end, 10);
            if (end == p)
                break;
        }
        if (a < 0) a = 0;
        if (b > 7) b = 7;
        for (long c = a; c <= b; ++c) {
            CPU_SET((int)c, set);
            count++;
        }
        p = end;
        if (*p == ',')
            p++;
    }
    return count > 0;
}

static int lookup_override_mask(const char *name, cpu_set_t *set) {
    if (!name || !*name)
        return 0;
    const char *spec = NULL;
    if (strcmp(name, "IOP") == 0) {
        spec = getenv("DUO_PS2_IOP_CPU");
    } else if (strcmp(name, "GS Back") == 0) {
        spec = getenv("DUO_PS2_GSBACK_CPU");
    } else if (strcmp(name, "GS") == 0) {
        spec = getenv("DUO_PS2_GS_CPU");
    } else if (strcmp(name, "CPU Thread") == 0) {
        spec = getenv("DUO_PS2_EE_CPU");
    } else if (strcmp(name, "MTVU") == 0) {
        spec = getenv("DUO_PS2_MTVU_CPU");
    } else if (strncmp(name, "vk-submit", 9) == 0) {
        spec = getenv("DUO_PS2_VKSUBMIT_CPU");
    }
    if (spec && *spec) {
        return parse_cpulist(spec, set);
    }
    return 0;
}

static int read_tid_comm(pid_t tid, char *buf, size_t bufsz) {
    char path[64];
    if (tid == 0)
        snprintf(path, sizeof(path), "/proc/thread-self/comm");
    else
        snprintf(path, sizeof(path), "/proc/self/task/%d/comm", (int)tid);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, buf, bufsz - 1);
    close(fd);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = '\0';
    return n > 0;
}

static int (*get_real_sched_setaffinity(void))(pid_t, size_t, const cpu_set_t *) {
    static int (*real_fn)(pid_t, size_t, const cpu_set_t *) = NULL;
    if (!real_fn)
        real_fn = dlsym(RTLD_NEXT, "sched_setaffinity");
    return real_fn;
}

static void apply_pin_by_name(pthread_t tid, const char *name) {
    if (!name)
        return;
    if (env_enabled("DUO_PS2_TIMERSLACK", 1)) {
        if (strcmp(name, "CPU Thread") == 0 || strcmp(name, "GS") == 0 ||
            strcmp(name, "GS Back") == 0 || strcmp(name, "IOP") == 0) {
            prctl(PR_SET_TIMERSLACK, 1UL, 0, 0, 0);
        }
    }
    if (!env_enabled("DUO_PS2_THREAD_PIN", 1))
        return;

    cpu_set_t set;
    if (lookup_override_mask(name, &set)) {
        pthread_setaffinity_np(tid, sizeof(set), &set);
        return;
    }

    CPU_ZERO(&set);
    if (strncmp(name, "AudioStretch", 12) == 0 ||
        strncmp(name, "threaded-ml", 11) == 0 ||
        strncmp(name, "Cubeb", 5) == 0 ||
        strncmp(name, "Pulse", 5) == 0 ||
        strncmp(name, "SDLAudio", 8) == 0 ||
        strncmp(name, "PipeWire", 8) == 0 ||
        strncmp(name, "pw-", 3) == 0 ||
        strncmp(name, "CDVD", 4) == 0 ||
        strncmp(name, "QDBus", 5) == 0 ||
        strncmp(name, "ALSA", 4) == 0) {
        for (int c = 0; c <= 3; ++c)
            CPU_SET(c, &set);
        pthread_setaffinity_np(tid, sizeof(set), &set);
    }
}

int sched_setaffinity(pid_t pid, size_t cpusetsize, const cpu_set_t *mask) {
    int (*real_fn)(pid_t, size_t, const cpu_set_t *) = get_real_sched_setaffinity();
    if (!real_fn)
        return -1;
    if (env_enabled("DUO_PS2_THREAD_PIN", 1)) {
        char comm[32];
        if (read_tid_comm(pid, comm, sizeof(comm))) {
            cpu_set_t ov;
            if (lookup_override_mask(comm, &ov)) {
                return real_fn(pid, sizeof(ov), &ov);
            }
        }
    }
    return real_fn(pid, cpusetsize, mask);
}

struct vk_submit_trampoline_arg {
    void *(*real_start)(void *);
    void *real_arg;
    cpu_set_t mask;
};

static void *vk_submit_trampoline(void *p) {
    struct vk_submit_trampoline_arg *a = (struct vk_submit_trampoline_arg *)p;
    void *(*fn)(void *) = a->real_start;
    void *arg = a->real_arg;
    cpu_set_t mask = a->mask;
    free(a);
    prctl(PR_SET_NAME, (unsigned long)"vk-submit", 0, 0, 0);
    int (*real_sa)(pid_t, size_t, const cpu_set_t *) = get_real_sched_setaffinity();
    if (real_sa)
        real_sa(0, sizeof(mask), &mask);
    if (env_enabled("DUO_PS2_TIMERSLACK", 1))
        prctl(PR_SET_TIMERSLACK, 1UL, 0, 0, 0);
    return fn(arg);
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start_routine)(void *), void *arg) {
    static int (*real_pc)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *) = NULL;
    if (!real_pc)
        real_pc = dlsym(RTLD_NEXT, "pthread_create");
    if (env_enabled("DUO_PS2_THREAD_PIN", 1)) {
        const char *spec = getenv("DUO_PS2_VKSUBMIT_CPU");
        if (spec && *spec) {
            Dl_info info;
            if (dladdr((void *)start_routine, &info) && info.dli_fname &&
                strstr(info.dli_fname, "libvulkan_freedreno") != NULL) {
                cpu_set_t mask;
                if (parse_cpulist(spec, &mask)) {
                    struct vk_submit_trampoline_arg *ta = malloc(sizeof(*ta));
                    if (ta) {
                        ta->real_start = start_routine;
                        ta->real_arg = arg;
                        ta->mask = mask;
                        return real_pc(thread, attr, vk_submit_trampoline, ta);
                    }
                }
            }
        }
    }
    return real_pc(thread, attr, start_routine, arg);
}

int pthread_setname_np(pthread_t thread, const char *name) {
    static int (*real_fn)(pthread_t, const char *) = NULL;
    if (!real_fn)
        real_fn = dlsym(RTLD_NEXT, "pthread_setname_np");
    int rc = real_fn ? real_fn(thread, name) : 0;
    apply_pin_by_name(thread, name);
    return rc;
}

int prctl(int option, ...) {
    static int (*real_prctl)(int, unsigned long, unsigned long, unsigned long, unsigned long) = NULL;
    if (!real_prctl)
        real_prctl = dlsym(RTLD_NEXT, "prctl");
    va_list ap;
    va_start(ap, option);
    unsigned long a2 = va_arg(ap, unsigned long);
    unsigned long a3 = va_arg(ap, unsigned long);
    unsigned long a4 = va_arg(ap, unsigned long);
    unsigned long a5 = va_arg(ap, unsigned long);
    va_end(ap);
    int rc = real_prctl(option, a2, a3, a4, a5);
    if (option == PR_SET_NAME && a2) {
        apply_pin_by_name(pthread_self(), (const char *)a2);
    }
    return rc;
}

void *mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offset) {
    static void *(*real_mmap)(void *, size_t, int, int, int, off_t) = NULL;
    if (!real_mmap)
        real_mmap = dlsym(RTLD_NEXT, "mmap");
    void *p = real_mmap(addr, length, prot, flags, fd, offset);
    if (p != MAP_FAILED && env_enabled("DUO_PS2_THP", 1)) {
        if ((flags & MAP_ANONYMOUS) && length >= (2u << 20) && length <= (512u << 20)) {
            madvise(p, length, MADV_HUGEPAGE);
        }
    }
    return p;
}

int mprotect(void *addr, size_t len, int prot) {
    static int (*real_mprotect)(void *, size_t, int) = NULL;
    if (!real_mprotect)
        real_mprotect = dlsym(RTLD_NEXT, "mprotect");
    int rc = real_mprotect(addr, len, prot);
    if (rc == 0 && env_enabled("DUO_PS2_THP", 1)) {
        if ((prot & (PROT_EXEC | PROT_WRITE)) && len >= (2u << 20) && len <= (512u << 20)) {
            madvise(addr, len, MADV_HUGEPAGE);
        }
    }
    return rc;
}
