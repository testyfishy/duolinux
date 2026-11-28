// Backlight floor guard for the two-panel handheld.
// Deliberately touches only sysfs (never kscreen-doctor) so it never triggers KWin modesets.

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <poll.h>
#include <string>

namespace fs = std::filesystem;

namespace {

constexpr int kFloorPercent = 12;
constexpr int kPollMs = 2000;
const fs::path kBacklightRoot("/sys/class/backlight");
const char *kTop = "backlight";
const char *kBottom = "serial0-0";
const fs::path kBottomOffFlag("/run/duo-bottom-off");

volatile std::sig_atomic_t gStop = 0;

void handleSignal(int) {
    gStop = 1;
}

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

int floorFor(int maximum) {
    return std::max(1, maximum * kFloorPercent / 100);
}

void clampFloor(const char *device) {
    const fs::path devDir = kBacklightRoot / device;
    auto maximum = readInt(devDir / "max_brightness");
    auto current = readInt(devDir / "brightness");
    if (!maximum || !current)
        return;
    int floorVal = floorFor(*maximum);
    if (*current < floorVal) {
        std::ofstream out(devDir / "brightness");
        if (out) {
            out << floorVal;
            out.flush();
            if (out) {
                std::printf("brightness-guard: %s %d -> %d\n", device, *current, floorVal);
                std::fflush(stdout);
            }
        }
    }
}

}  // namespace

int main() {
    struct sigaction sa{};
    sa.sa_handler = handleSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);

    std::error_code ec;
    while (!gStop) {
        clampFloor(kTop);
        if (!fs::exists(kBottomOffFlag, ec))
            clampFloor(kBottom);
        ::poll(nullptr, 0, kPollMs);
    }
    return 0;
}
