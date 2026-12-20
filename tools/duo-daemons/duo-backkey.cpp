// Duo pad, window-swap, 3s bottom-screen hold, and Plasma bottom brightness sync daemon.

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <linux/input.h>
#include <linux/uinput.h>
#include <map>
#include <mutex>
#include <optional>
#include <poll.h>
#include <regex>
#include <sstream>
#include <string>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr double kHoldCloseSec = 2.0;
constexpr double kHoldBottomToggleSec = 3.0;
constexpr double kOverlayShowDelaySec = 0.25;
constexpr double kHoldCancelTapCutoffSec = 0.55;
constexpr int kHoldPollMs = 30;
constexpr int kScrollTickMs = 5;
constexpr int kIdleTickMs = 250;
constexpr int kVolStepPct = 5;
constexpr int kVolSoftMaxPct = 100;
constexpr int kVolBoostMaxPct = 125;
constexpr double kVolRepeatDelaySec = 0.35;
constexpr double kVolRepeatIntervalSec = 0.16;
constexpr double kVolBoostHoldSec = 0.70;
constexpr double kVolBoostStepSec = 0.24;
constexpr double kScrollDeadzone = 0.12;
constexpr double kScrollMaxHiResPerSec = 2400.0;
constexpr int kHiResStep = 120;

const char *kBottomOffFlag = "/run/duo-bottom-off";
const char *kConfigPath = "/etc/duo/controller.json";
const char *kScrollDirPath = "/etc/duo/scroll-direction";
const char *kScrollSourcePath = "/etc/duo/scroll-source";
const char *kOverlayBin = "/usr/local/bin/duo-hold-overlay";

const char *kWatchedDevices[] = {
    "gpio-keys",
    "pm8941_resin",
    "InputPlumber Keyboard",
    "duo-on-screen keyboard",
    "Retroid Pocket Duo Lite Gamepad",
    "Sony Interactive Entertainment DualSense Wireless Controller",
};

volatile std::sig_atomic_t gStop = 0;

void handleSignal(int) {
    gStop = 1;
}

double monoNow() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

void ensureSessionEnv() {
    const uid_t uid = ::getuid();
    std::string runtimeDir = "/run/user/" + std::to_string(uid);
    std::string dbusAddr = "unix:path=" + runtimeDir + "/bus";
    ::setenv("XDG_RUNTIME_DIR", runtimeDir.c_str(), 0);
    ::setenv("WAYLAND_DISPLAY", "wayland-0", 0);
    ::setenv("DBUS_SESSION_BUS_ADDRESS", dbusAddr.c_str(), 0);
}

std::string readTrimmed(const char *path) {
    std::ifstream in(path);
    if (!in)
        return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string s = ss.str();
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' '))
        s.pop_back();
    return s;
}

std::string toLower(std::string s) {
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int runExecWait(const std::vector<const char *> &argv, std::string *stdoutOut = nullptr) {
    int pipefd[2] = {-1, -1};
    if (stdoutOut && ::pipe(pipefd) != 0)
        return 1;

    pid_t pid = ::fork();
    if (pid < 0) {
        if (stdoutOut) {
            ::close(pipefd[0]);
            ::close(pipefd[1]);
        }
        return 1;
    }
    if (pid == 0) {
        if (stdoutOut) {
            ::close(pipefd[0]);
            ::dup2(pipefd[1], STDOUT_FILENO);
            ::close(pipefd[1]);
        } else {
            int devnull = ::open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                ::dup2(devnull, STDOUT_FILENO);
                ::dup2(devnull, STDERR_FILENO);
                ::close(devnull);
            }
        }
        std::vector<char *> mutArgs;
        mutArgs.reserve(argv.size() + 1);
        for (const char *a : argv)
            mutArgs.push_back(const_cast<char *>(a));
        mutArgs.push_back(nullptr);
        ::execvp(mutArgs[0], mutArgs.data());
        _exit(127);
    }

    if (stdoutOut) {
        ::close(pipefd[1]);
        stdoutOut->clear();
        char buf[1024];
        ssize_t r;
        while ((r = ::read(pipefd[0], buf, sizeof(buf))) > 0)
            stdoutOut->append(buf, static_cast<size_t>(r));
        ::close(pipefd[0]);
    }
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

void spawnDetached(const std::vector<const char *> &argv) {
    pid_t pid = ::fork();
    if (pid < 0)
        return;
    if (pid == 0) {
        pid_t inner = ::fork();
        if (inner == 0) {
            int devnull = ::open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                ::dup2(devnull, STDOUT_FILENO);
                ::dup2(devnull, STDERR_FILENO);
                ::close(devnull);
            }
            std::vector<char *> mutArgs;
            mutArgs.reserve(argv.size() + 1);
            for (const char *a : argv)
                mutArgs.push_back(const_cast<char *>(a));
            mutArgs.push_back(nullptr);
            ::execvp(mutArgs[0], mutArgs.data());
            _exit(127);
        }
        _exit(0);
    }
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
}

bool scrollEnabled() {
    static double cachedAt = -10.0;
    static bool cachedVal = true;
    const double now = monoNow();
    if (now - cachedAt < 5.0)
        return cachedVal;
    std::string v = toLower(readTrimmed(kScrollSourcePath));
    cachedVal = (v != "inputplumber" && v != "wheel");
    cachedAt = now;
    return cachedVal;
}

bool naturalScroll() {
    static double cachedAt = -10.0;
    static bool cachedVal = true;
    const double now = monoNow();
    if (now - cachedAt < 1.0)
        return cachedVal;
    std::string v = toLower(readTrimmed(kScrollDirPath));
    cachedVal = (v != "standard" && v != "inverted" && v != "off");
    cachedAt = now;
    return cachedVal;
}

