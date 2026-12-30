# Security model

## Current guarantee

The 0.2.0-dev native bridge performs read-only queries:

1. Toolhelp32 process enumeration. Each retained row contains PID, parent PID, thread count, base priority and executable basename. The UI retains at most 512 rows; the native function reports the total count separately so truncation is visible.
2. Established IPv4 TCP connection counting through IP Helper.

The process snapshot is taken at startup and refreshed only after explicit user action. There is no background polling. On-demand inspection opens a selected PID with PROCESS_QUERY_LIMITED_INFORMATION, reads the full image path and process creation FILETIME, then compares the path basename with the snapshot name. It does not read process memory or request write/terminate rights. A basename match is not a cryptographic identity: because the initial snapshot does not contain a creation timestamp, reuse of a PID by another instance with the same executable basename before inspection cannot be ruled out. Signature verification and file hashing are not implemented.

The program does not terminate processes, inject code, install drivers, modify files, edit the registry, alter firewall policy or intercept network traffic. The policy evaluator is pure logic and is not connected to enforcement.

## Out of scope

- Malware detection or antivirus claims.
- Guaranteed visibility into every filesystem, registry or network operation.
- Kernel-level protection or isolation of arbitrary Win32 applications.
- Protection against local administrators, kernel malware or a compromised Windows kernel.
- Cryptographically verified process identity; a path and basename match is only a consistency check.

## Requirements for future enforcement

- Default to observation or ask-user; never silently broaden permissions.
- Run UI and collector without elevation where possible.
- Treat process names, paths, command lines, signatures and event payloads as untrusted.
- Bound event queues, buffers, memory use and log retention.
- Never execute commands or scripts extracted from observed metadata.
- Keep monitoring separate from enforcement.
- Report enforcement unavailable if the Windows control was not verified.
- Provide audit logs and recovery for every persistent setting.
- Require dry-run, explicit capabilities, fail-safe setup, idempotent cleanup and rollback tests.

## Vulnerability reporting

Do not publish exploit details in public issues. Use private Security Advisory reporting after it is enabled; until then, contact the maintainer privately.