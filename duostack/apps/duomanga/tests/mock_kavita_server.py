#!/usr/bin/env python3
"""Faithful local Kavita REST + OPDS-PSE mock server for DuoManga hardware testing."""

from __future__ import annotations

import argparse
import http.server
import json
import socketserver
import struct
import sys
import threading
import urllib.parse
import zlib


def make_png(width: int, height: int, rgb_fn) -> bytes:
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        rows.extend(rgb_fn(y, width))

    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(rows), 4))
        + chunk(b"IEND", b"")
    )


def make_cover_png(r1: int, g1: int, b1: int, r2: int, g2: int, b2: int) -> bytes:
    def row(y: int, w: int) -> bytes:
        t = y / 339.0
        r = int(r1 * (1.0 - t) + r2 * t)
        g = int(g1 * (1.0 - t) + g2 * t)
        b = int(b1 * (1.0 - t) + b2 * t)
        return bytes((r, g, b)) * w
    return make_png(240, 340, row)


def make_comic_page_png(chapter_id: int, page_idx: int, width: int = 720, height: int = 960) -> bytes:
    accent = (168, 85, 247) if chapter_id == 101 else (56, 189, 248)
    gutter = (10, 10, 16)
    paper = (232, 236, 242)
    panel_dark = (24, 28, 38)
    bar_cols = page_idx + 1

    def row(y: int, w: int) -> bytes:
        line = bytearray(w * 3)
        if y < 22 or y >= height - 22 or (435 <= y <= 452):
            px = accent if (y < 6 or y >= height - 6) else gutter
            return bytes(px) * w

        for x in range(w):
            if x < 24 or x >= w - 24 or (y < 435 and 350 <= x <= 368):
                c = gutter
            elif y < 435 and x > 368:
                c = panel_dark
            elif y >= 452 and 80 <= y <= 760 and (x % 96) < 42 and (x // 96) < bar_cols:
                c = accent
            else:
                c = paper
            idx = x * 3
            line[idx] = c[0]
            line[idx + 1] = c[1]
            line[idx + 2] = c[2]
        return bytes(line)

    # Fast band generator avoids pure-python 690k pixel loop per page (~3ms per page)
    bands: dict[tuple[int, int], bytes] = {}
    band_keys = [
        (0, 6, bytes(accent) * width),
        (6, 22, bytes(gutter) * width),
        (height - 22, height - 6, bytes(gutter) * width),
        (height - 6, height, bytes(accent) * width),
        (435, 452, bytes(gutter) * width),
    ]

    def row_fast(y: int, w: int) -> bytes:
        for y0, y1, bdata in band_keys:
            if y0 <= y < y1:
                return bdata
        key = 1 if y < 435 else (2 if (520 <= y <= 760) else 0)
        if key not in bands:
            buf = bytearray()
            for x in range(w):
                if x < 24 or x >= w - 24:
                    buf.extend(gutter)
                elif key == 1:
                    if 350 <= x <= 368:
                        buf.extend(gutter)
                    elif x > 368:
                        buf.extend(panel_dark)
                    else:
                        buf.extend(paper)
                elif key == 2 and (110 <= x <= 110 + bar_cols * 90) and ((x - 110) % 90) < 54:
                    buf.extend(accent)
                else:
                    buf.extend(paper)
            bands[key] = bytes(buf)
        return bands[key]

    return make_png(width, height, row_fast)


class KavitaState:
    def __init__(self) -> None:
        self.lock = threading.Lock()
        self.token = "kavita-jwt-tok"
        self.api_key = "kavita-api-key-1"
        self.covers = {
            1: make_cover_png(168, 85, 247, 76, 29, 149),
            2: make_cover_png(16, 185, 129, 6, 95, 70),
            501: make_cover_png(244, 63, 94, 136, 19, 55),
            601: make_cover_png(245, 158, 11, 146, 64, 14),
        }
        self.pages: dict[tuple[int, int], bytes] = {}
        for cid, cnt in ((101, 5), (102, 5), (201, 4), (5011, 3), (5012, 3), (6011, 3), (6012, 3), (6021, 2)):
            for p in range(cnt):
                self.pages[(cid, p)] = make_comic_page_png(cid, p)

        # Synthetic Suwayomi-Server state (Tachiyomi / Mihon .apk repo compatibility)
        self.suwayomi_repos: list[str] = []
        self.suwayomi_ext_installed = False
        self.suwayomi_in_library = False
        self.suwayomi_chapters_progress: dict[int, tuple[int, bool]] = {5011: (0, False), 5012: (0, False)}

        self.libraries = [
            {"id": 1, "name": "Manga", "type": 0},
            {"id": 2, "name": "Comics", "type": 1},
        ]
        self.series = {
            1: {
                "id": 1,
                "libraryId": 1,
                "name": "Cyber Ronin",
                "localizedName": "Cyber Ronin",
                "libraryName": "Manga",
                "summary": "Dual-screen Kavita test manga across 2 chapters and 10 pages.",
                "format": 1,
                "pages": 10,
                "pagesRead": 1,
            },
            2: {
                "id": 2,
                "libraryId": 2,
                "name": "Starlight Sketchbook",
                "localizedName": "Starlight Sketchbook",
                "libraryName": "Comics",
                "summary": "Second comic series for library & search verification.",
                "format": 1,
                "pages": 4,
                "pagesRead": 0,
            },
        }
        self.volumes = {
            1: [
                {
                    "id": 11,
                    "number": 1,
                    "name": "Volume 1",
                    "chapters": [
                        {
                            "id": 101,
                            "volumeId": 11,
                            "range": "1",
                            "number": "1",
                            "title": "Neon Awakening",
                            "pages": 5,
                            "pagesRead": 1,
                            "isSpecial": False,
                        },
                        {
                            "id": 102,
                            "volumeId": 11,
                            "range": "2",
                            "number": "2",
                            "title": "Rain on Rooftops",
                            "pages": 5,
                            "pagesRead": 0,
                            "isSpecial": False,
                        },
                    ],
                }
            ],
            2: [
                {
                    "id": 21,
                    "number": 1,
                    "name": "Issue 1",
                    "chapters": [
                        {
                            "id": 201,
                            "volumeId": 21,
                            "range": "1",
                            "number": "1",
                            "title": "First Ink",
                            "pages": 4,
                            "pagesRead": 0,
                            "isSpecial": False,
                        }
                    ],
                }
            ],
        }
        self.audit = {
            "pinged": False,
            "bad_login_401": False,
            "logged_in": False,
            "libraries_fetched": 0,
            "on_deck_fetched": 0,
            "volumes_fetched": 0,
            "chapter_info_fetched": 0,
            "covers_fetched": 0,
            "pages_fetched": 0,
            "search_queries": [],
            "progress_events": [],
            "opds_fetched": 0,
            "auth_failures": 0,
            "suwayomi_graphql_calls": 0,
            "suwayomi_ext_installed": False,
            "suwayomi_progress_events": 0,
            "mangayomi_repo_fetched": 0,
            "mangayomi_plugin_fetched": 0,
            "mangayomi_pages_fetched": 0,
        }


class MockKavitaHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt: str, *args) -> None:
        pass

    def _send_json(self, code: int, obj) -> None:
        data = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _send_bytes(self, code: int, ctype: str, data: bytes) -> None:
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _read_body(self) -> bytes:
        n = int(self.headers.get("Content-Length", "0"))
        return self.rfile.read(n) if n > 0 else b""

    def _check_auth(self, query: dict[str, list[str]]) -> bool:
        st: KavitaState = self.server.state
        auth = self.headers.get("Authorization", "")
        key = query.get("apiKey", [""])[0]
        if auth == f"Bearer {st.token}" or key == st.api_key:
            return True
        with st.lock:
            st.audit["auth_failures"] += 1
        self._send_bytes(401, "text/plain", b"Unauthorized")
        return False

    def do_GET(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        qs = urllib.parse.parse_qs(parsed.query)
        st: KavitaState = self.server.state

        if path == "/__test/audit":
            with st.lock:
                self._send_json(200, st.audit)
            return

        if path == "/api/Server/server-info":
            with st.lock:
                st.audit["pinged"] = True
            self._send_json(200, {"kavitaVersion": "0.8.4.0"})
            return

        # --- Synthetic Suwayomi-Server image assets (no Kavita Bearer required) ---
        if path == "/api/v1/manga/501/thumbnail":
            self._send_bytes(200, "image/png", st.covers[501])
            return
        if path.startswith("/api/v1/manga/501/chapter/"):
            parts = path.strip("/").split("/")
            # api/v1/manga/501/chapter/<cid>/page/<idx>
            if len(parts) == 8 and parts[6] == "page":
                cid = int(parts[5])
                pg = int(parts[7])
                png = st.pages.get((cid, pg))
                if png is not None:
                    self._send_bytes(200, "image/png", png)
                    return

        # --- Synthetic Mangayomi JS Repository & Synthetic HTML Manga Fixture ---
        if path == "/mangayomi/index_mirror.json":
            host = self.headers.get("Host", "127.0.0.1:18098")
            with st.lock:
                st.audit["mangayomi_repo_fetched"] += 1
            repo = [
                {
                    "id": "mock-manga-mirror",
                    "name": "Mock Manga Mirror",
                    "lang": "en",
                    "version": "1.1.0",
                    "iconUrl": f"http://{host}/mangayomi/cover/601.png",
                    "sourceCodeUrl": f"http://{host}/mangayomi/plugins/mock-manga.js",
                    "baseUrl": f"http://{host}/mangayomi/site",
                    "isNsfw": False,
                    "itemType": 0,
                }
            ]
            self._send_json(200, repo)
            return

        if path == "/mangayomi/index.json":
            host = self.headers.get("Host", "127.0.0.1:18098")
            with st.lock:
                st.audit["mangayomi_repo_fetched"] += 1
            repo = [
                {
                    "id": "mock-manga-js",
                    "name": "Mock Manga JS",
                    "lang": "en",
                    "version": "1.0.0",
                    "iconUrl": f"http://{host}/mangayomi/cover/601.png",
                    "sourceCodeUrl": f"http://{host}/mangayomi/plugins/mock-manga.js",
                    "baseUrl": f"http://{host}/mangayomi/site",
                    "isNsfw": False,
                    "itemType": 0,
                    "sourceCodeLanguage": 1,
                },
                {
                    "id": "mock-manga-jp",
                    "name": "Shonen Raw JP",
                    "lang": "ja",
                    "version": "1.2.0",
                    "iconUrl": f"http://{host}/mangayomi/cover/601.png",
                    "sourceCodeUrl": f"http://{host}/mangayomi/plugins/mock-manga.js",
                    "baseUrl": f"http://{host}/mangayomi/site",
                    "isNsfw": False,
                    "itemType": 0,
                    "sourceCodeLanguage": 1,
                },
                {
                    "id": "mock-dart-ignored",
                    "name": "Dart Only Source",
                    "lang": "en",
                    "version": "1.0.0",
                    "iconUrl": f"http://{host}/mangayomi/cover/601.png",
                    "sourceCodeUrl": f"http://{host}/mangayomi/plugins/ignored.dart",
                    "baseUrl": f"http://{host}/mangayomi/site",
                    "isNsfw": False,
                    "itemType": 0,
                    "sourceCodeLanguage": 0,
                },
            ]
            self._send_json(200, repo)
            return

        if path == "/mangayomi/plugins/mock-manga.js":
            with st.lock:
                st.audit["mangayomi_plugin_fetched"] += 1
            js_plugin = r"""
class DefaultExtension extends MProvider {
  getHeaders(url) {
    return { "Referer": this.source.baseUrl || url };
  }
  async getPopular(page) {
    const res = await new Client().get(this.source.baseUrl + "/popular?page=" + page);
    const doc = new Document(res.body);
    const list = doc.select(".manga-card").map(el => ({
      name: el.selectFirst(".title").text,
      link: el.selectFirst("a").getHref,
      imageUrl: el.selectFirst("img").getSrc
    }));
    return { list, hasNextPage: false };
  }
  async getLatestUpdates(page) {
    return this.getPopular(page);
  }
  async search(query, page, filters) {
    const pop = await this.getPopular(page);
    const low = String(query || "").toLowerCase();
    return {
      list: pop.list.filter(m => m.name.toLowerCase().includes(low)),
      hasNextPage: false
    };
  }
  async getDetail(url) {
    const prefs = new SharedPreferences();
    prefs.set("lastViewed", url);
    const res = await new Client().get(url);
    const doc = new Document(res.body);
    const chapters = doc.select(".ch-list a").map(a => ({
      name: a.text,
      url: a.getHref
    }));
    return {
      name: doc.selectFirst("h1.manga-title").text,
      author: doc.selectFirst(".author").text,
      description: doc.selectFirst(".desc").text,
      status: 0,
      genre: ["Action", "Sci-Fi"],
      imageUrl: doc.selectFirst("img.cover").getSrc,
      chapters
    };
  }
  async getPageList(url) {
    const res = await new Client().get(url);
    const doc = new Document(res.body);
    return doc.select(".reader-pages img").map(img => img.getSrc);
  }
}
"""
            self._send_bytes(200, "application/javascript; charset=utf-8", js_plugin.encode("utf-8"))
            return

        if path == "/mangayomi/cover/601.png":
            self._send_bytes(200, "image/png", st.covers[601])
            return

        if path.startswith("/mangayomi/page/"):
            parts = path.strip("/").split("/")
            # mangayomi/page/<cid>/<idx>.png
            if len(parts) == 4:
                cid = int(parts[2])
                pg = int(parts[3].split(".")[0])
                png = st.pages.get((cid, pg))
                if png is not None:
                    with st.lock:
                        st.audit["mangayomi_pages_fetched"] += 1
                    self._send_bytes(200, "image/png", png)
                    return

        if path == "/mangayomi/site/popular":
            host = self.headers.get("Host", "127.0.0.1:18098")
            html = (
                "<html><body>"
                "<div class='manga-card'>"
                f"<a href='http://{host}/mangayomi/site/manga/clockwork'>"
                f"<img src='http://{host}/mangayomi/cover/601.png'/>"
                "<span class='title'>Clockwork Blade</span>"
                "</a></div>"
                "<div class='manga-card'>"
                f"<a href='http://{host}/mangayomi/site/manga/solar'>"
                f"<img src='http://{host}/mangayomi/cover/601.png'/>"
                "<span class='title'>Solar Samurai</span>"
                "</a></div>"
                "<div class='manga-card'>"
                f"<a href='http://{host}/mangayomi/site/manga/broken'>"
                f"<img src='http://{host}/mangayomi/cover/601.png'/>"
                "<span class='title'>Broken Ghost Manga</span>"
                "</a></div>"
                "</body></html>"
            )
            self._send_bytes(200, "text/html; charset=utf-8", html.encode("utf-8"))
            return

        if path == "/mangayomi/site/manga/clockwork":
            host = self.headers.get("Host", "127.0.0.1:18098")
            # Intentionally newest-first (Ch. 2 then Ch. 1) so MangayomiEngine ascending sort is tested!
            html = (
                "<html><body>"
                "<h1 class='manga-title'>Clockwork Blade</h1>"
                "<div class='author'>K. Sato</div>"
                "<div class='desc'>On-device QuickJS-NG Mangayomi test series.</div>"
                f"<img class='cover' src='http://{host}/mangayomi/cover/601.png'/>"
                "<div class='ch-list'>"
                f"<a href='http://{host}/mangayomi/site/chapter/6012'>Chapter 2: Iron Horizon</a>"
                f"<a href='http://{host}/mangayomi/site/chapter/6011'>Chapter 1: Gears Awake</a>"
                "</div></body></html>"
            )
            self._send_bytes(200, "text/html; charset=utf-8", html.encode("utf-8"))
            return

        if path == "/mangayomi/site/manga/solar":
            host = self.headers.get("Host", "127.0.0.1:18098")
            html = (
                "<html><body>"
                "<h1 class='manga-title'>Solar Samurai</h1>"
                "<div class='author'>H. Tanaka</div>"
                "<div class='desc'>Second readable manga fixture for Discover & Badge testing.</div>"
                f"<img class='cover' src='http://{host}/mangayomi/cover/601.png'/>"
                "<div class='ch-list'>"
                f"<a href='http://{host}/mangayomi/site/chapter/6021'>Chapter 1: Dawn Edge</a>"
                "</div></body></html>"
            )
            self._send_bytes(200, "text/html; charset=utf-8", html.encode("utf-8"))
            return

        if path == "/mangayomi/site/manga/broken":
            host = self.headers.get("Host", "127.0.0.1:18098")
            html = (
                "<html><body>"
                "<h1 class='manga-title'>Broken Ghost Manga</h1>"
                "<div class='author'>Unknown</div>"
                "<div class='desc'>Zero-chapter broken manga fixture for persistent readability health.</div>"
                f"<img class='cover' src='http://{host}/mangayomi/cover/601.png'/>"
                "<div class='ch-list'></div></body></html>"
            )
            self._send_bytes(200, "text/html; charset=utf-8", html.encode("utf-8"))
            return

        if path in ("/mangayomi/site/chapter/6011", "/mangayomi/site/chapter/6012", "/mangayomi/site/chapter/6021"):
            cid = 6011 if path.endswith("6011") else (6012 if path.endswith("6012") else 6021)
            cnt = 2 if cid == 6021 else 3
            host = self.headers.get("Host", "127.0.0.1:18098")
            imgs = "".join(f"<img src='http://{host}/mangayomi/page/{cid}/{p}.png'/>" for p in range(cnt))
            html = f"<html><body><div class='reader-pages'>{imgs}</div></body></html>"
            self._send_bytes(200, "text/html; charset=utf-8", html.encode("utf-8"))
            return

        if path.startswith("/api/opds/"):
            key = path.rsplit("/", 1)[-1]
            if key != st.api_key:
                self._send_bytes(401, "text/plain", b"Invalid OPDS key")
                return
            with st.lock:
                st.audit["opds_fetched"] += 1
            host = self.headers.get("Host", "127.0.0.1:18098")
            xml = (
                '<?xml version="1.0" encoding="utf-8"?>'
                '<feed xmlns="http://www.w3.org/2005/Atom" '
                'xmlns:pse="http://vaemendis.net/opds-pse/ns">'
                '<title>Kavita OPDS Shelf</title>'
                '<entry>'
                '<id>opds-series-2</id>'
                '<title>Starlight OPDS Edition</title>'
                f'<link rel="http://opds-spec.org/image/thumbnail" href="http://{host}/api/Image/series-cover?seriesId=2&amp;apiKey={st.api_key}"/>'
                f'<link rel="http://vaemendis.net/opds-pse/stream" type="image/png" '
                f'href="http://{host}/api/Reader/image?chapterId=201&amp;page={{pageNumber}}&amp;apiKey={st.api_key}" '
                'pse:count="4" pse:lastRead="1"/>'
                '</entry>'
                '</feed>'
            ).encode("utf-8")
            self._send_bytes(200, "application/atom+xml; charset=utf-8", xml)
            return

        if not self._check_auth(qs):
            return

        if path == "/api/Library/libraries":
            with st.lock:
                st.audit["libraries_fetched"] += 1
            self._send_json(200, st.libraries)
            return

        if path == "/api/Search/search":
            q = qs.get("queryString", [""])[0]
            with st.lock:
                st.audit["search_queries"].append(q)
            low = q.lower()
            matches = [
                {
                    "seriesId": s["id"],
                    "libraryId": s["libraryId"],
                    "name": s["name"],
                    "localizedName": s["localizedName"],
                    "libraryName": s["libraryName"],
                    "format": s["format"],
                }
                for s in st.series.values()
                if low in s["name"].lower()
            ]
            self._send_json(200, {"series": matches})
            return

        if path == "/api/Series/volumes":
            sid = int(qs.get("seriesId", ["1"])[0])
            with st.lock:
                st.audit["volumes_fetched"] += 1
                vols = st.volumes.get(sid, [])
            self._send_json(200, vols)
            return

        if path == "/api/Image/series-cover":
            sid = int(qs.get("seriesId", ["1"])[0])
            with st.lock:
                st.audit["covers_fetched"] += 1
            png = st.covers.get(sid, st.covers[1])
            self._send_bytes(200, "image/png", png)
            return

        if path == "/api/Reader/image":
            cid = int(qs.get("chapterId", ["101"])[0])
            pg = int(qs.get("page", ["0"])[0])
            png = st.pages.get((cid, pg))
            if png is None:
                self._send_bytes(404, "text/plain", b"Page not found")
                return
            with st.lock:
                st.audit["pages_fetched"] += 1
            self._send_bytes(200, "image/png", png)
            return

        if path == "/api/Reader/chapter-info":
            cid = int(qs.get("chapterId", ["101"])[0])
            pages = 5
            fmt = 1
            with st.lock:
                st.audit["chapter_info_fetched"] += 1
                for sid, vols in st.volumes.items():
                    for v in vols:
                        for c in v["chapters"]:
                            if c["id"] == cid:
                                pages = int(c.get("pages", 5))
                                fmt = int(st.series.get(sid, {}).get("format", 1))
            self._send_json(200, {"pages": pages, "seriesFormat": fmt, "chapterId": cid})
            return

        if path == "/api/Reader/get-progress":
            cid = int(qs.get("chapterId", ["101"])[0])
            found = 0
            with st.lock:
                for vols in st.volumes.values():
                    for v in vols:
                        for c in v["chapters"]:
                            if c["id"] == cid:
                                found = c["pagesRead"]
            self._send_json(200, {"chapterId": cid, "pageNum": found})
            return

        self._send_bytes(404, "text/plain", b"Not found")

    def do_POST(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        qs = urllib.parse.parse_qs(parsed.query)
        raw = self._read_body()
        st: KavitaState = self.server.state

        if path == "/api/graphql":
            payload = json.loads(raw.decode("utf-8")) if raw else {}
            q = payload.get("query", "")
            v = payload.get("variables", {}) or {}
            with st.lock:
                st.audit["suwayomi_graphql_calls"] += 1

            if "aboutServer" in q:
                self._send_json(200, {"data": {"aboutServer": {"name": "Suwayomi-Server", "version": "v1.1.1"}}})
                return
            if "setSettings" in q:
                repos = list(v.get("repos", []))
                with st.lock:
                    st.suwayomi_repos = repos
                self._send_json(200, {"data": {"setSettings": {"settings": {"extensionRepos": repos}}}})
                return
            if "settings" in q and "extensionRepos" in q:
                with st.lock:
                    repos = list(st.suwayomi_repos)
                self._send_json(200, {"data": {"settings": {"extensionRepos": repos}}})
                return
            if "fetchExtensions" in q:
                with st.lock:
                    has_repo = len(st.suwayomi_repos) > 0
                    installed = st.suwayomi_ext_installed
                exts = []
                if has_repo or installed:
                    exts.append({
                        "pkgName": "eu.kanade.tachiyomi.extension.en.mocktachi",
                        "name": "MockTachi Source",
                        "lang": "en",
                        "versionName": "1.4.2",
                        "iconUrl": "/api/v1/manga/501/thumbnail",
                        "isInstalled": installed,
                        "hasUpdate": False,
                        "isNsfw": False,
                        "repo": st.suwayomi_repos[0] if has_repo else "",
                    })
                self._send_json(200, {"data": {"fetchExtensions": {"extensions": exts}}})
                return
            if "updateExtension" in q:
                with st.lock:
                    if v.get("install") or v.get("update"):
                        st.suwayomi_ext_installed = True
                        st.audit["suwayomi_ext_installed"] = True
                    elif v.get("uninstall"):
                        st.suwayomi_ext_installed = False
                    installed = st.suwayomi_ext_installed
                ext = {
                    "pkgName": v.get("id", "eu.kanade.tachiyomi.extension.en.mocktachi"),
                    "name": "MockTachi Source",
                    "lang": "en",
                    "versionName": "1.4.2",
                    "iconUrl": "/api/v1/manga/501/thumbnail",
                    "isInstalled": installed,
                    "hasUpdate": False,
                    "isNsfw": False,
                    "repo": st.suwayomi_repos[0] if st.suwayomi_repos else "",
                }
                self._send_json(200, {"data": {"updateExtension": {"extension": ext}}})
                return
            if "sources" in q and "nodes" in q:
                with st.lock:
                    installed = st.suwayomi_ext_installed
                nodes = []
                if installed:
                    nodes.append({
                        "id": "9001",
                        "name": "MockTachi",
                        "displayName": "MockTachi (EN)",
                        "lang": "en",
                        "iconUrl": "/api/v1/manga/501/thumbnail",
                        "supportsLatest": True,
                    })
                self._send_json(200, {"data": {"sources": {"nodes": nodes}}})
                return
            if "fetchSourceManga" in q:
                with st.lock:
                    in_lib = st.suwayomi_in_library
                mangas = [{
                    "id": 501,
                    "title": "Tachi Ronin Chronicles",
                    "thumbnailUrl": "/api/v1/manga/501/thumbnail",
                    "inLibrary": in_lib,
                    "sourceId": "9001",
                }]
                self._send_json(200, {"data": {"fetchSourceManga": {"hasNextPage": False, "mangas": mangas}}})
                return
            if "mangas(condition:" in q:
                with st.lock:
                    in_lib = st.suwayomi_in_library
                nodes = []
                if in_lib:
                    nodes.append({
                        "id": 501,
                        "title": "Tachi Ronin Chronicles",
                        "thumbnailUrl": "/api/v1/manga/501/thumbnail",
                        "author": "A. Tachibana",
                        "status": "ONGOING",
                        "description": "Synthetic Tachiyomi/Suwayomi GraphQL manga fixture.",
                        "genre": ["Adventure", "Mecha"],
                        "unreadCount": 2,
                        "sourceId": "9001",
                        "inLibrary": True,
                    })
                self._send_json(200, {"data": {"mangas": {"nodes": nodes}}})
                return
            if "fetchManga(" in q:
                with st.lock:
                    in_lib = st.suwayomi_in_library
                manga = {
                    "id": 501,
                    "title": "Tachi Ronin Chronicles",
                    "thumbnailUrl": "/api/v1/manga/501/thumbnail",
                    "author": "A. Tachibana",
                    "status": "ONGOING",
                    "description": "Synthetic Tachiyomi/Suwayomi GraphQL manga fixture.",
                    "genre": ["Adventure", "Mecha"],
                    "inLibrary": in_lib,
                    "sourceId": "9001",
                }
                self._send_json(200, {"data": {"fetchManga": {"manga": manga}}})
                return
            if "fetchChapters(" in q:
                with st.lock:
                    p1 = st.suwayomi_chapters_progress[5011]
                    p2 = st.suwayomi_chapters_progress[5012]
                # Returned newest-first so ascending sourceOrder sort is verified!
                chapters = [
                    {
                        "id": 5012,
                        "name": "Chapter 2: Neon Fortress",
                        "chapterNumber": 2.0,
                        "pageCount": 3,
                        "isRead": p2[1],
                        "lastPageRead": p2[0],
                        "sourceOrder": 2,
                    },
                    {
                        "id": 5011,
                        "name": "Chapter 1: Blade Protocol",
                        "chapterNumber": 1.0,
                        "pageCount": 3,
                        "isRead": p1[1],
                        "lastPageRead": p1[0],
                        "sourceOrder": 1,
                    },
                ]
                self._send_json(200, {"data": {"fetchChapters": {"chapters": chapters}}})
                return
            if "updateManga(" in q:
                in_lib = bool(v.get("inLib", True))
                with st.lock:
                    st.suwayomi_in_library = in_lib
                self._send_json(200, {"data": {"updateManga": {"manga": {"id": 501, "inLibrary": in_lib}}}})
                return
            if "fetchChapterPages(" in q:
                cid = int(v.get("id", 5011))
                pages = [f"/api/v1/manga/501/chapter/{cid}/page/{p}" for p in range(3)]
                self._send_json(200, {"data": {"fetchChapterPages": {"pages": pages}}})
                return
            if "updateChapter(" in q:
                cid = int(v.get("id", 5011))
                with st.lock:
                    st.suwayomi_chapters_progress[cid] = (int(v.get("page", 0)), bool(v.get("read", False)))
                    st.audit["suwayomi_progress_events"] += 1
                self._send_json(200, {"data": {"updateChapter": {"chapter": {"id": cid}}}})
                return
            self._send_json(200, {"data": {}})
            return

        if path == "/api/Account/login":
            payload = json.loads(raw.decode("utf-8")) if raw else {}
            if payload.get("username") == "reader" and payload.get("password") == "kavita-pass":
                with st.lock:
                    st.audit["logged_in"] = True
                self._send_json(200, {"username": "reader", "token": st.token, "apiKey": st.api_key})
            else:
                with st.lock:
                    st.audit["bad_login_401"] = True
                self._send_bytes(401, "text/plain", b"Invalid username or password")
            return

        if not self._check_auth(qs):
            return

        if path == "/api/Series/on-deck":
            with st.lock:
                st.audit["on_deck_fetched"] += 1
                out = [st.series[1]]
            self._send_json(200, out)
            return

        if path == "/api/Series/all-v2":
            payload = json.loads(raw.decode("utf-8")) if raw else {}
            stmts = payload.get("statements", [])
            target_lib = int(stmts[0]["value"]) if stmts else 0
            out = [s for s in st.series.values() if target_lib == 0 or s["libraryId"] == target_lib]
            self._send_json(200, out)
            return

        if path == "/api/Reader/progress":
            payload = json.loads(raw.decode("utf-8")) if raw else {}
            cid = int(payload.get("chapterId", 0))
            pg = int(payload.get("pageNum", 0))
            with st.lock:
                st.audit["progress_events"].append(payload)
                for vols in st.volumes.values():
                    for v in vols:
                        for c in v["chapters"]:
                            if c["id"] == cid:
                                c["pagesRead"] = pg
            self._send_json(200, {"ok": True})
            return

        self._send_bytes(404, "text/plain", b"Not found")


class MockKavitaServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True

    def __init__(self, addr: tuple[str, int], state: KavitaState) -> None:
        self.state = state
        super().__init__(addr, MockKavitaHandler)


def main() -> int:
    parser = argparse.ArgumentParser(description="Mock Kavita server for DuoManga verification")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=18098)
    args = parser.parse_args()

    srv = MockKavitaServer((args.host, args.port), KavitaState())
    print(f"MOCK_KAVITA_READY http://{args.host}:{args.port}", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        srv.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
