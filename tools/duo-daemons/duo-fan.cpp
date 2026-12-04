// Silky-smooth continuous fan & thermal-power controller for the Retroid Pocket Duo Lite (SM6125).
// Empirically calibrated via DMIC2 Welch PSD acoustic sweeps & PMI632 USB-C power profiling:
//   - 0.5 s active loop (3.0 s deep idle at 0 RPM), continuous EMA filter (tau = 8.0 s)
//   - Continuous piecewise-linear feedforward + bounded PI trim (Kp=0.6, Ki=0.08, I in [-6, +10])
//   - Asymmetric floating-point slew-rate limiter (rounded only at sysfs write -> ~65 RPM / +1 PWM steps)
//   - Closed-loop Soft-DVFS thermal-power shedding ladder on cpufreq-cpu4 & devfreq-5900000.gpu
//   - Glitch-free SIGHUP profile reload + emergency >=85C overdrive (capped at PWM 230 saturation) & >=95C failsafe

#include <algorithm>
#include <array>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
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

constexpr double kPollActiveSec = 0.5;
constexpr double kPollIdleSec = 3.0;
constexpr double kNearStartC = 8.0;
constexpr double kEmaTauSec = 8.0;
constexpr double kStartDwellSec = 2.0;
constexpr double kStopDwellSec = 15.0;
constexpr double kMinStopHoldSec = 1.0;

constexpr double kPiKp = 0.6;
constexpr double kPiKi = 0.08;
constexpr double kPiIMin = -6.0;
constexpr double kPiIMax = 10.0;

constexpr double kSafetyOverdriveStartC = 85.0;
constexpr double kSafetyFastSlewC = 88.0;
constexpr double kSafetyFastSlewPerSec = 10.0;
constexpr double kMaxHardwarePwm = 230.0;  // 100% RPM blower saturation (15,644 RPM vs 15,703 at 255)

constexpr double kSoftDvfsDwellSec = 6.0;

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
    while (!raw.empty() && (raw.back() == '\r' || raw.back() == '\n' || raw.back() == ' ' || raw.back() == '\t'))
        raw.pop_back();
    size_t start = 0;
    while (start < raw.size() && (raw[start] == ' ' || raw[start] == '\t'))
        ++start;
    return start > 0 ? raw.substr(start) : raw;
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

struct SoftDvfsStep {
    double triggerC = 999.0;
    double releaseC = 999.0;
    int cpuState = 0;
    int gpuState = 0;
};

struct ProfileCfg {
    std::string name;
    std::vector<std::pair<double, double>> curve;
    double startC = 61.0;
    double stopC = 54.0;
    double kickPwm = 34.0;
    double kickSec = 0.6;
    double minPwm = 26.0;
    double minStopPwm = 20.0;
    double piTargetC = 73.0;
    double acousticCap = 80.0;
    double slewUpPerSec = 2.0;
    double slewDownPerSec = 1.0;
    bool softDvfsEnabled = true;
    std::array<SoftDvfsStep, 3> softSteps{};
};

