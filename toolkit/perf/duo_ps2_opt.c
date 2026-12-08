// duo_ps2_opt.c: Lightweight SM6125 LD_PRELOAD helper for ARMSX2 3.0.1 & Play! (PS2).
// - Applies 2 MiB THP (MADV_HUGEPAGE) to large anonymous mmap/mprotect JIT code caches and PS2
//   emulated RAM arenas (ARMSX2 285 MiB data_area + 305 MiB code_area; Play! EE/VU JIT + RAM).
// - Offloads AudioStretch/Cubeb/PipeWire/SDL/CDVD/DBus background threads to LITTLE A53 cpu0-3
//   so Cortex-A73 cpu4-7 stay 100% dedicated to EE (4), MTVU (5), GS (6), and GS back/shaders (7).
// - Applies 1 us PR_SET_TIMERSLACK to EE CPU Thread & GS thread for sub-millisecond frame pacing.
// - Individually toggleable via DUO_PS2_THP=0, DUO_PS2_THREAD_PIN=0, DUO_PS2_TIMERSLACK=0.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>

static int env_enabled(const char *key, int defv) {
    const char *e = getenv(key);
    if (!e || !*e)
        return defv;
    return e[0] != '0';
}

static void apply_pin_by_name(pthread_t tid, const char *name) {
    if (!name)
        return;
    if (env_enabled("DUO_PS2_TIMERSLACK", 1)) {
        if (strcmp(name, "CPU Thread") == 0 || strcmp(name, "GS") == 0) {
            prctl(PR_SET_TIMERSLACK, 1UL, 0, 0, 0);
        }
    }
    if (!env_enabled("DUO_PS2_THREAD_PIN", 1))
        return;

    cpu_set_t set;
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
        if ((flags & MAP_ANONYMOUS) && length >= (4u << 20) && length <= (512u << 20)) {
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
