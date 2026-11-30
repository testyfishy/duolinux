// duo-touch-rclick: Zero-CPU epoll daemon converting stationary single-finger
// long-press (500..1600 ms) on DSI-1 (Himax) and DP-1 (ft5x06) touchscreens
// into a native pointer right-click (BTN_RIGHT) at the exact touched pixel,
// fired 20 ms after finger lift with an LRA haptic tick at arm time so popup
// context menus (Firefox, Plasma, Qt6, GTK) stay open and Paste works cleanly.

#include <linux/input.h>
#include <linux/uinput.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/timerfd.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string>
#include <time.h>
#include <unistd.h>
#include <vector>

namespace {

volatile sig_atomic_t g_running = 1;

void onSignal(int) {
    g_running = 0;
}

uint64_t monoNowMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ULL +
           static_cast<uint64_t>(ts.tv_nsec) / 1000000ULL;
}

std::string readTrimmedFile(const std::string &path) {
    FILE *f = std::fopen(path.c_str(), "r");
    if (!f)
        return {};
    char buf[256]{};
    std::string out;
    if (std::fgets(buf, sizeof(buf), f)) {
        out = buf;
        while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' '))
            out.pop_back();
    }
    std::fclose(f);
    return out;
}

bool isEnabledPref() {
    const char *home = std::getenv("HOME");
    const std::string path = std::string((home && *home) ? home : "/home/duo") +
                             "/.config/duo/touch-longpress-rclick";
    const std::string v = readTrimmedFile(path);
    if (v.empty())
        return true; // Default ON
    return !(v == "0" || v == "off" || v == "false" || v == "OFF");
}

bool isOskOpen() {
    const char *xdg = std::getenv("XDG_RUNTIME_DIR");
    const std::string p = std::string((xdg && *xdg) ? xdg : "/run/user/1000") + "/duo-osk.on";
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0;
}

std::string findInputEventByName(const char *needle) {
    DIR *dp = ::opendir("/sys/class/input");
    if (!dp)
        return {};
    std::string found;
    while (struct dirent *ent = ::readdir(dp)) {
        if (std::strncmp(ent->d_name, "event", 5) != 0)
            continue;
        const std::string name = readTrimmedFile(
            std::string("/sys/class/input/") + ent->d_name + "/device/name");
        if (name.find(needle) != std::string::npos) {
            found = std::string("/dev/input/") + ent->d_name;
            break;
        }
    }
    ::closedir(dp);
    return found;
}

