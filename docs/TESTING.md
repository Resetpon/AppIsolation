# Testing strategy

## Portable native bridge tests

The production bridge calls Win32 APIs. Portable tests compile the same C source against a small API shim so process snapshot copying, counting, error paths and allocation cleanup can be exercised on Linux without pretending that Linux is Windows.

Run: ./scripts/test-native.sh

The process-probe suite covers successful enumeration, count-only snapshots, capacity truncation, process-field and UTF-16 copying, snapshot-time identity capture, access denial, process-instance mismatch, basename mismatch, process snapshot diff start/exit detection, PID reuse exit/start pairs, unknown-timestamp fallback, PID zero handling, duplicate PID rejection, event-buffer truncation, formatted UTC detection time plus numeric FILETIME/QPC timestamps, IPv4 TCP owner-PID aggregation, overall counts including unknown PIDs, hash-bucket collision handling, missing process IDs, actual returned table-byte-count validation and truncated-response rejection, IP Helper errors, allocation failure and handle cleanup. These tests do not model an atomic process/network snapshot or guarantee consistent ownership during rapid process churn.

The file-identity suite uses API shims to cover bounded 64 KiB reads, empty and multi-chunk files, SHA-256 hex formatting, signed/unsigned/untrusted result mapping, signer subject/issuer extraction, certificate SHA-256 thumbprint formatting, timestamp countersigner formatting, missing helper/API handling, partial metadata and invalid arguments, file-open and size failures, CNG initialization/hash failures, read failures, short/growing file detection, explicit file-pointer rewind, signature verification blocked on seek failure, WinTrust state closure and heap/file-handle cleanup. The shims supply a deterministic file digest, mock WinTrust provider state, mock certificate contexts and a fixed timestamp; they test metadata plumbing and formatting, not real BCrypt digest computation, the Windows certificate trust store or the availability/layout of WTHelper APIs on Windows.

The observed-event queue suite compiles without the Win32 shim. It covers:

- Fixed-layout schema and source/session/kind/payload validation.
- Process, file-path and network payload variants.
- UTF-16LE length, embedded-NUL and surrogate-pair validation.
- Monotonic per-session source sequences and duplicate/regressed sequence rejection.
- Record-count and byte-capacity limits, drop counters and recovery after the consumer frees space.
- Caller-buffer-too-small behavior without dequeueing the record.
- Byte-ring wraparound across both event headers and variable payloads.
- Queue occupancy and high-water metrics.
- Invalid initialization, unsupported schema, unknown flags and source/session mismatch.
- Batch dequeue ordering, event-capacity boundaries, concatenated payload layout, partial-batch buffer exhaustion and retry without losing the first non-fitting event.

The separate concurrency suite runs on Ubuntu CI with pthreads and exercises the opaque event-pipeline API with one producer and one consumer over 200,000 records while reading metrics concurrently. It validates ordered records, per-batch counts, capacity bounds and clean teardown after both threads join. It is not a test of concurrent destruction, which is explicitly forbidden by the API contract.

The queue is a caller-allocated, allocation-free SPSC primitive: exactly one producer and one consumer must use a queue, and a separate queue is required for each source/session. Initialization checks that the target provides lock-free 64-bit atomics and rejects unsupported targets. The portable suite validates deterministic queue behavior but does not establish Windows ETW callback behavior or end-to-end integration with Blood. A separate Linux pthread stress test runs one producer and one consumer through 200,000 ordered records while sampling occupancy metrics; it checks data integrity, order and capacity bounds, but is not a substitute for Windows concurrency testing or a formal memory-model proof.

The process-event correlation suite compiles without the Win32 shim. It covers supported source/kind pairing, common event-header validation, exact PID + creation-time matches, PID reuse rejection, missing/zero PID, duplicate-PID ambiguity and best-effort attribution when either identity timestamp is unavailable. It does not test a time-window cache, out-of-order lifecycle reconciliation or live provider data because those components do not exist yet. Manual process-snapshot deltas now use the native queue bridge, but this correlator is still not called by Blood. Best-effort matches must not be treated as durable application identity.

The opaque event-pipeline bridge suite compiles with the native event queue and without the Win32 shim. It covers argument validation, the Process Snapshot source, context limits, creation/destruction, event round-trip through batch dequeue, queue metrics, payload-buffer-too-small retry and rejection of stale handles after destroy. It also checks the public queue-metrics ABI size. The bridge registry uses lock-free atomics for handle lookup; each handle still requires one producer/consumer pair, and destroy is valid only after both have stopped. A separate Windows Blood build verifies the `@repr(C)` FFI declarations and the manual snapshot-delta transfer function compiles. No live provider is involved in that transfer test. Blood counts actual successful `pop_batch` calls separately from snapshot comparison sessions and rejects unsupported process-event kinds.

