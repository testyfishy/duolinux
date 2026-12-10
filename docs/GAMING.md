# Gaming on DuoLinux: Local Steam, Retro Emulation, Recompiled Ports & PC Streaming

> [!IMPORTANT]
> **Current Architecture (`2026-12-10`, `fd48507`):** While Valve's official Electron Steam client cannot run natively on SM6125's ARMv8.0 Cortex-A73 cores, **DuoLinux plays Steam & Windows PC games locally at full speed** via [**DuoSteam**](../duostack/apps/duosteam/README.md) (`50–60 MB` RSS native Qt6 launcher with passwordless QR auth, automatic bidirectional Steam Cloud Sync, **16 Tier 1 native ARM64 engine families** with `0%` x86 translation, and a hardened Tier 2 `Wine 11.16 Hangover + FEX-2612 0001..0008 + DXVK 2.7.1 ICF/UMA + Mesa 26.3.1 0001..0007` stack), plays **19 hardware-tested retro consoles & Native ARM64 Recompiled PC Ports** (*Need for Speed: Underground 2*) via [**DuoRetroid**](../duostack/apps/duoretroid/README.md), and streams `1080p60` Jellyfin via [**DuoFin**](../duostack/src/README.md) (`libmpv2` Vulkan `0.00%` KWin GPU) over **5 GHz `80 MHz` VHT Wi-Fi (`81.73 Mbps`)** with **Venus `AR50` hardware video decode**.
>
> - **Verified Local Game Performance (`59` titles / `72` runs, Balanced vs. Max Performance):** [**`docs/GAME_COMPATIBILITY.md`**](GAME_COMPATIBILITY.md)
> - **3-Tier Gaming Architecture Manifesto:** [**`docs/ARCHITECTURE_PHILOSOPHY.md`**](ARCHITECTURE_PHILOSOPHY.md)
> - **Master Performance Scorecard:** [**`docs/PERFORMANCE.md`**](PERFORMANCE.md)
>
> **PC Streaming (Moonlight + Sunshine)** remains an awesome optional companion for AAA / anti-cheat / DX12 titles that exceed SM6125's `5.3 GiB` RAM / Adreno 610 hardware envelope.

---

## Option 1 — Native Local Gaming (`DuoSteam` & `DuoRetroid`)

1. **Steam & Windows PC Games (`DuoSteam`):**
   - **Tier 1 Native ARM64 (`0%` x86):** Automatically runs untouched Windows Steam assets across **16 engine families** (`JVM/libGDX`, `Godot 3/4`, `NW.js/RPG Maker MV/MZ`, `LÖVE 2D`, `Mono/FNA`, `Ren'Py 8`, `Electron 35`, `HashLink 2`, `EasyRPG`, `ScummVM`, `AGS`, `OpenMW`, `DevilutionX`, `GZDoom`) — e.g. *Slay the Spire*, *Brotato*, *CrossCode*, *Ara Fell*, *Shadows of Adam* all lock `60 Hz` cleanly in Balanced Mode (`PWM ≤ 80`).
   - **Tier 2 Hardened Wine + FEX + DXVK (`0001..0008`) & ToS-Clean Official `Steam.exe` Runtime:** Plays DirectX 8–12 & Unity/C++ Windows titles (*Ys Origin*, *Gurumin*, *Sonic CD*, *Crypt of the NecroDancer*, *The Banner Saga*, *Evoland 2*, *CHRONO TRIGGER*, *Disgaea PC*, *Cat Quest*, *PAC-MAN 256*, *Final Fantasy VI PR*, *Cosmic Star Heroine*) plus `3DMark Ice Storm` (`17,268` Bal / **`17,526` Max**). Legitimately DRM-protected games (`.bind` SteamStub, `.dsstext` VMProtect, Denuvo `>100 MiB`) auto-escalate (`--steam-mode auto`) to a **100% ToS-clean persistent official 64-bit `Steam.exe` runtime** with single-sign-in DPAPI token bridging, S3-B v2 A53 containment, `3.1 s` warm re-launch, and zero binary modification — unlocking ***STEINS;GATE*** (`60.95 FPS` 🟢 Locked), ***Tales of Symphonia*** (Class 2 VMProtect `.dsstext`), ***Phoenix Wright: Ace Attorney Trilogy***, ***FINAL FANTASY VII (2013)***, and ***Mega Man Legacy Collection*** ([**DRM Matrix**](benchmarks/unified_steam_real_drm_matrix.md)).
