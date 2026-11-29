#!/usr/bin/env python3
"""Faithful local Audiobookshelf mock server for end-to-end DuoBooks hardware testing."""

from __future__ import annotations

import argparse
import http.server
import json
import socketserver
import struct
import subprocess
import sys
import threading
import urllib.parse
import zlib
from pathlib import Path


def make_cover_png(width: int, height: int) -> bytes:
    rows = bytearray()
    for y in range(height):
        t = y / max(1, height - 1)
        r = int(245 * (1.0 - t) + 180 * t)
        g = int(158 * (1.0 - t) + 83 * t)
        b = int(11 * (1.0 - t) + 9 * t)
        rows.append(0)
        rows.extend(bytes((r, g, b)) * width)

    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(rows), 6))
        + chunk(b"IEND", b"")
    )


def ensure_assets(media_dir: Path) -> dict[str, Path]:
    media_dir.mkdir(parents=True, exist_ok=True)
    t0 = media_dir / "track0.m4a"
    t1 = media_dir / "track1.m4a"
    cov = media_dir / "cover.png"
    cov.write_bytes(make_cover_png(400, 400))

    if not t0.exists() or t0.stat().st_size < 2000:
        subprocess.run(
            [
                "ffmpeg", "-nostdin", "-y",
                "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000",
                "-t", "10", "-c:a", "aac", "-b:a", "96k", str(t0),
            ],
            check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        )
    if not t1.exists() or t1.stat().st_size < 2000:
        subprocess.run(
            [
                "ffmpeg", "-nostdin", "-y",
                "-f", "lavfi", "-i", "sine=frequency=660:sample_rate=48000",
                "-t", "10", "-c:a", "aac", "-b:a", "96k", str(t1),
            ],
            check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        )
    return {"t0": t0, "t1": t1, "cover": cov}


CHAPTERS = [
    {"id": 0, "title": "Chapter 1: Awakening", "start": 0.0, "end": 6.0},
    {"id": 1, "title": "Chapter 2: Journey", "start": 6.0, "end": 13.0},
    {"id": 2, "title": "Chapter 3: Arrival", "start": 13.0, "end": 20.0},
]


def make_tracks(item_id: str) -> list[dict]:
    return [
        {
            "index": 0,
            "ino": "101",
            "title": "Part 1",
            "duration": 10.0,
            "startOffset": 0.0,
            "mimeType": "audio/mp4",
            "contentUrl": f"/public/session/abs-sess-1/track/0?item={item_id}",
        },
        {
            "index": 1,
            "ino": "102",
            "title": "Part 2",
            "duration": 10.0,
            "startOffset": 10.0,
            "mimeType": "audio/mp4",
            "contentUrl": f"/public/session/abs-sess-1/track/1?item={item_id}",
        },
    ]


class AbsState:
    def __init__(self, assets: dict[str, Path]) -> None:
        self.assets = assets
        self.lock = threading.Lock()
        self.token = "abs-tok-1"
        self.bookmarks = [
            {"libraryItemId": "book-1", "title": "Saved Opening", "time": 2.0, "createdAt": 1700000000000}
        ]
        self.progress = {
            "book-1": {"id": "p1", "libraryItemId": "book-1", "duration": 20.0, "currentTime": 4.0, "progress": 0.2, "isFinished": False}
        }
        self.items = {
            "book-1": {
                "id": "book-1",
                "libraryId": "lib-books",
                "media": {
                    "metadata": {
                        "title": "The Dual Screen Odyssey",
                        "authorName": "A. Writer",
                        "narratorName": "N. Voice",
                        "seriesName": "Handheld Chronicles #1",
                        "description": "Two-track test audiobook spanning 20 seconds and three chapters for DuoBooks verification.",
                    },
                    "duration": 20.0,
                    "numAudioFiles": 2,
                    "coverPath": "/covers/book1.png",
                    "chapters": CHAPTERS,
                    "tracks": make_tracks("book-1"),
                },
                "userMediaProgress": self.progress["book-1"],
            },
            "book-2": {
                "id": "book-2",
                "libraryId": "lib-books",
                "media": {
                    "metadata": {
                        "title": "Silent Night Kernel",
                        "authorName": "B. Engineer",
                        "narratorName": "Studio Two",
                        "description": "Second library title verifying search and library switching.",
                    },
                    "duration": 20.0,
                    "numAudioFiles": 2,
                    "coverPath": "/covers/book2.png",
                    "chapters": CHAPTERS,
                    "tracks": make_tracks("book-2"),
                },
            },
        }
        self.audit: dict[str, object] = {
            "pinged": False,
            "bad_login_401": False,
            "logged_in": False,
            "authorized": False,
            "libraries_fetched": 0,
            "in_progress_fetched": 0,
            "search_queries": [],
            "covers_fetched": 0,
            "play_sessions": 0,
            "device_id_seen": "",
            "track0_hits": 0,
            "track1_hits": 0,
            "range_206_hits": 0,
            "sync_events": [],
            "close_events": [],
            "bookmarks_created": [],
            "bookmarks_deleted": [],
            "auth_failures": 0,
        }


