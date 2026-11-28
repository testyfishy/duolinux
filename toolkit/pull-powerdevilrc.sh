#!/bin/bash
set -uo pipefail
K=$HOME/.ssh/duo_key
HOST="${DUO_HOST:-root@10.55.0.1}"
R="$(cd "$(dirname "$0")/.." && pwd)/out/device-config"
scp -q -i "$K" -o StrictHostKeyChecking=no \
    "$HOST:/home/duo/.config/powerdevilrc" "$R/powerdevilrc" \
    && echo "powerdevilrc saved"
ls -l "$R" | sed 's/^/  /'
