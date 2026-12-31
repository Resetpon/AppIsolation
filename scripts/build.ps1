$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

if (-not (Get-Command blood -ErrorAction SilentlyContinue)) {
    throw 'Blood compiler was not found. Install the official Windows x64 Blood release and reopen PowerShell.'
}

New-Item -ItemType Directory -Force -Path (Join-Path $root 'dist') | Out-Null

Write-Host '== Blood version =='
$bloodVersion = (blood --version | Out-String).Trim()
Write-Host $bloodVersion
if ($bloodVersion -notmatch '(?<![0-9.])v?0\.0\.28(?![0-9.])') {
    throw 'This checkout pins Blood 0.0.28. Install that exact version using the official Windows installer.'
}
Write-Host '== Resolve and lock Blood dependencies =='
blood pkg lock
Write-Host '== PowerShell syntax tests ==' 
& (Join-Path $PSScriptRoot 'test-powershell.ps1')

Write-Host '== Compile WMI source smoke test ==' 
& (Join-Path $PSScriptRoot 'build-wmi-process-source-smoke.ps1')

Write-Host '== Portable native bridge tests ==' 
if ((Get-Command bash -ErrorAction SilentlyContinue) -and (Get-Command cc -ErrorAction SilentlyContinue)) {
    bash ./scripts/test-native.sh
} else {
    Write-Warning 'bash and a C compiler were not both found; portable C tests run in the Ubuntu CI job.'
}
Write-Host '== Check =='
blood check
Write-Host '== Tests =='
blood test
Write-Host '== Lint =='
blood lint
Write-Host '== Build =='
blood build --dev appisolation.main -o (Join-Path $root 'dist\AppIsolation.exe')
Write-Host 'Build finished: dist\AppIsolation.exe'
