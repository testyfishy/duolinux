/*
 * duo_cef_guard.c — Ultra-lightweight ToS-Clean LD_PRELOAD Zero-CEF Redirector
 *                   (libduo_cef_guard.so)
 *
 * Why this exists:
 *   Wine 11.16 does not implement Windows IFEO "Debugger" redirection in
 *   ntdll/kernelbase, and modern Valve Steam.exe ignores -no-browser.
 *   To suppress ~2.1-3.3 GiB Chromium 126 steamwebhelper.exe WITHOUT ever
 *   modifying steam.exe, steamwebhelper.exe, or any game binary on disk,
 *   duosteam-real-ctl preloads libduo_cef_guard.so (BEFORE libduo_sched.so)
 *   strictly inside steam-real-prefix when Zero-CEF is active.
 *
 * What it does:
 *   - Only activates when DUOSTEAM_CEF_STUB_PATH points to an existing readable
 *     file AND DUOSTEAM_ALLOW_STEAM_CEF is NOT enabled ("1"/"true"/"yes"/"on").
 *   - Supports a dynamic 2-stage gate file via DUOSTEAM_CEF_GATE_FILE (e.g.
 *     /run/user/<uid>/duosteam-cef-zero.gate):
 *       * Stage 1 (gate absent): real steamwebhelper.exe passes through so
 *         Valve Steam 1797911173 completes its CM login state machine cleanly.
 *       * Stage 2 (gate created post-logon): all steamwebhelper.exe read-only
 *         opens/stats transparently redirect to DUOSTEAM_CEF_STUB_PATH (<16 KiB
 *         Win64 stub PE), preventing Chromium respawn storms with 0% CPU.
 *     If DUOSTEAM_CEF_GATE_FILE is unset, redirection is always active.
 *   - Intercepts read-only open/open64/openat/openat64 and metadata queries
 *     (stat/stat64/lstat/lstat64/fstatat/fstatat64/statx/access/faccessat)
 *     whose path basename is "steamwebhelper.exe" (case-insensitive, matching
 *     both full paths and relative dirfd opens used by Wine's ntdll/wineserver).
 *   - Transparently serves DUOSTEAM_CEF_STUB_PATH (<16 KiB Win64 stub PE) so
 *     Wine maps and runs the quiescent stub instead of Chromium 126.
 *   - Never redirects write/create opens (O_WRONLY/O_RDWR/O_CREAT/O_TRUNC/
 *     O_DIRECTORY), and chains all non-matching calls via RTLD_NEXT so
 *     libduo_sched.so (DUO_SCHED_NO_NTSYNC=1 & thread comm tracking) remains
 *     100% functional.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

static volatile int g_inited = 0;
static int g_enabled = 0;
static int g_has_gate = 0;
static char g_stub_path[512];
static char g_gate_path[512];
static __thread int t_in_guard = 0;

typedef int (*fn_open_t)(const char *, int, ...);
typedef int (*fn_openat_t)(int, const char *, int, ...);
typedef int (*fn_stat_t)(const char *, struct stat *);
typedef int (*fn_stat64_t)(const char *, struct stat64 *);
typedef int (*fn_fstatat_t)(int, const char *, struct stat *, int);
typedef int (*fn_fstatat64_t)(int, const char *, struct stat64 *, int);
typedef int (*fn_access_t)(const char *, int);
typedef int (*fn_faccessat_t)(int, const char *, int, int);
typedef int (*fn_statx_t)(int, const char *, int, unsigned int, struct statx *);

static fn_open_t real_open_fn = NULL;
static fn_open_t real_open64_fn = NULL;
static fn_openat_t real_openat_fn = NULL;
static fn_openat_t real_openat64_fn = NULL;
static fn_stat_t real_stat_fn = NULL;
static fn_stat64_t real_stat64_fn = NULL;
static fn_stat_t real_lstat_fn = NULL;
static fn_stat64_t real_lstat64_fn = NULL;
static fn_fstatat_t real_fstatat_fn = NULL;
static fn_fstatat64_t real_fstatat64_fn = NULL;
static fn_access_t real_access_fn = NULL;
static fn_faccessat_t real_faccessat_fn = NULL;
static fn_statx_t real_statx_fn = NULL;

static int is_truthy(const char *v) {
    if (!v || !v[0]) return 0;
    if (v[0] == '1' && v[1] == '\0') return 1;
    if (strcasecmp(v, "true") == 0) return 1;
    if (strcasecmp(v, "yes") == 0) return 1;
    if (strcasecmp(v, "on") == 0) return 1;
    return 0;
}

static void init_guard(void) {
    if (__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE)) return;
    t_in_guard = 1;

    real_open_fn = (fn_open_t)dlsym(RTLD_NEXT, "open");
    real_open64_fn = (fn_open_t)dlsym(RTLD_NEXT, "open64");
    real_openat_fn = (fn_openat_t)dlsym(RTLD_NEXT, "openat");
    real_openat64_fn = (fn_openat_t)dlsym(RTLD_NEXT, "openat64");
    real_stat_fn = (fn_stat_t)dlsym(RTLD_NEXT, "stat");
    real_stat64_fn = (fn_stat64_t)dlsym(RTLD_NEXT, "stat64");
    real_lstat_fn = (fn_stat_t)dlsym(RTLD_NEXT, "lstat");
    real_lstat64_fn = (fn_stat64_t)dlsym(RTLD_NEXT, "lstat64");
    real_fstatat_fn = (fn_fstatat_t)dlsym(RTLD_NEXT, "fstatat");
    real_fstatat64_fn = (fn_fstatat64_t)dlsym(RTLD_NEXT, "fstatat64");
    real_access_fn = (fn_access_t)dlsym(RTLD_NEXT, "access");
    real_faccessat_fn = (fn_faccessat_t)dlsym(RTLD_NEXT, "faccessat");
    real_statx_fn = (fn_statx_t)dlsym(RTLD_NEXT, "statx");

    const char *allow_cef = getenv("DUOSTEAM_ALLOW_STEAM_CEF");
    const char *stub = getenv("DUOSTEAM_CEF_STUB_PATH");
    const char *gate = getenv("DUOSTEAM_CEF_GATE_FILE");
    if (!is_truthy(allow_cef) && stub && stub[0] == '/') {
        size_t len = strlen(stub);
        if (len > 1 && len < sizeof(g_stub_path)) {
            if (syscall(SYS_faccessat, AT_FDCWD, stub, R_OK, 0) == 0) {
                memcpy(g_stub_path, stub, len + 1);
                g_enabled = 1;
            }
        }
    }
    if (g_enabled && gate && gate[0] == '/') {
        size_t glen = strlen(gate);
        if (glen > 1 && glen < sizeof(g_gate_path)) {
            memcpy(g_gate_path, gate, glen + 1);
            g_has_gate = 1;
        }
    }

    t_in_guard = 0;
    __atomic_store_n(&g_inited, 1, __ATOMIC_RELEASE);
}

__attribute__((constructor))
static void guard_ctor(void) {
    init_guard();
}

static inline int is_steamwebhelper_path(const char *path) {
    if (!path || !path[0]) return 0;
    const char *base = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/') base = p + 1;
    }
    /* Fast tail reject before 18-byte case-insensitive match for "steamwebhelper.exe". */
    static const char target[19] = "steamwebhelper.exe";
    for (size_t i = 0; i < 18; ++i) {
        unsigned char c = (unsigned char)base[i];
        if (!c) return 0;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        if (c != (unsigned char)target[i]) return 0;
    }
    return base[18] == '\0';
}

