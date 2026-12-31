# Event collection architecture

Status: design specification for the next observation milestone. This document describes planned behavior; it does not claim that the collectors or event pipeline are implemented.

## 1. Current baseline

The 0.3.2-dev application currently:

- Takes a bounded Toolhelp32 process snapshot on explicit user refresh.
- Attempts to capture process creation FILETIME while collecting each retained process row.
- Infers process start/exit deltas by comparing successful snapshots. These are refresh-detection events, not real-time events.
- Counts established IPv4 TCP connections by owner PID using a separate IP Helper query.
- Keeps at most 512 process rows and 512 process-history records in the UI state.
- Evaluates policy previews without intercepting or enforcing operations.

The current `ProcessEvent` structure is process-specific. It must not silently become a generic file/registry/network event structure by adding ambiguous fields. A separate normalized observation model is required.

## 2. Goals and non-goals

### Goals

1. Provide one bounded ingestion path for events from independently failing Windows providers.
2. Preserve source identity, timestamps, process-instance identity and collection-quality information.
3. Make loss, truncation, unsupported events and attribution failures visible.
4. Feed the same normalized records to Activity, local history and policy dry-run.
5. Keep collection local, read-only and least-privileged.
6. Allow individual collectors to be disabled and restarted without stopping the UI.

### Non-goals for the first implementation

- Guaranteeing visibility of every file or registry operation.
- Blocking, prompting for, or modifying any application operation.
- Installing a kernel driver, minifilter, callout driver, injecting DLLs or hooking third-party processes.
- Collecting command lines, file contents, registry value contents or packet payloads by default.
- Treating a missing event as proof that an operation did not happen.

## 3. Pipeline

The intended data path is:

```text
Windows provider
    -> source adapter
    -> bounded native ingress queue
    -> normalization and validation
    -> process-instance correlation
    -> bounded event store
    -> Activity UI / export / policy dry-run
```

Each adapter owns provider-specific parsing and translates supported records into the normalized contract. Adapters must not call UI code, mutate policy settings or perform enforcement.

The queue must be bounded by both record count and retained bytes. Producers must never wait for UI rendering or disk I/O. When full, the adapter drops the newest event (unless a source-specific documented policy is safer), increments a per-source drop counter and continues. The application must expose dropped counts and provider buffer-loss indicators. Silent loss is prohibited.

Batch transfer from native code to Blood should use a fixed maximum batch size. The UI consumes batches on its normal event/update path; it must not poll at a high frequency. A collector failure is isolated to that source and reported as degraded coverage.

## 4. Normalized event contract

Use a versioned record with typed fields. Avoid a free-form map as the primary schema.

Required common fields:

| Field | Meaning |
|---|---|
| schema_version | Version of the normalized record contract |
| source | Provider/adapter identifier |
| source_event_id | Provider event identifier, when available |
| source_sequence | Monotonic sequence within one adapter session |
| observed_utc | UTC wall-clock time for display |
| observed_qpc | Monotonic performance-counter value for ordering/duration |
| kind | Closed event-kind enum |
| pid | Process ID, or zero when unavailable |
| process_creation_time_100ns | Process creation FILETIME, or zero when unavailable |
| parent_pid | Parent PID when the source provides it |
| attribution | Verified, best-effort, unavailable or ambiguous |
| flags | Truncated, late, duplicate, source-loss or partial-data flags |

The typed payload is selected by `kind`:

- Process: image path/basename where permitted, parent relationship and lifecycle action.
- File: normalized path, operation class and result when provided by the source. Never include file contents.
- Registry: key path, operation class and result when provided. Never include value data by default.
- Network: protocol, local/remote endpoint and connection state only when collected by a supported provider. Do not imply packet inspection.

A payload field that a provider does not supply remains explicitly unavailable; it must not be synthesized as an empty string that looks like a known value.

## 5. Process identity and correlation

PID alone is not a durable identity. The preferred key is:

`(pid, process_creation_time_100ns)`

A process event with a creation timestamp can be correlated to the matching process instance. If the timestamp is absent, mark attribution best-effort. If two candidate instances could match, mark it ambiguous and do not attach the event to either profile.

The existing exact executable path + on-disk SHA-256 profile key remains a policy-profile key, not proof of the bytes mapped into a process. Correlation must not upgrade it into a cryptographic process identity.

Handle out-of-order events by retaining a small, bounded correlation window. Late arrivals remain in history with a late flag; they must not rewrite an already displayed decision as if the event had arrived on time. A process exit closes the correlation window for that instance. PID reuse creates a new instance.

## 6. Provider strategy and coverage

### Process lifecycle

Prototype an ETW-backed process lifecycle adapter first. Keep the existing manual snapshot as a reconciliation/fallback mechanism. Compare ETW start/stop observations with periodic or user-triggered snapshots only as a consistency check; do not present snapshot differences as exact event times.

The adapter must report session start/stop failures, lost buffers, malformed records and unsupported event versions. ETW absence or loss means reduced coverage, not zero activity.

