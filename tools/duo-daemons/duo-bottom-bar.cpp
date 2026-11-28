// Configure and apply the bottom screen standalone Plasma 6 widget bar.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <systemd/sd-bus.h>
#include <unistd.h>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

namespace {

const std::vector<std::string> kValidPlugins = {
    "org.kde.plasma.kickoff",
    "org.kde.plasma.volume",
    "org.kde.plasma.brightness",
    "org.kde.plasma.networkmanagement",
    "org.kde.plasma.battery",
    "org.kde.plasma.mediacontroller",
    "org.kde.plasma.notifications",
    "org.kde.plasma.clipboard",
    "org.kde.plasma.devicenotifier",
    "org.kde.plasma.digitalclock",
    "org.kde.plasma.lock_logout",
};

struct BarConfig {
    int height = 64;
    bool floating = true;
    std::string spacing = "even";
    std::vector<std::string> widgets = {
        "org.kde.plasma.kickoff",
        "org.kde.plasma.volume",
        "org.kde.plasma.brightness",
        "org.kde.plasma.networkmanagement",
        "org.kde.plasma.battery",
        "org.kde.plasma.mediacontroller",
        "org.kde.plasma.notifications",
    };
};

bool isValidPlugin(const std::string &id) {
    return std::find(kValidPlugins.begin(), kValidPlugins.end(), id) != kValidPlugins.end();
}

fs::path configPath() {
    const char *home = std::getenv("HOME");
    fs::path base = (home && *home) ? fs::path(home) : fs::path("/home/duo");
    return base / ".config" / "duo" / "bottom-bar.json";
}

void ensureSessionEnv() {
    const uid_t uid = ::getuid();
    std::string rt = "/run/user/" + std::to_string(uid);
    std::string bus = "unix:path=" + rt + "/bus";
    ::setenv("XDG_RUNTIME_DIR", rt.c_str(), 0);
    ::setenv("WAYLAND_DISPLAY", "wayland-0", 0);
    ::setenv("DBUS_SESSION_BUS_ADDRESS", bus.c_str(), 0);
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

bool parseJsonString(const std::string &s, size_t &i, std::string &out) {
    if (i >= s.size() || s[i] != '"')
        return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i++]);
        if (c == '"')
            return true;
        if (c < 0x20)
            return false;
        if (c != '\\') {
            out.push_back(static_cast<char>(c));
            continue;
        }
        if (i >= s.size())
            return false;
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
                if (i + 4 > s.size()) return false;
                unsigned int cp = 0;
                for (int k = 0; k < 4; ++k) {
                    char h = s[i++];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= static_cast<unsigned int>(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned int>(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned int>(h - 'A' + 10);
                    else return false;
                }
                if (!appendUtf8(out, cp)) return false;
                break;
            }
            default:
                return false;
        }
    }
    return false;
}

bool skipJsonValue(const std::string &s, size_t &i) {
    skipWs(s, i);
    if (i >= s.size()) return false;
    char c = s[i];
    if (c == '"') {
        std::string tmp;
        return parseJsonString(s, i, tmp);
    }
    if (c == '{') {
        ++i;
        skipWs(s, i);
        if (i < s.size() && s[i] == '}') { ++i; return true; }
        while (true) {
            std::string k;
            skipWs(s, i);
            if (!parseJsonString(s, i, k)) return false;
            skipWs(s, i);
            if (i >= s.size() || s[i] != ':') return false;
            ++i;
            if (!skipJsonValue(s, i)) return false;
            skipWs(s, i);
            if (i >= s.size()) return false;
            if (s[i] == '}') { ++i; return true; }
            if (s[i] != ',') return false;
            ++i;
        }
    }
    if (c == '[') {
        ++i;
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') { ++i; return true; }
        while (true) {
            if (!skipJsonValue(s, i)) return false;
            skipWs(s, i);
            if (i >= s.size()) return false;
            if (s[i] == ']') { ++i; return true; }
            if (s[i] != ',') return false;
            ++i;
        }
    }
    if (s.compare(i, 4, "true") == 0) { i += 4; return true; }
    if (s.compare(i, 5, "false") == 0) { i += 5; return true; }
    if (s.compare(i, 4, "null") == 0) { i += 4; return true; }
    size_t start = i;
    if (s[i] == '-') ++i;
    while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.' ||
                            s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-'))
        ++i;
    return i > start;
}

