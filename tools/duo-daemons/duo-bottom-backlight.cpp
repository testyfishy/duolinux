// Root helper to control the bottom panel backlight independently.
// Supports serialized user brightness (`set`), screen power (`on`/`off`),
// and PID-leased temporary dimming (`dim <pid> [level]` / `undim [pid]`)
// that never overwrites `/run/duo-bottom-level` and recovers automatically
// via `duo-brightness-guard` if the dimming app exits or crashes.

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <sys/file.h>
#include <unistd.h>

#include "duo-backlight-detect.hpp"

namespace fs = std::filesystem;

namespace {

const fs::path kBacklightRoot("/sys/class/backlight");
const fs::path kBottomOffFlag("/run/duo-bottom-off");
const fs::path kBottomLevelFile("/run/duo-bottom-level");
const fs::path kBottomDimPidFile("/run/duo-bottom-dim.pid");
const char *kLockFile = "/run/duo-bottom-backlight.lock";
constexpr int kFloorPercent = 12;

const duobl::BacklightPair &backlights() {
    static const duobl::BacklightPair pair = duobl::detectBacklights(kBacklightRoot);
    return pair;
}

fs::path topBacklightDir() {
    const auto &p = backlights();
    return p.top.empty() ? fs::path() : (kBacklightRoot / p.top);
}

fs::path bottomBacklightDir() {
    const auto &p = backlights();
    return p.bottom.empty() ? fs::path() : (kBacklightRoot / p.bottom);
}

class ScopedFileLock {
public:
    explicit ScopedFileLock(const char *path) {
        fd_ = ::open(path, O_CREAT | O_RDWR, 0644);
        if (fd_ >= 0) {
            while (::flock(fd_, LOCK_EX) < 0 && errno == EINTR) {}
        }
    }
    ~ScopedFileLock() {
        if (fd_ >= 0) {
            ::flock(fd_, LOCK_UN);
            ::close(fd_);
        }
    }

private:
    int fd_ = -1;
};

std::optional<int> readInt(const fs::path &path) {
    std::ifstream in(path);
    if (!in)
        return std::nullopt;
    std::string raw;
    if (!std::getline(in, raw))
        return std::nullopt;
    char *end = nullptr;
    long val = std::strtol(raw.c_str(), &end, 10);
    if (end == raw.c_str())
        return std::nullopt;
    return static_cast<int>(val);
}

void writeQuiet(const fs::path &path, const std::string &value) {
    std::ofstream out(path);
    if (out)
        out << value;
}

bool parseStrictInt(const char *s, int &out) {
    if (!s || !*s)
        return false;
    char *end = nullptr;
    long v = std::strtol(s, &end, 10);
    if (*end != '\0')
        return false;
    out = static_cast<int>(v);
    return true;
}

bool isPidAlive(int pid) {
    if (pid <= 1)
        return false;
    return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
}

int floorFor(int maximum) {
    return std::max(1, maximum * kFloorPercent / 100);
}

std::optional<int> clampedBottom(int level) {
    const fs::path botDir = bottomBacklightDir();
    if (botDir.empty())
        return std::nullopt;
    auto botMax = readInt(botDir / "max_brightness");
    if (!botMax || *botMax <= 0)
        return std::nullopt;
    return std::clamp(level, floorFor(*botMax), *botMax);
}

std::optional<int> resolveSavedUserLevel() {
    const fs::path botDir = bottomBacklightDir();
    if (botDir.empty())
        return std::nullopt;
    auto botMax = readInt(botDir / "max_brightness");
    if (!botMax || *botMax <= 0)
        return std::nullopt;
    if (auto saved = readInt(kBottomLevelFile)) {
        return std::clamp(*saved, floorFor(*botMax), *botMax);
    }
    const fs::path topDir = topBacklightDir();
    if (!topDir.empty()) {
        auto topCur = readInt(topDir / "brightness");
        auto topMax = readInt(topDir / "max_brightness");
        if (topCur && topMax && *topMax > 0) {
            int scaled = static_cast<int>(
                std::lround(static_cast<double>(*topCur) * (*botMax) / (*topMax)));
            return std::clamp(scaled, floorFor(*botMax), *botMax);
        }
    }
    return *botMax;
}

int turnOff() {
    ScopedFileLock lock(kLockFile);
    std::error_code ec;
    fs::remove(kBottomDimPidFile, ec);
    std::ofstream flag(kBottomOffFlag);
    const fs::path botDir = bottomBacklightDir();
    if (!botDir.empty()) {
        writeQuiet(botDir / "brightness", "0");
        writeQuiet(botDir / "bl_power", "1");
    }
    return 0;
}

int setLevel(int rawLevel) {
    ScopedFileLock lock(kLockFile);
    const fs::path botDir = bottomBacklightDir();
    auto target = clampedBottom(rawLevel);
    if (!target || botDir.empty())
        return 1;
    writeQuiet(kBottomLevelFile, std::to_string(*target));
    std::error_code ec;
    // Explicit user brightness change clears any active app dim lease immediately.
    fs::remove(kBottomDimPidFile, ec);
    if (fs::exists(kBottomOffFlag, ec))
        return 0;
    writeQuiet(botDir / "brightness", std::to_string(*target));
    return 0;
}

int dimForPid(int pid, int rawLevel) {
    ScopedFileLock lock(kLockFile);
    if (pid <= 1)
        return 2;
    std::error_code ec;
    if (fs::exists(kBottomOffFlag, ec))
        return 0;

    const fs::path botDir = bottomBacklightDir();
    if (botDir.empty())
        return 1;
    auto botMax = readInt(botDir / "max_brightness");
    if (!botMax || *botMax <= 0)
        return 1;
    const int floorVal = floorFor(*botMax);

    // Seed /run/duo-bottom-level ONLY if missing (never overwrite user brightness with dim!).
    if (!fs::exists(kBottomLevelFile, ec)) {
        auto cur = readInt(botDir / "brightness");
        const int seed = (cur && *cur > floorVal) ? std::clamp(*cur, floorVal, *botMax) : *botMax;
        writeQuiet(kBottomLevelFile, std::to_string(seed));
    }

    writeQuiet(kBottomDimPidFile, std::to_string(pid) + "\n");
    const int dimTarget = std::clamp(rawLevel, floorVal, *botMax);
    writeQuiet(botDir / "brightness", std::to_string(dimTarget));
    return 0;
}

int undimForPid(int pid) {
    ScopedFileLock lock(kLockFile);
    std::error_code ec;
    if (pid > 1 && fs::exists(kBottomDimPidFile, ec)) {
        if (auto owner = readInt(kBottomDimPidFile)) {
            if (*owner > 1 && *owner != pid && isPidAlive(*owner))
                return 0;  // Another live app owns the dim lease; don't clobber it.
        }
    }
    fs::remove(kBottomDimPidFile, ec);
    if (fs::exists(kBottomOffFlag, ec))
        return 0;

    const fs::path botDir = bottomBacklightDir();
    if (auto target = resolveSavedUserLevel(); target && !botDir.empty()) {
        writeQuiet(botDir / "brightness", std::to_string(*target));
    }
    return 0;
}

int turnOn() {
    ScopedFileLock lock(kLockFile);
    std::error_code ec;
    fs::remove(kBottomOffFlag, ec);
    fs::remove(kBottomDimPidFile, ec);
    const fs::path botDir = bottomBacklightDir();
    if (!botDir.empty()) {
        writeQuiet(botDir / "bl_power", "0");
        if (auto target = resolveSavedUserLevel())
            writeQuiet(botDir / "brightness", std::to_string(*target));
    }
    return 0;
}

int printStatus() {
    ScopedFileLock lock(kLockFile);
    std::error_code ec;
    const fs::path botDir = bottomBacklightDir();
    auto hw = botDir.empty() ? std::nullopt : readInt(botDir / "brightness");
    auto saved = readInt(kBottomLevelFile);
    auto dimPid = readInt(kBottomDimPidFile);
    bool off = fs::exists(kBottomOffFlag, ec);
    std::printf("hw=%d saved=%d dim_pid=%d off=%d dev=%s\n",
                hw ? *hw : -1,
                saved ? *saved : -1,
                dimPid ? *dimPid : 0,
                off ? 1 : 0,
                backlights().bottom.empty() ? "none" : backlights().bottom.c_str());
    return 0;
}

}  // namespace

