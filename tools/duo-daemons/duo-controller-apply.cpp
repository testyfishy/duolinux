// Apply Duo controller bindings to InputPlumber YAML profiles.

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <errno.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
#include <yaml-cpp/yaml.h>

namespace fs = std::filesystem;

namespace {

const fs::path kConfigPath("/etc/duo/controller.json");
const fs::path kGamepadPath("/etc/inputplumber/profiles/gamepad.yaml");
const fs::path kMousePaths[] = {
    fs::path("/etc/inputplumber/profiles/mouse-left.yaml"),
    fs::path("/etc/inputplumber/profiles/mouse-right.yaml"),
};

struct ButtonDef {
    std::string id;
    std::string name;
    bool isTrigger = false;
    double triggerDeadzone = 0.3;
};

const std::vector<ButtonDef> kButtons = {
    {"dpad_up", "DPadUp", false, 0.0},
    {"dpad_down", "DPadDown", false, 0.0},
    {"dpad_left", "DPadLeft", false, 0.0},
    {"dpad_right", "DPadRight", false, 0.0},
    {"a", "East", false, 0.0},
    {"b", "South", false, 0.0},
    {"x", "North", false, 0.0},
    {"y", "West", false, 0.0},
    {"l1", "LeftBumper", false, 0.0},
    {"r1", "RightBumper", false, 0.0},
    {"l2", "LeftTrigger", true, 0.3},
    {"r2", "RightTrigger", true, 0.3},
    {"l3", "LeftStick", false, 0.0},
    {"r3", "RightStick", false, 0.0},
    {"select", "Select", false, 0.0},
    {"start", "Start", false, 0.0},
};

const ButtonDef *findButton(const std::string &id) {
    for (const auto &b : kButtons) {
        if (b.id == id)
            return &b;
    }
    return nullptr;
}

std::set<std::string> managedButtons() {
    std::set<std::string> s;
    for (const auto &b : kButtons) {
        if (!b.isTrigger)
            s.insert(b.name);
    }
    return s;
}

std::set<std::string> managedTriggers() {
    std::set<std::string> s;
    for (const auto &b : kButtons) {
        if (b.isTrigger)
            s.insert(b.name);
    }
    return s;
}

YAML::Node makeSourceEvent(const ButtonDef &b) {
    YAML::Node gp;
    if (b.isTrigger) {
        YAML::Node tr;
        tr["name"] = b.name;
        tr["deadzone"] = b.triggerDeadzone;
        gp["trigger"] = tr;
    } else {
        gp["button"] = b.name;
    }
    YAML::Node se;
    se["gamepad"] = gp;
    return se;
}

YAML::Node makePassthroughTarget(const ButtonDef &b) {
    YAML::Node gp;
    if (b.isTrigger) {
        YAML::Node tr;
        tr["name"] = b.name;
        gp["trigger"] = tr;
    } else {
        gp["button"] = b.name;
    }
    YAML::Node te;
    te["gamepad"] = gp;
    return te;
}

YAML::Node makeActionTarget(const std::string &action) {
    YAML::Node te;
    if (action == "esc") te["keyboard"] = "KeyEsc";
    else if (action == "enter") te["keyboard"] = "KeyEnter";
    else if (action == "space") te["keyboard"] = "KeySpace";
    else if (action == "tab") te["keyboard"] = "KeyTab";
    else if (action == "menu") te["keyboard"] = "KeyCompose";
    else if (action == "up") te["keyboard"] = "KeyUp";
    else if (action == "down") te["keyboard"] = "KeyDown";
    else if (action == "left") te["keyboard"] = "KeyLeft";
    else if (action == "right") te["keyboard"] = "KeyRight";
    else if (action == "window_next") te["keyboard"] = "KeyF13";
    else if (action == "window_prev") te["keyboard"] = "KeyF14";
    else if (action == "window_close") te["keyboard"] = "KeyF15";
    else if (action == "click") te["mouse"]["button"] = "Left";
    else if (action == "right_click") te["mouse"]["button"] = "Right";
    else if (action == "scroll_up") te["mouse"]["button"] = "WheelUp";
    else if (action == "scroll_down") te["mouse"]["button"] = "WheelDown";
    return te;  // null/IsNull() if "none" or unrecognized
}

void skipWs(const std::string &s, size_t &i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
}

bool parseJsonString(const std::string &s, size_t &i, std::string &out) {
    if (i >= s.size() || s[i] != '"')
        return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i++]);
        if (c == '"') return true;
        if (c < 0x20) return false;
        if (c != '\\') {
            out.push_back(static_cast<char>(c));
            continue;
        }
        if (i >= s.size()) return false;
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
                if (cp <= 0x7Fu) {
                    out.push_back(static_cast<char>(cp));
                } else if (cp <= 0x7FFu) {
                    out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
                    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                } else {
                    out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
                    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                }
                break;
            }
            default:
                return false;
        }
    }
    return false;
}

