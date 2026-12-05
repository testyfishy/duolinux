/*
 * toolkit/perf/duo_winetopo.c
 *
 * N6-2: Real Virtualized 4-Core BIG-Only Windows CPU Topology micro-shim for
 * vanilla Hangover Wine 11.16 (which lacks the Proton/Staging WINE_CPU_TOPOLOGY
 * ntdll patch and otherwise always reports all 8 SM6125 cores even under
 * taskset -c 4-7, causing 2x thread oversubscription on the 4 Cortex-A73 cores).
 *
 * Intercepts sysconf(_SC_NPROCESSORS_ONLN/_CONF), get_nprocs[_conf](), and
 * fopen/fopen64 on /sys/devices/system/cpu/{online,present}, reporting the
 * process's actual sched_getaffinity() CPU count and mask (e.g. 4 CPUs: 4-7)
 * or explicit DUO_WINE_TOPOLOGY_CPUS=<list> (e.g. "4-7" or "0-3").
 *
 * Build (ARM64):
 *   aarch64-linux-gnu-gcc -O3 -mcpu=cortex-a73 -shared -fPIC -Wall -Wextra \
 *       toolkit/perf/duo_winetopo.c -o libduo_winetopo.so
 */

#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

static volatile int g_inited = 0;
static int g_ncpus = 0;
static char g_cpulist[64] = "";

static int count_cpulist(const char *s) {
    int count = 0;
    const char *p = s;
    while (*p) {
        char *end = NULL;
        long a = strtol(p, &end, 10);
        if (end == p) break;
        if (*end == '-') {
            char *end2 = NULL;
            long b = strtol(end + 1, &end2, 10);
            if (end2 == end + 1) break;
            if (b >= a) count += (int)(b - a + 1);
            p = end2;
        } else {
            count += 1;
            p = end;
        }
        if (*p == ',') p++;
    }
    return count;
}

static void init_topology(void) {
    if (g_inited) return;

    const char *env_list = getenv("DUO_WINE_TOPOLOGY_CPUS");
    if (env_list && *env_list) {
        int n = count_cpulist(env_list);
        if (n > 0 && n <= 64) {
            snprintf(g_cpulist, sizeof(g_cpulist), "%s\n", env_list);
            g_ncpus = n;
            g_inited = 1;
            return;
        }
    }

    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof(set), &set) == 0) {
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
            return;
        }
    }

    g_ncpus = 4;
    strcpy(g_cpulist, "4-7\n");
    g_inited = 1;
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