std::string duoUserConfigPath(const char *name) {
    const char *home = std::getenv("HOME");
    std::string base = (home && *home) ? std::string(home) : std::string("/home/duo");
    return base + "/.config/duo/" + name;
}

bool readUserBoolSetting(const char *name, bool defaultVal = true) {
    const std::string path = duoUserConfigPath(name);
    const std::string v = toLower(readTrimmed(path.c_str()));
    if (v.empty())
        return defaultVal;
    if (v == "off" || v == "0" || v == "false" || v == "no")
        return false;
    if (v == "on" || v == "1" || v == "true" || v == "yes")
        return true;
    return defaultVal;
}

bool selectHoldCloseEnabled() {
    return readUserBoolSetting("select-hold-close", true);
}

bool closeHoldAnimEnabled() {
    return readUserBoolSetting("anim-hold-close", true);
}

bool bottomHoldAnimEnabled() {
    return readUserBoolSetting("anim-hold-bottom", true);
}

pid_t spawnOverlay(const char *mode, int durationMs, int elapsedMs) {
    if (::access(kOverlayBin, X_OK) != 0)
        return -1;
    std::string durStr = std::to_string(durationMs);
    std::string elapStr = std::to_string(elapsedMs);
    pid_t pid = ::fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            ::dup2(devnull, STDOUT_FILENO);
            ::dup2(devnull, STDERR_FILENO);
            ::close(devnull);
        }
        const char *argv[] = {
            kOverlayBin,
            "--mode", mode,
            "--duration-ms", durStr.c_str(),
            "--elapsed-ms", elapStr.c_str(),
            nullptr,
        };
        ::execv(kOverlayBin, const_cast<char *const *>(argv));
        _exit(127);
    }
    return pid;
}

void stopOverlay(pid_t &pid) {
    if (pid <= 0)
        return;
    ::kill(pid, SIGTERM);
    int status = 0;
    for (int i = 0; i < 16; ++i) {
        pid_t r = ::waitpid(pid, &status, WNOHANG);
        if (r == pid || r < 0) {
            pid = -1;
            return;
        }
        ::usleep(5000);
    }
    ::kill(pid, SIGKILL);
    ::waitpid(pid, &status, 0);
    pid = -1;
}

std::string homeAction() {
    std::string json = readTrimmed(kConfigPath);
    if (json.empty())
        return "launcher";
    static const std::regex re(R"DELIM("home"\s*:\s*"([^"]*)")DELIM");
    std::smatch m;
    if (std::regex_search(json, m, re))
        return m[1].str();
    return "launcher";
}

// ------------------------------------------------------------------
// Native sd-bus KWin global shortcut invocations
// ------------------------------------------------------------------
void invokeKwinShortcut(sd_bus *&bus, const char *shortcut) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!bus) {
            if (sd_bus_open_user(&bus) < 0) {
                bus = nullptr;
                return;
            }
        }
        sd_bus_error err = SD_BUS_ERROR_NULL;
        int rc = sd_bus_call_method(
            bus,
            "org.kde.kglobalaccel",
            "/component/kwin",
            "org.kde.kglobalaccel.Component",
            "invokeShortcut",
            &err,
            nullptr,
            "s",
            shortcut);
        sd_bus_error_free(&err);
        if (rc >= 0)
            return;
        sd_bus_unref(bus);
        bus = nullptr;
    }
}

void moveWindow(sd_bus *&bus, const char *direction) {
    std::printf("duo-backkey: window %s\n", direction);
    std::fflush(stdout);
    const char *shortcut = (std::strcmp(direction, "previous") == 0)
                               ? "Window to Previous Screen"
                               : "Window to Next Screen";
    invokeKwinShortcut(bus, shortcut);
}

void minimizeWindow(sd_bus *&bus) {
    std::printf("duo-backkey: minimize window\n");
    std::fflush(stdout);
    invokeKwinShortcut(bus, "Window Minimize");
}

void closeWindow(sd_bus *&bus) {
    std::printf("duo-backkey: close window\n");
    std::fflush(stdout);
    invokeKwinShortcut(bus, "Window Close");
}

// ------------------------------------------------------------------
// Bottom screen on/off toggle
// ------------------------------------------------------------------
bool isBottomOff() {
    std::error_code ec;
    if (fs::exists(kBottomOffFlag, ec))
        return true;
    // Fast zero-fork DRM sysfs check (~0.05 ms vs ~330 ms for kscreen-doctor)
    const std::string drmEnabled = toLower(readTrimmed("/sys/class/drm/card0-DP-1/enabled"));
    if (drmEnabled == "enabled")
        return false;
    if (drmEnabled == "disabled")
        return true;
    std::string out;
    runExecWait({"kscreen-doctor", "-o"}, &out);
    bool inDp1 = false;
    std::istringstream ss(out);
    std::string line;
    while (std::getline(ss, line)) {
        if (line.find("Output:") != std::string::npos) {
            inDp1 = (line.find("DP-1") != std::string::npos);
        } else if (inDp1) {
            std::string trimmed = line;
            while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t'))
                trimmed.erase(trimmed.begin());
            while (!trimmed.empty() && (trimmed.back() == '\r' || trimmed.back() == ' '))
                trimmed.pop_back();
            if (trimmed == "disabled")
                return true;
        }
    }
    return false;
}

