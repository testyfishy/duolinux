# DuoLinux Hardware & Plasma 6 Polish (`0091` + System Fixes)

Every track in this milestone paired **before** and **after** live measurements on **Retroid Pocket Duo Lite** (`SM6125`, Debian 13, `7.2.11-nf #7`) with stock Android eMMC (`vendor_boot_a` / `dtbo_a`) reverse-engineering checks. Only changes verified cleanly against extracted `.dts` hardware definitions and Linux `7.2.11` drivers were applied.

## 1. Track A — Systemd, Audio Scheduling, Power Profiles & KDE Plasma 6

| Component / Metric | Before (Live Baseline) | Change Applied | After (Post-Reboot Live) | Delta / Notes |
|---|---|---|---|---|
| `duo-preload.service` | Job deleted on boot (`graphical.target` ordering cycle from `After=graphical.target` + `WantedBy=multi-user.target`) | Fixed [duo-preload.service](../../out/device-config/etc-systemd/duo-preload.service) (`After=sddm.service`, `WantedBy=graphical.target`) | Active cleanly on boot (`status=0/SUCCESS`, `Mem peak: 286.9M`, `CPU: 567ms`, `0` ordering cycles) | `0` failed systemd units |
| `rtkit-daemon` / PipeWire | Missing (`RTKit ServiceUnknown` warnings) | Installed `rtkit` (`0.13-5.1+b1`), enabled service | `rtkit-daemon` active with `RR 99` RT thread; `pipewire` / `wireplumber` / `pipewire-pulse` at `nice -11` | Eliminates RTKit warnings |
| Power profiles | `power-profiles-daemon` missing / inactive | Installed `power-profiles-daemon` (`0.30-1.1`), enabled service | Active (`* balanced`, `power-saver` via `placeholder` driver) | Exposes Plasma power slider |
| Notifications | `notify-send` missing; unverified bus owner | Installed `libnotify-bin` (`0.8.6-1`); verified `org.freedesktop.Notifications` host | Owned by `plasmashell` (`:1.25`), `notify-send` exits `0` | Working desktop notifications |
| `krunner` D-Bus `Introspect` | **`1,798.9 ms`** (cold activation) | Added [10-duo-a73.conf](../../out/device-config/etc-systemd-user/plasma-krunner.service.d/10-duo-a73.conf) (`AllowedCPUs=4-7`, `CPUWeight=200`) + `plasma-workspace.target.wants` pre-warm | **`42.4 ms`** post-reboot median (`[42.4, 47.3, 39.2]`; `56.0 ms` immediate post-apply) | **`42.4×` faster** (`-97.6%`) |
| `konsole --nofork -e /bin/true` | **`1,471.0 ms`** | Fixed `duo-preload.service` Qt6/Plasma page-cache warm | **`1,178.7 ms`** post-reboot median (`[1482.8, 1178.7, 1144.2]`; `1,166.7 ms` post-apply) | **`-19.9%`** |
| `kdialog --version` | **`314.5 ms`** | Same (`duo-preload` + session settle) | **`276.4 ms`** post-reboot median (`[276.4, 258.9, 287.4]`; `278.7 ms` post-apply) | **`-12.1%`** |

Note on `kded6` `baloosearchmodule`: `[Module-baloosearchmodule] autoload=false` was written to user `kded6rc` and unloaded live, though `krunner` / Plasma session activation still loads `baloosearchmodule` across reboots.

## 2. Track B — Kernel Device-Tree Fixes (`0091`)

Patch [`0091`](../../kernel/patches/7.2.11/0091-arm64-dts-qcom-sm6125-duo-lite-set-VA-DMIC-rate-and-.patch) applies two verified SM6125 Duo Lite DT updates backed by stock Android DT extraction:

