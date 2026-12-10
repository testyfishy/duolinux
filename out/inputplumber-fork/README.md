# InputPlumber fork: axis to mouse wheel, and zero-wakeup idle

Four patches, applied in order:

| Patch | What it fixes |
|---|---|
| `0001-axis-to-wheel.patch` | a stick pointed at a wheel target produced nothing |
| `0002-idle-backoff.patch` | the source loop polled every 2.5 ms even when idle, ~11 % of a core |
| `0003-needs-poll.patch` | the keyboard target's timer called an empty `poll()` 125 times a second |
| `0004-zero-idle-poll.patch` | eliminates all remaining idle polling (`451.2 ctx/s` -> **`0.00 ctx/s`** across all 8 threads) via kernel `epoll` (`AsyncFd`) and dynamic `needs_poll()` |

## Axis to wheel

InputPlumber 0.85.0 (and earlier 0.82.0) has wheel support for **buttons** (`MouseButton::WheelUp` and
the `mouse: {wheel: {direction: ...}}` profile target), but a stick pointed at a
wheel target produces nothing: the axis path returns
`TranslationError::NotImplemented`, and the mouse target has no wheel state to
integrate. This fork adds both, so a stick scrolls through the same pipeline the
left stick uses for pointer motion.

## What the patch changes

| File | Change |
|---|---|
| `src/config/capability_map.rs` | `MouseWheelCapability` gains `speed` (hi-res units per second) and `deadzone` |
| `src/input/event/value.rs` | new `translate_axis_to_wheel()`: returns a **velocity**, rescaled past the deadzone and curved so scrolling starts gradually |
| `src/input/target/mouse.rs` | `wheel_velocity` / `wheel_remainder` state, `REL_WHEEL_HI_RES` and `REL_HWHEEL_HI_RES` advertised, integration in `poll()` |

The rate is integrated against elapsed time, exactly like pointer motion, so
scroll speed does not depend on how often the controller reports. One detent is
120 hi-res units, and the legacy `REL_WHEEL` event is emitted alongside for
consumers that ignore hi-res events.

## Profile usage

```yaml
mapping:
  - name: Right stick scroll
    source_event: {gamepad: {axis: {name: RightStick}}}
    target_events:
      - mouse:
          wheel:
            direction: vertical   # vertical | horizontal | up | down | left | right
            speed: 1200.0         # hi-res units per second (10 detents/s)
            deadzone: 0.15
```

## Idle poll back-off

`src/input/source/mod.rs` runs one thread per source device and polls it every
`POLL_RATE` (2.5 ms) with a non-blocking read. On this device that is two
sources, ~800 reads/s, nearly all of them returning `EAGAIN`, and it measured
10-11 % of a core at complete idle (the stock binary does the same, so this is
not a regression from patch 0001).

The patch keeps the 2.5 ms rate while events are flowing and backs off after 20
empty polls: the sleep doubles every 20 further empty polls up to 16 ms, and any
event resets it immediately. Input latency at idle is at most 16 ms, well under a
frame, and force-feedback commands are drained in the same loop so they are
delayed by the same small amount.

## Keyboard target: no timer

The keyboard target's `poll()` is the default empty implementation and key
presses arrive as `TargetCommand::WriteEvent`, which wakes the loop through its
command channel. Its inherited 8 ms timer therefore called an empty function 125
times a second. `0003-needs-poll.patch` adds `TargetOutputDevice::needs_poll()`
(default true), makes the keyboard return false, and has the target loop block on
the command channel when it is false, with `MissedTickBehavior::Delay` so
returning to polling does not fire a burst of ticks.

The mouse deliberately keeps its fixed 16 ms poll: its motion is a velocity
integrated over time, and an earlier version that stopped the timer at zero
velocity proved unreliable in use. The patch still clamps `dt` to 50 ms and
resets `last_poll` when velocity goes from zero to non-zero.

## Zero-wakeup idle (`0004-zero-idle-poll.patch`, InputPlumber `0.85.0`)

Even with patches `0002` and `0003`, `InputPlumber 0.85.0` still generated **`451.2 ctx/s`** (`3.11%` of one core / `0.39%` of 8 cores) at complete rest from five background timers:
1. Two `evdev` source loops (`event4` gamepad + `event6` haptics) backed off to `16 ms` (`~122.6 ctx/s`).
2. `XBoxController` (`gamepad0`) polling its uinput fd every `8 ms` (`125 Hz`) for force-feedback events.
3. `DBusDevice` (`dbus0`) polling an empty default `poll()` every `8 ms` (`125 Hz`).
4. `MouseDevice` (`mouse0`) polling every `16 ms` (`62.5 Hz`) even when both pointer and wheel velocity are `(0.0, 0.0)`.

