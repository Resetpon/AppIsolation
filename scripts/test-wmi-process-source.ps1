#requires -Version 5.1
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
$isAdministrator = $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

Write-Host ("Account: {0}" -f $identity.Name)
Write-Host ("Effective token is administrator: {0}" -f $isAdministrator)
if ($isAdministrator) {
    throw 'This smoke test must be run from a non-elevated PowerShell session. Close the elevated console and reopen PowerShell normally.'
}

$compiler = Get-Command clang -ErrorAction SilentlyContinue
if ($null -eq $compiler) {
    throw 'Clang was not found. Install the project Windows build requirements and reopen PowerShell.'
}

$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force -Path $dist | Out-Null
$exe = Join-Path $dist 'WmiProcessSourceSmokeTest.exe'

$sourceFiles = @(
    'native/observed_event_queue.c',
    'native/observed_event_pipeline.c',
    'native/wmi_process_event.c',
    'native/wmi_process_source.c',
    'tests/windows/wmi_process_source_smoke_test.c'
)

$arguments = @(
    '-std=c11',
    '-O2',
    '-Wall',
    '-Wextra',
    '-Werror',
    '-I', (Join-Path $root 'native')
)
$arguments += @($sourceFiles | ForEach-Object { Join-Path $root $_ })
$arguments += @(
    '-lole32',
    '-loleaut32',
    '-lwbemuuid',
    '-o', $exe
)

Write-Host '== Compile native WMI worker smoke test =='
& $compiler.Source @arguments
if ($LASTEXITCODE -ne 0) {
    throw ("Clang failed to build WmiProcessSourceSmokeTest.exe (exit {0})." -f $LASTEXITCODE)
}

Write-Host '== Run WMI process start/stop test =='
& $exe
$testExitCode = $LASTEXITCODE
if ($testExitCode -ne 0) {
    throw ("WMI smoke test failed (exit {0}). Review the JSON result above. The test did not elevate or change system configuration." -f $testExitCode)
}

Write-Host 'WMI native worker smoke test passed.'
