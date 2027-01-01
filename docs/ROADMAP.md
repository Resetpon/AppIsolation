# Roadmap

A milestone is complete only when implementation, automated tests, Windows validation and documentation are present. Implementation checkboxes do not imply Windows validation.

## 0.1.x — Read-only foundation

- [x] Blood package and native UI entry point.
- [x] Read-only process count and established IPv4 TCP count.
- [x] Pure policy evaluator and unit tests.
- [x] Navigable UI pages and portable C tests.
- [x] Verify Blood check/test/lint/build on Windows CI.

## 0.2.x — Process inventory and observation

- [x] Bounded Toolhelp32 snapshot with PID, parent PID, thread count, base priority and executable basename.
- [x] Manual refresh; no background polling.
- [x] Implement the native opt-in Toolhelp snapshot polling worker with bounded cadence, PID + creation-time diffing, dedicated queue, loss diagnostics and retryable worker shutdown; see [PROCESS_SNAPSHOT_MONITORING.md](PROCESS_SNAPSHOT_MONITORING.md).
- [x] Add a non-elevated Windows smoke harness for exact child PID start/stop observations and compile it in Windows CI.
- [x] Integrate the polling source into Activity with explicit start/stop, a separate queue/timeline, bounded batch draining, source diagnostics and manual-delta suppression while active.
- [ ] Execute the polling smoke harness on real non-elevated Windows 11 and record sampling, queue, performance and shutdown results.
- [x] On-demand full executable path and process creation time using query-only process access; basename mismatch is reported.
- [x] Capture process creation FILETIME during refresh where query access permits; verify it again during inspection.
- [ ] Investigate an atomic or event-backed process identity source to close the remaining Toolhelp-to-open race.
- [ ] Full command line collection with privacy-safe opt-in and explicit sensitive-data handling.
- [x] On-demand SHA-256 through Windows CNG for the selected executable.
- [x] On-demand WinVerifyTrust Authenticode trust evaluation on the same opened file handle; local-cache-only and no online revocation check.
- [x] Best-effort certificate subject/issuer, SHA-256 thumbprint and timestamp countersigner display for locally trusted embedded Authenticode signatures.
- [ ] Catalog-signature discovery and richer signer/certificate-chain diagnostics.
- [x] Best-effort start/exit deltas inferred by comparing consecutive successful manual process snapshots; bounded UI history of 512 events.
- [ ] Real-time lifecycle provider (for example ETW) and parent-child event correlation.
- [ ] File and registry event collector with bounded buffers.
- [x] Per-process established IPv4 TCP counts mapped by owner PID in the process snapshot (best-effort; process and TCP snapshots are not atomic).
- [ ] Per-connection endpoint display, UDP/IPv6 inventory and network activity history.
- [ ] Local per-application activity timeline, rotation and export.

### Event collection architecture

