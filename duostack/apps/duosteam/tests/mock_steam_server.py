#!/usr/bin/env python3
"""Local mock Steam IAuthenticationService (QR) + WebAPI + CDN + CM WebSocket Cloud server for duosteam-selftest."""

import base64
import hashlib
import http.server
import io
import json
import socket
import struct
import sys
import threading
import time
import urllib.parse
import zipfile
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


def is_valid_client_jwt(token: str) -> bool:
    parts = token.split(".")
    if len(parts) < 2:
        return False
    pad = parts[1] + "=" * ((4 - len(parts[1]) % 4) % 4)
    try:
        claims = json.loads(base64.urlsafe_b64decode(pad.encode("ascii")).decode("utf-8"))
        aud = claims.get("aud", [])
        if isinstance(aud, list):
            return "client" in aud
        return aud == "client"
    except Exception:
        return False


def make_single_file_zip(inner_name: str, data: bytes) -> bytes:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr(inner_name, data)
    return buf.getvalue()


MOCK_STEAMID64 = "76561198000012345"
MOCK_ACCOUNT = "duo_qr_tester"
MOCK_PERSONA = "DuoSteam Tester"
ANON_STEAMID = (1 << 56) | (10 << 52)
PROTO_MASK = 0x80000000
INVALID_JOBID = 0xFFFFFFFFFFFFFFFF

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
    "646570": ((64, 108, 154), (18, 28, 46)),
    "1942280": ((176, 118, 42), (38, 24, 14)),
    "368340": ((44, 152, 184), (14, 34, 48)),
    "1173820": ((118, 64, 168), (24, 14, 42)),
}

# Real-world Valve PICS UFS VDFs & equivalent JSON for test AppIDs
MOCK_UFS_VDFS = {
    646570: '''"appinfo"
{
\t"appid"\t\t"646570"
\t"ufs"
\t{
\t\t"quota"\t\t"100000000000"
\t\t"maxnumfiles"\t\t"10000"
\t\t"savefiles"
\t\t{
\t\t\t"0"
\t\t\t{
\t\t\t\t"root"\t\t"gameinstall"
\t\t\t\t"path"\t\t"preferences"
\t\t\t\t"pattern"\t\t"*"
\t\t\t}
\t\t\t"1"
\t\t\t{
\t\t\t\t"root"\t\t"gameinstall"
\t\t\t\t"path"\t\t"betaPreferences"
\t\t\t\t"pattern"\t\t"*"
\t\t\t}
\t\t\t"2"
\t\t\t{
\t\t\t\t"root"\t\t"gameinstall"
\t\t\t\t"path"\t\t"saves"
\t\t\t\t"pattern"\t\t"*"
\t\t\t}
\t\t}
\t}
}
''',
    1942280: '''"appinfo"
{
\t"appid"\t\t"1942280"
\t"ufs"
\t{
\t\t"quota"\t\t"104857600"
\t\t"maxnumfiles"\t\t"50"
\t\t"savefiles"
\t\t{
\t\t\t"0"
\t\t\t{
\t\t\t\t"root"\t\t"WinAppDataRoaming"
\t\t\t\t"path"\t\t"Brotato/{64BitSteamID}"
\t\t\t\t"pattern"\t\t"*.json"
\t\t\t\t"recursive"\t\t"1"
\t\t\t}
\t\t}
\t\t"rootoverrides"
\t\t{
\t\t\t"0"
\t\t\t{
\t\t\t\t"root"\t\t"WinAppDataRoaming"
\t\t\t\t"os"\t\t"Linux"
\t\t\t\t"oscompare"\t\t"="
\t\t\t\t"useinstead"\t\t"LinuxXdgDataHome"
\t\t\t\t"addpath"\t\t""
\t\t\t}
\t\t}
\t}
}
''',
    368340: '''"appinfo"
{
\t"appid"\t\t"368340"
\t"ufs"
\t{
\t\t"quota"\t\t"104857600"
\t\t"maxnumfiles"\t\t"5"
\t\t"savefiles"
\t\t{
\t\t\t"0"
\t\t\t{
\t\t\t\t"root"\t\t"WinAppDataLocal"
\t\t\t\t"path"\t\t"."
\t\t\t\t"pattern"\t\t"cc.sav*"
\t\t\t}
\t\t}
\t\t"rootoverrides"
\t\t{
\t\t\t"0"
\t\t\t{
\t\t\t\t"root"\t\t"WinAppDataLocal"
\t\t\t\t"os"\t\t"Windows"
\t\t\t\t"oscompare"\t\t"="
\t\t\t\t"useinstead"\t\t"WinAppDataLocal"
\t\t\t\t"addpath"\t\t"CrossCode"
\t\t\t}
\t\t\t"2"
\t\t\t{
\t\t\t\t"root"\t\t"WinAppDataLocal"
\t\t\t\t"os"\t\t"Linux"
\t\t\t\t"oscompare"\t\t"="
\t\t\t\t"useinstead"\t\t"LinuxHome"
\t\t\t\t"addpath"\t\t".config/CrossCode/Default"
\t\t\t}
\t\t}
\t}
}
''',
    1173820: '''"appinfo"
{
\t"appid"\t\t"1173820"
\t"ufs"
\t{
\t\t"quota"\t\t"104857600"
\t\t"maxnumfiles"\t\t"100"
\t\t"savefiles"
\t\t{
\t\t\t"0"
\t\t\t{
\t\t\t\t"root"\t\t"WinMyDocuments"
\t\t\t\t"path"\t\t"My Games/FINAL FANTASY VI PR/Steam/{64BitSteamID}"
\t\t\t\t"pattern"\t\t"*"
\t\t\t\t"platforms"
\t\t\t\t{
\t\t\t\t\t"1"\t\t"Windows"
\t\t\t\t}
\t\t\t}
\t\t}
\t}
}
''',
    223850: '''"appinfo"
{
\t"appid"\t\t"223850"
\t"ufs"
\t{
\t}
}
''',
    413150: '''"appinfo"
{
\t"appid"\t\t"413150"
\t"ufs"
\t{
\t\t"quota"\t\t"104857600"
\t\t"maxnumfiles"\t\t"100"
\t\t"savefiles"
\t\t{
\t\t\t"0"
\t\t\t{
\t\t\t\t"root"\t\t"WinAppDataRoaming"
\t\t\t\t"path"\t\t"StardewValley/Saves"
\t\t\t\t"pattern"\t\t"*"
\t\t\t\t"recursive"\t\t"1"
\t\t\t}
\t\t}
\t}
}
''',
}