ProfileCfg loadProfile(bool *fromOverride = nullptr) {
    std::string overrideName = readTrimmed(kOverrideFile);
    std::string name = !overrideName.empty() ? overrideName : readTrimmed(kProfileFile);
    if (fromOverride)
        *fromOverride = !overrideName.empty();
    if (name == "max")
        name = "performance";
    if (name.empty())
        name = "balanced";

    ProfileCfg cfg;
    if (name == "quiet") {
        cfg.name = "quiet";
        cfg.curve = {{56.0, 0.0}, {63.0, 24.0}, {69.0, 36.0}, {74.0, 48.0}, {79.0, 60.0}};
        cfg.startC = 63.0;
        cfg.stopC = 56.0;
        cfg.kickPwm = 32.0;
        cfg.kickSec = 0.6;
        cfg.minPwm = 24.0;
        cfg.minStopPwm = 20.0;
        cfg.piTargetC = 72.0;
        cfg.acousticCap = 60.0;
        cfg.slewUpPerSec = 1.5;
        cfg.slewDownPerSec = 1.0;
        cfg.softDvfsEnabled = true;
        // cpufreq-cpu4 state 4 = 1056 MHz; devfreq-5900000.gpu state 5 = 465 MHz
        cfg.softSteps = {{
            {75.0, 71.0, 4, 0},
            {79.0, 75.0, 4, 5},
            {82.0, 78.0, 4, 5},
        }};
    } else if (name == "performance") {
        cfg.name = "performance";
        cfg.curve = {
            {50.0, 0.0}, {57.0, 36.0}, {64.0, 64.0}, {70.0, 90.0},
            {76.0, 115.0}, {82.0, 140.0}, {88.0, 190.0}, {92.0, 230.0},
        };
        cfg.startC = 57.0;
        cfg.stopC = 50.0;
        cfg.kickPwm = 40.0;
        cfg.kickSec = 0.6;
        cfg.minPwm = 32.0;
        cfg.minStopPwm = 20.0;
        cfg.piTargetC = 76.0;
        cfg.acousticCap = 140.0;
        cfg.slewUpPerSec = 5.0;
        cfg.slewDownPerSec = 2.0;
        cfg.softDvfsEnabled = false;
    } else {
        cfg.name = "balanced";
        cfg.curve = {
            {54.0, 0.0}, {61.0, 26.0}, {68.0, 44.0},
            {73.0, 60.0}, {77.0, 74.0}, {81.0, 80.0},
        };
        cfg.startC = 61.0;
        cfg.stopC = 54.0;
        cfg.kickPwm = 34.0;
        cfg.kickSec = 0.6;
        cfg.minPwm = 26.0;
        cfg.minStopPwm = 20.0;
        cfg.piTargetC = 73.0;
        cfg.acousticCap = 80.0;
        cfg.slewUpPerSec = 2.0;
        cfg.slewDownPerSec = 1.0;
        cfg.softDvfsEnabled = true;
        // CPU-first thermal shield (keeps GPU unlocked at 950 MHz on Step 1):
        // cpufreq-cpu4: state 2 = 1536 MHz, state 3 = 1401.6 MHz, state 4 = 1056 MHz
        // devfreq-5900000.gpu: state 0 = 950 MHz, state 2 = 820 MHz, state 4 = 600 MHz
        cfg.softSteps = {{
            {74.0, 70.0, 2, 0},
            {78.0, 74.0, 3, 2},
            {82.0, 78.0, 4, 4},
        }};
    }
    return cfg;
}

double interpolate(double tempC, const std::vector<std::pair<double, double>> &curve) {
    if (curve.empty())
        return 0.0;
    if (tempC <= curve.front().first)
        return curve.front().second;
    if (tempC >= curve.back().first)
        return curve.back().second;
    for (size_t i = 0; i + 1 < curve.size(); ++i) {
        const double t0 = curve[i].first;
        const double p0 = curve[i].second;
        const double t1 = curve[i + 1].first;
        const double p1 = curve[i + 1].second;
        if (t0 <= tempC && tempC <= t1) {
            const double span = t1 - t0;
            if (span <= 0.0)
                return p1;
            const double ratio = (tempC - t0) / span;
            return p0 + ratio * (p1 - p0);
        }
    }
    return curve.back().second;
}

class FanController {
public:
    explicit FanController(const ProfileCfg &cfg) : cfg_(cfg) {}

