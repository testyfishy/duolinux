// duo_dolphin_opt.c: Lightweight SM6125 LD_PRELOAD helper for Dolphin (GC/Wii).
// - Pins Dolphin "CPU thread" -> Cortex-A73 cpu4 (+ 1 us PR_SET_TIMERSLACK),
//   "Video thread" -> Cortex-A73 cpu5, AsyncShader/DSP/VK submission/Emuthread -> A73 cpu6-7,
//   and audio/hotkey/IO threads -> LITTLE A53 cpu0-3.
// - Applies MADV_HUGEPAGE (2 MiB THP) to >=2 MiB PROT_EXEC JIT code cache mappings
//   AND >=8 MiB RW emulated RAM (MEM1/MEM2) mappings (cuts Cortex-A73 Fastmem DTLB misses).
// - Individually toggleable via DUO_DOLPHIN_THREAD_PIN=0, DUO_DOLPHIN_JIT_THP=0,
//   DUO_DOLPHIN_RAM_THP=0, and DUO_DOLPHIN_TIMERSLACK=0.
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
    if (!env_enabled("DUO_DOLPHIN_THREAD_PIN", 1) || !name)
        return;
    cpu_set_t set;
    CPU_ZERO(&set);
    if (strcmp(name, "CPU thread") == 0) {
        CPU_SET(4, &set);
        if (env_enabled("DUO_DOLPHIN_TIMERSLACK", 1)) {
            prctl(PR_SET_TIMERSLACK, 1UL, 0, 0, 0);
        }
    } else if (strcmp(name, "Video thread") == 0) {
        CPU_SET(5, &set);
    } else if (strncmp(name, "AsyncShader", 11) == 0 || strncmp(name, "DSP", 3) == 0 ||
               strncmp(name, "VK submission", 13) == 0 || strncmp(name, "Emuthread", 9) == 0) {
        CPU_SET(6, &set);
        CPU_SET(7, &set);
    } else if (strncmp(name, "threaded-ml", 11) == 0 || strncmp(name, "Hotkey", 6) == 0 ||
               strncmp(name, "DVD", 3) == 0 || strncmp(name, "Audio", 5) == 0 ||
               strncmp(name, "Cubeb", 5) == 0 || strncmp(name, "Pulse", 5) == 0) {
        for (int c = 0; c <= 3; ++c)
            CPU_SET(c, &set);
    } else {
        return;
    }
    pthread_setaffinity_np(tid, sizeof(set), &set);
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
    if (p != MAP_FAILED) {
        if (env_enabled("DUO_DOLPHIN_JIT_THP", 1) && (prot & PROT_EXEC) && length >= (2u << 20)) {
            madvise(p, length, MADV_HUGEPAGE);
        } else if (env_enabled("DUO_DOLPHIN_RAM_THP", 1) && (prot & PROT_WRITE) &&
                   !(prot & PROT_EXEC) && length >= (8u << 20) && length <= (256u << 20)) {
            madvise(p, length, MADV_HUGEPAGE);
        }
    }
    return p;
}
