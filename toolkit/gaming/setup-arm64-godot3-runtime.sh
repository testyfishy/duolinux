#!/usr/bin/env bash
# toolkit/gaming/setup-arm64-godot3-runtime.sh
# Reproducible installer/builder for DuoSteam's Native ARM64 Godot 3.x Runtime
# on Retroid Pocket Duo Lite (Debian 13 Trixie aarch64, SM6125 Cortex-A73/A53 + Adreno 610).
#
# Builds & installs:
#   - /opt/duosteam/arm64-godot3/godot3-runne
#       Godot Engine 3.x (3.7.dev release export template, aarch64, GLES3 + GLES2,
#       PulseAudio + ALSA, udev gamepad, -O3 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53)
#       + Built-in generalizable offline GodotSteam 3.x Engine singleton ("Steam")
#         with local achievement/stat persistence and DUOSTEAM_STEAMID64/ACCOUNT_NAME/OWNED_DLCS env support
#       + DUOSTEAM_WM_CLASS override in platform/x11/os_x11.cpp (KWin DSI-1 borderless matching)
#       + DUOSTEAM_GODOT_FEATURES override in core/os/os.cpp (e.g. "steam" custom feature tag)
#   - /opt/duosteam/arm64-godot3/gamecontrollerdb.txt
#       Retroid Pocket Duo Lite built-in gamepad SDL2 mapping
#   - /opt/duosteam/arm64-godot3/runtime-info.json
#
# Usage:
#   On-device (native aarch64 Debian 13 Trixie, as root):
#     sudo bash toolkit/gaming/setup-arm64-godot3-runtime.sh
#   Host cross-compile via Docker (duofin-cross-trixie:latest) + deploy to device:
#     bash toolkit/gaming/setup-arm64-godot3-runtime.sh --cross [--deploy root@10.55.0.1]
set -euo pipefail

OUT_DIR="${OUT_DIR:-/opt/duosteam/arm64-godot3}"
BUILD_DIR="${BUILD_DIR:-/tmp/duosteam-arm64-godot3-build}"
GODOT_REPO="${GODOT_REPO:-https://github.com/godotengine/godot.git}"
GODOT_REF="${GODOT_REF:-3.x}"
CROSS_DOCKER_IMAGE="${CROSS_DOCKER_IMAGE:-duofin-cross-trixie:latest}"
SSH_KEY="${SSH_KEY:-/root/.ssh/duo_ssh_key}"
CROSS_MODE=0
DEPLOY_HOST=""
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"

while [ $# -gt 0 ]; do
    case "$1" in
        --cross)       CROSS_MODE=1; shift ;;
        --deploy)      DEPLOY_HOST="${2:-}"; shift 2 ;;
        --out-dir)     OUT_DIR="${2:-}"; shift 2 ;;
        --build-dir)   BUILD_DIR="${2:-}"; shift 2 ;;
        --ref)         GODOT_REF="${2:-}"; shift 2 ;;
        --jobs)        JOBS="${2:-}"; shift 2 ;;
        -h|--help)
            sed -n '2,25p' "$0"
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option: $1" >&2
            exit 2
            ;;
    esac
done