BarConfig loadConfig() {
    BarConfig cfg;
    std::ifstream in(configPath());
    if (!in)
        return cfg;
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string s = ss.str();

    size_t i = 0;
    skipWs(s, i);
    if (i >= s.size() || s[i] != '{')
        return cfg;
    ++i;
    skipWs(s, i);
    if (i < s.size() && s[i] == '}')
        return cfg;

    BarConfig parsed = cfg;
    while (true) {
        std::string key;
        skipWs(s, i);
        if (!parseJsonString(s, i, key))
            return cfg;
        skipWs(s, i);
        if (i >= s.size() || s[i] != ':')
            return cfg;
        ++i;
        skipWs(s, i);
        if (i >= s.size())
            return cfg;

        if (key == "height" && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '-')) {
            char *end = nullptr;
            long v = std::strtol(s.c_str() + i, &end, 10);
            if (end != s.c_str() + i && *end != '.' && *end != 'e' && *end != 'E') {
                if (v >= 48 && v <= 88)
                    parsed.height = static_cast<int>(v);
                i = static_cast<size_t>(end - s.c_str());
            } else if (!skipJsonValue(s, i)) {
                return cfg;
            }
        } else if (key == "floating" && s.compare(i, 4, "true") == 0) {
            parsed.floating = true;
            i += 4;
        } else if (key == "floating" && s.compare(i, 5, "false") == 0) {
            parsed.floating = false;
            i += 5;
        } else if (key == "spacing" && s[i] == '"') {
            std::string val;
            if (!parseJsonString(s, i, val))
                return cfg;
            if (val == "even" || val == "fixed" || val == "compact")
                parsed.spacing = val;
        } else if (key == "widgets" && s[i] == '[') {
            ++i;
            skipWs(s, i);
            std::vector<std::string> ws;
            if (i < s.size() && s[i] == ']') {
                ++i;
            } else {
                while (true) {
                    skipWs(s, i);
                    if (i < s.size() && s[i] == '"') {
                        std::string item;
                        if (!parseJsonString(s, i, item))
                            return cfg;
                        if (isValidPlugin(item))
                            ws.push_back(item);
                    } else if (!skipJsonValue(s, i)) {
                        return cfg;
                    }
                    skipWs(s, i);
                    if (i >= s.size()) return cfg;
                    if (s[i] == ']') { ++i; break; }
                    if (s[i] != ',') return cfg;
                    ++i;
                }
            }
            if (!ws.empty())
                parsed.widgets = std::move(ws);
        } else {
            if (!skipJsonValue(s, i))
                return cfg;
        }

        skipWs(s, i);
        if (i >= s.size()) return cfg;
        if (s[i] == '}') { ++i; break; }
        if (s[i] != ',') return cfg;
        ++i;
    }
    return parsed;
}

std::string jsonEscape(const std::string &s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(static_cast<char>(c)); break;
        }
    }
    out.push_back('"');
    return out;
}

std::string serializeConfig(const BarConfig &cfg) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"height\": " << cfg.height << ",\n";
    out << "  \"floating\": " << (cfg.floating ? "true" : "false") << ",\n";
    out << "  \"spacing\": " << jsonEscape(cfg.spacing) << ",\n";
    out << "  \"widgets\": [\n";
    for (size_t i = 0; i < cfg.widgets.size(); ++i) {
        out << "    " << jsonEscape(cfg.widgets[i]);
        if (i + 1 < cfg.widgets.size())
            out << ",";
        out << "\n";
    }
    out << "  ]\n";
    out << "}\n";
    return out.str();
}

void saveConfig(const BarConfig &cfg) {
    fs::path p = configPath();
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::trunc);
    if (out)
        out << serializeConfig(cfg);
}

