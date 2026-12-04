#!/usr/bin/env bash
# toolkit/gaming/setup-arm64-nwjs-runtime.sh
# Reproducible installer for DuoSteam's Native ARM64 NW.js / HTML5 Game Runtime
# on Retroid Pocket Duo Lite (Debian 13 Trixie aarch64, SM6125 Cortex-A73/A53 + Adreno 610).
#
# Installs into /opt/duosteam/arm64-nwjs/:
#   - Official NW.js v0.121.0 (linux-arm64, Chromium 158, SHA-256 verified)
#     Streamed directly from dl.nwjs.io into ext4 staging so 512 MiB /tmp tmpfs NEVER overflows!
#   - /opt/duosteam/arm64-nwjs/node_modules/greenworks/
#     Generalizable offline Greenworks Steamworks JS stub with local JSON achievement/cloud
#     persistence under ~/.local/share/duosteam/greenworks/<appid>/
#   - /opt/duosteam/arm64-nwjs/duosteam-nwjs-preload.js
#     Zero-overhead compositor rAF frame-time logger emitting MangoHud v0.7.x-compatible CSV
#     to DUOSTEAM_MANGOHUD_CSV for live DuoSteam DP-1 FrameTimeGraphWidget rendering
#   - /opt/duosteam/arm64-nwjs/duosteam-nwjs-stage.py
#     Read-only shadow-overlay stager (~/.cache/duosteam/nwjs-stage/<gamekey>/) keeping original
#     game directories 100% untouched while cleaning legacy Windows chromium-args & wiring preload/greenworks
#   - /opt/duosteam/arm64-nwjs/runtime-info.json
#
# Usage:
#   On-device (native aarch64 Debian 13 Trixie, as root):
#     sudo bash toolkit/gaming/setup-arm64-nwjs-runtime.sh [--force]
#   Deploy helpers + verify existing runtime on remote device:
#     bash toolkit/gaming/setup-arm64-nwjs-runtime.sh --deploy root@10.55.0.1
set -euo pipefail

OUT_DIR="${OUT_DIR:-/opt/duosteam/arm64-nwjs}"
NWJS_VERSION="${NWJS_VERSION:-0.121.0}"
NWJS_URL="${NWJS_URL:-https://dl.nwjs.io/v${NWJS_VERSION}/nwjs-v${NWJS_VERSION}-linux-arm64.tar.gz}"
NWJS_SHA256="${NWJS_SHA256:-db0d779bcf9df1df2b067b0ad0ca2a3bbc1335d03fc15d431f71e3df35a59f5e}"
SSH_KEY="${SSH_KEY:-/root/.ssh/duo_ssh_key}"
FORCE_DOWNLOAD=0
DEPLOY_HOST=""

while [ $# -gt 0 ]; do
    case "$1" in
        --force)       FORCE_DOWNLOAD=1; shift ;;
        --out-dir)     OUT_DIR="${2:-}"; shift 2 ;;
        --deploy)      DEPLOY_HOST="${2:-}"; shift 2 ;;
        --version)     NWJS_VERSION="${2:-}"; shift 2 ;;
        -h|--help)
            sed -n '2,27p' "$0"
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option: $1" >&2
            exit 2
            ;;
    esac
done

if [ -n "$DEPLOY_HOST" ]; then
    echo "[deploy] Running setup-arm64-nwjs-runtime.sh on ${DEPLOY_HOST}..."
    REMOTE_FLAGS=""
    [ "$FORCE_DOWNLOAD" = "1" ] && REMOTE_FLAGS="--force"
    ssh -i "$SSH_KEY" -o StrictHostKeyChecking=no "$DEPLOY_HOST" "bash -s -- --out-dir '${OUT_DIR}' ${REMOTE_FLAGS}" < "$0"
    exit 0
fi

if [ "$(id -u)" -ne 0 ]; then
    echo "ERROR: setup-arm64-nwjs-runtime.sh must run as root (writes ${OUT_DIR})." >&2
    exit 1