if [ "$CROSS_MODE" = "0" ] && [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: Native build mode must run as root (installs apt deps and writes ${OUT_DIR})." >&2
    exit 1
fi

apply_duosteam_patches() {
    local src_dir="$1"
    echo "[2/5] Applying DuoSteam WM_CLASS, feature-tag, and GodotSteam 3.x stub patches..."

    python3 - "$src_dir/platform/x11/os_x11.cpp" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
txt = p.read_text(encoding="utf-8")
if "DUOSTEAM_WM_CLASS" not in txt:
    target = "\t\tclassHint->res_class = class_str.ptrw();\n\t\tclassHint->res_name = name_str.ptrw();"
    repl = (
        '\t\tconst char *duosteam_wm = getenv("DUOSTEAM_WM_CLASS");\n'
        '\t\tif (duosteam_wm && duosteam_wm[0]) {\n'
        '\t\t\tclass_str = duosteam_wm;\n'
        '\t\t\tname_str = duosteam_wm;\n'
        '\t\t}\n'
        + target
    )
    assert target in txt, "WM_CLASS target not found in platform/x11/os_x11.cpp"
    p.write_text(txt.replace(target, repl, 1), encoding="utf-8")
PY

    python3 - "$src_dir/core/os/os.cpp" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
txt = p.read_text(encoding="utf-8")
if "DUOSTEAM_GODOT_FEATURES" not in txt:
    target = "\tif (_check_internal_feature_support(p_feature)) {"
    repl = (
        '\tconst char *extra_feats = getenv("DUOSTEAM_GODOT_FEATURES");\n'
        '\tif (extra_feats && extra_feats[0]) {\n'
        '\t\tVector<String> fparts = String::utf8(extra_feats).split(",", false);\n'
        '\t\tfor (int i = 0; i < fparts.size(); i++) {\n'
        '\t\t\tif (fparts[i].strip_edges() == p_feature) {\n'
        '\t\t\t\treturn true;\n'
        '\t\t\t}\n'
        '\t\t}\n'
        '\t}\n'
        + target
    )
    assert target in txt, "has_feature target not found in core/os/os.cpp"
    p.write_text(txt.replace(target, repl, 1), encoding="utf-8")
PY

    mkdir -p "$src_dir/modules/godotsteam"

    cat > "$src_dir/modules/godotsteam/config.py" <<'EOF'
def can_build(env, platform):
    return True


def configure(env):
    pass
EOF

    cat > "$src_dir/modules/godotsteam/SCsub" <<'EOF'
#!/usr/bin/env python

Import("env")
Import("env_modules")

env_godotsteam = env_modules.Clone()
env_godotsteam.add_source_files(env.modules_sources, "*.cpp")
EOF

    cat > "$src_dir/modules/godotsteam/register_types.h" <<'EOF'
#ifndef GODOTSTEAM_REGISTER_TYPES_H
#define GODOTSTEAM_REGISTER_TYPES_H

void register_godotsteam_types();
void unregister_godotsteam_types();

#endif // GODOTSTEAM_REGISTER_TYPES_H
EOF

    cat > "$src_dir/modules/godotsteam/godotsteam.h" <<'EOF'
#ifndef DUOSTEAM_GODOTSTEAM_H
#define DUOSTEAM_GODOTSTEAM_H

#include "core/dictionary.h"
#include "core/hash_map.h"
#include "core/object.h"
#include "core/ustring.h"
#include "core/variant.h"

class Steam : public Object {
	GDCLASS(Steam, Object);

	static Steam *singleton;

	uint64_t steam_id = 76561198000000001ULL;
	uint32_t app_id = 0;
	String persona_name = "DuoPlayer";
	String language = "english";
	bool initialized = false;
	bool steam_deck = false;
	HashMap<String, bool> achievements;
	HashMap<String, int> int_stats;
	HashMap<String, float> float_stats;
	HashMap<uint32_t, bool> owned_dlcs;
	HashMap<String, String> rich_presence;

	void _load_env_defaults();
	void _load_local_stats();
	void _save_local_stats();

protected:
	static void _bind_methods();

public:
	static Steam *get_singleton();

	Steam();
	~Steam();

	String get_godotsteam_version() const;
	bool restartAppIfNecessary(uint32_t p_app_id);
	Dictionary steamInit(bool p_retrieve_stats = true);
	Dictionary steamInitEx(bool p_retrieve_stats = true);
	void steamShutdown();
	void run_callbacks();

	bool isSteamRunning() const;
	bool isSubscribed() const;
	bool isSubscribedApp(uint32_t p_app_id) const;
	bool isDLCInstalled(uint32_t p_dlc_id) const;
	bool loggedOn() const;
	bool isSteamRunningOnSteamDeck() const;
	bool isOverlayEnabled() const;
	bool isCloudEnabledForApp() const;
	bool isCloudEnabledForAccount() const;

	uint64_t getSteamID() const;
	uint32_t getAppID() const;
	int getAppBuildId() const;
	String getPersonaName() const;
	String getFriendPersonaName(uint64_t p_steam_id) const;
	String getCurrentGameLanguage() const;
	String getAvailableGameLanguages() const;

	Dictionary getAchievement(const String &p_name) const;
	bool setAchievement(const String &p_name);
	bool clearAchievement(const String &p_name);
	uint32_t getNumAchievements() const;
	String getAchievementName(uint32_t p_index) const;
	bool requestCurrentStats();
	bool storeStats();
	bool resetAllStats(bool p_achievements_too = true);

	int getStatInt(const String &p_name) const;
	bool setStatInt(const String &p_name, int p_value);
	float getStatFloat(const String &p_name) const;
	bool setStatFloat(const String &p_name, float p_value);

	Array getSubscribedItems() const;
	uint32_t getNumSubscribedItems() const;
	Dictionary getItemInstallInfo(uint64_t p_file_id) const;
	uint32_t getItemState(uint64_t p_file_id) const;

	void activateGameOverlay(const String &p_type);
	void activateGameOverlayToStore(uint32_t p_app_id, int p_flag = 0);
	void activateGameOverlayToWebPage(const String &p_url, int p_mode = 0);
	bool showGamepadTextInput(int p_input_mode, int p_line_input_mode, const String &p_description, uint32_t p_max_text, const String &p_existing_text);
	Dictionary getEnteredGamepadTextInput() const;

	bool setRichPresence(const String &p_key, const String &p_value);
	void clearRichPresence();
};

#endif // DUOSTEAM_GODOTSTEAM_H
EOF

    cat > "$src_dir/modules/godotsteam/godotsteam.cpp" <<'EOF'
#include "godotsteam.h"

#include "core/io/json.h"
#include "core/os/file_access.h"
#include "core/os/os.h"
#include "core/project_settings.h"

#include <cstdlib>

Steam *Steam::singleton = nullptr;

Steam *Steam::get_singleton() {
	return singleton;
}

Steam::Steam() {
	singleton = this;
	_load_env_defaults();
	_load_local_stats();
}

Steam::~Steam() {
	if (singleton == this) {
		singleton = nullptr;
	}
}

void Steam::_load_env_defaults() {
	const char *env_id = getenv("DUOSTEAM_STEAMID64");
	if (env_id && env_id[0]) {
		uint64_t parsed = strtoull(env_id, nullptr, 10);
		if (parsed > 0) {
			steam_id = parsed;
		}
	}
	const char *env_app = getenv("DUOSTEAM_APPID");
	if (!env_app || !env_app[0]) {
		env_app = getenv("SteamAppId");
	}
	if (env_app && env_app[0]) {
		app_id = static_cast<uint32_t>(strtoul(env_app, nullptr, 10));
	}
	const char *env_name = getenv("DUOSTEAM_ACCOUNT_NAME");
	if (env_name && env_name[0]) {
		persona_name = String::utf8(env_name);
	}
	const char *env_lang = getenv("DUOSTEAM_STEAM_LANG");
	if (env_lang && env_lang[0]) {
		language = String::utf8(env_lang).to_lower();
	}
	const char *env_deck = getenv("DUOSTEAM_STEAMDECK");
	if (env_deck && env_deck[0] == '1') {
		steam_deck = true;
	}
	const char *env_dlcs = getenv("DUOSTEAM_OWNED_DLCS");
	if (env_dlcs && env_dlcs[0]) {
		Vector<String> parts = String::utf8(env_dlcs).split(",", false);
		for (int i = 0; i < parts.size(); i++) {
			uint32_t dlc = static_cast<uint32_t>(parts[i].strip_edges().to_int64());
			if (dlc > 0) {
				owned_dlcs[dlc] = true;
			}
		}
	}
}

void Steam::_load_local_stats() {
	FileAccessRef f = FileAccess::open("user://duosteam_steam_stats.json", FileAccess::READ);
	if (!f) {
		return;
	}
	String txt = f->get_as_utf8_string();
	Variant parsed;
	String err_str;
	int err_line = 0;
	if (JSON::parse(txt, parsed, err_str, err_line) != OK || parsed.get_type() != Variant::DICTIONARY) {
		return;
	}
	Dictionary root = parsed;
	if (root.has("achievements") && root["achievements"].get_type() == Variant::DICTIONARY) {
		Dictionary a = root["achievements"];
		Array keys = a.keys();
		for (int i = 0; i < keys.size(); i++) {
			achievements[String(keys[i])] = bool(a[keys[i]]);
		}
	}
	if (root.has("int_stats") && root["int_stats"].get_type() == Variant::DICTIONARY) {
		Dictionary s = root["int_stats"];
		Array keys = s.keys();
		for (int i = 0; i < keys.size(); i++) {
			int_stats[String(keys[i])] = int(s[keys[i]]);
		}
	}
	if (root.has("float_stats") && root["float_stats"].get_type() == Variant::DICTIONARY) {
		Dictionary s = root["float_stats"];
		Array keys = s.keys();
		for (int i = 0; i < keys.size(); i++) {
			float_stats[String(keys[i])] = float(s[keys[i]]);
		}
	}
}

void Steam::_save_local_stats() {
	Dictionary root;
	Dictionary a;
	const String *ak = nullptr;
	while ((ak = achievements.next(ak))) {
		a[*ak] = achievements[*ak];
	}
	Dictionary is;
	const String *ik = nullptr;
	while ((ik = int_stats.next(ik))) {
		is[*ik] = int_stats[*ik];
	}
	Dictionary fs;
	const String *fk = nullptr;
	while ((fk = float_stats.next(fk))) {
		fs[*fk] = float_stats[*fk];
	}
	root["achievements"] = a;
	root["int_stats"] = is;
	root["float_stats"] = fs;
	FileAccessRef f = FileAccess::open("user://duosteam_steam_stats.json", FileAccess::WRITE);
	if (f) {
		f->store_string(JSON::print(root, "  "));
	}
}

String Steam::get_godotsteam_version() const {
	return "3.29-duosteam";
}

bool Steam::restartAppIfNecessary(uint32_t p_app_id) {
	if (p_app_id > 0 && app_id == 0) {
		app_id = p_app_id;
	}
	return false;
}

Dictionary Steam::steamInit(bool p_retrieve_stats) {
	initialized = true;
	_load_local_stats();
	if (p_retrieve_stats) {
		emit_signal("current_stats_received", app_id, 1, steam_id);
	}
	Dictionary d;
	d["status"] = 1;
	d["verbal"] = "Steamworks active (DuoSteam offline).";
	return d;
}

Dictionary Steam::steamInitEx(bool p_retrieve_stats) {
	initialized = true;
	_load_local_stats();
	if (p_retrieve_stats) {
		emit_signal("current_stats_received", app_id, 1, steam_id);
	}
	Dictionary d;
	d["status"] = 0;
	d["verbal"] = "";
	return d;
}

void Steam::steamShutdown() {
	initialized = false;
}

void Steam::run_callbacks() {
}

bool Steam::isSteamRunning() const {
	return true;
}

bool Steam::isSubscribed() const {
	return true;
}

bool Steam::isSubscribedApp(uint32_t p_app_id) const {
	if (p_app_id == 0 || p_app_id == app_id) {
		return true;
	}
	return owned_dlcs.has(p_app_id) && owned_dlcs[p_app_id];
}

bool Steam::isDLCInstalled(uint32_t p_dlc_id) const {
	return owned_dlcs.has(p_dlc_id) && owned_dlcs[p_dlc_id];
}

bool Steam::loggedOn() const {
	return true;
}

bool Steam::isSteamRunningOnSteamDeck() const {
	return steam_deck;
}

bool Steam::isOverlayEnabled() const {
	return false;
}

bool Steam::isCloudEnabledForApp() const {
	return false;
}

bool Steam::isCloudEnabledForAccount() const {
	return false;
}

uint64_t Steam::getSteamID() const {
	return steam_id;
}

uint32_t Steam::getAppID() const {
	return app_id;
}

int Steam::getAppBuildId() const {
	return 0;
}

String Steam::getPersonaName() const {
	return persona_name;
}

String Steam::getFriendPersonaName(uint64_t p_steam_id) const {
	if (p_steam_id == steam_id) {
		return persona_name;
	}
	return "Friend";
}

String Steam::getCurrentGameLanguage() const {
	return language;
}

String Steam::getAvailableGameLanguages() const {
	return language;
}

Dictionary Steam::getAchievement(const String &p_name) const {
	Dictionary d;
	d["ret"] = true;
	d["achieved"] = achievements.has(p_name) ? achievements[p_name] : false;
	return d;
}

bool Steam::setAchievement(const String &p_name) {
	achievements[p_name] = true;
	return true;
}

bool Steam::clearAchievement(const String &p_name) {
	achievements.erase(p_name);
	return true;
}

uint32_t Steam::getNumAchievements() const {
	return static_cast<uint32_t>(achievements.size());
}

String Steam::getAchievementName(uint32_t p_index) const {
	const String *k = nullptr;
	uint32_t idx = 0;
	while ((k = achievements.next(k))) {
		if (idx == p_index) {
			return *k;
		}
		idx++;
	}
	return String();
}

bool Steam::requestCurrentStats() {
	emit_signal("current_stats_received", app_id, 1, steam_id);
	return true;
}

bool Steam::storeStats() {
	_save_local_stats();
	emit_signal("user_stats_stored", app_id, 1);
	return true;
}

bool Steam::resetAllStats(bool p_achievements_too) {
	int_stats.clear();
	float_stats.clear();
	if (p_achievements_too) {
		achievements.clear();
	}
	_save_local_stats();
	return true;
}

int Steam::getStatInt(const String &p_name) const {
	return int_stats.has(p_name) ? int_stats[p_name] : 0;
}

bool Steam::setStatInt(const String &p_name, int p_value) {
	int_stats[p_name] = p_value;
	return true;
}

float Steam::getStatFloat(const String &p_name) const {
	return float_stats.has(p_name) ? float_stats[p_name] : 0.0f;
}

bool Steam::setStatFloat(const String &p_name, float p_value) {
	float_stats[p_name] = p_value;
	return true;
}

Array Steam::getSubscribedItems() const {
	return Array();
}

uint32_t Steam::getNumSubscribedItems() const {
	return 0;
}

Dictionary Steam::getItemInstallInfo(uint64_t p_file_id) const {
	Dictionary d;
	d["ret"] = false;
	d["size"] = 0;
	d["folder"] = "";
	d["timestamp"] = 0;
	return d;
}

uint32_t Steam::getItemState(uint64_t p_file_id) const {
	return 0;
}

void Steam::activateGameOverlay(const String &p_type) {
}

void Steam::activateGameOverlayToStore(uint32_t p_app_id, int p_flag) {
}

void Steam::activateGameOverlayToWebPage(const String &p_url, int p_mode) {
}

bool Steam::showGamepadTextInput(int p_input_mode, int p_line_input_mode, const String &p_description, uint32_t p_max_text, const String &p_existing_text) {
	return false;
}

Dictionary Steam::getEnteredGamepadTextInput() const {
	Dictionary d;
	d["length"] = 0;
	d["text"] = "";
	return d;
}

bool Steam::setRichPresence(const String &p_key, const String &p_value) {
	rich_presence[p_key] = p_value;
	return true;
}

void Steam::clearRichPresence() {
	rich_presence.clear();
}

void Steam::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_godotsteam_version"), &Steam::get_godotsteam_version);
	ClassDB::bind_method(D_METHOD("restartAppIfNecessary", "app_id"), &Steam::restartAppIfNecessary);
	ClassDB::bind_method(D_METHOD("steamInit", "retrieve_stats"), &Steam::steamInit, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("steamInitEx", "retrieve_stats"), &Steam::steamInitEx, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("steamShutdown"), &Steam::steamShutdown);
	ClassDB::bind_method(D_METHOD("run_callbacks"), &Steam::run_callbacks);

	ClassDB::bind_method(D_METHOD("isSteamRunning"), &Steam::isSteamRunning);
	ClassDB::bind_method(D_METHOD("isSubscribed"), &Steam::isSubscribed);
	ClassDB::bind_method(D_METHOD("isSubscribedApp", "app_id"), &Steam::isSubscribedApp);
	ClassDB::bind_method(D_METHOD("isDLCInstalled", "dlc_id"), &Steam::isDLCInstalled);
	ClassDB::bind_method(D_METHOD("loggedOn"), &Steam::loggedOn);
	ClassDB::bind_method(D_METHOD("isSteamRunningOnSteamDeck"), &Steam::isSteamRunningOnSteamDeck);
	ClassDB::bind_method(D_METHOD("isOverlayEnabled"), &Steam::isOverlayEnabled);
	ClassDB::bind_method(D_METHOD("isCloudEnabledForApp"), &Steam::isCloudEnabledForApp);
	ClassDB::bind_method(D_METHOD("isCloudEnabledForAccount"), &Steam::isCloudEnabledForAccount);

	ClassDB::bind_method(D_METHOD("getSteamID"), &Steam::getSteamID);
	ClassDB::bind_method(D_METHOD("getAppID"), &Steam::getAppID);
	ClassDB::bind_method(D_METHOD("getAppBuildId"), &Steam::getAppBuildId);
	ClassDB::bind_method(D_METHOD("getPersonaName"), &Steam::getPersonaName);
	ClassDB::bind_method(D_METHOD("getFriendPersonaName", "steam_id"), &Steam::getFriendPersonaName);
	ClassDB::bind_method(D_METHOD("getCurrentGameLanguage"), &Steam::getCurrentGameLanguage);
	ClassDB::bind_method(D_METHOD("getAvailableGameLanguages"), &Steam::getAvailableGameLanguages);

	ClassDB::bind_method(D_METHOD("getAchievement", "name"), &Steam::getAchievement);
	ClassDB::bind_method(D_METHOD("setAchievement", "name"), &Steam::setAchievement);
	ClassDB::bind_method(D_METHOD("clearAchievement", "name"), &Steam::clearAchievement);
	ClassDB::bind_method(D_METHOD("getNumAchievements"), &Steam::getNumAchievements);
	ClassDB::bind_method(D_METHOD("getAchievementName", "index"), &Steam::getAchievementName);
	ClassDB::bind_method(D_METHOD("requestCurrentStats"), &Steam::requestCurrentStats);
	ClassDB::bind_method(D_METHOD("storeStats"), &Steam::storeStats);
	ClassDB::bind_method(D_METHOD("resetAllStats", "achievements_too"), &Steam::resetAllStats, DEFVAL(true));

	ClassDB::bind_method(D_METHOD("getStatInt", "name"), &Steam::getStatInt);
	ClassDB::bind_method(D_METHOD("setStatInt", "name", "value"), &Steam::setStatInt);
	ClassDB::bind_method(D_METHOD("getStatFloat", "name"), &Steam::getStatFloat);
	ClassDB::bind_method(D_METHOD("setStatFloat", "name", "value"), &Steam::setStatFloat);

	ClassDB::bind_method(D_METHOD("getSubscribedItems"), &Steam::getSubscribedItems);
	ClassDB::bind_method(D_METHOD("getNumSubscribedItems"), &Steam::getNumSubscribedItems);
	ClassDB::bind_method(D_METHOD("getItemInstallInfo", "file_id"), &Steam::getItemInstallInfo);
	ClassDB::bind_method(D_METHOD("getItemState", "file_id"), &Steam::getItemState);

	ClassDB::bind_method(D_METHOD("activateGameOverlay", "type"), &Steam::activateGameOverlay);
	ClassDB::bind_method(D_METHOD("activateGameOverlayToStore", "app_id", "flag"), &Steam::activateGameOverlayToStore, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("activateGameOverlayToWebPage", "url", "mode"), &Steam::activateGameOverlayToWebPage, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("showGamepadTextInput", "input_mode", "line_input_mode", "description", "max_text", "existing_text"), &Steam::showGamepadTextInput);
	ClassDB::bind_method(D_METHOD("getEnteredGamepadTextInput"), &Steam::getEnteredGamepadTextInput);

	ClassDB::bind_method(D_METHOD("setRichPresence", "key", "value"), &Steam::setRichPresence);
	ClassDB::bind_method(D_METHOD("clearRichPresence"), &Steam::clearRichPresence);

	ADD_SIGNAL(MethodInfo("current_stats_received", PropertyInfo(Variant::INT, "game_id"), PropertyInfo(Variant::INT, "result"), PropertyInfo(Variant::INT, "user_id")));
	ADD_SIGNAL(MethodInfo("user_stats_received", PropertyInfo(Variant::INT, "game_id"), PropertyInfo(Variant::INT, "result"), PropertyInfo(Variant::INT, "user_id")));
	ADD_SIGNAL(MethodInfo("user_stats_stored", PropertyInfo(Variant::INT, "game_id"), PropertyInfo(Variant::INT, "result")));
	ADD_SIGNAL(MethodInfo("overlay_toggled", PropertyInfo(Variant::BOOL, "active"), PropertyInfo(Variant::BOOL, "user_initiated"), PropertyInfo(Variant::INT, "app_id")));
	ADD_SIGNAL(MethodInfo("steamworks_error", PropertyInfo(Variant::STRING, "failed_signal"), PropertyInfo(Variant::STRING, "message")));
	ADD_SIGNAL(MethodInfo("gamepad_text_input_dismissed", PropertyInfo(Variant::BOOL, "submitted")));
	ADD_SIGNAL(MethodInfo("persona_state_change", PropertyInfo(Variant::INT, "steam_id"), PropertyInfo(Variant::INT, "flags")));
	ADD_SIGNAL(MethodInfo("number_of_current_players", PropertyInfo(Variant::BOOL, "success"), PropertyInfo(Variant::INT, "players")));
}
EOF

    cat > "$src_dir/modules/godotsteam/register_types.cpp" <<'EOF'
#include "register_types.h"
#include "godotsteam.h"

#include "core/class_db.h"
#include "core/engine.h"
#include "core/project_settings.h"

static Steam *steam_ptr = nullptr;

void register_godotsteam_types() {
	GLOBAL_DEF("steam/initialization/embed_callbacks", false);
	ClassDB::register_class<Steam>();
	steam_ptr = memnew(Steam);
	Engine::get_singleton()->add_singleton(Engine::Singleton("Steam", Steam::get_singleton()));
}

void unregister_godotsteam_types() {
	if (steam_ptr) {
		memdelete(steam_ptr);
		steam_ptr = nullptr;
	}
}
EOF
}

