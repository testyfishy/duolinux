# Install over Wi-Fi, USB, or a card reader

The image is already built:

```
out\duolinux-duol.img
```

You need a **microSD card of 16 GB or more** in the Duo Lite. The image is 7.5 GiB; an “8 GB”
card is not big enough. A USB-C pendrive can carry the image, but the ABL boot path is simplest
with a microSD.

There are two manual moments I cannot do for you: enabling Android’s wireless-debugging pairing,
and tapping Retroid’s “Run script as root” entry. Everything else is scripted.

## Option A — Wi-Fi (preferred)

### On the Duo Lite

1. Connect the Duo to the same Wi-Fi network as this PC.
2. Open **Settings → About tablet**.
3. Tap **Build number** seven times. Enter your PIN if asked.
4. Open **Settings → System → Developer options**.
5. Turn on **Wireless debugging**.
6. Tap **Pair device with pairing code**.
7. Leave that dialog open. It shows an **IP address and port** and a **6-digit code**.

### On the PC

Open **PowerShell** in the project folder:

```powershell
cd "C:\path\to\duolinux"
```

Start the guided pairing:

```powershell
.\duo.ps1 wireless
```

It asks for two things:

```text
pairing endpoint (IP:PORT): <host-ip>:<port>
6-digit pairing code: 123456
```

Use exactly what the pairing dialog shows. Then it asks for the **connect** endpoint:

```text
connect endpoint (IP:PORT): <host-ip>:<port>
```

That is the IP:PORT on the main **Wireless debugging** screen, not the pairing dialog. The two ports
are usually different. If `adb connect` says `connected`, the serial is saved in
`out\device.json`.

Check it:

```powershell
.\duo.ps1 probe
```

You should see `RPDuo` in `out\probe\report.txt`.

### Push and install

Make sure the microSD card is inserted in the Duo. Keep the screen awake; Android may drop Wi-Fi
debugging when it sleeps.

```powershell
.\duo.ps1 install --via-adb --with-abl
```

This does three things:

1. Compresses `out\duolinux-duol.img` to a `.gz` (first run only).
2. Pushes the image, the SD writer, the ABL flasher, and `abl_signed-SM6115.elf` to
   `/sdcard/Download/duolinux/`.
3. Prints the two remaining taps.

The push is the slow part: roughly 1.5 GB over Wi-Fi. A 5 GHz network is much faster than 2.4 GHz.

### The two taps on the Duo

1. **Settings → Handheld Settings → Advanced → Run script as root**
2. Choose `Download/duolinux/install_sd.sh`
3. Wait for `Done.` It writes the microSD; Android is not touched.
4. Run the same menu again and choose `Download/duolinux/flash_abl.sh`.
   This backs up `abl_a`/`abl_b` to the same folder **before** flashing the SM6115 ABL.
5. Copy `abl_a.img` and `abl_b.img` off the device (USB, cloud, or `adb pull`).

Then power off. Hold **Volume Down** while powering on. In the ABL menu:

- **Boot mode → Linux**
- **Boot source → SD Card**
- **Start**

First boot may sit on a black screen for a while. If it does not come up, put the card in the PC and
read `duo-boot.log` from the FAT `ROCKNIX` partition. That log is written by our initramfs before it
tries to switch to Debian.

## Option B — USB cable (needed for the non-destructive test)

Wireless ADB cannot run `fastboot`. If you want to test the image without touching the ABL, use a
USB-C **data** cable.

1. On the Duo: **Settings → System → Developer options → USB debugging: On**.
2. Connect USB. Accept the **Allow USB debugging** prompt.
3. On the PC:

```powershell
cd "C:\path\to\duolinux"
.\duo.ps1 probe
.\duo.ps1 boot
```

`duo boot` reboots to the bootloader and runs `fastboot boot out\boot-duolinux-duol.img`. It writes
nothing. If Debian/Sway appears, the image is good; continue with the Wi-Fi or USB install.

If `fastboot boot` is refused, use the ABL/SD path (Option A or C).

## Option C — Card reader / pendrive

If you have a microSD card reader:

```powershell
.\duo.ps1 install --disk <n> --yes
```

Run PowerShell **as Administrator**. `duo install` lists removable disks, refuses the system disk,
refuses a card smaller than the image, and checks capacity.

Then flash the ABL over USB or Wi-Fi:

```powershell
.\duo.ps1 install --via-adb --with-abl
```

If you only have a USB-C pendrive, the ROCKNIX ABL can boot from USB storage: write the image with
Rufus/balenaEtcher to the pendrive, insert it through a USB-C OTG adapter, and set **Boot source →
USB** in the ABL menu. This is less tested than microSD; a cheap USB card reader is the safer route.

## If wireless ADB will not connect

- Phone and PC must be on the same subnet; guest Wi-Fi often blocks client-to-client traffic.
- Toggle Wireless debugging off/on and re-pair; the pairing port changes each time.
- Run `.\duo.ps1 adb devices` to see what adb sees.
- Run `.\duo.ps1 adb kill-server` then `.\duo.ps1 adb start-server`.
- If the connect port is not shown, use `.\duo.ps1 adb connect <IP>:5555` only after enabling
  `adb tcpip 5555` over USB; the normal Wireless debugging flow uses a random port.
- Keep the Duo awake during the 1.5 GB push.

## What I still cannot do remotely

- Tap Android’s pairing dialog or accept the RSA prompt.
- Run Retroid’s root script runner.
- Press the ABL menu buttons.

Those are the only physical actions left.

## Band selection (5 GHz vs 2.4 GHz)

The router publishes one SSID on both bands. NetworkManager does configure
wpa_supplicant's background scan - verified at runtime:

    wpa_cli -i wlan0 get_network 0 bgscan  ->  simple:30:-65:300

