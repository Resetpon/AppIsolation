# AppIsolation

Free, open-source application monitoring and isolation for Windows 11. One unified free edition for everyone; no paid tiers, subscriptions, advertisements, accounts or cloud requirements.

## Development

AppIsolation is developed with assistance from **ChatGPT (OpenAI)**. The main application, interface and policy logic are written in **Blood**. A small **C / Win32** layer is used only where direct access to Windows APIs is required.
> Development status: 0.3.2-dev. Not a security product yet. The current build takes a bounded, read-only process snapshot, maps established IPv4 TCP connections to process IDs, captures process creation timestamps where query access permits, computes SHA-256 for a selected executable and evaluates its Authenticode trust using Windows. For trusted embedded signatures it also attempts to read certificate subject/issuer, certificate SHA-256 thumbprint and a timestamp countersigner. The Rules page exposes global and per-application policy previews for file reads, file writes, registry changes, network connections and child-process starts. Settings are stored locally; preview decisions are not enforced. Do not rely on it to protect a computer.

## Current implementation

- Blood desktop UI with Overview, Applications, Activity, Rules and About pages.
- Read-only Toolhelp32 inventory: PID, parent PID, thread count, base priority and executable basename; captures a process creation FILETIME for each retained row when limited query access is available.
- On-demand Process Inspector: re-queries the full executable path and process creation FILETIME using PROCESS_QUERY_LIMITED_INFORMATION only; compares both the executable basename and the saved creation-time baseline when available.
- On-demand file integrity check: computes SHA-256 through Windows CNG in bounded 64 KiB reads and evaluates Authenticode trust with WinVerifyTrust using the same read-only file handle.
- Optional signer metadata: certificate subject/issuer display names, certificate SHA-256 thumbprint and a UTC timestamp when WinTrust exposes a timestamp countersigner.
- Up to 512 retained process rows; manual refresh only, no background polling.
- Activity page: an explicit source-coverage matrix separates manual process/TCP snapshots, the opt-in Toolhelp polling worker, the experimental WMI process source, and ETW/file/registry sources that are not connected. The Toolhelp worker uses its own `PROCESS_SNAPSHOT` queue/session, separate inferred-event timeline and visible sample/loss metrics; it starts only on user action and drains in bounded batches on Refresh. Manual refresh deltas are suppressed while the worker is active. WMI start/stop notifications remain separate. WMI events use provider timestamps when present, are marked best-effort, and do not include process creation FILETIME or executable names. Activity visibly marks queue-loss gaps and late provider timestamps.
- Per-process and overall established IPv4 TCP connection counts via IP Helper owner-PID data, refreshed with the process snapshot.
- Interactive policy preview for file reads, file writes, registry changes, network connections and child-process starts. Global defaults and up to 128 application profiles show Observe / Ask / Block outcomes. Settings are saved under the current user's Windows local application-data directory using bounded JSON, atomic durable writes and a last-known-good backup. A corrupt primary file falls back to a validated backup; invalid settings, profile identities and unsupported schema versions are rejected. Preview does not intercept or enforce actions.
- Portable C tests cover process inventory, file-integrity API plumbing, the bounded observed-event queue, conservative process-instance correlation and the per-source lifecycle state machine. The queue, correlation helper and opaque C-owned pipeline bridge are compiled into the Windows target. Blood sends manual process-snapshot deltas through the bridge and has an explicit Start/Stop path for an experimental WMI process-start/stop worker. The WMI COM worker is compiled into the Windows target and feeds a separate bounded queue. A real non-elevated Windows 11 attempt on one user's machine was denied before event delivery (WBEM_E_ACCESS_DENIED); successful event delivery and lifecycle behavior remain unverified. No ETW collector is connected.
- A manual PowerShell 5.1 WMI preflight remains available at `scripts/probe-wmi-process-events.ps1`; it reports the failing subscription stage and HRESULT when available. The native worker smoke test is available at `scripts/test-wmi-process-source.ps1` and must be run from a non-elevated Windows session. It launches 12 short-lived child processes in parallel and checks start/stop delivery for every PID.
- Windows CI also parses all PowerShell scripts before the Blood build.
- About includes a read-only ETW permission preflight that checks current-token group membership and reports potential session eligibility. It does not start ETW, elevate, change privileges or modify group membership.
- GitHub Actions runs the portable C suites and Windows Blood validation/build.