MOCK_UFS_JSON = {
    646570: {
        "quota": "100000000000",
        "maxnumfiles": "10000",
        "savefiles": {
            "0": {"root": "gameinstall", "path": "preferences", "pattern": "*"},
            "1": {"root": "gameinstall", "path": "betaPreferences", "pattern": "*"},
            "2": {"root": "gameinstall", "path": "saves", "pattern": "*"},
        },
    },
    1942280: {
        "quota": "104857600",
        "maxnumfiles": "50",
        "savefiles": {
            "0": {"root": "WinAppDataRoaming", "path": "Brotato/{64BitSteamID}", "pattern": "*.json", "recursive": "1"},
        },
        "rootoverrides": {
            "0": {"root": "WinAppDataRoaming", "os": "Linux", "oscompare": "=", "useinstead": "LinuxXdgDataHome", "addpath": ""},
        },
    },
    368340: {
        "quota": "104857600",
        "maxnumfiles": "5",
        "savefiles": {
            "0": {"root": "WinAppDataLocal", "path": ".", "pattern": "cc.sav*"},
        },
        "rootoverrides": {
            "0": {"root": "WinAppDataLocal", "os": "Windows", "oscompare": "=", "useinstead": "WinAppDataLocal", "addpath": "CrossCode"},
            "2": {"root": "WinAppDataLocal", "os": "Linux", "oscompare": "=", "useinstead": "LinuxHome", "addpath": ".config/CrossCode/Default"},
        },
    },
    1173820: {
        "quota": "104857600",
        "maxnumfiles": "100",
        "savefiles": {
            "0": {"root": "WinMyDocuments", "path": "My Games/FINAL FANTASY VI PR/Steam/{64BitSteamID}", "pattern": "*", "platforms": {"1": "Windows"}},
        },
    },
    223850: {},
    413150: {
        "quota": "104857600",
        "maxnumfiles": "100",
        "savefiles": {
            "0": {"root": "WinAppDataRoaming", "path": "StardewValley/Saves", "pattern": "*", "recursive": "1"},
        },
    },
}

STATE_LOCK = threading.Lock()
IMG_CACHE: dict[tuple[str, bool], bytes] = {}
NEXT_CLIENT_ID = 900100000
ACTIVE_CLIENT_ID = 0
ACTIVE_REQUEST_ID = b""
POLL_COUNT = 0

HTTP_PORT = 18765
WS_PORT = 0

# Mock Steam Cloud State (protected by STATE_LOCK)
CLOUD_APPS: dict[int, dict] = {}
CLOUD_BATCHES: dict[int, dict] = {}
CLOUD_STAGED_PUTS: dict[tuple[int, str], dict] = {}
CLOUD_NEXT_BATCH_ID = 5000
CLOUD_RPC_LOG: list[str] = []
CLOUD_COMPLETED_BATCHES: list[dict] = []
CM_OFFLINE = False
ACTIVE_WS_CONNS: set[socket.socket] = set()

# Auth lifecycle test controls & telemetry counters
AUTH_CM_LOGON_ERESULT = 0       # 0 = normal JWT validation; non-zero = force EResult on non-anon ClientLogon
AUTH_CM_REFRESH_ERESULT = 1     # 1 = OK; non-1 = force EResult on CM Authentication.GenerateAccessTokenForApp#1
AUTH_FAIL_NEXT_WEBAPI_401 = 0   # >0 = return HTTP 401 for next N GetOwnedGames / GetPlayerLinkDetails calls
AUTH_CM_LOGON_COUNT = 0
AUTH_CM_REFRESH_COUNT = 0
AUTH_HTTP_GENERATE_COUNT = 0
AUTH_WEBAPI_401_COUNT = 0
AUTH_LAST_RENEWAL_TYPE = -1


def get_or_init_cloud_app(appid: int) -> dict:
    app = CLOUD_APPS.get(appid)
    if app is None:
        ufs = MOCK_UFS_JSON.get(appid, {})
        max_bytes = int(ufs.get("quota", "0")) if ufs else 0
        max_files = int(ufs.get("maxnumfiles", "0")) if ufs else 0
        app = {
            "change_number": 1,
            "max_num_bytes": max_bytes,
            "max_num_files": max_files,
            "files": {},  # cloud_path -> {data: bytes, sha1: bytes, mtime: int, machine_name: str, compress_zip: bool, persist_state: int}
        }
        CLOUD_APPS[appid] = app
    return app


def split_cloud_prefix_and_name(cloud_path: str) -> tuple[str, str]:
    """Splits '%RootName%dir/file' into ('%RootName%dir/', 'file') or ('', 'file') for Root 0."""
    norm = cloud_path.replace("\\", "/")
    if norm.startswith("%"):
        end_pct = norm.find("%", 1)
        if end_pct > 1:
            last_slash = norm.rfind("/")
            if last_slash > end_pct:
                return norm[: last_slash + 1], norm[last_slash + 1 :]
            return norm[: end_pct + 1], norm[end_pct + 1 :]
    return "", norm


# ---------------------------------------------------------------------------
# Minimal Protobuf Wire Encoder & Decoder (Zero third-party deps)
# ---------------------------------------------------------------------------

def pb_varint(val: int) -> bytes:
    if val < 0:
        val &= 0xFFFFFFFFFFFFFFFF
    out = bytearray()
    while True:
        b = val & 0x7F
        val >>= 7
        if val:
            out.append(b | 0x80)
        else:
            out.append(b)
            break
    return bytes(out)


def pb_tag(fn: int, wt: int) -> bytes:
    return pb_varint((fn << 3) | wt)


def pb_varint_field(fn: int, val: int) -> bytes:
    return pb_tag(fn, 0) + pb_varint(val)


def pb_bool_field(fn: int, val: bool) -> bytes:
    return pb_tag(fn, 0) + pb_varint(1 if val else 0)


def pb_fixed64_field(fn: int, val: int) -> bytes:
    return pb_tag(fn, 1) + struct.pack("<Q", val & 0xFFFFFFFFFFFFFFFF)


def pb_bytes_field(fn: int, data: bytes) -> bytes:
    return pb_tag(fn, 2) + pb_varint(len(data)) + data


def pb_str_field(fn: int, text: str) -> bytes:
    return pb_bytes_field(fn, text.encode("utf-8"))