void playLraPulse(int duration_ms) {
    static std::string hap_dev;
    if (hap_dev.empty())
        hap_dev = findInputEventByName("aw86927");
    if (hap_dev.empty())
        return;

    const int fd = ::open(hap_dev.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return;

    struct input_event gain{};
    gain.type = EV_FF;
    gain.code = FF_GAIN;
    gain.value = 0xD000;
    ssize_t ignored = ::write(fd, &gain, sizeof(gain));
    (void)ignored;

    struct ff_effect eff{};
    eff.type = FF_RUMBLE;
    eff.id = -1;
    eff.u.rumble.strong_magnitude = 0x8000;
    eff.u.rumble.weak_magnitude = 0x8000;
    eff.replay.length = static_cast<uint16_t>(std::clamp(duration_ms, 10, 40));
    if (::ioctl(fd, EVIOCSFF, &eff) == 0) {
        struct input_event play{};
        play.type = EV_FF;
        play.code = static_cast<uint16_t>(eff.id);
        play.value = 1;
        ignored = ::write(fd, &play, sizeof(play));
        (void)ignored;
        ::usleep(static_cast<useconds_t>(duration_ms + 8) * 1000U);
        ::ioctl(fd, EVIOCRMFF, eff.id);
    }
    ::close(fd);
}

int createAbsPointerUinput(const char *dev_name, int max_x, int max_y) {
    const int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return -1;

    ::ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ::ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
    ::ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);
    ::ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ::ioctl(fd, UI_SET_ABSBIT, ABS_X);
    ::ioctl(fd, UI_SET_ABSBIT, ABS_Y);
    ::ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);

    struct uinput_abs_setup abs_x{};
    abs_x.code = ABS_X;
    abs_x.absinfo.minimum = 0;
    abs_x.absinfo.maximum = max_x;
    ::ioctl(fd, UI_ABS_SETUP, &abs_x);

    struct uinput_abs_setup abs_y{};
    abs_y.code = ABS_Y;
    abs_y.absinfo.minimum = 0;
    abs_y.absinfo.maximum = max_y;
    ::ioctl(fd, UI_ABS_SETUP, &abs_y);

    struct uinput_setup usetup{};
    usetup.id.bustype = BUS_VIRTUAL;
    usetup.id.vendor = 0x1209;
    usetup.id.product = 0xD002;
    usetup.id.version = 1;
    std::snprintf(usetup.name, UINPUT_MAX_NAME_SIZE, "%s", dev_name);
    if (::ioctl(fd, UI_DEV_SETUP, &usetup) < 0 || ::ioctl(fd, UI_DEV_CREATE) < 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

void emitUinput(int fd, uint16_t type, uint16_t code, int32_t value) {
    struct input_event ev{};
    ev.type = type;
    ev.code = code;
    ev.value = value;
    ssize_t ignored = ::write(fd, &ev, sizeof(ev));
    (void)ignored;
}

void emitRightClickAt(int ufd, int x, int y) {
    if (ufd < 0)
        return;
    // Warp pointer to exact touched coordinate on the mapped display output
    emitUinput(ufd, EV_ABS, ABS_X, x);
    emitUinput(ufd, EV_ABS, ABS_Y, y);
    emitUinput(ufd, EV_SYN, SYN_REPORT, 0);
    ::usleep(12 * 1000);

    // Emit clean right-click press + release
    emitUinput(ufd, EV_KEY, BTN_RIGHT, 1);
    emitUinput(ufd, EV_SYN, SYN_REPORT, 0);
    ::usleep(24 * 1000);
    emitUinput(ufd, EV_KEY, BTN_RIGHT, 0);
    emitUinput(ufd, EV_SYN, SYN_REPORT, 0);
}

struct TouchMonitor {
    const char *match_name = "";
    const char *uinput_name = "";
    bool is_bottom_panel = false;
    int max_x = 1079;
    int max_y = 1919;

    int ev_fd = -1;
    int uinput_fd = -1;
    int timer_fd = -1;

    // Multi-touch slot tracking (0..9)
    static constexpr int kMaxSlots = 10;
    int cur_slot = 0;
    int32_t slot_tid[kMaxSlots]{};
    int slot_x[kMaxSlots]{};
    int slot_y[kMaxSlots]{};

    bool tracking = false;
    bool armed = false;
    bool cancelled = false;
    int start_x = 0;
    int start_y = 0;
    int last_x = 0;
    int last_y = 0;
    uint64_t down_ms = 0;

    static constexpr int kHoldArmMs = 500;
    static constexpr int kHoldMaxMs = 1600; // Cancel on Cinema Dim 2s holds
    static constexpr int kDriftTolSq = 24 * 24;

    void initSlots() {
        for (int i = 0; i < kMaxSlots; ++i)
            slot_tid[i] = -1;
    }

    int activeFingerCount() const {
        int c = 0;
        for (int i = 0; i < kMaxSlots; ++i) {
            if (slot_tid[i] >= 0)
                ++c;
        }
        return c;
    }

    void disarmTimer() {
        if (timer_fd < 0)
            return;
        struct itimerspec its{};
        ::timerfd_settime(timer_fd, 0, &its, nullptr);
    }

    void armTimerMs(int ms) {
        if (timer_fd < 0)
            return;
        struct itimerspec its{};
        its.it_value.tv_sec = ms / 1000;
        its.it_value.tv_nsec = (ms % 1000) * 1000000L;
        ::timerfd_settime(timer_fd, 0, &its, nullptr);
    }

    void handleEvdev() {
        struct input_event evs[64];
        while (true) {
            const ssize_t n = ::read(ev_fd, evs, sizeof(evs));
            if (n <= 0)
                break;
            const size_t cnt = static_cast<size_t>(n) / sizeof(struct input_event);
            for (size_t i = 0; i < cnt; ++i) {
                const auto &e = evs[i];
                if (e.type == EV_ABS) {
                    if (e.code == ABS_MT_SLOT) {
                        cur_slot = std::clamp(e.value, 0, kMaxSlots - 1);
                    } else if (e.code == ABS_MT_TRACKING_ID) {
                        slot_tid[cur_slot] = e.value;
                    } else if (e.code == ABS_MT_POSITION_X) {
                        slot_x[cur_slot] = e.value;
                    } else if (e.code == ABS_MT_POSITION_Y) {
                        slot_y[cur_slot] = e.value;
                    }
                } else if (e.type == EV_SYN && e.code == SYN_REPORT) {
                    onSyncFrame();
                }
            }
        }
    }

    void onSyncFrame() {
        const int fingers = activeFingerCount();
        if (fingers == 0) {
            const bool fire = (tracking && armed && !cancelled);
            const uint64_t held_ms = monoNowMs() - down_ms;
            const int fx = last_x;
            const int fy = last_y;
            tracking = false;
            armed = false;
            cancelled = false;
            disarmTimer();

            if (fire && held_ms >= static_cast<uint64_t>(kHoldArmMs) &&
                held_ms <= static_cast<uint64_t>(kHoldMaxMs) && isEnabledPref()) {
                if (!(is_bottom_panel && isOskOpen())) {
                    // Wait 22 ms after touch_up so the app finishes processing touch release,
                    // then emit genuine pointer warp + BTN_RIGHT so popup menus stay open!
                    ::usleep(22 * 1000);
                    emitRightClickAt(uinput_fd, fx, fy);
                }
            }
            return;
        }

        if (fingers > 1) {
            if (tracking) {
                cancelled = true;
                armed = false;
                disarmTimer();
            }
            return;
        }

        // Exactly 1 finger down: find its slot
        int s = -1;
        for (int i = 0; i < kMaxSlots; ++i) {
            if (slot_tid[i] >= 0) {
                s = i;
                break;
            }
        }
        if (s < 0)
            return;

        const int x = slot_x[s];
        const int y = slot_y[s];

        if (!tracking) {
            tracking = true;
            armed = false;
            cancelled = false;
            start_x = last_x = x;
            start_y = last_y = y;
            down_ms = monoNowMs();
            if (isEnabledPref() && !(is_bottom_panel && isOskOpen())) {
                armTimerMs(kHoldArmMs);
            } else {
                cancelled = true;
            }
            return;
        }

        last_x = x;
        last_y = y;
        if (!cancelled) {
            const int dx = x - start_x;
            const int dy = y - start_y;
            if (dx * dx + dy * dy > kDriftTolSq) {
                cancelled = true;
                armed = false;
                disarmTimer();
            }
        }
    }

    void handleTimer() {
        uint64_t exp = 0;
        while (::read(timer_fd, &exp, sizeof(exp)) == sizeof(exp)) {}
        if (!tracking || cancelled)
            return;
        if (is_bottom_panel && isOskOpen()) {
            cancelled = true;
            return;
        }
        if (!armed) {
            armed = true;
            // Subtle tactile tick telling the user right-click is armed (lift finger to open menu!)
            playLraPulse(18);
            armTimerMs(kHoldMaxMs - kHoldArmMs);
        } else {
            // Held beyond 1.6s (e.g. Cinema Dim 2s unlock) -> disarm cleanly
            armed = false;
            cancelled = true;
        }
    }
};

} // namespace

