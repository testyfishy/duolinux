# Controller & Streaming Soak Verification

Baseline soak measurements collected live on the Retroid Pocket Duo Lite (`7.2.11-nf #11`, Debian 13 `trixie` arm64).

## 1. InputPlumber, L2/R2 Pass-Through & `duo-backkey` Soak (Priority 5)

- **Profile drift diagnosed & resolved:**
  - Live `/etc/inputplumber/profiles/gamepad.yaml` on the device had lost `Duo l2` (`LeftTrigger -> LeftTrigger`) and `Duo r2` (`RightTrigger -> RightTrigger`) pass-through entries and still carried a stray `Duo right stick scroll` entry (`1200 pps` wheel) that would hijack the right stick in gamepad mode.
  - Restored `/etc/inputplumber/profiles/gamepad.yaml` from [`out/device-config/etc-inputplumber/profiles/gamepad.yaml`](../../out/device-config/etc-inputplumber/profiles/gamepad.yaml) (keeping `LeftTrigger`/`RightTrigger` pass-through and no wheel mapping on `RightStick`), and synced live `/etc/inputplumber/profiles/mouse-right.yaml` (`Duo select -> KeyF15`, `Duo start -> KeyF14`, `Duo right stick scroll`) back to [`out/device-config/etc-inputplumber/profiles/mouse-right.yaml`](../../out/device-config/etc-inputplumber/profiles/mouse-right.yaml).
  - Note: `/etc/duo/controller.json` currently keeps `"l2": "none"` and `"r2": "none"` for desktop mouse mode, so `duo-controller-apply` should only be run with care (or with explicit trigger preservation) so `gamepad.yaml` keeps its analog trigger pass-through mappings.
- **D-Bus `LoadProfilePath` stress test:**
  - `5x` consecutive `org.shadowblip.Input.CompositeDevice.LoadProfilePath` switches between `/etc/inputplumber/profiles/gamepad.yaml` and `/etc/inputplumber/profiles/mouse-left.yaml`, plus `1x` check of `/etc/inputplumber/profiles/mouse-right.yaml` and restoration to `mouse-left.yaml`: **all switches succeeded (`0` errors, `NRestarts=0`)**.
- **Virtual gamepad capabilities (`evdev` ioctl check):**
  - Physical controller (`/dev/input/event5`, `Retroid Pocket Duo Lite Gamepad`): `EV_ABS = [0, 1, 3, 4]` (`ABS_X`, `ABS_Y`, `ABS_RX`, `ABS_RY`), triggers polled via `0003-needs-poll.patch`.
  - Virtual X360 pad (`/dev/input/event9`, `Microsoft X-Box 360 pad`): `EV_ABS = [0, 1, 2, 3, 4, 5, 16, 17]` (both sticks, both triggers `ABS_Z`/`ABS_RZ`, and D-pad hat axes) + `15` `EV_KEY` codes.
- **15-second idle soak & service footprint (`7.2.11-nf #11`):**
  - `inputplumber.service` (`system`): `active (running)`, `0.240 s` CPU in 15 s (**`1.60%`** of 1 core), `MemoryCurrent = 16,506,880 B` (`~15.7 MiB`), `NRestarts = 0`.
  - `duo-backkey.service` (`user`): `active (running)`, `0.010 s` CPU in 15 s (**`0.07%`** of 1 core), `5.5 MiB` RSS (`13.9 MiB` peak), `NRestarts = 0`; handles KWin `/component/kwin` `invokeShortcut` (`Window to Previous Screen`, `Window to Next Screen`, `Window Close`), bottom screen toggle (`kscreen-doctor` / `duo-bottom-backlight`), and `duo-on-screen keyboard`.