def decode_pb_fields(buf: bytes) -> dict[int, list[tuple[int, object]]]:
    """Minimal protobuf wire decoder to validate protobuf payloads strictly like real Steam."""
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


def pb_first_int(fields: dict, fn: int, default: int = 0) -> int:
    vals = fields.get(fn)
    return int(vals[0][1]) if vals else default


def pb_first_bytes(fields: dict, fn: int, default: bytes = b"") -> bytes:
    vals = fields.get(fn)
    return vals[0][1] if vals and isinstance(vals[0][1], (bytes, bytearray)) else default


def pb_first_str(fields: dict, fn: int, default: str = "") -> str:
    raw = pb_first_bytes(fields, fn)
    return raw.decode("utf-8", errors="replace") if raw else default


# Strict official SteamDatabase/Protobufs wire-type schemas (0=varint, 1=fixed64, 2=bytes/str/msg, 5=fixed32).
# Any unknown field number or wrong wire type causes real Valve CM to drop or reject the packet —
# enforcing the exact schema here prevents regressions like writing bytes on deprecated uint32 field 2!
PB_SCHEMA_CLIENT_LOGON: dict[int, int] = {
    1: 0,    # protocol_version (uint32)
    2: 0,    # deprecated_obfustucated_private_ip (uint32)
    3: 0,    # cell_id (uint32)
    4: 0,    # last_session_id (uint32)
    5: 0,    # client_package_version (uint32)
    6: 2,    # client_language (string)
    7: 0,    # client_os_type (uint32)
    8: 0,    # should_remember_password (bool)
    9: 2,    # wine_version (string)
    11: 2,   # obfuscated_private_ip (CMsgIPAddress: field 1=fixed32 v4 OR field 2=bytes v6)
    21: 0,   # qos_level (uint32)
    22: 1,   # client_supplied_steam_id (fixed64)
    23: 2,   # public_ip (CMsgIPAddress)
    30: 2,   # machine_id (bytes, Valve binary VDF MessageObject)
    31: 0,   # launcher_type (uint32)
    32: 0,   # ui_mode (uint32)
    33: 0,   # chat_mode (uint32)
    50: 2,   # account_name (string)
    51: 2,   # password (string)
    60: 2,   # login_key (string)
    70: 0,   # was_converted_deprecated_msg (bool)
    96: 2,   # machine_name (string)
    97: 2,   # machine_name_userchosen (string)
    98: 2,   # country_override (string)
    100: 0,  # client_instance_id (uint64)
    101: 2,  # two_factor_code (string)
    102: 0,  # supports_rate_limit_response (bool)
    103: 2,  # web_logon_nonce (string)
    104: 0,  # priority_reason (int32)
    106: 0,  # disable_partner_autogrants (bool)
    108: 2,  # access_token (string)
    109: 0,  # is_chrome_os (bool)
    111: 0,  # gaming_device_type (uint32)
}

PB_SCHEMAS_RPC: dict[str, dict[int, int]] = {
    "Cloud.SignalAppLaunchIntent#1": {1: 0, 2: 0, 3: 2, 4: 0, 5: 0, 6: 0},
    "Cloud.SignalAppExitSyncDone#1": {1: 0, 2: 0, 3: 0, 4: 0},
    "Cloud.GetClientEncryptionKey#1": {},
    "Cloud.ClientGetAppQuotaUsage#1": {1: 0},
    "Cloud.GetAppFileChangelist#1": {1: 0, 2: 0},
    "Cloud.ClientFileDownload#1": {1: 0, 2: 2, 3: 0, 4: 0},
    "Cloud.BeginAppUploadBatch#1": {1: 0, 2: 2, 3: 2, 4: 2, 5: 0, 6: 0},
    "Cloud.ClientBeginFileUpload#1": {1: 0, 2: 0, 3: 0, 4: 2, 5: 0, 6: 2, 7: 0, 9: 0, 10: 0, 11: 0, 12: 0, 13: 0},
    "Cloud.ClientCommitFileUpload#1": {1: 0, 2: 0, 3: 2, 4: 2},
    "Cloud.ClientDeleteFile#1": {1: 0, 2: 2, 3: 0, 4: 0},
    "Cloud.CompleteAppUploadBatchBlocking#1": {1: 0, 2: 0, 3: 0},
    "Authentication.GenerateAccessTokenForApp#1": {1: 2, 2: 1, 3: 0},
}


def validate_pb_schema(name: str, fields: dict[int, list[tuple[int, object]]], schema: dict[int, int]) -> str | None:
    for fn, entries in fields.items():
        if fn not in schema:
            return f"{name}: unexpected protobuf field #{fn}"
        expected_wt = schema[fn]
        for wt, _ in entries:
            if wt != expected_wt:
                return f"{name}: field #{fn} wire type {wt} != expected {expected_wt}"
    return None


def validate_client_logon_strict(fields: dict[int, list[tuple[int, object]]], is_anon: bool) -> str | None:
    err = validate_pb_schema("CMsgClientLogon", fields, PB_SCHEMA_CLIENT_LOGON)
    if err:
        return err
    if pb_first_int(fields, 1) < 65575:
        return "CMsgClientLogon: missing or invalid protocol_version (field 1)"
    if is_anon:
        return None
    if 11 in fields:
        ip_raw = pb_first_bytes(fields, 11)
        try:
            ip_fields = decode_pb_fields(ip_raw)
        except Exception as exc:
            return f"CMsgClientLogon: invalid CMsgIPAddress in field 11: {exc}"
        ip_err = validate_pb_schema("CMsgIPAddress", ip_fields, {1: 5, 2: 2})
        if ip_err:
            return ip_err
    if 30 in fields:
        mid = pb_first_bytes(fields, 30)
        if not (b"MessageObject\x00" in mid and b"BB3\x00" in mid and b"FF2\x00" in mid and b"3B3\x00" in mid):
            return "CMsgClientLogon: field 30 machine_id is not a valid Valve binary VDF MessageObject"
    else:
        return "CMsgClientLogon: authenticated logon missing deterministic machine_id (field 30)"
    if 5 not in fields or pb_first_int(fields, 5) == 0:
        return "CMsgClientLogon: authenticated logon missing client_package_version (field 5)"
    return None


# ---------------------------------------------------------------------------
# Raw TCP RFC-6455 Binary WebSocket Steam CM Server
# ---------------------------------------------------------------------------

