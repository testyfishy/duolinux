#!/usr/bin/env bash
# toolkit/gaming/setup-arm64-love2d-runtime.sh
# Reproducible installer/builder for DuoSteam's Native ARM64 LÖVE 2D Runtime
# on Retroid Pocket Duo Lite (Debian 13 Trixie aarch64, SM6125 Cortex-A73/A53 + Adreno 610).
#
# Installs into /opt/duosteam/arm64-love2d/:
#   - APT packages: love (11.5) + libluajit-5.1-2 + libluajit-5.1-dev (~6.4 MB disk)
#   - /opt/duosteam/arm64-love2d/love -> /usr/bin/love
#   - /opt/duosteam/arm64-love2d/luasteam.so
#       Native ARM64 C LuaJIT module implementing offline Steamworks luasteam API
#       (init, shutdown, runCallbacks, user, userStats with local persistence under
#       ~/.local/share/duosteam/luasteam/<appid>/, friends, utils, extra.parseUint64)
#   - /opt/duosteam/arm64-love2d/runtime-info.json
#
# Usage:
#   On-device (native aarch64 Debian 13 Trixie, as root):
#     sudo bash toolkit/gaming/setup-arm64-love2d-runtime.sh [--out-dir /opt/duosteam/arm64-love2d]
#   Deploy & run on remote device:
#     bash toolkit/gaming/setup-arm64-love2d-runtime.sh --deploy root@10.55.0.1
set -euo pipefail

OUT_DIR="${OUT_DIR:-/opt/duosteam/arm64-love2d}"
SSH_KEY="${SSH_KEY:-/root/.ssh/duo_ssh_key}"
DEPLOY_HOST=""

while [ $# -gt 0 ]; do
    case "$1" in
        --out-dir) OUT_DIR="${2:-}"; shift 2 ;;
        --deploy)  DEPLOY_HOST="${2:-}"; shift 2 ;;
        -h|--help)
            sed -n '2,20p' "$0"
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option: $1" >&2
            exit 2
            ;;
    esac
done

if [ -n "$DEPLOY_HOST" ]; then
    echo "[deploy] Running setup-arm64-love2d-runtime.sh on ${DEPLOY_HOST}..."
    ssh -i "$SSH_KEY" -o StrictHostKeyChecking=no "$DEPLOY_HOST" \
        "bash -s -- --out-dir '${OUT_DIR}'" < "$0"
    exit 0
fi

if [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: setup-arm64-love2d-runtime.sh must run as root (installs apt deps and writes ${OUT_DIR})." >&2
    exit 1
fi

ARCH="$(uname -m)"
if [ "$ARCH" != "aarch64" ] && [ "$ARCH" != "arm64" ]; then
    echo "ERROR: Expected aarch64/arm64 host, got '${ARCH}'." >&2
    exit 1
fi

echo "[1/4] Installing Debian Trixie ARM64 LÖVE 2D & LuaJIT packages..."
export DEBIAN_FRONTEND=noninteractive
if ! dpkg -s love libluajit-5.1-dev gcc >/dev/null 2>&1; then
    apt-get update -qq
    apt-get install -y --no-install-recommends love libluajit-5.1-dev gcc libc6-dev pkg-config
fi

mkdir -p "$OUT_DIR"
ln -sfn /usr/bin/love "${OUT_DIR}/love"

echo "[2/4] Compiling native ARM64 offline luasteam.so stub..."
SRC_TMP="${OUT_DIR}/.luasteam_stub.$$.c"
SO_TMP="${OUT_DIR}/luasteam.so.tmp.$$"
trap 'rm -f "$SRC_TMP" "$SO_TMP"' EXIT

cat > "$SRC_TMP" <<'C'
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <inttypes.h>
#include <lua.h>
#include <lauxlib.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#define LUASTEAM_UINT64_MT "luasteam_uint64"

typedef struct {
    uint64_t value;
} LuaSteamUint64;

static uint64_t g_steam_id = 76561198000000001ULL;
static uint32_t g_app_id = 0;
static char g_account_name[128] = "DuoPlayer";
static char g_language[64] = "english";
static int g_initialized = 0;

static void load_env_defaults(void) {
    const char *env_id = getenv("DUOSTEAM_STEAMID64");
    if (env_id && env_id[0]) {
        uint64_t parsed = strtoull(env_id, NULL, 10);
        if (parsed > 0)
            g_steam_id = parsed;
    }
    const char *env_app = getenv("DUOSTEAM_APPID");
    if (!env_app || !env_app[0])
        env_app = getenv("SteamAppId");
    if (env_app && env_app[0])
        g_app_id = (uint32_t)strtoul(env_app, NULL, 10);
    const char *env_name = getenv("DUOSTEAM_ACCOUNT_NAME");
    if (env_name && env_name[0]) {
        snprintf(g_account_name, sizeof(g_account_name), "%s", env_name);
    }
    const char *env_lang = getenv("DUOSTEAM_STEAM_LANG");
    if (env_lang && env_lang[0]) {
        snprintf(g_language, sizeof(g_language), "%s", env_lang);
    }
}

static void mkdir_p(const char *path) {
    char tmp[1024];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t len = strlen(tmp);
    for (size_t i = 1; i < len; ++i) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            (void)mkdir(tmp, 0755);
            tmp[i] = '/';
        }
    }
    (void)mkdir(tmp, 0755);
}

