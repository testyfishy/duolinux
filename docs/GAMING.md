# Gaming: getting the Steam library onto the device

## The conclusion first

The Steam client **cannot run on this device**, and that is a hardware limit, not
a packaging one:

- The cores are Kryo 260 (Cortex-A73/A53), **ARMv8.0**, no LSE atomics
  (`grep -c atomics /proc/cpuinfo` returns 0 of 8).
- Valve's native arm64 Steam client requires ARMv8.1 LSE.
- Canonical's arm64 Steam snap runs the x86 client through FEX, which on
  ARMv8.0 is either slow or needs memory-ordering emulation disabled.

Local x86 translation also does not fit the actual goal. Hangover (Wine + box64/
FEX) exists and has a Debian 13 arm64 build, but it runs individual Windows
binaries; the games live in a Steam library behind Steam's client and DRM.

**So the library stays on the PC and is streamed.** That keeps saves, workshop
content and anti-cheat working, and turns the handheld into a screen and a pad.

## Route: Moonlight + Sunshine

| Side | Software | State |
|---|---|---|
| Device | `com.moonlight_stream.Moonlight` 6.2.0, Flathub aarch64 | **installed** |
| HTPC | Sunshine, `LizardByte.Sunshine` (winget) | to install |

Setup: Sunshine on the Windows HTPC, paired to Moonlight on the device, then
launch Steam Big Picture as a Sunshine app entry.

Expected: ~10-20 ms added latency, full PC quality, decode in **software** on the
device's four big cores (see below).

### Measured on this device

| Test | Result |
|---|---|
| Local decode, 1080p60 H.264 | 306 fps (5.1x realtime), ~1 core at realtime |
| Local decode, 720p60 H.264 | ~640 fps (10.7x realtime) |
| Stream 1080p60 @ 30 Mbit, 5 GHz @ -84 dBm (7.2 Mbit PHY) | hundreds of unrecoverable frames |
| Stream 1080p60 @ 20 Mbit, 2.4 GHz @ -40 dBm (72 Mbit PHY) | **0 unrecoverable frames**, 8 IDR requests |
| Renderer | SDL/OpenGL (Vulkan is unavailable inside the Flatpak sandbox) |
| Decoder | FFmpeg software |

**The Wi-Fi band is the whole story.** The router publishes one SSID on both
bands; NetworkManager 1.52 does not expose `802-11-wireless.bgscan` and the
`ath10k_snoc` (WCN3990) firmware only roams when the link drops, so the device
stayed on 5 GHz at -84 dBm (7.2 Mbit/s) while the 2.4 GHz AP measured 97.
Pinning the connection to 2.4 GHz (`802-11-wireless.band bg`) took the link to
72 Mbit/s and the stream from unusable to clean. Move back to 5 GHz only when
the device is close enough for it to actually win.

## Venus (hardware video codec): enabled and verified on `7.2.11-nf`

> **Update (`7.2.11-nf`):** Hardware Venus V4L2 decode and encode (`qcom-venus` / `v4l2h264dec` / `v4l2hevcdec` / `v4l2vp8dec` / `v4l2vp9dec` / `v4l2h264enc` / `v4l2hevcenc`) are now enabled and verified with `0` dmesg faults (see [`INTERCONNECT-AND-VENUS.md`](benchmarks/INTERCONNECT-AND-VENUS.md) and [`CONTROLLER-AND-STREAMING-SOAK.md`](benchmarks/CONTROLLER-AND-STREAMING-SOAK.md)). The historical `7.2.0` pre-patch notes below are preserved for reference.

The hardware and the driver are both present; on the original `7.2.0` kernel, what was missing was the SoC clock and interconnect description.

| Piece | State |
|---|---|
| Venus hardware (SM6125, full AR50 - sc7180 family) | present |
| `venus-core/dec/enc.ko` | built and **loading** |
| Firmware `qcom/venus-5.4/venus.mbn` | present |
| DT node | only in `sm6115.dtsi`, disabled; this board uses `sm6125.dtsi` |
| `gcc-sm6125.c` Venus clocks and GDSCs | **absent** - no venus_clk_src, venus_ctl, vcodec0 clocks, no VENUS/VCODEC0 GDSCs |
| ROCKNIX | never enabled Venus on this board either |

Enabling it means writing a patch: a `venus_resources` entry for sm6125
(modelled on sc7180, **not** sm6115 - bengal is AR50_LITE and has a different
clock set), the clock and GDSC definitions, dt-binding IDs, and a DT node with
the right IOMMU stream IDs.

Sources to take it from, if it is ever done:

- downstream `gcc-trinket.c` / `gcc-trinket.h`, trinket GDSC addresses in
  `trinket-gdsc.dtsi` (LineageOS `android_kernel_xiaomi_sm6125`, CLO LA.UM.8.x)
- the stock Android DTB for `iommus`, the reserved memory region and clock names
  (`dtc -I fs /proc/device-tree`)
- the sm6125-mainline group's tree, before writing anything

Risks: a wrong GDSC/clock offset can gate an unrelated clock and hang the board
at `clk_disable_unused`; a wrong SMMU stream ID typically reboots the device;
firmware must be vendor-signed if secure boot is fused.

**Verdict: skip.** For 720p60 H.264, software decode costs roughly 20-35 % of the
four big cores and 3-6 ms/frame. Revisit if streaming moves to 1080p120, HEVC or
4K, if battery life becomes critical, or if SM6125 Venus support lands upstream.

## Daily tools

| Tool | Package | State |
|---|---|---|
| Syncthing | Debian `syncthing` 1.29.5, `syncthing@duo.service` | **enabled and running** |
| Tailscale | pkgs.tailscale.com `1.104.7`, TUN mode (`tailscale0`) on `7.2.11-nf` | **online (`Running`, `TUN=True`)** |
| Tailscale tray | upstream `tailscale systray` | installed and autostarting |

Syncthing GUI: `http://127.0.0.1:8384` on the device, or tunnel it from the PC:

```
ssh -i out/duo_ssh_key -N -L 8384:127.0.0.1:8384 root@<device>
```

## Acceptance tests

1. Moonlight pairs with Sunshine and streams 720p60 for 30 minutes: decode
   under 8 ms, no dropped frames in the stats overlay, pad works through
   InputPlumber.
2. A Syncthing folder syncs between the HTPC and the device, and survives a
   suspend/resume.
3. `tailscale ping <htpc>` reports a direct path, not DERP, and survives a
   reboot.

## Jellyfin bitrate on 2.4 GHz Wi-Fi

Measured in use: a 23 Mbit/s stream buffered constantly on this link (57-72 Mbit/s
PHY at -45 to -50 dBm, i.e. ~40 % of the radio). Capping playback to **6-10
Mbit/s removed the buffering entirely**.

That is the whole story for HTTP streaming: Jellyfin serves over TCP, so packet
loss or jitter turns into stalls rather than degraded frames, and there is no
headroom left for retransmits when the link is already 40 % busy. The device was
never the limit - it decodes 1080p60 H.264 at ~5x realtime.

Contrast with Moonlight, which sustained 20 Mbit/s on the same link: it uses UDP
with forward error correction, so loss is hidden instead of stalling.

Practical settings:
- Jellyfin per-user playback bitrate: 6-10 Mbit/s on 2.4 GHz.
- The WebEngine UI costs more CPU than the video (jellyfin-desktop ~27 %,
  QtWebEngine ~45 %), so jellyfin-mpv-shim is the lighter client when the CPU
  matters.
- 5 GHz is available on request via `duo-wifi-band 5g` when the device is close
  to the router and a higher bitrate is wanted.