std::map<std::string, std::string> loadBindings() {
    std::map<std::string, std::string> bindings;
    std::ifstream in(kConfigPath);
    if (!in)
        return bindings;
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string s = ss.str();
    size_t i = 0;
    skipWs(s, i);
    if (i >= s.size() || s[i] != '{')
        return bindings;
    ++i;
    skipWs(s, i);
    if (i < s.size() && s[i] == '}')
        return bindings;
    while (i < s.size()) {
        std::string k, v;
        skipWs(s, i);
        if (!parseJsonString(s, i, k)) break;
        skipWs(s, i);
        if (i >= s.size() || s[i] != ':') break;
        ++i;
        skipWs(s, i);
        if (!parseJsonString(s, i, v)) break;
        bindings[k] = v;
        skipWs(s, i);
        if (i >= s.size() || s[i] == '}') break;
        if (s[i] != ',') break;
        ++i;
    }
    return bindings;
}

bool isManaged(const YAML::Node &entry,
               const std::set<std::string> &mBtns,
               const std::set<std::string> &mTrigs) {
    if (!entry.IsMap())
        return false;
    if (entry["name"] && entry["name"].IsScalar()) {
        const std::string name = entry["name"].as<std::string>("");
        if (name.rfind("Right stick scroll", 0) == 0 ||
            name.rfind("Duo right stick", 0) == 0) {
            return true;
        }
    }
    const YAML::Node se = entry["source_event"];
    if (!se || !se.IsMap())
        return false;
    const YAML::Node gp = se["gamepad"];
    if (!gp || !gp.IsMap())
        return false;
    if (gp["button"] && gp["button"].IsScalar()) {
        if (mBtns.count(gp["button"].as<std::string>("")))
            return true;
    }
    if (gp["trigger"] && gp["trigger"].IsMap() && gp["trigger"]["name"] && gp["trigger"]["name"].IsScalar()) {
        if (mTrigs.count(gp["trigger"]["name"].as<std::string>("")))
            return true;
    }
    return false;
}

bool usesWheel(const YAML::Node &entry) {
    if (!entry.IsMap())
        return false;
    const YAML::Node tes = entry["target_events"];
    if (!tes || !tes.IsSequence())
        return false;
    for (const auto &target : tes) {
        if (!target.IsMap())
            continue;
        const YAML::Node mouse = target["mouse"];
        if (mouse && mouse.IsMap() && mouse["button"] && mouse["button"].IsScalar()) {
            const std::string btn = mouse["button"].as<std::string>("");
            if (btn.rfind("Wheel", 0) == 0)
                return true;
        }
    }
    return false;
}

