# Event collection architecture

Status: design specification, portable C queue/bridge, Blood transfer for manual process-snapshot deltas, experimental opt-in WMI process-start/stop adapter, and a native unprivileged Toolhelp polling worker with standalone Windows smoke harness. The polling worker is not yet exposed in Activity and has not yet passed a real Windows 11 runtime test; see [PROCESS_SNAPSHOT_MONITORING.md](PROCESS_SNAPSHOT_MONITORING.md). The WMI worker is integrated and compiles in the Windows target, but runtime access, delivery completeness and shutdown still require a non-elevated Windows 11 validation run. No ETW, file or registry provider collector is implemented.

## 1. Current baseline

The native Toolhelp polling source uses a separate `PROCESS_SNAPSHOT` queue/session, reuses the existing Toolhelp snapshot and process-diff routines, rejects over-capacity samples, preserves its last complete baseline, marks the next accepted record after a sampling/queue gap with `SOURCE_LOSS`, and supports retryable joined shutdown. A standalone Windows smoke harness checks the exact PID of a child process and refuses an elevated token. The harness is compiled in Windows CI but is not executed there. Blood Activity controls, queue draining and live Windows 11 validation remain pending.

The 0.3.2-dev application currently:

- Takes a bounded Toolhelp32 process snapshot on explicit user refresh.
- Attempts to capture process creation FILETIME while collecting each retained process row.
- Infers process start/exit deltas by comparing successful snapshots. These are refresh-detection events, not real-time events.
- Counts established IPv4 TCP connections by owner PID using a separate IP Helper query.
- Keeps at most 512 process rows and 512 process-history records in the UI state.
- Evaluates policy previews without intercepting or enforcing operations.

The current `ProcessEvent` structure remains process-specific for UI display and retains executable basename plus formatted detection time. A separate normalized observation model is used for queue transfer; the two representations are kept distinct.

The native layer defines a versioned pointer-free event header, typed payload variants and a caller-allocated SPSC byte-ring queue. A C-owned opaque-handle bridge contains all queue allocations and C11 atomics behind a 64-bit token. Blood normalizes manual process-snapshot deltas into `PROCESS_SNAPSHOT` records and drains them in batches of at most 256. The opt-in WMI adapter starts a dedicated COM MTA worker with separate start/stop subscriptions, finite 50-ms `Next` calls, a per-session source sequence and an independent `PROCESS_WMI` queue. The worker retains only PID, parent PID, provider time and stop status; it deliberately does not collect command lines, executable names or a process creation FILETIME. Queue-full and malformed records are counted and move source status to Degraded. The worker marks the next successfully queued event with `AI_EVENT_FLAG_SOURCE_LOSS` after a malformed record or rejected queue push; out-of-order provider timestamps are marked `AI_EVENT_FLAG_LATE`. Stop signals the worker, waits for COM teardown and leaves the queue alive until the UI drains remaining records and destroys it. The native source handle registry is controller-thread-owned: Start/GetStatus/Stop must be serialized on one controller thread; the worker never resolves or frees a source handle. The original manual-snapshot display history remains separate. Activity retains WMI display rows and their normalized headers in parallel bounded histories so it can visibly mark `SOURCE_LOSS` and `LATE` events without mixing WMI with manual-snapshot deltas. The WMI adapter compiles and its event normalizer is covered by portable tests. A Windows smoke harness in `tests/windows/wmi_process_source_smoke_test.c` uses the actual native worker, launches a short-lived child process and checks both lifecycle events by PID; `scripts/test-wmi-process-source.ps1` builds and runs it from a non-elevated console. Windows CI compiles this harness but does not execute it, so runtime WMI behavior on a non-elevated Windows 11 account remains unverified. A separate pure-C correlation helper is not yet called by the UI. The source lifecycle helper remains a controller-thread-owned state-machine primitive; it is not the WMI worker's resource manager. ETW, file and registry providers are not connected.

The first reported non-elevated Windows 11 runtime attempt on a user's machine was denied before process creation: the .NET preflight could not start the first process-start subscription, and the native COM worker returned 0x80041003 (WBEM_E_ACCESS_DENIED) with zero children/events. This is a machine/account-specific negative result, not a universal statement about WMI. Keep the source opt-in and preserve manual snapshots as the fallback; do not request elevation or alter WMI permissions to force it to start.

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

The native queue prototype uses one queue per source and adapter-session. It is a single-producer/single-consumer (SPSC) ring: one provider callback/worker owns push, and one application consumer owns pop. Multiple producers must never share one queue. Independent sources use independent queues so one busy or failing provider cannot consume another source's buffer budget.

