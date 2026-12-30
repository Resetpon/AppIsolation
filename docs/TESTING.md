# Testing strategy

## Portable native bridge tests

The production bridge calls Win32 APIs. Portable tests compile the same C source against a small API shim so counting, error paths and allocation cleanup can be exercised on Linux without pretending that Linux is Windows.

Run:

```sh
./scripts/test-native.sh
```

Coverage includes successful process enumeration, Toolhelp snapshot failure, first/next enumeration failures, handle cleanup, empty TCP table, counting only established TCP entries, initial query failure, second query failure and heap cleanup.

The shim does not validate the Windows SDK ABI, Windows linker behavior or live Windows runtime behavior.

## Windows integration checks

The Windows GitHub Actions job installs Blood and runs:

```powershell
blood check
blood test
blood lint
blood build --dev appisolation.main -o dist\AppIsolation.exe
```

A successful workflow is required before treating a commit as build-verified. Static review and portable C tests are not substitutes for this job.
