/*
 * toolkit/bench/cpu_microbench.c
 *
 * Self-contained, zero-dependency 5-stage CPU microbenchmark suite for
 * Retroid Pocket Duo Lite (SM6125: 4x Cortex-A73 CPUs 4-7, 4x Cortex-A53 CPUs 0-3).
 *
 * Also supports `--stage box64` when cross-compiled to x86_64 ELF to measure
 * Box64 dynarec translation efficiency on the exact same Stage 1 compute kernels.
 *
 * Native ARM64 build:
 *   gcc -std=gnu11 -O3 -mcpu=cortex-a73 -Wall -Wextra -pthread \
 *       toolkit/bench/cpu_microbench.c -o cpu_microbench_arm64 -lm
 *
 * Box64 x86_64 build:
 *   x86_64-linux-gnu-gcc -std=gnu11 -O3 -msse2 -Wall -Wextra -pthread \
 *       toolkit/bench/cpu_microbench.c -o cpu_microbench_x86_64 -lm
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/futex.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#if defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#endif
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

/* ---- Global sink to defeat dead-code elimination ---- */
static volatile uint64_t g_sink_u64 = 0;
static volatile double g_sink_f64 = 0.0;

/* ---- Target A73 CPU topology ---- */
static int g_cpus[4] = {4, 5, 6, 7};
static int g_num_cpus = 4;
static int g_idle_cpu = 0;
static const char *g_policy_dir = "/sys/devices/system/cpu/cpufreq/policy4";

static inline uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void pin_to_cpu(int cpu) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    (void)sched_setaffinity(0, sizeof(set), &set);
}

static void pin_to_cluster(void) {
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int i = 0; i < g_num_cpus; i++) {
        CPU_SET(g_cpus[i], &set);
    }
    (void)sched_setaffinity(0, sizeof(set), &set);
}

static void get_thread_csw(long *vcsw, long *ivcsw) {
    struct rusage ru;
    if (getrusage(RUSAGE_THREAD, &ru) == 0) {
        if (vcsw) *vcsw = ru.ru_nvcsw;
        if (ivcsw) *ivcsw = ru.ru_nivcsw;
    } else {
        if (vcsw) *vcsw = 0;
        if (ivcsw) *ivcsw = 0;
    }
}

static inline uint64_t xorshift64(uint64_t *s) {
    uint64_t x = *s;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *s = x;
    return x * 0x2545F4914F6CDD1DULL;
}

static int cmp_double(const void *a, const void *b) {
    double da = *(const double *)a;
    double db = *(const double *)b;
    return (da > db) - (da < db);
}

static long read_sysfs_long(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    char buf[64];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = '\0';
    return strtol(buf, NULL, 10);
}

/* ============================================================================
 * STAGE 1: Cache Hierarchy, TLB & Core IPC (A73 4-7)
 * ============================================================================ */

static double run_ptr_chase(size_t bytes, uint64_t steps, bool use_madv_hugepage) {
    pin_to_cpu(g_cpus[0]);

    const size_t stride = 64; /* 64-byte cache line */
    size_t n_lines = bytes / stride;
    if (n_lines < 16) n_lines = 16;

    void *buf = mmap(NULL, bytes, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (buf == MAP_FAILED) return -1.0;

    if (use_madv_hugepage) {
#ifdef MADV_HUGEPAGE
        (void)madvise(buf, bytes, MADV_HUGEPAGE);
#endif
    }

    /* Sattolo cyclic permutation over all cache lines -> single full cycle */
    uint32_t *perm = (uint32_t *)malloc(n_lines * sizeof(uint32_t));
    if (!perm) {
        munmap(buf, bytes);
        return -1.0;
    }
    for (size_t i = 0; i < n_lines; i++) perm[i] = (uint32_t)i;

    uint64_t rng = 0x9E3779B97F4A7C15ULL ^ (uint64_t)bytes;
    for (size_t i = n_lines - 1; i > 0; i--) {
        size_t j = (size_t)(xorshift64(&rng) % i); /* Sattolo: [0, i-1] */
        uint32_t tmp = perm[i];
        perm[i] = perm[j];
        perm[j] = tmp;
    }

    /* Populate pointer chain in mmap buffer (faults in all pages) */
    uint8_t *base = (uint8_t *)buf;
    for (size_t i = 0; i < n_lines; i++) {
        void **slot = (void **)(base + i * stride);
        *slot = (void *)(base + (size_t)perm[i] * stride);
    }
    free(perm);

    /* Warmup: ramp CPU clock & warm working set */
    void **p = (void **)base;
    for (uint64_t i = 0; i < 100000; i++) {
        p = (void **)(*p);
    }

    uint64_t iters = steps / 8;
    uint64_t t0 = now_ns();
    for (uint64_t i = 0; i < iters; i++) {
        p = (void **)(*p);
        p = (void **)(*p);
        p = (void **)(*p);
        p = (void **)(*p);
        p = (void **)(*p);
        p = (void **)(*p);
        p = (void **)(*p);
        p = (void **)(*p);
    }
    uint64_t t1 = now_ns();

    g_sink_u64 ^= (uint64_t)(uintptr_t)p;
    munmap(buf, bytes);
    return (double)(t1 - t0) / (double)(iters * 8);
}

/* Stage 1 Compute Kernels */
typedef struct {
    int tid;
    int cpu;
    int n_threads;
    pthread_barrier_t *bar;
    uint64_t int_iters;
    uint64_t fp_iters;
    size_t crc_bytes;
    int sgemm_reps;
    double elapsed_ms;
} compute_arg_t;

static void *worker_int_alu(void *vp) {
    compute_arg_t *a = (compute_arg_t *)vp;
    pin_to_cpu(a->cpu);
    pthread_barrier_wait(a->bar);

    uint64_t t0 = now_ns();
    uint64_t x0 = 0x123456789ABCDEF0ULL + (uint64_t)a->tid;
    uint64_t x1 = 0x0FEDCBA987654321ULL ^ (uint64_t)a->tid;
    uint64_t x2 = 0xA5A5A5A55A5A5A5AULL + (uint64_t)(a->tid * 17);
    uint64_t x3 = 0x3C3C3C3CC3C3C3C3ULL ^ (uint64_t)(a->tid * 31);

    uint64_t n = a->int_iters;
    for (uint64_t i = 0; i < n; i++) {
        x0 = (x0 * 6364136223846793005ULL) + 1442695040888963407ULL;
        x1 ^= (x1 << 13) ^ ((x1 >> 7) + x0);
        x2 = ((x2 << 19) | (x2 >> 45)) + (x1 ^ 0x9E3779B97F4A7C15ULL);
        x3 = (x3 + x2) ^ (x3 >> 11);
    }
    uint64_t t1 = now_ns();
    g_sink_u64 ^= (x0 ^ x1 ^ x2 ^ x3);
    a->elapsed_ms = (double)(t1 - t0) / 1e6;
    return NULL;
}

static void *worker_fp32_simd(void *vp) {
    compute_arg_t *a = (compute_arg_t *)vp;
    pin_to_cpu(a->cpu);
    pthread_barrier_wait(a->bar);

    uint64_t t0 = now_ns();
    uint64_t n = a->fp_iters;

#if defined(__ARM_NEON)
    float32x4_t v0 = vdupq_n_f32(1.00001f + 0.001f * a->tid);
    float32x4_t v1 = vdupq_n_f32(0.99999f);
    float32x4_t v2 = vdupq_n_f32(1.00002f);
    float32x4_t v3 = vdupq_n_f32(0.99998f);
    float32x4_t m0 = vdupq_n_f32(0.9999991f);
    float32x4_t m1 = vdupq_n_f32(1.0000007f);
    float32x4_t c0 = vdupq_n_f32(0.0000013f);
    float32x4_t c1 = vdupq_n_f32(-0.0000011f);
    for (uint64_t i = 0; i < n; i++) {
        /* 8 FMAs * 4 lanes * 2 FLOPs = 64 FLOPs per iteration */
        v0 = vfmaq_f32(c0, v0, m0);
        v1 = vfmaq_f32(c1, v1, m1);
        v2 = vfmaq_f32(c0, v2, m0);
        v3 = vfmaq_f32(c1, v3, m1);
        v0 = vfmaq_f32(v2, v0, m1);
        v1 = vfmaq_f32(v3, v1, m0);
        v2 = vfmaq_f32(c1, v2, m1);
        v3 = vfmaq_f32(c0, v3, m0);
    }
    float32x4_t sum = vaddq_f32(vaddq_f32(v0, v1), vaddq_f32(v2, v3));
    float out[4];
    vst1q_f32(out, sum);
    g_sink_f64 += (double)(out[0] + out[1] + out[2] + out[3]);
#elif defined(__SSE2__)
    __m128 v0 = _mm_set1_ps(1.00001f + 0.001f * a->tid);
    __m128 v1 = _mm_set1_ps(0.99999f);
    __m128 v2 = _mm_set1_ps(1.00002f);
    __m128 v3 = _mm_set1_ps(0.99998f);
    __m128 m0 = _mm_set1_ps(0.9999991f);
    __m128 m1 = _mm_set1_ps(1.0000007f);
    __m128 c0 = _mm_set1_ps(0.0000013f);
    __m128 c1 = _mm_set1_ps(-0.0000011f);
    for (uint64_t i = 0; i < n; i++) {
        /* 8 mul+add * 4 lanes * 2 FLOPs = 64 FLOPs per iteration */
        v0 = _mm_add_ps(_mm_mul_ps(v0, m0), c0);
        v1 = _mm_add_ps(_mm_mul_ps(v1, m1), c1);
        v2 = _mm_add_ps(_mm_mul_ps(v2, m0), c0);
        v3 = _mm_add_ps(_mm_mul_ps(v3, m1), c1);
        v0 = _mm_add_ps(_mm_mul_ps(v0, m1), v2);
        v1 = _mm_add_ps(_mm_mul_ps(v1, m0), v3);
        v2 = _mm_add_ps(_mm_mul_ps(v2, m1), c1);
        v3 = _mm_add_ps(_mm_mul_ps(v3, m0), c0);
    }
    __m128 sum = _mm_add_ps(_mm_add_ps(v0, v1), _mm_add_ps(v2, v3));
    float out[4];
    _mm_storeu_ps(out, sum);
    g_sink_f64 += (double)(out[0] + out[1] + out[2] + out[3]);
#else
    float f0 = 1.0f, f1 = 1.0f, f2 = 1.0f, f3 = 1.0f;
    for (uint64_t i = 0; i < n * 4; i++) {
        f0 = f0 * 0.9999991f + 0.0000013f;
        f1 = f1 * 1.0000007f - 0.0000011f;
        f2 = f2 * 0.9999991f + f0;
        f3 = f3 * 1.0000007f + f1;
    }
    g_sink_f64 += (double)(f0 + f1 + f2 + f3);
#endif

    uint64_t t1 = now_ns();
    a->elapsed_ms = (double)(t1 - t0) / 1e6;
    return NULL;
}

static uint32_t g_crc32_tab[256];
static void init_crc32_table(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) {
            c = (c & 1) ? (0x82F63B78U ^ (c >> 1)) : (c >> 1);
        }
        g_crc32_tab[i] = c;
    }
}