WinTrust signer metadata is best-effort and retrieved from the live provider state only after the local trust policy accepts an embedded signature. WTHelper functions are dynamically resolved because Microsoft documents no import library and warns that these APIs may change. Missing metadata does not change the Authenticode trust result. A timestamp is displayed only when a timestamp signer is actually reported; current verification time is never presented as signing time. Catalog-signed files are not separately enumerated yet.

The process list contains executable basenames only. Command lines, extended signer/certificate-chain diagnostics, a complete real-time process lifecycle provider, individual TCP endpoint details, UDP and IPv6 activity are not yet collected. Manual snapshot deltas do not observe a process that starts and exits between refreshes. The opt-in Toolhelp worker polls at a default 1,000 ms interval (500–60,000 ms supported) and can also miss processes that start and exit between polls; its detection times are inferred, not provider timestamps. If query access did not yield creation timestamps and a PID is reused by another process with the same executable basename, the change cannot be distinguished and is omitted. The optional certificate subject/issuer and thumbprint refer to the first embedded Authenticode signer exposed by WinTrust. The network view reports only the count of established IPv4 TCP connections attributed by owner PID; it does not capture packets or connection history. Process enumeration and the TCP table are separate Windows snapshots, so process start/exit and PID reuse can cause brief attribution mismatches; these counts are informational, not security decisions. SHA-256 and Authenticode trust are evaluated only after the user selects Inspect; results are not persisted. Hashing and trust evaluation use one opened file handle, and hashing rejects the result if the number of bytes read differs from the file size measured at open. This catches file growth or shrinkage during the read but not every possible same-size mutation. A digest does not establish that a file is safe or prove that its bytes match the image already mapped into a running process. The check describes the file currently at the reported path when Inspect is run; it does not inspect process memory. WinTrust uses the local Windows policy with online revocation checks and certificate retrieval disabled, so current revocation status is not established. Creation-time comparison detects PID reuse after the baseline was captured when query access is available, but cannot eliminate the Toolhelp-to-open race.

## Planned development

1. Full process identity, signer metadata, hashes and real-time lifecycle events.
2. Filesystem, registry and process event collection.
3. Per-application activity timeline and local reports.
4. Per-application declarative rules, explicit user approval and a verified dry-run workflow.
5. AppContainer, restricted-token, ACL and Job Object isolation experiments.
6. Network policy integration.
7. Threat modelling and independent security review.

See docs/ROADMAP.md, docs/SECURITY_MODEL.md, docs/WINDOWS_SECURITY_PRIMITIVES.md, docs/TESTING.md, [event collection architecture](docs/EVENT_COLLECTION_ARCHITECTURE.md) and [process ETW source research](docs/PROCESS_ETW_SOURCE_RESEARCH.md). Blood uses the C-owned event queue for manual snapshot deltas and includes an opt-in experimental WMI process-start/stop adapter with a dedicated COM worker. The adapter has passed compilation and normalization tests. A real non-elevated Windows 11 attempt on one account was denied before event delivery; successful permissions, delivery, loss and shutdown remain unverified. The process-correlation helper and source-lifecycle state machine are not yet connected to live providers. ETW, file and registry adapters are not implemented. The PowerShell WMI probe is a separate manual preflight diagnostic.

## Technology and build

- Blood 0.0.28 for application logic, policy and native UI.
- C / Win32 for the narrow native bridge and bounded event queue; manual process-snapshot deltas use the normalized queue path.
- Windows SDK Toolhelp32, IP Helper owner-PID TCP tables, CNG BCrypt, WinTrust and Crypt32 APIs.

Windows 11 x64 requirements: Blood 0.0.28, Clang 16+, lld-link.exe, Visual Studio Build Tools with C++ workload and Windows SDK.

Install Blood using the official Windows instructions: https://github.com/anomalyco/blood/blob/v0.0.28/docs/windows-bootstrap.md, then run BUILD_WINDOWS.bat.

The script runs portable C tests when available, then blood check, blood test, blood lint and the Windows executable build.

The canonical `scripts/build.ps1` uses Blood's `generic` CPU target when `BLOOD_CPU` is unset. This avoids relying on host-specific CPU instruction flags on older or less common processors. An explicitly configured `BLOOD_CPU` value is respected, and the temporary process environment change is restored after the script exits.

