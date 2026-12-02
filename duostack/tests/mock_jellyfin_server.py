#!/usr/bin/env python3
"""Faithful local Jellyfin HTTP mock server for end-to-end DuoFin hardware testing."""

from __future__ import annotations

import argparse
import http.server
import json
import os
import socketserver
import struct
import subprocess
import sys
import threading
import urllib.parse
import zlib
from pathlib import Path

TICKS_PER_SEC = 10_000_000


def make_png(width: int, height: int, top_rgb: tuple[int, int, int], bot_rgb: tuple[int, int, int]) -> bytes:
    rows = bytearray()
    for y in range(height):
        t = y / max(1, height - 1)
        r = int(top_rgb[0] * (1.0 - t) + bot_rgb[0] * t)
        g = int(top_rgb[1] * (1.0 - t) + bot_rgb[1] * t)
        b = int(top_rgb[2] * (1.0 - t) + bot_rgb[2] * t)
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


def ensure_test_assets(media_dir: Path) -> dict[str, Path]:
    media_dir.mkdir(parents=True, exist_ok=True)
    mkv_path = media_dir / "test_media.mkv"
    srt_emb = media_dir / "emb.srt"
    srt_ext = media_dir / "ext.srt"
    meta_path = media_dir / "chapters.ffmeta"
    poster_path = media_dir / "poster.png"
    backdrop_path = media_dir / "backdrop.png"
    trickplay_path = media_dir / "trickplay_0.jpg"

    poster_path.write_bytes(make_png(360, 540, (14, 165, 233), (99, 102, 241)))
    backdrop_path.write_bytes(make_png(1280, 720, (12, 32, 66), (76, 29, 149)))
    if not trickplay_path.exists() or trickplay_path.stat().st_size < 1_000:
        subprocess.run(
            [
                "ffmpeg",
                "-nostdin",
                "-y",
                "-f", "lavfi", "-i", "testsrc2=size=640x360:duration=1",
                "-frames:v", "1",
                "-q:v", "4",
                str(trickplay_path),
            ],
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )

    srt_emb.write_text(
        "1\n00:00:00,000 --> 00:00:18,000\nEmbedded Subtitle Track Active\n",
        encoding="utf-8",
    )
    srt_ext.write_text(
        "1\n00:00:00,000 --> 00:00:18,000\nExternal SRT Authenticated Track\n",
        encoding="utf-8",
    )
    meta_path.write_text(
        ";FFMETADATA1\n"
        "[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=6000\ntitle=Intro\n"
        "[CHAPTER]\nTIMEBASE=1/1000\nSTART=6000\nEND=12000\ntitle=Main Scene\n"
        "[CHAPTER]\nTIMEBASE=1/1000\nSTART=12000\nEND=18000\ntitle=Credits\n",
        encoding="utf-8",
    )

    if not mkv_path.exists() or mkv_path.stat().st_size < 10_000:
        cmd = [
            "ffmpeg",
            "-nostdin",
            "-y",
            "-f", "lavfi", "-i", "testsrc=size=1280x720:rate=24",
            "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000",
            "-f", "lavfi", "-i", "sine=frequency=880:sample_rate=48000",
            "-i", str(srt_emb),
            "-i", str(meta_path),
            "-map", "0:v",
            "-map", "1:a",
            "-map", "2:a",
            "-map", "3:s",
            "-map_metadata", "4",
            "-t", "18",
            "-c:v", "libx264", "-pix_fmt", "yuv420p", "-g", "24", "-preset", "ultrafast",
            "-c:a", "aac", "-ac", "2",
            "-c:s", "srt",
            "-metadata:s:a:0", "language=eng", "-metadata:s:a:0", "title=English Stereo",
            "-metadata:s:a:1", "language=jpn", "-metadata:s:a:1", "title=Japanese Alternate",
            "-metadata:s:s:0", "language=eng", "-metadata:s:s:0", "title=English Signs",
            str(mkv_path),
        ]
        subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    return {
        "mkv": mkv_path,
        "ext_srt": srt_ext,
        "poster": poster_path,
        "backdrop": backdrop_path,
        "trickplay": trickplay_path,
    }


CHAPTERS_JSON = [
    {"Name": "Intro", "StartPositionTicks": 0},
    {"Name": "Main Scene", "StartPositionTicks": 6 * TICKS_PER_SEC},
    {"Name": "Credits", "StartPositionTicks": 12 * TICKS_PER_SEC},
]


