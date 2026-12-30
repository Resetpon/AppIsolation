# Testing strategy

## Portable native bridge tests

The production bridge calls Win32 APIs. Portable tests compile the same C source against a small API shim so process snapshot copying, counting, error paths and allocation cleanup can be exercised on Linux without pretending that Linux is Windows.

Run: ./scripts/test-native.sh

Coverage includes successful process enumeration, count-only snapshots, output-capacity truncation, PID/parent PID/thread/priority copying, UTF-16 code-unit preservation and NUL termination, snapshot-time process creation capture, unavailable identity on access denial, invalid arguments, Toolhelp failures, process and snapshot handle cleanup, limited-information process opening, path query failures, too-small path buffers, process-time failures, basename mismatch, creation-time composition, process-instance timestamp mismatch, fallback when no baseline is available, TCP state filtering, API failures and heap cleanup.

The shim does not validate the Windows SDK ABI, Windows linker behavior or live Windows runtime behavior.

## Windows integration checks

The Windows GitHub Actions job installs Blood and runs blood check, blood test, blood lint and blood build --dev appisolation.main -o dist\\AppIsolation.exe.

A successful workflow is required before treating a commit as build-verified. Static review and portable C tests are not substitutes for this job.