## Full Windows 11 setup

From PowerShell, clone the working branch and run the complete dependency installer/build script:

```powershell
$ErrorActionPreference = 'Stop'
Set-ExecutionPolicy -Scope Process Bypass -Force
if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
    throw 'Install Microsoft App Installer / WinGet first.'
}
if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    winget install --id Git.Git --exact --source winget --accept-package-agreements --accept-source-agreements
    if ($LASTEXITCODE -ne 0) { throw 'Git installation failed.' }
    $env:Path += ';C:\Program Files\Git\cmd'
}
$repo = Join-Path $HOME 'AppIsolation'
if (Test-Path (Join-Path $repo '.git')) {
    $originUrl = (& git -C $repo remote get-url origin 2>$null | Out-String).Trim()
    $allowedOrigins = @(
        'https://github.com/Resetpon/AppIsolation'
        'https://github.com/Resetpon/AppIsolation.git'
        'git@github.com:Resetpon/AppIsolation'
        'git@github.com:Resetpon/AppIsolation.git'
    )
    if ($LASTEXITCODE -ne 0 -or $allowedOrigins -notcontains $originUrl) {
        throw "The existing AppIsolation folder has an unexpected Git origin ('$originUrl'). Move it aside or clone the official repository into a new folder."
    }

    $localChanges = (& git -C $repo status --porcelain --untracked-files=normal 2>&1 | Out-String).Trim()
    if ($LASTEXITCODE -ne 0) { throw 'Could not inspect the existing repository status.' }
    if ($localChanges) {
        throw 'The existing AppIsolation repository has local changes. Commit or stash them before running the updater; no files were changed.'
    }

    git -C $repo fetch origin
    if ($LASTEXITCODE -ne 0) { throw 'Git fetch failed.' }
    git -C $repo checkout feature/process-inventory-0.2.0
    if ($LASTEXITCODE -ne 0) { throw 'Checkout failed.' }
    git -C $repo pull --ff-only origin feature/process-inventory-0.2.0
    if ($LASTEXITCODE -ne 0) { throw 'Fast-forward update failed.' }
} elseif (Test-Path -LiteralPath $repo) {
    throw "The folder '$repo' already exists but is not a Git clone. Move it aside before installation."
} else {
    git clone --branch feature/process-inventory-0.2.0 --single-branch https://github.com/Resetpon/AppIsolation.git $repo
    if ($LASTEXITCODE -ne 0) { throw 'Git clone failed.' }
}
Set-Location $repo
.\scripts\setup-windows.ps1
```

The installer validates Windows 11 x64 and 64-bit PowerShell, installs or upgrades LLVM (Clang 16+ and lld-link), Visual Studio Build Tools with the C++ workload, Windows 11 SDK 26100 and the MSVC x64 compiler, then installs Blood 0.0.28, runs checks and builds `dist\AppIsolation.exe`. It adds the SDK to an existing Visual Studio installation when it is missing. After cloning the repository, you can also double-click `INSTALL_WINDOWS.bat`; it delegates to the same setup script. Visual Studio Installer may request UAC elevation.

Afterward, run the native process-observation smoke tests from a **normal, non-elevated** PowerShell session:

```powershell
cd $HOME\AppIsolation
.\scripts\test-process-snapshot-source.ps1
.\scripts\test-wmi-process-source.ps1
.\scripts\collect-support-bundle.ps1
```

The Toolhelp polling test launches a child process, checks inferred start/stop events for its exact PID, reports sampling and queue counters, and saves `diagnostics\\process-snapshot-smoke.json`. It refuses an elevated session and makes no system security changes. The WMI test is independent and may report Access Denied on systems where the current account cannot subscribe.

Attach the generated `diagnostics\AppIsolation-support-*.zip` to a ChatGPT message for diagnostics. It contains tool versions, Git revision/status, the build log and WMI/Toolhelp JSON results. It does not grant ChatGPT direct access to the computer.

## Principles

- One free Open Source edition.
- Local-first; no mandatory account, cloud or telemetry upload.
- Least privilege; no administrator requirement unless a later feature genuinely needs it.
- No kernel driver in the initial architecture.
- No automatic destructive actions.
- Enforcement requires threat model, tests, fail-safe defaults and rollback.

## License

GPL-3.0-or-later. See LICENSE.