- [x] Document normalized event contract, source lifecycle, process-instance correlation, bounded ingestion, loss reporting, privacy limits and staged rollout.
- [x] Add a versioned, pointer-free native event header and typed validation for process, file, registry and network event payloads.
- [x] Add a caller-allocated SPSC ring queue bounded by 4,096 records and 8 MiB, with per-source/session sequence checks and drop/high-water counters.
- [x] Add portable C tests for event validation, UTF-16 path handling, network payloads, byte/count bounds, wraparound and retry after a too-small pop buffer.
- [x] Add native batch dequeue with ordered payload concatenation and retry-safe partial batches.
- [x] Add an Ubuntu pthread SPSC stress test covering 200,000 records and concurrent metrics reads.
- [x] Add conservative process-instance correlation against a bounded snapshot, including PID-reuse rejection, event-header validation and explicit best-effort attribution.
- [x] Document ETW session permissions, the NT Kernel Logger restriction and a WMI alternative for non-elevated users.
- [x] Add read-only current-token membership diagnostics for Administrators, Performance Log Users and service identities; no elevation or group changes.
- [x] Add a one-shot, non-elevated ETW System Process Provider access probe that creates and stops only its own temporary system-logger session; CI compiles it but does not execute it.
- [x] Add a repeatable PowerShell 5.1 preflight script for WMI process-start/stop subscriptions.
- [x] Include the native source lifecycle state machine in the Windows build and parse project PowerShell scripts in Windows CI.
- [x] Implement an opt-in WMI process start/stop worker with a dedicated COM MTA thread, bounded `Next` timeout, separate SPSC queue, status/loss counters and explicit joined shutdown.
- [x] Add a non-elevated Windows burst smoke harness that launches 12 child processes in parallel and verifies start/stop records for each PID; compile it in Windows CI.
- [x] Add a full Windows 11 x64 toolchain setup/build script with Windows 11 SDK 26100 and MSVC x64 validation, plus a redacted diagnostic support bundle.
- [x] Add Windows setup-contract regression checks for the pinned toolchain, installer requirements, fail-fast build, safe existing-repository updates, double-click launcher and diagnostic redaction.
- [x] Show source-loss and late-provider-time flags in the bounded WMI Activity timeline.
- [x] Execute the non-elevated WMI diagnostics and record subscription Access Denied on one Windows 11 account.
- [ ] Verify WMI event delivery, rapid process churn, loss and retryable shutdown on an account where subscription is authorized.
- [x] Add an opaque C-owned event-pipeline handle API, matching Blood FFI declarations and a 200,000-record concurrent bridge stress test without exposing native atomic/pointer internals.
- [x] Connect the Blood Activity flow to bounded native batch transfer for manual process-snapshot deltas (no variable payload); keep the original display history alongside the normalized records.
- [ ] Add opt-in ETW process lifecycle adapter only for already-authorized tokens, with snapshot reconciliation.
- [ ] Add independent file and registry sources with explicit coverage and privilege limitations.
- [x] Show an honest Activity-page source-coverage matrix for implemented snapshots and unimplemented providers.
- [ ] Add live per-source lifecycle diagnostics and a bounded normalized-event Activity timeline.
- [ ] Connect validated observations to policy dry-run only.

A non-elevated Windows 11 attempt of both WMI diagnostics was denied before event delivery (0x80041003, WBEM_E_ACCESS_DENIED). This is a negative result for the tested account and machine, not a universal platform limitation. The diagnostic attempt is complete; positive WMI delivery, rapid-churn completeness, queue-loss behavior and shutdown remain unverified until tested on an account where subscription is authorized. The native source-lifecycle helper is a tested state-machine primitive only; it does not own provider resources. The Toolhelp polling worker, smoke harness and Activity integration are implemented and compiled in CI, but the smoke harness has not yet been executed on real non-elevated Windows 11. The opaque queue bridge carries manual process-snapshot deltas, an opt-in Toolhelp polling worker and an experimental WMI worker's notifications into Blood; the Toolhelp worker has a separate Activity timeline and its manual-delta suppression path. ETW, file and registry event adapters remain unimplemented. The ETW token-membership diagnostic is read-only and does not start a session; a live ETW System Process Provider session has not been tested. The single-snapshot correlation helper remains a native prototype not yet used by the UI. See [EVENT_COLLECTION_ARCHITECTURE.md](EVENT_COLLECTION_ARCHITECTURE.md) and [PROCESS_ETW_SOURCE_RESEARCH.md](PROCESS_ETW_SOURCE_RESEARCH.md).

## 0.3.x — Rules and user decisions

- [x] Global Observe / Ask / Block preview for file reads, file writes, registry changes, network connections and child-process starts; preview decisions are not enforced.
- [x] Network allow/block precedence and mutually exclusive UI controls.
- [x] Explainable preview outcomes, explicit reset-to-defaults and no-enforcement disclosure.
- [x] Application profiles matched by exact executable path + on-disk SHA-256; per-profile rule assignment (maximum 128).
- [x] Persist global defaults and up to 128 application profiles in the user-local settings directory; bounded JSON, schema validation, atomic durable writes and last-known-good backup recovery.
- [ ] Schema migration framework and explicit user-facing backup/restore controls.
- [ ] Dry-run against collected events before any enforcement.

## 0.4.x — Isolation experiments

- [ ] Threat model and abuse-case review.
- [ ] AppContainer capability-profile prototype.
- [ ] Restricted-token and Job Object experiments.
- [ ] Disposable profiles, idempotent cleanup and crash/reboot recovery tests.

## 1.0 — General availability gate

- [ ] Windows compatibility matrix.
- [ ] Independent security review.
- [ ] Installer and update integrity checks.
- [ ] No known critical/high security defects.
- [ ] Documented limitations and recovery procedure.

No version will claim that applications are isolated or protected until the relevant security boundary has been independently verified.