write_metadata_files() {
    local dst_dir="$1"
    local ver_str="$2"
    cat > "$dst_dir/gamecontrollerdb.txt" <<'EOF'
# InputPlumber virtual Xbox 360 target (overrides inverted built-in D-pad hat mapping for Ver=0001)
030000005e0400008e02000001000000,Microsoft X-Box 360 pad,a:b0,b:b1,x:b2,y:b3,back:b6,guide:b8,start:b7,leftstick:b9,rightstick:b10,leftshoulder:b4,rightshoulder:b5,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,leftx:a0,lefty:a1,rightx:a3,righty:a4,lefttrigger:a2,righttrigger:a5,platform:Linux,
030081b85e0400008e02000001000000,Microsoft X-Box 360 pad,a:b0,b:b1,x:b2,y:b3,back:b6,guide:b8,start:b7,leftstick:b9,rightstick:b10,leftshoulder:b4,rightshoulder:b5,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,leftx:a0,lefty:a1,rightx:a3,righty:a4,lefttrigger:a2,righttrigger:a5,platform:Linux,
# Retroid Pocket Duo Lite built-in gamepad (Linux evdev Bus=0003 Vendor=2f24 Product=0001 Version=0001)
03000000242f00000100000001000000,Retroid Pocket Duo Lite Gamepad,a:b0,b:b1,x:b3,y:b2,leftshoulder:b4,rightshoulder:b5,lefttrigger:b6,righttrigger:b7,back:b8,start:b9,guide:b10,leftstick:b11,rightstick:b12,dpup:b13,dpdown:b14,dpleft:b15,dpright:b16,leftx:a0,lefty:a1,rightx:a2,righty:a3,platform:Linux,
EOF

    cat > "$dst_dir/runtime-info.json" <<EOF
{
  "runtime": "native-arm64-godot3",
  "engine": "Godot Engine 3.x (3.7.dev)",
  "version": "${ver_str}",
  "arch": "aarch64",
  "cpuTune": "armv8-a+crc+crypto / cortex-a73.cortex-a53",
  "drivers": ["GLES3", "GLES2"],
  "audio": ["PulseAudio", "ALSA"],
  "modules": ["godotsteam-offline-stub", "gdscript", "gdnative", "bullet", "minimp3", "stb_vorbis", "webp", "mbedtls", "enet", "websocket"],
  "patches": ["DUOSTEAM_WM_CLASS", "DUOSTEAM_GODOT_FEATURES"],
  "binary": "${OUT_DIR}/godot3-runner"
}
EOF
}

