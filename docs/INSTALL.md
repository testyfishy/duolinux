# Installing DuoLinux `v0.2.0` (Retroid Pocket Duo Lite)

This guide walks through flashing the DuoLinux `v0.2.0` microSD image onto your **Retroid Pocket Duo Lite** (`SM6125`) without touching or wiping your Android installation.

> [!IMPORTANT]
> Booting Linux requires installing the **ROCKNIX SM6115 `openABL`** bootloader once (`abl_signed-SM6115.elf` is included on the microSD image). Android stays intact on internal storage, and you can switch back to Android or restore your backed-up stock ABL at any time.

---

## What you need before starting

- **Retroid Pocket Duo Lite** (`SM6125`) charged above ~50% (Android bootloader unlocked / root script option available in Handheld Settings)
- **microSD card (`32 GB+` recommended, `16 GB` minimum)** — `A2` / `UHS-I U3` recommended
- **PC (Windows, macOS, or Linux)** with a microSD reader and USB-C data cable
- Image files from the [**`v0.2.0` release**](releases/v0.2.0.md) *(split into two `< 2 GiB` parts for GitHub Releases)*:
  - `duolinux-v0.2.0-duol-sd.img.xz.partaa` (`1,800 MiB`)
  - `duolinux-v0.2.0-duol-sd.img.xz.partab` (`1,608.5 MiB`)
  - `SHA256SUMS`

---

## Step 1: Reassemble & verify the download (recommended)

Place `.partaa`, `.partab`, and `SHA256SUMS` in the same directory, then reassemble `duolinux-v0.2.0-duol-sd.img.xz` and verify the checksums:

- **Linux / macOS / WSL:**
  ```sh
  cat duolinux-v0.2.0-duol-sd.img.xz.partaa duolinux-v0.2.0-duol-sd.img.xz.partab > duolinux-v0.2.0-duol-sd.img.xz
  sha256sum -c SHA256SUMS
  ```
- **Windows PowerShell:**
  ```powershell
  cmd /c copy /b duolinux-v0.2.0-duol-sd.img.xz.partaa+duolinux-v0.2.0-duol-sd.img.xz.partab duolinux-v0.2.0-duol-sd.img.xz
  Get-FileHash .\duolinux-v0.2.0-duol-sd.img.xz -Algorithm SHA256
  ```
  Confirm the hash matches `e2e80a8602aa27eb8b2c06adc3e3e6dfd916a5449579a459bfcd22680514ef70` in `SHA256SUMS`.

---

## Step 2: Flash the microSD card

1. Plug the microSD card into your PC. *(Everything on the microSD card will be overwritten.)*
2. Flash the reassembled **`duolinux-v0.2.0-duol-sd.img.xz`** directly to the microSD card using any standard imager:
   - **BalenaEtcher** / **Rufus** (`dd` image mode): select `duolinux-v0.2.0-duol-sd.img.xz` → select your microSD card → Flash.
   - **Raspberry Pi Imager**: choose *Use custom image* → `duolinux-v0.2.0-duol-sd.img.xz` → select your microSD card → choose **No** to OS customization settings → Write.
   - **Linux CLI:**
     ```sh
     xzcat duolinux-v0.2.0-duol-sd.img.xz | sudo dd of=/dev/sdX bs=4M status=progress conv=fsync
     ```
     *(Replace `/dev/sdX` carefully with your microSD device node, never a partition like `/dev/sdX1`.)*
3. Safely eject the microSD card.

The card now has two partitions: `ROCKNIX` (512 MiB FAT32 boot + ABL scripts) and `STORAGE` (Debian 13 `arm64` rootfs).

---

## Step 3: Prerequisite — Back up stock ABL & install `openABL` (one-time)

Stock Retroid firmware does not expose a Linux/SD boot selector menu. This one-time step flashes the signed **ROCKNIX SM6115 `openABL`** bootloader so holding **Volume Down** at power-on lets you pick Android or Linux.

1. Insert the flashed microSD card into your Duo Lite and boot normally into **Android**.
2. Open Android **Settings → Handheld Settings → Advanced → Run script as root**.
3. Browse to **`abl/`** on the `ROCKNIX` partition of the microSD card.
   - *Tip:* If Android's file picker will not execute scripts directly off the SD card, copy the entire `abl/` folder from `ROCKNIX` to internal storage (`/sdcard/Download/abl/`) using the Android Files app and run from there.
4. Run **`backup_abl.sh`** first. This dumps your device's stock `abl_a.img` and `abl_b.img` next to the script.
5. **CRITICAL SAFETY STEP:** Copy **`abl_a.img`** and **`abl_b.img`** off the handheld to your PC or cloud backup **before** flashing! If you ever want to uninstall `openABL`, running `restore_backup_abl.sh` with those two files restores the stock bootloader.
6. Run **`flash_abl.sh`** (as root). It backs up `abl_a`/`abl_b` again if missing and writes `abl_signed-SM6115.elf`.

