// Suspend when the lid is genuinely closed (2s dwell debounce over SW_LID).

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <linux/input.h>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

const char *kDeviceName = "gpio-keys-lid";
constexpr int kTickMs = 250;
constexpr double kCloseDwellSec = 2.0;

volatile std::sig_atomic_t gStop = 0;

void handleSignal(int) {
    gStop = 1;
}

double monoNow() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

void runExec(const std::vector<const char *> &argv) {
    pid_t pid = ::fork();
    if (pid < 0)
        return;
    if (pid == 0) {
        std::vector<char *> mutArgs;
        mutArgs.reserve(argv.size() + 1);
        for (const char *a : argv)
            mutArgs.push_back(const_cast<char *>(a));
        mutArgs.push_back(nullptr);
        ::execvp(mutArgs[0], mutArgs.data());
        _exit(127);
    }
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
}

std::string findDevice() {
    std::ifstream in("/proc/bus/input/devices");
    if (!in)
        return {};
    std::string line;
    std::string curName;
    while (std::getline(in, line)) {
        if (line.rfind("N: Name=", 0) == 0) {
            curName = line.substr(8);
            while (!curName.empty() && (curName.back() == '\r' || curName.back() == ' '))
                curName.pop_back();
            if (curName.size() >= 2 && curName.front() == '"' && curName.back() == '"')
                curName = curName.substr(1, curName.size() - 2);
        } else if (line.rfind("H: Handlers=", 0) == 0 && curName == kDeviceName) {
            std::istringstream ss(line.substr(12));
            std::string tok;
            while (ss >> tok) {
                if (tok.rfind("event", 0) == 0)
                    return "/dev/input/" + tok;
            }
        }
    }
    return {};
}

int switchClosed(int fd) {
    unsigned char buf[8]{};
    if (::ioctl(fd, EVIOCGSW(sizeof(buf)), buf) < 0)
        return -1;
    return static_cast<int>(buf[0] & 1u);
}

void writeQuiet(const char *path, const char *val) {
    std::ofstream out(path);
    if (out)
        out << val;
}

void blank(bool writeOff) {
    if (writeOff) {
        runExec({"systemctl", "stop", "duo-brightness-guard"});
        writeQuiet("/sys/class/backlight/backlight/brightness", "0");
        writeQuiet("/sys/class/backlight/serial0-0/brightness", "0");
    } else {
        writeQuiet("/sys/class/backlight/backlight/brightness", "150");
        writeQuiet("/sys/class/backlight/serial0-0/brightness", "255");
        runExec({"systemctl", "start", "duo-brightness-guard"});
    }
}

}  // namespace

int main() {
    struct sigaction sa{};
    sa.sa_handler = handleSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);

    int fd = -1;
    bool pendingClose = false;
    double closeStartedAt = 0.0;

    while (!gStop) {
        if (fd < 0) {
            std::string path = findDevice();
            if (path.empty()) {
                ::poll(nullptr, 0, 2000);
                continue;
            }
            fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
            if (fd < 0) {
                ::poll(nullptr, 0, 2000);
                continue;
            }
            int st = switchClosed(fd);
            std::printf("duo-lid: watching %s (switch reports %s)\n",
                        path.c_str(), (st == 1) ? "closed" : "open");
            std::fflush(stdout);
        }

        struct pollfd pfd{fd, POLLIN, 0};
        int pr = ::poll(&pfd, 1, kTickMs);
        if (pr > 0 && (pfd.revents & POLLIN)) {
            struct input_event evs[32];
            ssize_t n = ::read(fd, evs, sizeof(evs));
            if (n < 0) {
                if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                    ::close(fd);
                    fd = -1;
                    continue;
                }
            } else if (n == 0) {
                ::close(fd);
                fd = -1;
                continue;
            } else {
                size_t cnt = static_cast<size_t>(n) / sizeof(struct input_event);
                for (size_t i = 0; i < cnt; ++i) {
                    if (evs[i].type != EV_SW || evs[i].code != SW_LID)
                        continue;
                    if (evs[i].value != 0) {
                        pendingClose = true;
                        closeStartedAt = monoNow();
                        std::printf("duo-lid: lid closed, waiting before suspending\n");
                        std::fflush(stdout);
                    } else {
                        if (pendingClose) {
                            std::printf("duo-lid: lid reopened, canceling suspend\n");
                            std::fflush(stdout);
                        }
                        pendingClose = false;
                        blank(false);
                    }
                }
            }
        } else if (pr > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            ::close(fd);
            fd = -1;
            continue;
        }

        if (pendingClose && (monoNow() - closeStartedAt) >= kCloseDwellSec) {
            pendingClose = false;
            int st = switchClosed(fd);
            if (st != 1) {
                std::printf("duo-lid: close ignored, switch now reports state %d\n", st);
                std::fflush(stdout);
                blank(false);
                continue;
            }
            std::printf("duo-lid: lid still closed, suspending\n");
            std::fflush(stdout);
            blank(true);
            runExec({"systemctl", "suspend"});
        }
    }

    if (fd >= 0)
        ::close(fd);
    return 0;
}
