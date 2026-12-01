#!/usr/bin/env python3
"""Minimal local mock Steam WebAPI + Steam CDN artwork server for duosteam-selftest."""

import http.server
import json
import struct
import sys
import urllib.parse
import zlib


def make_png(width: int, height: int, rgb_top: tuple[int, int, int], rgb_bot: tuple[int, int, int]) -> bytes:
    """Generates a valid gradient PNG with zero third-party dependencies."""
    def chunk(ctype: bytes, data: bytes) -> bytes:
        c = ctype + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    rows = []
    for y in range(height):
        t = y / max(1, height - 1)
        r = int(rgb_top[0] * (1.0 - t) + rgb_bot[0] * t)
        g = int(rgb_top[1] * (1.0 - t) + rgb_bot[1] * t)
        b = int(rgb_top[2] * (1.0 - t) + rgb_bot[2] * t)
        row = bytearray([0])
        # Subtle bright stripe accent in center for visual clarity in screenshots
        for x in range(width):
            boost = 28 if (abs(x - width // 2) < width // 8 and abs(y - height // 2) < height // 6) else 0
            row.extend((min(255, r + boost), min(255, g + boost), min(255, b + boost)))
        rows.append(bytes(row))

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    idat = zlib.compress(b"".join(rows), level=6)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


MOCK_GAMES = [
    {"appid": 413150, "name": "Stardew Valley", "playtime_forever": 420, "rtime_last_played": 1732500000},
    {"appid": 367520, "name": "Hollow Knight", "playtime_forever": 315, "rtime_last_played": 1732400000},
    {"appid": 1145360, "name": "Hades", "playtime_forever": 265, "rtime_last_played": 1732300000},
    {"appid": 2379780, "name": "Balatro", "playtime_forever": 190, "rtime_last_played": 1732200000},
    {"appid": 504230, "name": "Celeste", "playtime_forever": 145, "rtime_last_played": 1732100000},
]

PALETTES = {
    "413150": ((34, 139, 94), (16, 44, 34)),
    "367520": ((52, 92, 168), (12, 18, 36)),
    "1145360": ((185, 45, 58), (34, 10, 18)),
    "2379780": ((132, 62, 198), (22, 12, 44)),
    "504230": ((214, 92, 140), (24, 20, 56)),
}


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path.startswith("/IPlayerService/GetOwnedGames/v1"):
            body = json.dumps({"response": {"game_count": len(MOCK_GAMES), "games": MOCK_GAMES}}).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return

        if "/games" in parsed.path and "xml=1" in parsed.query:
            items = "".join(
                f"<game><appID>{g['appid']}</appID><name><![CDATA[{g['name']}]]></name>"
                f"<hoursOnRecord>{g['playtime_forever']/60.0:.1f}</hoursOnRecord></game>"
                for g in MOCK_GAMES
            )
            body = f"<?xml version='1.0' encoding='UTF-8'?><gamesList><games>{items}</games></gamesList>".encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/xml")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return

        if parsed.path.startswith("/cdn/"):
            parts = parsed.path.strip("/").split("/")
            app_id = parts[1] if len(parts) >= 3 else "413150"
            fname = parts[-1]
            c1, c2 = PALETTES.get(app_id, ((30, 96, 150), (10, 18, 32)))
            is_hero = "hero" in fname
            img = make_png(320 if is_hero else 160, 180 if is_hero else 240, c1, c2)
            self.send_response(200)
            self.send_header("Content-Type", "image/png")
            self.send_header("Content-Length", str(len(img)))
            self.end_headers()
            self.wfile.write(img)
            return

        self.send_response(404)
        self.end_headers()


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 18765
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler)
    print(f"MOCK_STEAM_SERVER_READY port={port}", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
