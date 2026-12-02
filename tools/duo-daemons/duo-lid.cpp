// Suspend when the lid is genuinely closed (2s dwell debounce over SW_LID).

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <linux/input.h>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "duo-backlight-detect.hpp"

namespace fs = std::filesystem;

namespace {

const char *kDeviceName = "gpio-keys-lid";
constexpr int kTickMs = 250;
constexpr double kCloseDwellSec = 2.0;
constexpr double kAudioPollSec = 2.0;
constexpr double kAudioEndGraceSec = 10.0;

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

void writeQuiet(const fs::path &path, const std::string &val) {
    std::ofstream out(path);
    if (out)
        out << val;
}

int readIntOr(const fs::path &path, int fallback) {
    std::ifstream in(path);
    int v = fallback;
    if (in && (in >> v) && v > 0)
        return v;
    return fallback;
}

void blank(bool writeOff) {
    const fs::path blRoot("/sys/class/backlight");
    const duobl::BacklightPair bls = duobl::detectBacklights(blRoot);
    if (writeOff) {
        runExec({"systemctl", "stop", "duo-brightness-guard"});
        if (!bls.top.empty())
            writeQuiet(blRoot / bls.top / "brightness", "0");
        if (!bls.bottom.empty())
            writeQuiet(blRoot / bls.bottom / "brightness", "0");
    } else {
        if (!bls.top.empty()) {
            const int topMax = readIntOr(blRoot / bls.top / "max_brightness", 255);
            const int topRestore = (topMax == 255) ? 150 : std::max(1, topMax * 60 / 100);
            writeQuiet(blRoot / bls.top / "brightness", std::to_string(topRestore));
        }
        if (!bls.bottom.empty()) {
            const int botMax = readIntOr(blRoot / bls.bottom / "max_brightness", 255);
            writeQuiet(blRoot / bls.bottom / "brightness", std::to_string(botMax));
        }
        runExec({"systemctl", "start", "duo-brightness-guard"});
    }
}

bool isAudioKeepAwakeActive() {
    std::error_code ec;
    const fs::path runUser("/run/user");
    if (!fs::exists(runUser, ec))
        return false;
    for (const auto &entry : fs::directory_iterator(runUser, ec)) {
        if (!entry.is_directory(ec))
            continue;
        const fs::path flag = entry.path() / "duo-audio-keepawake.pid";
        if (!fs::exists(flag, ec))
            continue;
        std::ifstream in(flag);
        long pid = 0;
        if (in && (in >> pid) && pid > 1) {
            if (::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM)
                return true;
        }
        // Clean up stale PID file from a dead/crashed process so normal suspend always works.
        fs::remove(flag, ec);
    }
    return false;
}

std::string readPowerProfile() {
    int pipefd[2]{-1, -1};
    if (::pipe(pipefd) != 0)
        return "balanced";
    pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        return "balanced";
    }
    if (pid == 0) {
        ::close(pipefd[0]);
        ::dup2(pipefd[1], STDOUT_FILENO);
        ::close(pipefd[1]);
        ::execlp("powerprofilesctl", "powerprofilesctl", "get", nullptr);
        _exit(127);
    }
    ::close(pipefd[1]);
    std::string out;
    char buf[128];
    ssize_t r;
    while ((r = ::read(pipefd[0], buf, sizeof(buf))) > 0)
        out.append(buf, static_cast<size_t>(r));
    ::close(pipefd[0]);
    int st = 0;
    while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' '))
        out.pop_back();
    if (out != "performance" && out != "balanced" && out != "power-saver")
        return "balanced";
    return out;
}

void setPowerProfile(const std::string &profile) {
    if (profile.empty())
        return;
    runExec({"powerprofilesctl", "set", profile.c_str()});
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
    bool inLowPowerAudio = false;
    double closeStartedAt = 0.0;
    double lastAudioCheckAt = 0.0;
    double audioEndedAt = 0.0;
    std::string savedProfile = "balanced";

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
                        if (!inLowPowerAudio) {
                            pendingClose = true;
                            closeStartedAt = monoNow();
                            std::printf("duo-lid: lid closed, waiting before suspending\n");
                            std::fflush(stdout);
                        }
                    } else {
                        if (pendingClose) {
                            std::printf("duo-lid: lid reopened, canceling suspend\n");
                            std::fflush(stdout);
                        }
                        pendingClose = false;
                        if (inLowPowerAudio) {
                            std::printf("duo-lid: lid reopened from low-power audio mode, restoring screens & profile (%s)\n",
                                        savedProfile.c_str());
                            std::fflush(stdout);
                            inLowPowerAudio = false;
                            audioEndedAt = 0.0;
                            setPowerProfile(savedProfile);
                        }
                        blank(false);
                    }
                }
            }
        } else if (pr > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            ::close(fd);
            fd = -1;
            continue;
        }

        const double now = monoNow();
        if (pendingClose && (now - closeStartedAt) >= kCloseDwellSec) {
            pendingClose = false;
            int st = switchClosed(fd);
            if (st != 1) {
                std::printf("duo-lid: close ignored, switch now reports state %d\n", st);
                std::fflush(stdout);
                blank(false);
                continue;
            }
            if (isAudioKeepAwakeActive()) {
                std::printf("duo-lid: lid closed with background audio active — blanking screens & switching to power-saver\n");
                std::fflush(stdout);
                savedProfile = readPowerProfile();
                inLowPowerAudio = true;
                lastAudioCheckAt = now;
                audioEndedAt = 0.0;
                blank(true);
                setPowerProfile("power-saver");
            } else {
                std::printf("duo-lid: lid still closed, suspending\n");
                std::fflush(stdout);
                blank(true);
                runExec({"systemctl", "suspend"});
            }
        }

        if (inLowPowerAudio && (now - lastAudioCheckAt) >= kAudioPollSec) {
            lastAudioCheckAt = now;
            if (switchClosed(fd) != 1) {
                inLowPowerAudio = false;
                audioEndedAt = 0.0;
                setPowerProfile(savedProfile);
                blank(false);
                continue;
            }
            if (isAudioKeepAwakeActive()) {
                audioEndedAt = 0.0;
            } else {
                if (audioEndedAt <= 0.0) {
                    audioEndedAt = now;
                } else if ((now - audioEndedAt) >= kAudioEndGraceSec) {
                    std::printf("duo-lid: background audio finished with lid closed — suspending now\n");
                    std::fflush(stdout);
                    inLowPowerAudio = false;
                    audioEndedAt = 0.0;
                    setPowerProfile(savedProfile);
                    blank(true);
                    runExec({"systemctl", "suspend"});
                }
            }
        }
    }

    if (inLowPowerAudio) {
        setPowerProfile(savedProfile);
        blank(false);
    }
    if (fd >= 0)
        ::close(fd);
    return 0;
}
