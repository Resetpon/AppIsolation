# Security model

## Current guarantee

The 0.3.0-dev native bridge performs read-only queries:

1. Toolhelp32 process enumeration. Each retained row contains PID, parent PID, thread count, base priority and executable basename. The UI retains at most 512 rows; the native function reports the total count separately so truncation is visible. During refresh, the bridge also attempts to capture process creation FILETIME using PROCESS_QUERY_LIMITED_INFORMATION. A denied or failed query leaves the process visible with an explicit unavailable status and Win32 error.
2. Established IPv4 TCP connection counting through IP Helper owner-PID tables. The current snapshot maps counts onto the retained process rows and also reports the overall count. Connections whose PID is not in the retained process list still contribute to the overall total.

The process snapshot and the IPv4 TCP owner-PID table are read at startup and refreshed together only after explicit user action. There is no background polling. After each successful refresh, the application compares the previous and current bounded process rows and records best-effort STARTED/EXITED deltas in a 512-entry in-memory Activity history. Detection timestamps are the time of the refresh comparison, not the actual process creation or exit time. No event is inferred after a failed process refresh; the last successful snapshot is retained. Per-process counters include only connections in the ESTABLISHED state and are attributed by the owning PID from the IP Helper table. The Toolhelp process snapshot and TCP table query are separate calls, not an atomic system-wide snapshot; process creation/exit and PID reuse between them can cause transient attribution mismatches. These counts are informational and must not drive allow/deny decisions. On-demand process inspection opens the selected PID with PROCESS_QUERY_LIMITED_INFORMATION, reads the full image path and process creation FILETIME, compares the path basename with the snapshot name, and compares creation time with the refresh-time baseline when one was captured. A changed timestamp is reported as an instance mismatch. This detects PID reuse after the baseline capture, but it does not make Toolhelp enumeration and the subsequent process open atomic; a same-name PID reuse in that narrow interval can still be mistaken for the original row. When refresh-time access is denied, inspection falls back to the basename check and marks the identity unverified. Neither path nor creation time is a cryptographic identity.

After an explicit Inspect action, the file identity module opens the executable with GENERIC_READ only and denies concurrent write opens while permitting read/delete sharing. It obtains file size, streams the file through Windows CNG BCrypt SHA-256 in 64 KiB chunks, and converts the 32-byte digest to lowercase hexadecimal. It then invokes the generic Authenticode WinTrust policy with the same open file handle supplied in WINTRUST_FILE_INFO. This reduces the risk of hashing one path target and verifying a different target after path replacement. The UI distinguishes trusted, no-signature and not-trusted/unverifiable results and preserves the raw WinVerifyTrust status.

After a successful WinVerifyTrust result, AppIsolation attempts to read signer metadata from the provider state. The WTHelperProvDataFromStateData, WTHelperGetProvSignerFromChain and WTHelperGetProvCertFromChain entry points are resolved dynamically from wintrust.dll; Microsoft documents that these functions have no associated import library and may be altered or unavailable. The implementation uses SDK-defined CRYPT_PROVIDER_DATA, CRYPT_PROVIDER_SGNR and CRYPT_PROVIDER_CERT structures, reads the leaf certificate subject/issuer display names with Crypt32, and obtains the certificate SHA-256 thumbprint through CERT_SHA256_HASH_PROP_ID. Timestamp text is produced only from a countersigner marked SGNR_TYPE_TIMESTAMP. If provider or certificate metadata cannot be obtained, the UI reports partial/unavailable metadata without changing the independent WinTrust trust result. Certificate subject text is descriptive metadata, not proof of a real-world company identity.

Before invoking WinTrust, the file pointer is explicitly reset to the beginning of the same handle used for hashing. The hash reader counts bytes and rejects the result if the final count differs from the file size measured at open; this catches growth/shrinkage during reads, but not every possible same-size mutation. The trust request is non-interactive and uses WTD_CACHE_ONLY_URL_RETRIEVAL plus WTD_REVOCATION_CHECK_NONE. It does not make network requests for certificate retrieval or online revocation checking. Therefore, a trusted result means that the local Windows Authenticode policy accepted the file with locally available information; it does not establish current certificate revocation status. The certificate subject/issuer display names and certificate SHA-256 thumbprint are best-effort metadata; timestamp display is limited to provider-exposed timestamp countersigners. Catalog-signature discovery and signer details for signatures not accepted by the local trust policy are not implemented. A SHA-256 digest is an integrity identifier, not a malware verdict or proof of safety. The check describes the file currently resolved at the reported path when Inspect is run; it does not inspect the process address space and cannot prove that the bytes already mapped into a running process match the file currently on disk. No file data is written or changed.

Snapshot comparison cannot observe processes that start and exit between refreshes. When creation timestamps are unavailable and the same PID is reused by a process with the same executable basename, the old and new instance cannot reliably be distinguished; the comparator avoids inventing an event. The in-memory history is bounded to 512 records and is not persisted across application restarts. This is not a real-time ETW or kernel event collector.

The Rules page exposes a global, session-only preview over the pure policy evaluator. File reads can be set to Observe or Ask; file writes, registry changes and child-process starts default to Ask and can be set to Block; network connections can be set to Ask, Observe or Block. The UI keeps network Allow and Block mutually exclusive, while the evaluator independently defines Block as higher priority if both flags are ever supplied. Settings reset when the application exits. These are proposed outcomes only: no prompt is issued, no file/registry/network/process event is intercepted, and no Windows security control is changed. Rules are not yet associated with individual applications and are not persisted.

The program does not collect remote/local endpoint addresses, ports, TCP state history, UDP sockets or IPv6 connections in the UI. A process count of zero does not prove that the process has no network activity outside the sampled IPv4 ESTABLISHED TCP table. The program does not terminate processes, inject code, install drivers, modify files, edit the registry, alter firewall policy or intercept network traffic. The policy preview remains pure application logic and is not connected to enforcement.

## Out of scope

- Malware detection or antivirus claims.
- Guaranteed visibility into every filesystem, registry or network operation.
- Kernel-level protection or isolation of arbitrary Win32 applications.
- Protection against local administrators, kernel malware or a compromised Windows kernel.
- Cryptographically verified process identity; a path and basename match is only a consistency check.
- Malware verdicts based solely on a file hash or Authenticode status.
- Online certificate revocation validation; the current check intentionally uses local cached information only.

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