class ServerState:
    def __init__(self, assets: dict[str, Path]) -> None:
        self.assets = assets
        self.lock = threading.Lock()
        self.valid_tokens = {"tok-qc-1", "tok-pw-1"}
        self.qc_polls = 0
        self.audit: dict[str, object] = {
            "probed": False,
            "quick_connect_initiated": False,
            "quick_connect_polls": 0,
            "quick_connect_authed": False,
            "bad_password_401": False,
            "password_authed": False,
            "views_fetched": 0,
            "resume_fetched": 0,
            "nextup_fetched": 0,
            "latest_fetched": 0,
            "search_terms": [],
            "images_primary": 0,
            "images_backdrop": 0,
            "image_accept_ok": True,
            "playback_info_direct": 0,
            "playback_info_transcode": 0,
            "stream_range_206": 0,
            "transcode_stream_hits": 0,
            "ext_sub_hits": 0,
            "ext_sub_401_missing_key": 0,
            "sessions_start": [],
            "sessions_progress": [],
            "sessions_stopped": [],
            "media_segments_fetched": 0,
            "capabilities_reported": 0,
            "played_posts": 0,
            "played_deletes": 0,
            "favorite_posts": 0,
            "favorite_deletes": 0,
            "lyrics_fetched": 0,
            "instant_mix_fetched": 0,
            "similar_fetched": 0,
            "trickplay_fetched": 0,
            "active_encodings_deleted": 0,
            "paginated_start_index": 0,
            "last_sort_by": "",
            "last_filters": "",
            "init_no_content_type_or_empty_ok": True,
            "auth_failures": 0,
        }

        base_streams = [
            {"Type": "Video", "Index": 0, "Codec": "h264", "Height": 720, "Width": 1280},
            {"Type": "Audio", "Index": 1, "Codec": "aac", "Channels": 2, "Language": "eng", "DisplayTitle": "English Stereo", "IsDefault": True},
            {"Type": "Audio", "Index": 2, "Codec": "aac", "Channels": 2, "Language": "jpn", "DisplayTitle": "Japanese Alternate", "IsDefault": False},
            {"Type": "Subtitle", "Index": 3, "Codec": "srt", "Language": "eng", "DisplayTitle": "English Signs", "IsExternal": False},
        ]

        self.items: dict[str, dict] = {
            "mov-1": {
                "Id": "mov-1",
                "Name": "Orbital Horizon",
                "Type": "Movie",
                "ParentId": "view-movies",
                "ProductionYear": 2026,
                "RunTimeTicks": 18 * TICKS_PER_SEC,
                "IsFolder": False,
                "OfficialRating": "PG-13",
                "CommunityRating": 8.4,
                "Taglines": ["Beyond every horizon lies a second screen."],
                "People": [
                    {"Name": "Denis Villeneuve", "Type": "Director"},
                    {"Name": "Aoi Yuki", "Type": "Actor"},
                    {"Name": "Kenjiro Tsuda", "Type": "Actor"},
                ],
                "Trickplay": {
                    "src-mov1": {
                        "320": {
                            "Width": 320,
                            "Height": 180,
                            "TileWidth": 2,
                            "TileHeight": 2,
                            "ThumbnailCount": 4,
                            "Interval": 5000,
                        }
                    }
                },
                "Overview": "A test feature film built for validating dual-screen Stage artwork and direct playback.",
                "Genres": ["Sci-Fi", "Adventure"],
                "ImageTags": {"Primary": "p-mov1"},
                "BackdropImageTags": ["bd-mov1"],
                "UserData": {"PlaybackPositionTicks": 0, "Played": False, "IsFavorite": False},
                "MediaSources": [{"Id": "src-mov1", "MediaStreams": base_streams}],
                "Chapters": CHAPTERS_JSON,
            },
            "ser-1": {
                "Id": "ser-1",
                "Name": "Duo Chronicles",
                "Type": "Series",
                "ParentId": "view-tv",
                "ProductionYear": 2026,
                "DateCreated": "2026-01-15T12:00:00Z",
                "ChildCount": 1,
                "IsFolder": True,
                "OfficialRating": "TV-PG",
                "CommunityRating": 9.1,
                "Overview": "Series entry validating library drill-down, season queues, and dual-screen sync.",
                "Genres": ["Tech", "Documentary"],
                "ImageTags": {"Primary": "p-ser1"},
                "BackdropImageTags": ["bd-ser1"],
                "UserData": {"PlaybackPositionTicks": 0, "Played": False},
            },
            "ser-2": {
                "Id": "ser-2",
                "Name": "Zephyr Academy",
                "Type": "Series",
                "ParentId": "view-tv",
                "ProductionYear": 2027,
                "DateCreated": "2027-03-20T12:00:00Z",
                "ChildCount": 1,
                "IsFolder": True,
                "OfficialRating": "TV-14",
                "CommunityRating": 8.8,
                "Overview": "Second series entry used to validate live Sort cycling (A-Z, Newest, Year).",
                "Genres": ["Sci-Fi", "Anime"],
                "ImageTags": {"Primary": "p-ser2"},
                "BackdropImageTags": ["bd-ser2"],
                "UserData": {"PlaybackPositionTicks": 0, "Played": False},
            },
            "sea-1": {
                "Id": "sea-1",
                "Name": "Season 1",
                "Type": "Season",
                "ParentId": "ser-1",
                "SeriesId": "ser-1",
                "SeriesName": "Duo Chronicles",
                "ParentIndexNumber": 1,
                "ChildCount": 2,
                "IsFolder": True,
                "Overview": "First season with two episodes for Next/Prev and queue navigation tests.",
                "ImageTags": {"Primary": "p-sea1"},
                "SeriesPrimaryImageTag": "p-ser1",
                "UserData": {"PlaybackPositionTicks": 0, "Played": False},
            },
            "ep-1": {
                "Id": "ep-1",
                "Name": "Pilot Signal",
                "Type": "Episode",
                "ParentId": "sea-1",
                "SeasonId": "sea-1",
                "SeriesId": "ser-1",
                "SeriesName": "Duo Chronicles",
                "ParentIndexNumber": 1,
                "IndexNumber": 1,
                "ProductionYear": 2026,
                "RunTimeTicks": 18 * TICKS_PER_SEC,
                "IsFolder": False,
                "OfficialRating": "TV-PG",
                "CommunityRating": 8.9,
                "Overview": "Episode 1 tests resume position, audio/sub switching, seekbar taps, chapters, and quality switching.",
                "Genres": ["Tech"],
                "ImageTags": {"Primary": "p-ep1"},
                "BackdropImageTags": ["bd-ep1"],
                "SeriesPrimaryImageTag": "p-ser1",
                "UserData": {"PlaybackPositionTicks": 5 * TICKS_PER_SEC, "Played": False, "IsFavorite": False},
                "Trickplay": {
                    "src-ep1": {
                        "320": {
                            "Width": 320,
                            "Height": 180,
                            "TileWidth": 2,
                            "TileHeight": 2,
                            "ThumbnailCount": 4,
                            "Interval": 5000,
                        }
                    }
                },
                "MediaSources": [{"Id": "src-ep1", "MediaStreams": base_streams}],
                "Chapters": CHAPTERS_JSON,
            },
            "ep-2": {
                "Id": "ep-2",
                "Name": "Dual Screen Orbit",
                "Type": "Episode",
                "ParentId": "sea-1",
                "SeasonId": "sea-1",
                "SeriesId": "ser-1",
                "SeriesName": "Duo Chronicles",
                "ParentIndexNumber": 1,
                "IndexNumber": 2,
                "ProductionYear": 2026,
                "RunTimeTicks": 18 * TICKS_PER_SEC,
                "IsFolder": False,
                "Overview": "Episode 2 tests season queue progression and single-tap episode switching.",
                "ImageTags": {"Primary": "p-ep2"},
                "BackdropImageTags": ["bd-ep2"],
                "SeriesPrimaryImageTag": "p-ser1",
                "UserData": {"PlaybackPositionTicks": 0, "Played": False},
                "MediaSources": [{"Id": "src-ep2", "MediaStreams": base_streams}],
                "Chapters": CHAPTERS_JSON,
            },
            "art-1": {
                "Id": "art-1",
                "Name": "Ado",
                "Type": "MusicArtist",
                "ParentId": "view-music",
                "ProductionYear": 2002,
                "IsFolder": True,
                "Overview": "Ado (born October 24, 2002) is a Japanese singer whose showcase biography must wrap across the full right-hand width without collapsing or clipping.",
                "Genres": ["J-pop", "alternative rock", "pop", "indie rock", "edm"],
                "ImageTags": {"Primary": "p-art1"},
                "BackdropImageTags": ["bd-art1"],
                "UserData": {"PlaybackPositionTicks": 0, "Played": False},
            },
            "alb-1": {
                "Id": "alb-1",
                "Name": "Kyogen",
                "Type": "MusicAlbum",
                "ParentId": "view-music",
                "AlbumArtist": "Ado",
                "Artists": ["Ado"],
                "ProductionYear": 2022,
                "ChildCount": 2,
                "IsFolder": True,
                "ImageTags": {"Primary": "p-alb1"},
                "UserData": {"PlaybackPositionTicks": 0, "Played": False},
            },
            "trk-1": {
                "Id": "trk-1",
                "Name": "Readymade",
                "Type": "Audio",
                "ParentId": "alb-1",
                "AlbumId": "alb-1",
                "Album": "Kyogen",
                "AlbumArtist": "Ado",
                "Artists": ["Ado"],
                "ParentIndexNumber": 1,
                "IndexNumber": 1,
                "ProductionYear": 2022,
                "RunTimeTicks": 18 * TICKS_PER_SEC,
                "IsFolder": False,
                "ImageTags": {"Primary": "p-alb1"},
                "AlbumPrimaryImageTag": "p-alb1",
                "MediaSources": [{"Id": "src-trk1", "MediaStreams": [{"Index": 0, "Type": "Audio", "Codec": "flac", "Channels": 2}]}],
                "UserData": {"PlaybackPositionTicks": 0, "Played": False},
            },
            "trk-2": {
                "Id": "trk-2",
                "Name": "Odo",
                "Type": "Audio",
                "ParentId": "alb-1",
                "AlbumId": "alb-1",
                "Album": "Kyogen",
                "AlbumArtist": "Ado",
                "Artists": ["Ado"],
                "ParentIndexNumber": 1,
                "IndexNumber": 2,
                "ProductionYear": 2022,
                "RunTimeTicks": 18 * TICKS_PER_SEC,
                "IsFolder": False,
                "ImageTags": {"Primary": "p-alb1"},
                "AlbumPrimaryImageTag": "p-alb1",
                "MediaSources": [{"Id": "src-trk2", "MediaStreams": [{"Index": 0, "Type": "Audio", "Codec": "flac", "Channels": 2}]}],
                "UserData": {"PlaybackPositionTicks": 0, "Played": False},
            },
            "pl-1": {
                "Id": "pl-1",
                "Name": "Late Night Synth",
                "Type": "Playlist",
                "ParentId": "view-playlists",
                "ChildCount": 5,
                "IsFolder": True,
                "Overview": "Music playlist nested under the Music library sub-tab.",
                "ImageTags": {"Primary": "p-pl1"},
                "UserData": {"PlaybackPositionTicks": 0, "Played": False},
            },
        }


