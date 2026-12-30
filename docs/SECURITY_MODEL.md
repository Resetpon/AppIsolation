# Security model

## Current guarantee

The 0.1.1-dev native bridge performs two read-only queries:

1. Process enumeration through Toolhelp32.
2. Established IPv4 TCP connection counting through IP Helper.

The program does not terminate processes, inject code, install drivers, modify files, edit the registry, alter firewall policy or intercept network traffic.

The policy evaluator is pure logic. It is not connected to operating-system enforcement and must not be presented as a security control.

## Out of scope in the current milestone

- Malware detection or antivirus claims.
- Guaranteed visibility into every filesystem, registry or network operation.
- Kernel-level protection.
- Isolation of arbitrary Win32 applications.
- Protection against local administrators, kernel malware or a compromised Windows kernel.

## Requirements for future enforcement

- Default to observation or ask-user; never silently broaden permissions.
- Run the UI and collector without elevation where possible.
- Treat process names, paths, command lines, signatures and event payloads as untrusted input.
- Bound event queues, buffers, memory use and log retention.
- Never execute commands or scripts extracted from observed metadata.
- Keep monitoring separate from enforcement.
- Make failures explicit: report enforcement unavailable if the Windows control was not verified.
- Provide audit logs and a recovery path for every persistent setting.
- Require dry-run, explicit capabilities, fail-safe setup, idempotent cleanup and rollback tests.

## Vulnerability reporting

Do not publish exploit details in public issues. Use GitHub's private Security Advisory reporting after it is enabled. Until then, contact the repository maintainer privately.
