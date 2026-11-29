#!/usr/bin/env python3
"""Local Piped + Invidious + SponsorBlock API with real MP4 video & WAV audio for DuoTube selftest."""

from __future__ import annotations

import argparse
import http.server
import io
import json
import math
import socketserver
import struct
import subprocess
import tempfile
import threading
import urllib.parse
import wave
import zlib
from pathlib import Path


def make_art_png(r1: int, g1: int, b1: int, r2: int, g2: int, b2: int) -> bytes:
    w, h = 220, 220
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        t = y / float(h - 1)
        px = bytes((int(r1 * (1 - t) + r2 * t), int(g1 * (1 - t) + g2 * t), int(b1 * (1 - t) + b2 * t)))
        rows.extend(px * w)

    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(rows), 4)) + chunk(b"IEND", b"")


def make_wav_bytes(seconds: float = 10.0, freq_hz: float = 220.0) -> bytes:
    sr = 48000
    nframes = int(sr * seconds)
    buf = io.BytesIO()
    with wave.open(buf, "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        frames = bytearray()
        amp = 220
        for i in range(nframes):
            s = int(amp * math.sin(2.0 * math.pi * freq_hz * i / sr))
            frames.extend(struct.pack("<hh", s, s))
        wf.writeframes(bytes(frames))
    return buf.getvalue()


def make_mp4_bytes(tmp_dir: Path) -> bytes:
    out_mp4 = tmp_dir / "test_640x360.mp4"
    cmd = [
        "ffmpeg",
        "-nostdin",
        "-y",
        "-f", "lavfi", "-i", "testsrc=size=640x360:rate=24",
        "-f", "lavfi", "-i", "sine=frequency=330:sample_rate=48000",
        "-t", "10",
        "-c:v", "libx264", "-pix_fmt", "yuv420p", "-g", "24", "-preset", "ultrafast",
        "-c:a", "aac", "-ac", "2",
        "-movflags", "+faststart",
        str(out_mp4),
    ]
    subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return out_mp4.read_bytes()


TRACKS = [
    {
        "url": "/watch?v=yt_01",
        "videoId": "yt_01",
        "title": "Nightwave Synth",
        "uploaderName": "Neon Horizon",
        "author": "Neon Horizon",
        "uploaderId": "ch_neon",
        "authorId": "ch_neon",
        "uploaderUrl": "/channel/ch_neon",
        "duration": 10,
        "lengthSeconds": 10,
        "thumbnail": "/art/1.png",
        "colors": (244, 63, 94, 136, 19, 55),
    },
    {
        "url": "/watch?v=yt_02",
        "videoId": "yt_02",
        "title": "Handheld Lo-Fi Study",
        "uploaderName": "Pocket Beats",
        "author": "Pocket Beats",
        "uploaderId": "ch_pocket",
        "authorId": "ch_pocket",
        "uploaderUrl": "/channel/ch_pocket",
        "duration": 10,
        "lengthSeconds": 10,
        "thumbnail": "/art/2.png",
        "colors": (56, 189, 248, 12, 74, 110),
    },
    {
        "url": "/watch?v=yt_03",
        "videoId": "yt_03",
        "title": "Midnight Transit",
        "uploaderName": "Kyoto Dusk",
        "author": "Kyoto Dusk",
        "uploaderId": "ch_kyoto",
        "authorId": "ch_kyoto",
        "uploaderUrl": "/channel/ch_kyoto",
        "duration": 10,
        "lengthSeconds": 10,
        "thumbnail": "/art/3.png",
        "colors": (168, 85, 247, 59, 7, 100),
    },
]

PLAYLISTS = [
    {"id": "pl_focus", "name": "Late Night Mix", "thumbnail": "/art/1.png", "videos": 2},
]

AUDIT: dict[str, object] = {
    "trending": 0,
    "invidious_hits": 0,
    "invidious_local_query": False,
    "invidious_deprecated_type_music": False,
    "search": 0,
    "search_filters": [],
    "sponsorblock_hits": 0,
    "playlists_root_404": 0,
    "av01_hits": 0,
    "audio_dubbed_hits": 0,
    "streams": [],
    "video_hits": 0,
    "audio_hits": 0,
}
LOCK = threading.Lock()
WAV_BYTES = make_wav_bytes(10.0, 220.0)
MP4_BYTES = b""


class TubeHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def _send(self, code: int, ctype: str, body: bytes):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except BrokenPipeError:
            pass

    def _send_range(self, ctype: str, data: bytes):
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
            return
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(total))
        self.end_headers()
        try:
            self.wfile.write(data)
        except BrokenPipeError:
            pass

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path

        if path == "/__test/audit":
            with LOCK:
                snap = dict(AUDIT)
            self._send(200, "application/json", json.dumps(snap).encode())
            return

        # Invidious mount (/invidious/api/v1/*)
        if path == "/invidious/api/v1/trending" or path == "/api/v1/trending":
            qs = urllib.parse.parse_qs(parsed.query)
            with LOCK:
                AUDIT["invidious_hits"] = int(AUDIT["invidious_hits"]) + 1
                if (qs.get("type") or [""])[0].lower() == "music":
                    AUDIT["invidious_deprecated_type_music"] = True
            self._send(200, "application/json", json.dumps(TRACKS).encode())
            return
        if path.startswith("/invidious/api/v1/videos/") or path.startswith("/api/v1/videos/"):
            vid = path.rsplit("/", 1)[-1]
            qs = urllib.parse.parse_qs(parsed.query)
            with LOCK:
                AUDIT["invidious_hits"] = int(AUDIT["invidious_hits"]) + 1
                if (qs.get("local") or [""])[0].lower() == "true":
                    AUDIT["invidious_local_query"] = True
            payload = {
                "title": next((t["title"] for t in TRACKS if vid == t["videoId"]), vid),
                "author": "Neon Horizon",
                "authorId": "ch_neon",
                "description": "0:00 Intro\n0:05 Main Act\nChill synthwave showcase",
                "videoThumbnails": [
                    {"quality": "medium", "url": "/art/1.png", "width": 320, "height": 180},
                    {"quality": "maxres", "url": "/art/2.png", "width": 1280, "height": 720},
                ],
                "formatStreams": [
                    {
                        "url": f"/video/{vid}_inv_av01.mp4",
                        "qualityLabel": "720p",
                        "resolution": "1280x720",
                        "encoding": "av01",
                        "type": "video/mp4",
                    },
                    {
                        "url": f"/video/{vid}_inv_h264.mp4",
                        "qualityLabel": "720p",
                        "resolution": "1280x720",
                        "encoding": "h264",
                        "type": "video/mp4",
                    },
                ],
                "adaptiveFormats": [
                    {
                        "url": f"/audio/{vid}_dubbed.wav",
                        "bitrate": "256000",
                        "audioTrackType": "DUBBED",
                        "type": "audio/wav",
                    },
                    {
                        "url": f"/audio/{vid}.wav",
                        "bitrate": "160000",
                        "audioTrackType": "ORIGINAL",
                        "type": "audio/wav",
                    },
                ],
                "recommendedVideos": TRACKS[1:],
            }
            self._send(200, "application/json", json.dumps(payload).encode())
            return

        # SponsorBlock
        if path == "/api/skipSegments":
            qs = urllib.parse.parse_qs(parsed.query)
            vid = (qs.get("videoID") or [""])[0]
            with LOCK:
                AUDIT["sponsorblock_hits"] = int(AUDIT["sponsorblock_hits"]) + 1
            if vid == "yt_01":
                self._send(200, "application/json", json.dumps([{"segment": [0.8, 2.8], "category": "sponsor"}]).encode())
            else:
                self._send(404, "text/plain", b"Not Found")
            return

        # Piped endpoints
        if path == "/trending":
            with LOCK:
                AUDIT["trending"] = int(AUDIT["trending"]) + 1
            self._send(200, "application/json", json.dumps(TRACKS).encode())
            return

        if path == "/playlists":
            with LOCK:
                AUDIT["playlists_root_404"] = int(AUDIT["playlists_root_404"]) + 1
            self._send(404, "application/json", json.dumps({"error": "Not found"}).encode())
            return

        if path.startswith("/playlists/"):
            self._send(200, "application/json", json.dumps({"name": "Late Night Mix", "relatedStreams": TRACKS[:2]}).encode())
            return

        if path.startswith("/channel/"):
            cid = path.rsplit("/", 1)[-1]
            items = [t for t in TRACKS if t["uploaderId"] == cid] or TRACKS
            self._send(200, "application/json", json.dumps({"id": cid, "name": items[0]["uploaderName"], "relatedStreams": items}).encode())
            return

        if path == "/search":
            qs = urllib.parse.parse_qs(parsed.query)
            q = (qs.get("q") or [""])[0].strip().lower()
            flt = (qs.get("filter") or ["videos"])[0]
            with LOCK:
                AUDIT["search"] = int(AUDIT["search"]) + 1
                cast = list(AUDIT["search_filters"])
                cast.append(flt)
                AUDIT["search_filters"] = cast
            items = [t for t in TRACKS if not q or q in t["title"].lower() or q in t["uploaderName"].lower()]
            self._send(200, "application/json", json.dumps({"items": items}).encode())
            return

        if path.startswith("/streams/"):
            vid = path.rsplit("/", 1)[-1]
            with LOCK:
                cast = list(AUDIT["streams"])
                cast.append(vid)
                AUDIT["streams"] = cast
            tmeta = next((t for t in TRACKS if t["videoId"] == vid), TRACKS[0])
            payload = {
                "title": tmeta["title"],
                "uploader": tmeta["uploaderName"],
                "uploaderUrl": tmeta["uploaderUrl"],
                "chapters": [
                    {"title": "Intro", "start": 0},
                    {"title": "Main Act", "start": 5},
                ],
                "relatedStreams": TRACKS[1:],
                "videoStreams": [
                    {
                        "url": f"/video/{vid}_av01.mp4",
                        "quality": "720p",
                        "height": 720,
                        "codec": "av01.0.05M.08",
                        "videoOnly": False,
                        "mimeType": "video/mp4",
                    },
                    {
                        "url": f"/video/{vid}.mp4",
                        "quality": "720p",
                        "height": 720,
                        "codec": "avc1.64001f",
                        "videoOnly": False,
                        "mimeType": "video/mp4",
                    },
                    {
                        "url": f"/video/{vid}.mp4",
                        "quality": "360p",
                        "height": 360,
                        "codec": "avc1.4d401e",
                        "videoOnly": False,
                        "mimeType": "video/mp4",
                    },
                ],
                "audioStreams": [
                    {
                        "url": f"/audio/{vid}_dubbed.wav",
                        "bitrate": 256000,
                        "audioTrackType": "DUBBED",
                        "mimeType": "audio/wav",
                    },
                    {
                        "url": f"/audio/{vid}.wav",
                        "bitrate": 160000,
                        "audioTrackType": "ORIGINAL",
                        "mimeType": "audio/wav",
                    },
                ],
            }
            self._send(200, "application/json", json.dumps(payload).encode())
            return

        if path.startswith("/art/"):
            idx = max(0, min(len(TRACKS) - 1, int(path.rsplit("/", 1)[-1].split(".")[0]) - 1))
            self._send(200, "image/png", make_art_png(*TRACKS[idx]["colors"]))
            return

        if path.startswith("/video/"):
            with LOCK:
                AUDIT["video_hits"] = int(AUDIT["video_hits"]) + 1
                if "_av01" in path:
                    AUDIT["av01_hits"] = int(AUDIT["av01_hits"]) + 1
            self._send_range("video/mp4", MP4_BYTES)
            return

        if path.startswith("/audio/"):
            with LOCK:
                AUDIT["audio_hits"] = int(AUDIT["audio_hits"]) + 1
                if "_dubbed" in path:
                    AUDIT["audio_dubbed_hits"] = int(AUDIT["audio_dubbed_hits"]) + 1
            self._send_range("audio/wav", WAV_BYTES)
            return

        self._send(404, "text/plain", b"not found")


class ThreadingServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


def main():
    global MP4_BYTES
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--port-file", default="")
    args = ap.parse_args()

    with tempfile.TemporaryDirectory() as tmpdir:
        MP4_BYTES = make_mp4_bytes(Path(tmpdir))
        srv = ThreadingServer(("127.0.0.1", args.port), TubeHandler)
        port = srv.server_address[1]
        if args.port_file:
            with open(args.port_file, "w") as f:
                f.write(str(port))
        print(f"MOCK_TUBE_PORT={port}", flush=True)
        try:
            srv.serve_forever()
        except KeyboardInterrupt:
            pass
        finally:
            srv.server_close()


if __name__ == "__main__":
    main()
