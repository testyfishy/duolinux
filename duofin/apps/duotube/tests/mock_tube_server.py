#!/usr/bin/env python3
"""Local Piped / YouTube Music API + live WAV audio stream mock for DuoTube selftest."""

from __future__ import annotations

import argparse
import http.server
import io
import json
import math
import socketserver
import struct
import threading
import urllib.parse
import wave
import zlib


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
        amp = 220  # very gentle soft tone
        for i in range(nframes):
            s = int(amp * math.sin(2.0 * math.pi * freq_hz * i / sr))
            frames.extend(struct.pack("<hh", s, s))
        wf.writeframes(bytes(frames))
    return buf.getvalue()


TRACKS = [
    {"url": "/watch?v=yt_01", "title": "Nightwave Synth", "uploaderName": "Neon Horizon", "duration": 10, "thumbnail": "/art/1.png", "colors": (244, 63, 94, 136, 19, 55)},
    {"url": "/watch?v=yt_02", "title": "Handheld Lo-Fi Study", "uploaderName": "Pocket Beats", "duration": 10, "thumbnail": "/art/2.png", "colors": (56, 189, 248, 12, 74, 110)},
    {"url": "/watch?v=yt_03", "title": "Midnight Transit", "uploaderName": "Kyoto Dusk", "duration": 10, "thumbnail": "/art/3.png", "colors": (168, 85, 247, 59, 7, 100)},
]

PLAYLISTS = [
    {"id": "pl_focus", "name": "Late Night Mix", "thumbnail": "/art/1.png", "videos": 2},
]

AUDIT = {"trending": 0, "search": 0, "streams": []}
LOCK = threading.Lock()
WAV_BYTES = make_wav_bytes(10.0, 220.0)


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

        if path == "/trending":
            with LOCK:
                AUDIT["trending"] += 1
            self._send(200, "application/json", json.dumps(TRACKS).encode())
            return

        if path == "/playlists":
            self._send(200, "application/json", json.dumps(PLAYLISTS).encode())
            return

        if path.startswith("/playlists/"):
            self._send(200, "application/json", json.dumps({"name": "Late Night Mix", "relatedStreams": TRACKS[:2]}).encode())
            return

        if path == "/search":
            with LOCK:
                AUDIT["search"] += 1
            q = (urllib.parse.parse_qs(parsed.query).get("q") or [""])[0].strip().lower()
            items = [t for t in TRACKS if not q or q in t["title"].lower() or q in t["uploaderName"].lower()]
            self._send(200, "application/json", json.dumps({"items": items}).encode())
            return

        if path.startswith("/streams/"):
            vid = path.rsplit("/", 1)[-1]
            with LOCK:
                AUDIT["streams"].append(vid)
            payload = {
                "title": next((t["title"] for t in TRACKS if vid in t["url"]), vid),
                "audioStreams": [
                    {"url": f"/audio/{vid}.wav", "bitrate": 192000, "mimeType": "audio/wav"},
                ],
            }
            self._send(200, "application/json", json.dumps(payload).encode())
            return

        if path.startswith("/art/"):
            idx = max(0, min(len(TRACKS) - 1, int(path.rsplit("/", 1)[-1].split(".")[0]) - 1))
            self._send(200, "image/png", make_art_png(*TRACKS[idx]["colors"]))
            return

        if path.startswith("/audio/"):
            self._send_range("audio/wav", WAV_BYTES)
            return

        self._send(404, "text/plain", b"not found")


class ThreadingServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--port-file", default="")
    args = ap.parse_args()
    srv = ThreadingServer(("127.0.0.1", args.port), TubeHandler)
    port = srv.server_address[1]
    if args.port_file:
        with open(args.port_file, "w") as f:
            f.write(str(port))
    print(f"MOCK_TUBE_PORT={port}", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