std::string toggleBottomScreen() {
    if (isBottomOff()) {
        std::printf("duo-backkey: bottom screen on\n");
        std::fflush(stdout);
        runExecWait({"sudo", "-n", "/usr/local/bin/duo-bottom-backlight", "on"});
        runExecWait({
            "kscreen-doctor",
            "output.DP-1.enable",
            "output.DP-1.mode.1280x960@60",
            "output.DP-1.scale.1.6",
            "output.DP-1.position.0,675",
        });
        spawnDetached({"notify-send", "-t", "1500", "DuoLite Control", "Bottom screen on"});
        return "on";
    }

    std::printf("duo-backkey: bottom screen off\n");
    std::fflush(stdout);
    runExecWait({"kscreen-doctor", "output.DP-1.disable"});
    runExecWait({"sudo", "-n", "/usr/local/bin/duo-bottom-backlight", "off"});
    spawnDetached({
        "notify-send",
        "-t",
        "1500",
        "DuoLite Control",
        "Bottom screen off (hold 3s to turn back on)",
    });
    return "off";
}

// ------------------------------------------------------------------
// Native sd-bus Bottom Screen brightness sync worker
// ------------------------------------------------------------------
struct BrightnessSyncState {
    std::mutex mtx;
    std::condition_variable cv;
    int pendingLevel = -1;
    bool stop = false;

    std::string cachedName;
    int cachedMax = 10000;
};

void queueHwLevel(BrightnessSyncState &st, int brightness, int maxBrightness) {
    if (maxBrightness <= 0)
        return;
    // Allow true dark-room hardware minimum 1/255 (~0.4%) whenever top screen is non-zero.
    int lvl = (brightness <= 0)
                  ? 1
                  : std::clamp(
                        static_cast<int>(std::lround(static_cast<double>(brightness) * 255.0 / maxBrightness)),
                        1, 255);
    {
        std::lock_guard<std::mutex> lock(st.mtx);
        st.pendingLevel = lvl;
    }
    st.cv.notify_all();
}

bool dbusGetStrProp(sd_bus *bus, const char *path, const char *iface, const char *prop, std::string &out) {
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    int rc = sd_bus_call_method(
        bus, "org.kde.Solid.PowerManagement", path,
        "org.freedesktop.DBus.Properties", "Get",
        &err, &reply, "ss", iface, prop);
    sd_bus_error_free(&err);
    if (rc < 0 || !reply) {
        if (reply) sd_bus_message_unref(reply);
        return false;
    }
    const char *val = nullptr;
    bool ok = (sd_bus_message_enter_container(reply, 'v', "s") >= 0 &&
               sd_bus_message_read_basic(reply, 's', &val) >= 0 && val);
    if (ok)
        out = val;
    sd_bus_message_unref(reply);
    return ok;
}

bool dbusGetBoolProp(sd_bus *bus, const char *path, const char *iface, const char *prop, bool &out) {
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    int rc = sd_bus_call_method(
        bus, "org.kde.Solid.PowerManagement", path,
        "org.freedesktop.DBus.Properties", "Get",
        &err, &reply, "ss", iface, prop);
    sd_bus_error_free(&err);
    if (rc < 0 || !reply) {
        if (reply) sd_bus_message_unref(reply);
        return false;
    }
    int bval = 0;
    bool ok = (sd_bus_message_enter_container(reply, 'v', "b") >= 0 &&
               sd_bus_message_read_basic(reply, 'b', &bval) >= 0);
    if (ok)
        out = (bval != 0);
    sd_bus_message_unref(reply);
    return ok;
}

bool dbusGetIntProp(sd_bus *bus, const char *path, const char *iface, const char *prop, int &out) {
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    int rc = sd_bus_call_method(
        bus, "org.kde.Solid.PowerManagement", path,
        "org.freedesktop.DBus.Properties", "Get",
        &err, &reply, "ss", iface, prop);
    sd_bus_error_free(&err);
    if (rc < 0 || !reply) {
        if (reply) sd_bus_message_unref(reply);
        return false;
    }
    int32_t ival = 0;
    bool ok = (sd_bus_message_enter_container(reply, 'v', "i") >= 0 &&
               sd_bus_message_read_basic(reply, 'i', &ival) >= 0);
    if (ok)
        out = static_cast<int>(ival);
    sd_bus_message_unref(reply);
    return ok;
}

void refreshBottomDisplay(sd_bus *bus, BrightnessSyncState &st, bool syncNow) {
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    int rc = sd_bus_call_method(
        bus, "org.kde.Solid.PowerManagement", "/org/kde/ScreenBrightness",
        "org.freedesktop.DBus.Properties", "Get",
        &err, &reply, "ss", "org.kde.ScreenBrightness", "DisplaysDBusNames");
    sd_bus_error_free(&err);
    if (rc < 0 || !reply) {
        if (reply) sd_bus_message_unref(reply);
        return;
    }

    std::vector<std::string> names;
    if (sd_bus_message_enter_container(reply, 'v', "as") >= 0 &&
        sd_bus_message_enter_container(reply, 'a', "s") >= 0) {
        const char *name = nullptr;
        while (sd_bus_message_read_basic(reply, 's', &name) > 0 && name)
            names.emplace_back(name);
    }
    sd_bus_message_unref(reply);

    for (const std::string &name : names) {
        const std::string path = "/org/kde/ScreenBrightness/" + name;
        std::string label;
        bool isInternal = true;
        if (!dbusGetStrProp(bus, path.c_str(), "org.kde.ScreenBrightness.Display", "Label", label))
            continue;
        if (!dbusGetBoolProp(bus, path.c_str(), "org.kde.ScreenBrightness.Display", "IsInternal", isInternal))
            continue;
        if (label == "Bottom Screen" || !isInternal) {
            st.cachedName = name;
            int maxB = 10000, curB = 0;
            if (dbusGetIntProp(bus, path.c_str(), "org.kde.ScreenBrightness.Display", "MaxBrightness", maxB) &&
                dbusGetIntProp(bus, path.c_str(), "org.kde.ScreenBrightness.Display", "Brightness", curB)) {
                st.cachedMax = (maxB > 0) ? maxB : 10000;
                if (syncNow)
                    queueHwLevel(st, curB, st.cachedMax);
            }
            return;
        }
    }
}

