#!/usr/bin/env python3
"""DuoTube persistent upstream-tracked YouTube backend worker.

Incorporates proven upstream open-source YouTube backend patterns while keeping
DuoTube's dual-screen C++/Qt6 UI completely decoupled from YouTube churn:

  1. yt-dlp + EJS + persistent hot V8 Deno solver daemon (compiles each YouTube
     base.js player ONCE and caches preprocessed_player on disk, reducing JS
     challenge solving from ~4,700 ms/video to ~4 ms/video).
  2. Warm reusable YoutubeDL pool + HLS manifest skip for sub-second uncached
     resolves (~1.1-1.5 s) + non-blocking background speculative prefetch cache
     (< 2 ms cache hit -> millisecond-class instant playback!).
  3. SmartTube-style InnerTube player_client fallback ladder (default -> tv,mweb ->
     android_vr -> web_safari) when a single client profile hits 403 / SABR / bot-check.
  4. Persistent line-delimited JSON-RPC over stdin/stdout (eliminates Python/yt-dlp
     cold start on every click; sleeps at 0.0% CPU between requests).
"""

from __future__ import annotations

import collections
import json
import os
import queue
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path
from typing import Any

UPSTREAM_YTDLP_RELEASE_URL = "https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp"
DEFAULT_CLIENT_LADDER = ["default", "tv,mweb", "android_vr", "web_safari"]
RESOLVE_CACHE_TTL_SEC = 1800.0  # 30 minutes (YouTube URLs valid ~6 hours)
RESOLVE_CACHE_MAX = 64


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
    """Find best available JIT EJS JS runtime: Deno >= 2.0 preferred (native V8 JIT), then Bun, then Node."""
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


