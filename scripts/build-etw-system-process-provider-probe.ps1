$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$compiler = Get-Command clang -ErrorAction SilentlyContinue
if ($null -eq $compiler) {
    throw 'Clang was not found. Install the project Windows build requirements and reopen PowerShell.'
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\\Installer\\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) {
    throw "Visual Studio discovery tool was not found: $vswhere"
}
$vsInstall = (& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Select-Object -First 1)
if ([string]::IsNullOrWhiteSpace($vsInstall)) {
    throw 'The MSVC x64 tools installation was not found by vswhere.'
}
$vsDevCmd = Join-Path $vsInstall 'Common7\\Tools\\VsDevCmd.bat'
if (-not (Test-Path -LiteralPath $vsDevCmd -PathType Leaf)) {
    throw "Visual Studio environment initializer was not found: $vsDevCmd"
}

$commandLine = 'call "' + $vsDevCmd + '" -no_logo -host_arch=x64 -arch=x64 >nul && set'
$environmentLines = & $env:ComSpec /d /s /c $commandLine
if ($LASTEXITCODE -ne 0) {
    throw "VsDevCmd.bat failed to initialize the x64 build environment (exit $LASTEXITCODE)."
}
foreach ($line in $environmentLines) {
    $separator = $line.IndexOf('=')
    if ($separator -le 0) { continue }
    $name = $line.Substring(0, $separator)
    if ($name -in @('PATH', 'INCLUDE', 'LIB', 'LIBPATH')) {
        [Environment]::SetEnvironmentVariable($name, $line.Substring($separator + 1), 'Process')
    }
}
foreach ($required in @('INCLUDE', 'LIB')) {
    if ([string]::IsNullOrWhiteSpace([Environment]::GetEnvironmentVariable($required, 'Process'))) {
        throw "Visual Studio did not initialize the required $required environment variable."
    }
}

$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force -Path $dist | Out-Null
$exe = Join-Path $dist 'EtwSystemProcessProviderProbe.exe'
$source = Join-Path $root 'tests/windows/etw_system_process_provider_probe.c'
$arguments = @(
    '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
    $source, '-ladvapi32', '-lole32', '-o', $exe
)
Write-Host '== Compile ETW System Process Provider access probe =='
& $compiler.Source @arguments
if ($LASTEXITCODE -ne 0) {
    throw "Clang failed to build EtwSystemProcessProviderProbe.exe (exit $LASTEXITCODE)."
}
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
    throw "ETW probe executable was not created: $exe"
}
Write-Host "Built: $exe"
