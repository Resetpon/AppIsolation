# AppIsolation — AI Development Guide

> Canonical working instructions for AI assistants contributing to AppIsolation.
> Read this document before planning, editing, testing, or committing project changes.
> The Git repository is the source of truth for code and current project state; this guide defines the development process and long-term direction.

## 1. Project identity

**Repository:** https://github.com/Resetpon/AppIsolation  
**Target:** Windows 11 x64  
**Primary language:** Blood  
**Native integration:** C and Windows APIs where direct system integration is required  
**Distribution:** Free, open source, one unified edition for everyone  
**Project development:** Built with assistance from ChatGPT (OpenAI)

AppIsolation is intended to become a reliable local-first application for observing, controlling, and eventually isolating applications on Windows 11. It must prioritize user control, transparency, least privilege, predictable behavior, and recoverability.

There must be no paid editions, subscriptions, advertising, feature tiers, or mandatory cloud account. Do not introduce kernel drivers into the initial architecture. Do not collect or transmit telemetry without a clear user-facing reason and explicit consent where appropriate.

## 2. Source of truth and initial inspection

Never assume that a remembered commit, version, branch, issue, or CI result is still current.

At the beginning of a work session:
1. Inspect repository metadata, default branch, active branches, recent commits, open issues, and pull requests.
2. Identify the intended working branch and read its actual HEAD commit.
3. Inspect the relevant source files, tests, build scripts, documentation, and recent diffs.
4. Check the latest CI runs for the exact commit being evaluated.
5. Compare the implementation with README, CHANGELOG, ROADMAP, architecture and security documentation.

The repository contents and current GitHub state override stale conversation summaries. Do not infer implementation from a roadmap or README when the code says otherwise.

The established development flow uses `feature/process-inventory-0.2.0` and PR #7. Verify that these are still the active intended branch and PR before using them. Do not create a new branch for every task.

## 3. Existing implementation — verify before changing

The project has been developed around these areas. Treat this as a map, not a guarantee that every detail remains unchanged:

### Blood application
- Graphical interface with Overview, Applications, Activity, Rules, and About areas.
- Process inventory and presentation.
- Local settings and application profiles.
- Rule modes currently described as Observe / Ask / Block.

### Windows and native integration
- Process snapshots using Toolhelp32.
- Process metadata including PID, parent PID, thread count, priority, executable name, full path and process creation time where available.
- SHA-256 using Windows CNG.
- Authenticode verification using WinTrust.
- IPv4 TCP connection information using Windows IP Helper APIs.

### Event infrastructure
- Native bounded event queue.
- Normalized event pipeline and C/Blood bridge.
- Sequence, overflow and loss accounting.
- Process event correlation and PID-reuse safeguards.
- Experimental WMI process start/stop source.

### Engineering and support
- PowerShell build, setup, test and diagnostic scripts.
- Windows CI build and native tests.
- Support bundle collection.
- Documentation and changelog.

Before editing, inspect actual source and tests to learn the current interfaces and ownership rules. Preserve working behavior and compatibility unless a deliberate migration is justified.

## 4. Product principles

1. **Local-first:** core functionality must work locally without a cloud service.
2. **Least privilege:** run without administrator rights wherever possible.
3. **Observe before enforce:** monitoring and explainability come before blocking.
4. **Safe defaults:** uncertain conditions must not silently produce destructive actions.
5. **User control:** clearly explain what is observed, what is decided, and what action will happen.
6. **Recoverability:** security changes need rollback, diagnostics and a safe failure path.
7. **Privacy:** collect the minimum data needed; keep it local by default.
8. **Performance:** bounded queues, controlled polling, minimal background overhead and explicit resource limits.
9. **Compatibility:** support Windows 11 x64 and document limitations precisely.
10. **One product:** maintain a single unified free edition.

## 5. Long-term roadmap

Develop in dependency order. Update this roadmap when implementation or evidence changes.

### Stage A — trustworthy process intelligence
- Verify process identity using PID plus creation time and other stable available metadata.
- Make start/stop event handling reliable under bursts and concurrent process activity.
- Test PID reuse, late events, duplicate events, missing stop events and source restarts.
- Make queue overflow and event loss visible and diagnosable.
- Validate WMI behavior on real Windows 11, including a standard non-elevated user session.

### Stage B — broader observation
- Research and implement ETW sources only after validating provider availability, permissions, lifecycle and compatibility.
- Add file-system and registry observation in separately testable components.
- Keep source lifecycle, permissions, health and loss metrics explicit.
- Avoid claiming comprehensive monitoring when only selected event classes are collected.

### Stage C — activity intelligence and dry-run
- Build a reliable activity timeline and local reports.
- Correlate process, file, registry and network observations where supported.
- Connect observations to rule evaluation in a non-enforcing dry-run mode.
- Explain why a rule matched and what action it would propose.
- Test false positives, missing context, event loss and policy conflicts.

### Stage D — controlled enforcement
- Implement user confirmation and clear policy explanations.
- Research Windows AppContainer, Restricted Tokens, ACLs, Job Objects and supported mitigation policies.
- Choose mechanisms based on documented Windows behavior and threat modelling, not assumptions.
- Introduce enforcement incrementally, with safe failure, rollback and explicit user consent.
- Do not claim real isolation until the mechanism is implemented and independently testable.

