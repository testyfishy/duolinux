# Retroid Pocket Duo (Q-7790) — Experimental Bring-Up & Testing Guide

> [!WARNING]
> **EXPERIMENTAL / UNTESTED ON HARDWARE:** The maintainer only owns the **Retroid Pocket Duo Lite (`SM6125`)** and has **no Retroid Pocket Duo (`Q-7790`) hardware**. This branch (`feat/retroid-duo-experimental`) has been cross-compiled and syntax-verified, **not** booted on a non-Lite Retroid Pocket Duo. We cannot promise official support or directly debug Duo-specific kernel/hardware bugs — this guide and hardware generalization layer are provided strictly as a best-effort head start for Retroid Pocket Duo owners who want to experiment or contribute fixes back!

---

## Hardware Comparison: Duo Lite (`SM6125`) vs. Duo (`Q-7790`)

Both handhelds share the same **16:9 top + 4:3 bottom** clamshell form factor, which means DuoStack's dual-screen Stage/Deck layouts and Plasma 6 dual-display ergonomics map naturally between them. Under the hood, however, the SoC, GPU, displays, storage, wireless chip, and kernel are completely different:

| Subsystem | Retroid Pocket Duo Lite (Maintainer Hardware) | Retroid Pocket Duo (Standard / Non-Lite) |
|---|---|---|
| **SoC** | Qualcomm `SM6125` / `QCS6125` | Qualcomm Dragonwing **`Q-7790`** |
| **CPU Topology** | `4× Cortex-A53` (`cpu0-3`) + `4× Cortex-A73` (`cpu4-7`) | `3× Cortex-A520 @ 1.8 GHz` (`cpu0-2`) + `4× Cortex-A720 @ 2.4 GHz` (`cpu3-6`) + `1× Cortex-A720 @ 2.6 GHz` (`cpu7`) |
| **GPU** | Adreno 610 (`/opt/mesa-a610`, `10_freedreno_a610.json`, `TU_DEBUG=noconform`) | **Adreno 722 @ 1.15 GHz** (standard Mesa Turnip A7xx `freedreno_icd.aarch64.json` — **do not** use `/opt/mesa-a610`) |
| **RAM** | `5.3 GiB` usable (`6 GB` LPDDR4X) | `8 GB` RAM |
| **Storage** | eMMC + microSD | `128 GB` UFS 2.1 + microSD |
| **Wi-Fi / BT** | `WCN3990` (`ath10k_snoc`) / `WCN3950` | **`WCN7750`** Wi-Fi / Bluetooth |
| **Top Display** | `5.5"` `1080×1920@60` IPS (portrait-native, rotated) | `5.5"` **`1920×1080@120` AMOLED** |
| **Bottom Display** | `4.2"` `1280×960@60` IPS (`WL818S` bridge) | `4.5"` **`1280×960@120` AMOLED** |
| **Backlight sysfs** | `backlight` (top) + `serial0-0` (bottom) | Dynamically auto-discovered (`DUO_TOP_BACKLIGHT` / `DUO_BOTTOM_BACKLIGHT` overrides supported) |
| **Mainline Kernel** | `7.2.11-nf` (`SM6125` / ROCKNIX `SM6115` port) | Separate Retroid mainline **`7.3+` `Q-7790`** kernel & DTB |

---

## What This Branch Generalizes (Zero Regressions on Duo Lite)

Userspace components that previously hardcoded `SM6125` / `Adreno 610` / `serial0-0` paths now auto-detect the host hardware at runtime while preserving exact fast-paths on Duo Lite:

- **`overlay/usr/local/bin/duo-hw-profile`** — Sourceable bash helper & diagnostic CLI:
  - Detects `duo-lite` (`sm6125`), `duo` (`q7790`), or `generic-arm64` from `/proc/device-tree/compatible` and `/proc/device-tree/model`.
  - Discovers `DUO_LITTLE_CPUS` (`0-3` on SM6125, `0-2` on Q-7790) and `DUO_BIG_CPUS` (`4-7` on SM6125, `3-7` on Q-7790) dynamically from `/sys/devices/system/cpu/cpu*/cpufreq/cpuinfo_max_freq`, plus `DUO_BIG_POLICIES`.
  - Selects `/usr/share/vulkan/icd.d/10_freedreno_a610.json` + `MESA_VK_DEVICE_SELECT=5143:6010000` + `TU_DEBUG=noconform` **only** on SM6125/Adreno 610, and uses system `/usr/share/vulkan/icd.d/freedreno_icd.aarch64.json` (skipping `/opt/mesa-a610`) on Adreno 722 / Q-7790.
  - Auto-discovers GPU devfreq (`/sys/class/devfreq/*`) and Top vs. Bottom `/sys/class/backlight/*` nodes.