static inline int is_gate_armed(void) {
    if (!g_has_gate) return 1;
    return (syscall(SYS_faccessat, AT_FDCWD, g_gate_path, F_OK, 0) == 0);
}

static inline int should_redirect_open(const char *path, int oflag) {
    if (!g_enabled || t_in_guard) return 0;
    if ((oflag & O_ACCMODE) != O_RDONLY) return 0;
    if (oflag & (O_CREAT | O_TRUNC | O_EXCL | O_DIRECTORY)) return 0;
    if (!is_steamwebhelper_path(path)) return 0;
    return is_gate_armed();
}

static inline int should_redirect_meta(const char *path) {
    if (!g_enabled || t_in_guard) return 0;
    if (!is_steamwebhelper_path(path)) return 0;
    return is_gate_armed();
}

int open(const char *path, int oflag, ...) {
    mode_t mode = 0;
    if (oflag & (O_CREAT | O_TMPFILE)) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_open(path, oflag), 0)) {
        return (int)syscall(SYS_openat, AT_FDCWD, g_stub_path, oflag, mode);
    }
    if (!t_in_guard && real_open_fn) {
        return (oflag & (O_CREAT | O_TMPFILE)) ? real_open_fn(path, oflag, mode)
                                               : real_open_fn(path, oflag);
    }
    return (int)syscall(SYS_openat, AT_FDCWD, path, oflag, mode);
}

int open64(const char *path, int oflag, ...) {
    mode_t mode = 0;
    if (oflag & (O_CREAT | O_TMPFILE)) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_open(path, oflag), 0)) {
        return (int)syscall(SYS_openat, AT_FDCWD, g_stub_path, oflag, mode);
    }
    if (!t_in_guard && real_open64_fn) {
        return (oflag & (O_CREAT | O_TMPFILE)) ? real_open64_fn(path, oflag, mode)
                                               : real_open64_fn(path, oflag);
    }
    return (int)syscall(SYS_openat, AT_FDCWD, path, oflag, mode);
}

int openat(int dirfd, const char *path, int oflag, ...) {
    mode_t mode = 0;
    if (oflag & (O_CREAT | O_TMPFILE)) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_open(path, oflag), 0)) {
        return (int)syscall(SYS_openat, AT_FDCWD, g_stub_path, oflag, mode);
    }
    if (!t_in_guard && real_openat_fn) {
        return (oflag & (O_CREAT | O_TMPFILE)) ? real_openat_fn(dirfd, path, oflag, mode)
                                               : real_openat_fn(dirfd, path, oflag);
    }
    return (int)syscall(SYS_openat, dirfd, path, oflag, mode);
}

