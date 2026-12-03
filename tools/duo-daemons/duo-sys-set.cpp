// Validated root helper for DuoLite Control system settings.

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

namespace {

const fs::path kFanFile("/etc/duo/fan-profile");
const fs::path kGamemodeRefFile("/run/duo-gamemode/refcount");
const fs::path kGamemodeCtl("/usr/local/sbin/duo-gamemode-ctl");
const fs::path kMouseFile("/etc/duo/mouse-mode");
const fs::path kChargeFile("/etc/duo/charge-limit");
const fs::path kCtrlFile("/etc/duo/controller.json");
const fs::path kBatDir("/sys/class/power_supply/battery");
const fs::path kMouseProfiles[] = {
    fs::path("/etc/inputplumber/profiles/mouse-left.yaml"),
    fs::path("/etc/inputplumber/profiles/mouse-right.yaml"),
};

bool writeText(const fs::path &path, const std::string &content, mode_t mode = 0644) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return false;
    out << content;
    out.close();
    if (!out)
        return false;
    ::chmod(path.c_str(), mode);
    return true;
}

std::optional<std::string> readText(const fs::path &path) {
    std::ifstream in(path);
    if (!in)
        return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int runExec(const std::vector<const char *> &argv) {
    pid_t pid = ::fork();
    if (pid < 0)
        return 1;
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
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return 1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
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

bool writeTextAtomic(const fs::path &path, const std::string &content, mode_t mode = 0644) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    const fs::path tmpPath = path.parent_path() / ("." + path.filename().string() + ".tmp." + std::to_string(::getpid()));
    {
        std::ofstream out(tmpPath, std::ios::trunc);
        if (!out)
            return false;
        out << content;
        out.flush();
        if (!out) {
            fs::remove(tmpPath, ec);
            return false;
        }
    }
    ::chmod(tmpPath.c_str(), mode);
    if (::rename(tmpPath.c_str(), path.c_str()) != 0) {
        fs::remove(tmpPath, ec);
        return false;
    }
    return true;
}

int setFanProfile(const std::string &rawProfile) {
    std::string profile = (rawProfile == "max") ? "performance" : rawProfile;
    if (profile != "quiet" && profile != "balanced" && profile != "performance") {
        std::fprintf(stderr, "invalid fan profile: %s\n", rawProfile.c_str());
        return 2;
    }
    if (!writeTextAtomic(kFanFile, profile + "\n"))
        return 1;

    // Glitch-free reload via SIGHUP so RPM never drops to 0; fall back to restart only if not running.
    int rc = runExec({"pkill", "-HUP", "-x", "duo-fan"});
    if (rc != 0)
        rc = runExec({"systemctl", "restart", "duo-fan.service"});

    // If duo-gamemode is currently active (refcount > 0), immediately refresh active gaming clocks/fan!
    if (auto refRaw = readText(kGamemodeRefFile)) {
        char *end = nullptr;
        long count = std::strtol(refRaw->c_str(), &end, 10);
        std::error_code ec;
        if (end != refRaw->c_str() && count > 0 && fs::exists(kGamemodeCtl, ec))
            runExec({kGamemodeCtl.c_str(), "refresh"});
    }
    return rc;
}

int setMouseMode(const std::string &mode) {
    if (mode != "on" && mode != "off") {
        std::fprintf(stderr, "invalid mouse mode: %s\n", mode.c_str());
        return 2;
    }
    if (!writeText(kMouseFile, mode + "\n"))
        return 1;
    return runExec({"/usr/local/bin/duo-mouse-apply"});
}

int setMouseSpeed(const std::string &speed) {
    if (speed != "500" && speed != "900" && speed != "1400" && speed != "2000") {
        std::fprintf(stderr, "invalid mouse speed: %s\n", speed.c_str());
        return 2;
    }
    const std::regex re(R"(speed_pps:\s*\d+)");
    const std::string repl = "speed_pps: " + speed;
    for (const auto &profile : kMouseProfiles) {
        std::error_code ec;
        if (!fs::exists(profile, ec))
            continue;
        auto raw = readText(profile);
        if (!raw)
            return 1;
        std::string updated = std::regex_replace(*raw, re, repl);
        if (!writeText(profile, updated))
            return 1;
    }
    return runExec({"/usr/local/bin/duo-mouse-apply"});
}

int setSystemdToggle(const char *unit, const std::string &mode) {
    if (mode != "on" && mode != "off") {
        std::fprintf(stderr, "invalid mode for %s: %s\n", unit, mode.c_str());
        return 2;
    }
    const char *action = (mode == "on") ? "enable" : "disable";
    return runExec({"systemctl", action, "--now", unit});
}

int setChargeLimit(const char *startStr, const char *endStr) {
    int start = 0, end = 0;
    if (!parseStrictInt(startStr, start) || !parseStrictInt(endStr, end)) {
        std::fprintf(stderr, "charge thresholds must be integers\n");
        return 2;
    }
    if (!(50 <= start && start < end && end <= 100)) {
        std::fprintf(stderr, "require 50 <= start < end <= 100\n");
        return 2;
    }

    const fs::path startP = kBatDir / "charge_control_start_threshold";
    const fs::path endP = kBatDir / "charge_control_end_threshold";
    std::error_code ec;
    if (!fs::exists(startP, ec) || !fs::exists(endP, ec)) {
        std::fprintf(stderr, "charge_control sysfs missing\n");
        return 1;
    }
    auto curEndRaw = readText(endP);
    int curEnd = 100;
    if (curEndRaw) {
        char *e = nullptr;
        curEnd = static_cast<int>(std::strtol(curEndRaw->c_str(), &e, 10));
    }
    auto writeSys = [](const fs::path &p, int v) -> bool {
        std::ofstream out(p);
        if (!out)
            return false;
        out << v << "\n";
        return static_cast<bool>(out);
    };
    bool ok = false;
    if (start < curEnd)
        ok = writeSys(startP, start) && writeSys(endP, end);
    else
        ok = writeSys(endP, end) && writeSys(startP, start);
    if (!ok) {
        std::fprintf(stderr, "failed writing charge_control sysfs\n");
        return 1;
    }

    if (!writeText(kChargeFile, std::to_string(start) + " " + std::to_string(end) + "\n"))
        return 1;
    return 0;
}

void skipWs(const std::string &s, size_t &i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
}

bool appendUtf8(std::string &out, unsigned int cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        return false;
    }
    return true;
}

