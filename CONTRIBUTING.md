# Contributing to DuoLinux

Thank you for your interest in **DuoLinux**! Please read this short repository policy before interacting with the repo.

## Forking & Cloning

**Forking and cloning are encouraged!** Feel free to fork, clone, study, modify, and build your own custom version of DuoLinux in accordance with the project's license ([`LICENSE`](LICENSE) — GPLv3 for project code/apps/docs; GPL-2.0 for kernel patches under `kernel/patches/`).

## Pull Request Policy (No Unsolicited PRs)

This repository is actively maintained by the author (`testyfishy`) and **does not accept unsolicited Pull Requests**.

- Only the repository owner (`testyfishy`) and explicitly pre-approved contributors listed in [`.github/pr-allowlist.txt`](.github/pr-allowlist.txt) may submit Pull Requests.
- Any Pull Request opened by an account not on the allowlist is **automatically commented on and closed** by [`.github/workflows/pr-gatekeeper.yml`](.github/workflows/pr-gatekeeper.yml).
- Please **do not open a Pull Request** unless you have been explicitly pre-approved by the maintainer.

## How to Report Bugs, Ideas, or Compatibility Notes

Community feedback is welcome through **structured GitHub Issues**! Use [`Issues → New Issue`](https://github.com/testyfishy/duolinux/issues/new/choose) and select the form that matches your report:

- **Bug Report** — OS, kernel, thermal, UI, or DuoStack app bugs and regressions.
- **Feature Request / Idea** — New feature suggestions or handheld workflow improvements.
- **Game Compatibility & Log Report** ([Direct Form](https://github.com/testyfishy/duolinux/issues/new?template=game_report.yml) · [Submission Portal & `duo-game-report` Guide](docs/community/README.md)) — Report whether Steam games (DuoSteam), native ports, or retro console titles (DuoRetroid) worked on your Duo Lite with privacy-scrubbed logs. Submitted logs feed future **global** DuoLinux optimization passes (individual game fixes are not guaranteed).

Blank issues are disabled so every report includes the context needed to investigate efficiently.

## Reporting Security Vulnerabilities

**Never open a public GitHub Issue or Pull Request for a security vulnerability.**

Please follow the private disclosure process in [`SECURITY.md`](SECURITY.md) using GitHub's native Private Vulnerability Reporting.