| Subsystem | Before (`7.2.11-nf #7`) | Android RE Evidence & Mainline Change (`0091`) | After (Post-Reboot Live) |
|---|---|---|---|
| **`hw_random` (`rng@1b53000`)** | `rng_available = none`, `rng_current = none`; `dmesg`: `qcom_rng 1b53000.rng: TRNG support not detected` | Android `qrng@1b53000` sets `qcom,msm-rng` + `qcom,no-qrng-config`. Mainline `qcom-rng.c` `qcom,trng` only reads `PRNG_STATUS`/`PRNG_DATA_OUT` without writing `PRNG_CONFIG`; overrode `&rng { compatible = "qcom,trng"; };` | `rng_available = qcom_hwrng none`, `rng_current = qcom_hwrng`; `dd if=/dev/hwrng of=/dev/null bs=4096 count=256`: **`1,048,576 B` in `0.2158 s` (`4.9 MB/s`)**; Python `65,536 B` read in `0.0134 s` (`4.904 MB/s`, `65,292` non-zero bytes) |
| **`va_macro` (`a4a0000.codec`)** | `dmesg`: `va_macro a4a0000.codec: qcom,dmic-sample-rate dt entry missing` | Android TX macro uses `<0x249f00>` (`2400000 Hz`). `lpass-va-macro.c` (`VA_MACRO_MCLK_FREQ = 9600000`) selects valid `VA_MACRO_CLK_DIV_4`. Added `qcom,dmic-sample-rate = <2400000>;` | **`0`** `qcom,dmic-sample-rate` missing lines in `dmesg`; `pw-record` DMIC2 capture verified (`62,464` frames, `rms = 622.3`, `peak = 1655`) |
| **`aw86927` Haptics (`0-005a`)** | Listed in Milestone 7 for verification | Absent from Android AP DTBO; mainline `duo-lite.dts` `haptics@5a` already configures `0x5a` (`tlmm 36` IRQ, `tlmm 41` reset) | Bound cleanly as `input5` / `/dev/input/event6` (`aw86927-haptics`) with non-zero `EV_FF` bitmask |

## 3. Post-Reboot Regression Checks

- **Systemd & Networking:** `0` failed units; `wlan0` online.
- **Displays (`kscreen-doctor -o`):** `DSI-1` `1080x1920@60` (`1200x675`, `Scale: 1.6`) + `DP-1` `1280x960@60` (`0,675 800x600`, `Scale: 1.6`).
- **Audio Sink (`wpctl status`):** Single active speaker sink (`Built-in Audio Speaker Playback`, `vol: 1.00`).
- **Memory Bandwidth (`64 MiB` `ctypes.memmove`):** **`4,933.9 MB/s`** median (`[4933.9, 4932.6, 4970.3, 4971.3, 4906.1]`).

## 4. Android eMMC Reverse-Engineering Findings (Intentionally Deferred)

Inspecting stock `vendor_boot_a` (Trinket SoC DTB) and `dtbo_a` (board overlay containing `wl818s`, `hx83112a`, `aw883xx`, `hall@0`) explained why the remaining Milestone 7/8 items cannot be dropped straight into mainline without further upstream driver work or hardware characterization:

1. **`bwmon_ddr@01b8e200` (`0x1b8e200`/`0x1b8e100`, `GIC_SPI 421`, `ddr-freq-table` `200..1804 MHz`):** Android uses `qcom,bwmon4` with separate `base`/`global_base` spaces wired to downstream `qcom,dcvs`/`memlat`, rather than SM6115's unified `qcom,sdm845-bwmon` at `0x1b8e300`. Keeping [`0087`](../../kernel/patches/7.2.11/0087-interconnect-qcom-sm6125-add-active-bus-clock-floor.patch)'s `1804.8 MHz` active BIMC floor preserves full `4.9 GB/s` DRAM throughput without risking mis-offset BWMON IRQs.
2. **SDHC Interconnects (`sdhc_1`/`sdhc_2`):** Android tuples reference downstream `msm-bus` master/slave IDs (`0x1c`, `0x1d`, `0x218`, `0x219`), which do not exist in mainline [`drivers/interconnect/qcom/sm6125.c`](../../kernel/patches/7.2.11/0084-interconnect-qcom-add-SM6125-provider-and-videocc-DT-nodes.patch) (`qcom,sm6125.h`).
3. **`tsens0` `uplow` IRQ & `mpm@45f01b8`:** Android `tsens@4410000` routes `tsens-upper-lower` via `<&mpm 2 IRQ_TYPE_LEVEL_HIGH>`, whereas mainline Duo Lite DT currently populates only 3 MPM pin mappings (`<12 422>`, `<86 183>`, `<90 260>`). Without a verified SM6125 GIC hwirq entry for MPM pin `2`, TSENS stays on safe thermal-zone polling.
4. **SoundWire (`a450000` / `a470000`) Port Counts:** Hardware `SWRM_COMP_PARAMS` reports `(din=1, dout=6)` on `swr_rx` and `(din=6, dout=1)` on `swr_tx`, versus DT `(0, 5)` and `(3, 0)`. In `drivers/soundwire/qcom.c`, increasing `swr_tx` `qcom,dout-ports` from `0` to `1` shifts `qcom_swrm_register_dais()` capture DAI indices and would break `wcd937x_tx` / UCM routing, so the mismatch warnings are left untouched.
5. **IMU (`iio`), USB-PD, & `ath10k_hwmon`:** The Android AP DTBO defines no I2C/SPI IMU (Android handles the IMU through the ADSP/SSC SLPI FastRPC path) and no dedicated TCPCI controller (`pmi632` + parallel `smb1355@c` uses Qualcomm HVDCP on Android; mainline `tcpm` currently negotiates `5 V` / `3.0 A` on `typec@1500`). `ath10k_hwmon` firmware continues to log `failed to synchronize thermal read` during WCN3990 QMI polling.

