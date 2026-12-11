# *Sonic Adventure 2* (`AppID 213610`) `0x008635A8` Root-Cause Autopsy & Global `FEX_X87REDUCEDPRECISION` / First-Run Config Seeding Matrix

**Date:** `2026-12-11`  
**Hardware:** Retroid Pocket Duo Lite (`Qualcomm SM6125` · `4×` Cortex-A53 LITTLE `0–3` + `4×` Cortex-A73 BIG `4–7` @ `2016 MHz` · Adreno 610 @ `950 MHz` · `5.35 GiB` RAM + `2.67 GiB` ZRAM)  
**Production Stack:** Lean `K1` kernel `7.2.11-nf-va48-a73-p2`, Clang IR PGO + ThinLTO `Mesa 26.3.1` (`0001..0008`), `DXVK 2.7.1` (`0001..0003`, ARM64EC + x32), `Wine 11.16 Hangover`, `FEX-2612` (`0001..0008`), `libduo_sched.so` v2.1, `duosteam-real-ctl` (`P5-C`/`P1-A`/`P3-D`), KWin `[duosteam-launcher-top]`  
**Compliance:** **100% ToS-Clean** — ZERO cracking, unpacking (`Steamless` forcibly disabled in `--steam-mode real`), or binary patching of `sonic2app.exe`, `Launcher.exe`, or `steam_api.dll`. Every run executes the untouched official Steam depot binary against persistent official 64-bit `Steam.exe`.

---

## 1. Executive Summary

Previously listed as **⚫ Unplayable (`0.00 FPS`)** in [`docs/GAME_COMPATIBILITY.md`](../GAME_COMPATIBILITY.md) and [`unified_steam_real_drm_matrix.md`](unified_steam_real_drm_matrix.md) due to an unhandled page fault at `0x008635A8` under `hangover-fex` and an infinite SEH `NULL`-call spin under `box64`, ***Sonic Adventure 2* (`213610`)** was the **final remaining Class 1 `.bind` SteamStub title** still unplayable on DuoLinux.

Live memory-decrypted `.text` disassembly (independently corroborated by a local Qwen 35B analysis pass) and a 17-candidate single-variable A/B campaign (`5` startup/crash candidates + `12` active City Escape 3D performance candidates) unlocked **three 100% global, ToS-clean platform features** and propelled *Sonic Adventure 2* from **`0.00 FPS` crash → 🟢 LOCKED `60 FPS`** — achieving **`5/5` (`100%`) Class 1 `.bind` SteamStub** and **`6/7` multi-class DRM unlocks**:

| Stage (*Sonic Adventure 2* — Active **City Escape 3D** Snowboarding Gameplay) | Avg FPS | Med FPS | 1% Low | p99 ms | SD ms | Game GPU% | KWin GPU% | CPU% | Temp (C/G) | PWM | Faults / Xruns | Verdict |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|---:|---|---|
| **Prior Status (`cd65097`)** | `0.00` | `0.00` | — | — | — | `0.0%` | — | — | — | — | Crash | ⚫ Unplayable (`0x008635A8` / Box64 spin) |
| **Locked City Escape 3D Baseline** (`720p`, `hangover-fex`, `TSO=1`, `X87RP=0`, `mfl=1`) | `15.89` | `16.37` | `9.69` | `103.21` | `13.44` | `28.3%` | `2.6%` | `193.7%` | `73.4 / 61.9 °C` | `29.6` | `0 / 0` | 🔴 100% CPU-bound (`extF80` softfloat) |
| **Combined Winners — Balanced (`PWM ≤ 80`)** (`P2-H`, `960×540`, `X87RP=1`, `TSO=0`, `mfl=3`, `60 cap`, `immediate`) | **`59.85`** | **`60.26`** | **`38.15`** | **`26.21`** | **`2.69`** | `82.8%` | `8.5%` | `172.0%` | `76.3 / 68.7 °C` | **`26.9`** | **`0 / 0`** | **🟢 LOCKED 60 FPS (`+276.7% / 3.77×`)** |
| **Combined Winners — Max Performance (`2016/950 MHz`)** (`960×540`, `X87RP=1`, `TSO=0`, `mfl=3`, `maxFrameRate=60`, `immediate`) | **`59.81`** | **`60.08`** | **`41.62`** | **`24.03`** | **`2.04`** | `81.9%` | `8.5%` | `169.6%` | `76.0 / 68.4 °C` | **`42.8`** | **`0 / 0`** | **🟢 LOCKED 60 FPS (`SD -84.8%`, `max_ft 32.06 ms`)** |
| **Zero-Override Production Clean First-Run (`Config/` Deleted → Auto-Seeded)** — Balanced / Max | **`60.44` / `60.95`** | **`60.53` / `59.97`** | **`43.70` / `25.18`** | `22.89 / 39.71` | `1.78 / 3.64` | — | — | — | `76.2 / 69.3 °C` | **`26.7` / `43.7`** | **`0 / 0`** | **🟢 LOCKED 60 FPS (Zero-Setup Auto-Seed PASS)** |
| **Consecutive Cold Launch Audit (Balanced, Combined Winners)** | — | — | — | — | — | — | — | — | — | — | **`0 / 0`** | **✅ `5/5` PASS (`8.70–8.73 s`, same `Steam.exe`, `0` strays)** |

