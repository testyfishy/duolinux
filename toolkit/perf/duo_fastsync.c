/*
 * toolkit/perf/duo_fastsync.c
 *
 * N4-1: Adaptive CNTVCT_EL0-bounded spin-before-futex LD_PRELOAD micro-shim
 * tailored to SM6125 (Cortex-A73 ARMv8.0-A + Spectre v2 EL3 SMC ~28.8 us
 * syscall cliff).
 *
 * Short-lived mutex contention (0.5-6 us) otherwise triggers an immediate
 * futex(FUTEX_WAIT_PRIVATE) + futex(FUTEX_WAKE_PRIVATE) roundtrip (~58 us).
 * This shim intercepts pthread_mutex_lock() for standard private non-robust
 * normal/adaptive mutexes ONLY (preserving 100% POSIX semantics for recursive,
 * errorcheck, robust, PI/PP, and process-shared mutexes) and performs a tight
 * CNTVCT_EL0-bounded test-and-test-and-set spin (default 8 us) before falling
 * back to glibc pthread_mutex_lock() so long waits burn zero CPU.
 *
 * Runtime controls (optional):
 *   DUO_FASTSYNC_SPIN_US=<int>     Max spin duration in microseconds (default: 8; 0 disables)
 *   DUO_FASTSYNC_MODE=wfe|yield|adaptive
 *       wfe      (default): CNTVCT_EL0-bounded LDAXR + WFE monitor-wait (lowest power, best SM6125 gain)
 *       yield             : CNTVCT_EL0-bounded TTAS + ARM64 YIELD
 *       adaptive          : promote default pthread_mutex_init() to PTHREAD_MUTEX_ADAPTIVE_NP
 *
 * Build (ARM64):
 *   aarch64-linux-gnu-gcc -O3 -mcpu=cortex-a73 -shared -fPIC -Wall -Wextra \
 *       toolkit/perf/duo_fastsync.c -o libduo_fastsync.so -ldl -pthread
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef int (*mutex_lock_fn)(pthread_mutex_t *);
typedef int (*mutex_trylock_fn)(pthread_mutex_t *);
typedef int (*mutex_init_fn)(pthread_mutex_t *, const pthread_mutexattr_t *);

static mutex_lock_fn g_real_lock = NULL;
static mutex_trylock_fn g_real_trylock = NULL;
static mutex_init_fn g_real_init = NULL;

enum fastsync_mode {
    MODE_YIELD = 0,
    MODE_WFE = 1,
    MODE_ADAPTIVE = 2,
};

static uint64_t g_spin_ticks = 0;
static int g_mode = MODE_WFE;
static atomic_int g_ready = 0;

static inline uint64_t read_cntvct(void) {
#if defined(__aarch64__)
    uint64_t v;
    __asm__ __volatile__("mrs %0, cntvct_el0" : "=r"(v));
    return v;
#else
    return 0;
#endif
}

static inline uint64_t read_cntfrq(void) {
#if defined(__aarch64__)
    uint64_t v;
    __asm__ __volatile__("mrs %0, cntfrq_el0" : "=r"(v));
    return v;
#else
    return 1000000ULL;
#endif
}

static void fastsync_resolve(void) {
    if (atomic_load_explicit(&g_ready, memory_order_acquire) == 2) {
        return;
    }
    int expected = 0;
    if (!atomic_compare_exchange_strong(&g_ready, &expected, 1)) {
        while (atomic_load_explicit(&g_ready, memory_order_acquire) != 2) {
#if defined(__aarch64__)
            __asm__ __volatile__("yield" ::: "memory");
#endif
        }
        return;
    }

    g_real_lock = (mutex_lock_fn)dlsym(RTLD_NEXT, "pthread_mutex_lock");
    g_real_trylock = (mutex_trylock_fn)dlsym(RTLD_NEXT, "pthread_mutex_trylock");
    g_real_init = (mutex_init_fn)dlsym(RTLD_NEXT, "pthread_mutex_init");

    long spin_us = 8;
    const char *env_us = getenv("DUO_FASTSYNC_SPIN_US");
    if (env_us && *env_us) {
        char *end = NULL;
        long v = strtol(env_us, &end, 10);
        if (end != env_us && v >= 0 && v <= 500) {
            spin_us = v;
        }
    }

    const char *env_mode = getenv("DUO_FASTSYNC_MODE");
    if (env_mode && *env_mode) {
        if (strcmp(env_mode, "yield") == 0) {
            g_mode = MODE_YIELD;
        } else if (strcmp(env_mode, "adaptive") == 0) {
            g_mode = MODE_ADAPTIVE;
        } else {
            g_mode = MODE_WFE;
        }
    }

    uint64_t freq = read_cntfrq();
    if (freq == 0) {
        freq = 19200000ULL; /* SM6125 default 19.2 MHz arch timer */
    }
    g_spin_ticks = (uint64_t)spin_us * freq / 1000000ULL;

    atomic_store_explicit(&g_ready, 2, memory_order_release);
}