class HotDenoSolver:
    """Persistent V8 Deno daemon that compiles each YouTube player JS once and solves n/sig in ~4 ms."""

    def __init__(self, deno_path: str) -> None:
        self.deno_path = deno_path
        self._lock = threading.Lock()
        self._proc: subprocess.Popen[str] | None = None
        self._script_path: str = ""
        self._hot_keys: set[str] = set()
        self._available = False

    def _ensure_started_locked(self) -> bool:
        if self._proc is not None and self._proc.poll() is None:
            return True
        self._hot_keys.clear()
        try:
            from yt_dlp_ejs.yt.solver import core as ejs_core, lib as ejs_lib  # type: ignore

            cache_dir = Path.home() / ".cache" / "yt-dlp"
            cache_dir.mkdir(parents=True, exist_ok=True)
            script_path = cache_dir / "duotube_hot_ejs_daemon.js"
            daemon_src = (
                f"{ejs_lib()}\n"
                "function require(name) {\n"
                "  const r = (lib?.lib ?? lib)[name];\n"
                "  if (!r) throw `Missing lib: ${name}`;\n"
                "  return r;\n"
                "}\n"
                'if (typeof structuredClone !== "function") {\n'
                "  globalThis.structuredClone = (x) => JSON.parse(JSON.stringify(x));\n"
                "}\n"
                f"{ejs_core()}\n"
                "const compiledByKey = new Map();\n"
                "function compilePreprocessed(code) {\n"
                "  const _result = { n: null, sig: null };\n"
                '  new Function("_result", code)(_result);\n'
                "  return _result;\n"
                "}\n"
                "const dec = new TextDecoder();\n"
                "const enc = new TextEncoder();\n"
                'let buf = "";\n'
                "const chunk = new Uint8Array(65536);\n"
                "while (true) {\n"
                "  const n = await Deno.stdin.read(chunk);\n"
                "  if (n === null) break;\n"
                "  buf += dec.decode(chunk.subarray(0, n), { stream: true });\n"
                "  let idx;\n"
                '  while ((idx = buf.indexOf("\\n")) >= 0) {\n'
                "    const line = buf.slice(0, idx).trim();\n"
                "    buf = buf.slice(idx + 1);\n"
                "    if (!line) continue;\n"
                "    try {\n"
                "      const req = JSON.parse(line);\n"
                "      let solvers = compiledByKey.get(req.key);\n"
                "      let preprocessedOut = null;\n"
                "      if (!solvers) {\n"
                "        if (req.preprocessed) {\n"
                "          solvers = compilePreprocessed(req.preprocessed);\n"
                "        } else {\n"
                '          const out = jsc.default({ type: "player", player: req.player, requests: [], output_preprocessed: true });\n'
                "          preprocessedOut = out.preprocessed_player;\n"
                "          solvers = compilePreprocessed(preprocessedOut);\n"
                "        }\n"
                "        compiledByKey.set(req.key, solvers);\n"
                "      }\n"
                "      const responses = [];\n"
                "      for (const r of (req.requests || [])) {\n"
                "        const fn = solvers[r.type];\n"
                "        if (!fn) {\n"
                '          responses.push({ type: "error", error: `No solver for ${r.type}` });\n'
                "        } else {\n"
                "          const data = {};\n"
                "          for (const c of r.challenges) data[c] = fn(c);\n"
                '          responses.push({ type: "result", data });\n'
                "        }\n"
                "      }\n"
                '      await Deno.stdout.write(enc.encode(JSON.stringify({ type: "result", responses, preprocessed_player: preprocessedOut }) + "\\n"));\n'
                "    } catch (err) {\n"
                '      await Deno.stdout.write(enc.encode(JSON.stringify({ type: "error", error: String(err) }) + "\\n"));\n'
                "    }\n"
                "  }\n"
                "}\n"
            )
            script_path.write_text(daemon_src, encoding="utf-8")
            self._script_path = str(script_path)
            self._proc = subprocess.Popen(
                [
                    self.deno_path,
                    "run",
                    "--no-prompt",
                    "--no-remote",
                    "--no-lock",
                    "--node-modules-dir=none",
                    "--no-config",
                    self._script_path,
                ],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                text=True,
                encoding="utf-8",
            )
            self._available = True
            return True
        except Exception:  # noqa: BLE001
            self._proc = None
            self._available = False
            return False

    def _player_cache_file(self) -> Path:
        return Path.home() / ".cache" / "yt-dlp" / "duotube_hot_player_cache.json"

    def _load_disk_preprocessed(self, key: str) -> str | None:
        try:
            fp = self._player_cache_file()
            if not fp.is_file():
                return None
            obj = json.loads(fp.read_text(encoding="utf-8"))
            if isinstance(obj, dict):
                val = obj.get(key)
                if isinstance(val, str) and len(val) > 500:
                    return val
        except Exception:  # noqa: BLE001
            pass
        return None

    def _save_disk_preprocessed(self, key: str, code: str) -> None:
        if not key or not code or len(code) < 500:
            return
        try:
            fp = self._player_cache_file()
            fp.parent.mkdir(parents=True, exist_ok=True)
            obj: dict[str, str] = {}
            if fp.is_file():
                try:
                    loaded = json.loads(fp.read_text(encoding="utf-8"))
                    if isinstance(loaded, dict):
                        obj = {str(k): str(v) for k, v in loaded.items() if isinstance(v, str)}
                except Exception:  # noqa: BLE001
                    obj = {}
            obj.pop(key, None)
            obj[key] = code
            # Keep the 4 most recent YouTube player bundles on disk
            while len(obj) > 4:
                oldest = next(iter(obj))
                obj.pop(oldest, None)
            tmp = fp.with_suffix(".tmp")
            tmp.write_text(json.dumps(obj), encoding="utf-8")
            os.replace(tmp, fp)
        except Exception:  # noqa: BLE001
            pass

    def warmup_from_disk(self) -> int:
        """Pre-compile cached YouTube player bundle(s) into V8 on startup (~80 ms)."""
        warmed = 0
        try:
            fp = self._player_cache_file()
            if not fp.is_file():
                return 0
            obj = json.loads(fp.read_text(encoding="utf-8"))
            if not isinstance(obj, dict):
                return 0
            # Warm the most recently saved player bundle(s)
            items = list(obj.items())[-2:]
            for key, code in items:
                if isinstance(key, str) and isinstance(code, str) and len(code) > 500:
                    resp = self.solve(key, [], preprocessed=code)
                    if resp and resp.get("type") == "result":
                        warmed += 1
        except Exception:  # noqa: BLE001
            pass
        return warmed

    def solve(
        self,
        key: str,
        json_reqs: list[dict[str, Any]],
        *,
        preprocessed: str | None = None,
        player_code: str | None = None,
    ) -> dict[str, Any] | None:
        with self._lock:
            if not self._ensure_started_locked() or self._proc is None:
                return None
            rpc: dict[str, Any] = {"key": key, "requests": json_reqs}
            if key not in self._hot_keys:
                if not preprocessed:
                    preprocessed = self._load_disk_preprocessed(key)
                if preprocessed:
                    rpc["preprocessed"] = preprocessed
                elif player_code:
                    rpc["player"] = player_code
                else:
                    return None
            try:
                assert self._proc.stdin is not None and self._proc.stdout is not None
                self._proc.stdin.write(json.dumps(rpc) + "\n")
                self._proc.stdin.flush()
                line = self._proc.stdout.readline()
                if not line:
                    self._proc = None
                    self._hot_keys.clear()
                    return None
                resp = json.loads(line)
                if resp.get("type") == "result":
                    self._hot_keys.add(key)
                    if resp.get("preprocessed_player"):
                        self._save_disk_preprocessed(key, str(resp["preprocessed_player"]))
                return resp
            except Exception:  # noqa: BLE001
                try:
                    self._proc.kill()
                except Exception:  # noqa: BLE001
                    pass
                self._proc = None
                self._hot_keys.clear()
                return None

    def is_hot(self, key: str) -> bool:
        with self._lock:
            return key in self._hot_keys

    def close(self) -> None:
        with self._lock:
            if self._proc is not None:
                try:
                    self._proc.terminate()
                except Exception:  # noqa: BLE001
                    pass
                self._proc = None
            self._hot_keys.clear()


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
        self.hot_deno: HotDenoSolver | None = None
        self._install_hot_deno_hook()

        # Thread-safe resolve cache + in-flight deduplication + persistent YoutubeDL pools
        self._cache_lock = threading.Lock()
        self._resolve_cache: collections.OrderedDict[tuple[Any, ...], tuple[float, dict[str, Any]]] = collections.OrderedDict()
        self._inflight: dict[tuple[Any, ...], threading.Event] = {}
        self._fg_ydl_pool: dict[tuple[Any, ...], Any] = {}
        self._bg_ydl_pool: dict[tuple[Any, ...], Any] = {}

        # Background speculative prefetch queue (never blocks foreground clicks!)
        self._prefetch_q: queue.Queue[dict[str, Any]] = queue.Queue(maxsize=32)
        self._prefetch_thread = threading.Thread(target=self._prefetch_loop, daemon=True)
        self._prefetch_thread.start()

    def _install_hot_deno_hook(self) -> None:
        if self.yt_dlp is None or self.js_runtime_name != "deno" or not self.js_runtime_path:
            return
        try:
            from yt_dlp.extractor.youtube.jsc._builtin import deno as deno_prov  # type: ignore
            from yt_dlp.extractor.youtube.jsc.provider import (  # type: ignore
                JsChallengeProviderResponse,
                JsChallengeResponse,
                JsChallengeType,
                NChallengeOutput,
                SigChallengeOutput,
            )

            solver = HotDenoSolver(self.js_runtime_path)
            self.hot_deno = solver
            orig_bulk = deno_prov.DenoJCP._real_bulk_solve

            def fast_bulk_solve(jcp_self: Any, requests: list[Any]):
                grouped: dict[str, list[Any]] = collections.defaultdict(list)
                for req in requests:
                    grouped[req.input.player_url].append(req)

                for player_url, reqs in grouped.items():
                    json_reqs = [{"type": r.type.value, "challenges": r.input.challenges} for r in reqs]
                    preprocessed: str | None = None
                    player_code: str | None = None
                    if not solver.is_hot(player_url):
                        preprocessed = solver._load_disk_preprocessed(player_url)
                        if not preprocessed and getattr(jcp_self, "_ENABLE_PREPROCESSED_PLAYER_CACHE", True):
                            preprocessed = jcp_self.ie.cache.load(jcp_self._CACHE_SECTION, f"player:{player_url}")
                        if not preprocessed:
                            vid = next((r.video_id for r in reqs), None)
                            player_code = jcp_self._get_player(vid, player_url)

                    resp = solver.solve(
                        player_url,
                        json_reqs,
                        preprocessed=preprocessed,
                        player_code=player_code,
                    )
                    if resp and resp.get("type") == "result":
                        if (
                            getattr(jcp_self, "_ENABLE_PREPROCESSED_PLAYER_CACHE", True)
                            and resp.get("preprocessed_player")
                        ):
                            jcp_self.ie.cache.store(
                                jcp_self._CACHE_SECTION,
                                f"player:{player_url}",
                                resp["preprocessed_player"],
                            )
                        for req_obj, res_obj in zip(reqs, resp.get("responses", [])):
                            if res_obj.get("type") == "result":
                                out = (
                                    NChallengeOutput(res_obj["data"])
                                    if req_obj.type is JsChallengeType.N
                                    else SigChallengeOutput(res_obj["data"])
                                )
                                yield JsChallengeProviderResponse(
                                    req_obj, JsChallengeResponse(req_obj.type, out)
                                )
                            else:
                                yield JsChallengeProviderResponse(
                                    req_obj, None, res_obj.get("error", "solve failed")
                                )
                    else:
                        yield from orig_bulk(jcp_self, reqs)

            deno_prov.DenoJCP._real_bulk_solve = fast_bulk_solve
        except Exception:  # noqa: BLE001
            self.hot_deno = None

    def _warmup_hot_deno_from_cache(self) -> None:
        """Pre-compile the most recent cached YouTube player into V8 on startup (~80 ms)."""
        if self.hot_deno is None:
            return
        try:
            self.hot_deno.warmup_from_disk()
        except Exception:  # noqa: BLE001
            pass

    def build_ydl_opts(
        self,
        *,
        flat: bool = False,
        playlist_end: int | None = None,
        fmt: str | None = None,
        player_client: str = "default",
        po_token_server: str = "",
        cookies_file: str = "",
        skip_hls: bool = False,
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
        yt_args: dict[str, list[str]] = {}
        if player_client and player_client != "default":
            clients = [c.strip() for c in player_client.split(",") if c.strip()]
            if clients:
                yt_args["player_client"] = clients
        if skip_hls:
            yt_args["skip"] = ["hls", "translated_subs"]
        if yt_args:
            extractor_args["youtube"] = yt_args

        if po_token_server and is_tcp_endpoint_reachable(po_token_server):
            extractor_args["youtubepot-bgutilhttp"] = {"base_url": [po_token_server]}

        if extractor_args:
            opts["extractor_args"] = extractor_args

        if self.js_runtime_name and self.js_runtime_path:
            ver = parse_version_tuple(self.ytdlp_version)
            if not ver or ver >= (2025, 9, 1):
                opts["js_runtimes"] = {self.js_runtime_name: {"path": self.js_runtime_path}}
                opts["remote_components"] = ["ejs:github"]

        return opts

    def _get_pooled_ydl(self, pool: dict[tuple[Any, ...], Any], opts_key: tuple[Any, ...], opts: dict[str, Any]) -> Any:
        ydl = pool.get(opts_key)
        if ydl is None:
            if len(pool) >= 4:
                oldest = next(iter(pool))
                try:
                    pool.pop(oldest).close()
                except Exception:  # noqa: BLE001
                    pass
            ydl = self.yt_dlp.YoutubeDL(opts)
            pool[opts_key] = ydl
        return ydl

    def _build_format_selector(self, audio_only: bool, max_h: int, allow_1080p60: bool, use_hw_sink: bool) -> str:
        audio_sel = (
            "bestaudio[acodec^=opus][asr=48000][protocol^=http]/"
            "bestaudio[acodec^=opus][protocol^=http]/"
            "bestaudio[acodec^=mp4a][protocol^=http]/"
            "bestaudio[ext=m4a][protocol^=http]/"
            "bestaudio[protocol^=http]/bestaudio"
        )
        if audio_only:
            return f"{audio_sel}/best"
        if max_h >= 1080 and not allow_1080p60:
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
            return f"({video_sel})+({audio_sel})/best[ext=mp4][height<=720]/best"
        if max_h >= 1080 and allow_1080p60:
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
            return f"({video_sel})+({audio_sel})/best[ext=mp4][height<=1080]/best"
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
        return f"({video_sel})+({audio_sel})/best[ext=mp4][height<={max_h}]/best"

    def _cache_get(self, key: tuple[Any, ...]) -> dict[str, Any] | None:
        now = time.monotonic()
        with self._cache_lock:
            entry = self._resolve_cache.get(key)
            if entry is None:
                return None
            exp, val = entry
            if now >= exp:
                self._resolve_cache.pop(key, None)
                return None
            self._resolve_cache.move_to_end(key)
            return dict(val)

    def _cache_put(self, key: tuple[Any, ...], val: dict[str, Any]) -> None:
        exp = time.monotonic() + RESOLVE_CACHE_TTL_SEC
        with self._cache_lock:
            self._resolve_cache[key] = (exp, dict(val))
            self._resolve_cache.move_to_end(key)
            while len(self._resolve_cache) > RESOLVE_CACHE_MAX:
                self._resolve_cache.popitem(last=False)

    def _prefetch_loop(self) -> None:
        # Warm V8 deno solver immediately on background thread (0 ms foreground wait)
        self._warmup_hot_deno_from_cache()
        while True:
            req = self._prefetch_q.get()
            try:
                self._do_resolve(req, pool=self._bg_ydl_pool, is_prefetch=True)
            except Exception:  # noqa: BLE001
                pass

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

    def handle_prefetch(self, req: dict[str, Any]) -> dict[str, Any]:
        if self.yt_dlp is None:
            return {"ok": False, "error": "yt-dlp unavailable"}
        vids = req.get("videoIds")
        if not isinstance(vids, list):
            vid = str(req.get("videoId") or "").strip()
            vids = [vid] if vid else []
        queued = 0
        for raw_vid in vids[:4]:
            vid = str(raw_vid or "").strip()
            if not vid:
                continue
            item = dict(req)
            item["videoId"] = vid
            item.pop("videoIds", None)
            try:
                self._prefetch_q.put_nowait(item)
                queued += 1
            except queue.Full:
                break
        return {"ok": True, "queued": queued}

    def handle_resolve(self, req: dict[str, Any]) -> dict[str, Any]:
        return self._do_resolve(req, pool=self._fg_ydl_pool, is_prefetch=False)

    def _do_resolve(self, req: dict[str, Any], *, pool: dict[tuple[Any, ...], Any], is_prefetch: bool) -> dict[str, Any]:
        if self.yt_dlp is None:
            return {"ok": False, "error": self.import_error or "yt-dlp Python module unavailable"}
        video_id = str(req.get("videoId") or "").strip()
        if not video_id:
            return {"ok": False, "error": "Missing videoId"}
        audio_only = bool(req.get("audioOnly", False))
        max_h = int(req.get("maxVideoHeight") or 1080)
        allow_1080p60 = bool(req.get("allow1080p60", False))
        use_hw_sink = bool(req.get("useHardwareSink", False))
        pot_url = str(req.get("poTokenServer") or "").strip()
        cookies = str(req.get("cookiesFile") or "").strip()
        ladder = req.get("playerClients")
        if not isinstance(ladder, list) or not ladder:
            ladder = list(DEFAULT_CLIENT_LADDER)

        cache_key = (video_id, audio_only, max_h, allow_1080p60, use_hw_sink, cookies)

        # 1. Instant RAM cache hit (< 1 ms!)
        cached = self._cache_get(cache_key)
        if cached is not None:
            return cached

        # 2. If another thread (e.g. background prefetch) is already resolving this exact video, await it!
        wait_ev: threading.Event | None = None
        own_ev: threading.Event | None = None
        with self._cache_lock:
            existing = self._inflight.get(cache_key)
            if existing is not None:
                if is_prefetch:
                    return {"ok": True, "skipped": True}
                wait_ev = existing
            else:
                own_ev = threading.Event()
                self._inflight[cache_key] = own_ev

        if wait_ev is not None:
            wait_ev.wait(timeout=20.0)
            cached2 = self._cache_get(cache_key)
            if cached2 is not None:
                return cached2
            # If the in-flight prefetch failed, fall through and resolve directly
            with self._cache_lock:
                own_ev = threading.Event()
                self._inflight[cache_key] = own_ev

        try:
            fmt = self._build_format_selector(audio_only, max_h, allow_1080p60, use_hw_sink)
            watch_url = video_id if "://" in video_id else f"https://www.youtube.com/watch?v={video_id}"
            last_err = "No playable stream extracted"

            # Only try first client during speculative prefetch to keep background light
            active_ladder = ladder[:1] if is_prefetch else ladder

            for client_spec in active_ladder:
                client_name = str(client_spec).strip() or "default"
                opts = self.build_ydl_opts(
                    flat=False,
                    fmt=fmt,
                    player_client=client_name,
                    po_token_server=pot_url,
                    cookies_file=cookies,
                    skip_hls=(client_name == "default"),
                )
                opts_key = (fmt, client_name, pot_url, cookies, client_name == "default")
                try:
                    ydl = self._get_pooled_ydl(pool, opts_key, opts)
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

                result = {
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
                self._cache_put(cache_key, result)
                return result

            return {"ok": False, "error": last_err}
        finally:
            if own_ev is not None:
                with self._cache_lock:
                    if self._inflight.get(cache_key) is own_ev:
                        self._inflight.pop(cache_key, None)
                own_ev.set()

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
        if op == "prefetch":
            return self.handle_prefetch(req)
        if op == "resolve":
            return self.handle_resolve(req)
        if op == "update_upstream":
            return self.handle_update_upstream(req)
        return {"ok": False, "error": f"Unknown op: {op}"}

    def close(self) -> None:
        if self.hot_deno is not None:
            self.hot_deno.close()


def main() -> int:
    engine = WorkerEngine()
    try:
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
    finally:
        engine.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
