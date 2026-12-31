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

& (Join-Path $PSScriptRoot 'build-wmi-process-source-smoke.ps1')
if ($LASTEXITCODE -ne 0) {
    throw 'WMI smoke-test executable compilation failed.'
}

$exe = Join-Path $root 'dist\WmiProcessSourceSmokeTest.exe'
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
    throw 'The WMI smoke-test executable was not created.'
}

Write-Host '== Run WMI process start/stop test =='
$diagnosticsDir = Join-Path $root 'diagnostics'
New-Item -ItemType Directory -Force -Path $diagnosticsDir | Out-Null
$resultPath = Join-Path $diagnosticsDir 'wmi-process-smoke.json'
$smokeOutput = & $exe 2>&1
$testExitCode = $LASTEXITCODE
$smokeOutput | Tee-Object -FilePath $resultPath -Append
if ($testExitCode -ne 0) {
    throw ("WMI smoke test failed (exit {0}). Review the JSON result above. The test did not elevate or change system configuration." -f $testExitCode)
}

Write-Host 'WMI native worker smoke test passed.'
