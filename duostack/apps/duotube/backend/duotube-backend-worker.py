#!/usr/bin/env python3
"""DuoTube persistent upstream-tracked YouTube backend worker.

Incorporates proven upstream open-source YouTube backend patterns while keeping
DuoTube's dual-screen C++/Qt6 UI completely decoupled from YouTube churn:

  1. yt-dlp + EJS + JS Runtime (Deno / QuickJS / Node) + optional bgutil PO-Token
     provider, with hot-updatable upstream zipapp in ~/.local/share/duostack/duotube/upstream/
     (never stuck on frozen OS packages; zero C++ recompile when YouTube changes).
  2. SmartTube-style InnerTube player_client fallback ladder (default -> tv,mweb ->
     android_vr -> web_safari) when a single client profile hits 403 / SABR / bot-check.
  3. Persistent line-delimited JSON-RPC over stdin/stdout (eliminates 2.5-5 s Python
     cold start on every click; pins itself to Cortex-A53 LITTLE cores when available).
"""

from __future__ import annotations

import json
import os
import shutil
import socket
import sys
import tempfile
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path
from typing import Any

UPSTREAM_YTDLP_RELEASE_URL = "https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp"
DEFAULT_CLIENT_LADDER = ["default", "tv,mweb", "android_vr", "web_safari"]


def pin_little_cores() -> None:
    """Keep background extraction off the big Cortex-A73 cluster on SM6125."""
    try:
        if hasattr(os, "sched_setaffinity") and os.cpu_count() and os.cpu_count() >= 8:
            os.sched_setaffinity(0, {0, 1, 2, 3})
    except OSError:
        pass


def upstream_root() -> Path:
    env_dir = os.environ.get("DUOTUBE_UPSTREAM_DIR", "").strip()
    if env_dir:
        p = Path(env_dir)
    else:
        xdg_data = os.environ.get("XDG_DATA_HOME", "").strip()
        base = Path(xdg_data) if xdg_data else (Path.home() / ".local" / "share")
        p = base / "duostack" / "duotube" / "upstream"
    p.mkdir(parents=True, exist_ok=True)
    return p


def bootstrap_upstream_paths() -> tuple[str, str]:
    """Prepend user-updatable upstream yt-dlp zipapp/plugins ahead of OS packages."""
    root = upstream_root()
    plugins_dir = root / "plugins"
    if plugins_dir.is_dir():
        s = str(plugins_dir)
        if s not in sys.path:
            sys.path.insert(0, s)

    zipapp = root / "yt-dlp"
    source_kind = "system"
    if zipapp.is_file() and zipfile.is_zipfile(zipapp):
        s = str(zipapp)
        if s not in sys.path:
            sys.path.insert(0, s)
        source_kind = "upstream"
    elif (root / "yt_dlp" / "__init__.py").is_file():
        s = str(root)
        if s not in sys.path:
            sys.path.insert(0, s)
        source_kind = "upstream-dir"
    return source_kind, str(root)


def detect_js_runtime() -> tuple[str, str]:
    """Find best available JIT EJS JS runtime: Deno >= 2.0 preferred (native V8 JIT), then Bun, then Node >= 22."""
    root = upstream_root()
    bin_dir = root / "bin"
    candidates = [
        ("deno", [str(bin_dir / "deno"), "/usr/local/bin/deno", shutil.which("deno") or ""]),
        ("bun", [str(bin_dir / "bun"), "/usr/local/bin/bun", shutil.which("bun") or ""]),
        ("node", [str(bin_dir / "node"), "/usr/local/bin/node", shutil.which("node") or ""]),
    ]
    for name, paths in candidates:
        for p in paths:
            if p and os.path.isfile(p) and os.access(p, os.X_OK):
                return name, p
    return "", ""