def build_cm_packet(emsg: int, body: bytes, session_id: int = 0, jobid_target: int = 0,
                    eresult: int = 1, error_message: str = "") -> bytes:
    hdr = b""
    if session_id:
        hdr += pb_varint_field(2, session_id)
    if jobid_target:
        hdr += pb_fixed64_field(11, jobid_target)
    if eresult != 1:
        hdr += pb_varint_field(13, eresult)
    if error_message:
        hdr += pb_str_field(14, error_message)
    return struct.pack("<II", emsg | PROTO_MASK, len(hdr)) + hdr + body


def ws_send_frame(conn: socket.socket, opcode: int, payload: bytes) -> None:
    hdr = bytearray([0x80 | (opcode & 0x0F)])
    ln = len(payload)
    if ln <= 125:
        hdr.append(ln)
    elif ln <= 65535:
        hdr.append(126)
        hdr.extend(struct.pack(">H", ln))
    else:
        hdr.append(127)
        hdr.extend(struct.pack(">Q", ln))
    conn.sendall(bytes(hdr) + payload)


def recv_exact(conn: socket.socket, n: int) -> bytes | None:
    buf = bytearray()
    while len(buf) < n:
        chunk = conn.recv(n - len(buf))
        if not chunk:
            return None
        buf.extend(chunk)
    return bytes(buf)


def ws_recv_frame(conn: socket.socket) -> tuple[int, bytes] | None:
    first2 = recv_exact(conn, 2)
    if not first2:
        return None
    b0, b1 = first2[0], first2[1]
    opcode = b0 & 0x0F
    masked = (b1 & 0x80) != 0
    ln = b1 & 0x7F
    if ln == 126:
        ext = recv_exact(conn, 2)
        if not ext:
            return None
        ln = struct.unpack(">H", ext)[0]
    elif ln == 127:
        ext = recv_exact(conn, 8)
        if not ext:
            return None
        ln = struct.unpack(">Q", ext)[0]
    mask_key = recv_exact(conn, 4) if masked else b"\x00\x00\x00\x00"
    if mask_key is None:
        return None
    payload = recv_exact(conn, ln) if ln > 0 else b""
    if payload is None:
        return None
    if masked and payload:
        arr = bytearray(payload)
        for i in range(len(arr)):
            arr[i] ^= mask_key[i & 3]
        payload = bytes(arr)
    return opcode, payload