std::string buildPlasmaScript(const BarConfig &cfg) {
    std::ostringstream widgetsJson;
    widgetsJson << "[";
    for (size_t i = 0; i < cfg.widgets.size(); ++i) {
        if (i > 0) widgetsJson << ", ";
        widgetsJson << jsonEscape(cfg.widgets[i]);
    }
    widgetsJson << "]";

    std::ostringstream js;
    js << "\nvar allPanels = panels();\n"
       << "var target = null;\n"
       << "for (var i = 0; i < allPanels.length; i++) {\n"
       << "    if (allPanels[i].screen === 1) {\n"
       << "        target = allPanels[i];\n"
       << "        break;\n"
       << "    }\n"
       << "}\n"
       << "if (!target) {\n"
       << "    for (var i = 0; i < allPanels.length; i++) {\n"
       << "        if (allPanels[i].id === 43) {\n"
       << "            target = allPanels[i];\n"
       << "            break;\n"
       << "        }\n"
       << "    }\n"
       << "}\n"
       << "if (!target) {\n"
       << "    throw new Error(\"Bottom panel not found\");\n"
       << "}\n"
       << "target.height = " << cfg.height << ";\n"
       << "target.floating = " << (cfg.floating ? "true" : "false") << ";\n"
       << "var existing = target.widgets();\n"
       << "for (var i = 0; i < existing.length; i++) {\n"
       << "    existing[i].remove();\n"
       << "}\n"
       << "var desired = " << widgetsJson.str() << ";\n"
       << "var spacingMode = " << jsonEscape(cfg.spacing) << ";\n"
       << "for (var i = 0; i < desired.length; i++) {\n"
       << "    var w = target.addWidget(desired[i]);\n"
       << "    if (spacingMode !== \"compact\" && i < desired.length - 1) {\n"
       << "        var sp = target.addWidget(\"org.kde.plasma.panelspacer\");\n"
       << "        if (spacingMode === \"fixed\") {\n"
       << "            sp.currentConfigGroup = [\"General\"];\n"
       << "            sp.writeConfig(\"expanding\", false);\n"
       << "            sp.writeConfig(\"length\", 24);\n"
       << "        }\n"
       << "    }\n"
       << "}\n"
       << "\"ok:\" + target.id + \":\" + desired.length;\n";
    return js.str();
}

int applyConfig(const BarConfig &cfg) {
    saveConfig(cfg);
    ensureSessionEnv();
    const std::string js = buildPlasmaScript(cfg);

    sd_bus *bus = nullptr;
    int rc = sd_bus_open_user(&bus);
    if (rc < 0 || !bus) {
        std::fprintf(stderr, "Failed opening session D-Bus: %s\n", std::strerror(-rc));
        return 1;
    }

    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    rc = sd_bus_call_method(
        bus,
        "org.kde.plasmashell",
        "/PlasmaShell",
        "org.kde.PlasmaShell",
        "evaluateScript",
        &err,
        &reply,
        "s",
        js.c_str());

    if (rc < 0) {
        std::fprintf(stderr, "%s\n", err.message ? err.message : std::strerror(-rc));
        sd_bus_error_free(&err);
        if (reply) sd_bus_message_unref(reply);
        sd_bus_unref(bus);
        return 1;
    }

    const char *outStr = nullptr;
    if (reply && sd_bus_message_read_basic(reply, 's', &outStr) >= 0 && outStr && *outStr) {
        std::printf("%s\n", outStr);
    }

    sd_bus_error_free(&err);
    if (reply) sd_bus_message_unref(reply);
    sd_bus_unref(bus);
    return 0;
}

}  // namespace

int main(int argc, char *argv[]) {
    std::string cmd = (argc >= 2) ? argv[1] : "apply";
    if (argc > 2) {
        std::fprintf(stderr, "Usage: duo-bottom-bar [apply|dump|reset]\n");
        return 2;
    }
    if (cmd == "dump") {
        std::printf("%s", serializeConfig(loadConfig()).c_str());
        return 0;
    }
    if (cmd == "reset")
        return applyConfig(BarConfig{});
    if (cmd == "apply")
        return applyConfig(loadConfig());

    std::fprintf(stderr, "Usage: duo-bottom-bar [apply|dump|reset]\n");
    return 2;
}
