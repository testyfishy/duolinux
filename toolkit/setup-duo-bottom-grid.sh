#!/usr/bin/env bash
# Configure the Retroid Pocket Duo Lite bottom screen (DP-1, Containment 2)
# as a rearrangeable, touch-friendly icon grid showing all DUO suite applications
# via KIO desktop:/ (clean app names without .desktop suffixes), while keeping
# the top screen (DSI-1, Containment 1) clean (org.kde.desktopcontainment).

set -euo pipefail

GRID_DIR="${HOME}/Desktop"
APPLET_RC="${HOME}/.config/plasma-org.kde.plasma.desktop-appletsrc"
LOCAL_APPS="${HOME}/.local/share/applications"
SYS_APPS="/usr/share/applications"

mkdir -p "${GRID_DIR}"

DUO_LAUNCHERS=(
    "${LOCAL_APPS}/duofin.desktop"
    "${LOCAL_APPS}/duobooks.desktop"
    "${LOCAL_APPS}/duomanga.desktop"
    "${LOCAL_APPS}/duoread.desktop"
    "${LOCAL_APPS}/duotube.desktop"
    "${LOCAL_APPS}/duospot.desktop"
    "${LOCAL_APPS}/duoguac.desktop"
    "${LOCAL_APPS}/duosetup.desktop"
    "${SYS_APPS}/duo-controller.desktop"
)

echo "==> Populating ${GRID_DIR} with DUO suite launchers..."
for src in "${DUO_LAUNCHERS[@]}"; do
    if [[ -f "${src}" ]]; then
        base="$(basename "${src}")"
        install -m 0755 "${src}" "${GRID_DIR}/${base}"
    fi
done
rm -rf "${HOME}/.local/share/duo-bottom-grid"

echo "==> Updating Plasma containments (DSI-1 clean desktop, DP-1 desktop:/ icon grid)..."
WAS_ACTIVE=0
if systemctl --user is-active --quiet plasma-plasmashell.service 2>/dev/null; then
    WAS_ACTIVE=1
    systemctl --user stop plasma-plasmashell.service
    sleep 0.6
fi

python3 - "${APPLET_RC}" << 'PY'
import sys, re, os

rc_path = sys.argv[1]
with open(rc_path, "r", encoding="utf-8") as f:
    raw = f.read()

blocks = raw.split("\n\n")
top_cid = None
bottom_cid = None
for b in blocks:
    lines = b.splitlines()
    if not lines:
        continue
    m = re.match(r"^\[Containments\]\[(\d+)\]$", lines[0].strip())
    if not m:
        continue
    cid = m.group(1)
    if "lastScreen=0" in lines and ("plugin=org.kde.plasma.folder" in lines or "plugin=org.kde.desktopcontainment" in lines):
        top_cid = cid
    elif "lastScreen=1" in lines and ("plugin=org.kde.plasma.folder" in lines or "plugin=org.kde.desktopcontainment" in lines):
        bottom_cid = cid

if not bottom_cid:
    print("ERROR: Could not find lastScreen=1 desktop containment!", file=sys.stderr)
    sys.exit(1)

print(f"Configured DSI-1 Containment [{top_cid}] (clean) & DP-1 Containment [{bottom_cid}] -> desktop:/")

top_hdr = f"[Containments][{top_cid}]" if top_cid else None
bot_hdr = f"[Containments][{bottom_cid}]"
bot_gen = f"[Containments][{bottom_cid}][General]"

desired = {
    "url": "desktop:/",
    "iconSize": "4",          # 64x64 logical (102x102 physical @ 1.6x) -> large touch tiles
    "arrangement": "0",       # Left-to-right rows
    "sortMode": "-1",         # Manual / Unsorted so drag-and-drop rearrangement persists
    "locked": "false",        # Freely rearrangeable
    "selectionMarkers": "false",
    "popups": "false",
    "labelWidth": "1",
    "textLines": "2",
    "viewMode": "0",
}

found_gen = False
new_blocks = []
for b in blocks:
    lines = b.splitlines()
    if not lines:
        continue
    hdr = lines[0].strip()
    if top_hdr and hdr == top_hdr:
        lines = [
            "plugin=org.kde.desktopcontainment" if l == "plugin=org.kde.plasma.folder" else l
            for l in lines
        ]
        new_blocks.append("\n".join(lines))
    elif hdr == bot_hdr:
        lines = [
            "plugin=org.kde.plasma.folder" if l == "plugin=org.kde.desktopcontainment" else l
            for l in lines
        ]
        new_blocks.append("\n".join(lines))
    elif hdr == bot_gen:
        found_gen = True
        kv = {}
        order = []
        for l in lines[1:]:
            if "=" in l:
                k, v = l.split("=", 1)
                kv[k] = v
                order.append(k)
        if kv.get("url") != desired["url"]:
            # Clean default 2-row grid order (5 on row 0, 4 on row 1)
            kv["positions"] = (
                '{"800x600":["2","5",'
                '"desktop:/duofin.desktop","0","0",'
                '"desktop:/duotube.desktop","0","1",'
                '"desktop:/duospot.desktop","0","2",'
                '"desktop:/duobooks.desktop","0","3",'
                '"desktop:/duomanga.desktop","0","4",'
                '"desktop:/duoread.desktop","1","0",'
                '"desktop:/duoguac.desktop","1","1",'
                '"desktop:/duosetup.desktop","1","2",'
                '"desktop:/duo-controller.desktop","1","3"]}'
            )
            if "positions" not in order:
                order.append("positions")
        for k, v in desired.items():
            if k not in kv:
                order.append(k)
            kv[k] = v
        rebuilt = [bot_gen] + [f"{k}={kv[k]}" for k in order]
        new_blocks.append("\n".join(rebuilt))
    else:
        new_blocks.append(b)

if not found_gen:
    rebuilt = [bot_gen] + [f"{k}={v}" for k, v in desired.items()]
    new_blocks.append("\n".join(rebuilt))

tmp_path = rc_path + ".tmp"
with open(tmp_path, "w", encoding="utf-8") as f:
    f.write("\n\n".join(new_blocks))
os.replace(tmp_path, rc_path)
PY

if [[ "${WAS_ACTIVE}" -eq 1 ]]; then
    systemctl --user start plasma-plasmashell.service
    sleep 3.0
    systemctl --user is-active plasma-plasmashell.service
fi
echo "==> Done! Clean DUO suite icon grid active on DP-1."
