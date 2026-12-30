# Windows security primitives

This document records candidates for future prototypes. Listing a Windows API does not mean AppIsolation currently uses it or that it is sufficient on its own.

## Candidate mechanisms

- **AppContainer:** capability-oriented isolation for supported applications. Compatibility varies and many legacy applications need additional packaging or broker support.
- **Restricted tokens:** reduce selected token privileges and groups. Correct access checks and child-process behavior must be tested.
- **ACLs:** control access to securable objects. Broad ACL rewrites can break applications or weaken recovery; do not modify existing user data ACLs automatically.
- **Job Objects:** constrain and observe process groups and resource limits. They are not a complete filesystem, registry or network sandbox.
- **ETW:** provides event tracing for supported providers. Provider coverage is incomplete; absence of an event is not proof an operation did not happen.
- **Windows Filtering Platform:** a possible network enforcement path. Requires a separate threat model, privilege analysis, ruleset ownership and rollback.

## Non-goals for early releases

- No custom kernel driver.
- No DLL injection or API hooking into third-party processes.
- No claim that ETW sees every file or registry operation.
- No automatic rewriting of existing application ACLs.
- No silent network blocking or firewall-rule replacement.
- No promise that every Win32 program can run inside AppContainer.

## Recovery requirements

Before any enforcement feature ships, it must have:

- a dry-run or policy simulation mode;
- an inspectable list of exact permissions and capabilities;
- fail-safe behavior if setup partially fails;
- idempotent cleanup after an interrupted session;
- rollback tests after process crash, AppIsolation crash and Windows restart;
- evidence that existing Windows Firewall and endpoint-security policy remain intact.

## Microsoft documentation

- [Launch an AppContainer](https://learn.microsoft.com/en-us/windows/win32/secauthz/implementing-an-appcontainer)
- [AppContainer for legacy applications](https://learn.microsoft.com/en-us/windows/win32/secauthz/appcontainer-for-legacy-applications-)
- [Restricted Tokens](https://learn.microsoft.com/en-us/windows/win32/secauthz/restricted-tokens)
- [Job Objects](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects)
- [About Event Tracing](https://learn.microsoft.com/en-us/windows/win32/etw/about-event-tracing)
- [Windows Filtering Platform](https://learn.microsoft.com/en-us/windows/win32/fwp/)