static int sanitize_key(const char *in, char *out, size_t out_sz) {
    if (!in || !in[0] || out_sz < 2)
        return 0;
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < out_sz; ++i) {
        unsigned char c = (unsigned char)in[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.') {
            out[j++] = (char)c;
        } else {
            out[j++] = '_';
        }
    }
    out[j] = '\0';
    return j > 0;
}

static int build_state_path(const char *kind, const char *key, char *out, size_t out_sz) {
    char clean_key[192];
    if (!sanitize_key(key, clean_key, sizeof(clean_key)))
        return 0;
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    char dir[768];
    if (xdg && xdg[0]) {
        snprintf(dir, sizeof(dir), "%s/duosteam/luasteam/%u/%s", xdg, g_app_id, kind);
    } else if (home && home[0]) {
        snprintf(dir, sizeof(dir), "%s/.local/share/duosteam/luasteam/%u/%s", home, g_app_id, kind);
    } else {
        snprintf(dir, sizeof(dir), "/tmp/duosteam-luasteam/%u/%s", g_app_id, kind);
    }
    mkdir_p(dir);
    int n = snprintf(out, out_sz, "%s/%s", dir, clean_key);
    return n > 0 && (size_t)n < out_sz;
}

static int push_uint64(lua_State *L, uint64_t val) {
    LuaSteamUint64 *u = (LuaSteamUint64 *)lua_newuserdata(L, sizeof(LuaSteamUint64));
    u->value = val;
    luaL_getmetatable(L, LUASTEAM_UINT64_MT);
    lua_setmetatable(L, -2);
    return 1;
}

static int uint64_tostring(lua_State *L) {
    LuaSteamUint64 *u = (LuaSteamUint64 *)luaL_checkudata(L, 1, LUASTEAM_UINT64_MT);
    char buf[32];
    snprintf(buf, sizeof(buf), "%" PRIu64, u->value);
    lua_pushstring(L, buf);
    return 1;
}

static int uint64_eq(lua_State *L) {
    LuaSteamUint64 *a = (LuaSteamUint64 *)luaL_checkudata(L, 1, LUASTEAM_UINT64_MT);
    LuaSteamUint64 *b = (LuaSteamUint64 *)luaL_checkudata(L, 2, LUASTEAM_UINT64_MT);
    lua_pushboolean(L, a->value == b->value);
    return 1;
}

static int ls_init(lua_State *L) {
    load_env_defaults();
    g_initialized = 1;
    lua_pushboolean(L, 1);
    return 1;
}

static int ls_shutdown(lua_State *L) {
    (void)L;
    g_initialized = 0;
    return 0;
}

static int ls_run_callbacks(lua_State *L) {
    (void)L;
    return 0;
}

static int ls_user_get_steam_id(lua_State *L) {
    return push_uint64(L, g_steam_id);
}

static int ls_user_logged_on(lua_State *L) {
    lua_pushboolean(L, 1);
    return 1;
}

static int ls_user_get_player_steam_level(lua_State *L) {
    lua_pushinteger(L, 1);
    return 1;
}

static int ls_stats_request_current_stats(lua_State *L) {
    lua_pushboolean(L, 1);
    return 1;
}

static int ls_stats_store_stats(lua_State *L) {
    lua_pushboolean(L, 1);
    return 1;
}

static int ls_stats_get_achievement(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    char path[1024];
    int achieved = 0;
    if (build_state_path("ach", name, path, sizeof(path))) {
        FILE *f = fopen(path, "r");
        if (f) {
            int c = fgetc(f);
            achieved = (c == '1');
            fclose(f);
        }
    }
    lua_pushboolean(L, 1);
    lua_pushboolean(L, achieved);
    return 2;
}