int openat64(int dirfd, const char *path, int oflag, ...) {
    mode_t mode = 0;
    if (oflag & (O_CREAT | O_TMPFILE)) {
        va_list ap;
        va_start(ap, oflag);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_open(path, oflag), 0)) {
        return (int)syscall(SYS_openat, AT_FDCWD, g_stub_path, oflag, mode);
    }
    if (!t_in_guard && real_openat64_fn) {
        return (oflag & (O_CREAT | O_TMPFILE)) ? real_openat64_fn(dirfd, path, oflag, mode)
                                               : real_openat64_fn(dirfd, path, oflag);
    }
    return (int)syscall(SYS_openat, dirfd, path, oflag, mode);
}

int stat(const char *path, struct stat *buf) {
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_meta(path), 0)) {
        return (int)syscall(SYS_newfstatat, AT_FDCWD, g_stub_path, buf, 0);
    }
    if (!t_in_guard && real_stat_fn) return real_stat_fn(path, buf);
    return (int)syscall(SYS_newfstatat, AT_FDCWD, path, buf, 0);
}

int stat64(const char *path, struct stat64 *buf) {
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_meta(path), 0)) {
        return (int)syscall(SYS_newfstatat, AT_FDCWD, g_stub_path, buf, 0);
    }
    if (!t_in_guard && real_stat64_fn) return real_stat64_fn(path, buf);
    return (int)syscall(SYS_newfstatat, AT_FDCWD, path, buf, 0);
}

int lstat(const char *path, struct stat *buf) {
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_meta(path), 0)) {
        return (int)syscall(SYS_newfstatat, AT_FDCWD, g_stub_path, buf, 0);
    }
    if (!t_in_guard && real_lstat_fn) return real_lstat_fn(path, buf);
    return (int)syscall(SYS_newfstatat, AT_FDCWD, path, buf, AT_SYMLINK_NOFOLLOW);
}

int lstat64(const char *path, struct stat64 *buf) {
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_meta(path), 0)) {
        return (int)syscall(SYS_newfstatat, AT_FDCWD, g_stub_path, buf, 0);
    }
    if (!t_in_guard && real_lstat64_fn) return real_lstat64_fn(path, buf);
    return (int)syscall(SYS_newfstatat, AT_FDCWD, path, buf, AT_SYMLINK_NOFOLLOW);
}

int fstatat(int dirfd, const char *path, struct stat *buf, int flags) {
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_meta(path), 0)) {
        return (int)syscall(SYS_newfstatat, AT_FDCWD, g_stub_path, buf, flags & ~AT_SYMLINK_NOFOLLOW);
    }
    if (!t_in_guard && real_fstatat_fn) return real_fstatat_fn(dirfd, path, buf, flags);
    return (int)syscall(SYS_newfstatat, dirfd, path, buf, flags);
}

int fstatat64(int dirfd, const char *path, struct stat64 *buf, int flags) {
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_meta(path), 0)) {
        return (int)syscall(SYS_newfstatat, AT_FDCWD, g_stub_path, buf, flags & ~AT_SYMLINK_NOFOLLOW);
    }
    if (!t_in_guard && real_fstatat64_fn) return real_fstatat64_fn(dirfd, path, buf, flags);
    return (int)syscall(SYS_newfstatat, dirfd, path, buf, flags);
}

int statx(int dirfd, const char *path, int flags, unsigned int mask, struct statx *buf) {
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_meta(path), 0)) {
        return (int)syscall(SYS_statx, AT_FDCWD, g_stub_path, flags & ~AT_SYMLINK_NOFOLLOW, mask, buf);
    }
    if (!t_in_guard && real_statx_fn) return real_statx_fn(dirfd, path, flags, mask, buf);
    return (int)syscall(SYS_statx, dirfd, path, flags, mask, buf);
}

int access(const char *path, int mode) {
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_meta(path), 0)) {
        return (int)syscall(SYS_faccessat, AT_FDCWD, g_stub_path, mode, 0);
    }
    if (!t_in_guard && real_access_fn) return real_access_fn(path, mode);
    return (int)syscall(SYS_faccessat, AT_FDCWD, path, mode, 0);
}

int faccessat(int dirfd, const char *path, int mode, int flags) {
    if (!__atomic_load_n(&g_inited, __ATOMIC_ACQUIRE) && !t_in_guard) init_guard();
    if (__builtin_expect(should_redirect_meta(path), 0)) {
        return (int)syscall(SYS_faccessat, AT_FDCWD, g_stub_path, mode, 0);
    }
    if (!t_in_guard && real_faccessat_fn) return real_faccessat_fn(dirfd, path, mode, flags);
    return (int)syscall(SYS_faccessat, dirfd, path, mode, flags);
}