---

## 2. Forensic Autopsy of `0x008635A8` / `0x00401C13` & Box64 SEH Spin

### 2.1 PE Inspection & Live Decrypted `.text` Disassembly
- **`sonic2app.exe`:** PE32 x86 (`0x014C`), `21.86 MB`, `ImageBase = 0x00400000`, `LAA = False`, imports `d3d9.dll`, `d3dx9_42.dll`, `steam_api.dll`, `xinput1_3.dll`, `dinput8.dll`, `dsound.dll`, carrying a `.bind` SteamStub section that encrypts `.text` (`0x00401000..0x00870591`) on disk. Official `Steam.exe` decrypts `.text` transparently in memory with zero binary mutation.
- **`Launcher.exe`:** PE32 x86 (`0x014C`), `1.88 MB`, mixed-mode **C++/CLI `.NET` WinForms** (`CLR` directory present, imports `mscoree.dll`, `MSVCR90.dll`, `msvcm90.dll`). On Windows, Steam invokes `Launcher.exe` on first launch solely to generate `Config\UserConfig.cfg` and `Config\Keyboard.cfg`. On DuoLinux, `duosteam-run` disables `mscoree` and Wine Mono does not support mixed-mode C++/CLI IJW assemblies; meanwhile `PeInspector::discoverBestExecutable()` decisively selects `sonic2app.exe` (`670` vs. `531` score, `+139` margin).
- **Failure 1 (`0x00401C13` — Missing `Config\UserConfig.cfg`):**
  - `LoadUserConfig` (`0x00405310`) calls `TiXmlDocument::LoadFile("...\\Config\\UserConfig.cfg")`, logs `"Failure to load the user config file! \n"`, and returns `NULL`. The caller at `0x00401C13` dereferences `NULL + 0x04` (`READ 0x00000004`).
- **Failure 2 (`0x008635A8` — `UserConfig.cfg` Present, Missing `Config\Keyboard.cfg`):**
  - `LoadKeyboardConfig` (`0x004055d0`) calls `TiXmlDocument::LoadFile("...\\Config\\Keyboard.cfg")`.
  - When `Keyboard.cfg` exists, `0x0040563d..0x00405658` executes `memcpy_s(config + 0x3c, 0x120, 0x008ae040, 0x120)` — copying Sega's 36-entry (`288 B`) default key-binding table before applying `<Players>/<Player>/<key index="..."/>` overrides via `0x00405590` (lookup table `0x0174f348`).
  - When `Keyboard.cfg` is absent, `0x00405618` (`je 0x40646e`) logs `"Failure to load the key config file! \n"`, sets `config->keyboardLoaded = 0` (`[ecx+0x28] = 0`), and **skips the `memcpy_s` completely**, leaving `config->keyBindings[0..35]` as **uninitialized Win32 heap garbage** (e.g., `0x54530031`, varying every boot).
  - On the very first input poll after `dinput_device_GetDeviceState(256)` + `XInputGetState`, `KeyboardDevice::IsKeyDown(int keyIndex)` at **`0x00863590`** executes:
    ```x86asm
    86359e: mov    0x420(%esi),%eax          ; active 256-byte DirectInput key buffer index
    8635a4: mov    0x8(%esp),%ecx            ; ECX = uninitialized heap keyIndex (e.g. 0x54530031)
    8635a8: mov    0x89e9e8(,%ecx,4),%edx    ; FAULT: g_dikTable[ECX] -> 0x0089E9E8 + 4*0x54530031 = 0x51D5EAAC
    8635af: shl    $0x8,%eax
    8635b2: add    %eax,%edx
    8635b4: movsbl 0x21c(%edx,%esi,1),%eax   ; DirectInput keybuf[buf][DIK_code] & 0x80
    ```
  - Table `0x0089e9e8` in `.rdata` is the sequential DirectInput `DIK_*` scancode table (`0x01..0x40...`), explaining 100% why the faulting read address shifted on every run (`0xA6675AD0`, `0x51D5EAAC`, `0xCA1FC7A4`, `0xBE1BA38C`).
