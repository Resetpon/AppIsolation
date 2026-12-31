$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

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

Write-Host '== Compile native WMI process source smoke test =='
& $compiler.Source @arguments
if ($LASTEXITCODE -ne 0) {
    throw ("Clang failed to build WmiProcessSourceSmokeTest.exe (exit {0})." -f $LASTEXITCODE)
}

Write-Host ("Built: {0}" -f $exe)