__attribute__((constructor(101)))
static void fastsync_ctor(void) {
    fastsync_resolve();
}

static inline int is_spin_safe_mutex(const pthread_mutex_t *mutex) {
    /*
     * On glibc (Linux AArch64), mutex->__data.__kind encodes:
     *   0 (PTHREAD_MUTEX_TIMED_NP / DEFAULT)
     *   3 (PTHREAD_MUTEX_ADAPTIVE_NP)
     * Process-shared (0x80), robust (0x10), PI (0x20), PP (0x40),
     * recursive (1), and errorcheck (2) all have different __kind values.
     * Requiring exact equality to TIMED_NP or ADAPTIVE_NP guarantees
     * 100% POSIX semantics for all special mutex types.
     */
    int kind = mutex->__data.__kind;
    return (kind == PTHREAD_MUTEX_TIMED_NP || kind == PTHREAD_MUTEX_ADAPTIVE_NP);
}

int pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr) {
    if (__builtin_expect(atomic_load_explicit(&g_ready, memory_order_acquire) != 2, 0)) {
        fastsync_resolve();
    }
    if (g_mode == MODE_ADAPTIVE && attr == NULL) {
        pthread_mutexattr_t a;
        if (pthread_mutexattr_init(&a) == 0) {
            pthread_mutexattr_settype(&a, PTHREAD_MUTEX_ADAPTIVE_NP);
            int rc = g_real_init(mutex, &a);
            pthread_mutexattr_destroy(&a);
            return rc;
        }
    }
    return g_real_init(mutex, attr);
}

int pthread_mutex_lock(pthread_mutex_t *mutex) {
    if (__builtin_expect(atomic_load_explicit(&g_ready, memory_order_acquire) != 2, 0)) {
        fastsync_resolve();
    }

    if (__builtin_expect(g_mode == MODE_ADAPTIVE || g_spin_ticks == 0 || !is_spin_safe_mutex(mutex), 0)) {
        return g_real_lock(mutex);
    }

    /* Fast path: uncontended acquire */
    int rc = g_real_trylock(mutex);
    if (__builtin_expect(rc != EBUSY, 1)) {
        return rc;
    }

    /* Contended path: CNTVCT_EL0-bounded TTAS spin before futex_wait */
    const uint64_t deadline = read_cntvct() + g_spin_ticks;
    volatile int *lock_word = &mutex->__data.__lock;

    for (;;) {
#if defined(__aarch64__)
        if (g_mode == MODE_WFE) {
            int val;
            __asm__ __volatile__(
                "ldaxr %w0, [%1]\n"
                : "=&r"(val)
                : "r"(lock_word)
                : "memory"
            );
            if (val != 0) {
                __asm__ __volatile__("wfe" ::: "memory");
            } else {
                __asm__ __volatile__("clrex" ::: "memory");
            }
        } else {
            /* Read-only TTAS backoff avoids cache-line ping-pong */
            for (int k = 0; k < 16; k++) {
                if (__atomic_load_n(lock_word, __ATOMIC_RELAXED) == 0) {
                    break;
                }
                __asm__ __volatile__("yield" ::: "memory");
            }
        }
#endif
        if (__atomic_load_n(lock_word, __ATOMIC_RELAXED) == 0) {
            rc = g_real_trylock(mutex);
            if (rc != EBUSY) {
                return rc;
            }
        }

        if (read_cntvct() >= deadline) {
            break;
        }
    }

    return g_real_lock(mutex);
}
