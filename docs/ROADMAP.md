# Roadmap

A milestone is complete only when implementation, automated tests, Windows validation and documentation are present.

## 0.1.x — Read-only foundation

- [x] Blood package and native UI entry point.
- [x] Read-only process count.
- [x] Read-only established IPv4 TCP count.
- [x] Pure policy evaluator and unit tests.
- [x] Navigable UI pages with honest feature status.
- [x] Portable C tests for the Win32 bridge.
- [ ] Verify Blood check/test/lint/build on Windows CI.

## 0.2.x — Process inventory and observation

- [ ] Process rows with PID, parent PID and executable path.
- [ ] Publisher/signature metadata and file hash.
- [ ] File and registry event collector with bounded buffers.
- [ ] Process start/exit events.
- [ ] Local per-application activity timeline.
- [ ] Rotation, retention limits and export.

## 0.3.x — Rules and user decisions

- [ ] Application identity profiles.
- [ ] Allow / ask / deny rules per action type.
- [ ] Precedence and conflict diagnostics.
- [ ] Explainable policy preview.
- [ ] Dry-run before any enforcement.

## 0.4.x — Isolation experiments

- [ ] Threat model and abuse-case review.
- [ ] AppContainer capability-profile prototype.
- [ ] Restricted-token and Job Object experiments.
- [ ] Disposable profiles and idempotent cleanup.
- [ ] Crash/reboot recovery tests.

## 1.0 — General availability gate

- [ ] Windows compatibility matrix.
- [ ] Independent security review.
- [ ] Installer and update integrity checks.
- [ ] No known critical/high security defects.
- [ ] Documented limitations and recovery procedure.

No version will claim that applications are isolated or protected until the relevant security boundary has been independently verified.