fi

ARCH="$(uname -m)"
if [ "$ARCH" != "aarch64" ] && [ "$ARCH" != "arm64" ]; then
    echo "ERROR: Expected aarch64/arm64 host, got '${ARCH}'." >&2
    exit 1
fi

mkdir -p "$(dirname "$OUT_DIR")"

# 1. Download & SHA-256 verify NW.js linux-arm64 directly on ext4 (NEVER extract 524 MB tarball inside 512M /tmp!)
NEED_EXTRACT=1
if [ "$FORCE_DOWNLOAD" = "0" ] && [ -x "${OUT_DIR}/nw" ]; then
    CUR_VER="$("${OUT_DIR}/nw" --version 2>/dev/null || true)"
    if [ -n "$CUR_VER" ]; then
        echo "[1/4] Existing NW.js binary detected in ${OUT_DIR} (${CUR_VER}); skipping re-download (pass --force to refresh)."
        NEED_EXTRACT=0
    fi
fi

if [ "$NEED_EXTRACT" = "1" ]; then
    echo "[1/4] Streaming & SHA-256 verifying NW.js v${NWJS_VERSION} (linux-arm64) directly to ext4 staging..."
    STAGING_DIR="${OUT_DIR}.staging.$$"
    HASH_FILE="${STAGING_DIR}.sha256"
    rm -rf "$STAGING_DIR" "$HASH_FILE"
    mkdir -p "$STAGING_DIR"

    trap 'rm -rf "$STAGING_DIR" "$HASH_FILE"' ERR

    # Stream tarball once: compute SHA-256 in parallel while extracting directly to ext4 STAGING_DIR
    curl -fSL --retry 3 --retry-delay 2 "$NWJS_URL" \
        | tee >(sha256sum | awk '{print $1}' > "$HASH_FILE") \
        | tar -xz --strip-components=1 -C "$STAGING_DIR"

    ACTUAL_SHA="$(cat "$HASH_FILE" 2>/dev/null || true)"
    rm -f "$HASH_FILE"
    if [ "$ACTUAL_SHA" != "$NWJS_SHA256" ]; then
        echo "ERROR: SHA-256 mismatch for NW.js v${NWJS_VERSION}!" >&2
        echo "  Expected: ${NWJS_SHA256}" >&2
        echo "  Actual:   ${ACTUAL_SHA}" >&2
        rm -rf "$STAGING_DIR"
        exit 1
    fi
    echo "      SHA-256 verified: ${ACTUAL_SHA}"

    if [ ! -x "${STAGING_DIR}/nw" ]; then
        echo "ERROR: Extracted archive missing executable nw binary." >&2
        rm -rf "$STAGING_DIR"
        exit 1
    fi

    if [ -d "$OUT_DIR" ]; then
        rm -rf "${OUT_DIR}.old.$$"
        mv "$OUT_DIR" "${OUT_DIR}.old.$$"
    fi
    mv "$STAGING_DIR" "$OUT_DIR"
    rm -rf "${OUT_DIR}.old.$$" 2>/dev/null || true
    trap - ERR
fi

# 2. Verify all shared library dependencies resolve cleanly
echo "[2/4] Verifying shared library dependencies (ldd)..."
MISSING_LIBS="$(ldd "${OUT_DIR}/nw" 2>&1 | grep 'not found' || true)"
if [ -n "$MISSING_LIBS" ]; then
    echo "ERROR: Missing shared libraries for ${OUT_DIR}/nw:" >&2
    echo "$MISSING_LIBS" >&2
    exit 1
fi
echo "      ALL_SHARED_LIBS_FOUND"

# 3. Install generalizable offline Greenworks JS stub, compositor frame-time preload, and shadow stage
echo "[3/4] Installing offline Greenworks JS stub, frame-time preload, and shadow staging helper..."
mkdir -p "${OUT_DIR}/node_modules/greenworks"