static int ls_stats_set_achievement(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    char path[1024];
    if (build_state_path("ach", name, path, sizeof(path))) {
        FILE *f = fopen(path, "w");
        if (f) {
            fputs("1\n", f);
            fclose(f);
        }
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int ls_stats_clear_achievement(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    char path[1024];
    if (build_state_path("ach", name, path, sizeof(path))) {
        (void)remove(path);
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int ls_stats_get_stat_int(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    char path[1024];
    long val = 0;
    if (build_state_path("int", name, path, sizeof(path))) {
        FILE *f = fopen(path, "r");
        if (f) {
            if (fscanf(f, "%ld", &val) != 1)
                val = 0;
            fclose(f);
        }
    }
    lua_pushboolean(L, 1);
    lua_pushinteger(L, (lua_Integer)val);
    return 2;
}

static int ls_stats_set_stat_int(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    long val = (long)luaL_checkinteger(L, 2);
    char path[1024];
    if (build_state_path("int", name, path, sizeof(path))) {
        FILE *f = fopen(path, "w");
        if (f) {
            fprintf(f, "%ld\n", val);
            fclose(f);
        }
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int ls_stats_get_stat_float(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    char path[1024];
    double val = 0.0;
    if (build_state_path("flt", name, path, sizeof(path))) {
        FILE *f = fopen(path, "r");
        if (f) {
            if (fscanf(f, "%lf", &val) != 1)
                val = 0.0;
            fclose(f);
        }
    }
    lua_pushboolean(L, 1);
    lua_pushnumber(L, (lua_Number)val);
    return 2;
}

static int ls_stats_set_stat_float(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    double val = (double)luaL_checknumber(L, 2);
    char path[1024];
    if (build_state_path("flt", name, path, sizeof(path))) {
        FILE *f = fopen(path, "w");
        if (f) {
            fprintf(f, "%.6f\n", val);
            fclose(f);
        }
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int ls_friends_get_persona_name(lua_State *L) {
    lua_pushstring(L, g_account_name);
    return 1;
}

static int ls_friends_get_persona_state(lua_State *L) {
    lua_pushinteger(L, 1); /* k_EPersonaStateOnline */
    return 1;
}

static int ls_friends_activate_game_overlay(lua_State *L) {
    (void)L;
    return 0;
}

static int ls_friends_set_rich_presence(lua_State *L) {
    (void)L;
    lua_pushboolean(L, 1);
    return 1;
}

static int ls_utils_get_app_id(lua_State *L) {
    lua_pushinteger(L, (lua_Integer)g_app_id);
    return 1;
}

static int ls_utils_get_steam_ui_language(lua_State *L) {
    lua_pushstring(L, g_language);
    return 1;
}

static int ls_utils_is_big_picture(lua_State *L) {
    lua_pushboolean(L, 0);
    return 1;
}

static int ls_utils_is_steam_deck(lua_State *L) {
    const char *env_deck = getenv("DUOSTEAM_STEAMDECK");
    lua_pushboolean(L, (env_deck && env_deck[0] == '1') ? 1 : 0);
    return 1;
}

static int ls_utils_show_gamepad_text_input(lua_State *L) {
    lua_pushboolean(L, 0);
    return 1;
}

static int ls_extra_parse_uint64(lua_State *L) {
    const char *s = luaL_checkstring(L, 1);
    uint64_t v = strtoull(s, NULL, 10);
    return push_uint64(L, v);
}

static void register_subtable(lua_State *L, const char *name, const luaL_Reg *funcs) {
    lua_newtable(L);
    for (const luaL_Reg *r = funcs; r->name != NULL; ++r) {
        lua_pushcfunction(L, r->func);
        lua_setfield(L, -2, r->name);
    }
    lua_setfield(L, -2, name);
}

int luaopen_luasteam(lua_State *L) {
    load_env_defaults();

    if (luaL_newmetatable(L, LUASTEAM_UINT64_MT)) {
        lua_pushcfunction(L, uint64_tostring);
        lua_setfield(L, -2, "__tostring");
        lua_pushcfunction(L, uint64_eq);
        lua_setfield(L, -2, "__eq");
    }
    lua_pop(L, 1);

    lua_newtable(L);

    static const luaL_Reg root_funcs[] = {
        {"init", ls_init},
        {"shutdown", ls_shutdown},
        {"runCallbacks", ls_run_callbacks},
        {NULL, NULL}
    };
    for (const luaL_Reg *r = root_funcs; r->name != NULL; ++r) {
        lua_pushcfunction(L, r->func);
        lua_setfield(L, -2, r->name);
    }

    static const luaL_Reg user_funcs[] = {
        {"getSteamID", ls_user_get_steam_id},
        {"loggedOn", ls_user_logged_on},
        {"getPlayerSteamLevel", ls_user_get_player_steam_level},
        {NULL, NULL}
    };
    static const luaL_Reg stats_funcs[] = {
        {"requestCurrentStats", ls_stats_request_current_stats},
        {"storeStats", ls_stats_store_stats},
        {"getAchievement", ls_stats_get_achievement},
        {"setAchievement", ls_stats_set_achievement},
        {"clearAchievement", ls_stats_clear_achievement},
        {"getStatInt", ls_stats_get_stat_int},
        {"setStatInt", ls_stats_set_stat_int},
        {"getStatFloat", ls_stats_get_stat_float},
        {"setStatFloat", ls_stats_set_stat_float},
        {NULL, NULL}
    };
    static const luaL_Reg friends_funcs[] = {
        {"getPersonaName", ls_friends_get_persona_name},
        {"getPersonaState", ls_friends_get_persona_state},
        {"activateGameOverlay", ls_friends_activate_game_overlay},
        {"setRichPresence", ls_friends_set_rich_presence},
        {NULL, NULL}
    };
    static const luaL_Reg utils_funcs[] = {
        {"getAppID", ls_utils_get_app_id},
        {"getSteamUILanguage", ls_utils_get_steam_ui_language},
        {"isSteamInBigPictureMode", ls_utils_is_big_picture},
        {"isSteamRunningOnSteamDeck", ls_utils_is_steam_deck},
        {"showGamepadTextInput", ls_utils_show_gamepad_text_input},
        {NULL, NULL}
    };
    static const luaL_Reg extra_funcs[] = {
        {"parseUint64", ls_extra_parse_uint64},
        {NULL, NULL}
    };

    register_subtable(L, "user", user_funcs);
    register_subtable(L, "userStats", stats_funcs);
    register_subtable(L, "friends", friends_funcs);
    register_subtable(L, "utils", utils_funcs);
    register_subtable(L, "extra", extra_funcs);

    return 1;
}
C

LUAJIT_CFLAGS="$(pkg-config --cflags luajit 2>/dev/null || echo '-I/usr/include/luajit-2.1')"
# shellcheck disable=SC2086
gcc -O3 -Wall -Wextra -Wpedantic -shared -fPIC \
    -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 \
    $LUAJIT_CFLAGS "$SRC_TMP" -o "$SO_TMP"
strip --strip-unneeded "$SO_TMP" 2>/dev/null || true
chmod 0755 "$SO_TMP"
mv -f "$SO_TMP" "${OUT_DIR}/luasteam.so"
rm -f "$SRC_TMP"

echo "[3/4] Smoke-testing luasteam.so symbol resolution..."
nm -D --defined-only "${OUT_DIR}/luasteam.so" | grep -q 'luaopen_luasteam'
if command -v luajit >/dev/null 2>&1; then
    LUA_CPATH="${OUT_DIR}/?.so;;" DUOSTEAM_APPID=2379780 \
        luajit -e 'local s=require("luasteam"); assert(s.init()==true); assert(s.utils.getAppID()==2379780); assert(tostring(s.extra.parseUint64("42"))=="42")'
fi

echo "[4/4] Writing ${OUT_DIR}/runtime-info.json..."
LOVE_VER="$(dpkg-query -W -f='${Version}' love 2>/dev/null || echo '11.5')"
LUAJIT_VER="$(dpkg-query -W -f='${Version}' libluajit-5.1-2 2>/dev/null || echo '2.1.0')"
cat > "${OUT_DIR}/runtime-info.json" <<JSON
{
  "runtime": "native-arm64-love2d",
  "loveVersion": "${LOVE_VER}",
  "luajit": "${LUAJIT_VER}",
  "arch": "aarch64",
  "luasteamStub": "${OUT_DIR}/luasteam.so",
  "binary": "/usr/bin/love"
}
JSON

echo "OK: DuoSteam Native ARM64 LÖVE 2D runtime ready in ${OUT_DIR} (love ${LOVE_VER}, LuaJIT ${LUAJIT_VER})"