static void *worker_crc32_arx(void *vp) {
    compute_arg_t *a = (compute_arg_t *)vp;
    pin_to_cpu(a->cpu);

    size_t sz = a->crc_bytes;
    uint8_t *buf = (uint8_t *)aligned_alloc(64, sz);
    if (!buf) return NULL;
    for (size_t i = 0; i < sz; i++) buf[i] = (uint8_t)((i * 131 + a->tid * 17) & 0xFF);

    pthread_barrier_wait(a->bar);
    uint64_t t0 = now_ns();

    uint32_t crc = 0xFFFFFFFFU ^ (uint32_t)a->tid;
#if defined(__ARM_FEATURE_CRC32)
    const uint64_t *p64 = (const uint64_t *)buf;
    size_t n64 = sz / 8;
#endif

    /* 4 passes of CRC32 over buffer + 1 pass of SHA/ChaCha-style ARX mix */
    for (int pass = 0; pass < 4; pass++) {
#if defined(__ARM_FEATURE_CRC32)
        for (size_t i = 0; i < n64; i++) {
            crc = __crc32cd(crc, p64[i]);
        }
#else
        for (size_t i = 0; i < sz; i++) {
            crc = g_crc32_tab[(crc ^ buf[i]) & 0xFFU] ^ (crc >> 8);
        }
#endif
    }

    uint32_t s0 = crc, s1 = 0x6A09E667U, s2 = 0xBB67AE85U, s3 = 0x3C6EF372U;
    const uint32_t *p32 = (const uint32_t *)buf;
    size_t n32 = sz / 4;
    for (size_t i = 0; i < n32; i += 4) {
        s0 += p32[i];     s3 ^= s0; s3 = (s3 << 16) | (s3 >> 16);
        s2 += s3 + p32[i+1]; s1 ^= s2; s1 = (s1 << 12) | (s1 >> 20);
        s0 += s1 + p32[i+2]; s3 ^= s0; s3 = (s3 << 8)  | (s3 >> 24);
        s2 += s3 + p32[i+3]; s1 ^= s2; s1 = (s1 << 7)  | (s1 >> 25);
    }

    uint64_t t1 = now_ns();
    g_sink_u64 ^= ((uint64_t)(s0 ^ s1 ^ s2 ^ s3) << 32) | crc;
    free(buf);
    a->elapsed_ms = (double)(t1 - t0) / 1e6;
    return NULL;
}

static void *worker_sgemm_128(void *vp) {
    compute_arg_t *a = (compute_arg_t *)vp;
    pin_to_cpu(a->cpu);

    const int N = 128;
    float *A = (float *)aligned_alloc(64, (size_t)N * N * sizeof(float));
    float *B = (float *)aligned_alloc(64, (size_t)N * N * sizeof(float));
    float *C = (float *)aligned_alloc(64, (size_t)N * N * sizeof(float));
    for (int i = 0; i < N * N; i++) {
        A[i] = 0.001f * (float)((i + a->tid) % 97);
        B[i] = 0.001f * (float)((i * 3 + 11) % 89);
        C[i] = 0.0f;
    }

    pthread_barrier_wait(a->bar);
    uint64_t t0 = now_ns();

    for (int rep = 0; rep < a->sgemm_reps; rep++) {
        memset(C, 0, (size_t)N * N * sizeof(float));
        for (int i = 0; i < N; i++) {
            float *ci = &C[i * N];
            for (int k = 0; k < N; k++) {
                float aik = A[i * N + k];
                const float *bk = &B[k * N];
                for (int j = 0; j < N; j++) {
                    ci[j] += aik * bk[j];
                }
            }
        }
        A[0] += C[0] * 1e-6f;
    }

    uint64_t t1 = now_ns();
    g_sink_f64 += (double)C[(N - 1) * N + (N - 1)];
    free(A);
    free(B);
    free(C);
    a->elapsed_ms = (double)(t1 - t0) / 1e6;
    return NULL;
}

static double run_parallel_kernel(void *(*fn)(void *), int n_threads,
                                  uint64_t int_iters, uint64_t fp_iters,
                                  size_t crc_bytes, int sgemm_reps) {
    pthread_t th[4];
    compute_arg_t args[4];
    pthread_barrier_t bar;
    pthread_barrier_init(&bar, NULL, (unsigned)n_threads);

    for (int i = 0; i < n_threads; i++) {
        args[i].tid = i;
        args[i].cpu = g_cpus[i % g_num_cpus];
        args[i].n_threads = n_threads;
        args[i].bar = &bar;
        args[i].int_iters = int_iters;
        args[i].fp_iters = fp_iters;
        args[i].crc_bytes = crc_bytes;
        args[i].sgemm_reps = sgemm_reps;
        args[i].elapsed_ms = 0.0;
    }

    uint64_t t0 = now_ns();
    for (int i = 1; i < n_threads; i++) {
        pthread_create(&th[i], NULL, fn, &args[i]);
    }
    fn(&args[0]);
    for (int i = 1; i < n_threads; i++) {
        pthread_join(th[i], NULL);
    }
    uint64_t t1 = now_ns();
    pthread_barrier_destroy(&bar);
    return (double)(t1 - t0) / 1e6;
}

static void run_stage1(bool include_ptr_chase) {
    init_crc32_table();

    double lat_16k = 0, lat_256k = 0, lat_2m = 0, lat_16m = 0, lat_64m = 0, lat_64m_thp = 0;
    if (include_ptr_chase) {
        lat_16k     = run_ptr_chase(16ULL * 1024,       16000000ULL, false);
        lat_256k    = run_ptr_chase(256ULL * 1024,       8000000ULL, false);
        lat_2m      = run_ptr_chase(2ULL * 1024 * 1024,  4000000ULL, false);
        lat_16m     = run_ptr_chase(16ULL * 1024 * 1024, 3000000ULL, false);
        lat_64m     = run_ptr_chase(64ULL * 1024 * 1024, 3000000ULL, false);
        lat_64m_thp = run_ptr_chase(64ULL * 1024 * 1024, 3000000ULL, true);
    }

    const uint64_t INT_ITERS = 25000000ULL; /* 4 ops/iter => 100M ops/thread */
    const uint64_t FP_ITERS  = 4000000ULL;  /* 64 FLOPs/iter => 256M FLOPs/thread */
    const size_t   CRC_BYTES = 4ULL * 1024 * 1024; /* 5x4 MB = 20 MB processed/thread */
    const int      SGEMM_REPS = 40; /* 40 * 2 * 128^3 = 167.77M FLOPs/thread */

    double int1_ms = run_parallel_kernel(worker_int_alu, 1, INT_ITERS, 0, 0, 0);
    double int4_ms = run_parallel_kernel(worker_int_alu, 4, INT_ITERS, 0, 0, 0);
    double fp1_ms  = run_parallel_kernel(worker_fp32_simd, 1, 0, FP_ITERS, 0, 0);
    double fp4_ms  = run_parallel_kernel(worker_fp32_simd, 4, 0, FP_ITERS, 0, 0);
    double crc1_ms = run_parallel_kernel(worker_crc32_arx, 1, 0, 0, CRC_BYTES, 0);
    double crc4_ms = run_parallel_kernel(worker_crc32_arx, 4, 0, 0, CRC_BYTES, 0);
    double mat1_ms = run_parallel_kernel(worker_sgemm_128, 1, 0, 0, 0, SGEMM_REPS);
    double mat4_ms = run_parallel_kernel(worker_sgemm_128, 4, 0, 0, 0, SGEMM_REPS);

    double int1_mops = (double)(INT_ITERS * 4ULL) / (int1_ms * 1e3);
    double int4_mops = (double)(INT_ITERS * 4ULL * 4ULL) / (int4_ms * 1e3);
    double fp1_gflops = (double)(FP_ITERS * 64ULL) / (fp1_ms * 1e6);
    double fp4_gflops = (double)(FP_ITERS * 64ULL * 4ULL) / (fp4_ms * 1e6);
    double crc_total_mb = (double)(CRC_BYTES * 5ULL) / (1024.0 * 1024.0);
    double crc1_mbs = crc_total_mb / (crc1_ms / 1e3);
    double crc4_mbs = (crc_total_mb * 4.0) / (crc4_ms / 1e3);
    double mat_flops = (double)SGEMM_REPS * 2.0 * 128.0 * 128.0 * 128.0;
    double mat1_gflops = mat_flops / (mat1_ms * 1e6);
    double mat4_gflops = (mat_flops * 4.0) / (mat4_ms * 1e6);

    printf("  \"stage1_cache_tlb_ipc\": {\n");
    if (include_ptr_chase) {
        printf("    \"ptr_chase_ns\": {\n");
        printf("      \"16kb\": %.3f,\n", lat_16k);
        printf("      \"256kb\": %.3f,\n", lat_256k);
        printf("      \"2mb\": %.3f,\n", lat_2m);
        printf("      \"16mb\": %.3f,\n", lat_16m);
        printf("      \"64mb\": %.3f,\n", lat_64m);
        printf("      \"64mb_madv_hugepage\": %.3f\n", lat_64m_thp);
        printf("    },\n");
    }
    printf("    \"compute_1t\": {\n");
    printf("      \"int_alu_mops_s\": %.2f, \"int_alu_ms\": %.2f,\n", int1_mops, int1_ms);
    printf("      \"fp32_simd_gflops\": %.3f, \"fp32_simd_ms\": %.2f,\n", fp1_gflops, fp1_ms);
    printf("      \"crc32_arx_mb_s\": %.2f, \"crc32_arx_ms\": %.2f,\n", crc1_mbs, crc1_ms);
    printf("      \"sgemm128_gflops\": %.3f, \"sgemm128_ms\": %.2f\n", mat1_gflops, mat1_ms);
    printf("    },\n");
    printf("    \"compute_4t\": {\n");
    printf("      \"int_alu_mops_s\": %.2f, \"int_alu_ms\": %.2f,\n", int4_mops, int4_ms);
    printf("      \"fp32_simd_gflops\": %.3f, \"fp32_simd_ms\": %.2f,\n", fp4_gflops, fp4_ms);
    printf("      \"crc32_arx_mb_s\": %.2f, \"crc32_arx_ms\": %.2f,\n", crc4_mbs, crc4_ms);
    printf("      \"sgemm128_gflops\": %.3f, \"sgemm128_ms\": %.2f\n", mat4_gflops, mat4_ms);
    printf("    }\n");
    printf("  }");
}

