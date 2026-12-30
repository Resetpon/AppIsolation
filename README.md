# AppIsolation

**Free, open-source application monitoring and isolation for Windows 11.**

AppIsolation is being developed as one complete free edition for everyone. There are no paid tiers, subscriptions, advertisements, accounts, or cloud requirements planned.

> **Development status: 0.1.1-dev. Not a security product yet.** The current milestone is a read-only startup snapshot of running processes and established IPv4 TCP connections. It does not sandbox, block, or modify applications. Do not rely on it to protect a computer.

## Current implementation

- Blood application entry point and native dark desktop UI (`pkg/ui`).
- Read-only Win32 process count through Toolhelp32.
- Read-only count of established IPv4 TCP connections through IP Helper.
- A small deterministic policy evaluator with unit tests. It produces advice only and is not connected to enforcement.
- Navigable Overview, Applications, Activity, Rules and About/License screens that clearly distinguish implemented features from planned work.
- Portable tests for the C/Win32 bridge success and error paths.
- GitHub Actions jobs for portable native tests and Windows check/test/lint/build.

## Planned development

1. Process inventory with executable paths, signer metadata and parent/child relationships.
2. Event collection for filesystem, registry and process activity.
3. Per-application activity timeline and exportable local reports.
4. Declarative rules and explicit user approval flows.
5. Isolation using supported Windows security boundaries (AppContainer, restricted tokens, ACLs and Job Objects where appropriate).
6. Network policy integration and compatibility testing.
7. Security review, threat modelling and independent testing before claiming protective isolation.

See [the roadmap](docs/ROADMAP.md), [the security model](docs/SECURITY_MODEL.md), [Windows security primitives](docs/WINDOWS_SECURITY_PRIMITIVES.md), and [the testing strategy](docs/TESTING.md).

## Technology

- **Blood**: application logic, policy model, tests and native UI.
- **C / Win32**: a narrow FFI bridge for Windows APIs that are not yet exposed by the Blood standard library.
- **Windows SDK / IP Helper**: read-only process and TCP table queries.

Blood 0.0.28 is pinned in `package.blood`. Blood's Windows target and native UI are experimental in its 0.x releases; the Windows build must pass the repository CI before a release is considered usable. The UI dependency is resolved against the pinned Blood release. A generated `package.lock` should be committed after the first successful dependency lock on the pinned toolchain.

## Build on Windows 11

Requirements for building from source:

- Windows 11 x64.
- Blood 0.0.28 for Windows x64.
- Clang 16+ and `lld-link.exe`.
- Visual Studio Build Tools with the C++ desktop workload and Windows SDK.
- PowerShell 7 or Windows PowerShell 5.1.

Install Blood from the official instructions: <https://github.com/anomalyco/blood/blob/v0.0.28/docs/windows-bootstrap.md>.

Then run:

```powershell
.\BUILD_WINDOWS.bat
```

The script verifies the pinned Blood version, runs the portable C tests when Bash and a C compiler are available, runs `blood check`, `blood test` and `blood lint`, then builds `dist\AppIsolation.exe`.

## Repository principles

- One edition, completely free for every user.
- Local-first: no account, cloud dependency or telemetry upload.
- No advertising or paid feature gates.
- Least privilege; no administrator requirement unless a later, clearly explained feature genuinely needs it.
- No kernel driver in the initial architecture.
- No automatic destructive actions.
- Every enforcement feature must have a documented threat model, tests, a fail-safe default and an explicit rollback plan.

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).