Queue memory is allocated by the caller before collection starts. Push/pop perform no heap allocation and take no locks. Initialization verifies that the target's 64-bit atomics are lock-free and rejects unsupported targets rather than silently relying on a lock-backed atomic implementation. Queue initialization and reset are permitted only after both producer and consumer have stopped. The implementation uses caller-owned descriptor slots plus a caller-owned circular byte buffer; variable-size payloads can cross the end of the byte ring.

The prototype is bounded by both record count and retained bytes: maximum 4,096 records, maximum 8 MiB, and maximum 64 KiB payload per event. When full, the producer drops the newest event, increments the drop counter and continues. It exposes approximate current occupancy, high-water marks, invalid-record count and duplicate/regressed source-sequence count. Concurrent occupancy samples are clamped to configured capacity because producer and consumer cursors are read independently; high-water counters are tracked separately. The source sequence must increase strictly within a single source-session ID. Provider-reported lost-buffer counts and source lifecycle failures must be added by the future adapters; queue-level drop counts do not account for provider loss before ingestion.

The queue exposes a bounded native batch-dequeue ABI: event headers are returned in order and variable payloads are concatenated into a caller-owned buffer. If the next payload does not fit, earlier returned records are consumed and the first non-fitting record remains queued for retry. The opaque-handle bridge owns queue/context allocations inside C and exposes create, push, batch-pop, metrics and destroy operations without exposing C11 atomic or pointer-containing structs to Blood. It caps active contexts at four, rejects stale tokens, requires lock-free handle-registry atomics and requires the caller to stop/join both sides before destroy. Blood uses the bridge for manual process-snapshot deltas: each comparison receives a new source-session ID, normalized process headers are pushed in order, then drained in bounded batches and retained in memory. The Activity diagnostic counts successful dequeue calls as batches; a no-change comparison advances the source-session counter but does not claim a dequeue batch. This is a real Blood-to-native-to-Blood transfer path, but the input remains manual snapshot differences, not an ETW/WMI collector or real-time observation.

Batch transfer from native code to Blood should use a fixed maximum batch size. The UI consumes batches on its normal event/update path; it must not poll at a high frequency. A collector failure is isolated to that source and reported as degraded coverage.

## 4. Normalized event contract

Use a versioned record with typed fields. Avoid a free-form map as the primary schema.

The native prototype defines schema version 1 with a fixed-width, pointer-free header. Common fields include:

| Field | Meaning |
|---|---|
| schema_version | Version of the normalized record contract |
| source | Process ETW, file ETW, registry ETW, network or manual Process Snapshot source |
| source_session_id | Adapter-session identity; a restart creates a new session ID |
| source_event_id | Provider event identifier, or zero when unavailable (manual snapshot deltas use zero) |
| source_sequence | Strictly increasing ingestion sequence within one source session |
| observed_utc_100ns | UTC wall-clock value for display |
| observed_qpc | Monotonic performance-counter value for ordering/duration |
| kind | Closed event-kind enum |
| pid | Process ID, or zero when unavailable |
| process_creation_time_100ns | Process creation FILETIME, or zero when unavailable |
| parent_pid | Parent PID when the source provides it |
| attribution | Verified, best-effort, unavailable or ambiguous |
| flags | Truncated, late, duplicate, source-loss or partial-data flags |
| operation_status | Provider operation result/status when available |
| payload_type / payload_length | Typed payload discriminator and byte length |

The supported source values include Process ETW, File ETW, Registry ETW, Network, Process Snapshot and Process WMI. Process Snapshot is used by the manual-delta path; a future opt-in polling worker is planned to use a separate Process Snapshot session and queue; Process WMI is used by the experimental WMI worker. The ETW/file/registry/network provider categories are schema reservations only; their live collectors are not implemented. The initial payload variants are:

- **Process ETW / process snapshot:** no variable payload in the current ABI; process start/stop metadata is carried in the fixed header. `PROCESS_SNAPSHOT` identifies deltas inferred from two manual snapshots and must not be reported as ETW. Full image path remains a later privacy-reviewed addition.
- **File:** UTF-16LE path bytes without a trailing NUL, with file operation represented by the closed event-kind enum.
- **Registry:** UTF-16LE key path bytes without a trailing NUL, with registry operation represented by the closed event-kind enum. Registry value data is not collected.
- **Network:** fixed version-1 payload containing address family, protocol, state, local/remote ports and local/remote address bytes. It does not contain packets.

UTF-16 path payloads are validated for even byte length, no embedded NUL and valid surrogate pairing. Network payloads require IPv4/IPv6 family and TCP/UDP protocol identifiers. Unknown kinds, payload mismatches, unsupported schema versions, reserved bits and mismatched source/session identity are rejected before queue insertion.

