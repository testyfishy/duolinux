# DuoBooks — Dual-Screen Audiobookshelf Client

**DuoBooks** (`duobooks`, `715 KB` stripped `aarch64` binary) is a native C++20 / Qt 6 + `libmpv2` dual-screen **Audiobookshelf** client built for the **Retroid Pocket Duo Lite** (`DSI-1` top *Stage* + `DP-1` bottom *Deck*).

## Dual-Screen Layout

- **Top Screen (`DSI-1` `1200×675` fullscreen — *Stage*):**
  - Auto HTTP/HTTPS server probe and token login (`/ping`, `/login`, `/api/authorize`).
  - Navigation tabs for **Continue**, **Libraries**, **Offline**, **Search**, and **2-card side-by-side Settings** (with uniform **About** card).
  - `28 px` touch-scrub scrollbars, amber `A–Z` fast-scroll index badge with LRA haptic ticks, `All` / `Unfinished` / `Offline` quick filters, `4 px` loading bar, `EdgeStrips` volume/brightness swipe HUD, and interactive top-screen OSK docking.
  - Book detail view with cover art, progress bar, **Resume / Listen**, **Restart**, **Download Offline**, and tappable **Chapters**.
- **Bottom Screen (`DP-1` `800×600` maximized — *Player Deck*):**
  - Multi-track continuous `DuoMpvAudio` (`libmpv2`) playback with optically centered 2× HiDPI vector transport icons, instant local Resume/Finished sync, widened `TouchSlider` scrub & volume bars, `-30s / -15s / Play-Pause / +15s / +30s`, Prev/Next chapter, playback speed (`0.8×`–`2.0×`), server bookmarks, sleep timer (`15m`–`60m` or `End of Chapter`), **`🌙 Bg`** lid-closed audio keep-awake (`duo-lid`), and **2s hold Cinema Dim**.

## Controls & Storage

- **Gamepad (`/dev/input/js*`):** `L1`/`R1` Prev/Next chapter, `South` Play/Pause, `D-Pad Left`/`Right` `-15s`/`+30s`.
- **Keyboard:** `Space`/`K` Play/Pause, `Left`/`Right` `±15s`, `M` Mute, `Esc` wake Cinema Dim or Stop.
- **Storage:** Config & token (`0600`) at `~/.config/duobooks/config.json`, covers at `~/.cache/duobooks/covers/`, offline books at `~/.local/share/duobooks/offline/<itemId>/`.

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live Wayland self-test (33/33 checks)
./duobooks-selftest
```
