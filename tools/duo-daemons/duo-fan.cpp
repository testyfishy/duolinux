// Fan control for the Duo Lite: acoustically tuned balanced default, data-driven, never hunting.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <optional>
#include <poll.h>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr double kPollFastSec = 2.0;
constexpr double kPollSlowSec = 5.0;
constexpr double kWindowSec = 16.0;
constexpr int kHysteresis = 2;
constexpr int kNearStart = 10;
constexpr double kHeartbeatSec = 900.0;
constexpr double kReassertSec = 45.0;
constexpr double kZoneRescanSec = 60.0;

const fs::path kProfileFile("/etc/duo/fan-profile");
const fs::path kOverrideFile("/run/duo-gamemode/fan-override");

volatile std::sig_atomic_t gStop = 0;
volatile std::sig_atomic_t gReload = 0;

void handleSignal(int sig) {
    if (sig == SIGHUP)
        gReload = 1;
    else
        gStop = 1;
}

double monoNow() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

std::string readTrimmed(const fs::path &path) {
    std::ifstream in(path);
    if (!in)
        return {};
    std::string raw;
    std::getline(in, raw);
    while (!raw.empty() && (raw.back() == '\r' || raw.back() == '\n' || raw.back() == ' '))
        raw.pop_back();
    return raw;
}

std::optional<int> readInt(const fs::path &path) {
    std::string s = readTrimmed(path);
    if (s.empty())
        return std::nullopt;
    char *end = nullptr;
    long v = std::strtol(s.c_str(), &end, 10);
    if (end == s.c_str())
        return std::nullopt;
    return static_cast<int>(v);
}

bool writeText(const fs::path &path, const std::string &val) {
    std::ofstream out(path);
    if (!out)
        return false;
    out << val;
    out.flush();
    return static_cast<bool>(out);
}

struct ProfileCfg {
    std::string name;
    std::vector<std::pair<int, int>> curve;
    int start = 60;
    int stop = 53;
    int minpwm = 28;
    int minstop = 24;
    int minstart = 52;
    int step_up = 3;
    int step_down = 2;
};

// Curves grounded in live built-in DMIC Welch PSD acoustic sweep & sustained SM6125
// (6c A73 2016 MHz + Adreno 610 950 MHz) thermal soak on Retroid Pocket Duo Lite:
// - Cold-start reliable from PWM 20 (~3,350 RPM); minstart 48..64 gives inaudible/smooth spin-up.
// - PWM 26..51 (4.3k..6.9k RPM): +0.0..+0.2 dBA above ambient (virtually silent).
// - PWM 64..77 (8.0k..9.4k RPM): +3.8..+5.4 dBA smooth airflow; holds full 6c+GPU load at 74..78C (0% throttle).
// - Acoustic whine cliff: 37-blade BPF jumps +11.8 dB at PWM 89 (~9.8k..10.3k RPM, 6.06 kHz),
//   and hits the ~7.8 kHz exhaust cavity resonance at PWM 140+ (+17.5..+23.7 dBA).
ProfileCfg loadProfile(bool *fromOverride = nullptr) {
    std::string overrideName = readTrimmed(kOverrideFile);
    std::string name = !overrideName.empty() ? overrideName : readTrimmed(kProfileFile);
    if (fromOverride)
        *fromOverride = !overrideName.empty();
    if (name.empty())
        name = "balanced";

    ProfileCfg cfg;
    if (name == "quiet") {
        cfg.name = "quiet";
        // Ultra-quiet bedtime/reading cap: stays strictly below the 9.5k RPM BPF whine cliff up to 85C.
        cfg.curve = {{55, 0}, {62, 26}, {68, 36}, {74, 48}, {80, 62}, {85, 76}};
        cfg.start = 62;
        cfg.stop = 55;
        cfg.minpwm = 26;
        cfg.minstop = 22;
        cfg.minstart = 48;
        cfg.step_up = 2;
        cfg.step_down = 2;
    } else if (name == "performance") {
        cfg.name = "performance";
        // Aggressive cooling for benchmarks / hot ambient / duo-gamemode (blower saturates ~PWM 230).
        cfg.curve = {{49, 0}, {56, 48}, {62, 74}, {68, 102}, {74, 136}, {80, 178}, {85, 225}, {88, 255}};
        cfg.start = 56;
        cfg.stop = 49;
        cfg.minpwm = 48;
        cfg.minstop = 36;
        cfg.minstart = 64;
        cfg.step_up = 8;
        cfg.step_down = 4;
    } else {
        cfg.name = "balanced";
        // Default profile: 0 RPM silent idle (<60C), inaudible light cruise (PWM 28..48),
        // and smooth sustained gaming plateau right at the non-whiny acoustic knee (PWM 64..82).
        cfg.curve = {{53, 0}, {60, 28}, {68, 48}, {74, 64}, {78, 74}, {82, 82}, {86, 96}};
        cfg.start = 60;
        cfg.stop = 53;
        cfg.minpwm = 28;
        cfg.minstop = 24;
        cfg.minstart = 52;
        cfg.step_up = 3;
        cfg.step_down = 2;
    }
    return cfg;
}

