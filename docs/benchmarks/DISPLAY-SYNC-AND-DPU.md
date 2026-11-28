# Benchmark Report — Goals 4 & 8a: Dual-Display Refresh Sync & DPU 5.4 Cursor Plane

**Status:** Ratified & Verified Across Reboot (`7.2.11-nf`)  
**Commits:** [`70eec2b`](https://github.com/testyfishy/duolinux/commit/70eec2b) (Goal 4 initial), updated `0082` (Goal 4 hardware-measured sync `84848 kHz`), [`f1654fb`](https://github.com/testyfishy/duolinux/commit/f1654fb) (Goal 8a)  
**Primary Docs & Patches:** [Performance Baseline](../PERFORMANCE.md) · [State](../STATE.md) · [`0082-...patch`](../../kernel/patches/7.2.11/0082-drm-panel-duolite-bottom-sync-refresh-clock.patch) · [`0083-...patch`](../../kernel/patches/7.2.11/0083-drm-msm-dpu-sm6125-enable-SmartDMA-and-cursor-plane.patch)

---

## 1. Goal 4 — Hardware Vblank Discovery & Dual-Panel Refresh Sync (`84848 kHz`)

### Why Nominal Math Was Wrong (and Hardware Vblank Measurement Caught It)
Although `disp_cc_mdss_pclk0_clk` reports `134547000 Hz` and `panel-hx83112a.c` declares `htotal = 1136, vtotal = 1974` (`134547000 / 2242464 = 59.999625 Hz`), sampling **300 consecutive hardware vblanks** directly via `DRM_IOCTL_WAIT_VBLANK` on `/dev/dri/card0` proved that `CRTC0 (DSI-1)` physically refreshes at **`59.8121–59.8129 Hz`** (`16.7190 ms` mean period, `0.0037 ms` jitter).

Testing `panel-retroid-duolite-bottom.c` with an intermediate `85113 kHz` (`59.999700 Hz`) clock therefore left a `186.8 mHz` (`5.4 s` beat) mismatch against physical `DSI-1`. Setting `.clock = 84848` (`84848000 / (1430 × 992) = 59.81277 Hz`) in [`0082-...patch`](../../kernel/patches/7.2.11/0082-drm-panel-duolite-bottom-sync-refresh-clock.patch) locks `DP-1` directly onto `DSI-1`'s real hardware cadence.

### Measured Vblank Comparison (300 Consecutive Frames per CRTC)

| Metric | Nominal-Sync (`DP-1 = 85113 kHz`) | **Hardware-Matched (`DP-1 = 84848 kHz`)** | Change |
|---|---|---|---|
| `CRTC0 (DSI-1)` `pclk0` / actual vblank | `134547000 Hz` / `59.812917 Hz` | `134547000 Hz` / **`59.812142 Hz`** (`stdev = 0.0037 ms`, `p99 = 16.7270 ms`) | `0` missed vblanks |
| `CRTC1 (DP-1)` `dp_pixel_clk` / actual vblank | `85112998 Hz` / `59.999700 Hz` | `84848000 Hz` / **`59.812273 Hz`** (`stdev = 0.0069 ms`, `p99 = 16.7340 ms`) | `0` missed vblanks |
| Inter-panel frequency delta | `186.8 mHz` (`0.186783 Hz`) | **`131.2 µHz` (`0.000131 Hz`)** | **`1,423×` tighter** |
| Drift / beat period | `5.4 s` (`61.5 s` under stock `85090 kHz`) | **`7,623.4 s` (`2.12 hours`)** | Eliminates periodic cadence beat |
| `dmesg` DPU underruns | `0` | **`0`** | Clean |

> Both outputs remain active in `kscreen-doctor -o`: `DSI-1` `1080x1920@60*!` (scale `1.6`, geometry `0,0 1200x675`) and `DP-1` `1280x960@60*!` (scale `1.6`, geometry `0,675 800x600`).

---

## 2. Goal 8a — DPU 5.4 SmartDMA (`_SDMA`) & Hardware Cursor Plane

### Implementation ([`0083-...patch`](../../kernel/patches/7.2.11/0083-drm-msm-dpu-sm6125-enable-SmartDMA-and-cursor-plane.patch))
Added `VIG_SDM845_MASK_SDMA` / `DMA_SDM845_MASK_SDMA` multirect capabilities on `sspp_0`/`sspp_8`/`sspp_9` plus `BIT(DPU_SSPP_CURSOR)` on `sspp_9` in `dpu_5_4_sm6125.h`.

### Verification (`/sys/kernel/debug/dri/0/state` + Compositor Load)
- **Plane topology (`3` universal planes):**
  - `plane[47]` (`plane-0`): `Primary`, active on `crtc-0` (`DSI-1`, `1080x1920 AR30`).
  - `plane[53]` (`plane-1`): `Primary`, active on `crtc-1` (`DP-1`, `1280x960 AR30`).
  - `plane[59]` (`plane-2`): dedicated hardware `Cursor` plane (`AR30`, observed scanning `512x512` cursor framebuffer on `crtc-0` when pointer is visible, and releasing cleanly to `(null)` when pointer is hidden/idle).
- **Compositor load under Wayland stress:** During a 5-second `vkcube` render workload, `kwin_wayland` consumed `4.470 s` CPU over `5.554 s` wall (`80.48%` of 1 core; `1.690 s / 5.179 s = 32.63%` in the prior run) with **`0` DPU underruns**.

## Qualitative Ratification
- Both panels maintain sub-7 µs frame-interval jitter with `0` missed vblanks and a >2 hour beat period.
- Hardware cursor scanout removes dedicated cursor overlay fallback without any scanout artifacts or DPU FIFO underruns.
