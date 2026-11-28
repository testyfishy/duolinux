#!/bin/bash
# Pull the device's per-user config that must be reproducible into the repo.
set -euo pipefail
K=$HOME/.ssh/duo_key
HOST="${DUO_HOST:-root@10.55.0.1}"
REPO="$(cd "$(dirname "$0")/.." && pwd)/out/device-config"
scp -q -i "$K" -o StrictHostKeyChecking=no \
    "$HOST:/home/duo/.config/kwinrulesrc" "$REPO/kwinrulesrc"
echo "saved kwinrulesrc"
scp -q -i "$K" -o StrictHostKeyChecking=no \
    "$HOST:/home/duo/.local/share/applications/duo-tailscale.desktop" \
    "$REPO/duo-tailscale.desktop"
echo "saved duo-tailscale.desktop"
ls -l "$REPO/kwinrulesrc" "$REPO/duo-tailscale.desktop"
