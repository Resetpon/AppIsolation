# Process ETW source feasibility

Status: ETW source research and permission decision. A one-shot diagnostic now attempts a temporary System Process Provider session, but no persistent ETW collector or event consumer is implemented. An experimental WMI process-start/stop worker is implemented separately in `native/wmi_process_source.c`; a real non-elevated Windows 11 attempt on one account was denied before event delivery, so successful runtime behavior remains unverified.

## Candidate event source

The Windows system trace provider exposes process lifecycle records through the Process / Process_V2 event classes.

The documented Process_V2_TypeGroup1 event types are:

| Event type | Meaning | Initial handling |
|---:|---|---|
| 1 | Start | Candidate process-start observation |
| 2 | End | Candidate process-stop observation |
| 3 | DCStart | Startup/rundown inventory, not a live start |
| 4 | DCEnd | Shutdown/rundown inventory, not a live exit |
| 39 | Defunct | Preserve as a distinct provider condition; do not silently rewrite as a normal exit |

The payload includes ProcessId, ParentId, SessionId, ExitStatus, ImageFileName and CommandLine. UniqueProcessKey is documented as a pointer to the kernel process object. The application must use the event payload's ProcessId and ParentId, not infer the new process from EVENT_HEADER.ProcessId: process-start records can be logged in the creator's context. The kernel pointer is not a stable public identity and must not be persisted, displayed or treated as an application identifier.

The event schema includes a command line, but AppIsolation must not collect or retain it in the default profile. ImageFileName may be accepted only after validating the event version and payload length; it must be bounded and explicitly marked partial if truncated.