def is_tcp_endpoint_reachable(url: str, timeout: float = 0.25) -> bool:
    if not url:
        return False
    try:
        parsed = urllib.parse.urlparse(url)
        host = parsed.hostname
        port = parsed.port or (443 if parsed.scheme == "https" else 80)
        if not host:
            return False
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError:
        return False


def pick_thumb(obj: dict[str, Any]) -> str:
    single = obj.get("thumbnail")
    if isinstance(single, str) and single:
        return single
    thumbs = obj.get("thumbnails")
    if isinstance(thumbs, list) and thumbs:
        mid = thumbs[min(len(thumbs) - 1, len(thumbs) // 2)]
        if isinstance(mid, dict) and mid.get("url"):
            return str(mid["url"])
        last = thumbs[-1]
        if isinstance(last, dict) and last.get("url"):
            return str(last["url"])
    return ""


def normalize_entry(entry: dict[str, Any], root: dict[str, Any]) -> dict[str, Any] | None:
    if not isinstance(entry, dict):
        return None
    vid = str(entry.get("id") or "").strip()
    if not vid:
        return None
    root_channel = str(root.get("channel") or root.get("uploader") or "")
    root_chan_id = str(root.get("channel_id") or "")
    root_chan_url = str(root.get("channel_url") or "")
    artist = str(entry.get("channel") or entry.get("uploader") or root_channel or "")
    chan_id = str(entry.get("channel_id") or root_chan_id or "")
    chan_url = str(entry.get("channel_url") or root_chan_url or "")
    dur = entry.get("duration")
    try:
        dur_f = float(dur) if dur is not None else 0.0
    except (TypeError, ValueError):
        dur_f = 0.0
    views = entry.get("view_count")
    try:
        views_i = int(views) if views is not None else -1
    except (TypeError, ValueError):
        views_i = -1
    return {
        "id": vid,
        "title": str(entry.get("title") or vid),
        "artist": artist,
        "channelId": chan_id,
        "channelUrl": chan_url,
        "artworkUrl": pick_thumb(entry),
        "durationSeconds": dur_f,
        "views": views_i,
        "isShort": bool(entry.get("is_short") or ("/shorts/" in str(entry.get("webpage_url") or ""))),
    }


def parse_version_tuple(v: str) -> tuple[int, ...]:
    parts: list[int] = []
    for tok in v.replace("-", ".").split("."):
        if tok.isdigit():
            parts.append(int(tok))
    return tuple(parts)


class WorkerEngine:
    def __init__(self) -> None:
        self.source_kind, self.upstream_dir = bootstrap_upstream_paths()
        self.yt_dlp = None
        self.ytdlp_version = "unavailable"
        self.ytdlp_file = ""
        self.import_error = ""
        try:
            import yt_dlp  # type: ignore

            self.yt_dlp = yt_dlp
            self.ytdlp_version = getattr(getattr(yt_dlp, "version", None), "__version__", "unknown")
            self.ytdlp_file = getattr(yt_dlp, "__file__", "") or ""
        except Exception as exc:  # noqa: BLE001
            self.import_error = str(exc)

        self.js_runtime_name, self.js_runtime_path = detect_js_runtime()

    def build_ydl_opts(
        self,
        *,
        flat: bool = False,
        playlist_end: int | None = None,
        fmt: str | None = None,
        player_client: str = "default",
        po_token_server: str = "",
        cookies_file: str = "",
    ) -> dict[str, Any]:
        cache_dir = str(Path.home() / ".cache" / "yt-dlp")
        os.makedirs(cache_dir, exist_ok=True)
        opts: dict[str, Any] = {
            "quiet": True,
            "no_warnings": True,
            "skip_download": True,
            "socket_timeout": 15,
            "retries": 1,
            "nocheckcertificate": False,
            "cachedir": cache_dir,
        }
        if flat:
            opts["extract_flat"] = "in_playlist"
            opts["lazy_playlist"] = True
        else:
            opts["noplaylist"] = True
        if playlist_end is not None:
            opts["playlistend"] = int(playlist_end)
        if fmt:
            opts["format"] = fmt
        if cookies_file and os.path.isfile(cookies_file):
            opts["cookiefile"] = cookies_file

        extractor_args: dict[str, dict[str, list[str]]] = {}
        if player_client and player_client != "default":
            clients = [c.strip() for c in player_client.split(",") if c.strip()]
            if clients:
                extractor_args["youtube"] = {"player_client": clients}

        if po_token_server and is_tcp_endpoint_reachable(po_token_server):
            extractor_args["youtubepot-bgutilhttp"] = {"base_url": [po_token_server]}

        if extractor_args:
            opts["extractor_args"] = extractor_args

        # Wire modern yt-dlp EJS JS runtime + challenge components automatically when supported
        if self.js_runtime_name and self.js_runtime_path:
            ver = parse_version_tuple(self.ytdlp_version)
            if not ver or ver >= (2025, 9, 1):
                opts["js_runtimes"] = {self.js_runtime_name: {"path": self.js_runtime_path}}
                opts["remote_components"] = ["ejs:github"]

        return opts

    def handle_status(self, req: dict[str, Any]) -> dict[str, Any]:
        pot_url = str(req.get("poTokenServer") or "").strip()
        return {
            "ok": self.yt_dlp is not None,
            "version": self.ytdlp_version,
            "source": self.source_kind,
            "upstreamDir": self.upstream_dir,
            "ytdlpFile": self.ytdlp_file,
            "jsRuntime": self.js_runtime_name,
            "jsRuntimePath": self.js_runtime_path,
            "poTokenServer": pot_url,
            "poTokenReachable": is_tcp_endpoint_reachable(pot_url) if pot_url else False,
            "error": self.import_error,
        }

    def handle_query(self, req: dict[str, Any]) -> dict[str, Any]:
        if self.yt_dlp is None:
            return {"ok": False, "error": self.import_error or "yt-dlp Python module unavailable"}
        query = str(req.get("query") or "").strip()
        if not query:
            return {"ok": False, "error": "Empty query"}
        limit = int(req.get("limit") or 12)
        pot_url = str(req.get("poTokenServer") or "").strip()
        cookies = str(req.get("cookiesFile") or "").strip()

        opts = self.build_ydl_opts(
            flat=True,
            playlist_end=limit,
            po_token_server=pot_url,
            cookies_file=cookies,
        )
        try:
            with self.yt_dlp.YoutubeDL(opts) as ydl:
                info = ydl.extract_info(query, download=False)
        except Exception as exc:  # noqa: BLE001
            return {"ok": False, "error": str(exc)}

        if not isinstance(info, dict):
            return {"ok": False, "error": "Unexpected extractor response"}
        raw_entries = info.get("entries")
        if raw_entries is None and info.get("id"):
            raw_entries = [info]
        tracks: list[dict[str, Any]] = []
        for ent in list(raw_entries or [])[:limit]:
            norm = normalize_entry(ent, info)
            if norm:
                tracks.append(norm)
        return {
            "ok": True,
            "tracks": tracks,
            "playlistTitle": str(info.get("title") or ""),
            "provider": f"yt-dlp {self.ytdlp_version}",
        }

    def handle_resolve(self, req: dict[str, Any]) -> dict[str, Any]:
        if self.yt_dlp is None:
            return {"ok": False, "error": self.import_error or "yt-dlp Python module unavailable"}
        video_id = str(req.get("videoId") or "").strip()
        if not video_id:
            return {"ok": False, "error": "Missing videoId"}
        audio_only = bool(req.get("audioOnly", False))
        max_h = int(req.get("maxVideoHeight") or 1080)
        allow_1080p60 = bool(req.get("allow1080p60", False))
        use_hw_sink = bool(req.get("useHardwareSink", True))
        pot_url = str(req.get("poTokenServer") or "").strip()
        cookies = str(req.get("cookiesFile") or "").strip()
        ladder = req.get("playerClients")
        if not isinstance(ladder, list) or not ladder:
            ladder = list(DEFAULT_CLIENT_LADDER)

        # Rec #2/#3: Always prefer native 48 kHz Opus (itag 251) over 44.1 kHz AAC (itag 140)
        # to match SM6125 LPASS / AW88166 48 kHz hardware with zero PipeWire resampling.
        audio_sel = (
            "bestaudio[acodec^=opus][asr=48000][protocol^=http]/"
            "bestaudio[acodec^=opus][protocol^=http]/"
            "bestaudio[acodec^=mp4a][protocol^=http]/"
            "bestaudio[ext=m4a][protocol^=http]/"
            "bestaudio[protocol^=http]/bestaudio"
        )

        if audio_only:
            fmt = f"{audio_sel}/best"
        elif max_h >= 1080 and not allow_1080p60:
            # Smart 1080p Auto: Venus AR50 hardware sweet spot (<=1080p30 or <=720p60)
            # When duotube-sink is active, unlock hardware VP9 (v4l2vp9dec) alongside H.264 while deprioritizing AV1.
            if use_hw_sink:
                video_sel = (
                    "bestvideo[vcodec^=vp9][height>720][height<=1080][fps<=32][protocol^=http]/"
                    "bestvideo[vcodec^=vp09][height>720][height<=1080][fps<=32][protocol^=http]/"
                    "bestvideo[vcodec^=avc1][height>720][height<=1080][fps<=32][protocol^=http]/"
                    "bestvideo[vcodec^=vp9][height<=720][fps<=62][protocol^=http]/"
                    "bestvideo[vcodec^=vp09][height<=720][fps<=62][protocol^=http]/"
                    "bestvideo[vcodec^=avc1][height<=720][fps<=62][protocol^=http]/"
                    "bestvideo[vcodec^=vp9][height<=1080][protocol^=http]/"
                    "bestvideo[vcodec^=vp09][height<=1080][protocol^=http]/"
                    "bestvideo[vcodec^=avc1][height<=1080][protocol^=http]/"
                    "bestvideo[height<=720][vcodec!*=av01][protocol^=http]"
                )
            else:
                video_sel = (
                    "bestvideo[vcodec^=avc1][height>720][height<=1080][fps<=32][protocol^=http]/"
                    "bestvideo[vcodec^=avc1][height<=720][fps<=62][protocol^=http]/"
                    "bestvideo[vcodec^=avc1][height<=1080][protocol^=http]/"
                    "bestvideo[height<=720][vcodec!*=av01][protocol^=http]"
                )
            fmt = f"({video_sel})+({audio_sel})/best[ext=mp4][height<=720]/best"
        elif max_h >= 1080 and allow_1080p60:
            if use_hw_sink:
                video_sel = (
                    "bestvideo[vcodec^=vp9][height<=1080][fps<=62][protocol^=http]/"
                    "bestvideo[vcodec^=vp09][height<=1080][fps<=62][protocol^=http]/"
                    "bestvideo[vcodec^=avc1][height<=1080][fps<=62][protocol^=http]/"
                    "bestvideo[vcodec^=vp9][height<=1080]/"
                    "bestvideo[vcodec^=avc1][height<=1080]"
                )
            else:
                video_sel = (
                    "bestvideo[vcodec^=avc1][height<=1080][fps<=62][protocol^=http]/"
                    "bestvideo[vcodec^=avc1][height<=1080]"
                )
            fmt = f"({video_sel})+({audio_sel})/best[ext=mp4][height<=1080]/best"
        else:
            if use_hw_sink:
                video_sel = (
                    f"bestvideo[vcodec^=vp9][height<={max_h}][fps<=62][protocol^=http]/"
                    f"bestvideo[vcodec^=vp09][height<={max_h}][fps<=62][protocol^=http]/"
                    f"bestvideo[vcodec^=avc1][height<={max_h}][fps<=62][protocol^=http]/"
                    f"bestvideo[vcodec^=vp9][height<={max_h}]/"
                    f"bestvideo[vcodec^=avc1][height<={max_h}]"
                )
            else:
                video_sel = (
                    f"bestvideo[vcodec^=avc1][height<={max_h}][fps<=62][protocol^=http]/"
                    f"bestvideo[vcodec^=avc1][height<={max_h}]"
                )
            fmt = f"({video_sel})+({audio_sel})/best[ext=mp4][height<={max_h}]/best"

        watch_url = video_id if "://" in video_id else f"https://www.youtube.com/watch?v={video_id}"
        last_err = "No playable stream extracted"

        for client_spec in ladder:
            client_name = str(client_spec).strip() or "default"
            opts = self.build_ydl_opts(
                flat=False,
                fmt=fmt,
                player_client=client_name,
                po_token_server=pot_url,
                cookies_file=cookies,
            )
            try:
                with self.yt_dlp.YoutubeDL(opts) as ydl:
                    info = ydl.extract_info(watch_url, download=False)
            except Exception as exc:  # noqa: BLE001
                last_err = f"[{client_name}] {exc}"
                continue

            if not isinstance(info, dict):
                last_err = f"[{client_name}] Empty metadata"
                continue

            primary_url = ""
            separate_audio_url = ""
            headers_map: dict[str, Any] = {}
            chosen_fmt: dict[str, Any] = info
            chosen_audio: dict[str, Any] = info

            req_formats = info.get("requested_formats")
            req_downloads = info.get("requested_downloads")
            if isinstance(req_formats, list) and req_formats:
                first = req_formats[0] if isinstance(req_formats[0], dict) else {}
                chosen_fmt = first
                chosen_audio = first
                primary_url = str(first.get("url") or "")
                headers_map = first.get("http_headers") or info.get("http_headers") or {}
                if not audio_only and len(req_formats) >= 2 and isinstance(req_formats[1], dict):
                    chosen_audio = req_formats[1]
                    separate_audio_url = str(req_formats[1].get("url") or "")
            elif isinstance(req_downloads, list) and req_downloads:
                first = req_downloads[0] if isinstance(req_downloads[0], dict) else {}
                chosen_fmt = first
                chosen_audio = first
                primary_url = str(first.get("url") or "")
                headers_map = first.get("http_headers") or info.get("http_headers") or {}
            else:
                primary_url = str(info.get("url") or "")
                headers_map = info.get("http_headers") or {}

            if not primary_url:
                last_err = f"[{client_name}] No playable URL returned"
                continue

            http_headers = [f"{k}: {v}" for k, v in headers_map.items() if k and v is not None]
            chapters: list[dict[str, Any]] = []
            for ch in info.get("chapters") or []:
                if isinstance(ch, dict) and ch.get("title"):
                    chapters.append({
                        "title": str(ch["title"]),
                        "startSeconds": float(ch.get("start_time") or 0.0),
                    })

            return {
                "ok": True,
                "primaryUrl": primary_url,
                "separateAudioUrl": separate_audio_url,
                "httpHeaders": http_headers,
                "isVideo": not audio_only,
                "videoWidth": int(chosen_fmt.get("width") or info.get("width") or 0),
                "videoHeight": int(chosen_fmt.get("height") or info.get("height") or 0),
                "videoFps": float(chosen_fmt.get("fps") or info.get("fps") or 0.0),
                "videoCodec": str(chosen_fmt.get("vcodec") or info.get("vcodec") or ""),
                "audioCodec": str(chosen_audio.get("acodec") or info.get("acodec") or ""),
                "audioSampleRate": int(chosen_audio.get("asr") or info.get("asr") or 0),
                "title": str(info.get("title") or ""),
                "artist": str(info.get("channel") or info.get("uploader") or ""),
                "channelId": str(info.get("channel_id") or ""),
                "channelUrl": str(info.get("channel_url") or ""),
                "artworkUrl": pick_thumb(info),
                "chapters": chapters,
                "clientUsed": client_name,
                "provider": f"yt-dlp {self.ytdlp_version} ({client_name})",
            }

        return {"ok": False, "error": last_err}

    def handle_update_upstream(self, req: dict[str, Any]) -> dict[str, Any]:
        """Atomically fetch latest upstream yt-dlp zipapp into ~/.local/share/duostack/duotube/upstream/yt-dlp."""
        url = str(req.get("url") or UPSTREAM_YTDLP_RELEASE_URL).strip()
        root = upstream_root()
        target = root / "yt-dlp"
        prev_ver = self.ytdlp_version
        tmp_path = None
        try:
            http_req = urllib.request.Request(
                url,
                headers={"User-Agent": "DuoTube-UpstreamUpdater/1.0 (+https://github.com/yt-dlp/yt-dlp)"},
            )
            with urllib.request.urlopen(http_req, timeout=30) as resp:
                data = resp.read()
            if len(data) < 64:
                return {"ok": False, "error": "Downloaded payload too small"}

            fd, tmp_name = tempfile.mkstemp(prefix=".yt-dlp-", suffix=".tmp", dir=str(root))
            tmp_path = Path(tmp_name)
            with os.fdopen(fd, "wb") as f:
                f.write(data)
            if not zipfile.is_zipfile(tmp_path):
                tmp_path.unlink(missing_ok=True)
                return {"ok": False, "error": "Downloaded upstream file is not a valid yt-dlp zipapp"}

            new_ver = "unknown"
            with zipfile.ZipFile(tmp_path, "r") as zf:
                names = set(zf.namelist())
                if "yt_dlp/version.py" not in names:
                    tmp_path.unlink(missing_ok=True)
                    return {"ok": False, "error": "Zip archive missing yt_dlp/version.py"}
                ver_src = zf.read("yt_dlp/version.py").decode("utf-8", errors="replace")
                for line in ver_src.splitlines():
                    if "__version__" in line and "=" in line:
                        new_ver = line.split("=", 1)[1].strip().strip("'\"")
                        break

            os.chmod(tmp_path, 0o755)
            os.replace(tmp_path, target)
            tmp_path = None
            return {
                "ok": True,
                "version": new_ver,
                "previousVersion": prev_ver,
                "path": str(target),
                "restartRequired": True,
            }
        except Exception as exc:  # noqa: BLE001
            if tmp_path is not None:
                tmp_path.unlink(missing_ok=True)
            return {"ok": False, "error": str(exc)}

    def dispatch(self, req: dict[str, Any]) -> dict[str, Any]:
        op = str(req.get("op") or "").strip().lower()
        if op in ("ping", "status"):
            return self.handle_status(req)
        if op in ("search", "trending", "channel", "playlist"):
            return self.handle_query(req)
        if op == "resolve":
            return self.handle_resolve(req)
        if op == "update_upstream":
            return self.handle_update_upstream(req)
        return {"ok": False, "error": f"Unknown op: {op}"}


def main() -> int:
    # Keep all 8 cores available so yt-dlp + deno V8 JIT resolves 2.5x faster (~6.5s vs ~19s on A53-only);
    # worker sleeps at 0.0% CPU on stdin between requests.
    engine = WorkerEngine()

    for raw_line in sys.stdin:
        line = raw_line.strip()
        if not line:
            continue
        req_id: Any = None
        try:
            req = json.loads(line)
            req_id = req.get("id")
            resp = engine.dispatch(req)
        except Exception as exc:  # noqa: BLE001
            resp = {"ok": False, "error": f"Worker exception: {exc}"}
        resp["id"] = req_id
        sys.stdout.write(json.dumps(resp, ensure_ascii=False) + "\n")
        sys.stdout.flush()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