## 5. Live Peripheral & `aw86927` Haptics Verification (Priority 7)

Live sysfs, ALSA, `dmesg`, and `EV_FF` functional checks on `7.2.11-nf #11` / `#12` confirmed:

- **`0094` `ath10k_hwmon` WCN3990 Timeout Fix (`7.2.11-nf #12`):**
  - **Root cause:** WCN3990 SNOC firmware (`WLAN.HL.3.0.2-00960-QCAHLSWMTPLZ-1`) populates `gen_pdev_get_temperature` ops so `ath10k_thermal_register()` registers `ath10k_hwmon` (`hwmon*/temp1_input`), yet firmware never sends `WMI_TLV_PDEV_TEMPERATURE_EVENTID`.
  - **Patch ([`0094-...patch`](../../kernel/patches/7.2.11/0094-wifi-ath10k-skip-hwmon-registration-on-WCN3990.patch)):** Skip `devm_hwmon_device_register_with_groups()` in `ath10k_thermal_register()` when `QCA_REV_WCN3990(ar)` (mirroring upstream commit `53884577fbcef` quiet-mode quirk right above it), while preserving `/sys/class/ieee80211/phy0/device/cooling_device`.

| Metric | Before (`7.2.11-nf #11`) | After (`7.2.11-nf #12` + `0094`) | Delta |
|---|---|---|---|
| Read all `/sys/class/hwmon/hwmon*/temp*_input` | **`5,235.82 ms`** (`hwmon14` stalled `5,214.38 ms` with `TimeoutError(110)`) | **`25.62 ms`** total (`11` sensors, `0.33–5.33 ms` each) | **`204×` faster**, **`0` timeouts** |
| `dmesg`: `failed to synchronize thermal read` | `+1` per `temp1_input` read | **`0`** (`ath10k_hwmon` omitted) | **Eliminated** |
| `ath10k_thermal` cooling device & `wlan0` | Present; `5 GHz` connected | `/sys/class/ieee80211/phy0/device/cooling_device` intact; `5745 MHz` (`433.3 Mbit/s`) | Zero regression |

- **Verified Hardware & Firmware Boundaries (Milestone 7 audit):**
  - **`tsens0` `uplow` MPM pin 2 (`4411000.thermal-sensor`):** `NOT_DETERMINABLE` — Android DT uses downstream `qcom,mpm-trinket` without exposing the MPM-pin-to-GIC-hwirq table (`sm6125.dtsi` maps only `<12 422>, <86 183>, <90 260>`). TSENS runs cleanly on kernel thermal-zone polling (`0.33–0.45 ms` reads).
  - **SoundWire (`a450000` / `a470000`) DAI counts:** DT `qcom,din-ports`/`qcom,dout-ports` overrides (`(0,5)` / `(3,0)`) are intentional in `drivers/soundwire/qcom.c`; changing `swr_tx` `dout-ports` `0 -> 1` shifts DAI indices and breaks `&swr_tx 0` capture routing.
  - **USB-PD >5V:** Android `vendor_boot_a` uses `qcom,pmi632-smb5` + `qcom,smb1355` HVDCP with zero Type-C PD PDO tables (`pd-disable;` + `pmi632_vbus` `5 V` / `3 A` is hardware-appropriate).
  - **IMU / IIO:** Zero AP I2C/SPI IMU nodes exist in stock Android `vendor_boot_a`/`dtbo_a`; motion sensing goes exclusively through ADSP FastRPC (`fastrpcglink-apps-dsp`), while AP `iio:device0`/`1` expose `pmic@0`/`pmic@2` ADC channels cleanly.