Reference: [Process_V2_TypeGroup1 class](https://learn.microsoft.com/en-us/windows/win32/etw/process-v2-typegroup1) and [Process class](https://learn.microsoft.com/en-us/windows/win32/etw/process).

## Identity enhancement candidate

EVENT_ENABLE_PROPERTY_PROCESS_START_KEY asks ETW to include a 64-bit Process Start Key in extended event data. Microsoft documents this key as unique for a process within the current boot session, unlike a reusable PID.

This is a promising correlation key, but the collector must verify which process the extended item identifies for each target event type. Process-start events may be emitted in the creator's context, so AppIsolation must not attach a parent-process start key to the child PID. Until event-context semantics are proven with a Windows 11 integration test, the field remains optional metadata and must not replace the existing PID + creation-FILETIME check.

Reference: [ENABLE_TRACE_PARAMETERS — EVENT_ENABLE_PROPERTY_PROCESS_START_KEY](https://learn.microsoft.com/en-us/windows/win32/api/evntrace/ns-evntrace-enable_trace_parameters).

## Privilege and product-boundary decision

ETW control is not universally available to a standard desktop user:

- Microsoft documents that controlling event-tracing sessions requires administrative privileges, membership in the **Performance Log Users** group, or one of the documented service identities.
- Controlling the NT Kernel Logger is more restricted: Microsoft documents administrative privileges or LocalSystem.
- There is only one NT Kernel Logger session; if it is already in use, starting another one fails.
- Windows 11 allows certain system trace provider events to be enabled with EnableTraceEx2, but this does not remove the need to create/control the trace session or prove that a standard user is authorized to do so.
- ETW sessions consume limited system resources. Microsoft recommends using as few sessions as possible, collecting only for a specific scenario, limiting memory and stopping the session promptly.

Product requirements:

1. Do not request elevation automatically.
2. Do not add the user to Performance Log Users, change local security policy, install a service, alter registry permissions or create a scheduled task.
3. Do not start the NT Kernel Logger as the default collector.
4. Attempt an opt-in process collector only when the current token already has the required rights.
5. On ERROR_ACCESS_DENIED, expose the source as unavailable/degraded, keep the manual snapshot path working and explain the permission boundary.
6. Never describe missing ETW events as proof that no process activity occurred.

References: [StartTrace — access requirements and system logger restrictions](https://learn.microsoft.com/en-us/windows/win32/api/evntrace/nf-evntrace-starttracea), [Configuring and Starting the NT Kernel Logger Session](https://learn.microsoft.com/en-us/windows/win32/etw/configuring-and-starting-the-nt-kernel-logger-session).

## System Process Provider permission boundary

The current-token membership probe is only a coarse preflight. A process-lifecycle ETW adapter must target the System Process Provider, not assume that a generic user ETW session is sufficient:

- Microsoft identifies the System Process Provider GUID as {151f55dc-467d-471f-83b5-5f889d46ff66}; SYSTEM_PROCESS_KW_GENERAL corresponds to PERF_PROCESS / EVENT_TRACE_FLAG_PROCESS.
- System Providers can be enabled with EnableTraceEx2 on supported Windows SDK / Windows versions, but they can only be enabled by a session created with EVENT_TRACE_SYSTEM_LOGGER_MODE. Windows 11's EnableTraceEx2 support does not remove this system-logger session requirement.
- StartTrace access is restricted to administrators, Performance Log Users and the documented service identities. NT Kernel Logger control is more restrictive and is not the proposed AppIsolation path.
- Microsoft additionally documents that a non-administrator or non-TCB process starting a SystemTraceProvider profiling session on behalf of third-party applications needs the user-profile privilege and EventAccessControl permissions for both the newly created session GUID and the SystemTraceProvider GUID. Therefore, Performance Log Users membership alone must not be presented as proof that the process collector can start.
- System logger sessions are limited resources (at most eight active system loggers). A collector must use one stable, descriptive session name, avoid duplicate/orphan sessions, use bounded memory and stop the session promptly.

The in-app AppIsolation ETW probe checks token membership only. It does not check the user-profile privilege, session/provider ACLs, StartTrace, EnableTraceEx2 or actual event delivery. The separate one-shot harness described below now reports StartTraceW, EnableTraceEx2 enable/disable and ControlTraceW stop results independently. It must not grant privileges, change group membership, call EventAccessControl to modify ACLs, start the NT Kernel Logger or leave a session running. If the existing token and machine ACLs do not already permit the required operations, report ETW unavailable and preserve manual snapshots.

Microsoft references:
- [StartTraceW access requirements and system logger constraints](https://learn.microsoft.com/en-us/windows/win32/api/evntrace/nf-evntrace-starttracew)
- [EnableTraceEx2 access requirements](https://learn.microsoft.com/en-us/windows/win32/api/evntrace/nf-evntrace-enabletraceex2)
- [Configuring and Starting a SystemTraceProvider Session](https://learn.microsoft.com/en-us/windows/win32/etw/configuring-and-starting-a-systemtraceprovider-session)
- [System Providers and System Process Provider](https://learn.microsoft.com/en-us/windows/win32/etw/system-providers)
- [Process_V2 event semantics](https://learn.microsoft.com/en-us/windows/win32/etw/process-v2)

## Consumer and shutdown design

ProcessTrace blocks while delivering events. The consumer must therefore run on a dedicated worker thread, not the Blood UI thread. The event callback should do only bounded parsing, validation, timestamp extraction, sequence assignment and SPSC queue insertion. It must not call UI code, perform disk I/O, resolve certificates, inspect paths or invoke policy decisions.

Use QPC-based timestamps for ordering where the session supports them; convert to UTC only for display. ProcessTrace can deliver records out of order in some cases, so preserve source sequence and source timestamps separately. A worker must be stoppable, and every startup/teardown failure must leave no orphaned trace session or open trace handle.

References: [ProcessTrace function](https://learn.microsoft.com/en-us/windows/win32/api/evntrace/nf-evntrace-processtrace), [OpenTraceW function](https://learn.microsoft.com/en-us/windows/win32/api/evntrace/nf-evntrace-opentracew).

## Implemented permission preflight

The application now calls a read-only native token-membership probe from About. It checks Administrators, Performance Log Users, LocalSystem, LocalService and NetworkService well-known SIDs with CreateWellKnownSid and CheckTokenMembership. It reports potential eligibility for a standard ETW session and the NT Kernel Logger under the documented account classes.

This is not a capability guarantee: provider ACLs, machine policy, logger exclusivity, session configuration and provider-specific requirements can still reject a trace session. The probe does not call StartTrace, EnableTraceEx2, AdjustTokenPrivileges, ChangeServiceConfig or any group/policy management API. It does not elevate, install a service or modify the machine.

The probe is compiled and covered by API-shim tests; a real Windows 11 standard-user token validation remains outstanding.

## Non-elevated alternative to investigate

The opt-in WMI worker is implemented using Win32_ProcessStartTrace / Win32_ProcessStopTrace through read-only WMI event subscriptions. Do not assume it works under standard-user permissions or that its delivery/latency/loss characteristics are adequate. Runtime validation must verify:

- subscription and cancellation permissions from a non-elevated Windows 11 account;
- process ID, parent process ID, event timestamp and process name semantics;
- event loss and behavior during rapid process churn;
- COM apartment/threading and shutdown behavior;
- CPU and memory overhead over an idle session;
- whether WMI uses an ETW source or other mechanism requiring additional privileges.

An experimental WMI process-start/stop worker is now implemented as an opt-in source. It uses `Win32_ProcessStartTrace` and `Win32_ProcessStopTrace` through a dedicated COM MTA worker and feeds a separate bounded `PROCESS_WMI` queue. This is not yet a verified standard-user fallback: permissions, completeness, loss under churn and shutdown must be validated on a non-elevated Windows 11 account. If it cannot meet least-privilege requirements, manual snapshots remain available.

## Observed Windows 11 diagnostic result

A user-run validation on a Windows 11 machine under a non-elevated account produced the following results:

- The .NET preflight failed while calling ManagementEventWatcher.Start() for the first Win32_ProcessStartTrace subscription. Neither start nor stop subscription was established; no sample child process was launched.
- The native COM worker smoke test failed before creating its 12 child processes. It reported HRESULT 0x80041003 (WBEM_E_ACCESS_DENIED), source state Failed, and zero events.
- The native worker's current status ABI does not expose the exact internal WMI operation that returned the HRESULT. The .NET probe likewise previously reported only the generic Start exception. The enhanced probe below now records the failing stage, exception types, HRESULT and ManagementStatus when available.

This is evidence that WMI process-event subscription was denied for that account on that machine. It is not evidence that every standard Windows account or every Windows 11 installation is denied, and it does not identify a specific namespace ACL or system policy. No permissions, groups, services or security settings were changed. Manual process snapshots remain the available observation path on that machine.

## Reproducible standard-user WMI probe

A one-shot Windows PowerShell 5.1 diagnostic is available at `scripts/probe-wmi-process-events.ps1`. The app also contains an opt-in WMI COM worker with separate start/stop subscriptions, a bounded `PROCESS_WMI` queue, best-effort PID attribution, counters and joined shutdown. The worker deliberately does not capture ProcessName or CommandLine. Its code compiles in Windows CI and the pure-C normalizer is unit-tested. A native smoke harness is available at `scripts/test-wmi-process-source.ps1`; it builds the actual WMI worker, starts it, launches a short-lived child and verifies start/stop notifications for that PID. CI compiles but does not execute this harness. Both diagnostics have now been run on a user's non-elevated Windows 11 machine and failed with Access Denied, as recorded above. A passing run on a Windows account that is authorized to subscribe is still required before WMI can be considered a supported source. The independent PowerShell diagnostic command is:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\scripts\probe-wmi-process-events.ps1
```

Run it from a **non-elevated** PowerShell window on the target Windows 11 machine. It starts separate `Win32_ProcessStartTrace` and `Win32_ProcessStopTrace` subscriptions, launches a short-lived child process, waits for records with that exact PID, stops both subscriptions and prints a JSON result. The script does not change privileges, groups, services, registry settings or local security policy. Its `administrator_role_detected` field helps identify whether the test was actually run in an administrative token.

A passing one-shot result proves only that this account could subscribe and observe this test process during that run. It does not establish complete delivery, bounded latency under load, absence of dropped events, correct process identity across PID reuse, or suitability for a permanent provider. A failed run should be retained with its JSON error and Windows build for diagnosis; do not automatically fall back to elevation.

## Go/no-go sequence

1. [x] Add a privilege probe and source status reporting without changing privileges.
2. [x] Add a repeatable PowerShell WMI subscription diagnostic with exact-PID event checks.
3. [x] Run the .NET preflight from a non-elevated Windows 11 account; the first process-start subscription was denied with Access Denied. This records a negative feasibility result for that account, not a universal Windows limitation.
4. [x] Implement an opt-in WMI COM worker and bounded process event queue; compile it in Windows CI.
5. [x] Add a native child-process smoke harness and non-elevated PowerShell runner; compile the harness in Windows CI.
6. [x] Run the native smoke harness from a non-elevated Windows 11 account; it failed before child creation with HRESULT 0x80041003 (WBEM_E_ACCESS_DENIED). [ ] Validate rapid churn, queue drops, cancellation, stop timeout and restart on an account where subscription is authorized.
7. [ ] Separately prototype the documented ETW provider only for already-authorized users.
8. [ ] Validate ETW event payload versions, child PID extraction, timestamp context, Process Start Key semantics and provider-loss reporting on Windows 11.
9. [ ] Enable any collector as a supported feature only after bounded queue, worker shutdown, standard-user behavior and load tests pass.

No collector should be advertised as implemented until it passes real Windows 11 integration tests.
## One-shot System Process Provider access probe

`scripts/build-etw-system-process-provider-probe.ps1` compiles `tests/windows/etw_system_process_provider_probe.c`; the normal Windows build compiles it but does not execute it. Run `.\dist\EtwSystemProcessProviderProbe.exe` from a non-elevated PowerShell session. The executable verifies that the current token is not in the local Administrators role, creates a GUID-named real-time `EVENT_TRACE_SYSTEM_LOGGER_MODE` session, attempts to enable `SystemProcessProviderGuid` with `SYSTEM_PROCESS_KW_GENERAL`, disables the provider and stops only the session it created. It does not start the NT Kernel Logger, write an ETL file, alter privileges/groups/ACLs/policy or collect process command lines. If session creation fails, it does not touch any existing ETW session.

The output explicitly sets `event_delivery_tested` to false. Even a successful StartTraceW + EnableTraceEx2 + disable + stop sequence proves only control-plane access for that account at that time. It does not prove that process records were delivered or decoded. A separate consumer and exact-PID child-process integration test would still be required before ETW can be considered a working process source.

## Observed non-elevated Windows 11 ETW probe result

A user-run execution of `dist\\EtwSystemProcessProviderProbe.exe` on the same Windows 11 machine/account used for the WMI diagnostics produced:

```json
{"test":"ETW System Process Provider access probe","administrator_role_detected":false,"session_started":false,"start_trace_status":5,"enable_provider_status":4294967295,"disable_provider_status":4294967295,"stop_trace_status":4294967295,"provider_guid":"{151f55dc-467d-471f-83b5-5f889d46ff66}","keyword":"SYSTEM_PROCESS_KW_GENERAL","event_delivery_tested":false,"system_configuration_changed":false}
```

`StartTraceW` returned Win32 error 5 (`ERROR_ACCESS_DENIED`) and no session was created. The remaining `4294967295` values are the probe's not-attempted sentinel because startup failed; they are not provider-enable or cleanup failures. The probe did not test event delivery, did not start or stop any pre-existing session, and did not change system configuration.

This is a negative control-plane result for this non-elevated account and machine. It does not establish that every ETW provider or every standard Windows account is inaccessible. The proposed System Process Provider path is unavailable under the tested token/configuration; do not retry by elevating, changing privileges/groups, or modifying session/provider ACLs. Keep this provider disconnected and retain manual process snapshots as the working fallback while investigating alternatives that satisfy least privilege.