cat > "${OUT_DIR}/node_modules/greenworks/package.json" <<'JSON'
{
  "name": "greenworks",
  "version": "0.14.0-duosteam-offline",
  "main": "index.js",
  "description": "DuoSteam offline ARM64 Steamworks stub for NW.js games"
}
JSON

cat > "${OUT_DIR}/node_modules/greenworks/index.js" <<'JS'
'use strict';
// DuoSteam Generalizable Offline Greenworks JS Stub (ARM64 NW.js Runtime)
// Persists achievements and cloud text files locally under ~/.local/share/duosteam/greenworks/<appid>/
const fs = require('fs');
const path = require('path');
const os = require('os');
const { EventEmitter } = require('events');

const appId = parseInt(process.env.DUOSTEAM_APPID || '0', 10) || 0;
const steamId64 = String(process.env.DUOSTEAM_STEAMID64 || '76561198000000001');
const accountName = String(process.env.DUOSTEAM_ACCOUNT_NAME || 'DuoPlayer');
const stateRoot = path.join(
  process.env.XDG_DATA_HOME || path.join(os.homedir(), '.local', 'share'),
  'duosteam',
  'greenworks',
  String(appId || 'local')
);
const achFile = path.join(stateRoot, 'achievements.json');
const cloudDir = path.join(stateRoot, 'cloud');

function ensureDirs() {
  try {
    fs.mkdirSync(cloudDir, { recursive: true });
  } catch (_) {}
}

function loadAchievements() {
  try {
    return JSON.parse(fs.readFileSync(achFile, 'utf8'));
  } catch (_) {
    return {};
  }
}

function saveAchievements(map) {
  try {
    ensureDirs();
    fs.writeFileSync(achFile, JSON.stringify(map, null, 2), 'utf8');
  } catch (_) {}
}

let initialized = false;
const emitter = new EventEmitter();

