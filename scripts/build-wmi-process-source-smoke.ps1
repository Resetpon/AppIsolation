$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$compiler = Get-Command clang -ErrorAction SilentlyContinue
if ($null -eq $compiler) {
    throw 'Clang was not found. Install the project Windows build requirements and reopen PowerShell.'
}

# The ordinary PowerShell session does not inherit the MSVC/Windows SDK
# INCLUDE and LIB variables. Initialize the supported x64 compiler environment
# explicitly so Clang can resolve the CRT, Windows headers and import libraries.
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) {
    throw "Visual Studio discovery tool was not found: $vswhere"
}

$vsInstall = (& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Select-Object -First 1)
if ([string]::IsNullOrWhiteSpace($vsInstall)) {
    throw 'The MSVC x64 tools installation was not found by vswhere.'
}

$vsDevCmd = Join-Path $vsInstall 'Common7\Tools\VsDevCmd.bat'
if (-not (Test-Path -LiteralPath $vsDevCmd -PathType Leaf)) {
    throw "Visual Studio environment initializer was not found: $vsDevCmd"
}

Write-Host '== Initialize MSVC x64 and Windows SDK environment for Clang =='
$commandLine = 'call "' + $vsDevCmd + '" -no_logo -host_arch=x64 -arch=x64 >nul && set'
$environmentLines = & $env:ComSpec /d /s /c $commandLine
if ($LASTEXITCODE -ne 0) {
    throw "VsDevCmd.bat failed to initialize the x64 build environment (exit $LASTEXITCODE)."
}

$imported = 0
foreach ($line in $environmentLines) {
    $separator = $line.IndexOf('=')
    if ($separator -le 0) { continue }

    $name = $line.Substring(0, $separator)
    if ($name -in @('PATH', 'INCLUDE', 'LIB', 'LIBPATH', 'VCToolsInstallDir', 'WindowsSdkDir', 'WindowsSDKVersion', 'UCRTVersion')) {
        [Environment]::SetEnvironmentVariable($name, $line.Substring($separator + 1), 'Process')
        $imported++
    }
}

foreach ($required in @('INCLUDE', 'LIB')) {
    if ([string]::IsNullOrWhiteSpace([Environment]::GetEnvironmentVariable($required, 'Process'))) {
        throw "Visual Studio did not initialize the required $required environment variable."
    }
}

Write-Host "Imported $imported MSVC environment entries."
Write-Host "MSVC include path configured: $([bool]$env:INCLUDE)"
Write-Host "MSVC library path configured: $([bool]$env:LIB)"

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