A forced roam to the 2.4 GHz BSSID sticks, and the client is not pushed back to
5 GHz, so the router is not band-steering. What actually happens is that
wpa_supplicant's roaming decision is throughput-based: at -74 dBm the 5 GHz link
(80 MHz VHT) still scores a higher estimated rate than the 2.4 GHz link (HT), so
it keeps the weak 5 GHz BSSID.

That is a policy choice, not a driver bug. The consequence here was severe:
7.2 Mbit/s at -84 dBm versus 72 Mbit/s at -38 dBm on 2.4 GHz, which turned a
1080p60 stream from clean into hundreds of unrecoverable frames.

Current setting: the connection is pinned with `802-11-wireless.band bg`. It
loses 5 GHz throughput when the device is close to the router, but gives a
stable link for streaming. Alternatives considered:

- `iwd` as the NetworkManager backend, which has an explicit
  `BandModifier5GHz` and roams on estimated data rate. Not tried; it is thinner
  on ath10k_snoc and would need a rollback plan.
- Leaving it unpinned and relying on wpa_supplicant: does not move, as measured.
- A dispatcher script calling `wpa_cli roam` when signal drops: works (proven
  by the forced roam above) but is a workaround, not configuration.

## iwd was tried and rejected

iwd ranks access points by estimated data rate and has an explicit 5 GHz band
modifier, so it was trialled as the NetworkManager backend
([device] wifi.backend=iwd) with an automatic rollback if connectivity failed.

It failed. After the switch the driver could not install keys:

    ath10k_snoc c800000.wifi: failed to install key for vdev 0 peer ...: -110
    wlan0: failed to remove key ... from hardware (-110)

-110 is a timeout; the firmware does not accept iwd's key handling. The rollback
removed the backend, re-enabled wpa_supplicant, restarted NetworkManager and
re-pinned the band. Wi-Fi came back on 2.4 GHz at -41 dBm.

## Switching bands on request

The default is 2.4 GHz for range and stability. 5 GHz is available deliberately:

    duo-wifi-band 2g        # default: 2.4 only (stable over distance)
    duo-wifi-band 5g        # 5 GHz only, when close to the router
    duo-wifi-band auto      # remove the pin and let wpa_supplicant decide
    duo-wifi-band status    # what is in force, plus freq/signal/bitrate

It is a thin wrapper over `nmcli connection modify ... 802-11-wireless.band`,
not a daemon. Pinning is the only configuration-level control on this stack:
there is no signal threshold or per-BSSID blacklist exposed by NetworkManager
1.52, and wpa_supplicant's own preference is what keeps choosing the weak 5 GHz
link.

## Wi-Fi 5 GHz Multi-Run Benchmark (2026-11-27)

See also the dedicated report in [benchmarks/WIFI-5GHZ.md](benchmarks/WIFI-5GHZ.md).

Switching the active NetworkManager connection from pinned `band=bg` to auto (`802-11-wireless.band ""`) with `wireless-regdb 2026.09.03-1~deb13u1` installed (`ath10k_snoc` WCN3990 self-managed `country 99`, `5140-5360` & `5715-5860` MHz at `30 dBm` 80 MHz) automatically selects 5 GHz and eliminates the 2.4 GHz jitter/throughput bottleneck, even at moderate wall-attenuated signal (`-78 dBm` vs `-54 dBm`).

| Metric (over `wlan0`) | 2.4 GHz (`band=bg`, ch 6 / `2437 MHz`) | 5 GHz (`band=""` auto, ch 149 / `5745 MHz`) | Delta |
|---|---|---|---|
| Signal & PHY link | `-54 dBm`, `72.2 MBit/s` MCS 7 (20 MHz) | `-75` to `-78 dBm`, `195–390 MBit/s` VHT-MCS 4–8 (80 MHz) | `2.7–5.4×` PHY |
| Local gateway RTT (20× TCP connect) | `20/20` OK, min `2.23 ms`, med **`5.88 ms`**, p95/max **`34.65 ms`** | `20/20` OK, min `2.96 ms`, med **`3.96 ms`**, p95/max **`6.28 ms`** | **`5.5×` lower p95 tail** |
| Download (`speed.cloudflare.com`) | `3× 10 MB`: `14.00`, `17.66`, `14.90 Mbps` (med **`14.90 Mbps`**) | `5× 25 MB`: `90.02`, `86.10`, `81.73`, `30.22`, `78.34 Mbps` (med **`81.73 Mbps`**) | **`5.49×` median DL** |
| Upload (`speed.cloudflare.com`) | `3× 5 MB`: `8.88`, `7.67`, `5.49 Mbps` (med **`7.67 Mbps`**) | `5× 10 MB`: `8.41`, `9.80`, `8.48`, `18.87`, `30.81 Mbps` (med **`9.80 Mbps`**, peak **`30.81 Mbps`**) | **`1.28×` median / `3.5×` peak UL** |
| Station TX fail rate | `16 / 17,050` pkts (`0.09%`), `0` retries | `53 / 53,423` pkts (`0.10%`), `0` retries | Parity |
| `tailscaled` & `dmesg` | Active | Active, zero `ath10k` errors/disconnects | Clean |

> [!NOTE]
> Early boot still logs `faux_driver regulatory: Direct firmware load for regulatory.db failed with error -2` at `t=1.34s` before initramfs mounts `/lib/firmware`; on WCN3990 (`ath10k` self-managed `country 99`), 5 GHz UNII-1/3 80 MHz operation works normally regardless. Keep `duo-wifi-band 2g` as a manual fallback only at extreme range (`<-84 dBm`).