/* ============================================================================
 * STAGE 2: Memory Bandwidth (STREAM), Page Faults & Zram/LZ4 Compression
 * ============================================================================ */

typedef enum {
    STREAM_MODE_COPY = 0,
    STREAM_MODE_TRIAD = 1,
    STREAM_MODE_READ = 2,
    STREAM_MODE_WRITE = 3,
    STREAM_MODE_DCZVA = 4,
    STREAM_MODE_EXIT = 99
} stream_mode_t;

typedef struct {
    int n_threads;
    int cpus[4];
    size_t n_elems;
    size_t thread_stagger_elems;
    double *a;
    double *b;
    double *c;
    double scalar;
    stream_mode_t mode;
    pthread_barrier_t bar_start;
    pthread_barrier_t bar_end;
} stream_pool_t;

typedef struct {
    stream_pool_t *pool;
    int tid;
} stream_worker_ctx_t;

static uint64_t stream_pure_read_slice(const uint8_t *src, size_t bytes) {
    uint64_t out = 0;
#if defined(__aarch64__)
    const uint8_t *end = src + (bytes & ~(size_t)63);
    __asm__ volatile(
        "movi v0.16b, #0\n movi v1.16b, #0\n movi v2.16b, #0\n movi v3.16b, #0\n"
        "1:\n"
        "ldp q4, q5, [%[p]], #32\n ldp q6, q7, [%[p]], #32\n"
        "eor v0.16b, v0.16b, v4.16b\n eor v1.16b, v1.16b, v5.16b\n"
        "eor v2.16b, v2.16b, v6.16b\n eor v3.16b, v3.16b, v7.16b\n"
        "cmp %[p], %[end]\n b.lo 1b\n"
        "eor v0.16b, v0.16b, v1.16b\n eor v2.16b, v2.16b, v3.16b\n eor v0.16b, v0.16b, v2.16b\n"
        "umov %[out], v0.d[0]\n"
        : [p] "+r"(src), [out] "=r"(out)
        : [end] "r"(end)
        : "v0","v1","v2","v3","v4","v5","v6","v7","cc","memory"
    );
#else
    const uint64_t *p = (const uint64_t *)src;
    size_t n64 = bytes / sizeof(uint64_t);
    for (size_t i = 0; i < n64; i++) out ^= p[i];
#endif
    return out;
}

static void stream_pure_write_slice(uint8_t *dst, size_t bytes) {
#if defined(__aarch64__)
    uint8_t *end = dst + (bytes & ~(size_t)63);
    __asm__ volatile(
        "movi v0.16b, #0x5a\n"
        "1:\n"
        "stp q0, q0, [%[p]], #32\n stp q0, q0, [%[p]], #32\n"
        "cmp %[p], %[end]\n b.lo 1b\n"
        : [p] "+r"(dst) : [end] "r"(end) : "v0","cc","memory"
    );
#else
    memset(dst, 0x5a, bytes);
#endif
}

static void stream_dczva_write_slice(uint8_t *dst, size_t bytes) {
#if defined(__aarch64__)
    uint64_t dczid = 0;
    __asm__ volatile("mrs %[v], dczid_el0" : [v] "=r"(dczid));
    if ((dczid & 0x1f) == 4) {
        uintptr_t p = ((uintptr_t)dst + 63) & ~(uintptr_t)63;
        uintptr_t e = ((uintptr_t)dst + bytes) & ~(uintptr_t)63;
        __asm__ volatile(
            "1:\n"
            "dc zva, %[p]\n add %[p], %[p], #64\n cmp %[p], %[end]\n b.lo 1b\n"
            : [p] "+r"(p) : [end] "r"(e) : "cc","memory"
        );
        return;
    }
#endif
    memset(dst, 0, bytes);
}

static void stream_exec_slice(stream_pool_t *p, int tid) {
    size_t chunk = (p->n_elems / (size_t)p->n_threads) & ~(size_t)7;
    size_t start = (size_t)tid * chunk;
    size_t len = (tid == p->n_threads - 1) ? ((p->n_elems - start) & ~(size_t)7) : chunk;
    size_t stag = (size_t)tid * p->thread_stagger_elems;

    double *restrict a = p->a + start + stag;
    double *restrict b = p->b + start + stag;
    double *restrict c = p->c + start + stag;
    double sc = p->scalar;
    size_t bytes = len * sizeof(double);

    switch (p->mode) {
        case STREAM_MODE_COPY:
            memcpy(c, a, bytes);
            break;
        case STREAM_MODE_TRIAD:
            for (size_t i = 0; i < len; i++) {
                a[i] = b[i] + sc * c[i];
            }
            break;
        case STREAM_MODE_READ:
            g_sink_u64 ^= stream_pure_read_slice((const uint8_t *)a, bytes);
            break;
        case STREAM_MODE_WRITE:
            stream_pure_write_slice((uint8_t *)c, bytes);
            break;
        case STREAM_MODE_DCZVA:
            stream_dczva_write_slice((uint8_t *)c, bytes);
            break;
        default:
            break;
    }
}

static void *worker_stream_pool(void *vp) {
    stream_worker_ctx_t *ctx = (stream_worker_ctx_t *)vp;
    stream_pool_t *p = ctx->pool;
    int tid = ctx->tid;
    pin_to_cpu(p->cpus[tid]);
    for (;;) {
        pthread_barrier_wait(&p->bar_start);
        if (p->mode == STREAM_MODE_EXIT) break;
        stream_exec_slice(p, tid);
        pthread_barrier_wait(&p->bar_end);
    }
    return NULL;
}

typedef struct {
    double copy_best_mib_s, copy_mean_mib_s, copy_best_gb_s;
    double triad_best_mib_s, triad_mean_mib_s, triad_best_gb_s;
    double read_best_gb_s, write_best_gb_s, dczva_best_gb_s;
} stream_result_t;

static void bench_stream_ex(int n_threads, const int *cpus, double *a, double *b, double *c,
                            size_t n_elems, size_t thread_stagger_elems, stream_result_t *res) {
    const int WARMUP = 2;
    const int ITERS = 8;
    const double arr_bytes = (double)n_elems * (double)sizeof(double);

    stream_pool_t pool;
    memset(&pool, 0, sizeof(pool));
    pool.n_threads = n_threads;
    for (int i = 0; i < n_threads; i++) pool.cpus[i] = cpus[i];
    pool.n_elems = n_elems;
    pool.thread_stagger_elems = thread_stagger_elems;
    pool.a = a;
    pool.b = b;
    pool.c = c;
    pool.scalar = 3.0;
    pthread_barrier_init(&pool.bar_start, NULL, (unsigned)n_threads);
    pthread_barrier_init(&pool.bar_end, NULL, (unsigned)n_threads);

    pthread_t th[4];
    stream_worker_ctx_t ctxs[4];
    pin_to_cpu(pool.cpus[0]);
    for (int i = 1; i < n_threads; i++) {
        ctxs[i].pool = &pool;
        ctxs[i].tid = i;
        pthread_create(&th[i], NULL, worker_stream_pool, &ctxs[i]);
    }

    const stream_mode_t modes[5] = {
        STREAM_MODE_COPY, STREAM_MODE_TRIAD, STREAM_MODE_READ, STREAM_MODE_WRITE, STREAM_MODE_DCZVA
    };
    const double mults[5] = {2.0, 3.0, 1.0, 1.0, 1.0};

    for (int mi = 0; mi < 5; mi++) {
        pool.mode = modes[mi];
        double best_mib = 0.0, sum_mib = 0.0, best_gb = 0.0;
        double xfer = mults[mi] * arr_bytes;
        for (int it = 0; it < WARMUP + ITERS; it++) {
            uint64_t t0 = now_ns();
            pthread_barrier_wait(&pool.bar_start);
            stream_exec_slice(&pool, 0);
            pthread_barrier_wait(&pool.bar_end);
            uint64_t t1 = now_ns();
            if (it >= WARMUP) {
                double sec = (double)(t1 - t0) / 1e9;
                double mib_s = (xfer / (1024.0 * 1024.0)) / sec;
                double gb_s  = (xfer / 1e9) / sec;
                if (mib_s > best_mib) best_mib = mib_s;
                if (gb_s > best_gb) best_gb = gb_s;
                sum_mib += mib_s;
            }
        }
        if (modes[mi] == STREAM_MODE_COPY) {
            res->copy_best_mib_s = best_mib;
            res->copy_mean_mib_s = sum_mib / (double)ITERS;
            res->copy_best_gb_s  = best_gb;
        } else if (modes[mi] == STREAM_MODE_TRIAD) {
            res->triad_best_mib_s = best_mib;
            res->triad_mean_mib_s = sum_mib / (double)ITERS;
            res->triad_best_gb_s  = best_gb;
        } else if (modes[mi] == STREAM_MODE_READ) {
            res->read_best_gb_s = best_gb;
        } else if (modes[mi] == STREAM_MODE_WRITE) {
            res->write_best_gb_s = best_gb;
        } else if (modes[mi] == STREAM_MODE_DCZVA) {
            res->dczva_best_gb_s = best_gb;
        }
    }

    pool.mode = STREAM_MODE_EXIT;
    pthread_barrier_wait(&pool.bar_start);
    for (int i = 1; i < n_threads; i++) pthread_join(th[i], NULL);
    pthread_barrier_destroy(&pool.bar_start);
    pthread_barrier_destroy(&pool.bar_end);
    g_sink_f64 += a[n_elems / 2] + c[n_elems / 3];
}