const greenworks = Object.assign(emitter, {
  init() {
    ensureDirs();
    initialized = true;
    return true;
  },
  initAPI() {
    return this.init();
  },
  isSteamRunning() {
    return true;
  },
  getAppId() {
    return appId;
  },
  getSteamId() {
    return {
      flags: 0,
      type: 1,
      steamId: steamId64,
      accountId: parseInt(steamId64.slice(-9), 10) || 1,
      screenName: accountName,
      level: 1,
      isAnonymous() { return false; },
      isAnonymousGameServer() { return false; },
      isAnonymousUser() { return false; },
      isChatAccount() { return false; },
      isClanAccount() { return false; },
      isConsoleUser() { return false; },
      isContentServerAccount() { return false; },
      isGameServerAccount() { return false; },
      isIndividualAccount() { return true; },
      isPersistentGameServerAccount() { return false; },
      isLobby() { return false; },
      isValid() { return true; },
      getRawSteamID() { return steamId64; }
    };
  },
  getCurrentGameLanguage() {
    return 'english';
  },
  getCurrentUILanguage() {
    return 'english';
  },
  getNumberOfPlayers(successCb) {
    if (typeof successCb === 'function') setImmediate(() => successCb(1));
  },
  isSubscribedApp() {
    return true;
  },
  isDLCInstalled() {
    return true;
  },
  getDLCCount() {
    return 0;
  },
  activateAchievement(name, successCb) {
    const map = loadAchievements();
    map[String(name)] = { unlocked: true, unlockedAt: Date.now() };
    saveAchievements(map);
    if (typeof successCb === 'function') setImmediate(() => successCb());
  },
  clearAchievement(name, successCb) {
    const map = loadAchievements();
    delete map[String(name)];
    saveAchievements(map);
    if (typeof successCb === 'function') setImmediate(() => successCb());
  },
  getAchievement(name, successCb) {
    const map = loadAchievements();
    const unlocked = !!(map[String(name)] && map[String(name)].unlocked);
    if (typeof successCb === 'function') setImmediate(() => successCb(unlocked));
  },
  getAchievementNames() {
    return Object.keys(loadAchievements());
  },
  getNumberOfAchievements() {
    return Object.keys(loadAchievements()).length;
  },
  isCloudEnabled() {
    return true;
  },
  isCloudEnabledForUser() {
    return true;
  },
  enableCloud() {},
  getCloudQuota(successCb) {
    if (typeof successCb === 'function') setImmediate(() => successCb(104857600, 104857600));
  },
  _safeCloudPath(fileName) {
    const raw = String(fileName || '').replace(/\\/g, '/').replace(/^\/+/, '');
    const normalized = path.posix.normalize(raw);
    if (!normalized || normalized === '.' || normalized === '..' ||
        normalized.startsWith('../') || path.posix.isAbsolute(normalized) ||
        normalized.includes('\0')) {
      throw new Error('Invalid cloud file path: ' + fileName);
    }
    const resolvedRoot = path.resolve(cloudDir);
    const resolvedTarget = path.resolve(resolvedRoot, normalized);
    if (resolvedTarget !== resolvedRoot && !resolvedTarget.startsWith(resolvedRoot + path.sep)) {
      throw new Error('Cloud path escaped root: ' + fileName);
    }
    return resolvedTarget;
  },
  saveTextToFile(fileName, content, successCb, errorCb) {
    try {
      ensureDirs();
      const target = this._safeCloudPath(fileName);
      fs.mkdirSync(path.dirname(target), { recursive: true });
      fs.writeFileSync(target, String(content), 'utf8');
      if (typeof successCb === 'function') setImmediate(() => successCb());
    } catch (err) {
      if (typeof errorCb === 'function') setImmediate(() => errorCb(String(err)));
    }
  },
  readTextFromFile(fileName, successCb, errorCb) {
    try {
      const target = this._safeCloudPath(fileName);
      const data = fs.readFileSync(target, 'utf8');
      if (typeof successCb === 'function') setImmediate(() => successCb(data));
    } catch (err) {
      if (typeof errorCb === 'function') setImmediate(() => errorCb(String(err)));
    }
  },
  deleteFile(fileName, successCb, errorCb) {
    try {
      const target = this._safeCloudPath(fileName);
      if (fs.existsSync(target)) fs.unlinkSync(target);
      if (typeof successCb === 'function') setImmediate(() => successCb());
    } catch (err) {
      if (typeof errorCb === 'function') setImmediate(() => errorCb(String(err)));
    }
  },
  getFileCount() {
    const countRec = (dir) => {
      let n = 0;
      for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        if (entry.isDirectory()) n += countRec(path.join(dir, entry.name));
        else if (entry.isFile()) n += 1;
      }
      return n;
    };
    try {
      return countRec(cloudDir);
    } catch (_) {
      return 0;
    }
  },
  isGameOverlayEnabled() {
    return false;
  },
  activateGameOverlay() {},
  activateGameOverlayToWebPage() {},
  setRichPresence() {
    return true;
  },
  clearRichPresence() {},
  _isInitialized() {
    return initialized;
  }
});

module.exports = greenworks;
JS

