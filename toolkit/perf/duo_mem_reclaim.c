/*
 * duo_mem_reclaim.c — Proactive process_madvise(MADV_PAGEOUT) Cold-Page Reclaimer for DuoLinux (SM6125)
 *
 * Moves cold private writable anonymous VMAs of explicitly allowlisted idle background
 * daemons (and optionally steam.exe) into zram0, then triggers /usr/local/sbin/duo-zram-wb-flush
 * so those pages land directly in HS400 eMMC backing_dev (0 B physical RAM during gameplay)
 * while keeping every target process alive to fault hot IPC pages back in transparently.
 *
 * CRITICAL SAFETY:
 *   - Strict hardcoded comm allowlist ONLY (no arbitrary PID/comm targeting from CLI).
 *   - Explicit denylist guard for compositor, audio, D-Bus, DuoSteam UI, wineserver, VPN, and active games.
 *   - Lossless MADV_PAGEOUT only (never MADV_DONTNEED).
 *   - Never uses system()/popen()/$PATH lookup (safe for root sudoers NOPASSWD).
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef SYS_pidfd_open
#define SYS_pidfd_open 434
#endif
#ifndef SYS_process_madvise
#define SYS_process_madvise 440
#endif
#ifndef MADV_PAGEOUT
#define MADV_PAGEOUT 21
#endif

#define MIN_VMA_BYTES        (64ULL * 1024ULL)        /* Skip small <64 KiB VMAs */
#define MAX_CHUNK_BYTES      (64ULL * 1024ULL * 1024ULL) /* 64 MiB max per iovec / batch */
#define BATCH_MAX_IOVS       64
#define MAX_EXCLUDE_PIDS     64
#define ZRAM_WB_FLUSH_PATH   "/usr/local/sbin/duo-zram-wb-flush"
#define RECLAIM_LOCK_PATH    "/run/duo-mem-reclaim.lock"
#define RECLAIM_LAST_JSON    "/run/duo-mem-reclaim.last.json"

struct reclaim_stats {
    int procs;
    int vmas;
    uint64_t requested_bytes;
    uint64_t advised_bytes;
    int enosys;
};