typedef struct {
    int tid;
    int cpu;
    size_t region_bytes;
    int reps;
    pthread_barrier_t *bar;
} fault_arg_t;

static void *worker_page_fault(void *vp) {
    fault_arg_t *f = (fault_arg_t *)vp;
    pin_to_cpu(f->cpu);
    pthread_barrier_wait(f->bar);

    uint64_t acc = 0;
    for (int r = 0; r < f->reps; r++) {
        uint8_t *p = (uint8_t *)mmap(NULL, f->region_bytes, PROT_READ | PROT_WRITE,
                                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) break;
        for (size_t off = 0; off < f->region_bytes; off += 4096) {
            p[off] = (uint8_t)(r + f->tid);
            acc += p[off];
        }
        munmap(p, f->region_bytes);
    }
    g_sink_u64 ^= acc;
    pthread_barrier_wait(f->bar);
    return NULL;
}

static void bench_page_faults(int n_threads, double *k_faults_s, double *ms_per_64mb) {
    const size_t TOTAL_REGION = 64ULL * 1024 * 1024;
    const size_t PER_THREAD = TOTAL_REGION / (size_t)n_threads;
    const int REPS = (n_threads == 1) ? 10 : 14;

    pthread_t th[4];
    fault_arg_t args[4];
    pthread_barrier_t bar;
    pthread_barrier_init(&bar, NULL, (unsigned)n_threads);

    for (int i = 0; i < n_threads; i++) {
        args[i].tid = i;
        args[i].cpu = g_cpus[i % g_num_cpus];
        args[i].region_bytes = PER_THREAD;
        args[i].reps = REPS;
        args[i].bar = &bar;
    }

    uint64_t t0 = now_ns();
    for (int i = 1; i < n_threads; i++) pthread_create(&th[i], NULL, worker_page_fault, &args[i]);
    worker_page_fault(&args[0]);
    for (int i = 1; i < n_threads; i++) pthread_join(th[i], NULL);
    uint64_t t1 = now_ns();
    pthread_barrier_destroy(&bar);

    double sec = (double)(t1 - t0) / 1e9;
    double total_4k_pages = (double)REPS * (double)(TOTAL_REGION / 4096ULL);
    *k_faults_s = (total_4k_pages / 1000.0) / sec;
    *ms_per_64mb = (sec * 1000.0) / (double)REPS;
}

/* Clean self-contained LZ4-format block compressor & decompressor for zram proxy */
static inline uint32_t load_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static size_t lz4_compress_block(const uint8_t *src, size_t src_len, uint8_t *dst) {
    uint16_t hash_tab[4096];
    memset(hash_tab, 0, sizeof(hash_tab));

    const uint8_t *ip = src;
    const uint8_t *anchor = src;
    const uint8_t *iend = src + src_len;
    const uint8_t *mflimit = iend - 12;
    const uint8_t *matchlimit = iend - 5;
    uint8_t *op = dst;

    while (ip < mflimit) {
        uint32_t v = load_u32(ip);
        uint32_t h = (v * 2654435761U) >> 20;
        const uint8_t *ref = src + hash_tab[h];
        hash_tab[h] = (uint16_t)(ip - src);

        if (ref >= ip || (size_t)(ip - ref) > 65535 || load_u32(ref) != v) {
            ip++;
            continue;
        }

        /* Found match */
        size_t lit_len = (size_t)(ip - anchor);
        uint8_t *token = op++;
        if (lit_len >= 15) {
            *token = (uint8_t)(15 << 4);
            size_t rem = lit_len - 15;
            while (rem >= 255) { *op++ = 255; rem -= 255; }
            *op++ = (uint8_t)rem;
        } else {
            *token = (uint8_t)(lit_len << 4);
        }
        memcpy(op, anchor, lit_len);
        op += lit_len;

        uint16_t off = (uint16_t)(ip - ref);
        *op++ = (uint8_t)(off & 0xFF);
        *op++ = (uint8_t)(off >> 8);

        ip += 4;
        ref += 4;
        const uint8_t *mstart = ip;
        while (ip < matchlimit && *ip == *ref) { ip++; ref++; }
        size_t match_len = (size_t)(ip - mstart);
        if (match_len >= 15) {
            *token |= 15;
            size_t rem = match_len - 15;
            while (rem >= 255) { *op++ = 255; rem -= 255; }
            *op++ = (uint8_t)rem;
        } else {
            *token |= (uint8_t)match_len;
        }
        anchor = ip;
    }

    size_t last_lit = (size_t)(iend - anchor);
    if (last_lit >= 15) {
        *op++ = (uint8_t)(15 << 4);
        size_t rem = last_lit - 15;
        while (rem >= 255) { *op++ = 255; rem -= 255; }
        *op++ = (uint8_t)rem;
    } else {
        *op++ = (uint8_t)(last_lit << 4);
    }
    memcpy(op, anchor, last_lit);
    op += last_lit;
    return (size_t)(op - dst);
}

static size_t lz4_decompress_block(const uint8_t *src, size_t src_len, uint8_t *dst) {
    const uint8_t *ip = src;
    const uint8_t *iend = src + src_len;
    uint8_t *op = dst;

    while (ip < iend) {
        uint8_t token = *ip++;
        size_t lit_len = (size_t)(token >> 4);
        if (lit_len == 15) {
            uint8_t s;
            do { s = *ip++; lit_len += s; } while (s == 255);
        }
        memcpy(op, ip, lit_len);
        ip += lit_len;
        op += lit_len;
        if (ip >= iend) break;

        uint16_t off = (uint16_t)ip[0] | ((uint16_t)ip[1] << 8);
        ip += 2;
        uint8_t *match = op - off;

        size_t match_len = (size_t)(token & 0x0F) + 4;
        if ((token & 0x0F) == 15) {
            uint8_t s;
            do { s = *ip++; match_len += s; } while (s == 255);
        }
        for (size_t i = 0; i < match_len; i++) {
            op[i] = match[i];
        }
        op += match_len;
    }
    return (size_t)(op - dst);
}

static void bench_lz4_32mb(double *comp_mb_s, double *decomp_mb_s, double *ratio) {
    pin_to_cpu(g_cpus[0]);
    const size_t TOTAL = 32ULL * 1024 * 1024;
    const size_t BLK = 32768; /* 32 KB blocks (<= 64 KB for 16-bit hash offsets) */
    const size_t NBLKS = TOTAL / BLK;

    uint8_t *raw = (uint8_t *)malloc(TOTAL);
    uint8_t *comp = (uint8_t *)malloc(TOTAL + NBLKS * 2048);
    uint8_t *out = (uint8_t *)malloc(TOTAL);
    size_t *clens = (size_t *)malloc(NBLKS * sizeof(size_t));

    /* Realistic anonymous RAM mix: zero-fills, structured JSON/text, binary structs */
    const char *sample = "{\"pid\":1234,\"rss_kb\":49152,\"state\":\"running\",\"cpu\":4,\"vma\":\"anon_thp\"}";
    size_t slen = strlen(sample);
    uint64_t rng = 0x55AA33CC11223344ULL;
    for (size_t b = 0; b < NBLKS; b++) {
        uint8_t *p = raw + b * BLK;
        for (size_t off = 0; off < BLK; off += 4096) {
            int kind = (int)((b + off / 4096) % 4);
            if (kind == 0) {
                memset(p + off, 0, 2048);
                for (size_t j = 2048; j < 4096; j++) p[off + j] = (uint8_t)sample[j % slen];
            } else if (kind == 1) {
                for (size_t j = 0; j < 4096; j++) p[off + j] = (uint8_t)sample[(j + b) % slen];
            } else if (kind == 2) {
                for (size_t j = 0; j < 4096; j += 8) {
                    uint64_t v = (j < 2048) ? (uint64_t)(j * 16 + b) : xorshift64(&rng);
                    memcpy(p + off + j, &v, 8);
                }
            } else {
                for (size_t j = 0; j < 4096; j += 8) {
                    uint64_t v = xorshift64(&rng) & 0x0F0F0F0F0F0F0F0FULL;
                    memcpy(p + off + j, &v, 8);
                }
            }
        }
    }

    size_t comp_total = 0;
    uint64_t t0 = now_ns();
    for (size_t b = 0; b < NBLKS; b++) {
        clens[b] = lz4_compress_block(raw + b * BLK, BLK, comp + b * (BLK + 2048));
        comp_total += clens[b];
    }
    uint64_t t1 = now_ns();

    uint64_t t2 = now_ns();
    size_t decomp_total = 0;
    for (size_t b = 0; b < NBLKS; b++) {
        decomp_total += lz4_decompress_block(comp + b * (BLK + 2048), clens[b], out + b * BLK);
    }
    uint64_t t3 = now_ns();

    /* Sanity check */
    if (decomp_total != TOTAL || memcmp(raw, out, 4096) != 0) {
        g_sink_u64 ^= 0xDEAD;
    } else {
        g_sink_u64 ^= out[TOTAL - 1];
    }

    double mb = (double)TOTAL / (1024.0 * 1024.0);
    *comp_mb_s = mb / ((double)(t1 - t0) / 1e9);
    *decomp_mb_s = mb / ((double)(t3 - t2) / 1e9);
    *ratio = (double)TOTAL / (double)comp_total;

    free(raw);
    free(comp);
    free(out);
    free(clens);
}

