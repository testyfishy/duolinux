#!/usr/bin/env python3
"""Local Spotify Web API + OAuth2 PKCE + Connect + preview WAV mock server for DuoSpot selftest."""

from __future__ import annotations

import argparse
import base64
import hashlib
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


def make_wav_bytes(seconds: float = 10.0, freq_hz: float = 261.6) -> bytes:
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


TRACKS = [
    {
        "id": "sp_01",
        "uri": "spotify:track:sp_01",
        "name": "Emerald Horizon",
        "artists": [{"name": "Synth Garden"}],
        "album": {"name": "Duo Sessions", "images": [{"url": "/art/1.png"}]},
        "duration_ms": 10000,
        "preview_url": "/audio/sp_01.wav",
        "colors": (34, 197, 94, 20, 83, 45),
    },
    {
        "id": "sp_02",
        "uri": "spotify:track:sp_02",
        "name": "Glass Overdrive",
        "artists": [{"name": "Velvet Circuit"}],
        "album": {"name": "Dual Panel", "images": [{"url": "/art/2.png"}]},
        "duration_ms": 10000,
        "preview_url": "/audio/sp_02.wav",
        "colors": (56, 189, 248, 30, 58, 138),
    },
    {
        "id": "sp_03",
        "uri": "spotify:track:sp_03",
        "name": "Night Drive Connect",
        "artists": [{"name": "Connect Horizon"}],
        "album": {"name": "Remote Stage", "images": [{"url": "/art/3.png"}]},
        "duration_ms": 180000,
        "preview_url": None,
        "colors": (168, 85, 247, 59, 7, 100),
    },
]

LOCK = threading.Lock()
VALID_TOKENS = {"spot_test_token"}
PKCE_CHALLENGES: dict[str, str] = {}
PLAYER_STATE = {
    "device": {"id": "dev_librespot", "name": "Duo Lite librespot", "type": "Smartphone", "is_active": True, "volume_percent": 85},
    "is_playing": False,
    "progress_ms": 0,
    "shuffle_state": False,
    "repeat_state": "off",
    "item": TRACKS[0],
}
AUDIT: dict[str, object] = {
    "connect_cmds": [],
    "connect_queries": [],
    "play_uris_count": 0,
    "play_offset": -1,
    "volume_puts": 0,
    "search": 0,
    "search_limits": [],
    "playlist_items_hits": 0,
    "liked_tracks_hits": 0,
    "player_state_polls": 0,
    "refresh_hits": 0,
    "art_auth_leaks": 0,
}
WAV_BYTES = make_wav_bytes(10.0, 261.6)