static uint64_t mono_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static int is_explicitly_denied_comm(const char *comm) {
    if (!comm || !*comm) return 1;
    static const char *const deny[] = {
        "kwin_wayland",
        "pipewire",
        "pipewire-pulse",
        "wireplumber",
        "dbus-daemon",
        "duosteam",
        "wineserver",
        "tailscaled",
    };
    for (size_t i = 0; i < sizeof(deny) / sizeof(deny[0]); ++i) {
        if (strcmp(comm, deny[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int is_allowlisted_comm(const char *comm, int include_steam) {
    if (is_explicitly_denied_comm(comm)) {
        return 0;
    }
    /* Exact matches for safe idle desktop/background daemons */
    if (strcmp(comm, "plasmashell") == 0 ||
        strcmp(comm, "krunner") == 0 ||
        strcmp(comm, "syncthing") == 0 ||
        strcmp(comm, "duo-kbd") == 0 ||
        strcmp(comm, "kded6") == 0 ||
        strcmp(comm, "ksmserver") == 0) {
        return 1;
    }
    /* Truncated 15-char /proc/<pid>/comm prefixes */
    if (strncmp(comm, "polkit-kde-auth", 15) == 0 ||
        strncmp(comm, "steamservice.ex", 15) == 0 ||
        strncmp(comm, "duosteam_cef_st", 15) == 0) {
        return 1;
    }
    /* Optional Steam client main daemon (kept alive on cpu0 so IPC faults back cleanly) */
    if (include_steam && (strcmp(comm, "steam.exe") == 0 || strcmp(comm, "Steam.exe") == 0)) {
        return 1;
    }
    return 0;
}

static int read_proc_comm(pid_t pid, char *out, size_t cap) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/comm", (int)pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, out, cap - 1);
    close(fd);
    if (n <= 0) return -1;
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r')) {
        out[--n] = '\0';
    }
    return (n > 0) ? 0 : -1;
}

static int is_proc_zombie_or_dead(pid_t pid) {
    char path[64];
    char buf[512];
    snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 1;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return 1;
    buf[n] = '\0';
    char *rp = strrchr(buf, ')');
    if (!rp || rp[1] != ' ' || rp[2] == '\0') return 1;
    char state = rp[2];
    return (state == 'Z' || state == 'X' || state == 'x');
}

static int is_reclaimable_anon_pathname(const char *path) {
    if (!path || path[0] == '\0') {
        return 1; /* Private anonymous mmap */
    }
    if (strcmp(path, "[heap]") == 0) {
        return 1; /* Private anonymous brk heap */
    }
    if (strncmp(path, "[anon:", 6) == 0) {
        return 1; /* Named private anonymous VMA (PR_SET_VMA_ANON_NAME) */
    }
    /* Reject [stack], [stack:*], [vvar], [vdso], [vsyscall], and all file/device mappings */
    return 0;
}

static ssize_t flush_iov_batch(int pidfd, const struct iovec *iovs, int count, int *enosys_out) {
    if (count <= 0) return 0;
    ssize_t rc = (ssize_t)syscall(SYS_process_madvise, pidfd, iovs, (size_t)count, MADV_PAGEOUT, 0U);
    if (rc >= 0) {
        return rc;
    }
    if (errno == ENOSYS) {
        if (enosys_out) *enosys_out = 1;
        return -1;
    }
    if (count == 1) {
        return 0;
    }
    /* If one VMA unmapped concurrently mid-batch, fall back per-iovec so the rest still reclaim */
    ssize_t total = 0;
    for (int i = 0; i < count; ++i) {
        ssize_t one = (ssize_t)syscall(SYS_process_madvise, pidfd, &iovs[i], (size_t)1, MADV_PAGEOUT, 0U);
        if (one > 0) {
            total += one;
        } else if (one < 0 && errno == ENOSYS) {
            if (enosys_out) *enosys_out = 1;
            return -1;
        }
    }
    return total;
}

static void reclaim_process(pid_t pid, const char *comm, int dry_run, int verbose, struct reclaim_stats *st) {
    char maps_path[64];
    snprintf(maps_path, sizeof(maps_path), "/proc/%d/maps", (int)pid);
    FILE *fp = fopen(maps_path, "re");
    if (!fp) return;

    int pidfd = -1;
    if (!dry_run) {
        pidfd = (int)syscall(SYS_pidfd_open, pid, 0U);
        if (pidfd < 0) {
            if (errno == ENOSYS) {
                st->enosys = 1;
            }
            fclose(fp);
            return;
        }
    }

    struct iovec batch[BATCH_MAX_IOVS];
    int batch_cnt = 0;
    uint64_t batch_bytes = 0;

    int proc_vmas = 0;
    uint64_t proc_req_bytes = 0;
    uint64_t proc_adv_bytes = 0;

    char line[1024];
    while (fgets(line, sizeof(line), fp) != NULL) {
        size_t len = strlen(line);
        if (len > 0 && line[len - 1] != '\n') {
            /* Drain remainder of overly long line */
            int ch;
            while ((ch = fgetc(fp)) != EOF && ch != '\n') {}
        }

        unsigned long long start = 0, end = 0, offset = 0, inode = 0;
        char perms[8] = {0};
        char dev[24] = {0};
        int pos = 0;

        if (sscanf(line, "%llx-%llx %4s %llx %15s %llu%n",
                   &start, &end, perms, &offset, dev, &inode, &pos) != 6) {
            continue;
        }
        if (strcmp(perms, "rw-p") != 0 || inode != 0 || end <= start) {
            continue;
        }
        uint64_t vma_len = (uint64_t)(end - start);
        if (vma_len < MIN_VMA_BYTES) {
            continue;
        }

        const char *p = line + pos;
        while (*p == ' ' || *p == '\t') p++;
        char path_buf[256];
        size_t plen = strlen(p);
        while (plen > 0 && (p[plen - 1] == '\n' || p[plen - 1] == '\r' ||
                            p[plen - 1] == ' '  || p[plen - 1] == '\t')) {
            plen--;
        }
        if (plen >= sizeof(path_buf)) plen = sizeof(path_buf) - 1;
        memcpy(path_buf, p, plen);
        path_buf[plen] = '\0';

        if (!is_reclaimable_anon_pathname(path_buf)) {
            continue;
        }

        proc_vmas++;
        proc_req_bytes += vma_len;

        if (dry_run) {
            continue;
        }

        uint64_t cur = start;
        uint64_t rem = vma_len;
        while (rem > 0) {
            uint64_t chunk = rem > MAX_CHUNK_BYTES ? MAX_CHUNK_BYTES : rem;
            if (batch_cnt >= BATCH_MAX_IOVS ||
                (batch_cnt > 0 && batch_bytes + chunk > MAX_CHUNK_BYTES)) {
                ssize_t adv = flush_iov_batch(pidfd, batch, batch_cnt, &st->enosys);
                if (adv > 0) proc_adv_bytes += (uint64_t)adv;
                batch_cnt = 0;
                batch_bytes = 0;
                if (st->enosys) break;
            }
            batch[batch_cnt].iov_base = (void *)(uintptr_t)cur;
            batch[batch_cnt].iov_len = (size_t)chunk;
            batch_cnt++;
            batch_bytes += chunk;
            cur += chunk;
            rem -= chunk;
        }
        if (st->enosys) break;
    }

    if (!dry_run && !st->enosys && batch_cnt > 0) {
        ssize_t adv = flush_iov_batch(pidfd, batch, batch_cnt, &st->enosys);
        if (adv > 0) proc_adv_bytes += (uint64_t)adv;
    }

    if (pidfd >= 0) close(pidfd);
    fclose(fp);

    if (proc_vmas > 0) {
        st->procs++;
        st->vmas += proc_vmas;
        st->requested_bytes += proc_req_bytes;
        st->advised_bytes += proc_adv_bytes;
        if (verbose) {
            fprintf(stderr, "duo-mem-reclaim: pid=%d comm=%s vmas=%d requestedMb=%.1f advisedMb=%.1f\n",
                    (int)pid, comm, proc_vmas,
                    (double)proc_req_bytes / (1024.0 * 1024.0),
                    (double)proc_adv_bytes / (1024.0 * 1024.0));
        }
    }
}

static int run_zram_wb_flush(void) {
    if (access(ZRAM_WB_FLUSH_PATH, X_OK) != 0) {
        return 0;
    }
    pid_t child = fork();
    if (child < 0) {
        return 0;
    }
    if (child == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) close(devnull);
        }
        char *const argv[] = { (char *)ZRAM_WB_FLUSH_PATH, NULL };
        execv(ZRAM_WB_FLUSH_PATH, argv);
        _exit(127);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) return 0;
    }
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 1 : 0;
}