cat > "${OUT_DIR}/duosteam-nwjs-preload.js" <<'JS'
// DuoSteam NW.js Compositor Frame-Time Telemetry Preload
// Emits MangoHud v0.7.x-compatible CSV rows (fps,frametime,elapsed) to DUOSTEAM_MANGOHUD_CSV
// using Chromium's real compositor requestAnimationFrame timestamps without LD_PRELOAD overhead.
(function () {
  'use strict';
  let fs = null;
  let csvPath = '';
  let everyFrame = false;
  try {
    if (typeof process !== 'undefined' && process.env && process.env.DUOSTEAM_MANGOHUD_CSV) {
      fs = require('fs');
      const path = require('path');
      csvPath = String(process.env.DUOSTEAM_MANGOHUD_CSV).trim();
      everyFrame = process.env.DUOSTEAM_FRAME_LOG_EVERY === '1';
      if (csvPath) {
        fs.mkdirSync(path.dirname(csvPath), { recursive: true });
        fs.writeFileSync(
          csvPath,
          'os,cpu,gpu,ram,kernel,driver,cpuscheduler\n' +
          'Debian GNU/Linux 13,SM6125,Freedreno Adreno 610,5604596,7.2.11-nf,Mesa Freedreno GLES 3.2,schedutil\n' +
          'fps,frametime,elapsed\n',
          'utf8'
        );
      }
    }
  } catch (_) {
    csvPath = '';
  }

  if (!csvPath || !fs || typeof requestAnimationFrame !== 'function') {
    return;
  }

  const t0 = performance.now();
  let prev = t0;
  let lastFlush = t0;
  let pendingLines = '';
  let batchMs = [];
  let flushing = false;

  function flushBuffer() {
    if (flushing || !pendingLines) return;
    flushing = true;
    const chunk = pendingLines;
    pendingLines = '';
    fs.appendFile(csvPath, chunk, 'utf8', function () {
      flushing = false;
    });
  }

  function tick(now) {
    const dt = now - prev;
    prev = now;
    if (dt >= 1.0 && dt <= 250.0) {
      const elapsedNs = Math.round((now - t0) * 1e6);
      if (everyFrame) {
        pendingLines += (1000.0 / dt).toFixed(2) + ',' + dt.toFixed(3) + ',' + elapsedNs + '\n';
      } else {
        batchMs.push(dt);
      }
    }
    if (now - lastFlush >= 250) {
      if (!everyFrame && batchMs.length > 0) {
        let sum = 0.0;
        for (let i = 0; i < batchMs.length; i++) sum += batchMs[i];
        const avg = sum / batchMs.length;
        const elapsedNs = Math.round((now - t0) * 1e6);
        pendingLines += (1000.0 / avg).toFixed(2) + ',' + avg.toFixed(3) + ',' + elapsedNs + '\n';
        batchMs = [];
      }
      flushBuffer();
      lastFlush = now;
    }
    requestAnimationFrame(tick);
  }

  requestAnimationFrame(tick);
})();
JS

cat > "${OUT_DIR}/duosteam-nwjs-stage.py" <<'PY'
#!/usr/bin/env python3
"""
DuoSteam NW.js Read-Only Shadow Overlay Stager.
Creates a lightweight symlinked staging directory (~/.cache/duosteam/nwjs-stage/<gamekey>/)
so the original game installation directory remains 100% untouched while:
  1. Stripping bundled Windows/x86 NW.js runtime binaries (.exe/.dll/.pak/icudtl.dat/swiftshader/locales)
  2. Cleaning legacy Windows-only chromium-args (e.g. --in-process-gpu, --disable-direct-composition)
  3. Configuring borderless fullscreen window geometry for DSI-1 (1920x1080)
  4. Wiring inject_js_start to DuoSteam's compositor frame-time telemetry preload
  5. Providing a clean offline ARM64 greenworks JS stub (both top-level node_modules and nested assets/modules)
"""
import argparse
import json
import os
import shlex
import shutil
import sys

SKIP_TOP_NAMES = {
    "package.json",
    "icudtl.dat",
    "natives_blob.bin",
    "snapshot_blob.bin",
    "v8_context_snapshot.bin",
    "swiftshader",
    "locales",
    "debug.log",
    "node_modules",
}

SKIP_TOP_SUFFIXES = (".exe", ".dll", ".pak")

STRIP_CHROMIUM_FLAGS = {
    "--in-process-gpu",
    "--disable-direct-composition",
    "--ignore-gpu-blacklist",
    "--enable-d3d11",
    "--use-angle=d3d11",
    "--use-angle=d3d9",
}