bool parseJsonString(const std::string &s, size_t &i, std::string &out, std::string &err) {
    if (i >= s.size() || s[i] != '"') {
        err = "expected '\"'";
        return false;
    }
    ++i;
    out.clear();
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i++]);
        if (c == '"')
            return true;
        if (c < 0x20) {
            err = "unescaped control character in string";
            return false;
        }
        if (c != '\\') {
            out.push_back(static_cast<char>(c));
            continue;
        }
        if (i >= s.size()) {
            err = "unterminated escape";
            return false;
        }
        char esc = s[i++];
        switch (esc) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                if (i + 4 > s.size()) {
                    err = "short unicode escape";
                    return false;
                }
                unsigned int cp = 0;
                for (int k = 0; k < 4; ++k) {
                    char h = s[i++];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= static_cast<unsigned int>(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned int>(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned int>(h - 'A' + 10);
                    else {
                        err = "invalid hex in unicode escape";
                        return false;
                    }
                }
                if (!appendUtf8(out, cp)) {
                    err = "invalid codepoint";
                    return false;
                }
                break;
            }
            default:
                err = "invalid escape character";
                return false;
        }
    }
    err = "unterminated string";
    return false;
}

bool parseStringMapJson(const std::string &s, std::map<std::string, std::string> &out, std::string &err) {
    size_t i = 0;
    skipWs(s, i);
    if (i >= s.size() || s[i] != '{') {
        err = "controller config must be a JSON object";
        return false;
    }
    ++i;
    skipWs(s, i);
    out.clear();
    if (i < s.size() && s[i] == '}') {
        ++i;
        skipWs(s, i);
        if (i != s.size()) {
            err = "trailing data";
            return false;
        }
        return true;
    }
    while (true) {
        std::string key, val;
        skipWs(s, i);
        if (!parseJsonString(s, i, key, err))
            return false;
        skipWs(s, i);
        if (i >= s.size() || s[i] != ':') {
            err = "expected ':'";
            return false;
        }
        ++i;
        skipWs(s, i);
        if (i >= s.size() || s[i] != '"') {
            err = "controller config must be a string->string JSON object";
            return false;
        }
        if (!parseJsonString(s, i, val, err))
            return false;
        out[key] = val;
        skipWs(s, i);
        if (i >= s.size()) {
            err = "unexpected end of object";
            return false;
        }
        if (s[i] == '}') {
            ++i;
            break;
        }
        if (s[i] != ',') {
            err = "expected ',' or '}'";
            return false;
        }
        ++i;
    }
    skipWs(s, i);
    if (i != s.size()) {
        err = "trailing data";
        return false;
    }
    return true;
}

std::string jsonEscape(const std::string &s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
    return out;
}

int setControllerJson() {
    std::ostringstream ss;
    ss << std::cin.rdbuf();
    const std::string raw = ss.str();

    std::map<std::string, std::string> data;
    std::string err;
    if (!parseStringMapJson(raw, data, err)) {
        std::fprintf(stderr, "invalid JSON: %s\n", err.c_str());
        return 2;
    }

    std::ostringstream out;
    out << "{";
    if (!data.empty()) {
        out << "\n";
        size_t idx = 0;
        for (const auto &[k, v] : data) {
            out << "  " << jsonEscape(k) << ": " << jsonEscape(v);
            if (++idx < data.size())
                out << ",";
            out << "\n";
        }
    }
    out << "}\n";

    if (!writeText(kCtrlFile, out.str()))
        return 1;
    return runExec({"/usr/local/bin/duo-controller-apply"});
}

}  // namespace

int main(int argc, char *argv[]) {
    if (argc == 3 && std::strcmp(argv[1], "fan-profile") == 0)
        return setFanProfile(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "mouse-mode") == 0)
        return setMouseMode(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "mouse-speed") == 0)
        return setMouseSpeed(argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "lid-suspend") == 0)
        return setSystemdToggle("duo-lid.service", argv[2]);
    if (argc == 3 && std::strcmp(argv[1], "input-boost") == 0)
        return setSystemdToggle("duo-input-boost.service", argv[2]);
    if (argc == 4 && std::strcmp(argv[1], "charge-limit") == 0)
        return setChargeLimit(argv[2], argv[3]);
    if (argc == 2 && std::strcmp(argv[1], "controller-json") == 0)
        return setControllerJson();

    std::fprintf(
        stderr,
        "Usage: duo-sys-set <fan-profile P|mouse-mode on|off|mouse-speed 500|900|1400|2000|"
        "lid-suspend on|off|input-boost on|off|charge-limit S E|controller-json>\n");
    return 2;
}