static void write_last_json_best_effort(const char *json_line) {
    char tmp_path[128];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%d", RECLAIM_LAST_JSON, (int)getpid());
    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    size_t len = strlen(json_line);
    ssize_t wr = write(fd, json_line, len);
    (void)fchmod(fd, 0644);
    close(fd);
    if (wr == (ssize_t)len) {
        if (rename(tmp_path, RECLAIM_LAST_JSON) != 0) {
            unlink(tmp_path);
        }
    } else {
        unlink(tmp_path);
    }
}

static void print_usage(FILE *out) {
    fprintf(out,
        "Usage: duo-mem-reclaim [--game-enter] [--include-steam] [--dry-run] [--no-flush] [--exclude-pid PID] [-v|--verbose]\n"
        "\n"
        "Proactively advises the kernel (process_madvise MADV_PAGEOUT) to page out cold private\n"
        "anonymous VMAs (>=64 KiB) of explicitly allowlisted idle background daemons into zram0,\n"
        "then invokes %s so cold pages land in HS400 eMMC writeback.\n",
        ZRAM_WB_FLUSH_PATH);
}

int main(int argc, char **argv) {
    int game_enter = 0;
    int include_steam = 0;
    int dry_run = 0;
    int no_flush = 0;
    int verbose = 0;
    pid_t exclude_pids[MAX_EXCLUDE_PIDS];
    int exclude_cnt = 0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--game-enter") == 0) {
            game_enter = 1;
        } else if (strcmp(argv[i], "--include-steam") == 0) {
            include_steam = 1;
        } else if (strcmp(argv[i], "--dry-run") == 0) {
            dry_run = 1;
        } else if (strcmp(argv[i], "--no-flush") == 0) {
            no_flush = 1;
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            verbose = 1;
        } else if (strcmp(argv[i], "--exclude-pid") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "duo-mem-reclaim: --exclude-pid requires an argument\n");
                return 2;
            }
            char *endp = NULL;
            long v = strtol(argv[++i], &endp, 10);
            if (!endp || *endp != '\0' || v <= 0) {
                fprintf(stderr, "duo-mem-reclaim: invalid PID '%s'\n", argv[i]);
                return 2;
            }
            if (exclude_cnt < MAX_EXCLUDE_PIDS) {
                exclude_pids[exclude_cnt++] = (pid_t)v;
            }
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(stdout);
            return 0;
        } else {
            fprintf(stderr, "duo-mem-reclaim: unknown option '%s'\n", argv[i]);
            print_usage(stderr);
            return 2;
        }
    }

    uint64_t t0 = mono_ms();
    int lock_fd = -1;
    if (!dry_run) {
        lock_fd = open(RECLAIM_LOCK_PATH, O_CREAT | O_RDWR | O_CLOEXEC, 0644);
        if (lock_fd >= 0) {
            if (flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
                if (errno == EWOULDBLOCK) {
                    close(lock_fd);
                    printf("{\"procs\":0,\"vmas\":0,\"requestedMb\":0.0,\"advisedMb\":0.0,\"flushed\":false,\"dryRun\":false,\"skipped\":\"busy\",\"elapsedMs\":0}\n");
                    return 0;
                }
            }
        }
    }

    pid_t self_pid = getpid();
    pid_t parent_pid = getppid();

    struct reclaim_stats st;
    memset(&st, 0, sizeof(st));

    DIR *proc_dir = opendir("/proc");
    if (!proc_dir) {
        fprintf(stderr, "duo-mem-reclaim: opendir(/proc) failed: %s\n", strerror(errno));
        if (lock_fd >= 0) close(lock_fd);
        return 1;
    }

    struct dirent *de;
    while ((de = readdir(proc_dir)) != NULL) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
        char *endp = NULL;
        long pid_l = strtol(de->d_name, &endp, 10);
        if (!endp || *endp != '\0' || pid_l <= 1) continue;
        pid_t pid = (pid_t)pid_l;
        if (pid == self_pid || pid == parent_pid) continue;

        int excluded = 0;
        for (int j = 0; j < exclude_cnt; ++j) {
            if (exclude_pids[j] == pid) {
                excluded = 1;
                break;
            }
        }
        if (excluded) continue;

        char comm[32];
        if (read_proc_comm(pid, comm, sizeof(comm)) != 0) continue;
        if (!is_allowlisted_comm(comm, include_steam)) continue;
        if (is_proc_zombie_or_dead(pid)) continue;

        reclaim_process(pid, comm, dry_run, verbose, &st);
        if (st.enosys) break;
    }
    closedir(proc_dir);

    int flushed = 0;
    if (!dry_run && !no_flush && !st.enosys && (st.advised_bytes > 0 || game_enter)) {
        flushed = run_zram_wb_flush();
    }

    uint64_t elapsed = mono_ms() - t0;
    double req_mb = (double)st.requested_bytes / (1024.0 * 1024.0);
    double adv_mb = (double)st.advised_bytes / (1024.0 * 1024.0);

    char out_buf[384];
    snprintf(out_buf, sizeof(out_buf),
             "{\"procs\":%d,\"vmas\":%d,\"requestedMb\":%.1f,\"advisedMb\":%.1f,\"flushed\":%s,\"dryRun\":%s,\"elapsedMs\":%llu}\n",
             st.procs, st.vmas, req_mb, adv_mb,
             flushed ? "true" : "false",
             dry_run ? "true" : "false",
             (unsigned long long)elapsed);

    fputs(out_buf, stdout);
    fflush(stdout);

    if (!dry_run) {
        write_last_json_best_effort(out_buf);
    }

    if (lock_fd >= 0) {
        flock(lock_fd, LOCK_UN);
        close(lock_fd);
    }
    return st.enosys ? 1 : 0;
}