The source-lifecycle suite compiles without the Win32 shim. It covers initialization, valid and invalid transitions, idempotent stop, degraded-state recovery, failure and restart, generation increments, error clearing and counter-exhaustion guards. The lifecycle helper is controller-thread-owned and is not safe for concurrent mutation; it does not start or stop an operating-system provider. It is a state-machine primitive only, not a collector.

The ETW access-probe suite compiles against the Win32 shim and tests read-only membership mapping for Administrators, Performance Log Users, LocalSystem, LocalService and NetworkService. It verifies the standard-session and NT Kernel Logger eligibility hints, invalid arguments and failure handling with cleared partial outputs. The tests mock CreateWellKnownSid and CheckTokenMembership; they do not prove real machine policy, provider ACLs or that a particular ETW session will start.

The WMI source normalizer at `native/wmi_process_event.c` has portable C tests for start/stop records, provider timestamps, missing optional fields, partial flags, exit status, invalid IDs and output clearing. The native event-queue suite verifies that `SOURCE_LOSS` and `LATE` flags survive queue round trips. Blood maintains parallel bounded normalized/display WMI histories and renders the two delivery-integrity flags in the Activity timeline. The COM source worker in `native/wmi_process_source.c` is included in the Windows target; CI verifies it compiles and the Blood Activity FFI/Start/Stop path passes Blood checks/build. This is compile-time validation only: CI does not start a real WMI subscription or prove standard-user permissions, event completeness, queue-loss behavior under churn or COM shutdown on an actual Windows 11 account. The dedicated child-process smoke harness is compiled in the Windows build job but is not executed automatically. The complete Windows dependency installer is `scripts/setup-windows.ps1`; it runs this build script after installing the pinned toolchain and generates a support bundle via `scripts/collect-support-bundle.ps1`. `INSTALL_WINDOWS.bat` is a double-click wrapper around that canonical installer; it does not duplicate setup logic.

The WMI feasibility probe at `scripts/probe-wmi-process-events.ps1` is a manual Windows PowerShell 5.1 diagnostic. It reports the failing stage, exception types, HRESULT and ManagementStatus when available. Run it from a non-elevated console with:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\scripts\probe-wmi-process-events.ps1
```

It checks subscription startup and process start/stop records for one short-lived child process, then stops and disposes both watchers. The output includes the current identity, whether the token is in the Administrators role, the sample PID and a JSON result. It does not elevate or modify system configuration. A user-run test on a real non-elevated Windows 11 account failed at the first subscription with ManagementStatus=AccessDenied. This is a negative result for that account and machine, not a universal Windows limitation. A passing run on an account where subscription is authorized is still required before marking WMI feasibility verified.


For an end-to-end check of the actual native WMI worker (rather than the .NET WMI probe), use a **non-elevated** Windows PowerShell 5.1 console:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\scripts\test-wmi-process-source.ps1
```

The script verifies the effective token is not in the Administrators role, compiles `tests/windows/wmi_process_source_smoke_test.c` with Clang and the Windows SDK, starts the real native worker, launches a burst of 12 short-lived `cmd.exe` children in parallel, drains the WMI queue and checks start/stop records for every exact PID. It reports created/naturally-exited children, start/stop event totals, per-PID results, source state, HRESULT/Win32 error, malformed count and queue-loss/duplicate counters. It does not elevate or change local configuration. The harness is compiled in CI but is deliberately not run there; a successful non-elevated local run is still required.