class SpotHandler(http.server.BaseHTTPRequestHandler):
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

    def _authed(self) -> bool:
        auth = self.headers.get("Authorization", "")
        if not auth.startswith("Bearer "):
            return False
        tok = auth[7:].strip()
        with LOCK:
            return tok in VALID_TOKENS

    def _read_body(self) -> bytes:
        n = int(self.headers.get("Content-Length", "0") or 0)
        return self.rfile.read(n) if n > 0 else b""

    def _handle_connect(self, method: str):
        parsed = urllib.parse.urlparse(self.path)
        body_raw = self._read_body()
        if not self._authed():
            self._send(401, "application/json", b'{"error":{"status":401,"message":"The access token expired"}}')
            return
        qs = urllib.parse.parse_qs(parsed.query)
        try:
            body = json.loads(body_raw.decode("utf-8")) if body_raw else {}
        except Exception:
            body = {}

        with LOCK:
            AUDIT["connect_cmds"].append(f"{method} {parsed.path}")
            AUDIT["connect_queries"].append(parsed.query)
            if parsed.path == "/v1/me/player" and method == "PUT":
                dev_ids = body.get("device_ids") or []
                if dev_ids:
                    PLAYER_STATE["device"] = {
                        "id": dev_ids[0],
                        "name": "Living Room Speaker" if dev_ids[0] == "dev_speaker" else "Duo Lite librespot",
                        "type": "Speaker" if dev_ids[0] == "dev_speaker" else "Smartphone",
                        "is_active": True,
                        "volume_percent": PLAYER_STATE["device"]["volume_percent"],
                    }
                if "play" in body:
                    PLAYER_STATE["is_playing"] = bool(body["play"])
            elif parsed.path == "/v1/me/player/play":
                PLAYER_STATE["is_playing"] = True
                uris = body.get("uris") or []
                off = int((body.get("offset") or {}).get("position", 0))
                AUDIT["play_uris_count"] = len(uris)
                AUDIT["play_offset"] = off
                if 0 <= off < len(uris):
                    target_uri = uris[off]
                    for tr in TRACKS:
                        if tr["uri"] == target_uri:
                            PLAYER_STATE["item"] = tr
                            PLAYER_STATE["progress_ms"] = 1800
                            break
            elif parsed.path == "/v1/me/player/pause":
                PLAYER_STATE["is_playing"] = False
            elif parsed.path == "/v1/me/player/seek":
                PLAYER_STATE["progress_ms"] = int((qs.get("position_ms") or ["0"])[0])
            elif parsed.path == "/v1/me/player/volume":
                AUDIT["volume_puts"] = int(AUDIT["volume_puts"]) + 1
                PLAYER_STATE["device"]["volume_percent"] = int((qs.get("volume_percent") or ["50"])[0])
            elif parsed.path == "/v1/me/player/shuffle":
                PLAYER_STATE["shuffle_state"] = (qs.get("state") or ["false"])[0] == "true"
            elif parsed.path == "/v1/me/player/repeat":
                PLAYER_STATE["repeat_state"] = (qs.get("state") or ["off"])[0]

        self._send(204, "application/json", b"")

    def do_PUT(self):
        self._handle_connect("PUT")

    def do_POST(self):
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path == "/__test/expire_token":
            _ = self._read_body()
            with LOCK:
                VALID_TOKENS.discard("spot_pkce_token")
                VALID_TOKENS.discard("spot_test_token")
            self._send(200, "application/json", b'{"expired":true}')
            return

        if parsed.path == "/api/token":
            raw = self._read_body().decode("utf-8", errors="ignore")
            form = urllib.parse.parse_qs(raw)
            grant = (form.get("grant_type") or [""])[0]
            if grant == "authorization_code":
                code = (form.get("code") or [""])[0]
                verifier = (form.get("code_verifier") or [""])[0]
                expected_challenge = PKCE_CHALLENGES.get(code, "")
                computed = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode("ascii")).digest()).rstrip(b"=").decode("ascii")
                if not expected_challenge or computed != expected_challenge:
                    self._send(400, "application/json", b'{"error":"invalid_grant","error_description":"PKCE mismatch"}')
                    return
                with LOCK:
                    VALID_TOKENS.add("spot_pkce_token")
                self._send(
                    200,
                    "application/json",
                    json.dumps(
                        {
                            "access_token": "spot_pkce_token",
                            "token_type": "Bearer",
                            "expires_in": 3600,
                            "refresh_token": "spot_refresh_1",
                        }
                    ).encode(),
                )
                return

            if grant == "refresh_token":
                rtok = (form.get("refresh_token") or [""])[0]
                if rtok != "spot_refresh_1":
                    self._send(400, "application/json", b'{"error":"invalid_grant","error_description":"Bad refresh token"}')
                    return
                with LOCK:
                    AUDIT["refresh_hits"] = int(AUDIT["refresh_hits"]) + 1
                    VALID_TOKENS.add("spot_refreshed_token")
                self._send(
                    200,
                    "application/json",
                    json.dumps(
                        {
                            "access_token": "spot_refreshed_token",
                            "token_type": "Bearer",
                            "expires_in": 3600,
                        }
                    ).encode(),
                )
                return

            self._send(400, "application/json", b'{"error":"unsupported_grant_type"}')
            return

        self._handle_connect("POST")

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path

        if path == "/__test/audit":
            with LOCK:
                snap = dict(AUDIT)
            self._send(200, "application/json", json.dumps(snap).encode())
            return

        if path == "/authorize":
            qs = urllib.parse.parse_qs(parsed.query)
            redir = (qs.get("redirect_uri") or [""])[0]
            state = (qs.get("state") or [""])[0]
            challenge = (qs.get("code_challenge") or [""])[0]
            method = (qs.get("code_challenge_method") or [""])[0]
            if not redir or method != "S256" or not challenge:
                self._send(400, "text/plain", b"Bad OAuth authorize request")
                return
            code = "pkce_code_1"
            with LOCK:
                PKCE_CHALLENGES[code] = challenge
            sep = "&" if "?" in redir else "?"
            loc = f"{redir}{sep}code={code}&state={urllib.parse.quote(state)}"
            self.send_response(302)
            self.send_header("Location", loc)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return

        if path.startswith("/art/"):
            if "Authorization" in self.headers:
                with LOCK:
                    AUDIT["art_auth_leaks"] = int(AUDIT["art_auth_leaks"]) + 1
            idx = max(0, min(len(TRACKS) - 1, int(path.rsplit("/", 1)[-1].split(".")[0]) - 1))
            self._send(200, "image/png", make_art_png(*TRACKS[idx]["colors"]))
            return

        if path.startswith("/audio/"):
            self._send_range("audio/wav", WAV_BYTES)
            return

        if not self._authed():
            self._send(401, "application/json", b'{"error":{"status":401,"message":"Invalid or expired access token"}}')
            return

        if path == "/v1/me":
            self._send(200, "application/json", b'{"id":"duouser","display_name":"Duo Listener"}')
            return

        if path == "/v1/me/playlists":
            payload = {
                "items": [
                    {
                        "id": "pl_duo",
                        "uri": "spotify:playlist:pl_duo",
                        "name": "Duo Favorites",
                        "owner": {"display_name": "Duo Listener"},
                        "items": {"total": 3},
                        "images": [{"url": "/art/1.png"}],
                    }
                ]
            }
            self._send(200, "application/json", json.dumps(payload).encode())
            return

        if path == "/v1/playlists/pl_duo/items":
            with LOCK:
                AUDIT["playlist_items_hits"] = int(AUDIT["playlist_items_hits"]) + 1
            self._send(200, "application/json", json.dumps({"items": [{"item": t} for t in TRACKS]}).encode())
            return

        if path == "/v1/playlists/pl_duo/tracks":
            self._send(200, "application/json", json.dumps({"items": [{"track": t} for t in TRACKS]}).encode())
            return

        if path == "/v1/me/tracks":
            with LOCK:
                AUDIT["liked_tracks_hits"] = int(AUDIT["liked_tracks_hits"]) + 1
            items = [{"added_at": "2026-01-01T00:00:00Z", "track": t} for t in TRACKS[1:]]
            self._send(200, "application/json", json.dumps({"total": len(items), "items": items}).encode())
            return

        if path == "/v1/me/albums":
            alb = {
                "items": [
                    {
                        "album": {
                            "name": "Duo Sessions",
                            "images": [{"url": "/art/2.png"}],
                            "tracks": {"items": TRACKS},
                        }
                    }
                ]
            }
            self._send(200, "application/json", json.dumps(alb).encode())
            return

        if path == "/v1/search":
            qs = urllib.parse.parse_qs(parsed.query)
            limit = int((qs.get("limit") or ["10"])[0])
            with LOCK:
                AUDIT["search"] += 1
                cast = list(AUDIT["search_limits"])
                cast.append(limit)
                AUDIT["search_limits"] = cast
            if limit > 10:
                self._send(400, "application/json", b'{"error":{"status":400,"message":"Invalid limit > 10"}}')
                return
            q = (qs.get("q") or [""])[0].strip().lower()
            items = [t for t in TRACKS if not q or q in t["name"].lower()]
            self._send(200, "application/json", json.dumps({"tracks": {"items": items}}).encode())
            return

        if path == "/v1/me/player/devices":
            with LOCK:
                active_id = PLAYER_STATE["device"]["id"]
            devs = {
                "devices": [
                    {"id": "dev_librespot", "name": "Duo Lite librespot", "type": "Smartphone", "is_active": active_id == "dev_librespot", "volume_percent": 85},
                    {"id": "dev_speaker", "name": "Living Room Speaker", "type": "Speaker", "is_active": active_id == "dev_speaker", "volume_percent": 75},
                ]
            }
            self._send(200, "application/json", json.dumps(devs).encode())
            return

        if path == "/v1/me/player":
            with LOCK:
                AUDIT["player_state_polls"] = int(AUDIT["player_state_polls"]) + 1
                if PLAYER_STATE["is_playing"]:
                    PLAYER_STATE["progress_ms"] = min(PLAYER_STATE["item"]["duration_ms"], PLAYER_STATE["progress_ms"] + 1500)
                st = {
                    "device": dict(PLAYER_STATE["device"]),
                    "is_playing": PLAYER_STATE["is_playing"],
                    "progress_ms": PLAYER_STATE["progress_ms"],
                    "shuffle_state": PLAYER_STATE["shuffle_state"],
                    "repeat_state": PLAYER_STATE["repeat_state"],
                    "item": PLAYER_STATE["item"],
                }
            self._send(200, "application/json", json.dumps(st).encode())
            return

        self._send(404, "application/json", b'{"error":{"status":404,"message":"Not found"}}')


class ThreadingServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--port-file", default="")
    args = ap.parse_args()
    srv = ThreadingServer(("127.0.0.1", args.port), SpotHandler)
    port = srv.server_address[1]
    if args.port_file:
        with open(args.port_file, "w") as f:
            f.write(str(port))
    print(f"MOCK_SPOT_PORT={port}", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
