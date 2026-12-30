# Contributing

Thanks for considering a contribution.

## Before opening an issue or pull request

- Reproduce the issue on a supported Windows 11 x64 build.
- Include `blood --version` and exact reproduction steps.
- Remove usernames, private paths, tokens and personal data from logs.
- For a suspected vulnerability, use private disclosure rather than a public issue.

## Development checks

Run the portable C/Win32-shim tests from the repository root (Linux, macOS or another host with a C11 compiler):

```sh
./scripts/test-native.sh
```

On Windows, run the full Blood validation and executable build:

```powershell
blood check
blood test
blood lint
blood build --dev appisolation.main -o dist\AppIsolation.exe
```

The repository pins Blood 0.0.28 in `package.blood`; use that exact release when checking changes.

## Security-sensitive changes

Any code that launches, restricts, blocks, injects into, or changes another process requires:

1. A threat-model update.
2. Explicit failure-mode analysis.
3. Tests for denial, timeout, crash and interrupted cleanup.
4. A documented rollback and recovery path.
5. Review of privilege requirements.

Do not add kernel drivers, silent persistence, hidden monitoring, or automatic destructive remediation.

## Pull requests

Keep related changes integrated, explain the user-visible effect, and list the tests actually run. Never describe a static review as a successful build or runtime test.