    int step(int tempMc, double now) {
        const double nowC = static_cast<double>(tempMc) / 1000.0;
        double dt = kPollActiveSec;
        if (!hasEma_) {
            emaC_ = nowC;
            hasEma_ = true;
        } else {
            dt = std::clamp(now - lastStepTime_, 0.05, 5.0);
            const double alpha = dt / (kEmaTauSec + dt);
            emaC_ += alpha * (nowC - emaC_);
        }
        lastStepTime_ = now;

        const double hotC = std::max(emaC_, nowC);
        const double dwellDt = std::min(dt, kPollActiveSec);

        if (!running_) {
            if (emaC_ >= cfg_.startC || hotC >= kSafetyOverdriveStartC) {
                aboveSec_ += dwellDt;
                belowSec_ = 0.0;
            } else {
                aboveSec_ = 0.0;
            }
            if (aboveSec_ >= kStartDwellSec || hotC >= kSafetyOverdriveStartC) {
                running_ = true;
                stopping_ = false;
                stopHoldUntil_ = 0.0;
                aboveSec_ = 0.0;
                belowSec_ = 0.0;
                integral_ = 0.0;
                kickUntil_ = now + cfg_.kickSec;
                appliedPwm_ = cfg_.kickPwm;
                targetPwm_ = cfg_.kickPwm;
            }
        } else {
            if (emaC_ <= cfg_.stopC && hotC < kSafetyOverdriveStartC) {
                belowSec_ += dwellDt;
                aboveSec_ = 0.0;
                if (belowSec_ >= kStopDwellSec)
                    stopping_ = true;
            } else {
                belowSec_ = 0.0;
                stopping_ = false;
                stopHoldUntil_ = 0.0;
            }
        }

        if (!running_) {
            appliedPwm_ = 0.0;
            targetPwm_ = 0.0;
            integral_ = 0.0;
            return 0;
        }

        if (stopping_) {
            targetPwm_ = cfg_.minStopPwm;
            integral_ = 0.0;
            const double maxDown = cfg_.slewDownPerSec * dt;
            if (appliedPwm_ > cfg_.minStopPwm) {
                appliedPwm_ = std::max(cfg_.minStopPwm, appliedPwm_ - maxDown);
            }
            if (appliedPwm_ <= cfg_.minStopPwm + 0.01) {
                appliedPwm_ = cfg_.minStopPwm;
                if (stopHoldUntil_ <= 0.0) {
                    stopHoldUntil_ = now + kMinStopHoldSec;
                } else if (now >= stopHoldUntil_) {
                    running_ = false;
                    stopping_ = false;
                    stopHoldUntil_ = 0.0;
                    belowSec_ = 0.0;
                    appliedPwm_ = 0.0;
                    targetPwm_ = 0.0;
                    return 0;
                }
            }
            return static_cast<int>(std::lround(appliedPwm_));
        }

        // Feedforward continuous curve + gentle bounded PI trim
        const double pwmFf = interpolate(emaC_, cfg_.curve);
        double pwmRaw = pwmFf;
        if (emaC_ > cfg_.piTargetC && pwmFf < cfg_.acousticCap) {
            const double err = emaC_ - cfg_.piTargetC;
            integral_ = std::clamp(integral_ + kPiKi * err * dt, kPiIMin, kPiIMax);
            pwmRaw = pwmFf + kPiKp * err + integral_;
        } else if (emaC_ <= cfg_.piTargetC) {
            // Smoothly unwind integral toward 0 below target so cool cruise tracks feedforward cleanly
            const double err = emaC_ - cfg_.piTargetC;
            if (integral_ > 0.0) {
                integral_ = std::max(0.0, integral_ + kPiKi * err * dt);
            } else if (integral_ < 0.0) {
                integral_ = std::min(0.0, integral_ - kPiKi * err * dt);
            }
            if (pwmFf < cfg_.acousticCap)
                pwmRaw = pwmFf + integral_;
        }
        pwmRaw = std::clamp(pwmRaw, cfg_.minPwm, cfg_.acousticCap);

        // Thermal safety overdrive (all profiles) strictly >= 85.0 C, capped at PWM 230 (100% RPM saturation)
        if (hotC >= kSafetyOverdriveStartC) {
            const std::vector<std::pair<double, double>> overdriveCurve = {
                {85.0, cfg_.acousticCap},
                {88.0, std::max(cfg_.acousticCap, 130.0)},
                {91.0, 180.0},
                {94.0, kMaxHardwarePwm},
            };
            double od = interpolate(hotC, overdriveCurve);
            if (cfg_.name == "performance")
                od = std::max(od, pwmFf);
            pwmRaw = std::clamp(std::max(pwmRaw, od), cfg_.minPwm, kMaxHardwarePwm);
        }

        targetPwm_ = pwmRaw;

        if (now < kickUntil_) {
            appliedPwm_ = std::max(appliedPwm_, cfg_.kickPwm);
        } else {
            const double upRate = (hotC >= kSafetyFastSlewC)
                                      ? std::max(cfg_.slewUpPerSec, kSafetyFastSlewPerSec)
                                      : cfg_.slewUpPerSec;
            const double maxUp = upRate * dt;
            const double maxDown = cfg_.slewDownPerSec * dt;
            if (targetPwm_ > appliedPwm_)
                appliedPwm_ = std::min(targetPwm_, appliedPwm_ + maxUp);
            else if (targetPwm_ < appliedPwm_)
                appliedPwm_ = std::max(targetPwm_, appliedPwm_ - maxDown);
            appliedPwm_ = std::max(appliedPwm_, cfg_.minStopPwm);
        }

        return static_cast<int>(std::lround(appliedPwm_));
    }

    double emaC() const { return emaC_; }
    int avgC() const { return static_cast<int>(std::lround(emaC_)); }
    double targetPwm() const { return targetPwm_; }
    double appliedPwm() const { return appliedPwm_; }
    bool running() const { return running_; }
    int acousticCap() const { return static_cast<int>(std::lround(cfg_.acousticCap)); }

