$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# Use Blood's portable CPU target by default. Preserve an explicit user override.
# The process-scoped value is restored even when a build step throws.
$previousBloodCpu = [Environment]::GetEnvironmentVariable('BLOOD_CPU', 'Process')
$usingGenericBloodCpu = [string]::IsNullOrWhiteSpace($previousBloodCpu)
if ($usingGenericBloodCpu) {
    [Environment]::SetEnvironmentVariable('BLOOD_CPU', 'generic', 'Process')
    Write-Host 'BLOOD_CPU is unset; using the generic CPU target for this build.'
} else {
    Write-Host "Using explicitly configured BLOOD_CPU=$previousBloodCpu."
}

try {
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

function Refresh-ToolchainPath {
    # setup-windows.ps1 may have updated only its own process PATH. Rebuild the
    # current PATH from persistent machine/user entries and the standard LLVM
    # location before resolving tools in a separately opened PowerShell session.
    $machinePath = [Environment]::GetEnvironmentVariable('Path', 'Machine')
    $userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
    $extraPaths = @((Join-Path $env:ProgramFiles 'LLVM\bin'))
    $seen = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
    $ordered = [System.Collections.Generic.List[string]]::new()
    foreach ($entry in @($env:Path -split ';') + @($machinePath -split ';') + @($userPath -split ';') + $extraPaths) {
        if ([string]::IsNullOrWhiteSpace($entry)) { continue }
        $candidate = $entry.Trim()
        if ($seen.Add($candidate)) { $ordered.Add($candidate) }
    }
    $env:Path = $ordered -join ';'
}

Refresh-ToolchainPath

function Invoke-CheckedNative {
    param(
        [Parameter(Mandatory)][string]$Program,
        [string[]]$Arguments = @()
    )
    & $Program @Arguments
    $code = $LASTEXITCODE
    if ($code -ne 0) {
        throw "$Program $($Arguments -join ' ') failed with exit code $code."
    }
}

$bloodCommand = Get-Command blood -ErrorAction SilentlyContinue
if (-not $bloodCommand) {
    throw 'Blood compiler was not found. Run scripts/setup-windows.ps1 first.'
}

$clangCommand = Get-Command clang -ErrorAction SilentlyContinue
$lldCommand = Get-Command lld-link -ErrorAction SilentlyContinue
if (-not $clangCommand -or -not $lldCommand) {
    throw 'Clang and lld-link are required. Run scripts/setup-windows.ps1 first.'
}

New-Item -ItemType Directory -Force -Path (Join-Path $root 'dist') | Out-Null

Write-Host '== Blood version =='
$bloodVersion = (& blood --version 2>&1 | Out-String).Trim()
if ($LASTEXITCODE -ne 0) { throw 'Could not query Blood version.' }
Write-Host $bloodVersion
if ($bloodVersion -notmatch '(?<![0-9.])v?0\.0\.28(?![0-9.])') {
    throw 'This checkout pins Blood 0.0.28. Install that exact version using scripts/setup-windows.ps1.'
}

Write-Host '== Resolve and lock Blood dependencies =='
Invoke-CheckedNative -Program $bloodCommand.Source -Arguments @('pkg', 'lock')

Write-Host '== PowerShell syntax tests =='
& (Join-Path $PSScriptRoot 'test-powershell.ps1')

Write-Host '== Windows setup contract tests =='
& (Join-Path $PSScriptRoot 'test-setup-contract.ps1')

Write-Host '== Compile WMI source smoke test =='
& (Join-Path $PSScriptRoot 'build-wmi-process-source-smoke.ps1')

Write-Host '== Compile unprivileged process snapshot source smoke test =='
& (Join-Path $PSScriptRoot 'build-process-snapshot-source-smoke.ps1')

Write-Host '== Compile ETW System Process Provider access probe ==' 
& (Join-Path $PSScriptRoot 'build-etw-system-process-provider-probe.ps1')

Write-Host '== Portable native bridge tests =='
$bashCommand = Get-Command bash -ErrorAction SilentlyContinue
$ccCommand = Get-Command cc -ErrorAction SilentlyContinue
if ($bashCommand -and $ccCommand) {
    Invoke-CheckedNative -Program $bashCommand.Source -Arguments @('./scripts/test-native.sh')
} else {
    Write-Warning 'Portable C tests are run in the Ubuntu CI job when a POSIX toolchain is not available on Windows.'
}

Write-Host '== Blood check =='
Invoke-CheckedNative -Program $bloodCommand.Source -Arguments @('check')
Write-Host '== Blood tests =='
Invoke-CheckedNative -Program $bloodCommand.Source -Arguments @('test')
Write-Host '== Blood lint =='
Invoke-CheckedNative -Program $bloodCommand.Source -Arguments @('lint')
Write-Host '== Windows x64 build =='
$exe = Join-Path $root 'dist\AppIsolation.exe'
if (Test-Path -LiteralPath $exe) { Remove-Item -LiteralPath $exe -Force }
Invoke-CheckedNative -Program $bloodCommand.Source -Arguments @(
    'build', '--dev', 'appisolation.main', '-o', $exe
)
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
    throw "Build output missing: $exe"
}
if ((Get-Item -LiteralPath $exe).Length -le 0) {
    throw "Build output is empty: $exe"
}
Write-Host "Build finished: $exe"

} finally {
    if ($usingGenericBloodCpu) {
        [Environment]::SetEnvironmentVariable('BLOOD_CPU', $null, 'Process')
    }
}
