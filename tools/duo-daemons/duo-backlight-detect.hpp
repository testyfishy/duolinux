#pragma once

// Dynamic Top/Bottom /sys/class/backlight/* auto-discovery for DuoLinux daemons.
// Preserves exact Duo Lite fast-path (`backlight` + `serial0-0`) while gracefully
// adapting to Retroid Pocket Duo (Q-7790) or other dual-screen sysfs names.

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace duobl {

struct BacklightPair {
    std::string top;
    std::string bottom;
};

inline std::string toLowerCopy(const std::string &s) {
    std::string out = s;
    for (char &ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

inline bool containsAny(const std::string &hay, const std::initializer_list<const char *> &needles) {
    for (const char *n : needles) {
        if (hay.find(n) != std::string::npos)
            return true;
    }
    return false;
}

inline BacklightPair detectBacklights(const std::filesystem::path &root = "/sys/class/backlight") {
    namespace fs = std::filesystem;
    std::error_code ec;

    BacklightPair res;
    if (const char *envTop = std::getenv("DUO_TOP_BACKLIGHT"); envTop && *envTop) {
        if (fs::exists(root / envTop, ec))
            res.top = envTop;
    }
    if (const char *envBot = std::getenv("DUO_BOTTOM_BACKLIGHT"); envBot && *envBot) {
        if (fs::exists(root / envBot, ec))
            res.bottom = envBot;
    }
    if (!res.top.empty() && !res.bottom.empty())
        return res;

    // Exact Duo Lite (SM6125) fast-path: zero behavior change on existing hardware.
    if (res.top.empty() && res.bottom.empty() &&
        fs::exists(root / "backlight", ec) &&
        fs::exists(root / "serial0-0", ec)) {
        return {"backlight", "serial0-0"};
    }

    std::vector<std::string> entries;
    if (fs::exists(root, ec)) {
        for (const auto &ent : fs::directory_iterator(root, ec)) {
            if (!ent.is_directory(ec) && !ent.is_symlink(ec))
                continue;
            const std::string name = ent.path().filename().string();
            if (!name.empty())
                entries.push_back(name);
        }
    }
    std::sort(entries.begin(), entries.end());

    // Heuristic pass: match well-known secondary/bottom vs primary/top names.
    for (const std::string &name : entries) {
        const std::string lc = toLowerCopy(name);
        if (res.bottom.empty() && name != res.top &&
            (name == "serial0-0" ||
             containsAny(lc, {"wl818", "bottom", "secondary", "dsi1", "dsi-2", "panel1", "dp"}))) {
            res.bottom = name;
        } else if (res.top.empty() && name != res.bottom &&
                   (name == "backlight" ||
                    containsAny(lc, {"top", "primary", "dsi0", "dsi-1", "panel0"}))) {
            res.top = name;
        }
    }

    // Deterministic fallback: first remaining node -> top, second remaining node -> bottom.
    for (const std::string &name : entries) {
        if (res.top.empty() && name != res.bottom)
            res.top = name;
        else if (res.bottom.empty() && name != res.top)
            res.bottom = name;
    }

    return res;
}

}  // namespace duobl
