# DuoRead — Dual-Screen Calibre-Web & EPUB Reader

**DuoRead** is a standalone C++20 / Qt 6 ebook reader for the **Retroid Pocket Duo Lite** (`duoread`):

- **Top Screen (`DSI-1` `1200x675` fullscreen) — *DuoRead Reader*:** Clean EPUB typography (`AMOLED`, `Midnight`, `Sepia`, `Paper`), configurable font size, single selectable analog-stick scrolling (`Left Stick` or `Right Stick` with the unused stick disabled), `L1`/`L2` & `R1`/`R2` chapter skip, and automatic top-screen OSK mirroring when the bottom keyboard opens.
- **Bottom Screen (`DP-1` `800x600` deck) — *DuoRead Deck*:** Auto HTTP/HTTPS server probe, 2-step Calibre-Web Basic Auth / OPDS login, **Reader** tab with extra-large `Prev Chapter` / `Next Chapter` touch buttons, bookmark management, offline EPUB downloads, Calibre-Web `/ajax/toggleread/<id>` sync, **Library** (OPDS browse, Search, Offline Copies), and **Settings**.
