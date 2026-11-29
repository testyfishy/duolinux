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
            "OEBPS/content.opf",
            f'<?xml version="1.0" encoding="UTF-8"?>'
            f'<package xmlns="http://www.idpf.org/2007/opf" unique-identifier="uid" version="2.0">'
            f'<metadata xmlns:dc="http://purl.org/dc/elements/1.1/">'
            f"<dc:title>{title}</dc:title><dc:creator>{author}</dc:creator>"
            f"</metadata>"
            f"<manifest>"
            f'<item id="ch1" href="ch1.xhtml" media-type="application/xhtml+xml"/>'
            f'<item id="ch2" href="ch2.xhtml" media-type="application/xhtml+xml"/>'
            f'<item id="ch3" href="ch3.xhtml" media-type="application/xhtml+xml"/>'
            f"</manifest>"
            f'<spine><itemref idref="ch1"/><itemref idref="ch2"/><itemref idref="ch3"/></spine>'
            f"</package>",
        )
        for ch_idx, heading in [(1, "Dawn on the Handheld"), (2, "The Dual Screen Scroll"), (3, "Nightlight Epilogue")]:
            paras = "\n".join(
                f"<p>Chapter {ch_idx} paragraph {p}: Designed specifically for DuoRead on the Retroid Pocket Duo Lite "
                f"so top-screen typography stays calm while large chapter controls sit below.</p>"
                for p in range(1, 28)
            )
            zf.writestr(
                f"OEBPS/ch{ch_idx}.xhtml",
                f'<?xml version="1.0" encoding="UTF-8"?>'
                f'<html xmlns="http://www.w3.org/1999/xhtml"><head><title>{heading}</title></head>'
                f"<body><h1>{heading}</h1>{paras}</body></html>",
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
}
STATE_LOCK = threading.Lock()


class CalibreHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def _send(self, code: int, ctype: str, body: bytes):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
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

        if path.startswith("/opds"):
            if not self._check_auth():
                self.send_response(401)
                self.send_header("WWW-Authenticate", 'Basic realm="Calibre-Web"')
                self.send_header("Content-Length", "0")
                self.end_headers()
                return

        if path in ("/opds", "/opds/new", "/opds/search"):
            with STATE_LOCK:
                STATE["opds_hits"] += 1
            qs = urllib.parse.parse_qs(parsed.query)
            q = (qs.get("query") or [""])[0].strip().lower()
            selected = [b for b in BOOKS if not q or q in b["title"].lower() or q in b["author"].lower()]
            if path == "/opds/new":
                selected = list(reversed(selected))
            entries = []
            for b in selected:
                entries.append(
                    f"<entry>"
                    f"<id>urn:calibre:book:{b['id']}</id>"
                    f"<title>{b['title']}</title>"
                    f"<author><name>{b['author']}</name></author>"
                    f"<summary>{b['summary']}</summary>"
                    f'<link rel="http://opds-spec.org/image" type="image/png" href="/opds/cover/{b["id"]}.png"/>'
                    f'<link rel="http://opds-spec.org/acquisition" type="application/epub+zip" href="/opds/download/{b["id"]}/epub/"/>'
                    f"</entry>"
                )
            xml = (
                '<?xml version="1.0" encoding="utf-8"?>'
                '<feed xmlns="http://www.w3.org/2005/Atom">'
                "<title>Calibre-Web Mock Library</title>"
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

        self._send(404, "text/plain", b"not found")

    def do_POST(self):
        parsed = urllib.parse.urlparse(self.path)
        n = int(self.headers.get("Content-Length", "0") or 0)
        body = self.rfile.read(n).decode("utf-8", errors="replace")
        if parsed.path.startswith("/ajax/toggleread/"):
            bid = parsed.path.rsplit("/", 1)[-1]
            with STATE_LOCK:
                STATE["toggleread"].append({"bookId": bid, "body": body})
            self._send(200, "application/json", b'{"ok":true}')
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
