# AppIsolation

Free, open-source application monitoring and isolation for Windows 11. One unified free edition for everyone; no paid tiers, subscriptions, advertisements, accounts or cloud requirements.

## Development

AppIsolation is developed with assistance from **ChatGPT (OpenAI)**. The main application, interface and policy logic are written in **Blood**. A small **C / Win32** layer is used only where direct access to Windows APIs is required.

> Development status: 0.2.2-dev. Not a security product yet. The current build takes a bounded, read-only process snapshot, captures process creation timestamps where query access permits, and counts established IPv4 TCP connections. It does not sandbox, block or modify applications. Do not rely on it to protect a computer.

## Current implementation

- Blood desktop UI with Overview, Applications, Activity, Rules and About pages.
- Read-only Toolhelp32 inventory: PID, parent PID, thread count, base priority and executable basename; captures a process creation FILETIME for each retained row when limited query access is available.
- On-demand Process Inspector: re-queries the full executable path and process creation FILETIME using PROCESS_QUERY_LIMITED_INFORMATION only; compares both the executable basename and the saved creation-time baseline when available.
- Up to 512 retained process rows; manual refresh only, no background polling.
- Read-only established IPv4 TCP count via IP Helper (startup snapshot).
- Deterministic policy preview and unit tests; not connected to enforcement.
- Portable C tests for the Win32 bridge, including snapshot capacity, field copying, UTF-16 preservation and enumeration errors.
- GitHub Actions for portable native tests and Windows Blood validation/build.

The process list contains executable basenames only. Command lines, publishers, digital signatures, hashes, process lifecycle events and per-process network connections are not yet collected. Creation-time comparison detects PID reuse after the baseline was captured when query access is available. It cannot eliminate the race between Toolhelp enumeration and the first process open, and it is not a cryptographic identity.

## Planned development

1. Full process identity, signer metadata, hashes and lifecycle events.
2. Filesystem, registry and process event collection.
3. Per-application activity timeline and local reports.
4. Declarative rules and explicit user approval.
5. AppContainer, restricted-token, ACL and Job Object isolation experiments.
6. Network policy integration.
7. Threat modelling and independent security review.

See docs/ROADMAP.md, docs/SECURITY_MODEL.md, docs/WINDOWS_SECURITY_PRIMITIVES.md and docs/TESTING.md.

## Technology and build

- Blood 0.0.28 for application logic, policy and native UI.
- C / Win32 for the narrow native bridge.
- Windows SDK Toolhelp32 and IP Helper APIs.

Windows 11 x64 requirements: Blood 0.0.28, Clang 16+, lld-link.exe, Visual Studio Build Tools with C++ workload and Windows SDK, PowerShell 5.1+.

Install Blood using the official Windows instructions: https://github.com/anomalyco/blood/blob/v0.0.28/docs/windows-bootstrap.md, then run BUILD_WINDOWS.bat.

The script runs portable C tests when available, then blood check, blood test, blood lint and the Windows executable build.

## Principles

- One free Open Source edition.
- Local-first; no mandatory account, cloud or telemetry upload.
- Least privilege; no administrator requirement unless a later feature genuinely needs it.
- No kernel driver in the initial architecture.
- No automatic destructive actions.
- Enforcement requires threat model, tests, fail-safe defaults and rollback.

## License

GPL-3.0-or-later. See LICENSE.