# Changelog

## 0.1.0-dev — Initial development snapshot

- Added Blood package and native UI dashboard shell.
- Added read-only Win32 process count probe.
- Added read-only established IPv4 TCP connection count probe.
- Added deterministic policy evaluator and unit tests.
- Added Windows build script, GitHub Actions workflow and project governance documents.

This is not a protective release. No application isolation or enforcement is implemented.

## 0.1.1-dev — UI navigation and native bridge tests

- Added an in-app About / License page with GPL-3.0-or-later, copyright and warranty notices.
- Process enumeration now distinguishes normal Toolhelp completion from unexpected errors.
- Policy preview now models file writes, registry writes, network connections and child-process starts independently.
- Added Overview, Applications, Activity, Rules and About/License navigation to the Blood UI.
- Made each unimplemented module clearly disclose what data is not collected yet.
- Added portable C tests for Win32 process/TCP probe success and error paths.
- Split CI into portable native tests and a Windows Blood build job.
- Added feature-request template, code of conduct and testing strategy.

The application still performs only a one-time, read-only startup snapshot. It does not isolate, block, or monitor per-application activity.