static void run_stage2(void) {
    const size_t ARR_BYTES = 64ULL * 1024 * 1024;
    const size_t PAD_BYTES = 256ULL * 1024;
    const size_t ALLOC_BYTES = ARR_BYTES + PAD_BYTES;
    const size_t N_ELEMS = ARR_BYTES / sizeof(double);
    const size_t STAG_ELEMS = 6144 / sizeof(double); /* non-power-of-2 bank/L2 color stagger */

    uint8_t *raw_a = (uint8_t *)mmap(NULL, ALLOC_BYTES, PROT_READ | PROT_WRITE,
                                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    uint8_t *raw_b = (uint8_t *)mmap(NULL, ALLOC_BYTES, PROT_READ | PROT_WRITE,
                                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    uint8_t *raw_c = (uint8_t *)mmap(NULL, ALLOC_BYTES, PROT_READ | PROT_WRITE,
                                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    /* Bank-colored array base offsets (+0, +6144 B, +12288 B) prevent 2MiB THP highest_bank_bit=14 aliasing */
    double *a = (double *)(raw_a);
    double *b = (double *)(raw_b + 6144);
    double *c = (double *)(raw_c + 12288);
    const size_t TOUCH_ELEMS = N_ELEMS + 4 * STAG_ELEMS;
    for (size_t i = 0; i < TOUCH_ELEMS; i++) {
        a[i] = 1.0;
        b[i] = 2.0;
        c[i] = 0.5;
    }

    int cpus_1t[1] = {g_cpus[0]};
    int cpus_2t[2] = {g_cpus[0], g_cpus[1 % g_num_cpus]};
    int cpus_4t[4] = {g_cpus[0], g_cpus[1 % g_num_cpus], g_cpus[2 % g_num_cpus], g_cpus[3 % g_num_cpus]};
    int cpus_het[4] = {g_cpus[0], g_cpus[1 % g_num_cpus], 0, 1};

    stream_result_t r1, r2, r4, rhet;
    bench_stream_ex(1, cpus_1t, a, b, c, N_ELEMS, STAG_ELEMS, &r1);
    bench_stream_ex(2, cpus_2t, a, b, c, N_ELEMS, STAG_ELEMS, &r2);
    bench_stream_ex(4, cpus_4t, a, b, c, N_ELEMS, STAG_ELEMS, &r4);
    bench_stream_ex(4, cpus_het, a, b, c, N_ELEMS, STAG_ELEMS, &rhet);

    munmap(raw_a, ALLOC_BYTES);
    munmap(raw_b, ALLOC_BYTES);
    munmap(raw_c, ALLOC_BYTES);

    double pf1_k, pf1_ms, pf4_k, pf4_ms;
    bench_page_faults(1, &pf1_k, &pf1_ms);
    bench_page_faults(4, &pf4_k, &pf4_ms);

    double lz4_c, lz4_d, lz4_r;
    bench_lz4_32mb(&lz4_c, &lz4_d, &lz4_r);

    printf("  \"stage2_memory_vm_zram\": {\n");
    printf("    \"stream_64mb_1t\": {\n");
    printf("      \"copy_best_mb_s\": %.1f, \"copy_mean_mb_s\": %.1f, \"copy_best_gb_s\": %.3f,\n",
           r1.copy_best_mib_s, r1.copy_mean_mib_s, r1.copy_best_gb_s);
    printf("      \"triad_best_mb_s\": %.1f, \"triad_mean_mb_s\": %.1f, \"triad_best_gb_s\": %.3f,\n",
           r1.triad_best_mib_s, r1.triad_mean_mib_s, r1.triad_best_gb_s);
    printf("      \"read_best_gb_s\": %.3f, \"write_best_gb_s\": %.3f, \"dczva_best_gb_s\": %.3f\n",
           r1.read_best_gb_s, r1.write_best_gb_s, r1.dczva_best_gb_s);
    printf("    },\n");
    printf("    \"stream_64mb_2t\": {\n");
    printf("      \"copy_best_mb_s\": %.1f, \"copy_mean_mb_s\": %.1f, \"copy_best_gb_s\": %.3f,\n",
           r2.copy_best_mib_s, r2.copy_mean_mib_s, r2.copy_best_gb_s);
    printf("      \"triad_best_mb_s\": %.1f, \"triad_mean_mb_s\": %.1f, \"triad_best_gb_s\": %.3f,\n",
           r2.triad_best_mib_s, r2.triad_mean_mib_s, r2.triad_best_gb_s);
    printf("      \"read_best_gb_s\": %.3f, \"write_best_gb_s\": %.3f, \"dczva_best_gb_s\": %.3f\n",
           r2.read_best_gb_s, r2.write_best_gb_s, r2.dczva_best_gb_s);
    printf("    },\n");
    printf("    \"stream_64mb_4t\": {\n");
    printf("      \"copy_best_mb_s\": %.1f, \"copy_mean_mb_s\": %.1f, \"copy_best_gb_s\": %.3f,\n",
           r4.copy_best_mib_s, r4.copy_mean_mib_s, r4.copy_best_gb_s);
    printf("      \"triad_best_mb_s\": %.1f, \"triad_mean_mb_s\": %.1f, \"triad_best_gb_s\": %.3f,\n",
           r4.triad_best_mib_s, r4.triad_mean_mib_s, r4.triad_best_gb_s);
    printf("      \"read_best_gb_s\": %.3f, \"write_best_gb_s\": %.3f, \"dczva_best_gb_s\": %.3f\n",
           r4.read_best_gb_s, r4.write_best_gb_s, r4.dczva_best_gb_s);
    printf("    },\n");
    printf("    \"stream_64mb_2a73_2a53\": {\n");
    printf("      \"copy_best_gb_s\": %.3f, \"triad_best_gb_s\": %.3f, \"read_best_gb_s\": %.3f, \"dczva_best_gb_s\": %.3f\n",
           rhet.copy_best_gb_s, rhet.triad_best_gb_s, rhet.read_best_gb_s, rhet.dczva_best_gb_s);
    printf("    },\n");
    printf("    \"page_fault_64mb\": {\n");
    printf("      \"1t_k_faults_s\": %.2f, \"1t_ms\": %.2f,\n", pf1_k, pf1_ms);
    printf("      \"4t_k_faults_s\": %.2f, \"4t_ms\": %.2f\n", pf4_k, pf4_ms);
    printf("    },\n");
    printf("    \"lz4_inproc_32mb\": {\n");
    printf("      \"compress_mb_s\": %.1f, \"decompress_mb_s\": %.1f, \"ratio\": %.3f\n",
           lz4_c, lz4_d, lz4_r);
    printf("    }\n");
    printf("  }");
}

/* ============================================================================
 * STAGE 3: Scheduler (EEVDF), DVFS (schedutil), cpuidle & Preemption
 * ============================================================================ */

typedef struct {
    double avg_us;
    double p50_us;
    double p95_us;
    double p99_us;
    double max_us;
    int spikes_gt_200us;
    long nivcsw;
} wakeup_stats_t;

static wakeup_stats_t bench_wakeup_jitter(uint64_t period_ns, int samples) {
    pin_to_cpu(g_cpus[0]);
    double *overshoots = (double *)malloc((size_t)samples * sizeof(double));

    long vc0, iv0, vc1, iv1;
    get_thread_csw(&vc0, &iv0);

    struct timespec target;
    clock_gettime(CLOCK_MONOTONIC, &target);

    double sum = 0.0;
    int spikes = 0;
    for (int i = 0; i < samples; i++) {
        uint64_t t_ns = (uint64_t)target.tv_sec * 1000000000ULL + (uint64_t)target.tv_nsec + period_ns;
        target.tv_sec = (time_t)(t_ns / 1000000000ULL);
        target.tv_nsec = (long)(t_ns % 1000000000ULL);

        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &target, NULL) == EINTR) {}
        uint64_t actual = now_ns();
        double diff_us = (actual > t_ns) ? (double)(actual - t_ns) / 1000.0 : 0.0;
        overshoots[i] = diff_us;
        sum += diff_us;
        if (diff_us > 200.0) spikes++;
        /* Reset target from actual so sleeps don't bunch up after a spike */
        target.tv_sec = (time_t)(actual / 1000000000ULL);
        target.tv_nsec = (long)(actual % 1000000000ULL);
    }

    get_thread_csw(&vc1, &iv1);
    qsort(overshoots, (size_t)samples, sizeof(double), cmp_double);

    wakeup_stats_t st;
    st.avg_us = sum / (double)samples;
    st.p50_us = overshoots[(samples * 50) / 100];
    st.p95_us = overshoots[(samples * 95) / 100];
    st.p99_us = overshoots[(samples * 99) / 100];
    st.max_us = overshoots[samples - 1];
    st.spikes_gt_200us = spikes;
    st.nivcsw = iv1 - iv0;
    free(overshoots);
    return st;
}

typedef struct {
    int cpu;
    int rfd;
    int wfd;
    int rounds;
} pipe_arg_t;

static void *worker_pipe_pong(void *vp) {
    pipe_arg_t *a = (pipe_arg_t *)vp;
    pin_to_cpu(a->cpu);
    char b = 1;
    for (int i = 0; i < a->rounds; i++) {
        if (read(a->rfd, &b, 1) != 1) break;
        if (write(a->wfd, &b, 1) != 1) break;
    }
    return NULL;
}

static double bench_pipe_pingpong(int cpu_a, int cpu_b, int rounds) {
    int p1[2], p2[2];
    if (pipe(p1) != 0 || pipe(p2) != 0) return -1.0;

    pipe_arg_t arg = {cpu_b, p1[0], p2[1], rounds};
    pthread_t th;
    pthread_create(&th, NULL, worker_pipe_pong, &arg);

    pin_to_cpu(cpu_a);
    char b = 1;
    /* Warmup */
    uint64_t t0 = now_ns();
    for (int i = 0; i < rounds; i++) {
        if (write(p1[1], &b, 1) != 1) break;
        if (read(p2[0], &b, 1) != 1) break;
    }
    uint64_t t1 = now_ns();

    pthread_join(th, NULL);
    close(p1[0]); close(p1[1]);
    close(p2[0]); close(p2[1]);
    return (double)(t1 - t0) / (1000.0 * (double)rounds);
}

typedef struct {
    int tid;
    int n_threads;
    int hops;
    int *efds;
    pthread_barrier_t *bar;
} ring_arg_t;

static void *worker_eventfd_ring(void *vp) {
    ring_arg_t *r = (ring_arg_t *)vp;
    pin_to_cluster();
    pthread_barrier_wait(r->bar);

    int my_fd = r->efds[r->tid];
    int next_fd = r->efds[(r->tid + 1) % r->n_threads];
    int turns = r->hops / r->n_threads;
    uint64_t val = 1;

    for (int i = 0; i < turns; i++) {
        if (r->tid == 0 && i == 0) {
            if (write(next_fd, &val, sizeof(val)) != sizeof(val)) break;
        }
        if (read(my_fd, &val, sizeof(val)) != sizeof(val)) break;
        if (!(r->tid == 0 && i == turns - 1)) {
            if (write(next_fd, &val, sizeof(val)) != sizeof(val)) break;
        }
    }
    return NULL;
}

static void bench_eventfd_8t_ring(double *us_per_hop, double *k_sw_s) {
    const int N = 8;
    const int HOPS = 8000;
    int efds[8];
    for (int i = 0; i < N; i++) efds[i] = eventfd(0, 0);

    pthread_t th[8];
    ring_arg_t args[8];
    pthread_barrier_t bar;
    pthread_barrier_init(&bar, NULL, (unsigned)N);

    for (int i = 0; i < N; i++) {
        args[i].tid = i;
        args[i].n_threads = N;
        args[i].hops = HOPS;
        args[i].efds = efds;
        args[i].bar = &bar;
    }

    uint64_t t0 = now_ns();
    for (int i = 1; i < N; i++) pthread_create(&th[i], NULL, worker_eventfd_ring, &args[i]);
    worker_eventfd_ring(&args[0]);
    for (int i = 1; i < N; i++) pthread_join(th[i], NULL);
    uint64_t t1 = now_ns();

    pthread_barrier_destroy(&bar);
    for (int i = 0; i < N; i++) close(efds[i]);

    double sec = (double)(t1 - t0) / 1e9;
    *us_per_hop = (sec * 1e6) / (double)HOPS;
    *k_sw_s = ((double)HOPS / 1000.0) / sec;
}

typedef struct {
    int tid;
    atomic_bool *stop;
    pthread_barrier_t *bar;
    uint64_t ops;
    long vcsw;
    long ivcsw;
} cont_arg_t;

static void *worker_contention(void *vp) {
    cont_arg_t *c = (cont_arg_t *)vp;
    pin_to_cluster();
    pthread_barrier_wait(c->bar);

    long v0, iv0, v1, iv1;
    get_thread_csw(&v0, &iv0);

    uint64_t x = 0x9E3779B97F4A7C15ULL + (uint64_t)c->tid;
    uint64_t ops = 0;
    while (!atomic_load_explicit(c->stop, memory_order_relaxed)) {
        for (int k = 0; k < 2048; k++) {
            x = x * 6364136223846793005ULL + 1442695040888963407ULL;
            x ^= (x >> 17);
        }
        ops += 2048;
    }

    get_thread_csw(&v1, &iv1);
    g_sink_u64 ^= x;
    c->ops = ops;
    c->vcsw = v1 - v0;
    c->ivcsw = iv1 - iv0;
    return NULL;
}

static void bench_contention_8t(double *total_mops_s, double *fairness_cov_pct,
                                long *total_nivcsw, long *total_nvcsw) {
    const int N = 8;
    const int DUR_MS = 500;
    atomic_bool stop = false;
    pthread_t th[8];
    cont_arg_t args[8];
    pthread_barrier_t bar;
    pthread_barrier_init(&bar, NULL, (unsigned)N + 1);

    for (int i = 0; i < N; i++) {
        args[i].tid = i;
        args[i].stop = &stop;
        args[i].bar = &bar;
        args[i].ops = 0;
        args[i].vcsw = 0;
        args[i].ivcsw = 0;
        pthread_create(&th[i], NULL, worker_contention, &args[i]);
    }

    pin_to_cpu(g_idle_cpu);
    pthread_barrier_wait(&bar);
    uint64_t t0 = now_ns();
    struct timespec slp = {0, (long)DUR_MS * 1000000L};
    nanosleep(&slp, NULL);
    atomic_store_explicit(&stop, true, memory_order_relaxed);
    uint64_t t1 = now_ns();

    for (int i = 0; i < N; i++) pthread_join(th[i], NULL);
    pthread_barrier_destroy(&bar);

    double sec = (double)(t1 - t0) / 1e9;
    double sum = 0.0;
    long iv = 0, v = 0;
    for (int i = 0; i < N; i++) {
        sum += (double)args[i].ops;
        iv += args[i].ivcsw;
        v += args[i].vcsw;
    }
    double mean = sum / (double)N;
    double var = 0.0;
    for (int i = 0; i < N; i++) {
        double d = (double)args[i].ops - mean;
        var += d * d;
    }
    double sd = sqrt(var / (double)N);
    *total_mops_s = (sum / 1e6) / sec;
    *fairness_cov_pct = (mean > 0.0) ? (100.0 * sd / mean) : 0.0;
    *total_nivcsw = iv;
    *total_nvcsw = v;
}

/* schedutil idle -> burst ramp latency */
typedef struct {
    int cpu;
    atomic_bool *go;
    atomic_bool *stop;
} ramp_arg_t;

static void *worker_ramp_burst(void *vp) {
    ramp_arg_t *r = (ramp_arg_t *)vp;
    pin_to_cpu(r->cpu);
    while (!atomic_load_explicit(r->go, memory_order_acquire)) {
        struct timespec ts = {0, 100000}; /* 100 us wait */
        nanosleep(&ts, NULL);
    }
    uint64_t x = 1;
    while (!atomic_load_explicit(r->stop, memory_order_relaxed)) {
        for (int i = 0; i < 1024; i++) x = x * 6364136223846793005ULL + 1ULL;
    }
    g_sink_u64 ^= x;
    return NULL;
}

static void bench_schedutil_ramp(double *start_khz_avg, long *target_khz,
                                 double *peak_khz_avg, double *avg_ms,
                                 double *min_ms, double *max_ms, int *reached) {
    char cur_path[256], max_path[256];
    snprintf(cur_path, sizeof(cur_path), "%s/scaling_cur_freq", g_policy_dir);
    snprintf(max_path, sizeof(max_path), "%s/scaling_max_freq", g_policy_dir);

    long max_f = read_sysfs_long(max_path);
    if (max_f <= 0) {
        *start_khz_avg = -1; *target_khz = -1; *peak_khz_avg = -1;
        *avg_ms = -1; *min_ms = -1; *max_ms = -1; *reached = 0;
        return;
    }
    long target = (max_f * 95) / 100;
    *target_khz = target;

    pin_to_cpu(g_idle_cpu);
    const int TRIALS = 5;
    double sum_ms = 0, mn = 1e9, mx = 0;
    double sum_start = 0, sum_peak = 0;
    int ok = 0;

    for (int t = 0; t < TRIALS; t++) {
        /* Sleep 260 ms so A73 settles to idle/min freq */
        struct timespec idle_ts = {0, 260000000L};
        nanosleep(&idle_ts, NULL);

        long f_start = read_sysfs_long(cur_path);
        sum_start += (double)f_start;

        atomic_bool go = false, stop = false;
        ramp_arg_t arg = {g_cpus[0], &go, &stop};
        pthread_t th;
        pthread_create(&th, NULL, worker_ramp_burst, &arg);
        struct timespec pre = {0, 2000000L};
        nanosleep(&pre, NULL);

        uint64_t t0 = now_ns();
        atomic_store_explicit(&go, true, memory_order_release);

        long peak = f_start;
        double hit_ms = 250.0;
        bool hit = false;
        while (1) {
            long f = read_sysfs_long(cur_path);
            if (f > peak) peak = f;
            double el = (double)(now_ns() - t0) / 1e6;
            if (f >= target) {
                hit_ms = el;
                hit = true;
                break;
            }
            if (el >= 250.0) break;
            struct timespec p = {0, 200000L}; /* 200 us poll */
            nanosleep(&p, NULL);
        }
        atomic_store_explicit(&stop, true, memory_order_relaxed);
        pthread_join(th, NULL);

        sum_peak += (double)peak;
        if (hit) ok++;
        sum_ms += hit_ms;
        if (hit_ms < mn) mn = hit_ms;
        if (hit_ms > mx) mx = hit_ms;
    }

    *start_khz_avg = sum_start / TRIALS;
    *peak_khz_avg = sum_peak / TRIALS;
    *avg_ms = sum_ms / TRIALS;
    *min_ms = mn;
    *max_ms = mx;
    *reached = ok;
}

static void run_stage3(void) {
    wakeup_stats_t w2 = bench_wakeup_jitter(2000000ULL, 250);
    wakeup_stats_t w5 = bench_wakeup_jitter(5000000ULL, 200);

    double pipe_same = bench_pipe_pingpong(g_cpus[0], g_cpus[0], 10000);
    double pipe_cross = bench_pipe_pingpong(g_cpus[0], g_cpus[1 % g_num_cpus], 10000);

    double ring_us, ring_ksw;
    bench_eventfd_8t_ring(&ring_us, &ring_ksw);

    double cont_mops, cont_cov;
    long cont_iv, cont_v;
    bench_contention_8t(&cont_mops, &cont_cov, &cont_iv, &cont_v);

    double r_start, r_peak, r_avg, r_min, r_max;
    long r_target;
    int r_ok;
    bench_schedutil_ramp(&r_start, &r_target, &r_peak, &r_avg, &r_min, &r_max, &r_ok);

    printf("  \"stage3_sched_dvfs_idle\": {\n");
    printf("    \"wakeup_2ms_us\": {\n");
    printf("      \"avg\": %.2f, \"p50\": %.2f, \"p95\": %.2f, \"p99\": %.2f, \"max\": %.2f, \"spikes_gt_200us\": %d, \"nivcsw\": %ld\n",
           w2.avg_us, w2.p50_us, w2.p95_us, w2.p99_us, w2.max_us, w2.spikes_gt_200us, w2.nivcsw);
    printf("    },\n");
    printf("    \"wakeup_5ms_us\": {\n");
    printf("      \"avg\": %.2f, \"p50\": %.2f, \"p95\": %.2f, \"p99\": %.2f, \"max\": %.2f, \"spikes_gt_200us\": %d, \"nivcsw\": %ld\n",
           w5.avg_us, w5.p50_us, w5.p95_us, w5.p99_us, w5.max_us, w5.spikes_gt_200us, w5.nivcsw);
    printf("    },\n");
    printf("    \"ctx_switch\": {\n");
    printf("      \"pipe_2t_same_cpu_us\": %.3f,\n", pipe_same);
    printf("      \"pipe_2t_cross_core_us\": %.3f,\n", pipe_cross);
    printf("      \"eventfd_8t_ring_us_hop\": %.3f,\n", ring_us);
    printf("      \"eventfd_8t_k_switches_s\": %.2f\n", ring_ksw);
    printf("    },\n");
    printf("    \"contention_8t_on_4c\": {\n");
    printf("      \"total_mops_s\": %.2f, \"fairness_cov_pct\": %.2f, \"nivcsw\": %ld, \"nvcsw\": %ld\n",
           cont_mops, cont_cov, cont_iv, cont_v);
    printf("    },\n");
    printf("    \"schedutil_ramp\": {\n");
    printf("      \"start_khz_avg\": %.0f, \"target_khz\": %ld, \"peak_khz_avg\": %.0f,\n",
           r_start, r_target, r_peak);
    printf("      \"ramp_avg_ms\": %.2f, \"ramp_min_ms\": %.2f, \"ramp_max_ms\": %.2f, \"reached_trials\": %d\n",
           r_avg, r_min, r_max, r_ok);
    printf("    }\n");
    printf("  }");
}

/* ============================================================================
 * STAGE 4: Syscall, vDSO & Futex Synchronization
 * ============================================================================ */

static inline int sys_futex_wait(atomic_uint *addr, uint32_t expected) {
    return (int)syscall(SYS_futex, addr, FUTEX_WAIT_PRIVATE, expected, NULL, NULL, 0);
}

static inline int sys_futex_wake(atomic_uint *addr, int n) {
    return (int)syscall(SYS_futex, addr, FUTEX_WAKE_PRIVATE, n, NULL, NULL, 0);
}

typedef struct {
    int cpu;
    int rounds;
    atomic_uint *turn;
} futex_arg_t;

static void *worker_futex_pong(void *vp) {
    futex_arg_t *f = (futex_arg_t *)vp;
    pin_to_cpu(f->cpu);
    for (int i = 0; i < f->rounds; i++) {
        while (atomic_load_explicit(f->turn, memory_order_acquire) != 1U) {
            sys_futex_wait(f->turn, 0U);
        }
        atomic_store_explicit(f->turn, 0U, memory_order_release);
        sys_futex_wake(f->turn, 1);
    }
    return NULL;
}

static double bench_futex_pingpong(int cpu_a, int cpu_b, int rounds) {
    atomic_uint turn = 0;
    futex_arg_t arg = {cpu_b, rounds, &turn};
    pthread_t th;
    pthread_create(&th, NULL, worker_futex_pong, &arg);

    pin_to_cpu(cpu_a);
    uint64_t t0 = now_ns();
    for (int i = 0; i < rounds; i++) {
        atomic_store_explicit(&turn, 1U, memory_order_release);
        sys_futex_wake(&turn, 1);
        while (atomic_load_explicit(&turn, memory_order_acquire) != 0U) {
            sys_futex_wait(&turn, 1U);
        }
    }
    uint64_t t1 = now_ns();
    pthread_join(th, NULL);
    /* Each round has 2 wake/wait transitions -> report ns per transition (op) */
    return (double)(t1 - t0) / (double)(rounds * 2);
}

static void run_stage4(void) {
    pin_to_cpu(g_cpus[0]);

    /* Warmup */
    pid_t pid_acc = 0;
    for (int i = 0; i < 2000; i++) pid_acc ^= (pid_t)syscall(SYS_getpid);

    /* Time-bounded syscall loop (handles both ~28us EL3-SMC & ~200ns direct syscalls) */
    uint64_t getpid_n = 0;
    uint64_t t0 = now_ns();
    while (1) {
        for (int k = 0; k < 2000; k++) {
            pid_acc ^= (pid_t)syscall(SYS_getpid);
        }
        getpid_n += 2000;
        uint64_t el = now_ns() - t0;
        if ((getpid_n >= 50000ULL && el >= 1000000000ULL) || getpid_n >= 2000000ULL) break;
    }
    uint64_t t1 = now_ns();
    double getpid_ns = (double)(t1 - t0) / (double)getpid_n;
    g_sink_u64 ^= (uint64_t)pid_acc;

    const uint64_t VDSO_N = 5000000ULL;
    struct timespec ts;
    uint64_t ts_acc = 0;
    uint64_t t2 = now_ns();
    for (uint64_t i = 0; i < VDSO_N; i++) {
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts_acc += (uint64_t)ts.tv_nsec;
    }
    uint64_t t3 = now_ns();
    double vdso_ns = (double)(t3 - t2) / (double)VDSO_N;
    g_sink_u64 ^= ts_acc;

    double futex_cross_ns = bench_futex_pingpong(g_cpus[0], g_cpus[1 % g_num_cpus], 12000);
    double futex_same_ns  = bench_futex_pingpong(g_cpus[0], g_cpus[0], 12000);

    printf("  \"stage4_syscall_ipc_futex\": {\n");
    printf("    \"getpid_syscall_ns\": %.2f,\n", getpid_ns);
    printf("    \"clock_gettime_vdso_ns\": %.2f,\n", vdso_ns);
    printf("    \"futex_cross_core_ns_op\": %.1f,\n", futex_cross_ns);
    printf("    \"futex_same_cpu_ns_op\": %.1f\n", futex_same_ns);
    printf("  }");
}

/* ============================================================================
 * STAGE 5: Userspace Allocator (malloc/free) & glibc SIMD (memcpy/memset/memcmp)
 * ============================================================================ */

typedef struct {
    int tid;
    int cpu;
    int mode; /* 0 = small (32..256), 1 = medium (1K..16K) */
    int count;
    pthread_barrier_t *bar;
} malloc_arg_t;

static void *worker_malloc_churn(void *vp) {
    malloc_arg_t *m = (malloc_arg_t *)vp;
    pin_to_cpu(m->cpu);
    const int WIN = (m->mode == 0) ? 64 : 32;
    void *ring[64];
    memset(ring, 0, sizeof(ring));

    uint64_t rng = 0x1122334455667788ULL + (uint64_t)(m->tid * 997);
    uint64_t acc = 0;

    pthread_barrier_wait(m->bar);
    for (int i = 0; i < m->count; i++) {
        int slot = i & (WIN - 1);
        if (ring[slot]) {
            acc += ((uint8_t *)ring[slot])[0];
            free(ring[slot]);
        }
        size_t sz;
        if (m->mode == 0) {
            sz = 32 + (size_t)(xorshift64(&rng) % 225); /* 32..256 B */
        } else {
            sz = 1024 + (size_t)(xorshift64(&rng) % 15361); /* 1K..16K */
        }
        uint8_t *p = (uint8_t *)malloc(sz);
        if (p) {
            p[0] = (uint8_t)i;
            p[sz - 1] = (uint8_t)(i >> 2);
        }
        ring[slot] = p;
    }
    for (int i = 0; i < WIN; i++) {
        if (ring[i]) free(ring[i]);
    }
    g_sink_u64 ^= acc;
    pthread_barrier_wait(m->bar);
    return NULL;
}

static void bench_malloc_4t(int mode, int per_thread, double *m_allocs_s, double *ms) {
    pthread_t th[4];
    malloc_arg_t args[4];
    pthread_barrier_t bar;
    pthread_barrier_init(&bar, NULL, 4);

    for (int i = 0; i < 4; i++) {
        args[i].tid = i;
        args[i].cpu = g_cpus[i % g_num_cpus];
        args[i].mode = mode;
        args[i].count = per_thread;
        args[i].bar = &bar;
    }
    uint64_t t0 = now_ns();
    for (int i = 1; i < 4; i++) pthread_create(&th[i], NULL, worker_malloc_churn, &args[i]);
    worker_malloc_churn(&args[0]);
    for (int i = 1; i < 4; i++) pthread_join(th[i], NULL);
    uint64_t t1 = now_ns();
    pthread_barrier_destroy(&bar);

    double sec = (double)(t1 - t0) / 1e9;
    *ms = sec * 1000.0;
    *m_allocs_s = ((double)per_thread * 4.0 / 1e6) / sec;
}

/* Cross-thread producer-consumer mixed allocation handoff */
#define BATCH_SZ 32
#define Q_SLOTS 64
typedef struct {
    void *ptrs[BATCH_SZ];
    size_t sz[BATCH_SZ];
} batch_t;

typedef struct {
    batch_t q[Q_SLOTS];
    atomic_uint head;
    atomic_uint tail;
    int cpu_prod;
    int cpu_cons;
    int total_batches;
    pthread_barrier_t *bar;
} handoff_ch_t;

static void *worker_handoff_prod(void *vp) {
    handoff_ch_t *ch = (handoff_ch_t *)vp;
    pin_to_cpu(ch->cpu_prod);
    uint64_t rng = 0xAABBCCDD11223344ULL ^ (uint64_t)ch->cpu_prod;
    pthread_barrier_wait(ch->bar);

    for (int b = 0; b < ch->total_batches; b++) {
        unsigned t = atomic_load_explicit(&ch->tail, memory_order_relaxed);
        while (t - atomic_load_explicit(&ch->head, memory_order_acquire) >= Q_SLOTS) {
            sched_yield();
        }
        batch_t *slot = &ch->q[t & (Q_SLOTS - 1)];
        for (int i = 0; i < BATCH_SZ; i++) {
            uint64_t r = xorshift64(&rng);
            size_t sz;
            switch (r & 3) {
                case 0: sz = 48 + (size_t)((r >> 4) % 192); break;
                case 1: sz = 512 + (size_t)((r >> 4) % 3584); break;
                case 2: sz = 4096 + (size_t)((r >> 4) % 12288); break;
                default: sz = 16384 + (size_t)((r >> 4) % 49152); break;
            }
            uint8_t *p = (uint8_t *)malloc(sz);
            if (p) {
                p[0] = (uint8_t)i;
                p[sz - 1] = (uint8_t)b;
            }
            slot->ptrs[i] = p;
            slot->sz[i] = sz;
        }
        atomic_store_explicit(&ch->tail, t + 1, memory_order_release);
    }
    return NULL;
}

static void *worker_handoff_cons(void *vp) {
    handoff_ch_t *ch = (handoff_ch_t *)vp;
    pin_to_cpu(ch->cpu_cons);
    uint64_t acc = 0;
    pthread_barrier_wait(ch->bar);

    for (int b = 0; b < ch->total_batches; b++) {
        unsigned h = atomic_load_explicit(&ch->head, memory_order_relaxed);
        while (atomic_load_explicit(&ch->tail, memory_order_acquire) == h) {
            sched_yield();
        }
        batch_t *slot = &ch->q[h & (Q_SLOTS - 1)];
        for (int i = 0; i < BATCH_SZ; i++) {
            uint8_t *p = (uint8_t *)slot->ptrs[i];
            if (p) {
                acc += p[0] + p[slot->sz[i] - 1];
                free(p);
            }
        }
        atomic_store_explicit(&ch->head, h + 1, memory_order_release);
    }
    g_sink_u64 ^= acc;
    return NULL;
}

static void bench_malloc_mixed_handoff(double *m_allocs_s, double *ms) {
    const int BATCHES_PER_PAIR = 2500; /* 2 pairs * 2500 * 32 = 160,000 cross-thread allocs */
    handoff_ch_t ch[2];
    memset(ch, 0, sizeof(ch));
    pthread_barrier_t bar;
    pthread_barrier_init(&bar, NULL, 4);

    ch[0].cpu_prod = g_cpus[0];
    ch[0].cpu_cons = g_cpus[2 % g_num_cpus];
    ch[0].total_batches = BATCHES_PER_PAIR;
    ch[0].bar = &bar;

    ch[1].cpu_prod = g_cpus[1 % g_num_cpus];
    ch[1].cpu_cons = g_cpus[3 % g_num_cpus];
    ch[1].total_batches = BATCHES_PER_PAIR;
    ch[1].bar = &bar;

    pthread_t th[3];
    uint64_t t0 = now_ns();
    pthread_create(&th[0], NULL, worker_handoff_cons, &ch[0]);
    pthread_create(&th[1], NULL, worker_handoff_prod, &ch[1]);
    pthread_create(&th[2], NULL, worker_handoff_cons, &ch[1]);
    worker_handoff_prod(&ch[0]);
    for (int i = 0; i < 3; i++) pthread_join(th[i], NULL);
    uint64_t t1 = now_ns();
    pthread_barrier_destroy(&bar);

    double sec = (double)(t1 - t0) / 1e9;
    *ms = sec * 1000.0;
    *m_allocs_s = ((double)(2 * BATCHES_PER_PAIR * BATCH_SZ) / 1e6) / sec;
}

/* Force real glibc IFUNC dispatch via volatile function pointers */
static void *(*volatile g_fn_memcpy)(void *, const void *, size_t) = memcpy;
static void *(*volatile g_fn_memset)(void *, int, size_t) = memset;
static int   (*volatile g_fn_memcmp)(const void *, const void *, size_t) = memcmp;

static void bench_glibc_simd_size(size_t sz, double *cpy_gbs, double *set_gbs, double *cmp_gbs) {
    pin_to_cpu(g_cpus[0]);
    uint8_t *src = (uint8_t *)aligned_alloc(64, sz);
    uint8_t *dst = (uint8_t *)aligned_alloc(64, sz);
    memset(src, 0x5A, sz);
    memset(dst, 0x5A, sz);

    size_t target_bytes = (sz <= 4096) ? (512ULL * 1024 * 1024)
                        : (sz <= 65536) ? (1024ULL * 1024 * 1024)
                        : (512ULL * 1024 * 1024);
    size_t iters = target_bytes / sz;
    if (iters < 8) iters = 8;

    /* memcpy */
    g_fn_memcpy(dst, src, sz);
    uint64_t t0 = now_ns();
    for (size_t i = 0; i < iters; i++) {
        g_fn_memcpy(dst, src, sz);
        src[0] = (uint8_t)i;
    }
    uint64_t t1 = now_ns();
    *cpy_gbs = ((double)iters * (double)sz) / (double)(t1 - t0);

    /* memset */
    g_fn_memset(dst, 0xA5, sz);
    uint64_t t2 = now_ns();
    for (size_t i = 0; i < iters; i++) {
        g_fn_memset(dst, (int)(i & 0xFF), sz);
    }
    uint64_t t3 = now_ns();
    *set_gbs = ((double)iters * (double)sz) / (double)(t3 - t2);

    /* memcmp (equal buffers so full scan happens) */
    g_fn_memcpy(dst, src, sz);
    int acc = 0;
    uint64_t t4 = now_ns();
    for (size_t i = 0; i < iters; i++) {
        acc += g_fn_memcmp(dst, src, sz);
    }
    uint64_t t5 = now_ns();
    *cmp_gbs = ((double)iters * (double)sz) / (double)(t5 - t4);

    g_sink_u64 ^= (uint64_t)(dst[sz - 1] + acc);
    free(src);
    free(dst);
}

static void run_stage5(void) {
    double sm_rate, sm_ms, md_rate, md_ms, mx_rate, mx_ms;
    bench_malloc_4t(0, 250000, &sm_rate, &sm_ms);
    bench_malloc_4t(1,  60000, &md_rate, &md_ms);
    bench_malloc_mixed_handoff(&mx_rate, &mx_ms);

    double c4k, s4k, m4k, c64k, s64k, m64k, c4m, s4m, m4m;
    bench_glibc_simd_size(4096,               &c4k,  &s4k,  &m4k);
    bench_glibc_simd_size(65536,              &c64k, &s64k, &m64k);
    bench_glibc_simd_size(4ULL * 1024 * 1024, &c4m,  &s4m,  &m4m);

    printf("  \"stage5_allocator_glibc_simd\": {\n");
    printf("    \"malloc_4t\": {\n");
    printf("      \"small_m_allocs_s\": %.3f, \"small_ms\": %.2f,\n", sm_rate, sm_ms);
    printf("      \"medium_m_allocs_s\": %.3f, \"medium_ms\": %.2f,\n", md_rate, md_ms);
    printf("      \"mixed_handoff_m_allocs_s\": %.3f, \"mixed_handoff_ms\": %.2f\n", mx_rate, mx_ms);
    printf("    },\n");
    printf("    \"glibc_simd_gb_s\": {\n");
    printf("      \"memcpy_4kb\": %.2f, \"memcpy_64kb\": %.2f, \"memcpy_4mb\": %.2f,\n", c4k, c64k, c4m);
    printf("      \"memset_4kb\": %.2f, \"memset_64kb\": %.2f, \"memset_4mb\": %.2f,\n", s4k, s64k, s4m);
    printf("      \"memcmp_4kb\": %.2f, \"memcmp_64kb\": %.2f, \"memcmp_4mb\": %.2f\n", m4k, m64k, m4m);
    printf("    }\n");
    printf("  }");
}

/* ============================================================================
 * Main CLI
 * ============================================================================ */

static void parse_cpus(const char *spec) {
    int parsed[4];
    int cnt = 0;
    const char *p = spec;
    while (*p && cnt < 4) {
        char *end = NULL;
        long v = strtol(p, &end, 10);
        if (end == p) break;
        parsed[cnt++] = (int)v;
        p = (*end == ',') ? end + 1 : end;
    }
    if (cnt > 0) {
        g_num_cpus = cnt;
        for (int i = 0; i < cnt; i++) g_cpus[i] = parsed[i];
    }
}

int main(int argc, char **argv) {
    long nproc = sysconf(_SC_NPROCESSORS_ONLN);
    if (nproc < 8) {
        int n = (nproc >= 4) ? 4 : (int)(nproc > 0 ? nproc : 1);
        g_num_cpus = n;
        for (int i = 0; i < n; i++) g_cpus[i] = i;
        g_policy_dir = "/sys/devices/system/cpu/cpufreq/policy0";
    }

    const char *stage = "all";
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--stage") == 0 && i + 1 < argc) {
            stage = argv[++i];
        } else if (strcmp(argv[i], "--cpus") == 0 && i + 1 < argc) {
            parse_cpus(argv[++i]);
        } else if (strcmp(argv[i], "--policy-dir") == 0 && i + 1 < argc) {
            g_policy_dir = argv[++i];
        } else if (strcmp(argv[i], "--idle-cpu") == 0 && i + 1 < argc) {
            g_idle_cpu = atoi(argv[++i]);
        }
    }

    uint64_t t_start = now_ns();
    printf("{\n");
