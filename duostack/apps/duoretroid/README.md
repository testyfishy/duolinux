# DuoRetroid v2 — Dual-Screen Retro Frontend & Embedded `libretro` Host

**DuoRetroid** (`duoretroid`, `716 KB` stripped `aarch64` binary) is a native C++20 / Qt 6 + OpenGL ES dual-screen retro gaming frontend and embedded `libretro` core host engineered for the **Retroid Pocket Duo Lite** (`SM6125` + Adreno 610).

## Dual-Screen Layout & Themes

- **3 Switchable Frontend Themes:** **`Cocoon Dual`**, **`iiSU Nostalgia`**, and **`ES-DE`** layouts spanning both displays cleanly with uniform AMOLED Black / Midnight Slate styling and a **Settings → About** technical card.
- **Top Screen (`DSI-1` `1200×675` fullscreen — *Stage*):**
  - Fullscreen zero-copy OpenGL ES gameplay canvas with **Sharp Bilinear**, **Integer**, **LCD**, and **CRT** shaders.
  - Game hero showcase, box art, and system carousels when browsing your library (`~/DuoLibrary/Games/`).
- **Bottom Screen (`DP-1` `800×520` — *Companion Deck*):**
  - **NDS / DSi Native Dual-Screen Split:** Renders the lower DS/DSi display directly on `DP-1` with **1:1 capacitive touchscreen stylus** input.
  - **In-Game Companion:** **6-slot visual save-state pod** (live thumbnail previews + instant Save/Load), quick shader & aspect toggles, fast-forward/rewind controls, and `DuoDarkTrackpad` backlight-off dimming when playing single-screen systems.

## 6-Console SM6125 Tuning & Verified Cores

Every core runs on a dedicated **Cortex-A73** emulation thread with zero-copy GLES upload, Dynamic Rate Control (DRC) audio, and explicit Turnip Vulkan ICD pinning (`10_freedreno_a610.json`):

| Console | Primary Core / Standalone | Highlights on Duo Lite |
|---|---|---|
| **GB / GBC** | `gambatte` (`v0.5.0-netlink`) | Locked `59.73 fps` (`1.02–1.60 ms` avg frame time), LCD shader |
| **GBA** | `mgba` (`0.10.5`) | Official BIOS verified, full speed with Sharp Bilinear / LCD |
| **NDS / DSi** | `melondsds` (`1.4.0`) | Promoted #1 core with auto `melonds_console_mode=dsi` and native `DSI-1` + `DP-1` dual-screen stylus split |
| **PSP** | Standalone **`PPSSPPSDL v1.20.4`** + `ppsspp_libretro.so` | Turnip Vulkan 1.3 at **`2×` (`960×544`)** with 31 official PPSSPP assets |
| **3DS** | Standalone **`Azahar 2126.2`** (ARM64 Flatpak) | Pinned Turnip Vulkan release supporting `.3ds`/`.3dsx` and dual-screen play |

## BIOS Verification (15/15 Official MD5)

- Includes an 18-entry built-in BIOS registry covering GB, GBC, GBA, NDS, DSi, PS1, Dreamcast, Sega CD, and PPSSPP assets.
- Verifies **15/15 official Redump/No-Intro/Libretro MD5 checksums** directly against `~/DuoLibrary/Games/BIOS/` (with `BIOS/dc/`, `BIOS/melonDS DS/`, and `BIOS/PPSSPP/` layout support). Local BIOS files are never tracked in git (`.gitignore`).

## Build & Self-Test

```bash
cd duostack
./scripts/cross-build.sh
DUO_SSH_KEY=~/.ssh/duo_key ./scripts/install-duo.sh root@10.55.0.1

# Live Wayland self-test
./duoretroid-selftest
```