struct SyncCbCtx {
    sd_bus *bus;
    BrightnessSyncState *st;
};

int onBrightnessChanged(sd_bus_message *m, void *userdata, sd_bus_error *) {
    auto *ctx = static_cast<SyncCbCtx *>(userdata);
    const char *dname = nullptr;
    int32_t brightness = 0;
    const char *s1 = nullptr, *s2 = nullptr;
    if (sd_bus_message_read(m, "siss", &dname, &brightness, &s1, &s2) < 0)
        return 0;
    if (ctx->st->cachedName.empty())
        refreshBottomDisplay(ctx->bus, *ctx->st, false);
    if (dname && ctx->st->cachedName == dname)
        queueHwLevel(*ctx->st, static_cast<int>(brightness), ctx->st->cachedMax);
    return 0;
}

int onDisplayAdded(sd_bus_message *, void *userdata, sd_bus_error *) {
    auto *ctx = static_cast<SyncCbCtx *>(userdata);
    refreshBottomDisplay(ctx->bus, *ctx->st, true);
    return 0;
}

void startBottomBrightnessSync(BrightnessSyncState &st, std::vector<std::thread> &threads) {
    threads.emplace_back([&st]() {
        int lastApplied = -1;
        while (true) {
            int lvl = -1;
            {
                std::unique_lock<std::mutex> lock(st.mtx);
                st.cv.wait(lock, [&st]() { return st.pendingLevel >= 0 || st.stop; });
                if (st.stop)
                    return;
                lvl = st.pendingLevel;
                st.pendingLevel = -1;
            }
            if (lvl < 0)
                continue;
            if (lvl == lastApplied) {
                // Re-apply if hardware drifted out of sync while neither off nor actively dimmed.
                std::error_code ec;
                const bool bottomOff = fs::exists(kBottomOffFlag, ec);
                const bool dimLeased = fs::exists("/run/duo-bottom-dim.pid", ec);
                bool drifted = false;
                if (!bottomOff && !dimLeased) {
                    const std::string hwRaw = readTrimmed("/sys/class/backlight/serial0-0/brightness");
                    if (!hwRaw.empty()) {
                        const int hwVal = std::atoi(hwRaw.c_str());
                        const int expected = std::clamp(lvl, 30, 255);
                        drifted = (hwVal != expected);
                    }
                }
                if (!drifted)
                    continue;
            }
            lastApplied = lvl;
            std::string lvlStr = std::to_string(lvl);
            runExecWait({"sudo", "-n", "/usr/local/bin/duo-bottom-backlight", "set", lvlStr.c_str()});
        }
    });

    threads.emplace_back([&st]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_user(&bus) < 0 || !bus) {
            std::printf("duo-backkey: session D-Bus connect failed\n");
            std::fflush(stdout);
            return;
        }
        SyncCbCtx ctx{bus, &st};
        sd_bus_slot *s1 = nullptr;
        sd_bus_slot *s2 = nullptr;
        sd_bus_match_signal(
            bus, &s1,
            nullptr, "/org/kde/ScreenBrightness", "org.kde.ScreenBrightness", "BrightnessChanged",
            onBrightnessChanged, &ctx);
        sd_bus_match_signal(
            bus, &s2,
            nullptr, "/org/kde/ScreenBrightness", "org.kde.ScreenBrightness", "DisplayAdded",
            onDisplayAdded, &ctx);

        int initAttempts = 0;
        double nextInitPoll = 0.0;
        while (!gStop && !st.stop) {
            double now = monoNow();
            if (st.cachedName.empty() && initAttempts < 15 && now >= nextInitPoll) {
                ++initAttempts;
                nextInitPoll = now + 2.0;
                refreshBottomDisplay(bus, st, true);
            }
            while (sd_bus_process(bus, nullptr) > 0) {}
            sd_bus_wait(bus, 250000);  // 250 ms
        }
        if (s1) sd_bus_slot_unref(s1);
        if (s2) sd_bus_slot_unref(s2);
        sd_bus_unref(bus);
    });
}

// ------------------------------------------------------------------
// Native uinput hi-res wheel emitter
// ------------------------------------------------------------------
class WheelDevice {
public:
    ~WheelDevice() { closeDev(); }

    void emitHiRes(bool vertical, int hiRes) {
        if (hiRes == 0)
            return;
        if (fd_ < 0 && !openDev())
            return;

        auto send = [this](uint16_t type, uint16_t code, int32_t value) {
            struct input_event ev{};
            ev.type = type;
            ev.code = code;
            ev.value = value;
            ssize_t ignored = ::write(fd_, &ev, sizeof(ev));
            (void)ignored;
        };

        if (vertical) {
            send(EV_REL, REL_WHEEL_HI_RES, hiRes);
            send(EV_REL, REL_WHEEL, hiRes / kHiResStep);
        } else {
            send(EV_REL, REL_HWHEEL_HI_RES, hiRes);
            send(EV_REL, REL_HWHEEL, hiRes / kHiResStep);
        }
        send(EV_SYN, SYN_REPORT, 0);
    }

private:
    bool openDev() {
        int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK);
        if (fd < 0)
            return false;
        ::ioctl(fd, UI_SET_EVBIT, EV_REL);
        ::ioctl(fd, UI_SET_RELBIT, REL_WHEEL);
        ::ioctl(fd, UI_SET_RELBIT, REL_HWHEEL);
        ::ioctl(fd, UI_SET_RELBIT, REL_WHEEL_HI_RES);
        ::ioctl(fd, UI_SET_RELBIT, REL_HWHEEL_HI_RES);