int interpolate(double tempC, const std::vector<std::pair<int, int>> &curve) {
    if (tempC <= curve.front().first)
        return curve.front().second;
    if (tempC >= curve.back().first)
        return curve.back().second;
    for (size_t i = 0; i + 1 < curve.size(); ++i) {
        int t0 = curve[i].first, p0 = curve[i].second;
        int t1 = curve[i + 1].first, p1 = curve[i + 1].second;
        if (t0 <= tempC && tempC <= t1) {
            double ratio = (tempC - t0) / static_cast<double>(t1 - t0);
            return static_cast<int>(std::lround(p0 + ratio * (p1 - p0)));
        }
    }
    return curve.back().second;
}

class FanController {
public:
    explicit FanController(const ProfileCfg &cfg) : cfg_(cfg) {
        for (const auto &[t, p] : cfg_.curve)
            maxCurvePwm_ = std::max(maxCurvePwm_, p);
    }

    int step(int tempMc, double now) {
        samples_.emplace_back(now, tempMc);
        const double cutoff = now - kWindowSec;
        while (!samples_.empty() && samples_.front().first < cutoff)
            samples_.pop_front();

        long long sum = 0;
        for (const auto &[ts, val] : samples_)
            sum += val;
        avgCD_ = static_cast<double>(sum) / static_cast<double>(samples_.size()) / 1000.0;
        avgC_ = static_cast<int>(std::lround(avgCD_));

        if (avgCD_ >= cfg_.start) {
            ++above_;
            below_ = 0;
        } else if (avgCD_ <= cfg_.stop) {
            ++below_;
            above_ = 0;
        } else {
            above_ = 0;
            below_ = 0;
        }

        if (!running_ && above_ >= 2) {
            running_ = true;
            kickUntil_ = now + 0.8;
            applied_ = cfg_.minstart;
        } else if (running_ && below_ >= 10) {
            running_ = false;
            applied_ = 0;
        }

        if (running_) {
            const double nowCD = tempMc / 1000.0;
            int wanted = std::max(cfg_.minpwm, interpolate(avgCD_, cfg_.curve));
            wanted = std::min(wanted, maxCurvePwm_);

            // Thermal-safety overdrive: keep quiet/balanced untouched below 86C,
            // then ramp decisively to full 255 PWM by 95C so sustained hot-ambient
            // gaming never creeps toward thermal throttling.
            static const std::vector<std::pair<int, int>> kSafetyOverdrive = {
                {86, 96}, {89, 145}, {92, 200}, {95, 255},
            };
            const double hotCD = std::max(avgCD_, nowCD);
            if (hotCD >= 86.0) {
                wanted = std::max(wanted, interpolate(hotCD, kSafetyOverdrive));
            }
            wanted = std::clamp(wanted, cfg_.minpwm, 255);

            if (wanted > target_ + kHysteresis || wanted < target_ - kHysteresis || hotCD >= 88.0)
                target_ = wanted;

            const int stepUp = (hotCD >= 88.0) ? std::max(cfg_.step_up, 12) : cfg_.step_up;
            if (now < kickUntil_)
                applied_ = cfg_.minstart;
            else if (target_ > applied_)
                applied_ = std::min(target_, applied_ + stepUp);
            else if (target_ < applied_)
                applied_ = std::max(target_, applied_ - cfg_.step_down);
            applied_ = std::max(applied_, cfg_.minstop);
        } else {
            applied_ = 0;
            target_ = 0;
        }
        return applied_;
    }