mkdir -p "$BUILD_DIR"
SRC_DIR="$BUILD_DIR/godot"

echo "[1/5] Fetching Godot 3.x source (${GODOT_REF})..."
if [ ! -d "$SRC_DIR/.git" ]; then
    git clone --depth 1 --branch "$GODOT_REF" "$GODOT_REPO" "$SRC_DIR"
fi

apply_duosteam_patches "$SRC_DIR"

if [ "$CROSS_MODE" = "1" ]; then
    echo "[3/5] Cross-compiling ARM64 Godot 3.x runner in Docker (${CROSS_DOCKER_IMAGE}, -j${JOBS})..."
    docker run --rm \
        -v "$SRC_DIR:/src" \
        -w /src \
        "$CROSS_DOCKER_IMAGE" \
        bash -c "
            set -euo pipefail
            if ! command -v scons >/dev/null 2>&1; then
                export DEBIAN_FRONTEND=noninteractive
                apt-get update -qq
                apt-get install -y --no-install-recommends scons
            fi
            cat > /usr/local/bin/pkg-config <<'PCEOF'
#!/bin/sh
export PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig
export PKG_CONFIG_PATH=''
exec /usr/bin/pkg-config \"\$@\"
PCEOF
            chmod +x /usr/local/bin/pkg-config
            scons -j${JOBS} \
                platform=x11 target=release tools=no bits=64 arch=arm64 \
                optimize=speed debug_symbols=no pulseaudio=yes udev=yes \
                CC=aarch64-linux-gnu-gcc CXX=aarch64-linux-gnu-g++ LINK=aarch64-linux-gnu-g++ \
                AR=aarch64-linux-gnu-ar RANLIB=aarch64-linux-gnu-ranlib \
                CCFLAGS='-march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53'
        "
    BIN_PATH="$SRC_DIR/bin/godot.x11.opt.arm64"
    cp "$BIN_PATH" "$SRC_DIR/bin/godot3-runner"
    aarch64-linux-gnu-strip --strip-unneeded "$SRC_DIR/bin/godot3-runner" 2>/dev/null || true
    REV="$(git -C "$SRC_DIR" rev-parse --short=9 HEAD)"
    VER_STR="3.7.dev.custom_build.${REV}"

    if [ -n "$DEPLOY_HOST" ]; then
        echo "[4/5] Deploying to ${DEPLOY_HOST}:${OUT_DIR}..."
        STAGE_DIR="$BUILD_DIR/stage"
        mkdir -p "$STAGE_DIR"
        cp "$SRC_DIR/bin/godot3-runner" "$STAGE_DIR/godot3-runner"
        write_metadata_files "$STAGE_DIR" "$VER_STR"
        ssh -n -i "$SSH_KEY" -o StrictHostKeyChecking=no "$DEPLOY_HOST" "mkdir -p '${OUT_DIR}'"
        scp -i "$SSH_KEY" -o StrictHostKeyChecking=no \
            "$STAGE_DIR/godot3-runner" "$STAGE_DIR/gamecontrollerdb.txt" "$STAGE_DIR/runtime-info.json" \
            "${DEPLOY_HOST}:${OUT_DIR}/"
        ssh -n -i "$SSH_KEY" -o StrictHostKeyChecking=no "$DEPLOY_HOST" \
            "chmod 0755 '${OUT_DIR}/godot3-runner' && '${OUT_DIR}/godot3-runner' --version"
    else
        echo "[4/5] Cross-built binary ready at: $SRC_DIR/bin/godot3-runner"
    fi