- **Failure 3 (`wowbox64.dll` Worker-Thread SEH `NULL`-Call Spin):**
  - Even with valid `UserConfig.cfg` + `Keyboard.cfg`, both `box64-tuned` (`1,659,223` SEH trace lines in `14 s`) and `box64-safe` (`907,447` lines in `18 s`) spin infinitely in `EXCEPTION_ACCESS_VIOLATION` (`pc=0x0`, `lr=0x00006fffff9d8e54`) on a secondary worker thread while the main thread reaches the Omo-Chao loading screen. `hangover-fex` (`libwow64fex.dll`) exhibits **zero** `0xC0000005` exceptions and boots cleanly every single run.

### 2.2 Authentic First-Run XML Config Contract
- **`Config/UserConfig.cfg`:** `FullScreen="0" Display="0" Res="1" Width="960" Height="540" RefreshRate="60" Language="0" Analytics="0"` (`Language="0"` = English; `960×540` = exact `2×` integer scale to `1920×1080` `DSI-1` via KWin `[duosteam-game-top]` with zero rotated-mode rejection).
- **`Config/Keyboard.cfg`:** Root element `<Players>` (matching `0x00407270` `FirstChildElement("Players")`) containing two `<Player>` children (`Player 1`: `InputWay="1" Vibrate="1"`, `Player 2`: `InputWay="0" Vibrate="0"`) with `<key index="0" />`..`<key index="19" />` — binding Player 1 natively to the built-in Xbox 360 gamepad (`045e:028e`) via XInput with native `(A)` / `(B)` / `START` HUD prompts.

---

## 3. Single-Variable Global A/B Matrices

### 3.1 `P1` — Startup Crash (`0x00401C13` / `0x008635A8`) & CPU Translator Matrix (`5` Candidates)

| ID | Candidate (100% ToS-Clean Runtime Layer) | CPU Backend | Observed Result | Visual QA | Verdict |
|---|---|---|---|---|---|
| **`P1-Base`** | Stock `cd65097` `duosteam-run` (absent `UserConfig.cfg` / `Keyboard.cfg`) | `hangover-fex` | Crashes `0x00401C13` (`READ 0x4`) without `UserConfig.cfg`; crashes `0x008635A8` (`READ 0x51D5EAAC`) without `Keyboard.cfg` | None | Baseline |
| **`P1-A`** | Host allocator zeroing (`MALLOC_PERTURB_=0`, `UserConfig.cfg` only) | `hangover-fex` | Still crashes `0x008635A8` (`READ 0xBE1BA38C`); Wine's Win32 `RtlAllocateHeap` ignores glibc `MALLOC_PERTURB_` | None | **REJECTED** |
| **`P1-B`** | Launch official `.NET` `Launcher.exe` with `mscoree=b` enabled | `hangover-fex` | Fails immediately (`Wine Mono is not installed`; mixed-mode C++/CLI `msvcm90.dll` unsupported) | None | **REJECTED** |
| **`P1-C`** | **Non-destructive declarative `firstRunConfigs` seeding (`Config/UserConfig.cfg` + `<Players>` `Config/Keyboard.cfg` `InputWay="1"`) + `hangover-fex`** | **`hangover-fex`** | **PASS (`0` `0xC0000005` faults!)** — Boots cleanly through Omo-Chao → Intro → Title → Main Menu → Hero Story → **City Escape 3D** with native Xbox 360 prompts | **PASS** | **✅ KEPT (GLOBAL)** |
| **`P1-D`** | `box64-tuned` WITH valid `UserConfig.cfg` + `Keyboard.cfg` | `box64-tuned` | Main thread reaches Omo-Chao loading; worker thread `09d4` spins infinitely in `pc=0x0` SEH exceptions (`1,659,223` lines / `14 s`) | Loading only | **REJECTED** |
| **`P1-E`** | `box64-safe` WITH valid `UserConfig.cfg` + `Keyboard.cfg` | `box64-safe` | Identical infinite worker-thread `pc=0x0` SEH spin (`907,447` lines / `18 s`) | — | **REJECTED** (route `213610` to `hangover-fex`) |