    int avgC() const { return avgC_; }
    int target() const { return target_; }
    bool running() const { return running_; }
    int maxPwm() const { return maxCurvePwm_; }
    void setProfile(const ProfileCfg &cfg) {
        cfg_ = cfg;
        maxCurvePwm_ = 0;
        for (const auto &[t, p] : cfg_.curve)
            maxCurvePwm_ = std::max(maxCurvePwm_, p);
    }

private:
    ProfileCfg cfg_;
    std::deque<std::pair<double, int>> samples_;
    int applied_ = 0;
    int target_ = 0;
    bool running_ = false;
    int above_ = 0;
    int below_ = 0;
    double kickUntil_ = 0.0;
    double avgCD_ = 0.0;
    int avgC_ = 0;
    int maxCurvePwm_ = 0;
};

std::string toLowerCopy(const std::string &s) {
    std::string out = s;
    for (char &ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool isSocThermalZoneName(const std::string &rawName) {
    const std::string name = toLowerCopy(rawName);
    return name.rfind("cpuss", 0) == 0 ||
           name.rfind("cpu-", 0) == 0 ||
           name.rfind("cpu0", 0) == 0 ||
           name.rfind("cpu1", 0) == 0 ||
           name.rfind("cpu2", 0) == 0 ||
           name.rfind("cpu3", 0) == 0 ||
           name.rfind("cpu4", 0) == 0 ||
           name.rfind("cpu5", 0) == 0 ||
           name.rfind("cpu6", 0) == 0 ||
           name.rfind("cpu7", 0) == 0 ||
           name.rfind("gpuss", 0) == 0 ||
           name.rfind("gpu", 0) == 0 ||
           name.rfind("pm6125", 0) == 0 ||
           name.rfind("pm7", 0) == 0 ||
           name.rfind("pm8", 0) == 0 ||
           name.rfind("tsens", 0) == 0 ||
           name.rfind("nspss", 0) == 0 ||
           name.rfind("soc", 0) == 0;
}

bool isNonSocThermalZoneName(const std::string &rawName) {
    const std::string name = toLowerCopy(rawName);
    return name.find("batt") != std::string::npos ||
           name.find("bms") != std::string::npos ||
           name.find("chg") != std::string::npos ||
           name.find("usb") != std::string::npos ||
           name.find("wifi") != std::string::npos ||
           name.find("wlan") != std::string::npos;
}

class Zones {
public:
    ~Zones() { closeAll(); }

    void scanIfNeeded(double now, bool force = false) {
        if (!force && (now - lastScan_) < kZoneRescanSec && !fds_.empty())
            return;
        lastScan_ = now;
        closeAll();
        std::error_code ec;
        std::vector<fs::path> fallbackZones;
        for (const auto &ent : fs::directory_iterator("/sys/class/thermal", ec)) {
            const std::string fname = ent.path().filename().string();
            if (fname.rfind("thermal_zone", 0) != 0)
                continue;
            const std::string name = readTrimmed(ent.path() / "type");
            if (isSocThermalZoneName(name)) {
                int fd = ::open((ent.path() / "temp").c_str(), O_RDONLY);
                if (fd >= 0)
                    fds_.push_back(fd);
            } else if (!name.empty() && !isNonSocThermalZoneName(name)) {
                fallbackZones.push_back(ent.path());
            }
        }
        // Generic fallback for unknown SoC/kernel zone naming (e.g. new Q-7790 DTS)
        if (fds_.empty()) {
            for (const auto &zp : fallbackZones) {
                auto t = readInt(zp / "temp");
                if (t && *t >= 10000 && *t <= 125000) {
                    int fd = ::open((zp / "temp").c_str(), O_RDONLY);
                    if (fd >= 0)
                        fds_.push_back(fd);
                }
            }
        }
    }

    int hottest() const {
        int best = 0;
        char buf[32];
        for (int fd : fds_) {
            ssize_t n = ::pread(fd, buf, sizeof(buf) - 1, 0);
            if (n > 0) {
                buf[n] = '\0';
                char *end = nullptr;
                long v = std::strtol(buf, &end, 10);
                if (end != buf)
                    best = std::max(best, static_cast<int>(v));
            }
        }
        return best;
    }

private:
    void closeAll() {
        for (int fd : fds_)
            ::close(fd);
        fds_.clear();
    }

    std::vector<int> fds_;
    double lastScan_ = 0.0;
};

std::optional<fs::path> findFan() {
    std::error_code ec;
    std::optional<fs::path> fallback;
    for (const auto &ent : fs::directory_iterator("/sys/class/hwmon", ec)) {
        if (ent.path().filename().string().rfind("hwmon", 0) != 0)
            continue;
        const std::string hwName = toLowerCopy(readTrimmed(ent.path() / "name"));
        if (hwName == "pwmfan")
            return ent.path();
        if (!fallback && hwName.find("fan") != std::string::npos &&
            fs::exists(ent.path() / "pwm1", ec)) {
            fallback = ent.path();
        }
    }
    return fallback;
}

void claimFan() {
    std::vector<std::string> claimed;
    std::error_code ec;
    for (const auto &ent : fs::directory_iterator("/sys/class/thermal", ec)) {
        if (ent.path().filename().string().rfind("thermal_zone", 0) != 0)
            continue;
        bool drivesFan = false;
        for (const auto &sub : fs::directory_iterator(ent.path(), ec)) {
            if (sub.path().filename().string().rfind("cdev", 0) != 0)
                continue;
            const std::string ctype = toLowerCopy(readTrimmed(sub.path() / "type"));
            if (ctype == "pwm-fan" || ctype == "pwmfan" || ctype == "pwm_fan" ||
                ctype.find("fan") != std::string::npos) {
                drivesFan = true;
                break;
            }
        }
        if (!drivesFan)
            continue;
        if (writeText(ent.path() / "policy", "user_space")) {
            std::string zt = readTrimmed(ent.path() / "type");
            if (!zt.empty())
                claimed.push_back(zt);
        }
    }
    if (!claimed.empty()) {
        std::printf("fan: claimed from governor: ");
        for (size_t i = 0; i < claimed.size(); ++i)
            std::printf("%s%s", i ? ", " : "", claimed[i].c_str());
        std::printf("\n");
        std::fflush(stdout);
    }
}

std::vector<fs::path> findBigCpuCoolingDevs() {
    std::error_code ec;
    std::vector<std::pair<std::string, int>> policies;
    int minMaxFreq = 0;
    int maxMaxFreq = 0;

    for (const auto &ent : fs::directory_iterator("/sys/devices/system/cpu/cpufreq", ec)) {
        const std::string pname = ent.path().filename().string();
        if (pname.rfind("policy", 0) != 0 || pname.size() <= 6)
            continue;
        auto freq = readInt(ent.path() / "cpuinfo_max_freq");
        if (!freq || *freq <= 0)
            continue;
        const std::string cpuNum = pname.substr(6);
        policies.emplace_back(cpuNum, *freq);
        if (minMaxFreq == 0 || *freq < minMaxFreq)
            minMaxFreq = *freq;
        if (*freq > maxMaxFreq)
            maxMaxFreq = *freq;
    }

    std::vector<std::string> wantedTypes;
    if (!policies.empty() && minMaxFreq < maxMaxFreq) {
        for (const auto &[cpuNum, freq] : policies) {
            if (freq > minMaxFreq)
                wantedTypes.push_back("cpufreq-cpu" + cpuNum);
        }
    }
    if (wantedTypes.empty()) {
        // Duo Lite (SM6125) fallback if cpufreq sysfs is unavailable
        wantedTypes.push_back("cpufreq-cpu4");
    }

    std::vector<fs::path> result;
    for (const auto &ent : fs::directory_iterator("/sys/class/thermal", ec)) {
        if (ent.path().filename().string().rfind("cooling_device", 0) != 0)
            continue;
        const std::string ctype = readTrimmed(ent.path() / "type");
        if (std::find(wantedTypes.begin(), wantedTypes.end(), ctype) != wantedTypes.end())
            result.push_back(ent.path());
    }
    std::sort(result.begin(), result.end());
    return result;
}

class Pwm {
public:
    explicit Pwm(fs::path fan) : fan_(std::move(fan)) {}

    bool exists() const {
        std::error_code ec;
        return fs::exists(fan_ / "pwm1", ec);
    }

    bool write(int value, double now) {
        value = std::clamp(value, 0, 255);
        if (!enabled_ || (now - lastCheck_) >= kReassertSec) {
            lastCheck_ = now;
            auto en = readInt(fan_ / "pwm1_enable");
            auto cur = readInt(fan_ / "pwm1");
            if (!en || *en != 1) {
                if (!writeText(fan_ / "pwm1_enable", "1")) {
                    enabled_ = false;
                    return false;
                }
            }
            if (hasValue_ && (!cur || *cur != value_)) {
                if (!writeText(fan_ / "pwm1", std::to_string(value_))) {
                    enabled_ = false;
                    return false;
                }
            }
        }
        if (!enabled_) {
            if (!writeText(fan_ / "pwm1_enable", "1"))
                return false;
            enabled_ = true;
        }
        if (!hasValue_ || value != value_) {
            if (!writeText(fan_ / "pwm1", std::to_string(value))) {
                enabled_ = false;
                return false;
            }
            value_ = value;
            hasValue_ = true;
        }
        return true;
    }

private:
    fs::path fan_;
    int value_ = 0;
    bool hasValue_ = false;
    bool enabled_ = false;
    double lastCheck_ = 0.0;
};

}  // namespace

int main() {
    struct sigaction sa{};
    sa.sa_handler = handleSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);

    claimFan();
    bool isOverride = false;
    ProfileCfg cfg = loadProfile(&isOverride);
    FanController ctrl(cfg);
    std::printf("fan: profile %s%s start %dC stop %dC max %d (safety overdrive >=86C)\n",
                cfg.name.c_str(), isOverride ? " (override)" : "",
                cfg.start, cfg.stop, ctrl.maxPwm());
    std::fflush(stdout);

    Zones zones;
    zones.scanIfNeeded(monoNow(), true);
    auto bigCpuCdevs = findBigCpuCoolingDevs();
    int safetyThrottleState = 0;
    std::optional<Pwm> pwm;
    double lastLog = 0.0;
    bool hasLogState = false;
    bool lastLogState = false;
    int lastLogPwm = -1;

    while (!gStop) {
        if (gReload) {
            gReload = 0;
            cfg = loadProfile(&isOverride);
            ctrl.setProfile(cfg);
            hasLogState = false;
            std::printf("fan: reloaded profile %s%s start %dC stop %dC max %d\n",
                        cfg.name.c_str(), isOverride ? " (override)" : "",
                        cfg.start, cfg.stop, ctrl.maxPwm());
            std::fflush(stdout);
        }

        double now = monoNow();
        if (!pwm || !pwm->exists()) {
            auto fanPath = findFan();
            ctrl = FanController(cfg);
            if (!fanPath) {
                pwm.reset();
                ::poll(nullptr, 0, 5000);
                continue;
            }
            pwm.emplace(*fanPath);
            pwm->write(0, now);
        }

        zones.scanIfNeeded(now);
        int temp = zones.hottest();
        int applied = ctrl.step(temp, now);
        int tempC = temp / 1000;

        if (!pwm->write(applied, now)) {
            pwm.reset();
            continue;
        }

        // Fail-safe passive throttle for BIG/PRIME cluster(s) (since claimFan switched fan zones to user_space)
        if (!bigCpuCdevs.empty()) {
            int wantState = safetyThrottleState;
            if (tempC >= 101)
                wantState = 3;
            else if (tempC >= 98)
                wantState = 2;
            else if (tempC >= 95)
                wantState = 1;
            else if (tempC <= 89)
                wantState = 0;
            if (wantState != safetyThrottleState) {
                bool anyWritten = false;
                for (const auto &cdev : bigCpuCdevs) {
                    if (writeText(cdev / "cur_state", std::to_string(wantState)))
                        anyWritten = true;
                }
                if (anyWritten) {
                    safetyThrottleState = wantState;
                    std::printf("fan: big-core safety throttle state=%d at %dC\n", wantState, tempC);
                    std::fflush(stdout);
                }
            }
        }

        bool changed = !hasLogState || (ctrl.running() != lastLogState) || std::abs(applied - lastLogPwm) >= 4;
        if (changed || (now - lastLog) >= kHeartbeatSec) {
            std::printf("fan: avg %dC now %dC target %d pwm %d %s [%s]\n",
                        ctrl.avgC(), tempC, ctrl.target(), applied,
                        ctrl.running() ? "on" : "off", cfg.name.c_str());
            std::fflush(stdout);
            lastLog = now;
            hasLogState = true;
            lastLogState = ctrl.running();
            lastLogPwm = applied;
        }

        int delayMs = (ctrl.running() || tempC >= cfg.start - kNearStart)
                          ? static_cast<int>(kPollFastSec * 1000)
                          : static_cast<int>(kPollSlowSec * 1000);
        ::poll(nullptr, 0, delayMs);
    }

    if (!bigCpuCdevs.empty() && safetyThrottleState != 0) {
        for (const auto &cdev : bigCpuCdevs)
            writeText(cdev / "cur_state", "0");
    }
    return 0;
}