- **Gaming runtime (`toolkit/gaming/duo-gamemode-ctl`, `toolkit/gaming/duo-gamemode`, `overlay/usr/local/bin/duosteam-run`, `overlay/usr/local/bin/PPSSPPSDL`, `overlay/usr/local/bin/azahar`, `toolkit/gaming/duosteam-3dmark-runner.py`)**:
  - Uses dynamic `DUO_BIG_CPUS`, `DUO_BIG_POLICIES`, `DUO_GPU_DEVFREQ`, and `DUO_VK_ICD` while preserving Duo Lite's verified `performance` governor fast-path (`2016 MHz` A73 + `950 MHz` Adreno 610).
  - Skips `/opt/mesa-a610`, `TU_DEBUG=noconform`, and SM6125 device-ID pinning on Q-7790, preserves all 5/5 native ARM64 DuoSteam runtimes (Godot 3, JVM/libGDX, NW.js, 3DMark Choros IPC, Wine/DXVK), adds `900p`/`1080p` resolution presets, defaults to `675p` on Duo Lite / `720p` on Q-7790, and scales DXVK compiler threads to `4`.
- **Hardware daemons (`tools/duo-daemons/`)**:
  - `duo-bottom-backlight`, `duo-brightness-guard`, `duo-lid`, and `duo-backkey` share `duo-backlight-detect.hpp` to auto-discover primary/secondary `/sys/class/backlight/*` nodes (preserving `backlight` + `serial0-0` on Duo Lite).
  - `duo-fan` generalizes thermal zone scanning (including `cpuss`/`gpuss`/`pm7*`/`pm8*`/`tsens`/`soc` + generic fallback), PWM fan `hwmon` discovery, and multi-cluster BIG/PRIME `cpufreq-cpu*` fail-safe cooling devices (`cpufreq-cpu3` + `cpufreq-cpu7` on Q-7790).
- **DuoStack (`duostack/`)**:
  - `duostack/shared/duo_power.cpp` auto-discovers the bottom backlight sysfs node.
  - `duostack/apps/duotube/src/tube_video_widget.cpp` skips the SM6125 `65M px/s` Venus `AR50` ceiling cap on non-SM6125 SoCs (using `auto-safe` so Q-7790 can decode `1080p60`/`120Hz` cleanly), and `duostack/apps/duotube/sink/duotube_sink.cpp` dynamically pins to LITTLE cores (`0-3` on SM6125, `0-2` on Q-7790).
  - `duostack/apps/duoretroid` (`main.cpp`, `duoretroid_app.cpp`, `libretro_host.cpp`) & `duostack/apps/duosteam` (`duosteam_app.cpp`, `steam_auth_depot.cpp`) auto-discover GPU devfreq, dynamic BIG/LITTLE CPU affinity masks, and system Turnip Vulkan ICD without pinning `10_freedreno_a610.json` or `TU_DEBUG=noconform` on non-SM6125 GPUs.

---

## What Is *Not* Included Yet (Requires Q-7790 Hardware)

Do **not** flash Duo Lite's `SM6125` kernel (`7.2.11-nf`), `sm6125-retroid-pocket-duo-lite.dtb`, or `abl_signed-SM6115.elf` onto a Retroid Pocket Duo — they are for a completely different SoC and will not boot.

You will still need Q-7790-specific pieces from Retroid / upstream Linux / your device's stock Android firmware:

1. **Q-7790 Mainline Kernel & DTB (`7.3+`)** — From Retroid's mainline kernel resources for the Q-7790 Retroid Pocket Duo (plus matching `modules` tarball and `extlinux.conf` / boot entry).
2. **Android Vendor Firmware Blobs** — Extracted from your Retroid Pocket Duo's vendor/firmware partitions into `/usr/lib/firmware/` (notably **`WCN7750`** Wi-Fi/BT firmware, **Adreno 722** GPU zap/firmware, and **ADSP/CDSP/video** blobs for Q-7790).
3. **Display & Touch Mapping** — Verify DRM connector names (`DSI-1` / `DSI-2` / `DP-1`), panel orientation, `120 Hz` modes, and touchscreen `OutputName` bindings in Plasma (`~/.config/kcminputrc`) once booted.
4. **Input, Audio & Fan Tuning** — Verify gamepad/lid/touchscreen evdev names, ALSA UCM2 speaker/headphone routing, and whether `duo-fan`'s Duo Lite acoustic PWM curve suits the Q-7790 fan hardware.

---

## Step-by-Step: Testing DuoLinux Userspace on Retroid Pocket Duo