        struct uinput_setup usetup{};
        usetup.id.bustype = BUS_VIRTUAL;
        usetup.id.vendor = 0x1;
        usetup.id.product = 0x1;
        std::snprintf(usetup.name, sizeof(usetup.name), "duo-scroll");
        if (::ioctl(fd, UI_DEV_SETUP, &usetup) < 0 || ::ioctl(fd, UI_DEV_CREATE) < 0) {
            ::close(fd);
            return false;
        }
        fd_ = fd;
        return true;
    }

    void closeDev() {
        if (fd_ >= 0) {
            ::ioctl(fd_, UI_DEV_DESTROY);
            ::close(fd_);
            fd_ = -1;
        }
    }

    int fd_ = -1;
};

struct WatchedDev {
    std::string path;
    std::string name;
    int fd = -1;
    double cx = 0.0, hx = 1.0;
    double cy = 0.0, hy = 1.0;
    bool hasX = false, hasY = false;
    int rawX = 0, rawY = 0;
    double lastAbs = 0.0;
};

void readAxisRange(int fd, int code, double &centre, double &half) {
    struct input_absinfo abs{};
    if (::ioctl(fd, EVIOCGABS(code), &abs) < 0) {
        centre = 0.0;
        half = 1.0;
        return;
    }
    centre = (abs.minimum + abs.maximum) / 2.0;
    double h = (abs.maximum - abs.minimum) / 2.0;
    half = (h != 0.0) ? h : 1.0;
}

std::vector<std::pair<std::string, std::string>> scanWatchedPaths() {
    std::vector<std::pair<std::string, std::string>> found;
    std::ifstream in("/proc/bus/input/devices");
    if (!in)
        return found;
    std::string line, name;
    while (std::getline(in, line)) {
        if (line.rfind("N: Name=", 0) == 0) {
            name = line.substr(8);
            while (!name.empty() && (name.back() == '\r' || name.back() == ' '))
                name.pop_back();
            if (name.size() >= 2 && name.front() == '"' && name.back() == '"')
                name = name.substr(1, name.size() - 2);
        } else if (line.rfind("H: Handlers=", 0) == 0) {
            bool watched = false;
            for (const char *w : kWatchedDevices) {
                if (name == w) {
                    watched = true;
                    break;
                }
            }
            if (!watched)
                continue;
            std::istringstream ss(line.substr(12));
            std::string tok;
            while (ss >> tok) {
                if (tok.rfind("event", 0) == 0) {
                    found.emplace_back("/dev/input/" + tok, name);
                    break;
                }
            }
        }
    }
    return found;
}

void toggleKeyboard() {
    spawnDetached({"/usr/local/bin/duo-osk", "toggle"});
}

void pressSuper() {
    spawnDetached({"fuzzel", "--output", "DSI-1"});
}

void handleHome() {
    const std::string action = homeAction();
    runExecWait({"kscreen-doctor", "--dpms", "on"});
    if (action == "launcher")
        pressSuper();
    else if (action == "keyboard")
        toggleKeyboard();
}

int readOsVolumePercent(int fallbackPct = 70) {
    std::string out;
    if (runExecWait({"wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"}, &out) != 0)
        return std::clamp(fallbackPct, 0, kVolBoostMaxPct);
    const bool muted = (out.find("[MUTED]") != std::string::npos);
    if (muted)
        return 0;
    const auto pos = out.find("Volume:");
    if (pos == std::string::npos)
        return std::clamp(fallbackPct, 0, kVolBoostMaxPct);
    const char *p = out.c_str() + pos + 7;
    char *end = nullptr;
    double linear = std::strtod(p, &end);
    if (end == p)
        return std::clamp(fallbackPct, 0, kVolBoostMaxPct);
    return std::clamp(static_cast<int>(std::lround(linear * 100.0)), 0, kVolBoostMaxPct);
}