For an end-to-end check of the Toolhelp polling worker, use a **normal, non-elevated** Windows PowerShell 5.1 console:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\\scripts\\test-process-snapshot-source.ps1
```

The runner builds `ProcessSnapshotSourceSmokeTest.exe`, refuses an effective Administrators token, waits for a complete baseline, starts a child process that remains alive across polling intervals, and checks inferred start/stop records for the exact child PID. It reports complete/missed samples, inferred events, queue drops, queue status and worker shutdown. The result is saved to `diagnostics\\process-snapshot-smoke.json` and included by `scripts/collect-support-bundle.ps1`. The harness is compiled in CI but is not executed there; only a user-run non-elevated Windows 11 result verifies actual Toolhelp behavior and cleanup.

The ETW research document records the Windows session-control permission boundary and both manual WMI and ETW feasibility results. A real non-elevated Windows 11 run of the one-shot System Process Provider probe failed at StartTraceW with Win32 error 5 (ERROR_ACCESS_DENIED); no session was created, so provider enable/disable and event delivery were not tested. This is a negative control-plane result for that account and machine, not a universal restriction on ETW or all providers. The application ETW probe only inspects current-token SID membership: it does not elevate, adjust privileges, modify groups, install a service or start an ETW session. An experimental WMI worker is implemented separately and starts only when the user explicitly selects Start in Activity; a user-run attempt was denied at subscription startup on the same machine, while successful delivery and lifecycle behavior on an authorized account remain unverified.

The shim does not validate the Windows SDK ABI, Windows linker behavior or live Windows runtime behavior.

## Observed WMI runtime validation

A non-elevated Windows 11 user run executed both manual WMI diagnostics:

- scripts/probe-wmi-process-events.ps1 failed at the first ManagementEventWatcher.Start() call for Win32_ProcessStartTrace; both subscription flags remained false and no child process was created.
- scripts/test-wmi-process-source.ps1 compiled the native harness, then the native worker failed with HRESULT 0x80041003 (WBEM_E_ACCESS_DENIED). It created zero children and observed zero events.
- These results establish that WMI process-event subscriptions were denied for that account on that machine. They do not prove a universal Windows 11 restriction or identify the exact WMI security descriptor responsible.
- The native worker's compile and Blood integration remain build-verified, not runtime-verified. WMI must stay experimental and unavailable on this machine; manual Toolhelp snapshots remain usable.

The .NET preflight now emits failure_stage, exception types, HRESULT in signed and hexadecimal form, and ManagementStatus where available. This narrows future diagnosis without changing privileges or machine configuration.

## Windows integration checks

Before the Blood checks and build, the Windows script runs `scripts/test-powershell.ps1`, which parses every `scripts/*.ps1` file with the PowerShell language parser, and `scripts/test-setup-contract.ps1`, which checks the pinned compiler, WinGet package IDs, Windows 11 SDK/MSVC requirements, fail-fast build steps, non-elevated WMI guard, README bootstrap instructions and diagnostic privacy/redaction expectations. These are syntax and source-contract checks: they verify the bootstrap refuses unexpected Git origins and dirty worktrees, and that the batch launcher delegates to the canonical setup script. They do not execute the dependency installation sequence or validate WMI permissions.

The Windows GitHub Actions job installs Blood and runs blood check, blood test, blood lint and blood build --dev appisolation.main -o dist\\AppIsolation.exe.

The canonical `scripts/build.ps1` sets `BLOOD_CPU=generic` for its own process when the variable is unset, then restores the previous environment in a `finally` block. An explicit caller-provided value is preserved. This keeps local Windows builds and the Windows CI job on the same portable default without changing the user's persistent environment.

A successful workflow is required before treating a commit as build-verified. Static review and portable C tests are not substitutes for this job.

## Local settings persistence

The Blood test suite also exercises the typed settings codec and in-memory filesystem path used by the application:

- JSON round-trip of global policy and per-application profiles.
- Schema-version, SHA-256 format, profile-count and duplicate-identity validation.
- Saving a valid primary file and rotating the previous validated contents to the backup.
- Recovery from a valid backup when the primary file is malformed.
- Saving recovered values without rotating corrupt primary bytes over the known-good backup.
- Returning to safe defaults when both primary and backup are invalid, without deleting either source file.

The settings reader is bounded to 1 MiB and rejects non-regular files and final-component symlinks. These are unit-level MemFs tests; they do not replace a separate runtime test on a real Windows user profile directory.

## ETW System Process Provider access probe

The one-shot probe is compiled by `scripts/build.ps1` and can be run manually from a **non-elevated** Windows PowerShell session after the build:

```powershell
.\dist\EtwSystemProcessProviderProbe.exe
```

It refuses to run when the effective token belongs to the local Administrators role. It creates a uniquely named, temporary real-time system-logger session, attempts to enable only the System Process Provider's general process keyword, disables the provider and stops the session. The session uses two 64-KiB buffers and no ETL file. If `StartTraceW` fails, it does not attempt to stop or modify any existing session. It reports the Win32 status returned by each operation. No privilege, group, ACL, service, registry or policy changes are made.

This probe tests session creation and provider enable/disable control only. It does **not** open a consumer, decode records, launch a child process or verify event delivery, payload semantics, completeness, loss or sustained resource use. A successful result is not sufficient to implement or advertise an ETW collector. The runtime result must be collected on the target Windows 11 standard-user account; CI only compiles the executable.