#if defined(__aarch64__)
    printf("  \"arch\": \"aarch64\",\n");
#elif defined(__x86_64__)
    printf("  \"arch\": \"x86_64\",\n");
#else
    printf("  \"arch\": \"other\",\n");
#endif
    printf("  \"cpus\": [");
    for (int i = 0; i < g_num_cpus; i++) printf("%s%d", i ? "," : "", g_cpus[i]);
    printf("],\n");

    if (strcmp(stage, "all") == 0) {
        run_stage1(true);  printf(",\n");
        run_stage2();      printf(",\n");
        run_stage3();      printf(",\n");
        run_stage4();      printf(",\n");
        run_stage5();      printf(",\n");
    } else if (strcmp(stage, "1") == 0) {
        run_stage1(true);  printf(",\n");
    } else if (strcmp(stage, "box64") == 0) {
        run_stage1(false); printf(",\n");
    } else if (strcmp(stage, "2") == 0) {
        run_stage2();      printf(",\n");
    } else if (strcmp(stage, "3") == 0) {
        run_stage3();      printf(",\n");
    } else if (strcmp(stage, "4") == 0) {
        run_stage4();      printf(",\n");
    } else if (strcmp(stage, "5") == 0) {
        run_stage5();      printf(",\n");
    } else {
        fprintf(stderr, "Unknown --stage: %s\n", stage);
        return 2;
    }

    double total_s = (double)(now_ns() - t_start) / 1e9;
    printf("  \"elapsed_s\": %.3f,\n", total_s);
    printf("  \"sink\": %" PRIu64 "\n", (uint64_t)g_sink_u64);
    printf("}\n");
    return 0;
}
