#!/usr/bin/env python3
"""Local Calibre-Web OPDS + Basic Auth + EPUB mock server for DuoRead selftest."""

from __future__ import annotations

import argparse
import base64
import http.server
import io
import json
import socketserver
import struct
import threading
import time
import urllib.parse
import zipfile
import zlib


def make_cover_png(r1: int, g1: int, b1: int, r2: int, g2: int, b2: int) -> bytes:
    w, h = 180, 260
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


def build_epub_bytes(title: str, author: str) -> bytes:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("mimetype", "application/epub+zip", compress_type=zipfile.ZIP_STORED)
        zf.writestr(
            "META-INF/container.xml",
            '<?xml version="1.0" encoding="UTF-8"?>'
            '<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">'
            '<rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles>'
            "</container>",
        )
        zf.writestr(
            "OEBPS/images/fig.png",
            make_cover_png(16, 185, 129, 59, 130, 246),
        )
        zf.writestr(
            "OEBPS/toc.ncx",
            f'<?xml version="1.0" encoding="UTF-8"?>'
            f'<ncx xmlns="http://www.daisy.org/z3986/2005/ncx/" version="2005-1">'
            f"<head></head><docTitle><text>{title}</text></docTitle><navMap>"
            f'<navPoint id="np1" playOrder="1"><navLabel><text>I. Dawn on the Handheld (TOC)</text></navLabel><content src="ch1.xhtml"/></navPoint>'
            f'<navPoint id="np2" playOrder="2"><navLabel><text>II. Dual Screen Typography</text></navLabel><content src="ch2.xhtml"/></navPoint>'
            f'<navPoint id="np3" playOrder="3"><navLabel><text>III. Epilogue &amp; Spec Table</text></navLabel><content src="ch3.xhtml"/></navPoint>'
            f"</navMap></ncx>",
        )
        zf.writestr(
            "OEBPS/content.opf",
            f'<?xml version="1.0" encoding="UTF-8"?>'
            f'<package xmlns="http://www.idpf.org/2007/opf" unique-identifier="uid" version="2.0">'
            f'<metadata xmlns:dc="http://purl.org/dc/elements/1.1/">'
            f"<dc:title>{title}</dc:title><dc:creator>{author}</dc:creator>"
            f"</metadata>"
            f"<manifest>"
            f'<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>'
            f'<item id="fig" href="images/fig.png" media-type="image/png"/>'
            f'<item id="ch1" href="ch1.xhtml" media-type="application/xhtml+xml"/>'
            f'<item id="ch2" href="ch2.xhtml" media-type="application/xhtml+xml"/>'
            f'<item id="ch3" href="ch3.xhtml" media-type="application/xhtml+xml"/>'
            f"</manifest>"
            f'<spine toc="ncx"><itemref idref="ch1"/><itemref idref="ch2"/><itemref idref="ch3"/></spine>'
            f"</package>",
        )
        for ch_idx, heading in [(1, "Dawn on the Handheld"), (2, "The Dual Screen Scroll"), (3, "Nightlight Epilogue")]:
            paras = "\n".join(
                f"<p>Chapter {ch_idx} paragraph {p}&nbsp;&mdash; &ldquo;DuoRead&rdquo; typography check "
                f"so top-screen reading stays crisp after named HTML entities.</p>"
                for p in range(1, 28)
            )
            extra = (
                '<p><img src="images/fig.png" alt="Device Diagram"/></p>'
                '<table><tr><th>Display</th><th>Panel</th></tr><tr><td>Top</td><td>DSI AMOLED</td></tr></table>'
                '<p>Post-entity &amp; post-table tail marker: END_MARKER_PRESENT.</p>'
                if ch_idx == 1
                else ""
            )
            zf.writestr(
                f"OEBPS/ch{ch_idx}.xhtml",
                f'<?xml version="1.0" encoding="UTF-8"?>'
                f'<html xmlns="http://www.w3.org/1999/xhtml"><head><title>{title}</title></head>'
                f"<body><h1>{heading}</h1>{paras}{extra}</body></html>",
            )
    return buf.getvalue()