    void setProfile(const ProfileCfg &cfg) {
        cfg_ = cfg;
        integral_ = std::clamp(integral_, kPiIMin, kPiIMax);
        // Preserve running_, emaC_, and appliedPwm_ for glitch-free SIGHUP transitions
    }

private:
    ProfileCfg cfg_;
    bool hasEma_ = false;
    double emaC_ = 0.0;
    double lastStepTime_ = 0.0;
    double appliedPwm_ = 0.0;
    double targetPwm_ = 0.0;
    double integral_ = 0.0;
    bool running_ = false;
    bool stopping_ = false;
    double aboveSec_ = 0.0;
    double belowSec_ = 0.0;
    double kickUntil_ = 0.0;
    double stopHoldUntil_ = 0.0;
};

class SoftDvfsLadder {
public:
    void reset() {
        level_ = 0;
        pendingLevel_ = 0;
        pendingSince_ = 0.0;
    }

    int update(double emaC, double now, const ProfileCfg &cfg) {
        if (!cfg.softDvfsEnabled) {
            reset();
            return 0;
        }

        int desired = level_;
        // Check upward transitions (can step up through highest crossed trigger)
        for (int idx = 2; idx >= 0; --idx) {
            if (emaC >= cfg.softSteps[static_cast<size_t>(idx)].triggerC) {
                desired = std::max(desired, idx + 1);
                break;
            }
        }
        // Check downward transitions with 4 C hysteresis
        while (desired > 0) {
            const auto &curStep = cfg.softSteps[static_cast<size_t>(desired - 1)];
            if (emaC <= curStep.releaseC)
                --desired;
            else
                break;
        }

        if (desired == level_) {
            pendingLevel_ = level_;
            pendingSince_ = 0.0;
            return level_;
        }

        if (desired != pendingLevel_) {
            pendingLevel_ = desired;
            pendingSince_ = now;
            return level_;
        }

        if ((now - pendingSince_) >= kSoftDvfsDwellSec) {
            level_ = desired;
            pendingSince_ = 0.0;
        }
        return level_;
    }

    int level() const { return level_; }

    std::pair<int, int> statesFor(const ProfileCfg &cfg) const {
        if (!cfg.softDvfsEnabled || level_ <= 0 || level_ > 3)
            return {0, 0};
        const auto &st = cfg.softSteps[static_cast<size_t>(level_ - 1)];
        return {st.cpuState, st.gpuState};
    }

private:
    int level_ = 0;
    int pendingLevel_ = 0;
    double pendingSince_ = 0.0;
};

class Zones {
public:
    ~Zones() { closeAll(); }