### 3.2 `P2` — Active **City Escape 3D** Performance, x87 FP64 & Frame-Pacing Matrix (`12` Candidates, Balanced `PWM ≤ 80`)

Live `perf record -F 999` on the locked `720p` City Escape 3D baseline (`15.89 FPS`, `28.3%` GPU, `193.7%` CPU) exposed the exact CPU wall inside `libwow64fex.dll`:
- `FEXCore::CPU::OpHandlers<IROps>::handle4` → **`bl extF80_to_f32`**
- **`softfloat_subMagsExtF80`** and **`cephes_f128_tanl`**

Every 3D transform, skinning matrix, collision check, and snowboarding physics step in `sonic2app.exe` was executing software 80-bit `extF80` softfloat emulation instead of native ARM64 FP64 NEON. Enabling **`FEX_X87REDUCEDPRECISION=1`** ALONE jumped active gameplay **`+249% / 3.49×` (`15.89 → 55.51 FPS`)**! Post-`X87RP=1` `DXVK_HUD` confirmed `960×540` draws `489` draw calls across `3` render passes / `3` queue submissions at up to **`77.3 FPS`** uncapped (`67.37 avg / 68.63 med FPS` — `+14.4%` raw headroom above `60 FPS`), proving `d3d9.maxFrameLatency = 1` + `FIFO` caused `60 → 30` VBlank drops and motivating `d3d9.maxFrameLatency = 3` + `d3d9.maxFrameRate = 60` + `immediate`.

| ID | Candidate (Active **City Escape 3D** Snowboarding, Balanced `PWM ≤ 80`) | Res | Avg FPS | Med FPS | 1% Low | p99 ms | SD ms | Game / KWin GPU% | CPU% | Temp (C/G) | PWM | Faults / Xruns | Verdict |
|---|---|---|---:|---:|---:|---:|---:|---:|---:|---|---:|---|---|
| **Base** | `hangover-fex`, `TSO=1`, `X87RP=0`, `mfl=1`, `immediate` | `720p` | `15.89` | `16.37` | `9.69` | `103.21` | `13.44` | `28.3% / 2.6%` | `193.7%` | `73.4 / 61.9` | `29.6` | `0 / 0` | **BASELINE** |
| **`P2-A`** | `+ FEX_TSOENABLED=0` alone | `720p` | *(~`19` HUD)* | — | — | — | — | `32.2% / 3.0%` | `199.1%` | `73.3 / 60.7` | `28.6` | `0 / 0` | **KEPT (combo)** (`+14%` GPU throughput) |
| **`P2-B`** | **`+ FEX_X87REDUCEDPRECISION=1` ALONE** | `720p` | **`55.51`** | **`56.67`** | **`36.96`** | **`27.06`** | **`4.09`** | `89.2% / 9.1%` | `158.1%` | `71.7 / 68.2` | `20.9` | `0 / 0` | **✅ HUGE KEPT (`+249% / 3.49×`!)** |
| **`P2-C`** | **`P2-B` + `FEX_TSOENABLED=0`** | `720p` | **`56.60`** | **`56.55`** | `34.64` | `28.87` | `4.07` | `89.9% / 9.2%` | **`136.7%`** (`-21.4 pp`) | `71.0 / 68.5` | `21.3` | `0 / 0` | **✅ KEPT (`+1.09` avg, `-21.4 pp` CPU)** |
| **`P2-D`** | `P2-C` + `FIFO` + `d3d9.presentInterval=1` | `720p` | `55.42` | `56.78` | `35.96` | `27.81` | `3.99` | `88.9% / 9.1%` | `136.4%` | `71.0 / 68.3` | `20.6` | `0 / 0` | Neutral (`98%` GPU-bound at `720p`) |
| **`P2-E`** | `P2-D` + `TU_DEBUG=noconform,gmem` (`autotune=default`) | `720p` | `39.62` | `39.23` | `32.14` | `31.12` | `5.85` | `93.1% / 6.3%` | `104.7%` | `66.3 / 64.9` | `16.2` | `0 / 0` | **REJECTED (`-28.5%`; keep `profiled`)** |
| **`P2-F`** | `P2-D` at **`960×540`** (exact `2×` integer scale to `1080p`) | `540p` | `56.30` | `58.38` | `30.48` | `32.81` | `4.09` | `81.4% / 8.4%` | `140.9%` | `71.5 / 67.0` | `20.3` | `0 / 0` | **KEPT** (`-7.5 pp` GPU, `+1.6` med) |
| **`P2-G`** | `P2-F` + **`d3d9.maxFrameLatency = 3`** (`FIFO`) | `540p` | `57.49` | `59.78` | `28.68` | `34.86` | `4.95` | `81.5% / 8.7%` | `138.9%` | `72.4 / 67.8` | `21.6` | `0 / 0` | **KEPT (`mfl=3` `+1.4` med; FIFO drops 60→30)** |
| **`P2-H`** | **`P2-G` + `60 FPS` DXVK cap + `immediate` + `presentInterval=0`** | **`540p`** | **`59.85`** | **`60.26`** | **`38.15`** | **`26.21`** | **`2.69`** | **`82.8% / 8.5%`** | `172.0%` | `76.3 / 68.7` | **`26.9`** | **`0 / 0`** | **🏆 WINNER (🟢 LOCKED 60 FPS! `max_ft 38.97 ms`)** |
| **`P2-I`** | `P2-H` at `1280×720` (`720p`) | `720p` | `54.82` | `55.77` | `32.19` | `31.06` | `3.77` | `93.2% / 5.8%` | `155.7%` | `74.5 / 69.6` | `26.2` | `0 / 0` | Rejected vs `540p` (`99.0%` GPU-saturated) |
| **`P2-J`** | `P2-H` + `TU_DEBUG=noconform,sysmem` (`autotune=default`) | `540p` | `59.00` | `59.72` | `39.87` | `25.08` | `2.46` | `83.4% / 8.0%` | `170.5%` | `76.0 / 68.3` | `25.9` | `0 / 0` | Neutral (`profiled` wins avg/med) |
| **`P2-K`** | `P2-H` + `DUO_TU_FP16_FS=0` *(FP16 ablation)* | `540p` | `59.91` | `60.31` | `38.05` | `26.28` | `2.73` | `81.8% / 8.5%` | `170.9%` | `76.9 / 68.4` | `27.4` | `0 / 0` | **Keep global `DUO_TU_FP16_FS=1`** (`-4.2 ms` max_ft, `-0.6 °C`, `0` defects) |
| **`P2-L`** | `P2-G` + `MESA_VK_WSI_PRESENT_MODE=mailbox` + `presentInterval=1` (uncapped) | `540p` | `67.37` | `68.63` | `37.64` | `26.57` | `3.23` | `93.0% / 6.4%` | `159.1%` | `75.4 / 69.7` | `26.4` | `0 / 0` | Rejected (runs 14% fast-forward physics without 60 cap; proves `+14.4%` headroom) |