A payload field that a provider does not supply remains explicitly unavailable; it must not be synthesized as an empty string that looks like a known value.

## 5. Process identity and correlation

PID alone is not a durable identity. The preferred key is:

`(pid, process_creation_time_100ns)`

The native `ai_process_correlate_event` helper now implements a conservative single-snapshot lookup. It reports a verified match only when both the event and exactly one process row contain the same non-zero creation FILETIME. A conflicting captured timestamp is reported as PID reuse and is never attached. A PID-only match, or a match where either side lacks a usable creation timestamp, is marked best-effort; callers must not use it as durable profile identity. Missing PIDs remain unavailable, and duplicate PIDs in the supplied snapshot are ambiguous. This helper does not yet retain exited instances, reconcile out-of-order events or provide a time-window cache.

The existing exact executable path + on-disk SHA-256 profile key remains a policy-profile key, not proof of the bytes mapped into a process. Correlation must not upgrade it into a cryptographic process identity.

Handle out-of-order events by retaining a small, bounded correlation window. Late arrivals remain in history with a late flag; they must not rewrite an already displayed decision as if the event had arrived on time. A process exit closes the correlation window for that instance. PID reuse creates a new instance.

The queue's source sequence is assigned by the adapter at ingestion and must increase even when provider timestamps arrive out of order. Provider event IDs are retained as metadata; the current queue does not deduplicate on provider event ID.

## 6. Provider strategy and coverage


### Unprivileged snapshot polling adapter

A periodic Toolhelp32 worker is the next candidate fallback because it does not require WMI subscriptions or ETW session-control permissions. It must reuse the existing snapshot and PID + creation-FILETIME diff routines, use a dedicated bounded `PROCESS_SNAPSHOT` SPSC queue, and keep only complete snapshots as baselines. A failed or over-capacity sample must not be interpreted as process exits. The initial proposed interval is 1,000 ms (500–60,000 ms accepted); the worker is opt-in and reports missed samples, queue drops and source state. Processes that start and exit between polls remain invisible, and the reported time is detection time rather than exact lifecycle time. This adapter is design-only until the native worker, smoke harness, Blood controls and non-elevated Windows 11 runtime validation are complete. See [PROCESS_SNAPSHOT_MONITORING.md](PROCESS_SNAPSHOT_MONITORING.md).

### Process ETW privilege feasibility

A process ETW collector is not an unconditional next step. Microsoft documents that controlling ETW sessions requires an administrator, Performance Log Users membership or specified service identities; controlling the NT Kernel Logger is restricted to administrators or LocalSystem. The NT Kernel Logger is a single shared session. Windows 11 support for enabling certain system trace providers through EnableTraceEx2 does not remove the need to create and control an authorized session.

AppIsolation must not elevate automatically, change group membership, install a service or reconfigure local security policy. A future ETW collector may run only when the current token already has the required rights. On access denied, it must report that source as unavailable/degraded and leave manual process snapshots working.

The application now includes a read-only token-membership probe and an About-page diagnostic. It checks the current effective token for Administrators, Performance Log Users, LocalSystem, LocalService and NetworkService SIDs and displays potential session eligibility. This is only a preflight hint: it does not verify provider-specific ACLs, create a session, change privileges or guarantee that StartTrace will succeed.

The Process_V2 event schema includes payload ProcessId and ParentId; process-start events may be logged in the creator's context, so the collector must not infer the child identity from EVENT_HEADER.ProcessId. Do not collect CommandLine by default. EVENT_ENABLE_PROPERTY_PROCESS_START_KEY is a promising boot-scoped identity, but its association with the subject process must be verified per event type before using it for correlation.

ProcessTrace blocks and may deliver events out of order. Any consumer must use a dedicated worker thread, preserve source sequence and timestamps separately, perform bounded parsing only in callbacks, and stop/join/close the source cleanly.

Validate the implemented opt-in Win32_ProcessStartTrace / Win32_ProcessStopTrace WMI worker as a possible standard-user alternative before committing to an ETW-only design. Do not assume its permissions or completeness; prove those on a non-elevated Windows 11 account.

See [PROCESS_ETW_SOURCE_RESEARCH.md](PROCESS_ETW_SOURCE_RESEARCH.md) for the documented event schema, access restrictions, candidate identity key, WMI alternative and go/no-go checklist.

### Process lifecycle

