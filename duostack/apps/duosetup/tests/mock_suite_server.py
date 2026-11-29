#!/usr/bin/env python3
"""Unified HTTP mock server covering all 7 Duo Suite backends for DuoSetup self-testing."""

from __future__ import annotations

import argparse
import base64
import http.server
import json
import re
import socketserver
import sys
import threading
import urllib.parse
from pathlib import Path


class AuditState:
    def __init__(self) -> None:
        self.lock = threading.Lock()
        self.counts: dict[str, object] = {
            "jellyfin_probe": 0,
            "jellyfin_pw": 0,
            "jellyfin_qc": 0,
            "jellyfin_device_ids": [],
            "abs_ping": 0,
            "abs_login": 0,
            "kavita_info": 0,
            "kavita_login": 0,
            "calibre_opds": 0,
            "piped_trending": 0,
            "invidious_trending": 0,
            "spotify_me": 0,
            "guac_languages": 0,
            "guac_tokens": 0,
        }


class MockSuiteHandler(http.server.BaseHTTPRequestHandler):
    server: "MockSuiteHttpServer"

    def log_message(self, format: str, *args) -> None:
        return

    def _send_json(self, code: int, obj: object) -> None:
        data = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _send_text(self, code: int, body: str, ctype: str = "text/plain; charset=utf-8") -> None:
        data = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _read_body(self) -> bytes:
        n = int(self.headers.get("Content-Length", "0") or "0")
        return self.rfile.read(n) if n > 0 else b""

    def _inc(self, key: str) -> None:
        with self.server.state.lock:
            self.server.state.counts[key] = int(self.server.state.counts[key]) + 1

    def do_GET(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path

        if path == "/__audit":
            with self.server.state.lock:
                snap = dict(self.server.state.counts)
            self._send_json(200, snap)
            return

        # Jellyfin
        if path == "/System/Info/Public":
            self._inc("jellyfin_probe")
            self._send_json(200, {"ServerName": "Mock Jellyfin", "Version": "10.10.0", "Id": "jf-1"})
            return
        if path == "/QuickConnect/Connect":
            qs = urllib.parse.parse_qs(parsed.query)
            ok = qs.get("secret", [""])[0] == "qc-sec-1"
            self._send_json(200, {"Authenticated": ok})
            return

        # Audiobookshelf
        if path == "/ping":
            self._inc("abs_ping")
            self._send_json(200, {"success": True})
            return

        # Kavita
        if path == "/api/Server/server-info":
            self._inc("kavita_info")
            self._send_json(200, {"kavitaVersion": "0.8.4"})
            return

        # Calibre-Web OPDS
        if path == "/opds":
            auth = self.headers.get("Authorization", "")
            expected = "Basic " + base64.b64encode(b"reader:readpass").decode("ascii")
            if auth != expected:
                self.send_response(401)
                self.send_header("WWW-Authenticate", 'Basic realm="CalibreMock"')
                self.send_header("Content-Length", "12")
                self.end_headers()
                self.wfile.write(b"Unauthorized")
                return
            self._inc("calibre_opds")
            self._send_text(
                200,
                '<?xml version="1.0" encoding="utf-8"?><feed xmlns="http://www.w3.org/2005/Atom"><title>Calibre OPDS</title></feed>',
                "application/atom+xml; charset=utf-8",
            )
            return

        # Piped & Invidious (DuoTube)
        if path == "/trending":
            self._inc("piped_trending")
            self._send_json(200, [{"url": "/watch?v=test0000001", "title": "Night Drive", "uploaderName": "Artist", "duration": 180}])
            return
        if path == "/invidious/api/v1/trending" or path == "/api/v1/trending":
            self._inc("invidious_trending")
            self._send_json(200, [{"videoId": "test0000001", "title": "Night Drive Inv", "author": "Artist", "lengthSeconds": 180}])
            return

        # Spotify (DuoSpot)
        if path == "/v1/me":
            if self.headers.get("Authorization", "").strip() != "Bearer spot-tok-123":
                self._send_json(401, {"error": {"status": 401, "message": "Invalid token"}})
                return
            self._inc("spotify_me")
            self._send_json(200, {"id": "spot-user-1", "display_name": "SpotTester"})
            return

        # Apache Guacamole (DuoGuac)
        if path == "/guacamole/api/languages":
            self._inc("guac_languages")
            self._send_json(200, {"en": "English"})
            return

        self._send_text(404, f"Not Found: {path}")

    def do_POST(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        raw = self._read_body()

        # Jellyfin
        if path == "/Users/AuthenticateByName":
            data = json.loads(raw.decode("utf-8") or "{}")
            auth_hdr = self.headers.get("Authorization", "")
            m = re.search(r'DeviceId="([^"]+)"', auth_hdr)
            if m:
                with self.server.state.lock:
                    cast = list(self.server.state.counts["jellyfin_device_ids"])  # type: ignore[arg-type]
                    cast.append(m.group(1))
                    self.server.state.counts["jellyfin_device_ids"] = cast
            if data.get("Username") == "finuser" and data.get("Pw") == "finpass":
                self._inc("jellyfin_pw")
                self._send_json(200, {"AccessToken": "fin-tok-1", "User": {"Id": "u-fin-1", "Name": "finuser"}})
                return
            self._send_text(401, "Invalid Jellyfin credentials")
            return
        if path == "/QuickConnect/Initiate":
            self._send_json(200, {"Code": "482913", "Secret": "qc-sec-1"})
            return
        if path == "/Users/AuthenticateWithQuickConnect":
            data = json.loads(raw.decode("utf-8") or "{}")
            if data.get("Secret") == "qc-sec-1":
                self._inc("jellyfin_qc")
                self._send_json(200, {"AccessToken": "fin-qc-tok", "User": {"Id": "u-fin-qc", "Name": "finqc"}})
                return
            self._send_text(401, "Invalid Quick Connect secret")
            return

        # Audiobookshelf
        if path == "/login":
            data = json.loads(raw.decode("utf-8") or "{}")
            if data.get("username") == "bookuser" and data.get("password") == "bookpass":
                self._inc("abs_login")
                self._send_json(200, {"user": {"id": "u-book-1", "username": "bookuser", "token": "abs-tok-1"}})
                return
            self._send_text(401, "Invalid Audiobookshelf credentials")
            return

        # Kavita
        if path == "/api/Account/login":
            data = json.loads(raw.decode("utf-8") or "{}")
            if data.get("username") == "mangauser" and data.get("password") == "mangapass":
                self._inc("kavita_login")
                self._send_json(200, {"username": "mangauser", "token": "kav-jwt-1", "apiKey": "kav-api-1"})
                return
            self._send_text(401, "Invalid Kavita credentials")
            return

        # Apache Guacamole (DuoGuac)
        if path == "/guacamole/api/tokens":
            qs = urllib.parse.parse_qs(raw.decode("utf-8"))
            u = qs.get("username", [""])[0]
            p = qs.get("password", [""])[0]
            if u == "guacadmin" and p == "guacpass":
                self._inc("guac_tokens")
                self._send_json(200, {"authToken": "guac-tok-99", "username": "guacadmin", "dataSource": "postgresql"})
                return
            self._send_json(403, {"message": "Permission Denied", "type": "INVALID_CREDENTIALS"})
            return

        self._send_text(404, f"Not Found POST: {path}")


class MockSuiteHttpServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True

    def __init__(self, addr: tuple[str, int], state: AuditState) -> None:
        self.state = state
        super().__init__(addr, MockSuiteHandler)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=0)
    parser.add_argument("--port-file", default="")
    args = parser.parse_args()

    srv = MockSuiteHttpServer((args.host, args.port), AuditState())
    if args.port_file:
        Path(args.port_file).write_text(str(srv.server_address[1]), encoding="utf-8")
    print(f"MOCK_SUITE_READY http://{args.host}:{srv.server_address[1]}", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        srv.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
