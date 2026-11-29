#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DUOFIN_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
TARGET="${1:-root@10.55.0.1}"
BUILD_DIR="$DUOFIN_DIR/build-arm64"

if [ ! -f "$BUILD_DIR/duofin" ]; then
    echo "Error: $BUILD_DIR/duofin not found. Run scripts/cross-build.sh first." >&2
    exit 1
fi

SSH_OPTS=(-o ConnectTimeout=10)
if [ -n "${DUO_SSH_KEY:-}" ]; then
    SSH_OPTS+=(-i "$DUO_SSH_KEY")
elif [ -f "$HOME/.ssh/duo_key" ]; then
    SSH_OPTS+=(-i "$HOME/.ssh/duo_key")
fi

echo "==> Checking runtime dependencies on $TARGET..."
ssh -n "${SSH_OPTS[@]}" "$TARGET" '
    missing=""
    for pkg in libmpv2 zlib1g python3 yt-dlp libqt6openglwidgets6 libqt6network6 libqt6dbus6 qt6-wayland; do
        if ! dpkg -s "$pkg" >/dev/null 2>&1; then
            missing="$missing $pkg"
        fi
    done
    if [ -n "$missing" ]; then
        echo "==> Missing runtime packages:$missing (attempting install)..."
        if apt-get update && apt-get install -y --no-install-recommends $missing; then
            echo "==> Runtime dependencies installed."
        else
            echo "==> Warning: could not auto-install:$missing (continuing install)" >&2
        fi
    fi
'

stage_kwin_rules="$(mktemp /tmp/duo-suite-kwin-rules.XXXXXX.ini)"
trap 'rm -f "$stage_kwin_rules"' EXIT
cat "$DUOFIN_DIR/packaging/kwin-rules.ini" > "$stage_kwin_rules"
echo "" >> "$stage_kwin_rules"

echo "==> Installing DuoFin (+ any built Duo suite apps)..."
scp "${SSH_OPTS[@]}" "$BUILD_DIR/duofin" "$TARGET:/tmp/duofin.new"
scp "${SSH_OPTS[@]}" "$DUOFIN_DIR/assets/duofin.svg" "$TARGET:/tmp/duofin.svg.new"
scp "${SSH_OPTS[@]}" "$DUOFIN_DIR/packaging/duofin.desktop" "$TARGET:/tmp/duofin.desktop.new"

EXTRA_APPS=(duobooks duomanga duoread duotube duospot duosetup)
INSTALLED_APPS=""
for app in "${EXTRA_APPS[@]}"; do
    bin_path="$BUILD_DIR/apps/$app/$app"
    if [ -f "$bin_path" ]; then
        scp "${SSH_OPTS[@]}" "$bin_path" "$TARGET:/tmp/$app.new"
        scp "${SSH_OPTS[@]}" "$DUOFIN_DIR/apps/$app/assets/$app.svg" "$TARGET:/tmp/$app.svg.new"
        scp "${SSH_OPTS[@]}" "$DUOFIN_DIR/apps/$app/packaging/$app.desktop" "$TARGET:/tmp/$app.desktop.new"
        cat "$DUOFIN_DIR/apps/$app/packaging/kwin-rules.ini" >> "$stage_kwin_rules"
        echo "" >> "$stage_kwin_rules"
        INSTALLED_APPS="$INSTALLED_APPS $app"
    fi
done
INSTALLED_APPS="${INSTALLED_APPS# }"

scp "${SSH_OPTS[@]}" "$stage_kwin_rules" "$TARGET:/tmp/duofin-kwin-rules.ini"
rm -f "$stage_kwin_rules"

KWIN_SYNC_DIR="$DUOFIN_DIR/packaging/kwin-scripts/duo-sync-minimize"
HAS_SYNC_SCRIPT=0
if [ -f "$KWIN_SYNC_DIR/metadata.json" ] && [ -f "$KWIN_SYNC_DIR/contents/code/main.js" ]; then
    scp "${SSH_OPTS[@]}" "$KWIN_SYNC_DIR/metadata.json" "$TARGET:/tmp/duo-sync-minimize.metadata.json"
    scp "${SSH_OPTS[@]}" "$KWIN_SYNC_DIR/contents/code/main.js" "$TARGET:/tmp/duo-sync-minimize.main.js"
    HAS_SYNC_SCRIPT=1
fi

ssh "${SSH_OPTS[@]}" "$TARGET" "INSTALLED_APPS='$INSTALLED_APPS' HAS_SYNC_SCRIPT='$HAS_SYNC_SCRIPT' bash -s" <<'EOF'
set -euo pipefail
mkdir -p /usr/share/icons/hicolor/scalable/apps
mkdir -p /usr/local/share/applications
mkdir -p /home/duo/.local/share/icons/hicolor/scalable/apps
mkdir -p /home/duo/.local/share/applications

install_desktop_safe() {
    local src="$1"
    local app="$2"
    install -m 0644 "$src" "/usr/local/share/applications/${app}.desktop"
    local user_file="/home/duo/.local/share/applications/${app}.desktop"
    if [ -f "$user_file" ] && grep -q '^X-DuoSetup-Managed=true' "$user_file"; then
        # Preserve DuoSetup's NoDisplay visibility toggle across redeploys.
        return 0
    fi
    install -o duo -g duo -m 0644 "$src" "$user_file"
}