int main(int argc, char *argv[]) {
    if (argc == 2 && (std::strcmp(argv[1], "on") == 0 || std::strcmp(argv[1], "off") == 0)) {
        return (std::strcmp(argv[1], "off") == 0) ? turnOff() : turnOn();
    }
    if (argc == 2 && std::strcmp(argv[1], "status") == 0) {
        return printStatus();
    }
    if (argc == 3 && std::strcmp(argv[1], "set") == 0) {
        int level = 0;
        if (!parseStrictInt(argv[2], level)) {
            std::fprintf(stderr, "Usage: duo-bottom-backlight set <0..255>\n");
            return 2;
        }
        return setLevel(level);
    }
    if ((argc == 3 || argc == 4) && std::strcmp(argv[1], "dim") == 0) {
        int pid = 0;
        if (!parseStrictInt(argv[2], pid) || pid <= 1) {
            std::fprintf(stderr, "Usage: duo-bottom-backlight dim <pid> [0..255]\n");
            return 2;
        }
        int level = 0;
        if (argc == 4 && !parseStrictInt(argv[3], level)) {
            std::fprintf(stderr, "Usage: duo-bottom-backlight dim <pid> [0..255]\n");
            return 2;
        }
        return dimForPid(pid, level);
    }
    if ((argc == 2 || argc == 3) && std::strcmp(argv[1], "undim") == 0) {
        int pid = 0;
        if (argc == 3 && !parseStrictInt(argv[2], pid)) {
            std::fprintf(stderr, "Usage: duo-bottom-backlight undim [pid]\n");
            return 2;
        }
        return undimForPid(pid);
    }
    std::fprintf(stderr, "Usage: duo-bottom-backlight <on|off|set N|dim PID [N]|undim [PID]|status>\n");
    return 2;
}