2. **Retro Emulation & Recompiled Native Ports (`DuoRetroid`):**
   - **19 hardware-tested consoles** (`SNES`, `GBA`, `NDS`, `PS1`, `PSP`, `3DS`, `GameCube`, `Wii`, `PS2`, `PS Vita`, `Dreamcast`, `Saturn`, `Genesis/CD/32X`, etc.) with `0.00%` KWin direct scanout and `0` audio xruns, plus native ARM64 recompiled **Need for Speed: Underground 2** (`29.67/29.85` locked `--cap30`, `47.3–48.7` `--cap60`).

---

## Option 2 — PC Streaming (`Moonlight + Sunshine`) for Heavy AAA / Anti-Cheat Titles

| Side | Software | State |
|---|---|---|
| Device | `com.moonlight_stream.Moonlight` 6.2.0, Flathub aarch64 | **installed** |
| HTPC | Sunshine, `LizardByte.Sunshine` (winget) | optional on host PC |

Setup: Sunshine on the Windows/Linux host PC, paired to Moonlight on the device, then launch Steam Big Picture as a Sunshine app entry. With **5 GHz `80 MHz` VHT Wi-Fi (`81.73 Mbps` DL, `3.96 ms` med LAN RTT — see [`WIFI-5GHZ.md`](benchmarks/WIFI-5GHZ.md))** and **Venus `AR50` hardware decode** (`h264_v4l2m2m` / `v4l2h264dec` active on `/dev/video1` — see [`INTERCONNECT-AND-VENUS.md`](benchmarks/INTERCONNECT-AND-VENUS.md)), local streaming runs smoothly at `1080p60` without needing to pin Wi-Fi to `2.4 GHz` (keep `802-11-wireless.band ""` auto unless far from a 5 GHz AP).

---

## Daily Companion Tools

| Tool | Package | State |
|---|---|---|
| **Syncthing** | Debian `syncthing`, `syncthing@duo.service` (A53 `0–3` isolated, `13.6 MiB` PSS, Game Mode auto-pause) | **enabled and running** |
| **Tailscale** | `tailscale`, TUN mode (`tailscale0`) on `7.2.11-nf-va48-a73-p2` | **online (`Running`, `TUN=True`)** |
| **DuoFin (Jellyfin)** | Native Qt6 + `libmpv2` Vulkan (`0.00%` KWin GPU, `1080p30` Venus HW & `1080p60` `0` drops) | **shipped in DuoStack** |

Syncthing GUI: `http://127.0.0.1:8384` on the device (or over LAN/Tailscale/USB-C), or tunnel from PC:

```
ssh -i out/duo_ssh_key -N -L 8384:127.0.0.1:8384 root@<device>
```

---

## Historical Pre-DuoSteam & Pre-5GHz Notes (`2026-10` — Archived for Reference)

> [!NOTE]
> The archived measurements below predate **DuoSteam**, **5 GHz Wi-Fi (`81.73 Mbps`)**, **Venus `AR50` HW decode**, and **DuoFin** (`libmpv2` Vulkan) and are retained only as historical bring-up context.

- **Early 2.4 GHz Moonlight & Jellyfin tests (`7.2.0`):** On the original pre-regdb 2.4 GHz link (`57–72 Mbit/s` PHY), Moonlight sustained `1080p60 @ 20 Mbit/s` with `0` unrecoverable frames (UDP+FEC), while TCP Jellyfin buffered above `10 Mbit/s` and `jellyfin-desktop` QtWebEngine used ~45% CPU. Both limits were superseded by **5 GHz Wi-Fi (`81.73 Mbps`)**, **Venus `AR50` (`0084`–`0086`)**, and native **DuoFin** (`0.00%` KWin GPU).
