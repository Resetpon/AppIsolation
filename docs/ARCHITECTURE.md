# Architecture

## Current 0.1.1-dev shape

```text
Blood desktop UI
  ├─ Overview / Applications / Activity / Rules / About
  ├─ policy model (advisory only)
  └─ narrow FFI service
       └─ C / Win32 read-only probe
            ├─ Toolhelp32 process count
            └─ IP Helper established IPv4 TCP count
```

Blood contains the application state, UI and policy logic. The C bridge is deliberately small and exports only the two functions declared in `main.blood`. It returns scalar counts, accepts no user-supplied path or command, and does not change host state.

## Planned layers

1. **Identity:** process ID, parent process, image path, publisher/signature and file hash.
2. **Observation:** bounded event collection for process, filesystem, registry and network metadata.
3. **Policy:** deterministic per-application rules with preview, conflicts and explanation.
4. **Isolation:** explicit Windows security boundaries, starting with capability profiles and disposable test processes.
5. **UI:** activity timeline, permission prompts, audit and recovery.

Monitoring and enforcement must remain separate components. An observation failure must never be reported as a successful block.

## FFI boundary

The native bridge is not a security boundary. It is an implementation detail for Windows APIs that are not exposed by the current Blood standard library. Any new exported function needs a documented contract, error sentinel, memory ownership rule and portable tests where possible.
