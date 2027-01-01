# Changelog

## Unreleased — native unprivileged process snapshot worker

- Add a dedicated Toolhelp32 polling worker with an independent `PROCESS_SNAPSHOT` queue/session, 500–60,000 ms interval validation, complete-snapshot baseline handling, PID + creation-time diff reuse, source-loss flags, bounded counters and retryable joined shutdown.
- Add a Windows smoke harness that refuses an elevated token and verifies start/stop observations for an exact child PID; compile it in the canonical Windows build.
- Add `scripts/test-process-snapshot-source.ps1` to run the harness from a non-elevated PowerShell session, save its JSON result and include it in the support bundle.
- Expose explicit Activity Start/Stop controls, a dedicated bounded queue, a separate inferred-event timeline and source diagnostics; suppress manual refresh deltas while the polling worker is active to avoid duplicate-looking events.
- Drain at most 256 records per Activity Refresh and drain remaining records only after the worker has been joined. Preserve source/queue handles after stop timeout so cleanup can be retried.
- Keep real non-elevated Windows 11 runtime validation pending; CI compiles the smoke harness but does not execute it.

## Unreleased — reject incomplete process snapshots for Activity diffs

- Do not compare a Toolhelp process table when it exceeds the 512-row ABI capacity; a truncated table can omit live processes and otherwise produce false exit events.
- Preserve the last complete comparison baseline when a later refresh is truncated. If startup sees only a truncated table, show the inventory as incomplete but wait for a complete snapshot before establishing the Activity baseline.
- Add Windows setup-contract regression checks for the truncation guard and baseline preservation.

## Unreleased — ETW System Process Provider access probe

- Record the real non-elevated Windows 11 probe result: StartTraceW returned ERROR_ACCESS_DENIED (5), no session was created, and provider enable/disable/stop were not attempted. This is specific to the tested account and machine; event delivery was not tested.
- Add a one-shot Windows diagnostic that attempts a uniquely named temporary system-logger session and enables only the System Process Provider general-process keyword.
- Refuse to run from an effective Administrators token; report StartTraceW, EnableTraceEx2 enable/disable and ControlTraceW results separately.
- Stop only the session created by the probe; do not start the NT Kernel Logger, write ETL files, adjust privileges, modify groups or change ACLs/policy.
- Compile the diagnostic in the normal Windows build and document that successful control-plane access does not prove event delivery or collector correctness.

## Unreleased — WMI diagnostic precision
- Clarify that Windows 11 System Process Provider collection requires a system-logger session and additional permission checks; token group membership alone is not a capability guarantee.


- Report the exact stage of WMI preflight failure, exception types, signed/hex HRESULT and ManagementStatus when available.
- Extend Windows setup contract checks for stage-specific WMI diagnostics.
- Record the observed non-elevated Windows 11 Access Denied result without generalizing it to all Windows installations or weakening local security.

## Unreleased — Portable Blood CPU target

- Default the canonical Windows build script to Blood's `generic` CPU target when `BLOOD_CPU` is unset, avoiding host-specific instruction selection on older or less common CPUs.
- Preserve an explicitly configured `BLOOD_CPU` override and restore the process environment after the build, including on failure.
- Extend Windows setup contract tests for the default, override and environment-restoration behavior.
- Correct the PowerShell contract assertion so the literal `$null` token is checked without variable interpolation.

## Unreleased — Windows setup and diagnostic bundle

