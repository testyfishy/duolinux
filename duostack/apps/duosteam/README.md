# DuoSteam v2 — Dual-Screen Windows & Steam Game Launcher

**DuoSteam** (`duosteam`, `997 KB` stripped `aarch64` binary) is a lightweight native C++20 / Qt 6 dual-screen **Steam & local Windows game launcher** built for the **Retroid Pocket Duo Lite** (`SM6125` + Adreno 610). Running at **`50–60 MB` VmRSS** (`~12–15×` less RAM than the Electron Steam client), it pairs a passwordless QR-authenticated Steam library and depot downloader with an A/B-tuned ARM64 Wine/Box64/FEX/DXVK runtime and an in-game bottom-screen PC Trackpad & Macro Companion Deck.

## Dual-Screen Layout

- **Top Screen (`DSI-1` `1200×675` fullscreen — *Stage*):**
  - Hard QR-Only Login Gate when signed out (zero leaked library/tabs/settings).
  - Blurred Steam hero artwork showcase with rounded cover art, SM6125 compatibility badges, active session banner, and fullscreen Windows game output (`540p` / `720p` scaling).
  - Interactive top-screen OSK docking (`AppId::DuoSteam`) when `duo-kbd` opens on `DP-1`.
- **Bottom Screen (`DP-1` `800×520` zero-clipping — *Companion Deck*):**
  - **Library:** Normalized `0600` SQLite WAL + FTS5 game list (`2,000`-game bulk sync in `601 ms`, search in `4.50 ms`), virtual `QListView`, off-thread pre-baked artwork, and local/DRM-free `.exe` registration.
  - **Per-Game Tuning & Save Backups:** Instant `PeInspector` (`~1.0 ms`) PE32/PE32+/ELF64 & `.bind` SteamStub auto-profiling, white `✓` / red `✕` vector toggles (`DuoToggleCheckBox`), per-game translator/renderer/resolution/FPS cap overrides, and **Zstd-1 `SaveSnapshotter`** (`~39 ms` SHA-256 deduplicated backup & atomic restore).
  - **Downloads Queue:** Headless ARM64 **`DepotDownloader 3.4.0`** pinned to Cortex-A53 with pause/resume/cancel, MB/s progress, and lid-closed Wi-Fi keep-awake (`syncDownloadKeepAwakePid()`).
  - **In-Game Companion Mode:** Live SM6125 telemetry (A73/A53/Adreno 610/RAM+ZRAM/MangoHud CSV), 1-tap FPS cap, Top Brightness & Volume sliders, **Force-Exit** (`setsid`/`-PGID` + `wineserver -k`), kernel **`/dev/uinput` PC Mouse Trackpad** (L/M/R click, tap-to-click, scroll strip), **2-page Hotkey Macro Deck** (`Esc`, `Tab`, `Enter`, `F5`, `F9`, `Space`, `Shift+Tab`, `Alt+F4`, `OSK`, non-blocking `0 ms` delivery + `releaseAllKeys()` stuck-key guard), and **`DuoDarkTrackpad`** (`0/255` backlight-off sleep with top-center hold-to-wake).
  - **Settings & About:** Account Sign Out (snapping both screens back to the QR Gate), runtime defaults, and uniform **About** technical details card.

## Security & Passwordless QR Authentication

- **100% QR-Only Steam Auth:** Uses native `IAuthenticationService/BeginAuthSessionViaQR/v1` + `PollAuthSessionStatus/v1` with integer-scaled `libqrencode.so.4` QR codes and live countdown — zero password, 2FA code, or Web API key entry fields.
- **Encrypted Vault & Ephemeral Bridge:** Stores session credentials in a `0600` **AES-256-GCM** `session.vault` (`libcrypto.so.3`) with offline cached-session support; passes credentials to `DepotDownloader` only via a `0600` tmpfs `account.config` shredded on exit, sign-out, or queue drain.

## SM6125 Runtime Stack (`duosteam-run` v2.0.0)

Orchestrated via [`overlay/usr/local/bin/duosteam-run`](../../../overlay/usr/local/bin/duosteam-run):
- **CPU Translators:** **Hangover `11.16`** (native ARM64 Wine + `wowbox64.dll` + FEX `2608` ARM64EC/WoW64, auto-locked for Win64 PE) and **Box64 `v0.4.5`** (ARMv8.0-safe + DynaCache).
- **Graphics Backends:** **DXVK-Sarek `v1.14.1`** (universal D3D8–11 Turnip A610 winner), hybrid **DXVK `v2.7.1` ARM64EC** (native ARM64 D3D10/11 + Sarek D3D8/9), and **WineD3D Freedreno GL 4.6** — enforcing Turnip ICD (`10_freedreno_a610.json`) to prevent `llvmpipe` fallback.
- **Steamworks & Performance:** Low-RAM **`gbe_fork`** Steamworks shim (with Real Steam fallback), **`Steamless` `v3.1.0.5`**, Cortex-A73 big-core pinning (`taskset -c 4-7 uclampset -m 640`), hardlink prefix management, and unified `/home/duo/.cache/duosteam/` shader/dynarec cache vault.

## Measured Hardware Highlights (SM6125)

| Benchmark | Result |
|---|---|
| Cold Shell Startup & RSS | **`599 ms`** (`50.8–60.3 MB` VmRSS vs `1.2–1.5 GiB` Electron Steam) |
| Warm Shader/Dynarec Launch | `19.27 s → 9.54 s` (**`2.02×`** faster) |
| `540p` vs `720p` + A73 Pinning | **`+77.4%`** FPS (DXVK 2.7.1 ARM64EC), **`+75.0%`** (DXVK-Sarek), **`+64.6%`** (WineD3D GL) |
| 2,000-Game Library Sync / FTS5 Search | **`601 ms`** bulk sync · **`4.50 ms`** search |
| Save Snapshot (Zstd-1 + SHA-256) | **`~39 ms`** per snapshot with atomic restore |

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live Wayland self-test (10/10 dual-screen + 10/10 --single-screen)
./duosteam-selftest
./duosteam-selftest --single-screen
```