install -m 0755 /tmp/duofin.new /usr/local/bin/duofin
install -m 0644 /tmp/duofin.svg.new /usr/share/icons/hicolor/scalable/apps/duofin.svg
install -o duo -g duo -m 0644 /tmp/duofin.svg.new /home/duo/.local/share/icons/hicolor/scalable/apps/duofin.svg
install_desktop_safe /tmp/duofin.desktop.new duofin
rm -f /tmp/duofin.new /tmp/duofin.svg.new /tmp/duofin.desktop.new

for app in ${INSTALLED_APPS:-}; do
    install -m 0755 "/tmp/$app.new" "/usr/local/bin/$app"
    install -m 0644 "/tmp/$app.svg.new" "/usr/share/icons/hicolor/scalable/apps/$app.svg"
    install -o duo -g duo -m 0644 "/tmp/$app.svg.new" "/home/duo/.local/share/icons/hicolor/scalable/apps/$app.svg"
    install_desktop_safe "/tmp/$app.desktop.new" "$app"
    rm -f "/tmp/$app.new" "/tmp/$app.svg.new" "/tmp/$app.desktop.new"
done

chown duo:duo /home/duo/.local/share/icons /home/duo/.local/share/icons/hicolor /home/duo/.local/share/icons/hicolor/scalable /home/duo/.local/share/icons/hicolor/scalable/apps 2>/dev/null || true

if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f /usr/share/icons/hicolor >/dev/null 2>&1 || true
    su - duo -s /bin/bash -c "gtk-update-icon-cache -f /home/duo/.local/share/icons/hicolor" >/dev/null 2>&1 || true
fi
su - duo -s /bin/bash -c "XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus XDG_CURRENT_DESKTOP=KDE XDG_MENU_PREFIX=plasma- kbuildsycoca6 --noincremental" >/dev/null 2>&1 || true

KWINRC="/home/duo/.config/kwinrulesrc"
if [ -f "$KWINRC" ]; then
    cp -a "$KWINRC" "${KWINRC}.bak-duofin"
fi

python3 - "$KWINRC" /tmp/duofin-kwin-rules.ini <<'PY'
import configparser, sys

kwin_path, rules_path = sys.argv[1], sys.argv[2]

class RawCaseConfig(configparser.RawConfigParser):
    def __init__(self, *args, **kwargs):
        kwargs.setdefault("strict", False)
        super().__init__(*args, **kwargs)
    def optionxform(self, optionstr):
        return optionstr

dst = RawCaseConfig(strict=False)
dst.read(kwin_path, encoding="utf-8")

src = RawCaseConfig(strict=False)
src.read(rules_path, encoding="utf-8")

if not dst.has_section("General"):
    dst.add_section("General")

existing = [r.strip() for r in dst.get("General", "rules", fallback="").split(",") if r.strip()]
for sec in src.sections():
    if sec not in existing:
        existing.append(sec)
    if dst.has_section(sec):
        dst.remove_section(sec)
    dst.add_section(sec)
    for k, v in src.items(sec):
        dst.set(sec, k, v)

dst.set("General", "count", str(len(existing)))
dst.set("General", "rules", ",".join(existing))

with open(kwin_path, "w", encoding="utf-8") as f:
    dst.write(f, space_around_delimiters=False)
PY

chown duo:duo "$KWINRC"
rm -f /tmp/duofin-kwin-rules.ini

if [ "${HAS_SYNC_SCRIPT:-0}" = "1" ]; then
    mkdir -p /usr/share/kwin/scripts/duo-sync-minimize/contents/code
    install -m 0644 /tmp/duo-sync-minimize.metadata.json /usr/share/kwin/scripts/duo-sync-minimize/metadata.json
    install -m 0644 /tmp/duo-sync-minimize.main.js /usr/share/kwin/scripts/duo-sync-minimize/contents/code/main.js
    rm -f /tmp/duo-sync-minimize.metadata.json /tmp/duo-sync-minimize.main.js

    python3 - /home/duo/.config/kwinrc <<'PY'
import configparser, sys

path = sys.argv[1]
class RawCaseConfig(configparser.RawConfigParser):
    def __init__(self, *args, **kwargs):
        kwargs.setdefault("strict", False)
        super().__init__(*args, **kwargs)
    def optionxform(self, optionstr):
        return optionstr

cfg = RawCaseConfig(strict=False)
cfg.read(path, encoding="utf-8")
if not cfg.has_section("Plugins"):
    cfg.add_section("Plugins")
cfg.set("Plugins", "duo-sync-minimizeEnabled", "true")
with open(path, "w", encoding="utf-8") as f:
    cfg.write(f, space_around_delimiters=False)
PY
    chown duo:duo /home/duo/.config/kwinrc
    chmod 0600 /home/duo/.config/kwinrc
    # Reload cleanly if already running so updated main.js takes effect immediately
    su - duo -s /bin/bash -c "XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus busctl --user call org.kde.KWin /Scripting org.kde.kwin.Scripting unloadScript s duo-sync-minimize" >/dev/null 2>&1 || true
fi

if su - duo -s /bin/bash -c "XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus busctl --user call org.kde.KWin /KWin org.kde.KWin reconfigure || XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus qdbus6 org.kde.KWin /KWin reconfigure" >/dev/null 2>&1; then
    echo "==> KWin rules & scripts reconfigured cleanly."
else
    echo "==> Warning: KWin session not active; rules will apply on next login."
fi
EOF

echo "==> Duo apps installed cleanly on $TARGET."