- Add a PowerShell setup script that installs Git/LLVM, the Visual C++ Build Tools workload and Windows SDK through WinGet, then installs the pinned Blood 0.0.28 toolchain and builds the application.
- Make the build script fail immediately on native command errors; run the portable native C suite on Windows only when Git Bash and `cc` are available, with Ubuntu CI as the canonical portable runner.
- Validate Windows 11 x64, 64-bit PowerShell, Clang 16+, the MSVC x64 compiler and the Windows 11 SDK 26100 (including headers and x64 libraries). Automatically add the SDK component when an existing Visual Studio installation is missing it.
- Add static PowerShell setup-contract checks, a double-click `INSTALL_WINDOWS.bat` launcher and safe repository-update guards that verify the expected origin and a clean worktree before branch changes.
- Preserve transient PATH entries when refreshing the session environment and use collision-resistant support ZIP names.
- Refresh the inherited machine/user PATH before probing existing tools, so an already-installed LLVM under `C:\Program Files\LLVM\bin` is reused instead of triggering a redundant WinGet install attempt.
- Select the correct Visual Studio C++ workload ID for the detected product: `NativeDesktop` for Community/Professional/Enterprise and `VCTools` for standalone Build Tools; verify the selected workload after modification.
- Run existing Visual Studio modifications through the matching official 2022 bootstrapper, verify its Microsoft Authenticode signature and use the bootstrapper-only `--wait` option before checking workload or SDK installation state.
- Add a redacted support ZIP containing system/tool versions, Git branch/commit/status, setup transcript and native WMI smoke-test JSON; ignore local diagnostics in Git.
- Initialize the MSVC x64 and Windows SDK environment through the Visual Studio `VsDevCmd.bat` before invoking Clang for the native WMI smoke harness, so standard PowerShell sessions receive the required CRT/SDK include and library paths.
- Extend the Windows setup contract tests to require the MSVC environment initialization before the Clang smoke build.
- Refresh the standalone build process PATH from persistent machine/user entries and the standard LLVM installation directory before resolving Clang and lld-link, so a fresh PowerShell session can find tools installed by setup.
- Extend setup contract coverage for standalone build PATH refresh.

## Unreleased — Experimental opt-in WMI process source

- Add a dedicated COM MTA worker subscribing to `Win32_ProcessStartTrace` and `Win32_ProcessStopTrace` via semisynchronous WQL queries and finite 50-ms `Next` waits.
- Add a separate `PROCESS_WMI` source/session and bounded SPSC queue; validate queue identity before starting the worker.
- Normalize provider `TIME_CREATED`, PID, optional parent PID and stop exit status into best-effort process events. Do not treat provider event time as process creation time; do not collect ProcessName or CommandLine.
- Track event count, malformed records, queue drops, queue status, Win32 errors and HRESULT. Queue-full/malformed records degrade the source rather than blocking the worker; the next accepted record is marked with `AI_EVENT_FLAG_SOURCE_LOSS`, and out-of-order provider times with `AI_EVENT_FLAG_LATE`.
- Retain a separate bounded normalized WMI history aligned with the WMI display timeline and show explicit `SOURCE LOSS` / `LATE EVENT` markers in Activity.
- Add explicit Activity Start/Stop, source state/counters, a separate WMI event timeline and final queue drain after the COM worker is joined.
- Add portable WMI normalizer tests and compile the worker in the Windows target.
- Add a native child-process smoke harness plus a non-elevated PowerShell runner; CI compiles the harness but does not execute a real WMI subscription. Non-elevated Windows 11 permissions, event completeness, loss under churn and runtime shutdown remain unverified.

## Unreleased — Normalized manual process-snapshot transfer\n\n- Add a distinct `PROCESS_SNAPSHOT` source so manually inferred process deltas are never labelled as ETW.\n- Capture numeric UTC FILETIME and QPC timestamps alongside the existing formatted detection-time string in the process-diff ABI.\n- Convert successful process-start/exit snapshot deltas to normalized version-1 headers in Blood, transfer them through the C-owned queue, drain in batches of at most 256 and retain a separate bounded normalized-event history.
- Leave `source_event_id` at zero for manual snapshot deltas because there is no provider-generated event identifier; retain the local monotonic `source_sequence` for ordering.\n- Keep the existing process-specific Activity history for image names and human-readable timestamps; expose normalized transfer totals and bridge errors separately.\n- Add source validation and correlation coverage for the manual snapshot source.\n\n## Unreleased — Opaque Blood/native event pipeline bridge