---

## 4. Global Platform Changes Landed (`100%` ToS-Clean)

| File | Global Feature Landed | Scope & Guardrails |
|---|---|---|
| [`overlay/usr/local/bin/duosteam-run`](../../overlay/usr/local/bin/duosteam-run) | **1. `fexX87ReducedPrecision` (`FEX_X87REDUCEDPRECISION=1`):** First-class ledger boolean + env override (`--env FEX_X87REDUCEDPRECISION=0/1` always wins; default unset so x87-precision-sensitive apps are untouched; skipped on Wine JVM).<br>**2. Deduplicated `DXVK_CONFIG` Merger + `dxvkMaxFrameLatency` / `dxvkMaxFrameRate`:** First-class ledger integer keys + deterministic ordered key-replacement merger eliminating duplicate conflicting keys (e.g., cleanly replacing base `d3d9.maxFrameLatency = 1` with `3` and adding `d3d9.maxFrameRate = 60`).<br>**3. Global Non-Destructive `firstRunConfigs` Seeding:** Declarative ledger `"firstRunConfigs"` map (with safe path-traversal validation and case-insensitive existence checks) creates missing parent dirs and writes default configs **ONLY when absent**, never overwriting user customizations. Surfaced in `--dry-run` JSON. | Applies cleanly to every current & future x87-heavy 32-bit FEX title and mixed-mode `.NET` launcher game; zero game binary mutation. |
| [`overlay/usr/local/libexec/duosteam-real-ctl`](../../overlay/usr/local/libexec/duosteam-real-ctl) | Added `"FEX_X87REDUCEDPRECISION"` to `clean_steam_env()` strip tuple so game x87 precision flags never leak into `Steam.exe` / Chromium CEF. | Protects persistent `steam-real-prefix` stability globally. |
| [`overlay/usr/share/duosteam/hardware_compat_ledger.json`](../../overlay/usr/share/duosteam/hardware_compat_ledger.json) | Promoted `213610` (*Sonic Adventure 2*) from `Unplayable` → **`Locked`** (`hangover-fex`, `steamMode: "real"`, `fexTso: false`, `fexX87ReducedPrecision: true`, `res: "540p"`, `dxvkMaxFrameLatency: 3`, `dxvkMaxFrameRate: 60`, `dxvkConfig: "d3d9.presentInterval = 0"`, `presentMode: "immediate"`, `firstRunConfigs` for `Config/UserConfig.cfg` + `Config/Keyboard.cfg`). | Synced live to `/usr/share/duosteam/hardware_compat_ledger.json` on `10.55.0.1`. |