def clean_chromium_args(raw: str) -> str:
    if not raw or not isinstance(raw, str):
        tokens = []
    else:
        try:
            tokens = shlex.split(raw)
        except Exception:
            tokens = raw.split()
    kept = []
    for tok in tokens:
        low = tok.strip().lower()
        if low in STRIP_CHROMIUM_FLAGS or low.startswith("--use-angle=d3d"):
            continue
        if tok not in kept:
            kept.append(tok)
    for req in (
        "--ignore-gpu-blocklist",
        "--disable-background-networking",
        "--password-store=basic",
        "--no-first-run",
        "--disable-crash-reporter",
        "--disable-breakpad",
    ):
        if req not in kept:
            kept.append(req)
    return " ".join(kept)


def mirror_dir_with_greenworks_stub(src_dir: str, dst_dir: str, gw_stub_js: str) -> None:
    os.makedirs(dst_dir, exist_ok=True)
    for entry in os.listdir(src_dir):
        src_p = os.path.join(src_dir, entry)
        dst_p = os.path.join(dst_dir, entry)
        if entry == "modules" and os.path.isdir(src_p):
            os.makedirs(dst_p, exist_ok=True)
            for mod in os.listdir(src_p):
                msrc = os.path.join(src_p, mod)
                mdst = os.path.join(dst_p, mod)
                if mod.lower().startswith("greenworks") and os.path.isdir(msrc):
                    os.makedirs(mdst, exist_ok=True)
                    for sub in os.listdir(msrc):
                        if sub == "greenworks.js":
                            os.symlink(gw_stub_js, os.path.join(mdst, sub))
                        else:
                            os.symlink(os.path.join(msrc, sub), os.path.join(mdst, sub))
                    if not os.path.exists(os.path.join(mdst, "greenworks.js")):
                        os.symlink(gw_stub_js, os.path.join(mdst, "greenworks.js"))
                else:
                    os.symlink(msrc, mdst)
        else:
            os.symlink(src_p, dst_p)