def handle_cloud_service_rpc(method: str, body: bytes) -> tuple[int, str, bytes]:
    global CLOUD_NEXT_BATCH_ID
    try:
        fields = decode_pb_fields(body) if body else {}
    except Exception as exc:
        sys.stderr.write(f"[mock_steam_server] malformed protobuf in {method}: {exc}\n")
        return 8, f"MalformedProtobuf:{exc}", b""
    schema = PB_SCHEMAS_RPC.get(method)
    if schema is not None:
        schema_err = validate_pb_schema(method, fields, schema)
        if schema_err:
            sys.stderr.write(f"[mock_steam_server] SCHEMA VIOLATION {schema_err}\n")
            return 8, schema_err, b""

    with STATE_LOCK:
        CLOUD_RPC_LOG.append(method)

        if method == "Cloud.SignalAppLaunchIntent#1":
            return 1, "", b""

        if method == "Cloud.SignalAppExitSyncDone#1":
            return 1, "", b""

        if method == "Cloud.GetClientEncryptionKey#1":
            key32 = hashlib.sha256(b"duosteam-mock-cloud-encryption-key-v1").digest()
            crc = zlib.crc32(key32) & 0xFFFFFFFF
            resp = pb_bytes_field(1, key32) + pb_varint_field(2, crc)
            return 1, "", resp

        if method == "Cloud.ClientGetAppQuotaUsage#1":
            appid = pb_first_int(fields, 1)
            app = get_or_init_cloud_app(appid)
            active = [f for f in app["files"].values() if f.get("persist_state", 0) == 0]
            existing_bytes = sum(len(f["data"]) for f in active)
            resp = (
                pb_varint_field(1, len(active))
                + pb_varint_field(2, existing_bytes)
                + pb_varint_field(3, app["max_num_files"])
                + pb_varint_field(4, app["max_num_bytes"])
            )
            return 1, "", resp

        if method == "Cloud.GetAppFileChangelist#1":
            appid = pb_first_int(fields, 1)
            app = get_or_init_cloud_app(appid)
            prefixes: list[str] = []
            prefix_idx: dict[str, int] = {}
            machines: list[str] = []
            machine_idx: dict[str, int] = {}

            resp = pb_varint_field(1, app["change_number"])
            for cpath, info in sorted(app["files"].items()):
                pfx, fname = split_cloud_prefix_and_name(cpath)
                if pfx not in prefix_idx:
                    prefix_idx[pfx] = len(prefixes)
                    prefixes.append(pfx)
                mname = info.get("machine_name", "PC-Desktop")
                if mname not in machine_idx:
                    machine_idx[mname] = len(machines)
                    machines.append(mname)
                fmsg = (
                    pb_str_field(1, fname)
                    + pb_bytes_field(2, info["sha1"])
                    + pb_varint_field(3, int(info["mtime"]))
                    + pb_varint_field(4, len(info["data"]))
                    + pb_varint_field(5, int(info.get("persist_state", 0)))
                    + pb_varint_field(6, 0xFFFFFFFF)
                    + pb_varint_field(7, prefix_idx[pfx])
                    + pb_varint_field(8, machine_idx[mname])
                    + pb_bool_field(9, False)
                )
                resp += pb_bytes_field(2, fmsg)
            resp += pb_bool_field(3, False)
            for pfx in prefixes:
                resp += pb_str_field(4, pfx)
            for mname in machines:
                resp += pb_str_field(5, mname)
            return 1, "", resp

        if method == "Cloud.ClientFileDownload#1":
            appid = pb_first_int(fields, 1)
            filename = pb_first_str(fields, 2)
            app = get_or_init_cloud_app(appid)
            info = app["files"].get(filename)
            if info is None:
                low_target = filename.lower()
                for k, v in app["files"].items():
                    if k.lower() == low_target:
                        info = v
                        break
            if not info or info.get("persist_state", 0) != 0:
                return 9, "FileNotFound", b""
            raw_data = info["data"]
            transfer_data = (
                make_single_file_zip(filename.split("/")[-1] or "save.dat", raw_data)
                if info.get("compress_zip", False)
                else raw_data
            )
            quoted = urllib.parse.quote(filename, safe="")
            resp = (
                pb_varint_field(1, appid)
                + pb_varint_field(2, len(transfer_data))
                + pb_varint_field(3, len(raw_data))
                + pb_bytes_field(4, info["sha1"])
                + pb_varint_field(5, int(info["mtime"]))
                + pb_bool_field(6, False)
                + pb_str_field(7, f"127.0.0.1:{HTTP_PORT}")
                + pb_str_field(8, f"/cloud_cdn/{appid}/{quoted}")
                + pb_bool_field(9, False)
                + pb_bool_field(11, False)
            )
            return 1, "", resp

        if method == "Cloud.BeginAppUploadBatch#1":
            appid = pb_first_int(fields, 1)
            machine = pb_first_str(fields, 2, "DuoSteam")
            app = get_or_init_cloud_app(appid)
            CLOUD_NEXT_BATCH_ID += 1
            bid = CLOUD_NEXT_BATCH_ID
            CLOUD_BATCHES[bid] = {
                "appid": appid,
                "machine": machine,
                "uploads": {},
                "deletes": [],
                "seen_upload_keys": set(),
            }
            resp = pb_varint_field(1, bid) + pb_varint_field(4, app["change_number"] + 1)
            return 1, "", resp

        if method == "Cloud.ClientBeginFileUpload#1":
            appid = pb_first_int(fields, 1)
            file_size = pb_first_int(fields, 2)
            raw_size = pb_first_int(fields, 3)
            file_sha = pb_first_bytes(fields, 4)
            mtime = pb_first_int(fields, 5)
            filename = pb_first_str(fields, 6)
            batch_id = pb_first_int(fields, 13)
            batch = CLOUD_BATCHES.get(batch_id)
            if batch is not None:
                fkey = filename.lower()
                if fkey in batch["seen_upload_keys"]:
                    # Match real Valve Steam Cloud CM: reject duplicate case-insensitive upload in same batch!
                    return 29, "DuplicateRequest", b""
                batch["seen_upload_keys"].add(fkey)
            CLOUD_STAGED_PUTS[(appid, filename)] = {
                "expected_sha": file_sha,
                "mtime": mtime,
                "raw_size": raw_size,
                "batch_id": batch_id,
                "data": None,
            }
            quoted = urllib.parse.quote(filename, safe="")
            blk = (
                pb_str_field(1, f"127.0.0.1:{HTTP_PORT}")
                + pb_str_field(2, f"/cloud_cdn/{appid}/{quoted}")
                + pb_bool_field(3, False)
                + pb_varint_field(4, 4)  # PUT
                + pb_varint_field(6, 0)
                + pb_varint_field(7, file_size)
            )
            resp = pb_bool_field(1, False) + pb_bytes_field(2, blk)
            return 1, "", resp

        if method == "Cloud.ClientCommitFileUpload#1":
            transfer_ok = pb_first_int(fields, 1) != 0
            appid = pb_first_int(fields, 2)
            file_sha = pb_first_bytes(fields, 3)
            filename = pb_first_str(fields, 4)
            staged = CLOUD_STAGED_PUTS.get((appid, filename))
            if not transfer_ok or not staged or staged["data"] is None:
                return 1, "", pb_bool_field(1, False)
            actual_sha = hashlib.sha1(staged["data"]).digest()
            if file_sha and actual_sha != file_sha:
                return 1, "", pb_bool_field(1, False)
            batch = CLOUD_BATCHES.get(staged["batch_id"])
            if batch:
                batch["uploads"][filename] = {
                    "data": staged["data"],
                    "sha1": actual_sha,
                    "mtime": staged["mtime"] or int(time.time()),
                    "machine_name": batch["machine"],
                    "compress_zip": False,
                    "persist_state": 0,
                }
            return 1, "", pb_bool_field(1, True)

        if method == "Cloud.ClientDeleteFile#1":
            appid = pb_first_int(fields, 1)
            filename = pb_first_str(fields, 2)
            batch_id = pb_first_int(fields, 4)
            batch = CLOUD_BATCHES.get(batch_id)
            if batch:
                batch["deletes"].append(filename)
            else:
                app = get_or_init_cloud_app(appid)
                app["files"].pop(filename, None)
            return 1, "", b""

        if method == "Cloud.CompleteAppUploadBatchBlocking#1":
            appid = pb_first_int(fields, 1)
            batch_id = pb_first_int(fields, 2)
            batch_eresult = pb_first_int(fields, 3, 1)
            batch = CLOUD_BATCHES.pop(batch_id, None)
            CLOUD_COMPLETED_BATCHES.append({
                "appid": appid,
                "batch_id": batch_id,
                "batch_eresult": batch_eresult,
                "uploaded": sorted(batch["uploads"].keys()) if batch else [],
                "deleted": list(batch["deletes"]) if batch else [],
            })
            if batch and batch_eresult == 1:
                app = get_or_init_cloud_app(appid)
                for fname, finfo in batch["uploads"].items():
                    low = fname.lower()
                    for existing_k in [k for k in app["files"] if k.lower() == low and k != fname]:
                        app["files"].pop(existing_k, None)
                    app["files"][fname] = finfo
                for del_name in batch["deletes"]:
                    low = del_name.lower()
                    for existing_k in [k for k in app["files"] if k.lower() == low]:
                        app["files"].pop(existing_k, None)
                app["change_number"] += 1
            return 1, "", b""

    return 2, f"Unsupported method {method}", b""


