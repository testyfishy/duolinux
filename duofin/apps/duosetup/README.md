# DuoSetup — Unified Duo Suite Setup & Account Manager

**DuoSetup** (`duosetup`) is the unified launcher and credential/server onboarding hub for the **Retroid Pocket Duo Lite** suite — covering all **7** client applications (`DuoFin`, `DuoBooks`, `DuoManga`, `DuoRead`, `DuoTube`, `DuoSpot`, and `DuoGuac` from [`OpenMobileGuac`](https://github.com/testyfishy/OpenMobileGuac)).

## Capabilities

- **Apps / Status checklist (Tab 0):** Enables all 7 applications by default, displays live Ready/Setup credential badges, launches binaries directly, and manages `$XDG_DATA_HOME/applications/*.desktop` (`Hidden=true/false`, `X-DuoSetup-Managed=true`) + `kbuildsycoca6`.
- **Configure Accounts (Tab 1):** Tests server connectivity (auto HTTP/HTTPS probe for bare `host:port` or wrong scheme) + authenticates & writes each app's native `0600` XDG configuration file while preserving all existing settings:
  - **DuoFin** (`~/.config/duofin/config.json`) — Password login & 6-digit Jellyfin Quick Connect pairing
  - **DuoBooks** (`~/.config/duobooks/config.json`) — Audiobookshelf server & session token
  - **DuoManga** (`~/.config/duomanga/config.json`) — Kavita REST JWT+API key or OPDS feed URL
  - **DuoRead** (`~/.config/duoread/config.json`) — Calibre-Web OPDS HTTP Basic credentials
  - **DuoTube** (`~/.config/duotube/config.json`) — Local `yt-dlp` binary verification or Piped/Invidious server
  - **DuoSpot** (`~/.config/duospot/config.json`) — Spotify API endpoint & OAuth Bearer token verification
  - **DuoGuac** (`~/.config/DuoGuac/profiles.json` + `credentials.json`) — Apache Guacamole `/api/languages` probe & `/api/tokens` auth check, preserving existing saved profiles while storing owner-only `0600` credentials cleanly for `OpenMobileGuac` (`duoguac`).
- **Top-screen OSK mirroring (`DSI-1`):** Typing on the bottom keyboard mirrors the active field onto the top screen (`DuoKeyboardMirrorWidget`), keeping passwords/tokens masked cleanly.