### File activity

Investigate documented ETW file-I/O events for supported Windows versions and the exact operations they expose. Begin with a small allowlisted set of metadata-only event classes. Do not claim complete file-access monitoring.

`ReadDirectoryChangesW` can report changes in watched directories, but it does not provide a complete per-process audit trail and does not report every read/open. It may be useful as a directory-change fallback only; it must not be labelled as application file-access monitoring.

If a future requirement demands reliable attribution of every file open/read/write, stop and perform a separate minifilter threat model and privilege review. That is not part of this milestone and does not justify a driver now.

### Registry activity

Investigate documented ETW registry events and their supported operation metadata. Do not assume that registry change notifications identify the writing process. Key-notification APIs can signal that a watched key changed, but by themselves do not establish which process performed the change.

Start with metadata-only event classes and explicit coverage notes. Do not collect registry value contents by default.

### Network activity

Retain the current IP Helper snapshot as a low-cost baseline. A future event source may add connection lifecycle records, but its coverage, privilege requirements and Windows-version support must be demonstrated before it replaces or extends the baseline. No packet capture is planned.

## 7. Resource and privacy limits

Initial engineering limits (subject to measurement and tests):

- Native ingress queue: maximum 4,096 records and 8 MiB, whichever is reached first.
- Transfer batch: maximum 256 records.
- In-memory UI history: maximum 2,048 normalized events.
- Maximum retained path length: 32,768 UTF-16 code units; reject or explicitly truncate with a flag.
- No command lines, file contents, registry value data or packet payloads in the default profile.
- No event upload, remote telemetry or mandatory account.

Limits must be centralized constants, not duplicated across adapters. Track queue high-water mark, dropped records, provider loss and parse failures per source. Benchmark idle CPU, memory and event-heavy workloads on Windows 11 before enabling collectors by default.

## 8. Policy dry-run boundary

Only normalized events with a supported kind may be passed to the pure policy evaluator. The dry-run output must include:

- the rule/profile selected and why it matched;
- the observed operation and source;
- process attribution quality;
- the proposed Observe / Ask / Block result;
- an explicit statement that no operation was intercepted or changed.

Unknown event kinds, incomplete payloads, ambiguous process attribution and source-loss windows must produce an informational/unknown result, never a Block action. Dry-run is an explanation tool, not a security boundary.

## 9. Failure handling and lifecycle

Each source has an independent lifecycle: Disabled, Starting, Running, Degraded, Stopping or Failed. Stop must be idempotent. Shutdown must stop providers, drain only a bounded amount of queued data, report any remaining loss and release handles.

A provider restart creates a new adapter-session identifier and resets its source sequence. Do not merge sequence numbers across sessions. Native callbacks must not retain pointers into Blood-owned memory after a call returns.

No collector may request elevation just to improve its coverage. If a provider requires privileges unavailable to the current process, show it as unavailable and continue with other sources.

## 10. Required tests before implementation is considered complete

### Normalization and queue

- Known event versions and unknown versions.
- Invalid lengths, invalid UTF-16 and missing optional fields.
- Queue full by record count and by byte budget.
- Per-source drop counters and provider-loss flags.
- Batch boundaries, empty batches and shutdown with queued records.
- One failed adapter while other adapters continue.

### Identity and ordering

- PID reuse with distinct creation timestamps.
- Missing creation timestamp and ambiguous attribution.
- Start/operation/exit arriving out of order.
- Duplicate source event IDs and sequence reset after provider restart.
- Events outside the correlation window.

### Privacy and policy

- No command line or payload data in default serialized records.
- Path truncation is visible.
- Unknown/incomplete events never become Block.
- Dry-run does not call mutating Windows APIs or change policy settings.

### Windows validation

- Verify provider registration and teardown on supported Windows 11 builds.
- Measure idle and event-heavy CPU/memory.
- Verify behavior under standard-user permissions.
- Exercise ETW buffer loss and provider restart.
- Verify application exit while events are arriving.
- Document observed coverage and blind spots for each Windows build tested.

Portable shims can validate normalization and queue logic, but they cannot prove ETW provider behavior or Windows ABI correctness. Windows CI compilation is necessary but is not a substitute for live Windows 11 validation.

## 11. Implementation sequence

1. Add normalized event types, source lifecycle state and pure validation/correlation functions. Keep existing process snapshot behavior unchanged.
2. Add a bounded queue and batch ABI with portable native tests.
3. Add the process ETW adapter behind an explicit opt-in setting; compare it against snapshot reconciliation.
4. Add per-source diagnostics and a bounded Activity timeline.
5. Prototype file and registry ETW adapters separately, each with its own coverage statement and tests.
6. Connect only validated normalized records to policy dry-run.
7. Consider persistent event history only after rotation, corruption recovery, privacy controls and disk-budget tests exist.

The current release remains read-only and snapshot-based until these steps are implemented and validated.