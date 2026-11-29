# DuoBooks

Lightweight C++20 / Qt6 dual-screen **Audiobookshelf** client built specifically for the **Retroid Pocket Duo Lite** (`DSI-1` `1200×675` top screen + `DP-1` `800×600` bottom screen) inside the `duofin` workspace using the shared `duo_shared` library.

## Dual-Screen Layout

- **Top Screen (`DSI-1` — `DuoBooks Library`, fullscreen):**
  - Server ping/normalization and token login (`/ping`, `/login`, `/api/authorize`).
  - Navigation tabs: **Continue**, **Libraries**, **Downloads** (offline), **Search**, and **Settings**.
  - Book detail pane with cover art, progress bar, **Resume / Listen**, **Restart**, **Download Offline**, and tappable **Chapters** list.
- **Bottom Screen (`DP-1` — `DuoBooks Player`, maximized below Plasma panel):**
  - **Companion Idle View:** Mirrors selected book progress/cover with large touch Listen / Restart / Offline buttons.
  - **Active Player View:** Multi-track continuous `libmpv` audio playback (`Track 0..N` seamless boundary seeks), large `TouchSlider` scrub & volume sliders, `-30s / -15s / Play-Pause / +15s / +30s`, Prev/Next chapter, **Chapters**, **Bookmarks & Speed** (`0.8x`–`2.0x` + server bookmark create/delete), and **Controls & Sleep** (`15m`–`60m` or `End of Chapter`, volume/mute, AMOLED Black vs Midnight Slate sync, **Cinema Dim**, **Stop**).

## Controls

- **Touch:** Large `>= 48px` buttons and widened `TouchSlider` hit zones designed for handheld use.
- **Gamepad (`/dev/input/js*` via `DuoGamepad`):**
  - `L1` / `R1`: Previous / Next chapter
  - `South` button: Play / Pause
  - `D-Pad Left` / `D-Pad Right`: Seek backward (`15s`) / forward (`30s`)
- **Keyboard:** `Space` / `K` Play/Pause, `Left` / `Right` `±15s`, `M` Mute, `Esc` Wake Cinema Dim or Stop.

## Storage Locations

- Config & saved token (`0600`): `~/.config/duobooks/config.json`
- Cover cache: `~/.cache/duobooks/covers/`
- Offline audiobooks: `~/.local/share/duobooks/offline/<itemId>/`

## Cross-Building & Installing (from Linux / WSL Host)

```bash
# Cross-compile duofin, duo_shared, duobooks, and self-test binaries (ARM64)
bash duostack/scripts/cross-build.sh

# Install binaries, desktop entry, SVG icon, and KWin placement rules to the Duo Lite
DUO_SSH_KEY=~/.ssh/duo_key bash duostack/scripts/install-duo.sh root@10.55.0.1
```

## Self-Test Verification

`duobooks-selftest` exercises the full UI and REST pipeline against `tests/mock_abs_server.py` (no external network required):

```bash
python3 duostack/apps/duobooks/tests/mock_abs_server.py --port 18097 --media-dir /tmp/abs-media &
./duobooks-selftest --server http://127.0.0.1:18097
```