BOOKS = [
    {
        "id": 101,
        "title": "Dune Chronicles Sample",
        "author": "F. Herbert",
        "summary": "Desert planets, pocket readers, and clean dual-screen contrast.",
        "colors": (16, 185, 129, 6, 78, 59),
    },
    {
        "id": 102,
        "title": "Systems Architecture Fieldbook",
        "author": "K. Nakamura",
        "summary": "Embedded Linux displays, Wayland compositors, and battery care.",
        "colors": (56, 189, 248, 30, 58, 138),
    },
]

STATE = {
    "toggleread": [],
    "downloads": [],
    "auth_ok": 0,
    "opds_hits": 0,
    "web_logins": 0,
    "csrf_token": "cw-csrf-tok-99",
    "session_cookie": "cw-session-xyz",
}
STATE_LOCK = threading.Lock()


class CalibreHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def _send(self, code: int, ctype: str, body: bytes, extra_headers=None):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        if extra_headers:
            for k, v in extra_headers:
                self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def _check_auth(self) -> bool:
        hdr = self.headers.get("Authorization", "")
        if not hdr.startswith("Basic "):
            return False
        raw = base64.b64decode(hdr[6:].strip()).decode("utf-8", errors="replace")
        ok = raw == "reader:secret123"
        if ok:
            with STATE_LOCK:
                STATE["auth_ok"] += 1
        return ok

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path

        if path == "/__test/audit":
            with STATE_LOCK:
                snap = dict(STATE)
            self._send(200, "application/json", json.dumps(snap).encode())
            return

        if path == "/":
            cookie = self.headers.get("Cookie", "")
            if STATE["session_cookie"] in cookie:
                html = f'<!DOCTYPE html><html><head><meta name="csrf-token" content="{STATE["csrf_token"]}"/></head><body>OK</body></html>'.encode()
                self._send(200, "text/html; charset=utf-8", html)
            else:
                self._send(200, "text/html; charset=utf-8", b'<form action="/login"><input name="password"/></form>')
            return

        if path == "/login":
            html = (
                f'<!DOCTYPE html><html><body><form method="post" action="/login">'
                f'<input type="hidden" name="csrf_token" value="{STATE["csrf_token"]}"/>'
                f'<input type="text" name="username"/><input type="password" name="password"/>'
                f"</form></body></html>"
            ).encode()
            self._send(
                200,
                "text/html; charset=utf-8",
                html,
                extra_headers=[("Set-Cookie", f'session={STATE["session_cookie"]}; Path=/')],
            )
            return

        if path.startswith("/opds"):
            if not self._check_auth():
                self.send_response(401)
                self.send_header("WWW-Authenticate", 'Basic realm="Calibre-Web"')
                self.send_header("Content-Length", "0")
                self.end_headers()
                return

        if path == "/opds":
            with STATE_LOCK:
                STATE["opds_hits"] += 1
            xml = (
                '<?xml version="1.0" encoding="utf-8"?>'
                '<feed xmlns="http://www.w3.org/2005/Atom">'
                "<title>Calibre-Web Mock Library</title>"
                "<entry>"
                "<id>urn:opds:books</id>"
                "<title>All Books</title>"
                "<summary>Browse complete library</summary>"
                '<link rel="subsection" type="application/atom+xml;profile=opds-catalog;kind=acquisition" href="/opds/books"/>'
                "</entry>"
                "<entry>"
                "<id>urn:opds:new</id>"
                "<title>New Books</title>"
                "<summary>Recently added ebooks</summary>"
                '<link rel="subsection" type="application/atom+xml;profile=opds-catalog;kind=acquisition" href="/opds/new"/>'
                "</entry>"
                "</feed>"
            ).encode()
            self._send(200, "application/atom+xml; charset=utf-8", xml)
            return

        if path in ("/opds/books", "/opds/new", "/opds/search"):
            with STATE_LOCK:
                STATE["opds_hits"] += 1
            qs = urllib.parse.parse_qs(parsed.query)
            q = (qs.get("query") or [""])[0].strip().lower()
            offset = int((qs.get("offset") or ["0"])[0] or 0)
            selected = [b for b in BOOKS if not q or q in b["title"].lower() or q in b["author"].lower()]
            if path == "/opds/new":
                selected = list(reversed(selected))
            next_link = ""
            if path == "/opds/books" and not q:
                if offset == 0 and len(selected) > 1:
                    next_link = '<link rel="next" href="/opds/books?offset=1"/>'
                    selected = selected[:1]
                elif offset > 0:
                    selected = selected[offset:offset + 1]
            entries = []
            for b in selected:
                entries.append(
                    f"<entry>"
                    f"<id>urn:calibre:book:{b['id']}</id>"
                    f"<title>{b['title']}</title>"
                    f"<author><name>{b['author']}</name></author>"
                    f"<summary>&lt;p&gt;{b['summary']}&lt;/p&gt;</summary>"
                    f'<link rel="http://opds-spec.org/image" type="image/png" href="/opds/cover/{b["id"]}.png"/>'
                    f'<link rel="http://opds-spec.org/acquisition" type="application/epub+zip" href="/opds/download/{b["id"]}/epub/"/>'
                    f"</entry>"
                )
            xml = (
                '<?xml version="1.0" encoding="utf-8"?>'
                '<feed xmlns="http://www.w3.org/2005/Atom">'
                "<title>Calibre-Web Mock Books</title>"
                + next_link
                + "".join(entries)
                + "</feed>"
            ).encode()
            self._send(200, "application/atom+xml; charset=utf-8", xml)
            return

        if path.startswith("/opds/cover/") and path.endswith(".png"):
            bid = int(path.rsplit("/", 1)[-1].split(".")[0])
            b = next((x for x in BOOKS if x["id"] == bid), BOOKS[0])
            self._send(200, "image/png", make_cover_png(*b["colors"]))
            return

        if path.startswith("/opds/download/") and "/epub" in path:
            parts = [p for p in path.split("/") if p]
            bid = int(parts[2])
            b = next((x for x in BOOKS if x["id"] == bid), BOOKS[0])
            with STATE_LOCK:
                STATE["downloads"].append(bid)
            epub = build_epub_bytes(b["title"], b["author"])
            self._send(200, "application/epub+zip", epub)
            return

        # --- Synthetic LNReader v3 Plugin Repository & Mock Novel Site (test-only) ---
        base_url = f"http://{self.headers.get('Host', f'127.0.0.1:{self.server.server_address[1]}')}"
        if path == "/lnreader/plugins.min.json":
            with STATE_LOCK:
                STATE["ln_repo_hits"] = STATE.get("ln_repo_hits", 0) + 1
            manifest = [
                {
                    "id": "mock-novel-en",
                    "name": "Mock Novel Forge",
                    "site": f"{base_url}/lnreader/site",
                    "lang": "English",
                    "version": "1.0.0",
                    "url": "plugins/mock-novel-en.js",
                    "iconUrl": "/opds/cover/101.png",
                },
                {
                    "id": "mock-novel-jp",
                    "name": "Mock Syosetsu Lab",
                    "site": f"{base_url}/lnreader/site",
                    "lang": "Japanese",
                    "version": "1.0.0",
                    "url": "plugins/mock-novel-jp.js",
                    "iconUrl": "/opds/cover/102.png",
                },
            ]
            self._send(200, "application/json; charset=utf-8", json.dumps(manifest).encode())
            return

        if path in ("/lnreader/plugins/mock-novel-en.js", "/lnreader/plugins/mock-novel-jp.js"):
            pid = "mock-novel-en" if path.endswith("-en.js") else "mock-novel-jp"
            pname = "Mock Novel Forge" if pid == "mock-novel-en" else "Mock Syosetsu Lab"
            with STATE_LOCK:
                STATE["ln_plugin_downloads"] = STATE.get("ln_plugin_downloads", 0) + 1
            js = f"""
const {{ load }} = require('cheerio');
const {{ Parser }} = require('htmlparser2');
const {{ fetchApi }} = require('@libs/fetch');
const {{ NovelStatus }} = require('@libs/novelStatus');
const {{ storage }} = require('@libs/storage');
const dayjs = require('dayjs');

class MockLnPlugin {{
  constructor() {{
    this.id = '{pid}';
    this.name = '{pname}';
    this.site = '{base_url}/lnreader/site';
    this.version = '1.0.0';
    this.filters = {{
      sort: {{ type: 'Picker', value: 'popular' }},
      genres: {{ type: 'CheckboxGroup', value: [] }}
    }};
  }}
  async popularNovels(pageNo, options) {{
    if (!options || !options.filters || !options.filters.sort || options.filters.sort.value !== 'popular' || !Array.isArray(options.filters.genres.value)) {{
      throw new Error('Missing or invalid options.filters in popularNovels');
    }}
    storage.set('lastPage', pageNo);
    const res = await fetchApi(this.site + '/popular?page=' + pageNo);
    const html = await res.text();
    const $ = load(html);
    const out = [];
    $('.novel-card').each((_, el) => {{
      out.push({{
        name: $(el).find('a.title').text().trim(),
        path: $(el).find('a.title').attr('href'),
        cover: $(el).find('img').attr('src')
      }});
    }});
    return out;
  }}
  async searchNovels(searchTerm, pageNo) {{
    const res = await fetchApi(this.site + '/search?q=' + encodeURIComponent(searchTerm));
    const html = await res.text();
    const $ = load(html);
    const out = [];
    $('.novel-card').each((_, el) => {{
      out.push({{
        name: $(el).find('a.title').text().trim(),
        path: $(el).find('a.title').attr('href'),
        cover: $(el).find('img').attr('src')
      }});
    }});
    return out;
  }}
  async parseNovel(novelPath) {{
    const res = await fetchApi(this.site + novelPath);
    const html = await res.text();
    const $ = load(html);
    const chapters = [];
    $('.chapter-list li a').each((idx, el) => {{
      chapters.push({{
        name: $(el).text().trim(),
        path: $(el).attr('href'),
        chapterNumber: idx + 1,
        releaseTime: dayjs('2026-11-29').format('YYYY-MM-DD')
      }});
    }});
    return {{
      path: novelPath,
      name: $('h1.novel-title').text().trim(),
      author: $('.novel-author').text().trim(),
      summary: $('.novel-summary').text().trim(),
      genres: $('.novel-genres').text().trim(),
      status: NovelStatus.Completed,
      cover: $('img.novel-cover').attr('src'),
      chapters
    }};
  }}
  async parseChapter(chapterPath) {{
    const res = await fetchApi(this.site + chapterPath);
    const html = await res.text();
    // Exercise htmlparser2 Parser.isVoidElement() just like real htmlparser2-based LNReader v3 plugins!
    let voidOk = false;
    const p = new Parser({{
      onclosetag(tag) {{
        if (p.isVoidElement('br') && !p.isVoidElement('p')) voidOk = true;
      }}
    }});
    p.write(html);
    p.end();
    if (!voidOk) throw new Error('HtmlParser2.isVoidElement check failed');
    const $ = load(html);
    $('#chapter-content .ad-banner').remove();
    return $('#chapter-content').html() || '';
  }}
}}
exports.default = new MockLnPlugin();
""".encode("utf-8")
            self._send(200, "application/javascript; charset=utf-8", js)
            return

        if path == "/lnreader/site/popular" or path == "/lnreader/site/search":
            qs = urllib.parse.parse_qs(parsed.query)
            q = (qs.get("q") or [""])[0].strip().lower()
            page = int((qs.get("page") or ["1"])[0])
            if page == 1 or q:
                cards = [
                    ("Starlight Chronicles — 星明かりの記録", "/novel/starlight-chronicles", f"{base_url}/opds/cover/101.png"),
                    ("Clockwork Alchemist", "/novel/clockwork-alchemist", f"{base_url}/opds/cover/102.png"),
                ]
            elif page == 2:
                cards = [
                    ("Horizon Drifter", "/novel/horizon-drifter", f"{base_url}/opds/cover/101.png"),
                    ("Crimson Echoes", "/novel/crimson-echoes", f"{base_url}/opds/cover/102.png"),
                ]
            else:
                cards = []
            items_html = []
            for title, href, cover in cards:
                if q and q not in title.lower():
                    continue
                items_html.append(
                    f'<div class="novel-card"><img src="{cover}"/><a class="title" href="{href}">{title}</a></div>'
                )
            html = ("<html><body>" + "".join(items_html) + "</body></html>").encode("utf-8")
            self._send(200, "text/html; charset=utf-8", html)
            return

        if path.startswith("/lnreader/site/novel/"):
            with STATE_LOCK:
                STATE["ln_novel_hits"] = STATE.get("ln_novel_hits", 0) + 1
            if "clockwork-alchemist" in path:
                html = (
                    f'<html><body>'
                    f'<img class="novel-cover" src="{base_url}/opds/cover/102.png"/>'
                    f'<h1 class="novel-title">Clockwork Alchemist</h1>'
                    f'<div class="novel-author">Broken Source Author</div>'
                    f'<div class="novel-genres">Mystery</div>'
                    f'<div class="novel-summary">A novel whose chapters return HTTP 404 to test DuoRead readability probing.</div>'
                    f'<ul class="chapter-list">'
                    f'<li><a href="/chapter/404">Chapter 1: Missing Page</a></li>'
                    f'</ul></body></html>'
                ).encode("utf-8")
                self._send(200, "text/html; charset=utf-8", html)
                return
            html = (
                f'<html><body>'
                f'<img class="novel-cover" src="{base_url}/opds/cover/101.png"/>'
                f'<h1 class="novel-title">Starlight Chronicles — 星明かりの記録</h1>'
                f'<div class="novel-author">Hoshino Ren\n        ,     星野蓮</div>'
                f'<div class="novel-genres">Fantasy, Adventure, Slice of Life</div>'
                f'<div class="novel-summary">An atmospheric light novel validating DuoRead QuickJS LNReader plugins and seamless multi-chapter continuous scrolling.</div>'
                f'<ul class="chapter-list">'
                f'<li><a href="/chapter/1">Chapter 1: Departure Beneath Twin Screens</a></li>'
                f'<li><a href="/chapter/2">Chapter 2: Seamless Horizon Crossing</a></li>'
                f'<li><a href="/chapter/3">Chapter 3: The Pre-Buffered Tomorrow</a></li>'
                f'</ul></body></html>'
            ).encode("utf-8")
            self._send(200, "text/html; charset=utf-8", html)
            return

        if path.startswith("/lnreader/site/chapter/"):
            ch_num = path.rsplit("/", 1)[-1]
            if ch_num == "404":
                self._send(404, "text/html; charset=utf-8", b"<html><body><h1>404 Page Not Found</h1></body></html>")
                return
            if ch_num == "flaky-1":
                with STATE_LOCK:
                    cnt = STATE.get("flaky_hits", 0) + 1
                    STATE["flaky_hits"] = cnt
                if cnt == 1:
                    self._send(503, "text/html; charset=utf-8",
                               b"<html><body>503 Service Temporarily Unavailable</body></html>",
                               extra_headers=[("Retry-After", "1")])
                    return
                if cnt == 2:
                    # Cloudflare challenge stub with HTTP 200 -> must be rejected by isValidChapterHtml!
                    self._send(200, "text/html; charset=utf-8",
                               b'<html><body><div id="chapter-content">Just a moment... Checking your browser before accessing... Cloudflare Ray ID: 12345</div></body></html>')
                    return
                # Attempt 3 -> real valid chapter content!
            if ch_num.startswith("slow-"):
                time.sleep(0.25)
            with STATE_LOCK:
                STATE.setdefault("ln_chapter_hits", []).append(ch_num)
            paras = "".join(
                f"<p>Chapter {ch_num} paragraph {i}: 星明かりの夜 — Smooth scrolling glides seamlessly across chapters on DuoRead without stopping at chapter walls.</p>"
                for i in range(1, 16)
            )
            html = (
                f'<html><body><div id="chapter-content" style="font-family: Arial, sans-serif; font-size: 14px; color: #000000; background-color: #ffffff;">'
                f'<div align="center"></div>'
                f'<h2>Chapter {ch_num} Heading</h2>'
                f'<div class="ad-banner">STRIPPED_AD_MARKER</div>'
                f'{paras}'
                f'<p>LN_CH_{ch_num}_END_MARKER</p>'
                f'</div></body></html>'
            ).encode("utf-8")
            self._send(200, "text/html; charset=utf-8", html)
            return

        self._send(404, "text/plain", b"not found")

    def do_POST(self):
        parsed = urllib.parse.urlparse(self.path)
        n = int(self.headers.get("Content-Length", "0") or 0)
        raw_body = self.rfile.read(n)
        body = raw_body.decode("utf-8", errors="replace")
        if parsed.path == "/login":
            form = urllib.parse.parse_qs(body)
            cookie = self.headers.get("Cookie", "")
            csrf = (form.get("csrf_token") or [""])[0]
            user = (form.get("username") or [""])[0]
            pw = (form.get("password") or [""])[0]
            if (
                STATE["session_cookie"] in cookie
                and csrf == STATE["csrf_token"]
                and user == "reader"
                and pw == "secret123"
            ):
                with STATE_LOCK:
                    STATE["web_logins"] += 1
                self.send_response(302)
                self.send_header("Location", "/")
                self.send_header("Set-Cookie", f'session={STATE["session_cookie"]}; Path=/')
                self.send_header("Content-Length", "0")
                self.end_headers()
            else:
                self._send(401, "text/html", b'<form><input name="password"/></form>')
            return

        if parsed.path.startswith("/ajax/toggleread/"):
            cookie = self.headers.get("Cookie", "")
            csrf_hdr = self.headers.get("X-CSRFToken", "")
            if STATE["session_cookie"] not in cookie or csrf_hdr != STATE["csrf_token"]:
                self._send(400, "text/html", b"<form>CSRF or session required</form>")
                return
            bid = parsed.path.rsplit("/", 1)[-1]
            with STATE_LOCK:
                STATE["toggleread"].append({"bookId": bid, "body": body})
            self._send(200, "application/json", b'{"ok":true}')
            return

        if parsed.path == "/upload":
            cookie = self.headers.get("Cookie", "")
            csrf_hdr = self.headers.get("X-CSRFToken", "")
            if STATE["session_cookie"] not in cookie or csrf_hdr != STATE["csrf_token"]:
                self._send(400, "text/html", b"<form>CSRF or session required</form>")
                return
            # Extract btn-upload EPUB payload from multipart body
            pk_idx = raw_body.find(b"PK\x03\x04")
            if pk_idx < 0 or b'name="btn-upload"' not in raw_body:
                self._send(400, "application/json", b'{"error":"Missing btn-upload EPUB payload"}')
                return
            # Trim trailing multipart boundary after ZIP EOCD
            eocd_idx = raw_body.rfind(b"PK\x05\x06")
            if eocd_idx < 0:
                self._send(400, "application/json", b'{"error":"Invalid ZIP archive"}')
                return
            epub_bytes = raw_body[pk_idx:eocd_idx + 22]
            opf_xml = ""
            try:
                with zipfile.ZipFile(io.BytesIO(epub_bytes), "r") as zf:
                    opf_xml = zf.read("OEBPS/content.opf").decode("utf-8", errors="replace")
            except Exception as ex:
                self._send(400, "application/json", json.dumps({"error": str(ex)}).encode())
                return
            if "<dc:title>" not in opf_xml or "<dc:subject>Light Novel</dc:subject>" not in opf_xml or "<dc:subject>Completed</dc:subject>" not in opf_xml:
                self._send(400, "application/json", b'{"error":"Uploaded EPUB missing rich Calibre OPF metadata"}')
                return
            with STATE_LOCK:
                uploads = STATE.setdefault("uploads", [])
                new_id = str(9001 + len(uploads))
                uploads.append({"bookId": new_id, "size": len(epub_bytes), "hasRating": "calibre:rating" in opf_xml})
            self._send(200, "application/json", json.dumps({"location": f"/book/{new_id}"}).encode())
            return
        self._send(404, "text/plain", b"not found")


class ThreadingServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--port-file", default="")
    args = ap.parse_args()

    srv = ThreadingServer(("127.0.0.1", args.port), CalibreHandler)
    port = srv.server_address[1]
    if args.port_file:
        with open(args.port_file, "w") as f:
            f.write(str(port))
    print(f"MOCK_CALIBRE_PORT={port}", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