1. **Start from a Debian 13 (`trixie`) `arm64` rootfs** (either the DuoLinux rootfs image or a fresh `mmdebstrap` rootfs per [`docs/BUILD.md`](BUILD.md)).
2. **Swap in the Q-7790 boot stack (never use Duo Lite's SM6125 kernel/DTB):**
   - Replace `/boot/Image.gz` (or `Image`), `/boot/dtbs/qcom/<q7790-duo>.dtb`, and `/lib/modules/<kernel-release>/` with Retroid's `7.3+` `Q-7790` kernel, DTB, and modules.
   - Update `extlinux.conf` (or your bootloader's kernel/FDT entry) to point at the Q-7790 DTB.
3. **Install Q-7790 vendor firmware & remove SM6125-only overrides:**
   - Copy your Retroid Pocket Duo's extracted firmware (`WCN7750`, Adreno 722, DSP, video) into `/usr/lib/firmware/`.
   - Remove SM6125-only Mesa override if present from a Duo Lite rootfs:
     ```bash
     sudo rm -rf /opt/mesa-a610 /usr/share/vulkan/icd.d/10_freedreno_a610.json
     ```
   - Ensure Debian's standard Mesa Turnip driver is installed (`mesa-vulkan-drivers` / `libgl1-mesa-dri` — or a newer Mesa `25.x`/`26.x` build if Adreno 722 requires newer Turnip patches).
4. **Install the generalized scripts & daemons from `feat/retroid-duo-experimental`:**
   - Install `overlay/usr/local/bin/duo-hw-profile` and `overlay/usr/local/bin/duosteam-run` to `/usr/local/bin/` (`chmod 755`).
   - Install `toolkit/gaming/duo-gamemode` to `/usr/local/bin/` and `toolkit/gaming/duo-gamemode-ctl` to `/usr/local/sbin/`.
   - Cross-compile and install `tools/duo-daemons/` (`duo-bottom-backlight`, `duo-brightness-guard`, `duo-fan`, `duo-lid`, `duo-backkey`) and `duostack/` (`duotube`, `duoretroid`, `duosteam`, etc.).
5. **First boot verification:**
   - Run `duo-hw-profile` and verify `DUO_BOARD=duo`, `DUO_BIG_CPUS=3-7`, `DUO_LITTLE_CPUS=0-2`, `DUO_USE_MESA_A610=0`, and your discovered `DUO_VK_ICD`, `DUO_GPU_DEVFREQ`, and `DUO_TOP_BACKLIGHT` / `DUO_BOTTOM_BACKLIGHT`.
   - If your Q-7790 kernel exposes unexpected backlight names and top/bottom are swapped, you can test overrides immediately without rebuilding:
     ```bash
     DUO_TOP_BACKLIGHT=<top_node> DUO_BOTTOM_BACKLIGHT=<bottom_node> duo-bottom-backlight status
     ```
   - Test dry-run game launch resolution before starting a game:
     ```bash
     duosteam-run --exe /bin/true --dry-run
     ```
     Confirm `bigCpus` is `3-7`, `VK_ICD_FILENAMES` points to system Turnip (not `10_freedreno_a610.json`), and `MESA_VK_DEVICE_SELECT` is not pinned to `5143:6010000`.

---

## Diagnostic Commands to Gather for Follow-Up Fixes / PRs

If you boot this branch on a Retroid Pocket Duo (`Q-7790`) and want to share findings in [GitHub Issue #2](https://github.com/testyfishy/duolinux/issues/2) or submit a PR, the output of these commands gives everything needed to wire up full board support:

```bash
# 1. Board / SoC identity & auto-detected DuoLinux profile
uname -a
tr '\0' '\n' < /proc/device-tree/compatible; echo "---"
tr -d '\0' < /proc/device-tree/model; echo
duo-hw-profile

# 2. Displays, refresh rates, and backlight sysfs nodes
kscreen-doctor -o
ls -la /sys/class/backlight
for b in /sys/class/backlight/*; do
    echo "=== $b ==="; cat "$b/brightness" "$b/max_brightness" "$b/bl_power" 2>/dev/null
done

# 3. GPU / Vulkan Turnip & devfreq
vulkaninfo --summary
ls -la /sys/class/devfreq

# 4. CPU frequencies, thermals & PWM fan
head -n1 /sys/devices/system/cpu/cpufreq/policy*/cpuinfo_max_freq
ls -la /sys/class/hwmon
for h in /sys/class/hwmon/hwmon*; do echo "$h: $(cat "$h/name" 2>/dev/null)"; done
for z in /sys/class/thermal/thermal_zone*; do echo "$z: $(cat "$z/type" 2>/dev/null) = $(cat "$z/temp" 2>/dev/null)"; done

# 5. Input devices (gamepad, touchscreens, hall lid sensor) & audio
cat /proc/bus/input/devices
# Optional interactive check for button/lid events:
# sudo evtest
aplay -l
```