- Add a C-owned opaque handle API for queue creation, validated event push, ordered batch dequeue, metrics and destruction.
- Keep C11 atomics, queue pointers and allocations inside the native layer; expose only a 64-bit process-local token and fixed-layout event/metrics buffers to Blood.
- Cap active contexts at four, reject stale handles, require lock-free handle lookup atomics and require producer/consumer shutdown before destroy.
- Add Blood `@repr(C)` declarations and FFI symbol declarations; the bridge is now used for normalized manual process-snapshot deltas, but no live provider is connected.
- Add portable bridge tests for create/round-trip/batch-pop/metrics/context limits/stale handles, invalid source values, UTF-16 payload retry and queue-metrics ABI size.
- Move the 200,000-record pthread stress test through the opaque handle API to exercise concurrent push, batch-pop and metrics lookup via the public bridge.

## Unreleased — WMI process notification feasibility probe
- Add an Activity-page source-coverage matrix that explicitly distinguishes working manual snapshots, a manual WMI diagnostic and event providers that are not connected.

- Add a PowerShell 5.1 diagnostic for read-only WMI process-start and process-stop subscriptions; it launches a short-lived child and verifies returned events by PID.
- Emit structured JSON with subscription results, event metadata, current identity and an administrator-role hint.
- Stop and dispose watchers and the test process; do not elevate or change privileges, groups, services, registry settings or local policy.
- Add Windows CI parsing for every project PowerShell script. A user-run non-elevated Windows 11 diagnostic was denied at subscription startup; record this as a machine/account-specific negative result, not a universal platform limitation.

## Unreleased — Per-source lifecycle state machine

- Add a portable native state machine for Disabled, Starting, Running, Degraded, Stopping and Failed source states.
- Guard invalid transitions, make stop idempotent, preserve errors through stopping and assign a new generation to each accepted start attempt. A failed source must pass through stop/cleanup before it can restart.
- Add strict-warning C tests for startup/shutdown, degraded recovery, failure/restart, invalid transitions and counter exhaustion.
- Include the lifecycle module in the Windows target. It remains a controller-thread-owned state primitive and does not own provider handles or collect events.

## Unreleased — Event queue, process correlation and ETW permission diagnostics

- Add a read-only Windows token-membership probe for Administrators, Performance Log Users, LocalSystem, LocalService and NetworkService.
- Expose potential access hints for standard ETW sessions and the NT Kernel Logger without starting either session.
- Add portable shim tests for membership mapping, access-hint decisions, API failures and partial-output clearing.
- Link the probe into the Windows target and show its result on the About page with explicit limitations.
- Do not request elevation, adjust token privileges, modify local groups, install services or change local security policy.

## Unreleased — Event queue and process correlation foundation

- Add a pure-C process-event correlation helper that validates normalized event header/source-kind pairing and requires exact PID + creation FILETIME equality for verified attribution.
- Reject conflicting creation times as PID reuse, mark PID-only or incomplete-identity matches best-effort, and refuse duplicate-PID ambiguity.
- Add portable regression tests for exact matches, PID reuse, missing identity, missing/zero PID, duplicate PID and invalid arguments.
- Add a bounded batch-dequeue ABI that returns ordered event headers and concatenated payloads, preserving the first non-fitting event for retry.
- Test batch ordering, event-capacity limits, payload concatenation, partial results and retry behavior.
- Add an Ubuntu pthread stress test for one-producer/one-consumer ordering and concurrent metrics reads over 200,000 records.
- Clamp approximate concurrent occupancy metrics to queue capacity to avoid impossible values during producer/consumer churn.
- Document ETW access restrictions and a standard-user WMI feasibility path; do not elevate, alter group membership or install a service automatically.
- Keep correlation separate from the Blood application until bounded event transfer and lifecycle handling are implemented.

## Bounded event queue foundation

