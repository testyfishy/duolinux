# DuoSetup — Unified DuoStack Onboarding & Account Hub

**DuoSetup** (`duosetup`, `587 KB` stripped `aarch64` binary) is the unified launcher, visibility toggle, and credential onboarding hub for DuoStack clients on the **Retroid Pocket Duo Lite** — covering **DuoFin**, **DuoBooks**, **DuoManga**, **DuoRead**, **DuoTube**, **DuoSpot**, and **DuoGuac** ([`OpenMobileGuac`](https://github.com/testyfishy/OpenMobileGuac)).

## Capabilities

- **Apps & Live Status Dashboard (`DSI-1` Stage + `DP-1` Deck):**
  - Displays live `Ready` / `Setup` credential status badges, launches apps directly (auto-minimizing on launch so launched apps are never obscured), and toggles `.desktop` visibility (`$XDG_DATA_HOME/applications/*.desktop` + `kbuildsycoca6`).
  - Synchronized AMOLED Black / Midnight Slate theme toggle and uniform **Settings → About** card.
- **Native Account & Server Setup (`0600` XDG Configs):**
  - Automatic HTTP/HTTPS URL probing (accepts bare `host:port` without schemes) and live auth verification writing each client's native owner-only `0600` config while preserving existing preferences:
    - **DuoFin** (`~/.config/duofin/config.json`) — Password login & 6-digit Jellyfin Quick Connect
    - **DuoBooks** (`~/.config/duobooks/config.json`) — Audiobookshelf server & session token
    - **DuoManga** (`~/.config/duomanga/config.json`) — Kavita REST JWT / API key or OPDS URL
    - **DuoRead** (`~/.config/duoread/config.json`) — Calibre-Web OPDS credentials
    - **DuoTube** (`~/.config/duotube/config.json`) — Local `yt-dlp` check or Piped/Invidious server
    - **DuoSpot** (`~/.config/duospot/config.json`) — Spotify endpoint & OAuth Bearer token
    - **DuoGuac** (`~/.config/DuoGuac/profiles.json` + `credentials.json`) — Apache Guacamole `/api/languages` probe & `/api/tokens` auth
- **Interactive Top-Screen OSK Docking:** Typing on `duo-kbd` mirrors/docks controls cleanly onto `DSI-1` with password/token masking.

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live Wayland self-test
./duosetup-selftest
```
