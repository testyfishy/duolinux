# DuoLinux Community Game Compatibility & Log Submissions

Tested a Steam game, native port, or console title on your **Retroid Pocket Duo Lite (`SM6125`)**? Share what worked (or crashed!) along with privacy-scrubbed logs so future DuoLinux global optimization passes can investigate real-world bottlenecks.

> [!NOTE]
> **Global Optimizations — No Individual Game Promises:**
> Community reports and logs feed future **global DuoLinux stack improvements** (kernel, Mesa/Turnip, Wine/Hangover, FEX-2612, Box64, DXVK, emulators, and `libduo_sched.so`). Individual game fixes are **not promised or guaranteed** — hopefully global changes unlock more titles over time, with no promises per game.

---

## Three Ways to Submit a Game Report

### 1. Direct GitHub Issue Form (Fastest)
Open the pre-determined structured form on GitHub:
- [**Submit a Game Compatibility & Log Report**](https://github.com/testyfishy/duolinux/issues/new?template=game_report.yml)
- Browse existing reports: [**Community Game Reports**](https://github.com/testyfishy/duolinux/issues?q=is%3Aissue+label%3Agame-report)
- Check already hardware-verified titles first: [**Verified Game Compatibility Matrix**](../GAME_COMPATIBILITY.md)

### 2. Offline Interactive Portal (`submit-game.html`)
Open [`submit-game.html`](submit-game.html) in any browser (zero external dependencies — works completely offline, or via GitHub Pages at `https://testyfishy.github.io/duolinux/community/submit-game.html` when Pages is enabled on `/docs`):
- Search and filter the verified compatibility dataset (`../benchmarks/game_compatibility_dataset.json`) before submitting.
- Drag-and-drop or paste `.log` files with **automatic client-side privacy scrubbing** (strips private/Tailscale IPs, `.ts.net` hostnames, Wi-Fi PSKs, `rmm_*` tokens, `Bearer` / JWT / Steam auth strings, SSH keys, and `/home/<user>` usernames).
- Click **Submit to GitHub Issues** to open a pre-filled `game_report.yml` issue (safely truncating oversized logs for URL limits, with 1-click **Copy Full Scrubbed Markdown** and **Download `.md` Report**).

### 3. On-Device Log Collector (`duo-game-report`)
DuoLinux ships `duo-game-report` at `/usr/local/bin/duo-game-report` directly on your Duo Lite:

```bash
duo-game-report \
  --game "Hollow Knight" \
  --appid 367520 \
  --platform steam \
  --verdict playable
```

What `duo-game-report` collects (read-only) and scrubs automatically:
- DuoLinux release/build, kernel (`uname -r`), Mesa Turnip version, Wine/FEX/Box64/DXVK versions, active power/fan profile (`duo-power-profile status`), and free disk space (`df`).
- Last 30 GPU / Adreno / SMMU / OOM / segfault lines from `dmesg` (when readable).
- Last 120 lines of the `--log <path>` you specify, or the most recent DuoSteam / emulator log automatically.
- **Strict privacy scrubbing** (verified by `duo-game-report --self-test`): redacts LAN/Tailscale IPv4s, `.ts.net` hostnames, `rmm_*` tokens, `psk=` / `password=` / `token=` / `Bearer` / Steam refresh tokens, SSH keys, and `/home/<user>` paths.
- Prints both a ready-to-paste scrubbed log block (or saves it with `--out /tmp/report.md`) and a pre-filled GitHub Issue submission URL.

---

## Privacy & Content Rules

- **Never** upload copyrighted ROMs, BIOS files, commercial game binaries/assets, Steam credentials, Wi-Fi passwords, or personal API tokens.
- Prefer **active in-game gameplay** (not just title screens or menus) unless a game crashes or stalls before reaching gameplay.
