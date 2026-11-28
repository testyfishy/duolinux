# Benchmark Report — Goal 2: 5 GHz Wi-Fi (`WCN3990` / `ath10k_snoc`)

**Status:** Ratified & Verified Across Reboot  
**Commit:** [`14878ff`](https://github.com/testyfishy/duolinux/commit/14878ff), [`9fc485f`](https://github.com/testyfishy/duolinux/commit/9fc485f)  
**Primary Docs & Patches:** [Wireless Guide](../WIRELESS.md#wi-fi-5-ghz-multi-run-benchmark-2026-11-27) · [State](../STATE.md) · [`0068-rk-0078-wifi-ath10k-wcn3990-firmware-workarounds.pat.patch`](../../kernel/patches/7.2.11/0068-rk-0078-wifi-ath10k-wcn3990-firmware-workarounds.pat.patch) · [`0069-rk-0079`](../../kernel/patches/7.2.11/0069-rk-0079-wifi-ath10k-wcn3990-defer-sta-vdev-start-unt.patch)

---

## Context & Fix

Stock `7.2.11-nf` already carried the ROCKNIX WCN3990 workarounds ([`0068`](../../kernel/patches/7.2.11/0068-rk-0078-wifi-ath10k-wcn3990-firmware-workarounds.pat.patch), [`0069`](../../kernel/patches/7.2.11/0069-rk-0079-wifi-ath10k-wcn3990-defer-sta-vdev-start-unt.patch)), but `wlan0` remained throttled to 2.4 GHz because `wireless-regdb` was absent from `/lib/firmware` and the NetworkManager profile was pinned with `802-11-wireless.band = bg` (see [Band selection](../WIRELESS.md#band-selection-5-ghz-vs-24-ghz)).

Installing Debian `wireless-regdb 2026.09.03-1~deb13u1` and unpinning NetworkManager (`802-11-wireless.band ""`) enables self-managed `country 99` `5140–5360` & `5715–5860` MHz `80 MHz` VHT operation cleanly at `30 dBm` while keeping `tailscaled` active.

---

## Paired Multi-Run Results (`2.4 GHz` vs `5 GHz`)

All measurements were taken over `wlan0` in the same room at wall-attenuated signal (`-54 dBm` on 2.4 GHz channel 6 vs `-75` to `-78 dBm` on 5 GHz channel 149):

| Metric | 2.4 GHz (`band=bg`, ch 6 / `2437 MHz`) | 5 GHz (`band=""`, ch 149 / `5745 MHz`) | Improvement |
|---|---|---|---|
| PHY link rate & modulation | `72.2 MBit/s` HT MCS 7 (`20 MHz`) | `195–390 MBit/s` VHT-MCS 4–8 (`80 MHz`) | **`2.7–5.4×`** PHY |
| Gateway TCP RTT (`20×` trials) | `20/20` OK · med **`5.88 ms`** · p95/max **`34.65 ms`** (min `2.23 ms`) | `20/20` OK · med **`3.96 ms`** · p95/max **`6.28 ms`** (min `2.96 ms`) | **`5.5×` lower p95 tail** |
| HTTP Download (`speed.cloudflare.com`) | `3× 10 MB`: `14.00`, `17.66`, `14.90 Mbps` (med **`14.90 Mbps`**) | `5× 25 MB`: `90.02`, `86.10`, `81.73`, `30.22`, `78.34 Mbps` (med **`81.73 Mbps`**) | **`5.49×` median DL** |
| HTTP Upload (`speed.cloudflare.com`) | `3× 5 MB`: `8.88`, `7.67`, `5.49 Mbps` (med **`7.67 Mbps`**) | `5× 10 MB`: `8.41`, `9.80`, `8.48`, `18.87`, `30.81 Mbps` (med **`9.80 Mbps`**, peak **`30.81 Mbps`**) | **`1.28×` med / `3.5×` peak UL** |
| Station TX fail rate | `16 / 17,050` pkts (`0.09%`), `0` retries | `53 / 53,423` pkts (`0.10%`), `0` retries | Parity |
| Stability & `dmesg` | Active | Active, zero `ath10k` errors/disconnects | Clean |

## Qualitative Ratification

- Streaming and interactive SSH/Tailscale latency stabilize dramatically: gateway p95 RTT drops from `34.65 ms` to `6.28 ms` with zero packet loss and unchanged `0.10%` TX fail rate.
- `duo-wifi-band 2g` remains available as a manual override only at extreme range (`< -84 dBm`).