def handle_auth_service_rpc(method: str, body: bytes, is_authenticated_cm: bool) -> tuple[int, str, bytes]:
    global AUTH_CM_REFRESH_COUNT, AUTH_LAST_RENEWAL_TYPE
    try:
        fields = decode_pb_fields(body) if body else {}
    except Exception as exc:
        sys.stderr.write(f"[mock_steam_server] malformed protobuf in {method}: {exc}\n")
        return 8, f"MalformedProtobuf:{exc}", b""
    schema = PB_SCHEMAS_RPC.get(method)
    if schema is not None:
        schema_err = validate_pb_schema(method, fields, schema)
        if schema_err:
            sys.stderr.write(f"[mock_steam_server] SCHEMA VIOLATION {schema_err}\n")
            return 8, schema_err, b""
    if method == "Authentication.GenerateAccessTokenForApp#1":
        if not is_authenticated_cm:
            return 15, "AccessDenied", b""
        rt = pb_first_str(fields, 1)
        req_steamid = pb_first_int(fields, 2)
        renewal_type = pb_first_int(fields, 3, 0)
        with STATE_LOCK:
            AUTH_CM_REFRESH_COUNT += 1
            AUTH_LAST_RENEWAL_TYPE = renewal_type
            forced_er = AUTH_CM_REFRESH_ERESULT
        if forced_er != 1:
            return forced_er, f"MockAuthEResult_{forced_er}", b""
        if not is_valid_client_jwt(rt):
            return 5, "InvalidPassword", b""
        sub = str(req_steamid) if req_steamid else MOCK_STEAMID64
        new_access = make_mock_jwt(sub, 86400, ["client"])
        resp = pb_str_field(1, new_access)
        if renewal_type == 1:
            new_refresh = make_mock_jwt(sub, 60 * 86400, ["client", "renew", "derive"])
            resp += pb_str_field(2, new_refresh)
        return 1, "", resp
    return 2, f"Unsupported auth method {method}", b""