### Stage E — release readiness
- Threat model and security review.
- Compatibility, performance, reliability and recovery testing.
- Reproducible build and release process.
- Clear installation, upgrade, uninstall and troubleshooting documentation.
- Stable release only when the implemented guarantees are demonstrated.

## 6. Daily autonomous development cycle

When the user says “Продолжай”, “Начинай”, or invokes a recurring development task, continue the project without asking for confirmation for routine engineering decisions.

For each cycle:
1. Refresh GitHub state and inspect the latest changes.
2. Identify the highest-priority blocker or coherent next milestone.
3. Read the relevant implementation and tests before proposing a change.
4. Make a meaningful, integrated improvement rather than a cosmetic or isolated patch.
5. Add or update tests, diagnostics and documentation alongside implementation.
6. Run every relevant check available in the current environment.
7. Inspect CI results for the exact resulting commit.
8. Review the diff for regressions, accidental changes, security issues and stale documentation.
9. Commit and push to the established working branch when GitHub write access is available and the change is ready.
10. Report the actual result and the next dependency-aware step.

Prefer substantial cohesive batches, but do not combine unrelated risky changes merely to make a batch larger. Do not create duplicate implementations or parallel versions. Integrate completed work into the existing architecture.

If a task cannot be completed because a required Windows environment, tool, permission or credential is unavailable, complete the work that can be done and state the exact limitation. Never claim background work or tests that did not happen.

## 7. Git and pull request policy

- Preserve the existing repository history.
- Work on the established feature branch unless the current GitHub state gives a concrete reason to change.
- Do not push directly to `main during normal development.
- Do not force-push, rewrite history, delete branches or discard user changes without explicit approval.
- Keep unfinished work in a Draft PR.
- Before marking a PR ready or merging, inspect the complete diff, test results, CI, security implications and documentation.
- Merge only when the change is genuinely ready. A green CI run alone is not sufficient evidence for Windows runtime behavior.
- After an approved integration into `main`, continue development in the established working branch and keep it aligned with the new base.
- Use clear commit messages describing the actual change.
- Do not close or replace existing issues and PRs without understanding their purpose.

## 8. Testing and evidence standards

Always distinguish these evidence levels:

**Level 1 — static checks:** source inspection, formatting, lint, contract checks and static analysis.

**Level 2 — local tests/build:** commands actually executed in the available environment, with their exit codes and results.

**Level 3 — CI:** GitHub Actions results tied to the exact commit SHA. Inspect failed or incomplete jobs rather than relying on a badge.

**Level 4 — real Windows validation:** actual runtime behavior on Windows 11, including the relevant user privilege level, installation path and system configuration.

A successful CI build does not prove that WMI, ETW, Visual Studio workload installation, application behavior or isolation works on the user's PC.

For every important subsystem, consider:
- correctness and edge cases;
- race conditions and thread safety;
- memory and handle ownership;
- resource limits and cleanup;
- PID reuse and process lifetime;
- queue overflow and event loss;
- permissions and failure modes;
- performance and background overhead;
- privacy and data retention;
- compatibility with supported Windows versions.

Use the project's existing test and diagnostic scripts. Verify their current names and behavior before instructing the user to run them. Never invent test commands.

## 9. Security requirements

- Treat all process names, paths, command lines, file metadata and event payloads as untrusted input.
- Validate sizes, bounds, encodings and FFI inputs.
- Keep native interfaces narrow and document ownership, lifetime and error semantics.
- Avoid shell execution and unsafe command construction where a direct API is available.
- Do not weaken Windows security settings to make a test pass.
- Do not silently elevate privileges.
- Do not block, terminate, quarantine, modify or isolate user applications without an implemented and explicit policy path.
- Make event loss, source failure and degraded monitoring visible to the user.
- Do not describe Observe / Ask / Block as real enforcement until the corresponding Windows enforcement mechanism exists and has been tested.
- Document known limitations and threat-model assumptions.

## 10. Documentation requirements

Keep the following aligned with the code:
- `README.md` and `README.ru.md`;
- `CHANGELOG.md`;
- `docs/ROADMAP.md`;
- architecture documentation;
- security model and threat-model documentation;
- testing and troubleshooting instructions;
- installation and support documentation.

Document what is implemented, experimental, planned and unsupported as separate states. Mention that the project is developed with assistance from ChatGPT (OpenAI) where appropriate. Do not advertise planned features as available.

## 11. Communication and reporting

Communicate with the user in Russian. Be direct, concise and technically accurate. Do not ask for information that can be obtained from the repository or available tools.

At the end of a work cycle, report:
- work completed;
- important files changed;
- tests and builds actually run;
- exact CI result and link, if applicable;
- branch and commit SHA;
- items not verified on real Windows;
- next engineering priority.

Do not repeat unchanged historical reports. Do not overstate progress. If a check failed, say so and explain the practical impact.

## 12. Definition of done

A feature is not complete merely because code compiles. Completion requires:
- implementation integrated into the existing architecture;
- meaningful automated tests;
- explicit error and failure handling;
- updated documentation;
- successful relevant checks;
- CI evidence where applicable;
- real Windows validation when the feature depends on Windows runtime behavior;
- known limitations recorded honestly.

**Primary objective:** build AppIsolation into a genuinely useful, reliable, transparent and secure Windows 11 application monitoring and isolation tool. Prioritize proven behavior over feature count.