An opt-in WMI process-start/stop worker is now implemented. It uses a dedicated COM MTA thread, two semisynchronous WQL subscriptions and finite `IEnumWbemClassObject::Next` waits. Its output enters a dedicated `PROCESS_WMI` SPSC queue; the Activity thread drains at most 256 events per refresh and explicitly stops/joins the worker before draining the final queue and freeing it. The worker uses only fields needed for process lifecycle metadata and does not collect CommandLine or ProcessName. A real non-elevated Windows 11 attempt on one account was denied at WMI subscription startup with AccessDenied before event delivery. This is a negative result for that account and machine, not a universal platform limitation. The design remains experimental: successful delivery on an authorized account, rapid-churn completeness, queue-loss reporting and stop/restart behavior are still unverified. Separately prototype a privilege-gated ETW process lifecycle adapter only for users whose token is already authorized. Keep manual snapshots as reconciliation/fallback and never present their differences as provider event times.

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

Initial engineering limits:

- Native ingress queue: maximum 4,096 records and 8 MiB, whichever is reached first.
- Maximum per-event payload: 64 KiB.
- Transfer batch: maximum 256 records.
- In-memory UI history: maximum 2,048 normalized events.
- Maximum retained path length: 32,768 UTF-16 code units; reject or explicitly truncate with a flag.
- No command lines, file contents, registry value data or packet payloads in the default profile.
- No event upload, remote telemetry or mandatory account.

Queue count/byte/payload limits are centralized in `native/observed_event_queue.h`. Other pipeline limits must also be centralized rather than duplicated across adapters. Track queue high-water mark, dropped records, provider loss and parse failures per source. Benchmark idle CPU, memory and event-heavy workloads on Windows 11 before enabling collectors by default.

## 8. Policy dry-run boundary

Only normalized events with a supported kind may be passed to the pure policy evaluator. The dry-run output must include:

- the rule/profile selected and why it matched;
- the observed operation and source;
- process attribution quality;
- the proposed Observe / Ask / Block result;
- an explicit statement that no operation was intercepted or changed.

Unknown event kinds, incomplete payloads, ambiguous process attribution and source-loss windows must produce an informational/unknown result, never a Block action. Dry-run is an explanation tool, not a security boundary.

## 9. Failure handling and lifecycle

Each source has an independent lifecycle: Disabled, Starting, Running, Degraded, Stopping or Failed. A portable native state-machine helper now validates these transitions, makes stop idempotent, records the last error and increments a generation for each accepted start attempt. It is controller-thread-owned and must not be mutated concurrently. The helper does not own provider handles, spawn workers or start/stop a source; adapters remain responsible for those operations. Stop must be idempotent. Shutdown must stop providers, drain only a bounded amount of queued data, report any remaining loss and release handles.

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

Portable tests validate the native queue and validator logic, but they do not prove ETW provider behavior, concurrent stress behavior, Windows ABI correctness or live Windows integration. Windows CI compilation is necessary but is not a substitute for live Windows 11 validation.

## 11. Implementation sequence

1. [x] Add normalized event types and pure payload validation.
2. [x] Add a bounded native SPSC queue with per-source sequence/loss counters and portable tests.
3. [x] Add conservative process-instance correlation against a bounded snapshot, including PID-reuse rejection and explicit best-effort attribution.
4. [x] Add a bounded native batch-dequeue ABI with partial-batch and retry semantics.
5. [x] Document ETW permission boundaries and the WMI alternative for standard-user investigation.
6. [x] Add a read-only token-membership probe for ETW session eligibility; it does not change privileges or start a session.
7. [x] Implement an opt-in WMI process start/stop worker and bounded queue integration in Activity; unit-test event normalization and compile the COM worker in Windows CI.
8. [ ] Verify WMI permissions, delivery/loss under rapid churn and clean shutdown on a non-elevated Windows 11 account.
8. [x] Transfer manual process-snapshot deltas through the native queue into a bounded normalized Blood history using batches of at most 256 records.
9. [ ] Add an opt-in ETW process lifecycle adapter only for already-authorized tokens.
10. [ ] Add independent file and registry sources with explicit coverage and privilege limitations.
9. [ ] Add an opt-in ETW process lifecycle adapter only for tokens already authorized to control the selected session.
10. [ ] Add per-source diagnostics and a bounded Activity timeline.
11. [ ] Prototype file and registry sources separately, with explicit coverage and privilege limitations.
12. [ ] Connect only validated normalized records to policy dry-run.
13. [ ] Consider persistent event history only after rotation, corruption recovery, privacy controls and disk-budget tests exist.

The current release remains read-only and snapshot-based. The queue, batch ABI, correlation helper and token-membership probe are native foundations; they do not collect operating-system events or change application behavior. None is used as a security boundary until a real provider is implemented and validated on Windows 11.
