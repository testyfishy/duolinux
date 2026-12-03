# Security Policy

## Reporting a Vulnerability Privately

**Please do NOT open a public GitHub Issue or Pull Request for security vulnerabilities.**

To protect users while a fix is prepared, please report all security vulnerabilities privately through **GitHub Private Vulnerability Reporting**:

- **Primary Private Channel:** [`Security → Advisories → Report a vulnerability`](https://github.com/testyfishy/duolinux/security/advisories/new)

Reports submitted through GitHub Private Vulnerability Reporting go directly and privately to the repository maintainer (`testyfishy`) for the fastest possible review and coordinated remediation.

<!-- Optional: Maintainer can add a direct security contact email address here later. -->
> [!NOTE]
> Direct email contact can also be added here by the maintainer; in the meantime, **GitHub Private Vulnerability Reporting** above delivers reports immediately and privately to the maintainer.

## Supported Versions

| Version / Branch | Security Updates |
|---|---|
| `main` (latest development) | Supported |
| `v0.1.0` / `duostack-v0.1.1-alpha` | Supported (fixes land on `main` and subsequent releases) |
| Older snapshots / forks | Best-effort — please upgrade to the latest release or `main` |

## What to Include in a Report

To help reproduce and resolve the issue quickly, please include:

- **Affected component & version** (e.g., DuoStack app, daemon, kernel patch, build script, or release tag / commit SHA).
- **Clear reproduction steps** or a minimal proof-of-concept.
- **Estimated severity and impact** (e.g., local privilege escalation, credential exposure in `session.vault`, remote code execution, unintended network exposure).
- **Suggested mitigation or fix** (if known).

## Response Expectations

- The maintainer reviews and responds **ASAP for critical and high-severity reports**.
- Confirmed vulnerabilities will be fixed and verified privately before coordinated public disclosure.
- Please avoid publicly disclosing exploit details until a fix has been released or agreed upon with the maintainer.
