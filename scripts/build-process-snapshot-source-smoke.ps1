$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$compiler = Get-Command clang -ErrorAction SilentlyContinue
if ($null -eq $compiler) { throw 'Clang was not found. Install the project Windows build requirements and reopen PowerShell.' }
$vswhere = Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::ProgramFilesX86)) 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) { throw "Visual Studio discovery tool was not found: $vswhere" }
$vsInstall = (& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Select-Object -First 1)
if ([string]::IsNullOrWhiteSpace($vsInstall)) { throw 'The MSVC x64 tools installation was not found by vswhere.' }
$vsDevCmd = Join-Path $vsInstall 'Common7\Tools\VsDevCmd.bat'
if (-not (Test-Path -LiteralPath $vsDevCmd -PathType Leaf)) { throw "Visual Studio environment initializer was not found: $vsDevCmd" }
$commandLine = 'call "' + $vsDevCmd + '" -no_logo -host_arch=x64 -arch=x64 >nul && set'
$environmentLines = & $env:ComSpec /d /s /c $commandLine
if ($LASTEXITCODE -ne 0) { throw "VsDevCmd.bat failed to initialize the x64 build environment (exit $LASTEXITCODE)." }
foreach ($line in $environmentLines) { $separator = $line.IndexOf('='); if ($separator -le 0) { continue }; $name = $line.Substring(0,$separator); if ($name -in @('PATH','INCLUDE','LIB','LIBPATH','VCToolsInstallDir','WindowsSdkDir','WindowsSDKVersion','UCRTVersion')) { [Environment]::SetEnvironmentVariable($name,$line.Substring($separator+1),'Process') } }
foreach ($required in @('INCLUDE','LIB')) { if ([string]::IsNullOrWhiteSpace([Environment]::GetEnvironmentVariable($required,'Process'))) { throw "Visual Studio did not initialize $required." } }
$dist = Join-Path $root 'dist'; New-Item -ItemType Directory -Force -Path $dist | Out-Null
$exe = Join-Path $dist 'ProcessSnapshotSourceSmokeTest.exe'
$sources = @('native/windows_probe.c','native/observed_event_queue.c','native/observed_event_pipeline.c','native/process_snapshot_source.c','tests/windows/process_snapshot_source_smoke_test.c')
$clangArguments = @('-std=c11','-O2','-Wall','-Wextra','-Werror','-I',(Join-Path $root 'native'))
$clangArguments += @($sources | ForEach-Object { Join-Path $root $_ }); $clangArguments += @('-ladvapi32','-liphlpapi','-o',$exe)
& $compiler.Source @clangArguments
if ($LASTEXITCODE -ne 0) { throw "Clang failed to build ProcessSnapshotSourceSmokeTest.exe (exit $LASTEXITCODE)." }
Write-Host "Built: $exe"
