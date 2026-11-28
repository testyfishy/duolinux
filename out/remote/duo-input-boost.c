/*
 * duo-input-boost: Android-style PowerHAL input-boost daemon for DuoLinux (SM6125).
 *
 * Sleeps in epoll_wait(-1) at 0% CPU until a touch, mouse, keyboard, or gamepad
 * event arrives (and watches /dev/input via inotify for late/hotplugged virtual nodes),
 * then raises A73/A53 scaling_min_freq and Adreno 610 min_freq immediately for sub-frame
 * latency, restoring idle floors when the boost window expires.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_DEVS 32
#define INOTIFY_TAG 0xFFFFU
#define BOOST_TAP_MS 1200
#define BOOST_MOVE_MS 350

#define SYS_P4_MIN "/sys/devices/system/cpu/cpufreq/policy4/scaling_min_freq"
#define SYS_P0_MIN "/sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq"
#define SYS_GPU_MIN "/sys/class/devfreq/5900000.gpu/min_freq"

static volatile sig_atomic_t g_stop = 0;

struct input_src {
    int fd;
    dev_t rdev;
    bool is_touch;
};

static struct input_src g_devs[MAX_DEVS];
static int g_ndevs = 0;
static int g_epfd = -1;
static int g_infd = -1;

static int g_fd_p4 = -1;
static int g_fd_p0 = -1;
static int g_fd_gpu = -1;
static bool g_boosted = false;

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

static void write_val(int fd, const char *s) {
    if (fd < 0)
        return;
    ssize_t n = pwrite(fd, s, strlen(s), 0);
    (void)n;
}

static void set_boost(bool on) {
    if (on == g_boosted)
        return;
    if (on) {
        write_val(g_fd_p4, "2016000");
        write_val(g_fd_p0, "1305600");
        write_val(g_fd_gpu, "600000000");
    } else {
        write_val(g_fd_p4, "300000");
        write_val(g_fd_p0, "300000");
        write_val(g_fd_gpu, "320000000");
    }
    g_boosted = on;
}

static bool match_device(const char *name, bool *is_touch) {
    if (strstr(name, "Himax Touchscreen") || strstr(name, "ft5x06")) {
        *is_touch = true;
        return true;
    }
    *is_touch = false;
    return strstr(name, "InputPlumber Mouse") ||
           strstr(name, "InputPlumber Keyboard") ||
           strstr(name, "Microsoft X-Box 360 pad") ||
           strstr(name, "Retroid Pocket Duo Lite Gamepad") ||
           strstr(name, "duo-on-screen keyboard");
}

static bool already_open(dev_t rdev) {
    for (int i = 0; i < MAX_DEVS; i++) {
        if (g_devs[i].fd >= 0 && g_devs[i].rdev == rdev)
            return true;
    }
    return false;
}

static int alloc_slot(void) {
    for (int i = 0; i < MAX_DEVS; i++) {
        if (g_devs[i].fd < 0)
            return i;
    }
    return -1;
}

static void try_open_path(const char *path) {
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return;

    struct stat st;
    if (fstat(fd, &st) < 0 || already_open(st.st_rdev)) {
        close(fd);
        return;
    }

    char name[128] = {0};
    if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) < 0) {
        close(fd);
        return;
    }

    bool is_touch = false;
    if (!match_device(name, &is_touch)) {
        close(fd);
        return;
    }

    int idx = alloc_slot();
    if (idx < 0) {
        close(fd);
        return;
    }

    g_devs[idx].fd = fd;
    g_devs[idx].rdev = st.st_rdev;
    g_devs[idx].is_touch = is_touch;

    struct epoll_event ev = {
        .events = EPOLLIN,
        .data.u32 = (uint32_t)idx,
    };
    if (epoll_ctl(g_epfd, EPOLL_CTL_ADD, fd, &ev) < 0) {
        close(fd);
        g_devs[idx].fd = -1;
        return;
    }
    if (idx >= g_ndevs)
        g_ndevs = idx + 1;
}

static void scan_devices(void) {
    DIR *dir = opendir("/dev/input");
    if (!dir)
        return;

    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        if (strncmp(de->d_name, "event", 5) != 0)
            continue;
        char path[280];
        snprintf(path, sizeof(path), "/dev/input/%s", de->d_name);
        try_open_path(path);
    }
    closedir(dir);
}

static void handle_inotify(void) {
    char buf[1024];
    bool need_scan = false;
    while (read(g_infd, buf, sizeof(buf)) > 0)
        need_scan = true;
    if (need_scan)
        scan_devices();
}

int main(void) {
    for (int i = 0; i < MAX_DEVS; i++)
        g_devs[i].fd = -1;

    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);

    g_fd_p4 = open(SYS_P4_MIN, O_WRONLY | O_CLOEXEC);
    g_fd_p0 = open(SYS_P0_MIN, O_WRONLY | O_CLOEXEC);
    g_fd_gpu = open(SYS_GPU_MIN, O_WRONLY | O_CLOEXEC);

    g_epfd = epoll_create1(EPOLL_CLOEXEC);
    if (g_epfd < 0)
        return 1;

    g_infd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (g_infd >= 0) {
        if (inotify_add_watch(g_infd, "/dev/input", IN_CREATE | IN_ATTRIB) >= 0) {
            struct epoll_event iev = {
                .events = EPOLLIN,
                .data.u32 = INOTIFY_TAG,
            };
            epoll_ctl(g_epfd, EPOLL_CTL_ADD, g_infd, &iev);
        }
    }

    scan_devices();

    uint64_t boost_until = 0;
    struct epoll_event events[16];

    while (!g_stop) {
        int timeout_ms = -1;
        if (g_boosted) {
            uint64_t now = now_ms();
            if (now >= boost_until) {
                set_boost(false);
                timeout_ms = -1;
            } else {
                uint64_t rem = boost_until - now;
                timeout_ms = rem > 5000 ? 5000 : (int)rem;
            }
        }

        int n = epoll_wait(g_epfd, events, 16, timeout_ms);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0) {
            set_boost(false);
            continue;
        }

        uint64_t now = now_ms();
        uint64_t new_dur = 0;

        for (int i = 0; i < n; i++) {
            uint32_t tag = events[i].data.u32;
            if (tag == INOTIFY_TAG) {
                handle_inotify();
                continue;
            }
            if (tag >= (uint32_t)g_ndevs || g_devs[tag].fd < 0)
                continue;

            int fd = g_devs[tag].fd;
            bool is_touch = g_devs[tag].is_touch;

            if (events[i].events & (EPOLLERR | EPOLLHUP)) {
                epoll_ctl(g_epfd, EPOLL_CTL_DEL, fd, NULL);
                close(fd);
                g_devs[tag].fd = -1;
                continue;
            }

            struct input_event iev[32];
            ssize_t rd;
            while ((rd = read(fd, iev, sizeof(iev))) > 0) {
                size_t cnt = (size_t)rd / sizeof(struct input_event);
                for (size_t k = 0; k < cnt; k++) {
                    if (iev[k].type == EV_KEY) {
                        if (iev[k].value == 0) {
                            if (BOOST_TAP_MS > new_dur)
                                new_dur = BOOST_TAP_MS;
                        } else if (BOOST_MOVE_MS > new_dur) {
                            new_dur = BOOST_MOVE_MS;
                        }
                    } else if (iev[k].type == EV_REL ||
                               (is_touch && iev[k].type == EV_ABS)) {
                        if (BOOST_MOVE_MS > new_dur)
                            new_dur = BOOST_MOVE_MS;
                    }
                }
            }
        }

        if (new_dur > 0) {
            uint64_t candidate = now + new_dur;
            if (candidate > boost_until)
                boost_until = candidate;
            set_boost(true);
        }
    }

    set_boost(false);
    for (int i = 0; i < g_ndevs; i++) {
        if (g_devs[i].fd >= 0)
            close(g_devs[i].fd);
    }
    if (g_infd >= 0) close(g_infd);
    if (g_fd_p4 >= 0) close(g_fd_p4);
    if (g_fd_p0 >= 0) close(g_fd_p0);
    if (g_fd_gpu >= 0) close(g_fd_gpu);
    if (g_epfd >= 0) close(g_epfd);
    return 0;
}
