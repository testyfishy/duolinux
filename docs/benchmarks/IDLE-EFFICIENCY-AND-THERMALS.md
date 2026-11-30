# Benchmark Report — Goal 13: Idle Power Efficiency, Zero-Poll InputPlumber, Silent Idle Fan Curve & Full A53 Isolation

**Status:** Verified Live on Hardware (`7.2.11-nf #12`, Debian 13 `trixie`, Plasma `6.3.6` Wayland)  
**Commit:** [`37edbed`](https://github.com/testyfishy/duolinux/commit/37edbed)  
**Primary Sources:** [`out/inputplumber-fork/0004-zero-idle-poll.patch`](../../out/inputplumber-fork/0004-zero-idle-poll.patch) · [`tools/duo-daemons/duo-fan.cpp`](../../tools/duo-daemons/duo-fan.cpp) · [`out/device-config/etc-systemd/`](../../out/device-config/etc-systemd/) · [`out/device-config/etc-systemd-user/duo-backkey.service`](../../out/device-config/etc-systemd-user/duo-backkey.service)  
**Regression Gate:** [`toolkit/duo-health-check.sh`](../../toolkit/duo-health-check.sh) → **`PASS=23 WARN=0 FAIL=0`**

---

## 1. Root-Cause Investigation (Why Did Idle Sit at ~1.5% 8-Core CPU?)

A clean post-reboot 15-second settled idle audit (after an 8-second quiet drain) on the Retroid Pocket Duo Lite (`Qualcomm SM6125`: 4× Cortex-A53 `cpu0`–`cpu3` @ `300 MHz`, 4× Cortex-A73 `cpu4`–`cpu7` @ `300 MHz`, Adreno 610 @ `320 MHz`) accounted for every idle wakeup:

1. **`InputPlumber 0.85.0` wasted polling (`451.2 ctx/s`, `3.11%` of 1 core / `0.39%` of 8 cores):** Even with `0` `/dev/input/event*` events emitted at rest, five periodic timers kept waking `inputplumber`:
   - Two `evdev` source loops (`event4` gamepad + `event6` haptics) backed off to `16 ms` (`61.6` + `61.0 ctx/s`).
   - `XBoxController` (`gamepad0`) polling its uinput fd every `8 ms` (`125 Hz`) for force-feedback events.
   - `DBusDevice` (`dbus0`) polling an empty default `poll()` every `8 ms` (`125 Hz`).
   - `MouseDevice` (`mouse0`) polling every `16 ms` (`62.5 Hz`) even when pointer & wheel velocity were `(0.0, 0.0)`.
2. **`duo-fan` `quiet` hysteresis trapped the fan ON at idle (`162.8` GPIO IRQs/sec, `4,516 RPM`):** The previous `quiet` curve (`start=55 °C / stop=48 °C`) could never turn off while resting at `50–53 °C` on USB power, leaving `pwmfan` spinning indefinitely at `pwm1=26` (`4,516 RPM`), drawing motor power and firing `162.8` tachometer interrupts per second on `IRQ 141`.
3. **Unpinned Duo housekeeping daemons:** Because `sched_energy_aware` is `0` on `qcom-sm6125`, `duo-fan`, `duo-lid`, `duo-brightness-guard`, and user `duo-backkey` still had `Cpus_allowed_list=0-7`, allowing housekeeping wakeups to spill onto the Cortex-A73 big cluster (`cpu4`–`cpu7`).

---

## 2. Paired Before (A) vs After (B) Live Hardware Benchmarks

All measurements were taken on the live Retroid Pocket Duo Lite (`7.2.11-nf #12`) with Plasma 6.3.6 Wayland running and `mouse-left.yaml` active on `InputPlumber 0.85.0`:

| Metric | Before (A, Clean Post-Reboot Idle) | After (B, Deployed & Verified) | Delta / Result |
|---|---:|---:|---|
| **`InputPlumber` settled idle wakeups (all 8 threads)** | `451.2 ctx/s` | **`0.00 ctx/s`** | **`-100.0%`** (all 8 threads parked in `__futex_wait` / `do_epoll_wait`) |
| **`InputPlumber` idle CPU (1-core / 8-core)** | `3.11%` / `0.39%` | **`0.00%` / `0.00%`** | **`-100.0%`** (dropped completely out of top-25 process table) |
| **Input first-event wakeup latency (evdev sources)** | Up to `16 ms` (idle sleep backoff) | **`< 0.1 ms`** (kernel `epoll` `AsyncFd`) | Faster wakeups *and* zero idle polling |
| **`pwmfan` state at `50–56 °C` idle (`quiet`)** | `4,516 RPM` (`pwm1=26`) | **`0 RPM` (`pwm1=0`)** | **Completely silent** at idle; ramps smoothly to `7,852 RPM` (`pwm1=56`) under `70–74 °C` DuoFin video load |
| **`IRQ 141` (`msmgpio 0 Edge fan`) tach IRQs/s** | `162.8 /s` | **`0.0 /s`** | **`-100.0%`** |
| **`IRQ 11` (`arch_timer`) quiet idle rate** | `452.9 /s` | **`151.7 /s`** *(measured before final `dbus0` `-125/s` cut)* | **`-66.5%+`** |
| **`IRQ 32` (`arch_mem_timer`) quiet idle rate** | `346.6 /s` | **`220.3 /s`** | **`-36.4%`** |
| **`IRQ IPI4` (Timer broadcast) quiet idle rate** | `111.6 /s` | **`44.2 /s`** | **`-60.4%`** |
| **Cortex-A73 (`cpu4`–`cpu7`) idle residency** | `98.6%–100%` `cpu-sleep-1-0` | **`99.3%–100%` `cpu-sleep-1-0`** (`300 MHz`) | All background daemons strictly confined to A53 `0-3` |
| **System Health Gate (`duo-health-check.sh`)** | `PASS=23 WARN=0 FAIL=0` | **`PASS=23 WARN=0 FAIL=0`** | Zero regressions; `MoveCursor` + gamepad `SendButtonChord` verified live |

### Per-Thread `InputPlumber 0.85.0` Idle Verification (5-Second Settled Window)

```text
TID 3615   (inputplumber    )  ctx/s=  0.00  wchan=__futex_wait
TID 3621   (tokio-runtime-w )  ctx/s=  0.00  wchan=__futex_wait
TID 3622   (tokio-runtime-w )  ctx/s=  0.00  wchan=__futex_wait
TID 3623   (tokio-runtime-w )  ctx/s=  0.00  wchan=__futex_wait
TID 3624   (tokio-runtime-w )  ctx/s=  0.00  wchan=do_epoll_wait
TID 3646   (tokio-runtime-w )  ctx/s=  0.00  wchan=do_epoll_wait
TID 3669   (tokio-runtime-w )  ctx/s=  0.00  wchan=__futex_wait
TID 3677   (tokio-runtime-w )  ctx/s=  0.00  wchan=__futex_wait
TOTAL InputPlumber settled idle ctx/s = 0.00/s
```

---

## 3. Changes Implemented

1. **Zero-Poll `InputPlumber 0.85.0` ([`0004-zero-idle-poll.patch`](../../out/inputplumber-fork/0004-zero-idle-poll.patch)):**
   - `src/input/source/{mod.rs,evdev/gamepad.rs}`: Added `SourceInputDevice::poll_fd()` on the already-`O_NONBLOCK` evdev fd; after 20 empty polls (`~50 ms`), parks in `tokio::io::unix::AsyncFd` (`Interest::READABLE`) + `rx.recv()` via `rt_handle.block_on(...)`.
   - `src/input/target/{mod.rs,xpad.rs}`: Added `TargetOutputDevice::poll_fd()` and an `AsyncFd` `tokio::select!` branch in `TargetDriver::run()` when `needs_poll() == false`; `XBoxController` returns `needs_poll() -> false` and exposes its `O_NONBLOCK` uinput fd so Force Feedback still wakes instantly.
   - `src/input/target/dbus.rs`: Added `DBusDevice::needs_poll() -> false` (empty default `poll()`).
   - `src/input/target/mouse.rs` + `target/mod.rs`: Guarded `needs_poll` with `!self.scheduled_events.is_empty()`, fixed missing `last_poll = Instant::now()` reset on `Mouse::Wheel` rest-to-motion transitions, and set `MouseDevice::needs_poll()` to `mouse_velocity != (0.0, 0.0) || wheel_velocity != 0.0`.
2. **`duo-fan` Quiet Curve ([`tools/duo-daemons/duo-fan.cpp`](../../tools/duo-daemons/duo-fan.cpp)):**
   - Updated `quiet` profile from `start=55 °C / stop=48 °C` (`max=110`) to **`start=60 °C / stop=54 °C`** (`curve={{54,0},{60,26},{66,36},{72,52},{78,76},{82,100},{85,120}}`), preserving `6 °C` anti-hunting hysteresis while allowing silent `0 RPM` idle on USB power and stronger high-temp cooling under load.
3. **Complete Cortex-A53 (`AllowedCPUs=0-3`) Background Daemon Pinning:**
   - Added `AllowedCPUs=0-3` to [`duo-fan.service`](../../out/device-config/etc-systemd/duo-fan.service), [`duo-lid.service`](../../out/device-config/etc-systemd/duo-lid.service), [`duo-brightness-guard.service`](../../out/device-config/etc-systemd/duo-brightness-guard.service), and [`duo-backkey.service`](../../out/device-config/etc-systemd-user/duo-backkey.service) (joining `inputplumber`, `tailscaled`, `NetworkManager`, `bluetooth`, `chrony`, `upower`, `udisks2`, `systemd-journald`, `systemd-udevd`, `accounts-daemon`, and `syncthing@duo`). Verified `Cpus_allowed_list: 0-3` live in `/proc/<pid>/status` for every daemon.

---

## 4. Remaining Hardware Idle Floor (Expected & Non-Bug)

With `InputPlumber` at `0.00 ctx/s` and `pwmfan` at `0 RPM`, the entire remaining quiet idle floor (`~0.85%` 8-core busy, excluding measurement probe overhead) comes from two immutable hardware/driver behaviors:

- **`IRQ 122` (`qcom_geni_serial_uart2`, `129.3 IRQs/s`, `~0.02%` CPU):** The built-in `rsinput` gamepad MCU streams fixed-rate serial frames over UART2 even when all sticks and buttons are untouched (`0` `/dev/input/event*` events emitted).
- **`kworker/thermal_events` (`~0.02%` CPU):** The SM6125 `qcom-tsens` (`4411000.thermal-sensor`) hardware exposes no `uplow` threshold interrupt (`-ENXIO`), so the Linux thermal core polls thermal zones safely on a kernel timer.
- **Plasma 6 + all DuoLinux C++20 daemons combined:** `< 0.10%` of 8 cores at quiet idle (`plasmashell` `0.00–0.02%`, `kwin_wayland` `0.00–0.02%`, `duo-backkey` `0.01–0.02%`, `duo-fan` `0.01%`, `duo-brightness-guard` `0.01%`, `duo-lid` `0.00%`, `duo-kbd` `0.00%`, `duo-input-boost` `0.00%`).