- Add a versioned, fixed-width, pointer-free native observation header for process, file, registry and network event kinds.
- Validate source/session identity, monotonically increasing per-session sequence numbers, typed payloads, UTF-16LE paths and network endpoint payloads before enqueue.
- Add a caller-allocated, allocation-free SPSC ring queue bounded to 4,096 records, 8 MiB of retained bytes and 64 KiB per-event payload.
- Drop newest records on capacity exhaustion and expose queued counts/bytes, dropped/invalid/duplicate-sequence counters and high-water marks.
- Reject queue initialization on targets where the required 64-bit atomics are not lock-free, preserving the nonblocking SPSC contract.
- Add portable C regression coverage for payload validation, count/byte limits, ring wraparound, buffer-too-small retry and source/session mismatch.
- Compile the queue, correlation helper and bridge as part of the Windows target. Blood uses the bridge for manual process-snapshot deltas; no ETW/WMI adapters or policy enforcement are added.

## 0.3.2-dev — Durable local settings and recovery

- Persist global policy defaults and up to 128 application profiles under the current user's local application-data directory.
- Use a bounded 1 MiB no-follow regular-file JSON read and schema-version/profile-identity validation.
- Write settings atomically and durably through the Blood filesystem service.
- Rotate only a validated primary file into the last-known-good backup; abort the primary save if backup rotation fails.
- Recover from a validated backup without modifying source files; reject unsupported schemas and malformed/duplicate profiles.
- Save immediately after policy/profile changes and expose load/save/recovery status in Rules.
- Add JSON round-trip, schema/hash/duplicate validation and MemFs backup-recovery regression tests.

## 0.3.1-dev — Session-only application policy profiles

- Add up to 128 in-memory application policy profiles.
- Match profiles by exact executable path and SHA-256 calculated for the file on disk; do not use the volatile PID as identity.
- Create or open a profile only after a successful Process Inspector and file hash result.
- Seed new application profiles from the current global defaults; keep later profile edits separate.
- Allow switching between global defaults and selected application profiles in the Rules page.
- Add tests for exact path + digest matching and document that the digest does not identify bytes already loaded in process memory.
- Keep settings session-only with no enforcement, event interception or persistent storage.

## 0.3.0-dev — Interactive policy preview

- Connect the existing policy evaluator to the Rules page.
- Add global session-only Observe / Ask / Block previews for file reads, file writes, registry changes, network connections and child-process starts.
- Add independent preview toggles and restore-to-defaults behavior.
- Make network Allow and Block choices mutually exclusive in the UI; retain evaluator-level Block precedence.
- State clearly that settings reset on exit and do not issue prompts, intercept events or enforce Windows controls.
- Expand policy tests for read-observation changes, network modes and independent action blocks.

## 0.2.6-dev — Snapshot-derived process activity history

- Add a bounded native process snapshot comparator that infers starts, exits and PID-reuse exit/start pairs across two successful snapshots.
- Use process creation FILETIME when available and executable-basename consistency as secondary evidence; avoid claiming an identity change when timestamps are unavailable and the basename is unchanged.
- Stamp detected events with UTC comparison time, explicitly not the exact process start or exit time.
- Add a 512-record in-memory Activity history in Blood and retain the previous successful snapshot after a failed refresh.
- Bound native event output to 1,024 records per comparison and expose truncation counts.
- Add portable tests for starts, exits, PID reuse, PID zero, fallback limitations, duplicate IDs, truncation and timestamp-format failures.
- Document that this is manual snapshot-delta analysis, not real-time ETW, and misses processes that start and exit between refreshes.

## 0.2.5-dev — Authenticode signer metadata

- Dynamically resolve WinTrust provider helper APIs after a successful local Authenticode trust result.
- Display the signing certificate subject and issuer display names and the certificate SHA-256 thumbprint.
- Display a UTC signing timestamp only when WinTrust exposes a timestamp countersigner; never substitute inspection time.
- Keep signer metadata best-effort and separate from the independent signature trust result; preserve partial/unavailable states and errors.
- Link Crypt32 for certificate name and certificate-property APIs.
- Add API-shim coverage for signer metadata, thumbprint encoding, timestamp formatting and missing/partial provider data.
- Document that WTHelper APIs have no import library and may change; catalog signatures remain future work.

## 0.2.4-dev — Per-process IPv4 TCP ownership counts

