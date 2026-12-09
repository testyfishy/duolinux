# Need for Speed: Underground 2 (Recompiled Native ARM64 Port)

- **Slug:** `nfsu2`
- **Title:** `Need for Speed: Underground 2`
- **Year / Platform:** `2004 / PC (Windows x86 -> Native AArch64 Static Recompilation)`
- **RomM Platform:** `win` (`platform_id: 16`, `fs_slug: windows`)
- **RomM ID:** `990`
- **Status:** `Verified`
- **Runtime Pin:** `manuelpllull/nfsu2-recompiled-r36s @ v1.1.0` (`NFSU2-R36S-v1.1.0.zip`)
- **Reference Upstream:** `codepdbh/nfsu2-recompiled @ v0.14.19` (Android ARM64 Evolved reference)
- **GPTK Config:** `nfsu2/nfsu2.gptk`
- **Save Paths:** `AppData/Local/NFS Underground 2`, `memcard`
- **Graphics Backend:** `OpenGL ES 3.2 (Adreno 610 Mesa 26.3.1-lto, native Wayland)`

## Verified Executables (`SPEED2.EXE` SHA-256 Map)

| Edition | File Size | SHA-256 | Paired Runtime Binary | Extra Env |
|---|---:|---|---|---|
| PC v1.0 (Unpacked, RomM `rom 990`) | `4,788,224` B | `04b83e2d13c91c6ec294b578a08240ebcfff6fa9513df584edaa968e4ab9990c` | `nfsu2/nfsu2.aarch64.v10` | *(none)* |
| PC EU v1.2 (Unpacked) | `4,800,512` B | `f9dd86c054878ce6276beb07c1fd61874f7a1e4bf1f241b084c65b73e24168a7` | `nfsu2/nfsu2.aarch64.v12` | `NFSU2_PARALLEL_THREADS=7263c7` |

- `exe_v10_sha256: 04b83e2d13c91c6ec294b578a08240ebcfff6fa9513df584edaa968e4ab9990c`
- `exe_v10_bin: nfsu2/nfsu2.aarch64.v10`
- `exe_v12_sha256: f9dd86c054878ce6276beb07c1fd61874f7a1e4bf1f241b084c65b73e24168a7`
- `exe_v12_bin: nfsu2/nfsu2.aarch64.v12`
- `runtime_archive: runtime/NFSU2-R36S-v1.1.0.zip`
- `runtime_archive_sha256: 572f3797f91c8238452c75c765f470bdb97338b8f274b0c5f56a80aaddc3599b`
- `widescreen_dat: nfsu2/widescreen/NFSUnderground2.WidescreenFix.dat`

## DuoLinux Runtime & Adreno 610 Notes

- **Display:** Runs natively under KWin Wayland (`SDL_VIDEODRIVER=wayland`, `SDL_VIDEO_WAYLAND_WMCLASS=nfsu2`) fullscreen on primary `DSI-1` (`16:9` landscape, `nfsu2-top` KWin rule). Do **not** run R36S `NFSU2.sh` (KMSDRM/VT-unbind) and do **not** set `NFSU2_ROTATE`. For `v1.0` (`SPEED2.EXE`), DuoRetroid keeps `NFSU2_ASPECT=auto` (full-bleed 16:9) with `NFSU2_WIDESCREEN=0` so ThirteenAG's bundled `v1.2` HUD offset table does not shift `v1.0`'s speedometer, minimap, or menus vertically off-screen.
- **Graphics:** Uses built-in `d3d9_gles::IDirect3DDevice9GLES`. Do **not** set `MESA_GLES_VERSION_OVERRIDE=2.0` by default — leaving it unset exposes native **OpenGL ES 3.2** on Adreno 610 (`FD610`, Mesa `26.3.1-lto`), unlocking instanced world draws (`NFSU2_INSTANCING=1`), NPOT textures, D24S8, and GLES shader binary caching (`shadercache/`).
- **Recommended Default (`Balanced PWM <= 80`):** **`100%` (`1200×674`) + `--cap30` + GLES 3.2** (`duo-gamemode`, `taskset -c 4-7`, `uclampset -m 640`, `NFSU2_DRAW_DIST=200`, official `NFSU2_REGISTRY` Balanced keys with headlights/car lighting/road reflections/neon glow) — verified **`29.85 avg FPS` (`99.5%` 🟢 Locked, `29.82` 1% low, `p99 33.53 ms`, `SD 0.02 ms`, `28.8%` GPU, `65.8 °C`, `PWM 27`, `0` xruns)** in active Bayview night racing. Switch to `Cap: 60` on `DP-1` for `38.2–45.1 FPS` (`100%` `41.29` / `50%` `45.05`) unlocked racing.
- **Telemetry:** Parses live `[NFSU2 PERF]` and `[NFSU2 GPU]` (`busiest engine`) lines from stdout/stderr directly into DuoRetroid's `DP-1` companion frame-time graph and hardware metrics pills (`<= 800×520`, `autoDimBottomInGame` guard active).

## Controls (Verified Built-In SDL2 Xbox 360 GameController / `nfsu2.gptk`)

- **Left Stick:** Analog Steering
- **A (South):** Accelerate / Throttle
- **X (West):** Brake / Reverse
- **B (East):** Handbrake (E-Brake)
- **Y (North):** Change Camera
- **R1 (RB):** Nitrous (NOS)
- **L1 (LB):** Look Behind
- **R2 (RT) / L2 (LT):** Shift Up / Shift Down
- **D-Pad:** Shop/Event (Up), Career (Down), World Map (Left), SMS (Right)
- **Start:** Pause Menu | **Select:** Reset Car
- **Select + R3:** Toggle On-Screen FPS | **Select + Start:** Quit Game

## Save & RomM Cloud Sync

- **Game Save Directory:** `<gamedata>/AppData/Local/NFS Underground 2/` (career profiles) bridged with `<gamedata>/memcard/profiles/` (excluding stock `LOCALE_*.loc` files).
- **RomM Bundle:** Deterministic sorted-entry zip `~/DuoLibrary/Games/Saves/ports/nfsu2_memcard.zip` synced via RomM `rom 990` `/api/saves` (`slot: "default"`, `emulator: "nfsu2-recompiled"`, offline SQLite queue + auto-flush verified).
