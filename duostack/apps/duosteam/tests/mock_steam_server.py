#!/usr/bin/env python3
"""Local mock Steam IAuthenticationService (QR) + WebAPI + CDN server for duosteam-selftest."""

import base64
import http.server
import json
import struct
import sys
import threading
import time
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
        for x in range(width):
            boost = 28 if (abs(x - width // 2) < width // 8 and abs(y - height // 2) < height // 6) else 0
            row.extend((min(255, r + boost), min(255, g + boost), min(255, b + boost)))
        rows.append(bytes(row))

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    idat = zlib.compress(b"".join(rows), level=6)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


def make_mock_jwt(sub: str, ttl_sec: int, aud: list[str] | None = None) -> str:
    def b64u(obj: dict) -> str:
        raw = json.dumps(obj, separators=(",", ":")).encode("utf-8")
        return base64.urlsafe_b64encode(raw).decode("ascii").rstrip("=")

    now = int(time.time())
    hdr = b64u({"alg": "EdDSA", "typ": "JWT"})
    claims = {"iss": "steam", "sub": sub, "iat": now, "exp": now + ttl_sec}
    if aud is not None:
        claims["aud"] = aud
    pay = b64u(claims)
    sig = base64.urlsafe_b64encode(b"duosteam-mock-signature-bytes").decode("ascii").rstrip("=")
    return f"{hdr}.{pay}.{sig}"


MOCK_STEAMID64 = "76561198000012345"
MOCK_ACCOUNT = "duo_qr_tester"
MOCK_PERSONA = "DuoSteam Tester"

MOCK_GAMES = [
    {"appid": 413150, "name": "Stardew Valley", "playtime_forever": 420, "rtime_last_played": 1732500000},
    {"appid": 367520, "name": "Hollow Knight", "playtime_forever": 315, "rtime_last_played": 1732400000},
    {"appid": 1145360, "name": "Hades", "playtime_forever": 265, "rtime_last_played": 1732300000},
    {"appid": 2379780, "name": "Balatro", "playtime_forever": 190, "rtime_last_played": 1732200000},
    {"appid": 504230, "name": "Celeste", "playtime_forever": 145, "rtime_last_played": 1732100000},
    {"appid": 1623730, "name": "Palworld", "playtime_forever": 35, "rtime_last_played": 1732000000},
    {"appid": 1172470, "name": "Apex Legends", "playtime_forever": 20, "rtime_last_played": 1731900000},
    {"appid": 546560, "name": "Half-Life: Alyx", "playtime_forever": 10, "rtime_last_played": 1731800000},
]

MOCK_APPDETAILS = {
    "413150": {
        "pc_requirements": {
            "minimum": "<strong>Minimum:</strong><br><ul class=\"bb_ul\"><li><strong>OS:</strong> Windows Vista or greater</li><li><strong>Processor:</strong> 2 Ghz</li><li><strong>Memory:</strong> 2 GB RAM</li><li><strong>Graphics:</strong> Intel HD 3000 / 256 mb video memory, shader model 3.0+</li><li><strong>Storage:</strong> 500 MB available space</li></ul>"
        },
        "categories": [{"id": 2, "description": "Single-player"}],
    },
    "367520": {
        "pc_requirements": {
            "minimum": "<strong>Minimum:</strong><br><ul class=\"bb_ul\"><li><strong>Memory:</strong> 4 GB RAM</li><li><strong>Graphics:</strong> GeForce 9800GTX+ (1GB) or Intel HD 4000</li><li><strong>DirectX:</strong> Version 10</li><li><strong>Storage:</strong> 9 GB available space</li></ul>"
        },
        "categories": [{"id": 2, "description": "Single-player"}],
    },
    "1145360": {
        "pc_requirements": {
            "minimum": "<strong>Minimum:</strong><br><ul class=\"bb_ul\"><li><strong>Memory:</strong> 4 GB RAM</li><li><strong>Graphics:</strong> 1GB VRAM / DirectX 10+ support</li><li><strong>Storage:</strong> 15 GB available space</li></ul>"
        },
        "categories": [{"id": 2, "description": "Single-player"}],
    },
    "2379780": {
        "pc_requirements": {
            "minimum": "<strong>Minimum:</strong><br><ul class=\"bb_ul\"><li><strong>Memory:</strong> 1 GB RAM</li><li><strong>Graphics:</strong> OpenGL 2.1 compatible graphics card</li><li><strong>Storage:</strong> 150 MB available space</li></ul>"
        },
        "categories": [{"id": 2, "description": "Single-player"}],
    },
    "504230": {
        "pc_requirements": {
            "minimum": "<strong>Minimum:</strong><br><ul class=\"bb_ul\"><li><strong>Memory:</strong> 2 GB RAM</li><li><strong>Graphics:</strong> OpenGL 3.0+ (2.1 with ARB extensions acceptable)</li><li><strong>Storage:</strong> 1200 MB available space</li></ul>"
        },
        "categories": [{"id": 2, "description": "Single-player"}],
    },
    "1623730": {
        "pc_requirements": {
            "minimum": "<strong>Minimum:</strong><br><ul class=\"bb_ul\"><li><strong>OS:</strong> Windows 10 or later (64-Bit)</li><li><strong>Processor:</strong> i5-3570K 3.4 GHz 4 Core</li><li><strong>Memory:</strong> 16 GB RAM</li><li><strong>Graphics:</strong> GeForce GTX 1060 (6GB)</li><li><strong>DirectX:</strong> Version 11</li><li><strong>Storage:</strong> 70 GB available space</li></ul>"
        },
        "categories": [{"id": 2, "description": "Single-player"}, {"id": 1, "description": "Multi-player"}],
    },
    "1172470": {
        "pc_requirements": {
            "minimum": "<strong>Minimum:</strong><br><ul class=\"bb_ul\"><li><strong>Memory:</strong> 6 GB RAM</li><li><strong>Graphics:</strong> NVIDIA GeForce GT 640</li><li><strong>Storage:</strong> 22 GB available space</li><li><strong>Additional Notes:</strong> Requires Easy Anti-Cheat kernel driver.</li></ul>"
        },
        "categories": [{"id": 1, "description": "Multi-player"}],
    },
    "546560": {
        "pc_requirements": {
            "minimum": "<strong>Minimum:</strong><br><ul class=\"bb_ul\"><li><strong>Memory:</strong> 12 GB RAM</li><li><strong>Graphics:</strong> GTX 1060 / RX 580 - 6GB VRAM</li><li><strong>Additional Notes:</strong> VR headset required.</li></ul>"
        },
        "categories": [{"id": 2, "description": "Single-player"}, {"id": 402, "description": "VR Only"}],
    },
}

PALETTES = {
    "413150": ((34, 139, 94), (16, 44, 34)),
    "367520": ((52, 92, 168), (12, 18, 36)),
    "1145360": ((185, 45, 58), (34, 10, 18)),
    "2379780": ((132, 62, 198), (22, 12, 44)),
    "504230": ((214, 92, 140), (24, 20, 56)),
    "1623730": ((48, 128, 188), (18, 38, 62)),
    "1172470": ((196, 56, 48), (42, 14, 14)),
    "546560": ((218, 132, 34), (42, 26, 12)),
}

STATE_LOCK = threading.Lock()
IMG_CACHE: dict[tuple[str, bool], bytes] = {}
NEXT_CLIENT_ID = 900100000
ACTIVE_CLIENT_ID = 0
ACTIVE_REQUEST_ID = b""
POLL_COUNT = 0


def decode_pb_fields(buf: bytes) -> dict[int, list[tuple[int, object]]]:
    """Minimal protobuf wire decoder to validate input_protobuf_encoded strictly like real Steam."""
    pos = 0
    fields: dict[int, list[tuple[int, object]]] = {}
    while pos < len(buf):
        tag, sh = 0, 0
        while pos < len(buf):
            b = buf[pos]
            pos += 1
            tag |= (b & 0x7F) << sh
            if not (b & 0x80):
                break
            sh += 7
        fn, wt = tag >> 3, tag & 7
        if wt == 0:
            v, sh = 0, 0
            while pos < len(buf):
                b = buf[pos]
                pos += 1
                v |= (b & 0x7F) << sh
                if not (b & 0x80):
                    break
                sh += 7
            fields.setdefault(fn, []).append((wt, v))
        elif wt == 1:
            if pos + 8 > len(buf):
                raise ValueError("truncated fixed64")
            val = struct.unpack("<Q", buf[pos:pos + 8])[0]
            pos += 8
            fields.setdefault(fn, []).append((wt, val))
        elif wt == 2:
            ln, sh = 0, 0
            while pos < len(buf):
                b = buf[pos]
                pos += 1
                ln |= (b & 0x7F) << sh
                if not (b & 0x80):
                    break
                sh += 7
            if pos + ln > len(buf):
                raise ValueError("truncated bytes")
            val = buf[pos:pos + ln]
            pos += ln
            fields.setdefault(fn, []).append((wt, val))
        elif wt == 5:
            if pos + 4 > len(buf):
                raise ValueError("truncated fixed32")
            val = buf[pos:pos + 4]
            pos += 4
            fields.setdefault(fn, []).append((wt, val))
        else:
            raise ValueError(f"unsupported wire type {wt}")
    return fields


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def _send_json(self, obj: dict, status: int = 200):
        body = json.dumps(obj).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("X-eresult", "1")
        self.end_headers()
        self.wfile.write(body)

    def _send_bad_protobuf(self, detail: str = "Invalid input_protobuf_encoded parameter"):
        body = f"<html><head><title>Bad Request</title></head><body><h1>Bad Request</h1>{detail}</body></html>".encode("utf-8")
        self.send_response(400)
        self.send_header("Content-Type", "text/html; charset=UTF-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _parse_input_protobuf(self, raw_body: bytes) -> dict[int, list[tuple[int, object]]] | None:
        """Strictly replicates Steam's application/x-www-form-urlencoded + Base64 + protobuf decoding.
        Any unencoded '+' in the POST body becomes a SPACE and fails Base64 validation with HTTP 400!"""
        try:
            text = raw_body.decode("utf-8")
            # Reject raw '+' outright as well as via parse_qs (which converts '+' -> ' ')
            params = urllib.parse.parse_qs(text, keep_blank_values=True, strict_parsing=True)
            vals = params.get("input_protobuf_encoded")
            if not vals or not vals[0]:
                self._send_bad_protobuf("Missing input_protobuf_encoded parameter")
                return None
            pb_bytes = base64.b64decode(vals[0].encode("ascii"), validate=True)
            return decode_pb_fields(pb_bytes)
        except Exception as exc:
            self._send_bad_protobuf(f"Invalid input_protobuf_encoded parameter: {exc}")
            return None

    def do_POST(self):
        global NEXT_CLIENT_ID, ACTIVE_CLIENT_ID, ACTIVE_REQUEST_ID, POLL_COUNT
        content_len = int(self.headers.get("Content-Length", "0"))
        raw_body = self.rfile.read(content_len) if content_len > 0 else b""

        parsed = urllib.parse.urlparse(self.path)

        if parsed.path.startswith("/IAuthenticationService/BeginAuthSessionViaQR/v1"):
            fields = self._parse_input_protobuf(raw_body)
            if fields is None:
                return
            # Strictly assert platform_type == 1 (k_EAuthTokenPlatformType_SteamClient)
            # in BOTH top-level field 2 AND nested device_details (field 3) field 2!
            top_platform = fields.get(2, [(0, 0)])[0][1]
            dev_bytes = fields.get(3, [(2, b"")])[0][1]
            try:
                dev_fields = decode_pb_fields(dev_bytes) if isinstance(dev_bytes, (bytes, bytearray)) else {}
            except Exception as exc:
                self._send_bad_protobuf(f"Invalid device_details protobuf: {exc}")
                return
            dev_platform = dev_fields.get(2, [(0, 0)])[0][1]
            if top_platform != 1 or dev_platform != 1:
                self._send_bad_protobuf(
                    f"Expected k_EAuthTokenPlatformType_SteamClient (1) in both top-level ({top_platform}) and device_details ({dev_platform})"
                )
                return
            with STATE_LOCK:
                NEXT_CLIENT_ID += 1
                cid = NEXT_CLIENT_ID
                # Bytes chosen specifically so Base64 of PollAuthSessionStatus protobuf ALWAYS contains '+', '/', AND '=='!
                req_bytes = b"\xfb\xff\xfe\x3e\x7f\xbf\xfb\xef\xbe" + struct.pack(">Q", cid)
                ACTIVE_CLIENT_ID = cid
                ACTIVE_REQUEST_ID = req_bytes
                POLL_COUNT = 0
            req_id_b64 = base64.b64encode(req_bytes).decode("ascii")
            self._send_json({
                "response": {
                    "client_id": str(cid),
                    "challenge_url": f"https://s.team/q/1/DUOSTEAM_MOCK_{cid}",
                    "request_id": req_id_b64,
                    "interval": 0.5,
                }
            })
            return

        if parsed.path.startswith("/IAuthenticationService/PollAuthSessionStatus/v1"):
            fields = self._parse_input_protobuf(raw_body)
            if fields is None:
                return
            got_cid = fields.get(1, [(0, 0)])[0][1]
            got_req_id = fields.get(2, [(2, b"")])[0][1]
            with STATE_LOCK:
                expected_cid = ACTIVE_CLIENT_ID
                expected_req = ACTIVE_REQUEST_ID
                if got_cid != expected_cid or got_req_id != expected_req:
                    self._send_bad_protobuf("Corrupted client_id or request_id in PollAuthSessionStatus")
                    return
                POLL_COUNT += 1
                count = POLL_COUNT
            if count == 1:
                # First poll: waiting for scan
                self._send_json({"response": {"had_remote_interaction": False}})
            elif count == 2:
                # Second poll: user scanned QR on phone, awaiting Approve tap!
                self._send_json({"response": {"had_remote_interaction": True}})
            else:
                # Third poll: approved! Issue valid SteamClient JWT refresh + access tokens
                self._send_json({
                    "response": {
                        "account_name": MOCK_ACCOUNT,
                        "refresh_token": make_mock_jwt(MOCK_STEAMID64, 30 * 86400, ["client", "renew", "derive"]),
                        "access_token": make_mock_jwt(MOCK_STEAMID64, 86400, ["client"]),
                        "had_remote_interaction": True,
                    }
                })
            return

        if parsed.path.startswith("/IAuthenticationService/GenerateAccessTokenForApp/v1"):
            fields = self._parse_input_protobuf(raw_body)
            if fields is None:
                return
            self._send_json({
                "response": {
                    "access_token": make_mock_jwt(MOCK_STEAMID64, 86400, ["client"]),
                }
            })
            return

        self.send_response(404)
        self.end_headers()

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)

        if parsed.path.startswith("/IPlayerService/GetOwnedGames/v1"):
            self._send_json({"response": {"game_count": len(MOCK_GAMES), "games": MOCK_GAMES}})
            return

        if parsed.path.startswith("/IPlayerService/GetPlayerLinkDetails/v1"):
            self._send_json({
                "response": {
                    "accounts": [
                        {
                            "public_data": {
                                "steamid": MOCK_STEAMID64,
                                "persona_name": MOCK_PERSONA,
                                "sha_digest_avatar": "",
                            }
                        }
                    ]
                }
            })
            return

        if parsed.path.startswith("/ISteamUser/GetPlayerSummaries/v2"):
            self._send_json({
                "response": {
                    "players": [
                        {
                            "steamid": MOCK_STEAMID64,
                            "personaname": MOCK_PERSONA,
                            "avatarmedium": "",
                        }
                    ]
                }
            })
            return

        if parsed.path.startswith("/api/appdetails"):
            qs = urllib.parse.parse_qs(parsed.query)
            appids = qs.get("appids", [""])[0].split(",")
            resp = {}
            for raw_id in appids:
                aid = raw_id.strip()
                if not aid:
                    continue
                if aid in MOCK_APPDETAILS:
                    resp[aid] = {"success": True, "data": MOCK_APPDETAILS[aid]}
                else:
                    resp[aid] = {"success": False}
            self._send_json(resp)
            return

        if parsed.path.startswith("/cdn/"):
            parts = parsed.path.strip("/").split("/")
            app_id = parts[1] if len(parts) >= 3 else "413150"
            fname = parts[-1]
            c1, c2 = PALETTES.get(app_id, ((30, 96, 150), (10, 18, 32)))
            is_hero = "hero" in fname
            cache_key = (app_id, is_hero)
            with STATE_LOCK:
                img = IMG_CACHE.get(cache_key)
            if img is None:
                img = make_png(600 if is_hero else 300, 338 if is_hero else 450, c1, c2)
                with STATE_LOCK:
                    IMG_CACHE[cache_key] = img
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