- Add an IPv4 owner-PID TCP-table query that maps ESTABLISHED connection counts to retained process rows.
- Keep an overall established-connection total, including connections owned by processes outside the displayed 512-row set.
- Bound TCP-table allocation to 32 MiB and validate the actual byte count returned by IP Helper, rejecting truncated or malformed tables; report query/allocation errors without failing process enumeration.
- Replace repeated linear PID scans with a fixed 1,024-bucket lookup table for bounded, predictable aggregation.
- Refresh network counts alongside the manual process snapshot and show them per application in the Blood UI.
- Document that process and TCP table queries are not atomic and can briefly disagree during process churn or PID reuse.
- Add portable tests for PID mapping, hash collisions, overall totals, absent PIDs and query/allocation failures.
- This is IPv4 ESTABLISHED TCP inventory only; it does not inspect UDP, IPv6, packet contents or connection history.

## 0.2.3-dev — File hash and Authenticode trust inspection

- Add an on-demand SHA-256 file inspection module using Windows CNG BCrypt and bounded 64 KiB reads.
- Evaluate Authenticode trust through WinVerifyTrust using the same open file handle used for hashing.
- Distinguish trusted, unsigned and not-trusted/unverifiable signature results and preserve the raw WinTrust status.
- Disable online certificate retrieval and revocation checking; show this limitation in the UI and security model.
- Extend the Blood Process Inspector with file size, SHA-256, signature state and low-level error details.
- Count hashed bytes and reject a result when the file size changes during reading; explicitly rewind the same handle before WinTrust verification.
- Add portable API-shim tests for chunking, file-size changes, seek failure, result mapping and cleanup. These do not replace Windows CNG/trust-store validation.
- Keep publisher-name and certificate-detail extraction as follow-up work.

## 0.1.0-dev — Initial development snapshot

- Added Blood package and native UI dashboard shell.
- Added read-only Win32 process count and established IPv4 TCP count.
- Added deterministic policy evaluator and unit tests.
- Added Windows build script, GitHub Actions and project governance documents.

## 0.1.1-dev — UI navigation and native bridge tests

- Added About / License page, Overview, Applications, Activity and Rules navigation.
- Added explicit unimplemented-feature disclosures.
- Added portable C tests for Win32 process/TCP probe success and error paths.
- Split CI into portable native tests and Windows Blood build.

## 0.2.0-dev — Bounded process inventory

- Added a fixed-layout C ABI record for a read-only Toolhelp32 snapshot.
- Added PID, parent PID, thread count, base priority and UTF-16 executable basename to Applications.
- Added explicit manual refresh; no background polling.
- Capped retained process rows at 512 and exposed truncation/error states.
- Expanded native tests for capacity, field copying, UTF-16 preservation and enumeration errors.
- Updated security model and roadmap to distinguish basename from verified identity.

This remains a read-only snapshot, not continuous process monitoring. Full paths, signer data, hashes, lifecycle events, isolation and enforcement are not implemented.

## 0.2.2-dev — Snapshot-time process identity baseline

- Capture process creation FILETIME during refresh when PROCESS_QUERY_LIMITED_INFORMATION is available.
- Preserve an explicit unavailable status and Win32 error when Windows denies or cannot provide the baseline.
- Recheck creation time during inspection and report a PID-instance mismatch if it changed.
- Retain basename matching as a fallback when no refresh-time baseline is available.
- Expand portable tests for identity capture, access denial, timestamp mismatch and no-baseline fallback.
- Document the remaining Toolhelp enumeration-to-open race; this is not a cryptographic process identity.

## 0.2.1-dev — On-demand Process Inspector

- Added full executable path inspection for a selected PID.
- Uses PROCESS_QUERY_LIMITED_INFORMATION; does not read or modify process memory.
- Captures process creation FILETIME and compares the executable basename with the original snapshot.
- Reports access-denied, path, time-query, buffer-size and basename-mismatch conditions separately.
- Updated README, including the project's ChatGPT-assisted development and Blood implementation language.
- Documented that a matching basename alone cannot eliminate same-name PID-reuse races.