- **`aw86927-haptics` (`/dev/input/event6`):** Verified 48-byte UAPI `EVIOCSFF` (`FF_RUMBLE`, `length=80 ms`, `id=0`), `EV_FF` trigger/stop, and `EVIOCRMFF` teardown cleanly with **`0` new haptics `dmesg` errors**.
- **`duo-clock-restore.service` & PMIC RTC:** `duo-clock-restore.service` `active (exited)` (`status=0/SUCCESS`); `/sys/class/rtc/rtc0` bound to `rtc-pm8xxx` (`1c40000.spmi:pmic@0:rtc@6000`).
- **Thermal zones (`tsens` + PMIC):** All 11 thermal zones (`cpuss-0..2`, `cpu-1-0..3`, `gpu-thermal`, `pmi632-thermal`, `battery`, `pm6125-thermal`) actively report valid temperatures (`37.0–52.5 °C` at idle).
- **Power supply & Type-C (`tcpm`):** `tcpm-source-psy-1c40000.spmi:pmic@2:typec@1500` active at `5000000 uV` (`5 V`) / `3000000 uA` (`3 A`, `usb_type=[C] PD ...`).
- **SoundWire & WCD937x Audio/Jack:** `wcd937x_codec` bound to both SoundWire slaves (`sdw:2:0:0217:010a:00:4`, `sdw:3:0:0217:010a:00:3`), ALSA exposes `HPHL`, `EAR_PA`, `ADC1-3`, `DMIC0-5`, `DEC0-7`, `pw-record` captures `133,120` frames (`rms = 454.9`), and `RetroidPocketDuoLite Headset Jack` (`/dev/input/event11`) is registered (manual physical TRRS plug/unplug check left to the user).

## 6. KDE Plasma 6 Session Verification & Polish (Priority 8)

Live verification in user `duo`'s Wayland session (`DSI-1` `0,0 1200x675 @ 1.6`, `DP-1` `0,675 800x600 @ 1.6`) plus post-reboot cold-boot checks on `7.2.11-nf #12`:

- **Permanent `baloosearchmodule` disable (verified across cold reboot):** `[Plugins] baloosearchEnabled=false` in `~/.config/krunnerrc` and `[Module-baloosearchmodule] autoload=false` in `~/.config/kded6rc` keep `baloosearchmodule` absent (`0` matches in `qdbus6 org.kde.kded6 /kded loadedModules`) after cold reboot, with `krunner` `Introspect` settling at **`67.48 ms`** median (`[67.48, 63.67, 74.9] ms`).
- **`plasma-krunner.service` drop-in fix:** Fixed [`10-duo-a73.conf`](../../out/device-config/etc-systemd-user/plasma-krunner.service.d/10-duo-a73.conf) file mode (`0755 -> 0644`) and added `TimeoutStartSec=15s` over upstream `5s`, eliminating the cold-boot timeout (`plasma-krunner.service` `active (running)` post-reboot, **`0` failed system and `0` failed user systemd units**).
- **`duo-osk` toggle latency A/B (`logical_height()` moved inside `start_hidden()`):**
  - **Root cause:** [`duo-osk`](../../out/remote/duo-osk) called `kscreen-doctor -j | python3` on every `show`/`hide`/`toggle` invocation even when `wvkbd-mobintl` was already running and only needed `SIGUSR2`/`SIGUSR1`.
  - **A/B (`5×` alternating `show` / `hide`):**
    - **`show`:** **`603.91 ms` -> `337.29 ms`** median (`-44.1%`; `[631.49, 651.25, 603.91, 599.55, 581.55]` -> `[430.02, 337.29, 295.94, 345.98, 261.11]`).
    - **`hide`:** **`407.00 ms` -> `123.06 ms`** median (**`-69.8%` / `3.3×` faster**; `[635.35, 403.03, 407.00, 350.86, 462.03]` -> `[160.95, 116.15, 124.29, 100.59, 123.06]`).
    - `duo-osk restart` keeps dynamic `logical_height()` sizing (`wvkbd-mobintl --output DP-1 -H 420 -L 420 -R 0 --hidden`), `$XDG_RUNTIME_DIR/duo-osk.on` toggles cleanly, and `0` new KWin errors occur.
- **Headless screenshot check (`3×` `spectacle` vs direct `KWin.ScreenShot2`):**
  - `org.kde.KWin.ScreenShot2.CaptureWorkspace` (`Gio.DBus` + `UnixFDList` pipe probe) returned `org.kde.KWin.ScreenShot2.Error.NoAuthorized: The process is not authorized to take a screenshot` because KWin 6 enforces `X-KDE-DBUS-Restricted-Interfaces` (authorized solely for desktop callers such as `org.kde.spectacle.desktop`).
  - `spectacle -b -n -o <tmp.png>` (`3×`) ran cleanly after warm/tuned Plasma startup in **`1,655.0 ms` median** (`[1620.7, 1655.0, 1879.1] ms`, `cpu_med = 2,304.1 ms`, valid `648,085 B` PNG), `-43.4%` faster than the pre-polish `2,925.9 ms` baseline with `0` new KWin journal errors.
- **D-Bus, audio & display health:** `xdg-desktop-portal.service` and `plasma-plasmashell.service` active; `org.kde.kglobalaccel` `Introspect` `61.3–68.7 ms`; PipeWire speaker + DMIC2 audio active (`wpctl status`); and zero regressions vs pre-milestone `7.2.11-nf` `dmesg --level=err`.