class MockAbsHandler(http.server.BaseHTTPRequestHandler):
    server: "MockAbsServer"

    def log_message(self, format: str, *args) -> None:
        return

    def _send_json(self, code: int, obj: object) -> None:
        data = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _send_text(self, code: int, text: str) -> None:
        data = text.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _read_body(self) -> bytes:
        n = int(self.headers.get("Content-Length", "0") or "0")
        return self.rfile.read(n) if n > 0 else b""

    def _check_auth(self) -> bool:
        auth = self.headers.get("Authorization", "")
        if auth == f"Bearer {self.server.state.token}":
            return True
        with self.server.state.lock:
            self.server.state.audit["auth_failures"] += 1
        self._send_text(401, "Unauthorized")
        return False

    def _serve_range(self, fpath: Path, ctype: str) -> None:
        data = fpath.read_bytes()
        total = len(data)
        rng = self.headers.get("Range")
        if rng and rng.startswith("bytes="):
            spec = rng[6:].split(",")[0].strip()
            parts = spec.split("-")
            start = int(parts[0]) if parts[0] else 0
            end = int(parts[1]) if len(parts) > 1 and parts[1] else total - 1
            start = max(0, min(start, total - 1))
            end = max(start, min(end, total - 1))
            sl = data[start : end + 1]
            self.send_response(206)
            self.send_header("Content-Type", ctype)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Range", f"bytes {start}-{end}/{total}")
            self.send_header("Content-Length", str(len(sl)))
            self.end_headers()
            try:
                self.wfile.write(sl)
            except BrokenPipeError:
                pass
            with self.server.state.lock:
                self.server.state.audit["range_206_hits"] += 1
        else:
            self.send_response(200)
            self.send_header("Content-Type", ctype)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Length", str(total))
            self.end_headers()
            try:
                self.wfile.write(data)
            except BrokenPipeError:
                pass

    def do_GET(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        query = urllib.parse.parse_qs(parsed.query)
        st = self.server.state

        if path == "/__test/audit":
            with st.lock:
                self._send_json(200, st.audit)
            return

        if path == "/ping":
            with st.lock:
                st.audit["pinged"] = True
            self._send_json(200, {"success": True})
            return

        if not self._check_auth():
            return

        if path == "/api/libraries":
            with st.lock:
                st.audit["libraries_fetched"] += 1
            self._send_json(200, {
                "libraries": [
                    {"id": "lib-books", "name": "Audiobooks", "mediaType": "book"},
                    {"id": "lib-pod", "name": "Podcasts", "mediaType": "podcast"},
                ]
            })
            return

        if path == "/api/me/items-in-progress":
            with st.lock:
                st.audit["in_progress_fetched"] += 1
            self._send_json(200, {"libraryItems": [st.items["book-1"]]})
            return

        if path == "/api/libraries/lib-books/items":
            self._send_json(200, {"results": [st.items["book-1"], st.items["book-2"]], "total": 2})
            return

        if path == "/api/libraries/lib-pod/items":
            self._send_json(200, {"results": [], "total": 0})
            return

        if path.startswith("/api/libraries/") and path.endswith("/search"):
            q = (query.get("q") or [""])[0]
            with st.lock:
                st.audit["search_queries"].append(q)
            low = q.lower()
            matches = [
                {"libraryItem": it}
                for it in st.items.values()
                if low in it["media"]["metadata"]["title"].lower()
                or low in it["media"]["metadata"]["authorName"].lower()
            ]
            self._send_json(200, {"book": matches})
            return

        if path.startswith("/api/items/") and path.endswith("/cover"):
            with st.lock:
                st.audit["covers_fetched"] += 1
            data = st.assets["cover"].read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "image/png")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return

        if path.startswith("/api/items/") and "/file/" in path:
            ino = path.rsplit("/", 1)[-1]
            key = "t1" if ino == "102" else "t0"
            self._serve_range(st.assets[key], "audio/mp4")
            return

        if path.startswith("/api/items/"):
            iid = path.rsplit("/", 1)[-1]
            if iid in st.items:
                self._send_json(200, st.items[iid])
            else:
                self._send_text(404, "Not found")
            return

        if path.startswith("/public/session/") and "/track/" in path:
            t_idx = path.rsplit("/", 1)[-1]
            with st.lock:
                if t_idx == "1":
                    st.audit["track1_hits"] += 1
                else:
                    st.audit["track0_hits"] += 1
            self._serve_range(st.assets["t1" if t_idx == "1" else "t0"], "audio/mp4")
            return

        self._send_text(404, f"Unhandled GET: {path}")

    def do_POST(self) -> None:
        path = urllib.parse.urlparse(self.path).path
        raw = self._read_body()
        st = self.server.state

        if path == "/login":
            payload = json.loads(raw.decode("utf-8")) if raw else {}
            if payload.get("username") == "reader" and payload.get("password") == "abs-pass":
                with st.lock:
                    st.audit["logged_in"] = True
                    user = {
                        "id": "u-abs-1",
                        "username": "reader",
                        "token": st.token,
                        "mediaProgress": list(st.progress.values()),
                        "bookmarks": list(st.bookmarks),
                    }
                self._send_json(200, {"user": user})
            else:
                with st.lock:
                    st.audit["bad_login_401"] = True
                self._send_text(401, "Invalid username or password")
            return

        if not self._check_auth():
            return

        if path == "/api/authorize":
            with st.lock:
                st.audit["authorized"] = True
                user = {
                    "id": "u-abs-1",
                    "username": "reader",
                    "token": st.token,
                    "mediaProgress": list(st.progress.values()),
                    "bookmarks": list(st.bookmarks),
                }
            self._send_json(200, {"user": user})
            return

        if path.startswith("/api/items/") and path.endswith("/play"):
            iid = path.split("/")[3]
            payload = json.loads(raw.decode("utf-8")) if raw else {}
            dev_id = (payload.get("deviceInfo") or {}).get("deviceId", "")
            item = st.items.get(iid, st.items["book-1"])
            with st.lock:
                st.audit["play_sessions"] += 1
                if dev_id:
                    st.audit["device_id_seen"] = dev_id
                cur = st.progress.get(iid, {}).get("currentTime", 0.0)
            self._send_json(200, {
                "id": "abs-sess-1",
                "libraryItem": item,
                "duration": 20.0,
                "currentTime": cur,
                "chapters": CHAPTERS,
                "audioTracks": make_tracks(iid),
            })
            return

        if path == "/api/session/abs-sess-1/sync":
            payload = json.loads(raw.decode("utf-8")) if raw else {}
            with st.lock:
                st.audit["sync_events"].append(payload)
                if "currentTime" in payload:
                    st.progress["book-1"]["currentTime"] = payload["currentTime"]
            self._send_json(200, {"success": True})
            return

        if path == "/api/session/abs-sess-1/close":
            payload = json.loads(raw.decode("utf-8")) if raw else {}
            with st.lock:
                st.audit["close_events"].append(payload)
                if "currentTime" in payload:
                    st.progress["book-1"]["currentTime"] = payload["currentTime"]
            self._send_json(200, {"success": True})
            return

        if path.startswith("/api/me/item/") and path.endswith("/bookmark"):
            iid = path.split("/")[4]
            payload = json.loads(raw.decode("utf-8")) if raw else {}
            bm = {
                "libraryItemId": iid,
                "title": payload.get("title", "Bookmark"),
                "time": payload.get("time", 0.0),
                "createdAt": 1700000001000,
            }
            with st.lock:
                st.bookmarks.append(bm)
                st.audit["bookmarks_created"].append(bm)
            self._send_json(200, bm)
            return

        self._send_text(404, f"Unhandled POST: {path}")

    def do_DELETE(self) -> None:
        path = urllib.parse.urlparse(self.path).path
        st = self.server.state
        if not self._check_auth():
            return
        if path.startswith("/api/me/item/") and "/bookmark/" in path:
            ts = float(path.rsplit("/", 1)[-1])
            with st.lock:
                st.bookmarks = [b for b in st.bookmarks if round(b["time"]) != round(ts)]
                st.audit["bookmarks_deleted"].append(ts)
            self._send_json(200, {"success": True})
            return
        self._send_text(404, f"Unhandled DELETE: {path}")


class MockAbsServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True

    def __init__(self, addr: tuple[str, int], state: AbsState) -> None:
        self.state = state
        super().__init__(addr, MockAbsHandler)


def main() -> int:
    parser = argparse.ArgumentParser(description="Mock Audiobookshelf server for DuoBooks verification")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=18097)
    parser.add_argument("--media-dir", required=True)
    args = parser.parse_args()

    assets = ensure_assets(Path(args.media_dir))
    srv = MockAbsServer((args.host, args.port), AbsState(assets))
    print(f"MOCK_ABS_READY http://{args.host}:{args.port}", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        srv.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
