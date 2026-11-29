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
    dpkg -s libmpv2 >/dev/null 2>&1 || {
        apt-get update && apt-get install -y --no-install-recommends libmpv2
    }
'

stage_kwin_rules="/tmp/duo-suite-kwin-rules.ini"
cat "$DUOFIN_DIR/packaging/kwin-rules.ini" > "$stage_kwin_rules"
echo "" >> "$stage_kwin_rules"

echo "==> Installing DuoFin (+ any built Duo suite apps)..."
scp "${SSH_OPTS[@]}" "$BUILD_DIR/duofin" "$TARGET:/tmp/duofin.new"
scp "${SSH_OPTS[@]}" "$DUOFIN_DIR/assets/duofin.svg" "$TARGET:/tmp/duofin.svg.new"
scp "${SSH_OPTS[@]}" "$DUOFIN_DIR/packaging/duofin.desktop" "$TARGET:/tmp/duofin.desktop.new"

HAS_DUOBOOKS=0
if [ -f "$BUILD_DIR/apps/duobooks/duobooks" ]; then
    HAS_DUOBOOKS=1
    scp "${SSH_OPTS[@]}" "$BUILD_DIR/apps/duobooks/duobooks" "$TARGET:/tmp/duobooks.new"
    scp "${SSH_OPTS[@]}" "$DUOFIN_DIR/apps/duobooks/assets/duobooks.svg" "$TARGET:/tmp/duobooks.svg.new"
    scp "${SSH_OPTS[@]}" "$DUOFIN_DIR/apps/duobooks/packaging/duobooks.desktop" "$TARGET:/tmp/duobooks.desktop.new"
    cat "$DUOFIN_DIR/apps/duobooks/packaging/kwin-rules.ini" >> "$stage_kwin_rules"
    echo "" >> "$stage_kwin_rules"
fi

HAS_DUOMANGA=0
if [ -f "$BUILD_DIR/apps/duomanga/duomanga" ]; then
    HAS_DUOMANGA=1
    scp "${SSH_OPTS[@]}" "$BUILD_DIR/apps/duomanga/duomanga" "$TARGET:/tmp/duomanga.new"
    scp "${SSH_OPTS[@]}" "$DUOFIN_DIR/apps/duomanga/assets/duomanga.svg" "$TARGET:/tmp/duomanga.svg.new"
    scp "${SSH_OPTS[@]}" "$DUOFIN_DIR/apps/duomanga/packaging/duomanga.desktop" "$TARGET:/tmp/duomanga.desktop.new"
    cat "$DUOFIN_DIR/apps/duomanga/packaging/kwin-rules.ini" >> "$stage_kwin_rules"
    echo "" >> "$stage_kwin_rules"
fi

scp "${SSH_OPTS[@]}" "$stage_kwin_rules" "$TARGET:/tmp/duofin-kwin-rules.ini"
rm -f "$stage_kwin_rules"

ssh "${SSH_OPTS[@]}" "$TARGET" "HAS_DUOBOOKS=$HAS_DUOBOOKS HAS_DUOMANGA=$HAS_DUOMANGA bash -s" <<'EOF'
set -euo pipefail
mkdir -p /usr/share/icons/hicolor/scalable/apps
mkdir -p /home/duo/.local/share/icons/hicolor/scalable/apps
mkdir -p /home/duo/.local/share/applications

install -m 0755 /tmp/duofin.new /usr/local/bin/duofin
install -m 0644 /tmp/duofin.svg.new /usr/share/icons/hicolor/scalable/apps/duofin.svg
install -o duo -g duo -m 0644 /tmp/duofin.svg.new /home/duo/.local/share/icons/hicolor/scalable/apps/duofin.svg
install -o duo -g duo -m 0644 /tmp/duofin.desktop.new /home/duo/.local/share/applications/duofin.desktop

if [ "${HAS_DUOBOOKS:-0}" -eq 1 ]; then
    install -m 0755 /tmp/duobooks.new /usr/local/bin/duobooks
    install -m 0644 /tmp/duobooks.svg.new /usr/share/icons/hicolor/scalable/apps/duobooks.svg
    install -o duo -g duo -m 0644 /tmp/duobooks.svg.new /home/duo/.local/share/icons/hicolor/scalable/apps/duobooks.svg
    install -o duo -g duo -m 0644 /tmp/duobooks.desktop.new /home/duo/.local/share/applications/duobooks.desktop
fi

if [ "${HAS_DUOMANGA:-0}" -eq 1 ]; then
    install -m 0755 /tmp/duomanga.new /usr/local/bin/duomanga
    install -m 0644 /tmp/duomanga.svg.new /usr/share/icons/hicolor/scalable/apps/duomanga.svg
    install -o duo -g duo -m 0644 /tmp/duomanga.svg.new /home/duo/.local/share/icons/hicolor/scalable/apps/duomanga.svg
    install -o duo -g duo -m 0644 /tmp/duomanga.desktop.new /home/duo/.local/share/applications/duomanga.desktop
fi

chown duo:duo /home/duo/.local/share/icons /home/duo/.local/share/icons/hicolor /home/duo/.local/share/icons/hicolor/scalable /home/duo/.local/share/icons/hicolor/scalable/apps 2>/dev/null || true

if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f /usr/share/icons/hicolor >/dev/null 2>&1 || true
fi
su - duo -s /bin/bash -c "XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus kbuildsycoca6 --noincremental" >/dev/null 2>&1 || true

KWINRC="/home/duo/.config/kwinrulesrc"
if [ -f "$KWINRC" ]; then
    cp -a "$KWINRC" "${KWINRC}.bak-duofin"
fi

python3 - "$KWINRC" /tmp/duofin-kwin-rules.ini <<'PY'
import configparser, sys

kwin_path, rules_path = sys.argv[1], sys.argv[2]

class RawCaseConfig(configparser.RawConfigParser):
    def optionxform(self, optionstr):
        return optionstr

dst = RawCaseConfig()
dst.read(kwin_path, encoding="utf-8")

src = RawCaseConfig()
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
rm -f /tmp/duofin.new /tmp/duofin.svg.new /tmp/duofin.desktop.new \
      /tmp/duobooks.new /tmp/duobooks.svg.new /tmp/duobooks.desktop.new \
      /tmp/duomanga.new /tmp/duomanga.svg.new /tmp/duomanga.desktop.new \
      /tmp/duofin-kwin-rules.ini

if su - duo -s /bin/bash -c "XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus busctl --user call org.kde.KWin /KWin org.kde.KWin reconfigure || XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus qdbus6 org.kde.KWin /KWin reconfigure" >/dev/null 2>&1; then
    echo "==> KWin rules reconfigured cleanly."
else
    echo "==> Warning: KWin session not active; rules will apply on next login."
fi
EOF

echo "==> Duo apps installed cleanly on $TARGET."