`0004-zero-idle-poll.patch` eliminates all five with zero latency penalty (and actually improves first-event wakeup latency from up to `16 ms` down to **`< 0.1 ms`**):
- **`src/input/source/{mod.rs,evdev/gamepad.rs}`:** Exposes `SourceInputDevice::poll_fd()` on the already-`O_NONBLOCK` evdev fd; after 20 quiet polls (`~50 ms`), parks in `tokio::io::unix::AsyncFd` (`epoll` `READABLE`) + `rx.recv()` for instant wake on input or rumble commands.
- **`src/input/target/{mod.rs,xpad.rs}`:** Adds `TargetOutputDevice::poll_fd()` with `AsyncFd` readable wakeups in `TargetDriver::run()` when `needs_poll() == false`, and sets `XBoxController::needs_poll() -> false` + `poll_fd()` on its `O_NONBLOCK` uinput fd so Force Feedback still wakes instantly.
- **`src/input/target/dbus.rs`:** Implements `DBusDevice::needs_poll() -> false` (empty default `poll()`).
- **`src/input/target/mouse.rs` + `target/mod.rs`:** Guards `needs_poll` with `!self.scheduled_events.is_empty()`, fixes the missing `last_poll = Instant::now()` reset on `Mouse::Wheel` rest-to-motion transitions, and returns `needs_poll() = self.state.mouse_velocity != (0.0, 0.0) || self.state.wheel_velocity != 0.0`.

Measured live on the Retroid Pocket Duo Lite (`InputPlumber 0.85.0`): settled idle context switches drop from **`451.2 ctx/s` (`0.39%` 8-core CPU)** to **`0.00 ctx/s` (`0.00%` CPU)** across all 8 threads while `MoveCursor`, gamepad buttons, stick-to-mouse, and scroll-wheel profiles remain verified active.


## Building and installing

Cross-build on the PC; there is no reason to compile this on the handheld:

```sh
wsl -d Ubuntu-26.04 bash toolkit/cross/build-inputplumber.sh   # -> out/build/inputplumber
wsl -d Ubuntu-26.04 bash toolkit/cross/deploy.sh               # scp + restart, keeps .bak
```

`toolkit/cross/setup-root.sh` (run once as WSL root) installs
`gcc-aarch64-linux-gnu` and extracts the arm64 `libdbus-1-dev`, `libudev-dev` and
`libiio-dev` packages into `/srv/duo-arm64-sysroot`; `setup-rust.sh` adds the
`aarch64-unknown-linux-gnu` target. The build applies every `000*.patch` in this
directory.

Build natively on the device only if the cross toolchain cannot reproduce
something: `cargo build --release` there takes tens of minutes and the fat-LTO
link peaks near 2 GB.

## Installing without breaking the packaged files

InputPlumber ships udev, polkit and D-Bus files that its `Type=dbus` unit needs.
Do **not** run `make install`; put the binary beside them and override ExecStart:

```sh
sudo install -m 755 target/release/inputplumber /usr/local/bin/inputplumber
sudo mkdir -p /etc/systemd/system/inputplumber.service.d
sudo tee /etc/systemd/system/inputplumber.service.d/override.conf <<'EOF'
[Service]
ExecStart=
ExecStart=/usr/local/bin/inputplumber
Environment=LOG_LEVEL=warn
EOF
sudo systemctl daemon-reload && sudo systemctl restart inputplumber
```

Rollback is `rm -rf /etc/systemd/system/inputplumber.service.d` and a restart.

## Publishing this fork

The patches here are `git format-patch` exports against upstream tag `v0.85.0` (originally ported from `v0.82.0`):

```sh
git clone https://github.com/ShadowBlip/InputPlumber
cd InputPlumber
git checkout v0.85.0
git am /path/to/000*.patch
git push origin HEAD:wheel-axis          # your fork
```

Then open a PR against upstream if you want it in the official tree; the feature
request is issue #591. `translate_button_to_wheel` already exists, so the
profile syntax is unchanged — this only fills in the missing axis path.