class MockJellyfinHandler(http.server.BaseHTTPRequestHandler):
    server: "MockJellyfinHttpServer"

    def log_message(self, format: str, *args) -> None:
        return

    def _send_json(self, code: int, obj: object) -> None:
        data = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _send_text(self, code: int, text: str, ctype: str = "text/plain; charset=utf-8") -> None:
        data = text.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _read_body(self) -> bytes:
        length = int(self.headers.get("Content-Length", "0") or "0")
        return self.rfile.read(length) if length > 0 else b""

    def _extract_token(self, query: dict[str, list[str]]) -> str:
        if "api_key" in query and query["api_key"]:
            return query["api_key"][0]
        if tok := self.headers.get("X-Emby-Token"):
            return tok.strip()
        for hdr in (self.headers.get("Authorization", ""), self.headers.get("X-Emby-Authorization", "")):
            if 'Token="' in hdr:
                return hdr.split('Token="', 1)[1].split('"', 1)[0]
        return ""

    def _require_auth(self, query: dict[str, list[str]]) -> bool:
        tok = self._extract_token(query)
        if tok in self.server.state.valid_tokens:
            return True
        with self.server.state.lock:
            self.server.state.audit["auth_failures"] += 1
        self._send_text(401, "Unauthorized")
        return False

    def _serve_file_range(self, file_path: Path, ctype: str) -> None:
        data = file_path.read_bytes()
        total = len(data)
        range_hdr = self.headers.get("Range")
        if range_hdr and range_hdr.startswith("bytes="):
            spec = range_hdr[len("bytes="):].split(",")[0].strip()
            parts = spec.split("-")
            start = int(parts[0]) if parts[0] else 0
            end = int(parts[1]) if len(parts) > 1 and parts[1] else total - 1
            start = max(0, min(start, total - 1))
            end = max(start, min(end, total - 1))
            slice_bytes = data[start : end + 1]
            self.send_response(206)
            self.send_header("Content-Type", ctype)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Range", f"bytes {start}-{end}/{total}")
            self.send_header("Content-Length", str(len(slice_bytes)))
            self.end_headers()
            try:
                self.wfile.write(slice_bytes)
            except BrokenPipeError:
                pass
            with self.server.state.lock:
                self.server.state.audit["stream_range_206"] += 1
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

        if path == "/System/Info/Public":
            with st.lock:
                st.audit["probed"] = True
            self._send_json(200, {"ServerName": "Mock Jellyfin Lab", "Version": "10.10.3", "Id": "mock-srv-1"})
            return

        if path == "/QuickConnect/Connect":
            sec = (query.get("secret") or [""])[0]
            with st.lock:
                st.qc_polls += 1
                st.audit["quick_connect_polls"] = st.qc_polls
                authed = (sec == "qc-sec-1" and st.qc_polls >= 2)
            self._send_json(200, {"Code": "482913", "Secret": sec, "Authenticated": authed})
            return

        if (path.startswith("/Videos/") or path.startswith("/Audio/")) and path.endswith("/stream"):
            tok = (query.get("api_key") or query.get("ApiKey") or [""])[0]
            if tok not in st.valid_tokens and not self._has_valid_auth(query):
                self._send_text(401, "Missing api_key")
                return
            self._serve_file_range(st.assets["mkv"], "video/x-matroska")
            return

        if path.startswith("/Videos/") and path.endswith("/transcode.mp4"):
            tok = (query.get("api_key") or query.get("ApiKey") or [""])[0]
            if tok not in st.valid_tokens and not self._has_valid_auth(query):
                self._send_text(401, "Missing api_key")
                return
            with st.lock:
                st.audit["transcode_stream_hits"] += 1
            self._serve_file_range(st.assets["mkv"], "video/x-matroska")
            return

        if path.startswith("/Videos/") and "/Subtitles/" in path and path.endswith("Stream.srt"):
            if "api_key" not in query or query["api_key"][0] not in st.valid_tokens:
                with st.lock:
                    st.audit["ext_sub_401_missing_key"] += 1
                self._send_text(401, "Subtitle requires api_key")
                return
            with st.lock:
                st.audit["ext_sub_hits"] += 1
            data = st.assets["ext_srt"].read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return

        if path.startswith("/Videos/") and "/Trickplay/" in path and path.endswith(".jpg"):
            if not self._require_auth(query):
                return
            with st.lock:
                st.audit["trickplay_fetched"] += 1
            data = st.assets["trickplay"].read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "image/jpeg")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return

        if not self._require_auth(query):
            return

        if path.startswith("/Audio/") and path.endswith("/Lyrics"):
            with st.lock:
                st.audit["lyrics_fetched"] += 1
            self._send_json(200, {
                "Metadata": {"Title": "Readymade", "Artist": "Ado"},
                "Lyrics": [
                    {"Start": 0, "Text": "大人になればなるほど (Otona ni nareba naru hodo)"},
                    {"Start": 4 * TICKS_PER_SEC, "Text": "レディメイドの笑顔で — Readymade smile"},
                    {"Start": 9 * TICKS_PER_SEC, "Text": "夜空に響くメロディ — Melody across the night sky"},
                    {"Start": 14 * TICKS_PER_SEC, "Text": "デュアルスクリーンで歌おう"},
                ],
            })
            return

        if path.startswith("/Items/") and path.endswith("/InstantMix"):
            with st.lock:
                st.audit["instant_mix_fetched"] += 1
            self._send_json(200, {"Items": [st.items["trk-2"], st.items["trk-1"]]})
            return

        if path.startswith("/Items/") and path.endswith("/Similar"):
            with st.lock:
                st.audit["similar_fetched"] += 1
            self._send_json(200, {"Items": [st.items["ser-1"], st.items["ep-1"]]})
            return

        if path.startswith("/Items/") and "/Images/" in path:
            accept = self.headers.get("Accept", "")
            with st.lock:
                if accept.strip() == "application/json":
                    st.audit["image_accept_ok"] = False
                if "/Backdrop" in path:
                    st.audit["images_backdrop"] += 1
                else:
                    st.audit["images_primary"] += 1
            img_path = st.assets["backdrop"] if "/Backdrop" in path else st.assets["poster"]
            data = img_path.read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "image/png")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return

        if path == "/Users/u-1/Views":
            with st.lock:
                st.audit["views_fetched"] += 1
            self._send_json(200, {
                "Items": [
                    {"Id": "view-movies", "Name": "Movies", "CollectionType": "movies"},
                    {"Id": "view-tv", "Name": "TV Shows", "CollectionType": "tvshows"},
                    {"Id": "view-music", "Name": "Music", "CollectionType": "music"},
                    {"Id": "view-playlists", "Name": "Playlists", "CollectionType": "playlists"},
                ]
            })
            return

        if path == "/Users/u-1/Items/Resume":
            with st.lock:
                st.audit["resume_fetched"] += 1
            self._send_json(200, {"Items": [st.items["ep-1"]]})
            return

        if path == "/Shows/NextUp":
            with st.lock:
                st.audit["nextup_fetched"] += 1
            self._send_json(200, {"Items": [st.items["ep-2"]]})
            return

        if path == "/Users/u-1/Items/Latest":
            with st.lock:
                st.audit["latest_fetched"] += 1
            self._send_json(200, [st.items["mov-1"], st.items["ep-2"]])
            return

        if path == "/Users/u-1/Items":
            parent_id = (query.get("ParentId") or [""])[0]
            search = (query.get("SearchTerm") or [""])[0]
            inc_types_raw = (query.get("IncludeItemTypes") or [""])[0]
            inc_types = {t.strip() for t in inc_types_raw.split(",") if t.strip()}
            sort_by = (query.get("SortBy") or [""])[0]
            sort_order = (query.get("SortOrder") or ["Ascending"])[0]
            filters = (query.get("Filters") or [""])[0]
            recursive = (query.get("Recursive") or [""])[0].lower() == "true"
            start_index = int((query.get("StartIndex") or ["0"])[0] or "0")
            limit = int((query.get("Limit") or ["250"])[0] or "250")
            with st.lock:
                if sort_by:
                    st.audit["last_sort_by"] = sort_by
                if filters:
                    st.audit["last_filters"] = filters
                if start_index > 0:
                    st.audit["paginated_start_index"] = start_index
                if inc_types_raw:
                    st.audit["last_include_types"] = inc_types_raw
                if recursive:
                    st.audit["recursive_queries"] = int(st.audit.get("recursive_queries", 0)) + 1
            if search:
                with st.lock:
                    st.audit["search_terms"].append(search)
                    st.audit["last_search_parent_id"] = parent_id
                low = search.lower()
                matched = [
                    it for it in st.items.values()
                    if (low in it["Name"].lower() or low in it.get("SeriesName", "").lower())
                    and (not parent_id or it.get("ParentId") == parent_id)
                ]
                self._send_json(200, {"TotalRecordCount": len(matched), "Items": matched})
                return
            if start_index > 0:
                self._send_json(200, {"TotalRecordCount": start_index + 1, "Items": [st.items["ep-2"]]})
                return
            matched = [
                it for it in st.items.values()
                if (not parent_id or it.get("ParentId") == parent_id)
                and (not inc_types or it.get("Type") in inc_types)
                and ("IsUnplayed" not in filters or not it.get("UserData", {}).get("Played", False))
                and ("IsFavorite" not in filters or bool(it.get("UserData", {}).get("IsFavorite", False)))
            ]
            reverse = (sort_order.lower() == "descending")
            if "DateCreated" in sort_by:
                matched.sort(key=lambda it: (it.get("DateCreated", ""), it.get("Name", "").lower()), reverse=reverse)
            elif "ProductionYear" in sort_by:
                matched.sort(key=lambda it: (int(it.get("ProductionYear") or 0), it.get("Name", "").lower()), reverse=reverse)
            elif "SortName" in sort_by:
                matched.sort(key=lambda it: (int(it.get("ParentIndexNumber") or 0), int(it.get("IndexNumber") or 0), it.get("Name", "").lower()), reverse=reverse)
            self._send_json(200, {"TotalRecordCount": len(matched), "Items": matched[:limit]})
            return

        if path.startswith("/MediaSegments/"):
            with st.lock:
                st.audit["media_segments_fetched"] += 1
            self._send_json(200, {
                "Items": [
                    {"Type": "Intro", "StartTicks": 1 * TICKS_PER_SEC, "EndTicks": 6 * TICKS_PER_SEC},
                    {"Type": "Outro", "StartTicks": 13 * TICKS_PER_SEC, "EndTicks": 17 * TICKS_PER_SEC},
                ]
            })
            return

        if path.startswith("/Users/u-1/Items/"):
            item_id = path.rsplit("/", 1)[-1]
            if item_id in st.items:
                self._send_json(200, st.items[item_id])
            else:
                self._send_text(404, "Not found")
            return

        self._send_text(404, f"Unhandled GET: {path}")

    def do_POST(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        query = urllib.parse.parse_qs(parsed.query)
        raw_body = self._read_body()
        st = self.server.state

        if path == "/QuickConnect/Initiate":
            with st.lock:
                st.audit["quick_connect_initiated"] = True
                if not raw_body and self.headers.get("Content-Type", "") == "application/json":
                    st.audit["init_no_content_type_or_empty_ok"] = False
            self._send_json(200, {"Code": "482913", "Secret": "qc-sec-1", "Authenticated": False})
            return

        if path == "/Users/AuthenticateWithQuickConnect":
            payload = json.loads(raw_body.decode("utf-8")) if raw_body else {}
            if payload.get("Secret") != "qc-sec-1":
                self._send_text(401, "Invalid Quick Connect secret")
                return
            with st.lock:
                st.audit["quick_connect_authed"] = True
            self._send_json(200, {"AccessToken": "tok-qc-1", "User": {"Id": "u-1", "Name": "tester"}})
            return

        if path == "/Users/AuthenticateByName":
            payload = json.loads(raw_body.decode("utf-8")) if raw_body else {}
            if payload.get("Username") == "tester" and payload.get("Pw") == "secret123":
                with st.lock:
                    st.audit["password_authed"] = True
                self._send_json(200, {"AccessToken": "tok-pw-1", "User": {"Id": "u-1", "Name": "tester"}})
            else:
                with st.lock:
                    st.audit["bad_password_401"] = True
                self._send_text(401, "Invalid username or password")
            return

        if not self._require_auth(query):
            return

        if path == "/Sessions/Capabilities/Full":
            with st.lock:
                st.audit["capabilities_reported"] += 1
            self.send_response(204)
            self.end_headers()
            return

        if path.startswith("/Users/u-1/PlayedItems/"):
            item_id = path.rsplit("/", 1)[-1]
            with st.lock:
                st.audit["played_posts"] += 1
                ud = st.items.get(item_id, {}).setdefault("UserData", {})
                ud["Played"] = True
                ud["PlaybackPositionTicks"] = 0
                resp = dict(ud)
            self._send_json(200, resp)
            return

        if path.startswith("/Users/u-1/FavoriteItems/"):
            item_id = path.rsplit("/", 1)[-1]
            with st.lock:
                st.audit["favorite_posts"] += 1
                ud = st.items.get(item_id, {}).setdefault("UserData", {})
                ud["IsFavorite"] = True
                resp = dict(ud)
            self._send_json(200, resp)
            return

        if path.startswith("/Items/") and path.endswith("/PlaybackInfo"):
            item_id = path.split("/")[2]
            payload = json.loads(raw_body.decode("utf-8")) if raw_body else {}
            direct = bool(payload.get("EnableDirectPlay", True))
            max_br = int(payload.get("MaxStreamingBitrate", 0) or 0)
            dp = payload.get("DeviceProfile") or {}
            dp_codecs = [p.get("VideoCodec", "") for p in dp.get("DirectPlayProfiles", [])]
            has_av1 = any("av1" in c.lower() for c in dp_codecs)
            cp = dp.get("CodecProfiles") or []
            has_1080p_cap = any(
                any(cond.get("Property") == "Width" and cond.get("Value") == "1920" for cond in p.get("Conditions", []))
                for p in cp
            )
            with st.lock:
                st.audit["device_profile_no_av1"] = not has_av1
                if has_1080p_cap:
                    st.audit["device_profile_1080p_cap"] = True
            # 720p mock item Direct Plays at >=10 Mbps (and 0=Original); transcodes when capped <=8 Mbps
            is_transcode = (not direct) or (0 < max_br <= 8_000_000)

            item = st.items.get(item_id, st.items["ep-1"])
            src_streams = list(item["MediaSources"][0]["MediaStreams"])
            # Include external subtitle WITHOUT api_key to test client auth appending!
            src_streams.append({
                "Type": "Subtitle",
                "Index": 4,
                "Codec": "srt",
                "Language": "eng",
                "DisplayTitle": "External SRT",
                "IsExternal": True,
                "DeliveryMethod": "External",
                "DeliveryUrl": f"/Videos/{item_id}/src-1/Subtitles/4/0/Stream.srt",
            })

            ms = {
                "Id": f"src-{item_id}",
                "SupportsDirectPlay": not is_transcode,
                "MediaStreams": src_streams,
            }
            if is_transcode:
                ms["TranscodingUrl"] = f"/Videos/{item_id}/transcode.mp4?PlaySessionId=ps-1"
                with st.lock:
                    st.audit["playback_info_transcode"] += 1
            else:
                with st.lock:
                    st.audit["playback_info_direct"] += 1

            self._send_json(200, {
                "PlaySessionId": "ps-1",
                "MediaSources": [ms],
                "Chapters": CHAPTERS_JSON,
            })
            return

        if path == "/Sessions/Playing":
            payload = json.loads(raw_body.decode("utf-8")) if raw_body else {}
            with st.lock:
                st.audit["sessions_start"].append(payload)
            self.send_response(204)
            self.end_headers()
            return

        if path == "/Sessions/Playing/Progress":
            payload = json.loads(raw_body.decode("utf-8")) if raw_body else {}
            with st.lock:
                st.audit["sessions_progress"].append(payload)
            self.send_response(204)
            self.end_headers()
            return

        if path == "/Sessions/Playing/Stopped":
            payload = json.loads(raw_body.decode("utf-8")) if raw_body else {}
            item_id = payload.get("ItemId")
            pos_ticks = int(payload.get("PositionTicks", 0) or 0)
            with st.lock:
                st.audit["sessions_stopped"].append(payload)
                if item_id in st.items:
                    st.items[item_id].setdefault("UserData", {})["PlaybackPositionTicks"] = pos_ticks
            self.send_response(204)
            self.end_headers()
            return

        self._send_text(404, f"Unhandled POST: {path}")

    def do_DELETE(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        query = urllib.parse.parse_qs(parsed.query)
        st = self.server.state

        if not self._require_auth(query):
            return

        if path.startswith("/Users/u-1/PlayedItems/"):
            item_id = path.rsplit("/", 1)[-1]
            with st.lock:
                st.audit["played_deletes"] += 1
                ud = st.items.get(item_id, {}).setdefault("UserData", {})
                ud["Played"] = False
                resp = dict(ud)
            self._send_json(200, resp)
            return

        if path.startswith("/Users/u-1/FavoriteItems/"):
            item_id = path.rsplit("/", 1)[-1]
            with st.lock:
                st.audit["favorite_deletes"] += 1
                ud = st.items.get(item_id, {}).setdefault("UserData", {})
                ud["IsFavorite"] = False
                resp = dict(ud)
            self._send_json(200, resp)
            return

        if path == "/Videos/ActiveEncodings":
            with st.lock:
                st.audit["active_encodings_deleted"] += 1
            self.send_response(204)
            self.end_headers()
            return

        self._send_text(404, f"Unhandled DELETE: {path}")


class MockJellyfinHttpServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True

    def __init__(self, addr: tuple[str, int], state: ServerState) -> None:
        self.state = state
        super().__init__(addr, MockJellyfinHandler)


def main() -> int:
    parser = argparse.ArgumentParser(description="Mock Jellyfin server for DuoFin hardware selftest")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=18096)
    parser.add_argument("--media-dir", required=True)
    args = parser.parse_args()

    assets = ensure_test_assets(Path(args.media_dir))
    state = ServerState(assets)
    srv = MockJellyfinHttpServer((args.host, args.port), state)
    print(f"MOCK_JELLYFIN_READY http://{args.host}:{args.port}", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        srv.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
