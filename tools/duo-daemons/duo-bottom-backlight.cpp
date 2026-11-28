// Root helper to control the bottom panel backlight independently.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

namespace fs = std::filesystem;

namespace {

const fs::path kBacklightRoot("/sys/class/backlight");
const fs::path kTop("backlight");
const fs::path kBottom("serial0-0");
const fs::path kBottomOffFlag("/run/duo-bottom-off");
const fs::path kBottomLevelFile("/run/duo-bottom-level");
constexpr int kFloorPercent = 12;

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

int floorFor(int maximum) {
    return std::max(1, maximum * kFloorPercent / 100);
}

std::optional<int> clampedBottom(int level) {
    auto botMax = readInt(kBacklightRoot / kBottom / "max_brightness");
    if (!botMax || *botMax <= 0)
        return std::nullopt;
    return std::clamp(level, floorFor(*botMax), *botMax);
}

int turnOff() {
    std::ofstream flag(kBottomOffFlag);
    const fs::path botDir = kBacklightRoot / kBottom;
    writeQuiet(botDir / "brightness", "0");
    writeQuiet(botDir / "bl_power", "1");
    return 0;
}

int setLevel(int rawLevel) {
    auto target = clampedBottom(rawLevel);
    if (!target)
        return 1;
    writeQuiet(kBottomLevelFile, std::to_string(*target));
    std::error_code ec;
    if (fs::exists(kBottomOffFlag, ec))
        return 0;
    writeQuiet(kBacklightRoot / kBottom / "brightness", std::to_string(*target));
    return 0;
}

int turnOn() {
    std::error_code ec;
    fs::remove(kBottomOffFlag, ec);
    const fs::path botDir = kBacklightRoot / kBottom;
    writeQuiet(botDir / "bl_power", "0");

    std::optional<int> target;
    if (auto saved = readInt(kBottomLevelFile)) {
        target = clampedBottom(*saved);
    } else {
        const fs::path topDir = kBacklightRoot / kTop;
        auto topCur = readInt(topDir / "brightness");
        auto topMax = readInt(topDir / "max_brightness");
        auto botMax = readInt(botDir / "max_brightness");
        if (topCur && topMax && *topMax > 0 && botMax && *botMax > 0) {
            int scaled = static_cast<int>(
                std::lround(static_cast<double>(*topCur) * (*botMax) / (*topMax)));
            target = clampedBottom(scaled);
        } else {
            target = clampedBottom(0);
        }
    }
    if (target)
        writeQuiet(botDir / "brightness", std::to_string(*target));
    return 0;
}

}  // namespace

int main(int argc, char *argv[]) {
    if (argc == 2 && (std::strcmp(argv[1], "on") == 0 || std::strcmp(argv[1], "off") == 0)) {
        return (std::strcmp(argv[1], "off") == 0) ? turnOff() : turnOn();
    }
    if (argc == 3 && std::strcmp(argv[1], "set") == 0) {
        int level = 0;
        if (!parseStrictInt(argv[2], level)) {
            std::fprintf(stderr, "Usage: duo-bottom-backlight set <0..255>\n");
            return 2;
        }
        return setLevel(level);
    }
    std::fprintf(stderr, "Usage: duo-bottom-backlight <on|off|set N>\n");
    return 2;
}