---

## 5. Production Verification, `5/5` Cold Launches & Zero-Regression Gates (`10.55.0.1`)

### 5.1 `5/5` Consecutive Cold Launch Reliability Audit (Balanced)
| Run | Status | Boot to Active MangoHud CSV | `Steam.exe` PID | Same Persistent Steam? | Strays After Exit |
|---:|---|---:|---:|---|---:|
| 1 | **PASS** | `8.70 s` (`8,697 ms`) | `999324` | **YES** | `0` |
| 2 | **PASS** | `8.72 s` (`8,722 ms`) | `999324` | **YES** | `0` |
| 3 | **PASS** | `8.71 s` (`8,706 ms`) | `999324` | **YES** | `0` |
| 4 | **PASS** | `8.72 s` (`8,720 ms`) | `999324` | **YES** | `0` |
| 5 | **PASS** | `8.73 s` (`8,725 ms`) | `999324` | **YES** | `0` |

### 5.2 Clean First-Run Zero-Override Verification & Cross-System Gates
- **Clean First-Run Auto-Seeding (Zero Overrides):** Deleted `Config/` completely inside `_bench_tmp/213610`, launched zero-override `duosteam-run --appid 213610 --workdir ... --exe .../sonic2app.exe --mangohud 1`. Both `Config/UserConfig.cfg` (`960×540` English `FullScreen="0"`) and `Config/Keyboard.cfg` (`907 B`, `<Players>` `InputWay="1"`) auto-seeded in `2.51 s`, booted cleanly through File Load → Main Menu → Hero Story → **City Escape 3D** with native Xbox `(A)`/`Brake (B)` prompts: **Balanced `60.44 avg / 60.53 med / 43.70 1% low` (`SD 1.78 ms`, `PWM 26.7`)** & **Max Performance `60.95 avg / 59.97 med` (`PWM 43.7`)**, `0` GPU/SMMU faults, `0` audio xruns, `0` strays, `refcount=0`, live `spectacle` Visual QA **PASS** (full-bleed 16:9 `DSI-1`, untouched `DP-1` deck). `_bench_tmp/213610` deleted immediately after (`14 GiB` free on `/`).
- **Global Zero-Regression & Device Health Gates (`2026-12-11`, `10.55.0.1`):**
  - `--dry-run` override isolation PASS (`--env FEX_X87REDUCEDPRECISION=0` overrides ledger `true`; `1173820` *FFVI* retains `d3d9.maxFrameLatency = 1` with no `FEX_X87REDUCEDPRECISION`)
  - **`duobench_cpu_x64.exe`:** `742.19 ms` (`score 134.7`), 100% bit-exact (`chk=a341c1f8_630eeb08_1089.728`)
  - **`3DMark Ice Storm` Balanced (`PWM ≤ 80`):** Overall **`17,920`** (Graphics **`19,937`**: `GT1 87.02 FPS`, `GT2 86.36 FPS`; Physics **`13,236`**: `42.02 FPS`; `0` GPU/SMMU faults, `refcount=0`)
  - **Isolated DuoSteam Unit & UI Suite:** **`DUOSTEAM_SELFTEST_PASS (12/12)`** (live `session.vault` untouched at `0600` `1,385 B`)
  - **Device Health & Global Persistence Gates:** `toolkit/duo-health-check.sh root@10.55.0.1` **`PASS=23 WARN=0 FAIL=0`** · `toolkit/verify-global-persistence.sh --host root@10.55.0.1` **`PASS=52 FAIL=0`** (`syncthing@duo` active, `14 GiB` free on `/`, `balanced` idle `56.1/55.4 °C` `0 RPM`, `0` strays)
