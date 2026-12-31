$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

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

Write-Host '== Compile WMI source smoke test =='
& (Join-Path $PSScriptRoot 'build-wmi-process-source-smoke.ps1')

Write-Host '== Portable native bridge tests =='
$bashCommand = Get-Command bash -ErrorAction SilentlyContinue
$ccCommand = Get-Command cc -ErrorAction SilentlyContinue
if ($bashCommand -and ($ccCommand -or $clangCommand)) {
    $oldCc = $env:CC
    try {
        if (-not $ccCommand) { $env:CC = 'clang' }
        Invoke-CheckedNative -Program $bashCommand.Source -Arguments @('./scripts/test-native.sh')
    } finally {
        if ($null -eq $oldCc) { Remove-Item Env:CC -ErrorAction SilentlyContinue }
        else { $env:CC = $oldCc }
    }
} else {
    Write-Warning 'bash and a C compiler were not both found; portable C tests are still required and run in the Ubuntu CI job.'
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