else
    echo "[3/5] Installing Debian Trixie ARM64 Godot 3.x build dependencies..."
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq
    apt-get install -y --no-install-recommends \
        build-essential scons pkg-config git python3 \
        libx11-dev libxcursor-dev libxinerama-dev libxi-dev libxrandr-dev \
        libgl-dev libglu1-mesa-dev libasound2-dev libpulse-dev libudev-dev

    echo "[4/5] Building native ARM64 Godot 3.x runner (-j${JOBS})..."
    cd "$SRC_DIR"
    scons -j"$JOBS" \
        platform=x11 target=release tools=no bits=64 arch=arm64 \
        optimize=speed debug_symbols=no pulseaudio=yes udev=yes \
        CCFLAGS="-march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53"

    mkdir -p "$OUT_DIR"
    install -m 0755 "$SRC_DIR/bin/godot.x11.opt.arm64" "$OUT_DIR/godot3-runner.tmp"
    strip --strip-unneeded "$OUT_DIR/godot3-runner.tmp" 2>/dev/null || true
    mv -f "$OUT_DIR/godot3-runner.tmp" "$OUT_DIR/godot3-runner"
    VER_STR="$("$OUT_DIR/godot3-runner" --version 2>/dev/null | head -n1 || echo "3.7.dev.custom_build")"
    write_metadata_files "$OUT_DIR" "$VER_STR"
fi

echo "[5/5] Native ARM64 Godot 3.x runtime ready!"