void applyOsVolumePercent(sd_bus *&bus, int pct) {
    const int clamped = std::clamp(pct, 0, kVolBoostMaxPct);
    char valBuf[16];
    std::snprintf(valBuf, sizeof(valBuf), "%.2f", static_cast<double>(clamped) / 100.0);
    if (clamped > 0) {
        runExecWait({"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "0"});
    }
    runExecWait({"wpctl", "set-volume", "-l", "1.25", "@DEFAULT_AUDIO_SINK@", valBuf});

    if (!bus) {
        sd_bus_open_user(&bus);
    }
    if (bus) {
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message *reply = nullptr;
        // Always pass osdMax=125 so the unified Plasma volume OSD displays one continuous
        // 0..100% blue + 100..125% orange bar with zero scale-jump when crossing 100%.
        sd_bus_call_method(bus,
                           "org.kde.plasmashell",
                           "/org/kde/osdService",
                           "org.kde.osdService",
                           "volumeChanged",
                           &err,
                           &reply,
                           "ii",
                           clamped,
                           kVolBoostMaxPct);
        sd_bus_error_free(&err);
        if (reply)
            sd_bus_message_unref(reply);
    }
}

}  // namespace

int main(int argc, char *argv[]) {
    ensureSessionEnv();

    if (argc >= 2 && std::strcmp(argv[1], "--toggle-bottom") == 0) {
        std::string res = toggleBottomScreen();
        std::printf("%s\n", res.c_str());
        return 0;
    }

    const std::string lockPath = "/run/user/" + std::to_string(::getuid()) + "/duo-backkey.lock";
    int lockFd = ::open(lockPath.c_str(), O_WRONLY | O_CREAT, 0644);
    if (lockFd >= 0 && ::flock(lockFd, LOCK_EX | LOCK_NB) < 0) {
        std::printf("duo-backkey: another instance is already running\n");
        std::fflush(stdout);
        ::close(lockFd);
        return 0;
    }

    struct sigaction sa{};
    sa.sa_handler = handleSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);

    BrightnessSyncState syncState;
    std::vector<std::thread> bgThreads;
    startBottomBrightnessSync(syncState, bgThreads);

    sd_bus *kwinBus = nullptr;
    WheelDevice wheel;
    std::map<std::string, WatchedDev> devs;
    std::string activeSource;

    bool f1Down = false;
    bool homeDown = false;
    bool selectDown = false;
    struct HoldState {
        bool active = false;
        double pressedAt = 0.0;
        double durationSec = 0.0;
        bool fired = false;
        bool cancelled = false;
        bool animEnabled = true;
        bool overlayStarted = false;
        std::string overlayMode;
        pid_t overlayPid = -1;
    };
    HoldState closeHold;
    std::map<uint16_t, HoldState> swapDown;

    // OS-wide volume rocker + 100% -> 125% manual hold-to-boost override state
    struct VolHoldState {
        bool upDown = false;
        bool downDown = false;
        int curPct = 70;
        double pressedAt = 0.0;
        double lastStepAt = 0.0;
        double atSoftMaxSince = 0.0;
        bool boostUnlocked = false;
    };
    VolHoldState volState;

    double emitLast = monoNow();
    double accumV = 0.0, accumH = 0.0;
    double nextScan = 0.0;

    auto emitScroll = [&](const std::string &path) {
        auto it = devs.find(path);
        if (it == devs.end())
            return;
        const WatchedDev &d = it->second;
        double vertical = d.hasY ? (d.rawY - d.cy) / d.hy : 0.0;
        double horizontal = d.hasX ? (d.rawX - d.cx) / d.hx : 0.0;
        vertical = std::clamp(vertical, -1.0, 1.0);
        horizontal = std::clamp(horizontal, -1.0, 1.0);
        if (!naturalScroll())
            vertical = -vertical;

        const double now = monoNow();
        const double dt = std::clamp(now - emitLast, 0.002, 0.05);
        auto rate = [dt](double v) -> double {
            double mag = (std::abs(v) - kScrollDeadzone) / (1.0 - kScrollDeadzone);
            if (mag <= 0.0)
                return 0.0;
            return std::pow(mag, 1.15) * kScrollMaxHiResPerSec * dt;
        };

        double stepV = rate(vertical) * (vertical > 0.0 ? -1.0 : 1.0);
        double stepH = rate(horizontal) * (horizontal > 0.0 ? 1.0 : -1.0);
        if (stepV == 0.0 && stepH == 0.0)
            return;
        emitLast = now;

        if (stepV != 0.0) {
            accumV += stepV;
            int whole = static_cast<int>(accumV);
            if (whole != 0) {
                accumV -= whole;
                wheel.emitHiRes(true, whole);
            }
        }
        if (stepH != 0.0) {
            accumH += stepH;
            int whole = static_cast<int>(accumH);
            if (whole != 0) {
                accumH -= whole;
                wheel.emitHiRes(false, whole);
            }
        }
    };

    while (!gStop) {
        const double now = monoNow();
        if (now >= nextScan) {
            nextScan = now + 2.0;
            for (const auto &[path, name] : scanWatchedPaths()) {
                if (devs.count(path))
                    continue;
                int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
                if (fd < 0)
                    continue;
                WatchedDev wd;
                wd.path = path;
                wd.name = name;
                wd.fd = fd;
                readAxisRange(fd, ABS_RX, wd.cx, wd.hx);
                readAxisRange(fd, ABS_RY, wd.cy, wd.hy);
                std::printf("duo-backkey: listening on %s (%s) x=%.0f+-%.0f y=%.0f+-%.0f\n",
                            name.c_str(), path.c_str(), wd.cx, wd.hx, wd.cy, wd.hy);
                std::fflush(stdout);
                devs.emplace(path, std::move(wd));
            }
        }

        if (devs.empty()) {
            ::poll(nullptr, 0, 1000);
            continue;
        }

        bool scrolling = scrollEnabled() && !activeSource.empty() &&
                         devs.count(activeSource) &&
                         (now - devs[activeSource].lastAbs) < 3.0;
        const bool anyHoldActive = closeHold.active || !swapDown.empty() ||
                                   volState.upDown || volState.downDown;
        int timeoutMs = anyHoldActive ? kHoldPollMs : (scrolling ? kScrollTickMs : kIdleTickMs);

        std::vector<struct pollfd> pfds;
        std::vector<std::string> pfdPaths;
        pfds.reserve(devs.size());
        pfdPaths.reserve(devs.size());
        for (const auto &[p, wd] : devs) {
            pfds.push_back(pollfd{wd.fd, POLLIN, 0});
            pfdPaths.push_back(p);
        }

        int pr = ::poll(pfds.data(), static_cast<nfds_t>(pfds.size()), timeoutMs);
        if (pr > 0) {
            for (size_t i = 0; i < pfds.size(); ++i) {
                if (pfds[i].revents == 0)
                    continue;
                const std::string &path = pfdPaths[i];
                if (pfds[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                    ::close(pfds[i].fd);
                    devs.erase(path);
                    continue;
                }
                if (!(pfds[i].revents & POLLIN))
                    continue;

                struct input_event evs[128];
                ssize_t n = ::read(pfds[i].fd, evs, sizeof(evs));
                if (n < 0) {
                    if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                        ::close(pfds[i].fd);
                        devs.erase(path);
                    }
                    continue;
                }
                if (n == 0) {
                    ::close(pfds[i].fd);
                    devs.erase(path);
                    continue;
                }

                auto it = devs.find(path);
                if (it == devs.end())
                    continue;
                WatchedDev &wd = it->second;

                const size_t cnt = static_cast<size_t>(n) / sizeof(struct input_event);
                for (size_t k = 0; k < cnt; ++k) {
                    const auto &ev = evs[k];
                    if (ev.type == EV_ABS) {
                        if (ev.code == ABS_RY) {
                            wd.rawY = ev.value;
                            wd.hasY = true;
                        } else if (ev.code == ABS_RX) {
                            wd.rawX = ev.value;
                            wd.hasX = true;
                        } else {
                            continue;
                        }
                        wd.lastAbs = monoNow();
                        activeSource = path;
                    } else if (ev.type == EV_KEY && ev.code == KEY_F15) {
                        if (ev.value == 1) {
                            if (!selectHoldCloseEnabled()) {
                                closeWindow(kwinBus);
                            } else if (!closeHold.active) {
                                closeHold = HoldState{};
                                closeHold.active = true;
                                closeHold.pressedAt = monoNow();
                                closeHold.durationSec = kHoldCloseSec;
                                closeHold.animEnabled = closeHoldAnimEnabled();
                                closeHold.overlayMode = "close";
                            }
                        } else if (ev.value == 0) {
                            if (closeHold.active) {
                                stopOverlay(closeHold.overlayPid);
                                const double held = monoNow() - closeHold.pressedAt;
                                const bool doMinimize =
                                    !closeHold.fired && !closeHold.cancelled &&
                                    (!closeHold.animEnabled || held < kHoldCancelTapCutoffSec);
                                closeHold = HoldState{};
                                if (doMinimize)
                                    minimizeWindow(kwinBus);
                            }
                        }
                    } else if (ev.type == EV_KEY && (ev.code == KEY_F13 || ev.code == KEY_F14)) {
                        if (ev.value == 1) {
                            if (!swapDown.count(ev.code)) {
                                HoldState hs;
                                hs.active = true;
                                hs.pressedAt = monoNow();
                                hs.durationSec = kHoldBottomToggleSec;
                                hs.animEnabled = bottomHoldAnimEnabled();
                                swapDown.emplace(ev.code, std::move(hs));
                            }
                        } else if (ev.value == 0) {
                            auto sit = swapDown.find(ev.code);
                            if (sit != swapDown.end()) {
                                stopOverlay(sit->second.overlayPid);
                                const double held = monoNow() - sit->second.pressedAt;
                                const bool doSwap =
                                    !sit->second.fired && !sit->second.cancelled &&
                                    (!sit->second.animEnabled || held < kHoldCancelTapCutoffSec);
                                swapDown.erase(sit);
                                if (doSwap)
                                    moveWindow(kwinBus, (ev.code == KEY_F13) ? "next" : "previous");
                            }
                        }
                    } else if (ev.type == EV_KEY &&
                               (ev.code == BTN_SELECT || ev.code == BTN_DPAD_LEFT || ev.code == BTN_DPAD_RIGHT)) {
                        if (ev.code == BTN_SELECT) {
                            selectDown = (ev.value != 0);
                        } else if (ev.value != 0 && selectDown) {
                            if (closeHold.active) {
                                closeHold.cancelled = true;
                                stopOverlay(closeHold.overlayPid);
                            }
                            moveWindow(kwinBus, (ev.code == BTN_DPAD_RIGHT) ? "next" : "previous");
                        }
                    } else if (ev.type == EV_KEY && (ev.code == KEY_VOLUMEUP || ev.code == KEY_VOLUMEDOWN)) {
                        const double evNow = monoNow();
                        if (ev.code == KEY_VOLUMEUP) {
                            if (ev.value == 1) {
                                volState.upDown = true;
                                volState.downDown = false;
                                volState.pressedAt = evNow;
                                volState.lastStepAt = evNow;
                                volState.curPct = readOsVolumePercent(volState.curPct);
                                if (volState.curPct < kVolSoftMaxPct) {
                                    volState.curPct = std::min(
                                        kVolSoftMaxPct,
                                        ((volState.curPct / kVolStepPct) + 1) * kVolStepPct);
                                    volState.boostUnlocked = false;
                                    volState.atSoftMaxSince = (volState.curPct >= kVolSoftMaxPct) ? evNow : 0.0;
                                    applyOsVolumePercent(kwinBus, volState.curPct);
                                } else if (volState.curPct == kVolSoftMaxPct) {
                                    // Stop cleanly at 100% on tap; holding >= 0.70s unlocks 105..125% boost
                                    volState.boostUnlocked = false;
                                    volState.atSoftMaxSince = evNow;
                                    applyOsVolumePercent(kwinBus, kVolSoftMaxPct);
                                } else {
                                    // Already in manual boost override (>100%): step +5% up to 125%
                                    volState.boostUnlocked = true;
                                    volState.curPct = std::min(
                                        kVolBoostMaxPct,
                                        ((volState.curPct / kVolStepPct) + 1) * kVolStepPct);
                                    applyOsVolumePercent(kwinBus, volState.curPct);
                                }
                            } else if (ev.value == 0) {
                                volState.upDown = false;
                                volState.atSoftMaxSince = 0.0;
                            }
                        } else {
                            if (ev.value == 1) {
                                volState.downDown = true;
                                volState.upDown = false;
                                volState.pressedAt = evNow;
                                volState.lastStepAt = evNow;
                                volState.atSoftMaxSince = 0.0;
                                volState.curPct = readOsVolumePercent(volState.curPct);
                                const int next = std::max(
                                    0,
                                    (((volState.curPct + kVolStepPct - 1) / kVolStepPct) - 1) * kVolStepPct);
                                volState.curPct = next;
                                if (volState.curPct <= kVolSoftMaxPct)
                                    volState.boostUnlocked = false;
                                applyOsVolumePercent(kwinBus, volState.curPct);
                            } else if (ev.value == 0) {
                                volState.downDown = false;
                            }
                        }
                    } else if (ev.type == EV_KEY && (ev.code == KEY_F1 || ev.code == KEY_HOME)) {
                        if (ev.value == 0) {
                            if (ev.code == KEY_F1) f1Down = false;
                            else homeDown = false;
                        } else if (ev.code == KEY_F1) {
                            if (!f1Down) {
                                f1Down = true;
                                toggleKeyboard();
                            }
                        } else {
                            if (!homeDown) {
                                homeDown = true;
                                handleHome();
                            }
                        }
                    }
                }
            }
        }

        if (closeHold.active || !swapDown.empty()) {
            const double holdNow = monoNow();
            if (closeHold.active && !closeHold.fired && !closeHold.cancelled) {
                const double elapsed = holdNow - closeHold.pressedAt;
                if (closeHold.animEnabled && !closeHold.overlayStarted &&
                    elapsed >= kOverlayShowDelaySec && elapsed < closeHold.durationSec) {
                    closeHold.overlayStarted = true;
                    closeHold.overlayPid = spawnOverlay(
                        closeHold.overlayMode.c_str(),
                        static_cast<int>(std::lround(closeHold.durationSec * 1000.0)),
                        static_cast<int>(std::lround(elapsed * 1000.0)));
                }
                if (elapsed >= closeHold.durationSec) {
                    closeHold.fired = true;
                    stopOverlay(closeHold.overlayPid);
                    closeWindow(kwinBus);
                }
            }
            for (auto &[code, hs] : swapDown) {
                (void)code;
                if (hs.fired || hs.cancelled)
                    continue;
                const double elapsed = holdNow - hs.pressedAt;
                if (hs.animEnabled && !hs.overlayStarted &&
                    elapsed >= kOverlayShowDelaySec && elapsed < hs.durationSec) {
                    hs.overlayStarted = true;
                    hs.overlayMode = isBottomOff() ? "bottom-on" : "bottom-off";
                    hs.overlayPid = spawnOverlay(
                        hs.overlayMode.c_str(),
                        static_cast<int>(std::lround(hs.durationSec * 1000.0)),
                        static_cast<int>(std::lround(elapsed * 1000.0)));
                }
                if (elapsed >= hs.durationSec) {
                    hs.fired = true;
                    stopOverlay(hs.overlayPid);
                    toggleBottomScreen();
                }
            }
        }

        if (volState.upDown || volState.downDown) {
            const double vNow = monoNow();
            if (volState.upDown) {
                if (volState.curPct < kVolSoftMaxPct) {
                    if ((vNow - volState.pressedAt) >= kVolRepeatDelaySec &&
                        (vNow - volState.lastStepAt) >= kVolRepeatIntervalSec) {
                        volState.curPct = std::min(kVolSoftMaxPct, volState.curPct + kVolStepPct);
                        volState.lastStepAt = vNow;
                        if (volState.curPct >= kVolSoftMaxPct)
                            volState.atSoftMaxSince = vNow;
                        applyOsVolumePercent(kwinBus, volState.curPct);
                    }
                } else if (!volState.boostUnlocked) {
                    if (volState.atSoftMaxSince > 0.0 && (vNow - volState.atSoftMaxSince) >= kVolBoostHoldSec) {
                        volState.boostUnlocked = true;
                        volState.curPct = std::min(kVolBoostMaxPct, volState.curPct + kVolStepPct);
                        volState.lastStepAt = vNow;
                        applyOsVolumePercent(kwinBus, volState.curPct);
                    }
                } else if (volState.curPct < kVolBoostMaxPct) {
                    if ((vNow - volState.lastStepAt) >= kVolBoostStepSec) {
                        volState.curPct = std::min(kVolBoostMaxPct, volState.curPct + kVolStepPct);
                        volState.lastStepAt = vNow;
                        applyOsVolumePercent(kwinBus, volState.curPct);
                    }
                }
            } else if (volState.downDown && volState.curPct > 0) {
                if ((vNow - volState.pressedAt) >= kVolRepeatDelaySec &&
                    (vNow - volState.lastStepAt) >= kVolRepeatIntervalSec) {
                    volState.curPct = std::max(0, volState.curPct - kVolStepPct);
                    volState.lastStepAt = vNow;
                    if (volState.curPct <= kVolSoftMaxPct)
                        volState.boostUnlocked = false;
                    applyOsVolumePercent(kwinBus, volState.curPct);
                }
            }
        }

        // Non-blocking reap of any finished overlay children
        while (::waitpid(-1, nullptr, WNOHANG) > 0) {}

        if (scrollEnabled() && !activeSource.empty() && devs.count(activeSource) &&
            (monoNow() - devs[activeSource].lastAbs) < 3.0) {
            emitScroll(activeSource);
        }
    }

    stopOverlay(closeHold.overlayPid);
    for (auto &[code, hs] : swapDown) {
        (void)code;
        stopOverlay(hs.overlayPid);
    }

    for (auto &[p, wd] : devs) {
        (void)p;
        if (wd.fd >= 0) ::close(wd.fd);
    }
    if (kwinBus)
        sd_bus_unref(kwinBus);

    {
        std::lock_guard<std::mutex> lock(syncState.mtx);
        syncState.stop = true;
    }
    syncState.cv.notify_all();
    for (auto &t : bgThreads) {
        if (t.joinable()) t.join();
    }
    if (lockFd >= 0)
        ::close(lockFd);
    return 0;
}