def handle_cm_ws_client(conn: socket.socket):
    global AUTH_CM_LOGON_COUNT
    with STATE_LOCK:
        if CM_OFFLINE:
            try:
                conn.sendall(b"HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\n\r\n")
            except Exception:
                pass
            conn.close()
            return
        ACTIVE_WS_CONNS.add(conn)

    try:
        conn.settimeout(15.0)
        req = b""
        while b"\r\n\r\n" not in req and len(req) < 16384:
            chunk = conn.recv(4096)
            if not chunk:
                return
            req += chunk
        hdr_text = req.split(b"\r\n\r\n", 1)[0].decode("latin1", errors="replace")
        ws_key = ""
        for line in hdr_text.splitlines()[1:]:
            if ":" in line:
                k, v = line.split(":", 1)
                if k.strip().lower() == "sec-websocket-key":
                    ws_key = v.strip()
        if not ws_key:
            conn.sendall(b"HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n")
            return
        accept = base64.b64encode(
            hashlib.sha1((ws_key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode("ascii")).digest()
        ).decode("ascii")
        resp = (
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            f"Sec-WebSocket-Accept: {accept}\r\n\r\n"
        ).encode("ascii")
        conn.sendall(resp)
        conn.settimeout(60.0)

        session_id = 4201
        is_authenticated_cm = False
        while True:
            frame = ws_recv_frame(conn)
            if frame is None:
                break
            opcode, payload = frame
            if opcode == 0x08:
                try:
                    ws_send_frame(conn, 0x08, b"")
                except Exception:
                    pass
                break
            if opcode == 0x09:
                ws_send_frame(conn, 0x0A, payload)
                continue
            if opcode != 0x02 or len(payload) < 8:
                continue

            with STATE_LOCK:
                if CM_OFFLINE:
                    break

            raw_emsg, hdr_len = struct.unpack("<II", payload[:8])
            emsg = raw_emsg & ~PROTO_MASK
            hdr_bytes = payload[8 : 8 + hdr_len]
            body_bytes = payload[8 + hdr_len :]
            hdr_fields = decode_pb_fields(hdr_bytes) if hdr_bytes else {}
            steamid = pb_first_int(hdr_fields, 1)
            jobid_src = pb_first_int(hdr_fields, 10)
            target_job = pb_first_str(hdr_fields, 12)

            if emsg == 5514:  # ClientLogon
                try:
                    body_fields = decode_pb_fields(body_bytes) if body_bytes else {}
                except Exception as exc:
                    sys.stderr.write(f"[mock_steam_server] Dropping malformed ClientLogon (real Valve CM behavior): {exc}\n")
                    continue
                token = pb_first_str(body_fields, 108)
                is_anon = (steamid == ANON_STEAMID or steamid == 0)
                schema_err = validate_client_logon_strict(body_fields, is_anon)
                if schema_err:
                    # Simulate real Valve production CM: silently drop malformed protobuf logon so client times out!
                    sys.stderr.write(f"[mock_steam_server] DROPPING INVALID ClientLogon: {schema_err}\n")
                    continue
                if not is_anon:
                    with STATE_LOCK:
                        AUTH_CM_LOGON_COUNT += 1
                        forced_logon_er = AUTH_CM_LOGON_ERESULT
                    if forced_logon_er != 0:
                        logon_resp = pb_varint_field(1, forced_logon_er)
                        pkt = build_cm_packet(751, logon_resp, session_id=0, eresult=forced_logon_er)
                        ws_send_frame(conn, 0x02, pkt)
                        continue
                    if not is_valid_client_jwt(token):
                        logon_resp = pb_varint_field(1, 5)  # InvalidPassword
                        pkt = build_cm_packet(751, logon_resp, session_id=0, eresult=5)
                        ws_send_frame(conn, 0x02, pkt)
                        continue
                    is_authenticated_cm = True
                logon_resp = (
                    pb_varint_field(1, 1)          # eresult = OK
                    + pb_varint_field(3, 30)       # heartbeat_seconds
                    + pb_varint_field(7, 14)       # cell_id
                    + pb_varint_field(27, 777001)  # client_instance_id
                )
                pkt = build_cm_packet(751, logon_resp, session_id=session_id)
                ws_send_frame(conn, 0x02, pkt)

            elif emsg == 703:  # ClientHeartBeat
                continue

            elif emsg == 706:  # ClientLogOff
                break

            elif emsg == 8903:  # ClientPICSProductInfoRequest (field 2 = apps)
                body_fields = decode_pb_fields(body_bytes) if body_bytes else {}
                resp_body = b""
                for _, raw_app in body_fields.get(2, []):
                    af = decode_pb_fields(raw_app)
                    aid = pb_first_int(af, 1)
                    vdf_str = MOCK_UFS_VDFS.get(aid, f'"appinfo"\n{{\n\t"appid"\t\t"{aid}"\n\t"ufs"\n\t{{\n\t}}\n}}\n')
                    vdf_bytes = vdf_str.encode("utf-8")
                    app_entry = (
                        pb_varint_field(1, aid)
                        + pb_varint_field(2, 1001)
                        + pb_bool_field(3, False)
                        + pb_bytes_field(4, hashlib.sha1(vdf_bytes).digest())
                        + pb_bytes_field(5, vdf_bytes)
                        + pb_bool_field(6, False)
                    )
                    resp_body += pb_bytes_field(1, app_entry)
                resp_body += pb_bool_field(6, False)
                pkt = build_cm_packet(8904, resp_body, session_id=session_id, jobid_target=jobid_src)
                ws_send_frame(conn, 0x02, pkt)

            elif emsg == 151:  # ServiceMethodCallFromClient
                if target_job.startswith("Authentication."):
                    eresult, err_msg, resp_body = handle_auth_service_rpc(target_job, body_bytes, is_authenticated_cm)
                else:
                    eresult, err_msg, resp_body = handle_cloud_service_rpc(target_job, body_bytes)
                if jobid_src != 0 and jobid_src != INVALID_JOBID:
                    pkt = build_cm_packet(147, resp_body, session_id=session_id,
                                          jobid_target=jobid_src, eresult=eresult, error_message=err_msg)
                    ws_send_frame(conn, 0x02, pkt)
    except Exception:
        pass
    finally:
        with STATE_LOCK:
            ACTIVE_WS_CONNS.discard(conn)
        try:
            conn.close()
        except Exception:
            pass


def start_cm_ws_server(preferred_port: int = 0) -> int:
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", preferred_port))
    srv.listen(32)
    actual_port = srv.getsockname()[1]

    def accept_loop():
        while True:
            try:
                conn, _ = srv.accept()
                threading.Thread(target=handle_cm_ws_client, args=(conn,), daemon=True).start()
            except Exception:
                break

    threading.Thread(target=accept_loop, daemon=True).start()
    return actual_port


# ---------------------------------------------------------------------------
# HTTP WebAPI + Mock CDN + Test Control Endpoints
# ---------------------------------------------------------------------------

class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def _send_json(self, obj: dict, status: int = 200, eresult: int = 1):
        body = json.dumps(obj).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("X-eresult", str(eresult))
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

    def do_PUT(self):
        content_len = int(self.headers.get("Content-Length", "0"))
        raw_body = self.rfile.read(content_len) if content_len > 0 else b""
        parsed = urllib.parse.urlparse(self.path)

        if parsed.path.startswith("/cloud_cdn/"):
            rest = parsed.path[len("/cloud_cdn/"):]
            parts = rest.split("/", 1)
            if len(parts) != 2:
                self.send_response(400)
                self.end_headers()
                return
            appid = int(parts[0])
            filename = urllib.parse.unquote(parts[1])
            actual_sha = hashlib.sha1(raw_body).digest()
            with STATE_LOCK:
                staged = CLOUD_STAGED_PUTS.get((appid, filename))
                if not staged:
                    self.send_response(404)
                    self.end_headers()
                    return
                if staged["expected_sha"] and actual_sha != staged["expected_sha"]:
                    self.send_response(400)
                    self.end_headers()
                    return
                staged["data"] = raw_body
            self.send_response(200)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return

        self.send_response(404)
        self.end_headers()

    def do_POST(self):
        global NEXT_CLIENT_ID, ACTIVE_CLIENT_ID, ACTIVE_REQUEST_ID, POLL_COUNT, CM_OFFLINE
        global AUTH_CM_LOGON_ERESULT, AUTH_CM_REFRESH_ERESULT, AUTH_FAIL_NEXT_WEBAPI_401
        global AUTH_CM_LOGON_COUNT, AUTH_CM_REFRESH_COUNT, AUTH_HTTP_GENERATE_COUNT
        global AUTH_WEBAPI_401_COUNT, AUTH_LAST_RENEWAL_TYPE
        content_len = int(self.headers.get("Content-Length", "0"))
        raw_body = self.rfile.read(content_len) if content_len > 0 else b""
        parsed = urllib.parse.urlparse(self.path)

        # Auth lifecycle test control endpoint
        if parsed.path == "/test/auth_control":
            payload = json.loads(raw_body.decode("utf-8")) if raw_body else {}
            with STATE_LOCK:
                if "cm_logon_eresult" in payload:
                    AUTH_CM_LOGON_ERESULT = int(payload["cm_logon_eresult"])
                if "cm_refresh_eresult" in payload:
                    AUTH_CM_REFRESH_ERESULT = int(payload["cm_refresh_eresult"])
                if "fail_next_webapi_401" in payload:
                    AUTH_FAIL_NEXT_WEBAPI_401 = int(payload["fail_next_webapi_401"])
                if payload.get("reset_counters", False):
                    AUTH_CM_LOGON_COUNT = 0
                    AUTH_CM_REFRESH_COUNT = 0
                    AUTH_HTTP_GENERATE_COUNT = 0
                    AUTH_WEBAPI_401_COUNT = 0
                    AUTH_LAST_RENEWAL_TYPE = -1
            self._send_json({"ok": True})
            return

        # Test control endpoints for Steam Cloud E2E suite
        if parsed.path == "/test/cloud_seed":
            payload = json.loads(raw_body.decode("utf-8")) if raw_body else {}
            appid = int(payload.get("appid", 0))
            replace = bool(payload.get("replace", False))
            with STATE_LOCK:
                app = get_or_init_cloud_app(appid)
                if replace:
                    app["files"].clear()
                if "max_num_bytes" in payload:
                    app["max_num_bytes"] = int(payload["max_num_bytes"])
                if "max_num_files" in payload:
                    app["max_num_files"] = int(payload["max_num_files"])
                for f in payload.get("files", []):
                    cpath = f["cloud_path"]
                    data = base64.b64decode(f.get("content_b64", ""))
                    app["files"][cpath] = {
                        "data": data,
                        "sha1": hashlib.sha1(data).digest(),
                        "mtime": int(f.get("mtime", int(time.time()))),
                        "machine_name": str(f.get("machine_name", "PC-Desktop")),
                        "compress_zip": bool(f.get("compress_zip", False)),
                        "persist_state": int(f.get("persist_state", 0)),
                    }
                if "change_number" in payload:
                    app["change_number"] = int(payload["change_number"])
                else:
                    app["change_number"] += 1
                ch = app["change_number"]
            self._send_json({"ok": True, "appid": appid, "change_number": ch})
            return

        if parsed.path == "/test/cloud_reset_log":
            with STATE_LOCK:
                CLOUD_RPC_LOG.clear()
                CLOUD_COMPLETED_BATCHES.clear()
            self._send_json({"ok": True})
            return

        if parsed.path == "/test/cm_offline":
            payload = json.loads(raw_body.decode("utf-8")) if raw_body else {}
            offline = bool(payload.get("offline", False))
            to_close: list[socket.socket] = []
            with STATE_LOCK:
                CM_OFFLINE = offline
                if offline:
                    to_close = list(ACTIVE_WS_CONNS)
            for c in to_close:
                try:
                    c.shutdown(socket.SHUT_RDWR)
                except Exception:
                    pass
                try:
                    c.close()
                except Exception:
                    pass
            self._send_json({"ok": True, "offline": offline})
            return

        if parsed.path.startswith("/IAuthenticationService/BeginAuthSessionViaQR/v1"):
            fields = self._parse_input_protobuf(raw_body)
            if fields is None:
                return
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
                self._send_json({"response": {"had_remote_interaction": False}})
            elif count == 2:
                self._send_json({"response": {"had_remote_interaction": True}})
            else:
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
            rt = pb_first_str(fields, 1)
            with STATE_LOCK:
                AUTH_HTTP_GENERATE_COUNT += 1
            # Replicate real Valve behavior: SteamClient (aud=["client"]) refresh tokens are REJECTED
            # on the unauthenticated HTTP WebAPI endpoint with X-eresult: 15 (AccessDenied)!
            if is_valid_client_jwt(rt):
                self._send_json({"response": {}}, status=200, eresult=15)
                return
            self._send_json({
                "response": {
                    "access_token": make_mock_jwt(MOCK_STEAMID64, 86400, ["web"]),
                }
            })
            return

        self.send_response(404)
        self.end_headers()

    def do_GET(self):
        global AUTH_FAIL_NEXT_WEBAPI_401, AUTH_WEBAPI_401_COUNT
        parsed = urllib.parse.urlparse(self.path)

        if parsed.path.startswith("/ISteamDirectory/GetCMListForConnect/v1"):
            self._send_json({
                "response": {
                    "serverlist": [
                        {
                            "endpoint": f"ws://127.0.0.1:{WS_PORT}/cmsocket/",
                            "type": "websockets",
                        }
                    ]
                }
            })
            return

        if parsed.path.startswith("/v1/info/"):
            aid_str = parsed.path[len("/v1/info/"):].strip("/")
            try:
                aid = int(aid_str)
            except ValueError:
                self.send_response(400)
                self.end_headers()
                return
            ufs = MOCK_UFS_JSON.get(aid, {})
            self._send_json({"data": {str(aid): {"_change_number": 1001, "ufs": ufs}}})
            return

        if parsed.path == "/test/cloud_state":
            qs = urllib.parse.parse_qs(parsed.query)
            aid = int(qs.get("appid", ["0"])[0] or "0")
            with STATE_LOCK:
                app = get_or_init_cloud_app(aid) if aid else None
                files_out = {}
                if app:
                    for cpath, info in app["files"].items():
                        files_out[cpath] = {
                            "sha1": info["sha1"].hex(),
                            "size": len(info["data"]),
                            "mtime": info["mtime"],
                            "machine_name": info.get("machine_name", ""),
                            "content_b64": base64.b64encode(info["data"]).decode("ascii"),
                        }
                out = {
                    "appid": aid,
                    "change_number": app["change_number"] if app else 0,
                    "files": files_out,
                    "rpc_log": list(CLOUD_RPC_LOG),
                    "completed_batches": list(CLOUD_COMPLETED_BATCHES),
                    "cm_offline": CM_OFFLINE,
                }
            self._send_json(out)
            return

        if parsed.path.startswith("/cloud_cdn/"):
            rest = parsed.path[len("/cloud_cdn/"):]
            parts = rest.split("/", 1)
            if len(parts) != 2:
                self.send_response(400)
                self.end_headers()
                return
            appid = int(parts[0])
            filename = urllib.parse.unquote(parts[1])
            with STATE_LOCK:
                app = get_or_init_cloud_app(appid)
                info = app["files"].get(filename)
            if not info or info.get("persist_state", 0) != 0:
                self.send_response(404)
                self.end_headers()
                return
            raw_data = info["data"]
            payload = (
                make_single_file_zip(filename.split("/")[-1] or "save.dat", raw_data)
                if info.get("compress_zip", False)
                else raw_data
            )
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)
            return

        if parsed.path == "/test/auth_state":
            with STATE_LOCK:
                out = {
                    "cm_logon_count": AUTH_CM_LOGON_COUNT,
                    "cm_refresh_count": AUTH_CM_REFRESH_COUNT,
                    "http_generate_token_count": AUTH_HTTP_GENERATE_COUNT,
                    "webapi_401_count": AUTH_WEBAPI_401_COUNT,
                    "last_renewal_type": AUTH_LAST_RENEWAL_TYPE,
                    "cm_logon_eresult": AUTH_CM_LOGON_ERESULT,
                    "cm_refresh_eresult": AUTH_CM_REFRESH_ERESULT,
                    "cm_offline": CM_OFFLINE,
                }
            self._send_json(out)
            return

        if parsed.path.startswith("/IPlayerService/GetOwnedGames/v1"):
            with STATE_LOCK:
                if AUTH_FAIL_NEXT_WEBAPI_401 > 0:
                    AUTH_FAIL_NEXT_WEBAPI_401 -= 1
                    AUTH_WEBAPI_401_COUNT += 1
                    self._send_json({"error": "Unauthorized"}, status=401, eresult=15)
                    return
            self._send_json({"response": {"game_count": len(MOCK_GAMES), "games": MOCK_GAMES}})
            return

        if parsed.path.startswith("/IPlayerService/GetPlayerLinkDetails/v1"):
            with STATE_LOCK:
                if AUTH_FAIL_NEXT_WEBAPI_401 > 0:
                    AUTH_FAIL_NEXT_WEBAPI_401 -= 1
                    AUTH_WEBAPI_401_COUNT += 1
                    self._send_json({"error": "Unauthorized"}, status=401, eresult=15)
                    return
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
    global HTTP_PORT, WS_PORT
    HTTP_PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 18765
    ws_pref = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    WS_PORT = start_cm_ws_server(ws_pref)
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", HTTP_PORT), Handler)
    ready_info = {
        "status": "MOCK_STEAM_SERVER_READY",
        "port": HTTP_PORT,
        "ws_port": WS_PORT,
        "cm_ws_url": f"ws://127.0.0.1:{WS_PORT}/cmsocket/",
    }
    print(json.dumps(ready_info), flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
