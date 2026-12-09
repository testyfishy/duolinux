#!/usr/bin/env bash
# DuoRetroid Recompiled Ports — Upstream Release Drift Watcher
# Checks pinned tags in ports/*/upstream.lock against GitHub Releases API.
# Exit codes: 0 = up-to-date, 2 = upstream update available, 1 = error
#
# NOTE (r36s latest-tag quirk):
#   On manuelpllull/nfsu2-recompiled-r36s, GitHub's /releases/latest may point to a
#   skeleton "pr6" release zip that contains NO ARM64 binaries. This watcher inspects
#   /releases (all releases + asset sizes) and flags skeleton releases cleanly instead
#   of suggesting a broken downgrade/upgrade!

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PORTS_DIR="${PORTS_DIR:-$(cd "$SCRIPT_DIR/.." && pwd)/ports}"
JSON_OUT=0

for arg in "$@"; do
    case "$arg" in
        --json) JSON_OUT=1 ;;
        --ports-dir=*) PORTS_DIR="${arg#*=}" ;;
        -h|--help)
            echo "Usage: $0 [--json] [--ports-dir=PATH]"
            exit 0
            ;;
        *)
            echo "Unknown argument: $arg" >&2
            exit 1
            ;;
    esac
done

if ! command -v curl >/dev/null 2>&1 || ! command -v python3 >/dev/null 2>&1; then
    echo "ERROR: curl and python3 are required." >&2
    exit 1
fi

python3 - "$PORTS_DIR" "$JSON_OUT" <<'PY'
import glob
import json
import os
import sys
import urllib.request
import urllib.error

ports_dir = sys.argv[1]
json_out = sys.argv[2] == "1"

lock_files = sorted(glob.glob(os.path.join(ports_dir, "*", "upstream.lock")))
if not lock_files:
    print(f"ERROR: No upstream.lock files found under {ports_dir}", file=sys.stderr)
    sys.exit(1)

def parse_lock(path):
    data = {}
    with open(path, "r", encoding="utf-8") as f:
        for raw in f:
            line = raw.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            k, v = line.split("=", 1)
            data[k.strip()] = v.strip()
    return data

def gh_get(url):
    req = urllib.request.Request(
        url,
        headers={
            "Accept": "application/vnd.github+json",
            "User-Agent": "DuoRetroid-UpstreamWatcher/1.0",
        },
    )
    token = os.environ.get("GITHUB_TOKEN") or os.environ.get("GH_TOKEN")
    if token:
        req.add_header("Authorization", f"Bearer {token}")
    with urllib.request.urlopen(req, timeout=15) as resp:
        return json.loads(resp.read().decode("utf-8"))

results = []
drift_found = False
had_error = False

for lf in lock_files:
    cfg = parse_lock(lf)
    slug = cfg.get("port_slug") or os.path.basename(os.path.dirname(lf))
    checks = []
    if cfg.get("r36s_repo") and cfg.get("r36s_tag"):
        checks.append(("r36s", cfg["r36s_repo"], cfg["r36s_tag"], True))
    if cfg.get("android_repo") and cfg.get("android_tag"):
        checks.append(("android", cfg["android_repo"], cfg["android_tag"], False))

    for kind, repo, pinned, check_binary_assets in checks:
        entry = {
            "port": slug,
            "kind": kind,
            "repo": repo,
            "pinned": pinned,
            "latest_tag": None,
            "best_binary_tag": None,
            "status": "ok",
            "notes": [],
        }
        try:
            releases = gh_get(f"https://api.github.com/repos/{repo}/releases?per_page=15")
            latest = None
            try:
                latest = gh_get(f"https://api.github.com/repos/{repo}/releases/latest")
            except urllib.error.HTTPError:
                latest = releases[0] if releases else None

            latest_tag = (latest or {}).get("tag_name")
            entry["latest_tag"] = latest_tag

            if check_binary_assets:
                # Guard against r36s latest-tag quirk (skeleton pr6 zip with no ARM64 binaries, <10 MiB)
                latest_assets = (latest or {}).get("assets", [])
                latest_max_sz = max((a.get("size", 0) for a in latest_assets), default=0)
                if latest_tag and latest_max_sz < 10 * 1024 * 1024:
                    entry["notes"].append(
                        f"QUIRK: GitHub latest tag '{latest_tag}' has max asset {latest_max_sz} B (<10 MiB, skeleton/no binaries) — ignored as broken latest!"
                    )
                best_bin_tag = None
                for rel in releases:
                    if rel.get("draft"):
                        continue
                    assets = rel.get("assets", [])
                    has_real_zip = any(
                        a.get("name", "").lower().endswith(".zip") and a.get("size", 0) >= 20 * 1024 * 1024
                        for a in assets
                    )
                    if has_real_zip:
                        best_bin_tag = rel.get("tag_name")
                        break
                entry["best_binary_tag"] = best_bin_tag or pinned
                if best_bin_tag and best_bin_tag != pinned:
                    entry["status"] = "update_available"
                    drift_found = True
                else:
                    entry["status"] = "up_to_date"
            else:
                entry["best_binary_tag"] = latest_tag
                if latest_tag and latest_tag != pinned:
                    entry["status"] = "update_available"
                    drift_found = True
                else:
                    entry["status"] = "up_to_date"
        except Exception as exc:
            entry["status"] = "error"
            entry["notes"].append(str(exc))
            had_error = True
        results.append(entry)

if json_out:
    print(json.dumps({"results": results, "drift": drift_found}, indent=2))
else:
    for r in results:
        tag_cmp = r["best_binary_tag"] or r["latest_tag"] or "?"
        print(f"[{r['status'].upper():16}] {r['port']}/{r['kind']} ({r['repo']}): pinned={r['pinned']} target={tag_cmp} github_latest={r['latest_tag']}")
        for note in r["notes"]:
            print(f"    -> {note}")

if had_error:
    sys.exit(1)
sys.exit(2 if drift_found else 0)
PY