    void scanIfNeeded(double now, bool force = false) {
        if (!force && (now - lastScan_) < kZoneRescanSec && !fds_.empty())
            return;
        lastScan_ = now;
        closeAll();
        std::error_code ec;
        for (const auto &ent : fs::directory_iterator("/sys/class/thermal", ec)) {
            const std::string fname = ent.path().filename().string();
            if (fname.rfind("thermal_zone", 0) != 0)
                continue;
            const std::string name = readTrimmed(ent.path() / "type");
            if (name.rfind("cpuss", 0) != 0 && name.rfind("cpu-", 0) != 0 &&
                name.rfind("gpu", 0) != 0 && name.rfind("pm6125", 0) != 0) {
                continue;
            }
            int fd = ::open((ent.path() / "temp").c_str(), O_RDONLY);
            if (fd >= 0)
                fds_.push_back(fd);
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
    for (const auto &ent : fs::directory_iterator("/sys/class/hwmon", ec)) {
        if (ent.path().filename().string().rfind("hwmon", 0) != 0)
            continue;
        if (readTrimmed(ent.path() / "name") == "pwmfan")
            return ent.path();
    }
    return std::nullopt;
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
            if (readTrimmed(sub.path() / "type") == "pwm-fan") {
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

std::optional<fs::path> findCoolingDevByType(const std::string &targetType) {
    std::error_code ec;
    for (const auto &ent : fs::directory_iterator("/sys/class/thermal", ec)) {
        if (ent.path().filename().string().rfind("cooling_device", 0) != 0)
            continue;
        if (readTrimmed(ent.path() / "type") == targetType)
            return ent.path();
    }
    return std::nullopt;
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
    SoftDvfsLadder softDvfs;

    std::printf("fan: profile %s%s start %.0fC stop %.0fC cap %d slew +%.1f/-%.1f PWM/s (overdrive >=85C..230)\n",
                cfg.name.c_str(), isOverride ? " (override)" : "",
                cfg.startC, cfg.stopC, ctrl.acousticCap(),
                cfg.slewUpPerSec, cfg.slewDownPerSec);
    std::fflush(stdout);

    Zones zones;
    zones.scanIfNeeded(monoNow(), true);
    auto bigCpuCdev = findCoolingDevByType("cpufreq-cpu4");
    auto gpuCdev = findCoolingDevByType("devfreq-5900000.gpu");

    int appliedCpuCdevState = 0;
    int appliedGpuCdevState = 0;
    int safetyThrottleState = 0;
    int lastSoftLevel = 0;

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
            if (!cfg.softDvfsEnabled)
                softDvfs.reset();
            hasLogState = false;
            std::printf("fan: reloaded profile %s%s start %.0fC stop %.0fC cap %d slew +%.1f/-%.1f PWM/s\n",
                        cfg.name.c_str(), isOverride ? " (override)" : "",
                        cfg.startC, cfg.stopC, ctrl.acousticCap(),
                        cfg.slewUpPerSec, cfg.slewDownPerSec);
            std::fflush(stdout);
        }

        const double now = monoNow();
        if (!pwm || !pwm->exists()) {
            auto fanPath = findFan();
            ctrl = FanController(cfg);
            softDvfs.reset();
            if (!fanPath) {
                pwm.reset();
                ::poll(nullptr, 0, 5000);
                continue;
            }
            pwm.emplace(*fanPath);
            pwm->write(0, now);
        }

        zones.scanIfNeeded(now);
        const int tempMc = zones.hottest();
        const int applied = ctrl.step(tempMc, now);
        const double tempCD = static_cast<double>(tempMc) / 1000.0;
        const int tempC = tempMc / 1000;

        if (!pwm->write(applied, now)) {
            pwm.reset();
            continue;
        }

        // Closed-loop Soft-DVFS thermal-power shedding ladder (quiet & balanced)
        const int softLevel = softDvfs.update(ctrl.emaC(), now, cfg);
        const auto [softCpuState, softGpuState] = softDvfs.statesFor(cfg);
        if (softLevel != lastSoftLevel) {
            std::printf("fan: soft-dvfs level=%d (cpu_state=%d gpu_state=%d) at ema=%.1fC [%s]\n",
                        softLevel, softCpuState, softGpuState, ctrl.emaC(), cfg.name.c_str());
            std::fflush(stdout);
            lastSoftLevel = softLevel;
        }

        // Emergency passive failsafe throttle for big cluster across all profiles (95/98/101 C)
        int wantSafety = safetyThrottleState;
        if (tempC >= 101)
            wantSafety = 3;
        else if (tempC >= 98)
            wantSafety = 2;
        else if (tempC >= 95)
            wantSafety = 1;
        else if (tempC <= 89)
            wantSafety = 0;
        if (wantSafety != safetyThrottleState) {
            safetyThrottleState = wantSafety;
            std::printf("fan: big-core safety throttle state=%d at %dC\n", safetyThrottleState, tempC);
            std::fflush(stdout);
        }

        const int wantCpuState = std::max(softCpuState, safetyThrottleState);
        if (bigCpuCdev && wantCpuState != appliedCpuCdevState) {
            if (writeText(*bigCpuCdev / "cur_state", std::to_string(wantCpuState)))
                appliedCpuCdevState = wantCpuState;
        }
        if (gpuCdev && softGpuState != appliedGpuCdevState) {
            if (writeText(*gpuCdev / "cur_state", std::to_string(softGpuState)))
                appliedGpuCdevState = softGpuState;
        }

        const bool changed = !hasLogState || (ctrl.running() != lastLogState) || std::abs(applied - lastLogPwm) >= 4;
        if (changed || (now - lastLog) >= kHeartbeatSec) {
            std::printf("fan: ema %.1fC now %.1fC target %.1f pwm %d %s [%s] dvfs=L%d\n",
                        ctrl.emaC(), tempCD, ctrl.targetPwm(), applied,
                        ctrl.running() ? "on" : "off", cfg.name.c_str(), softLevel);
            std::fflush(stdout);
            lastLog = now;
            hasLogState = true;
            lastLogState = ctrl.running();
            lastLogPwm = applied;
        }

        const bool activeCadence = ctrl.running() ||
                                   tempCD >= (cfg.startC - kNearStartC) ||
                                   ctrl.emaC() >= (cfg.startC - kNearStartC) ||
                                   softLevel > 0;
        const int delayMs = activeCadence
                                ? static_cast<int>(kPollActiveSec * 1000)
                                : static_cast<int>(kPollIdleSec * 1000);
        ::poll(nullptr, 0, delayMs);
    }

    if (bigCpuCdev && appliedCpuCdevState != 0)
        writeText(*bigCpuCdev / "cur_state", "0");
    if (gpuCdev && appliedGpuCdevState != 0)
        writeText(*gpuCdev / "cur_state", "0");
    return 0;
}