int main() {
    std::signal(SIGTERM, onSignal);
    std::signal(SIGINT, onSignal);

    TouchMonitor mons[2];
    mons[0].match_name = "Himax Touchscreen";
    mons[0].uinput_name = "duo-rclick-top";
    mons[0].is_bottom_panel = false;
    mons[0].max_x = 1079;
    mons[0].max_y = 1919;

    mons[1].match_name = "ft5x06";
    mons[1].uinput_name = "duo-rclick-bot";
    mons[1].is_bottom_panel = true;
    mons[1].max_x = 1279;
    mons[1].max_y = 959;

    const int epfd = ::epoll_create1(EPOLL_CLOEXEC);
    if (epfd < 0)
        return 1;

    int active = 0;
    for (int i = 0; i < 2; ++i) {
        mons[i].initSlots();
        const std::string dev = findInputEventByName(mons[i].match_name);
        if (dev.empty())
            continue;
        mons[i].ev_fd = ::open(dev.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (mons[i].ev_fd < 0)
            continue;
        struct input_absinfo ax{}, ay{};
        if (::ioctl(mons[i].ev_fd, EVIOCGABS(ABS_MT_POSITION_X), &ax) == 0 && ax.maximum > 0)
            mons[i].max_x = ax.maximum;
        if (::ioctl(mons[i].ev_fd, EVIOCGABS(ABS_MT_POSITION_Y), &ay) == 0 && ay.maximum > 0)
            mons[i].max_y = ay.maximum;

        mons[i].uinput_fd = createAbsPointerUinput(mons[i].uinput_name, mons[i].max_x, mons[i].max_y);
        mons[i].timer_fd = ::timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
        if (mons[i].uinput_fd < 0 || mons[i].timer_fd < 0) {
            if (mons[i].ev_fd >= 0) ::close(mons[i].ev_fd);
            if (mons[i].uinput_fd >= 0) ::close(mons[i].uinput_fd);
            if (mons[i].timer_fd >= 0) ::close(mons[i].timer_fd);
            mons[i].ev_fd = mons[i].uinput_fd = mons[i].timer_fd = -1;
            continue;
        }

        struct epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.u32 = static_cast<uint32_t>(i * 2);
        ::epoll_ctl(epfd, EPOLL_CTL_ADD, mons[i].ev_fd, &ev);

        ev.data.u32 = static_cast<uint32_t>(i * 2 + 1);
        ::epoll_ctl(epfd, EPOLL_CTL_ADD, mons[i].timer_fd, &ev);
        ++active;
    }

    if (active == 0) {
        std::fprintf(stderr, "duo-touch-rclick: no touchscreens or /dev/uinput accessible\n");
        ::close(epfd);
        return 1;
    }

    struct epoll_event out[8];
    while (g_running) {
        const int n = ::epoll_wait(epfd, out, 8, -1);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        for (int i = 0; i < n; ++i) {
            const uint32_t tag = out[i].data.u32;
            const int idx = static_cast<int>(tag / 2);
            if (tag % 2 == 0)
                mons[idx].handleEvdev();
            else
                mons[idx].handleTimer();
        }
    }

    for (int i = 0; i < 2; ++i) {
        if (mons[i].timer_fd >= 0) ::close(mons[i].timer_fd);
        if (mons[i].ev_fd >= 0) ::close(mons[i].ev_fd);
        if (mons[i].uinput_fd >= 0) {
            ::ioctl(mons[i].uinput_fd, UI_DEV_DESTROY);
            ::close(mons[i].uinput_fd);
        }
    }
    ::close(epfd);
    return 0;
}
