# Changelog

## 0.1.0-dev — Initial development snapshot

- Added Blood package and native UI dashboard shell.
- Added read-only Win32 process count and established IPv4 TCP count.
- Added deterministic policy evaluator and unit tests.
- Added Windows build script, GitHub Actions and project governance documents.

## 0.1.1-dev — UI navigation and native bridge tests

- Added About / License page, Overview, Applications, Activity and Rules navigation.
- Added explicit unimplemented-feature disclosures.
- Added portable C tests for Win32 process/TCP probe success and error paths.
- Split CI into portable native tests and Windows Blood build.

## 0.2.0-dev — Bounded process inventory

- Added a fixed-layout C ABI record for a read-only Toolhelp32 snapshot.
- Added PID, parent PID, thread count, base priority and UTF-16 executable basename to Applications.
- Added explicit manual refresh; no background polling.
- Capped retained process rows at 512 and exposed truncation/error states.
- Expanded native tests for capacity, field copying, UTF-16 preservation and enumeration errors.
- Updated security model and roadmap to distinguish basename from verified identity.

This remains a read-only snapshot, not continuous process monitoring. Full paths, signer data, hashes, lifecycle events, isolation and enforcement are not implemented.