---

## Step 4: Boot DuoLinux

1. Power off the Duo Lite completely.
2. Hold **Volume Down** while pressing **Power** until the `openABL` menu appears.
3. Set:
   - **Boot mode** → `Linux`
   - **Boot source** → `SD Card`
4. Select **Start**.

> [!NOTE]
> **First boot of the `v0.2.0` microSD image takes slightly longer (~60–90 seconds):** `duo-firstboot` automatically grows `STORAGE` to fill your microSD card, `systemd` creates a unique `/etc/machine-id`, and `duo-sshfix` generates fresh SSH host keys. Subsequent normal boots on Lean `K1` kernel **`7.2.11-nf-va48-a73-p3`** complete in **`2.625 s`** (`systemd-analyze` on eMMC). An opt-in hardened boot entry (`duolinux-hardened.conf`, Spectre v2/v4 mitigations enabled) is also included on `ROCKNIX/loader/entries/`.

---

## Step 5: First-boot setup checklist

1. **Log in:** Desktop (`KDE Plasma 6.3 Wayland`) auto-starts, or log in as user **`duo`** with default password **`duo`** (`sudo` is enabled; local `root` console password is also **`duo`**).
2. **Change your password immediately:** Open **Konsole** (bottom bar Launcher) or connect over SSH and run:
   ```sh
   passwd
   ```
   Also run `sudo passwd root` to change the local root password.
3. **Connect to Wi-Fi:** Use the network tray icon on the bottom screen (`DP-1`) or run `nmtui` in Konsole. `wlan0` supports 2.4 GHz and 5 GHz 80 MHz VHT. Once online, `duo-clock` syncs the system clock automatically (`chrony` + persisted timestamp across reboots since the PMIC RTC resets on power loss).
4. **Connect via USB-C SSH (handy from your PC):**
   - Plug a USB-C data cable between your PC and the Duo Lite. The USB `CDC-NCM` gadget creates a direct link (`10.55.0.1` on the Duo Lite, `10.55.0.2` on your PC):
     ```sh
     ssh duo@10.55.0.1
     ```
     *(Default password: `duo`.)*
   - Once you copy your own SSH public key (`ssh-copy-id duo@10.55.0.1`), you can optionally harden `/etc/ssh/sshd_config.d/duo.conf` by changing `PasswordAuthentication yes` back to `no`.
5. **Tune your handheld with DuoLite Control:**
   - Open **DuoLite Control** (`duolite-control`) to configure fan curves (`quiet` / `balanced` / `performance`), 80% hardware battery charge-limit passthrough, stick-mouse mode, triggers (`L2`/`R2`), and bottom bar widgets.
6. **Pair DuoFin (Dual-Screen Jellyfin Client):**
   - Open **DuoFin** from the **Multimedia / AudioVideo** app menu.
   - Enter your Jellyfin server URL on the bottom screen (`DP-1`) and tap **Check Server**, then **Start Quick Connect** (6-digit pairing code — no typing needed) or sign in with your Jellyfin account.
7. **Optional add-ons:**
   - **Tailscale VPN:** Run `sudo duo-tailscale login` (or put an auth key in `/etc/duo/tailscale.authkey` before first boot).
   - **Optional local Whisper STT (`duo-dictate`):** Excluded from the `v0.2.0` image to keep download size compact; you can point `DUO_STT_URL` to a LAN/Tailscale Whisper server or build local `whisper.cpp` models via `toolkit/cross/build-whispercpp.sh`.
   - **Advanced — Move Linux to internal eMMC (`~6.4–6.7×` faster sequential reads vs fast UHS-I SD at `280–294` vs `43.9 MB/s`, up to `17×` vs slower `18.3 MiB/s` cards):** See [EMMC.md](EMMC.md) once your microSD install is proven. *(Warning: shrinking internal `userdata` resets Android user data to factory defaults.)*

---

## Troubleshooting

| Symptom | Fix |
|---|---|
| **Want to boot back into Android** | Power off → hold **Volume Down** at power-on → set **Boot mode = Android** → **Start**. |
| **First SSH attempt refuses or times out** | Wait ~20–30 s on first boot for `ssh-keygen -A` (`duo-sshfix`), then retry `ssh duo@10.55.0.1`. Check USB network interface IP (`10.55.0.2` on host). |
| **Bottom screen (`DP-1`) looks scaled weirdly** | Ensure `drm.edid_firmware=DP-1:edid/bottom-screen.bin` is on the kernel command line in `ROCKNIX/loader/entries/duolinux.conf` (included by default in `v0.2.0`), or trigger **Re-detect Bottom Screen (DP-1)** in **DuoLite Control**. |
| **Need to restore stock Retroid bootloader** | In Android root script menu, run `restore_backup_abl.sh` inside the folder holding your `abl_a.img` and `abl_b.img` backups. |
