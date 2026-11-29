# DuoManga

Lightweight C++20 / Qt6 dual-screen **Kavita** (REST + OPDS-PSE 1.2) manga and comic reader built specifically for the **Retroid Pocket Duo Lite** (`DSI-1` `1200×675` top screen + `DP-1` `800×600` bottom screen), sharing the standardized `duo_shared` UI language.

## Dual-Screen Layout

- **Top Screen (`DSI-1` — `DuoManga Reader`, fullscreen):**
  - Pure `#000000` AMOLED Black reading canvas with series idle showcase and unobtrusive corner page pill.
  - Supports **Continuous Scroll** (smooth vertical stacking + window prefetch), **Fit Width** (smooth vertical pan), and **Fit Height** modes, plus `100%`–`175%` zoom and `RTL` Manga / `LTR` Comic reading direction.
- **Bottom Screen (`DP-1` — `DuoManga Deck`, maximized below Plasma panel):**
  - Standardized `DuoHeaderBar` switching cleanly between **Library** (On Deck, All Series, Offline Downloads, Search, Chapters), **Reader** (touch scrubber `TouchSlider`, Prev/Next Page & Chapter, Continuous/Fit Width/Fit Height pills, RTL/LTR pills, Zoom, Joystick speed, synchronized AMOLED/Midnight toggle, Cinema Dim), and **Settings**.

## Controls

- **Gamepad (`/dev/input/js*`):** Analog Left/Right stick Y smoothly scrolls `Continuous Scroll` / `Fit Width`; horizontal stick or `D-Pad Left`/`Right` turns pages respecting `RTL`/`LTR`; `L1`/`R1` switches chapters; `South` toggles Cinema Dim.
- **Keyboard:** `Left`/`Right` turn page, `Up`/`Down` scroll, `PageUp`/`PageDown` step chapters, `Esc` wake Cinema Dim or close chapter.

## Storage Locations

- Config (`0600`): `~/.config/duomanga/config.json`
- Cover cache: `~/.cache/duomanga/covers/`
- Offline chapters: `~/.local/share/duomanga/offline/<chapterKey>/`

## Cross-Building, Installing & Self-Test

```bash
bash duostack/scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key bash duostack/scripts/install-duo.sh root@10.55.0.1

python3 duostack/apps/duomanga/tests/mock_kavita_server.py --port 18098 &
./duomanga-selftest --server http://127.0.0.1:18098
```