size_t rewriteProfile(const fs::path &path,
                      const std::map<std::string, std::string> &bindings,
                      bool withPassthrough,
                      const std::set<std::string> &mBtns,
                      const std::set<std::string> &mTrigs) {
    YAML::Node doc = YAML::LoadFile(path.string());
    YAML::Node newMapping(YAML::NodeType::Sequence);

    const YAML::Node oldMapping = doc["mapping"];
    if (oldMapping && oldMapping.IsSequence()) {
        for (const auto &m : oldMapping) {
            if (!isManaged(m, mBtns, mTrigs) && !usesWheel(m))
                newMapping.push_back(m);
        }
    }

    for (const auto &[buttonId, action] : bindings) {
        const ButtonDef *b = findButton(buttonId);
        if (!b)
            continue;
        const YAML::Node se = makeSourceEvent(*b);
        const YAML::Node target = makeActionTarget(action);

        if (action.rfind("window_", 0) == 0) {
            if (withPassthrough) {
                YAML::Node entry;
                entry["name"] = "Duo " + buttonId;
                entry["source_event"] = se;
                YAML::Node tes(YAML::NodeType::Sequence);
                tes.push_back(makePassthroughTarget(*b));
                entry["target_events"] = tes;
                newMapping.push_back(entry);
            } else if (!target.IsNull()) {
                YAML::Node entry;
                entry["name"] = "Duo " + buttonId;
                entry["source_event"] = se;
                YAML::Node tes(YAML::NodeType::Sequence);
                tes.push_back(target);
                entry["target_events"] = tes;
                newMapping.push_back(entry);
            }
            continue;
        }

        if (target.IsNull() && b->isTrigger && !withPassthrough)
            continue;

        YAML::Node targets(YAML::NodeType::Sequence);
        if (withPassthrough)
            targets.push_back(makePassthroughTarget(*b));
        if (!target.IsNull())
            targets.push_back(target);
        if (targets.size() == 0)
            continue;

        YAML::Node entry;
        entry["name"] = "Duo " + buttonId;
        entry["source_event"] = se;
        entry["target_events"] = targets;
        newMapping.push_back(entry);
    }

    // Right stick scrolling belongs in mouse profiles only (never in gamepad.yaml).
    if (!withPassthrough) {
        YAML::Node scrollEntry;
        scrollEntry["name"] = "Duo right stick scroll";
        scrollEntry["source_event"]["gamepad"]["axis"]["name"] = "RightStick";
        YAML::Node wheelTarget;
        wheelTarget["mouse"]["wheel"]["direction"] = "vertical";
        wheelTarget["mouse"]["wheel"]["speed"] = 1200.0;
        wheelTarget["mouse"]["wheel"]["deadzone"] = 0.15;
        YAML::Node scrollTargets(YAML::NodeType::Sequence);
        scrollTargets.push_back(wheelTarget);
        scrollEntry["target_events"] = scrollTargets;
        newMapping.push_back(scrollEntry);
    }

    doc["mapping"] = newMapping;
    const size_t cnt = newMapping.size();

    YAML::Emitter out;
    out << doc;
    if (!out.good()) {
        std::fprintf(stderr, "YAML emit failed for %s\n", path.c_str());
        std::exit(1);
    }
    std::ofstream ofs(path, std::ios::trunc);
    if (!ofs) {
        std::fprintf(stderr, "Failed writing %s\n", path.c_str());
        std::exit(1);
    }
    ofs << out.c_str() << "\n";
    return cnt;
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

}  // namespace

int main() {
    const auto bindings = loadBindings();
    const auto mBtns = managedButtons();
    const auto mTrigs = managedTriggers();

    size_t total = 0;
    try {
        total += rewriteProfile(kGamepadPath, bindings, true, mBtns, mTrigs);
        for (const auto &path : kMousePaths) {
            std::error_code ec;
            if (fs::exists(path, ec))
                total += rewriteProfile(path, bindings, false, mBtns, mTrigs);
        }
    } catch (const std::exception &exc) {
        std::fprintf(stderr, "duo-controller-apply failed: %s\n", exc.what());
        return 1;
    }

    std::printf("rewrote %zu mappings across the profiles\n", total);
    std::fflush(stdout);

    runExec({"systemctl", "restart", "inputplumber"});
    ::sleep(3);
    runExec({"/usr/local/bin/duo-mouse-apply"});
    std::printf("mouse mode re-applied\n");
    std::fflush(stdout);
    return 0;
}