def stage_game(game_dir: str, stage_dir: str, runtime_dir: str, window_mode: str, res_wh: str) -> None:
    src_pkg = os.path.join(game_dir, "package.json")
    pkg = None
    if os.path.isfile(src_pkg):
        with open(src_pkg, "r", encoding="utf-8-sig") as f:
            pkg = json.load(f)
        if not isinstance(pkg, dict):
            raise ValueError("package.json root is not an object")
    elif os.path.isfile(os.path.join(game_dir, "www", "js", "rpg_core.js")) and os.path.isfile(
        os.path.join(game_dir, "www", "index.html")
    ):
        pkg = {"name": os.path.basename(os.path.abspath(game_dir)) or "rpgmaker-mv", "main": "www/index.html"}
    elif os.path.isfile(os.path.join(game_dir, "js", "rmmz_core.js")) and os.path.isfile(
        os.path.join(game_dir, "index.html")
    ):
        pkg = {"name": os.path.basename(os.path.abspath(game_dir)) or "rpgmaker-mz", "main": "index.html"}
    else:
        raise FileNotFoundError(f"Missing package.json in {game_dir}")

    if not pkg.get("main"):
        if os.path.isfile(os.path.join(game_dir, "www", "index.html")):
            pkg["main"] = "www/index.html"
        elif os.path.isfile(os.path.join(game_dir, "index.html")):
            pkg["main"] = "index.html"

    if os.path.lexists(stage_dir):
        shutil.rmtree(stage_dir)
    os.makedirs(stage_dir, exist_ok=True)

    gw_stub_dir = os.path.join(runtime_dir, "node_modules", "greenworks")
    gw_stub_js = os.path.join(gw_stub_dir, "index.js")
    preload_src = os.path.join(runtime_dir, "duosteam-nwjs-preload.js")

    for entry in os.listdir(game_dir):
        low = entry.lower()
        if low in SKIP_TOP_NAMES or low.endswith(SKIP_TOP_SUFFIXES):
            continue
        src_p = os.path.join(game_dir, entry)
        dst_p = os.path.join(stage_dir, entry)
        if entry == "assets" and os.path.isdir(os.path.join(src_p, "modules")) and os.path.isfile(gw_stub_js):
            mirror_dir_with_greenworks_stub(src_p, dst_p, gw_stub_js)
        else:
            os.symlink(src_p, dst_p)

    # Top-level node_modules with offline greenworks stub + any original non-greenworks modules
    nm_dst = os.path.join(stage_dir, "node_modules")
    os.makedirs(nm_dst, exist_ok=True)
    nm_src = os.path.join(game_dir, "node_modules")
    if os.path.isdir(nm_src):
        for mod in os.listdir(nm_src):
            if mod.lower() == "greenworks":
                continue
            os.symlink(os.path.join(nm_src, mod), os.path.join(nm_dst, mod))
    if os.path.isdir(gw_stub_dir):
        os.symlink(gw_stub_dir, os.path.join(nm_dst, "greenworks"))

    # Copy preload into stage dir (NW.js inject_js_start requires a path relative to app root)
    if os.path.isfile(preload_src):
        shutil.copyfile(preload_src, os.path.join(stage_dir, "_duosteam_nwjs_preload.js"))
        if not pkg.get("inject_js_start"):
            pkg["inject_js_start"] = "_duosteam_nwjs_preload.js"

    pkg["chromium-args"] = clean_chromium_args(pkg.get("chromium-args", ""))

    win = pkg.get("window")
    if not isinstance(win, dict):
        win = {}
    win["toolbar"] = False
    if window_mode == "windowed":
        win["fullscreen"] = False
        if res_wh and "x" in res_wh:
            try:
                w, h = res_wh.split("x", 1)
                win["width"] = int(w)
                win["height"] = int(h)
            except ValueError:
                pass
    else:
        win["fullscreen"] = True
        win["width"] = 1200
        win["height"] = 675
    pkg["window"] = win

    with open(os.path.join(stage_dir, "package.json"), "w", encoding="utf-8") as f:
        json.dump(pkg, f, indent=2)
        f.write("\n")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--game-dir", required=True)
    ap.add_argument("--stage-dir", required=True)
    ap.add_argument("--runtime-dir", default="/opt/duosteam/arm64-nwjs")
    ap.add_argument("--window-mode", default="borderless")
    ap.add_argument("--res", default="1200x675")
    args = ap.parse_args()
    stage_game(args.game_dir, args.stage_dir, args.runtime_dir, args.window_mode, args.res)
    return 0


if __name__ == "__main__":
    sys.exit(main())
PY
chmod 0755 "${OUT_DIR}/duosteam-nwjs-stage.py"
chmod 0644 "${OUT_DIR}/duosteam-nwjs-preload.js" \
           "${OUT_DIR}/node_modules/greenworks/package.json" \
           "${OUT_DIR}/node_modules/greenworks/index.js"

# 4. Write runtime-info.json
echo "[4/4] Writing ${OUT_DIR}/runtime-info.json..."
NW_BIN_VER="$("${OUT_DIR}/nw" --version 2>/dev/null | head -n1 || echo "nwjs")"
cat > "${OUT_DIR}/runtime-info.json" <<JSON
{
  "runtime": "native-arm64-nwjs",
  "nwjsVersion": "${NWJS_VERSION}",
  "binaryVersion": "${NW_BIN_VER}",
  "sha256": "${NWJS_SHA256}",
  "arch": "aarch64",
  "gpuBackend": "angle-gles-freedreno",
  "greenworksStub": "${OUT_DIR}/node_modules/greenworks/index.js",
  "preloadScript": "${OUT_DIR}/duosteam-nwjs-preload.js",
  "stageHelper": "${OUT_DIR}/duosteam-nwjs-stage.py",
  "installedAt": "$(date -u +%Y-%m-%dT%H:%M:%SZ)"
}
JSON

echo "OK: DuoSteam Native ARM64 NW.js runtime ready in ${OUT_DIR} (${NW_BIN_VER})"
