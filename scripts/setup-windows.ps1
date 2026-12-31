[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$diagnosticsDir = Join-Path $root 'diagnostics'
New-Item -ItemType Directory -Force -Path $diagnosticsDir | Out-Null
$setupLog = Join-Path $diagnosticsDir 'setup.log'
try {
    Start-Transcript -Path $setupLog -Append | Out-Null
} catch {
    Write-Warning "Could not start transcript: $($_.Exception.Message)"
}

function Invoke-WingetInstall {
    param(
        [Parameter(Mandatory)][string]$PackageId,
        [string[]]$ExtraArguments = @()
    )

    Write-Host "== WinGet: $PackageId =="
    $arguments = @(
        'install', '--id', $PackageId, '--exact', '--source', 'winget',
        '--accept-package-agreements', '--accept-source-agreements'
    ) + $ExtraArguments
    & winget @arguments
    if ($LASTEXITCODE -ne 0) {
        throw "WinGet failed for $PackageId with exit code $LASTEXITCODE."
    }
}

function Refresh-ProcessPath {
    $machinePath = [Environment]::GetEnvironmentVariable('Path', 'Machine')
    $userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
    $extraPaths = @(
        (Join-Path $env:ProgramFiles 'LLVM\bin'),
        (Join-Path $env:LOCALAPPDATA 'Programs\Blood\bin'),
        (Join-Path $env:ProgramFiles 'Git\cmd'),
        (Join-Path $env:ProgramFiles 'Git\bin')
    )
    $env:Path = (@($machinePath, $userPath) + $extraPaths | Where-Object { $_ }) -join ';'
}

function Get-VsWherePath {
    $candidate = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $candidate) { return $candidate }
    return $null
}

$exitCode = 0
try {
    Write-Host '=== AppIsolation Windows 11 development setup ==='
    Write-Host 'This installs the pinned Blood compiler, LLVM and Microsoft C++ Build Tools.'
    Write-Host 'Visual Studio Build Tools may request UAC elevation. No security settings are changed.'

    if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
        throw 'WinGet was not found. Install or update Microsoft App Installer from the Microsoft Store, then reopen PowerShell.'
    }

    if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
        Invoke-WingetInstall -PackageId 'Git.Git'
        Refresh-ProcessPath
    }

    if (-not (Get-Command clang -ErrorAction SilentlyContinue) -or
        -not (Get-Command lld-link -ErrorAction SilentlyContinue)) {
        Invoke-WingetInstall -PackageId 'LLVM.LLVM'
        Refresh-ProcessPath
    }

    $vswhere = Get-VsWherePath
    $vcInstall = $null
    if ($vswhere) {
        $vcInstall = (& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Workload.VCTools -property installationPath 2>$null | Select-Object -First 1)
    }

    if (-not $vcInstall) {
        $anyVsInstall = $null
        if ($vswhere) {
            $anyVsInstall = (& $vswhere -latest -products '*' -property installationPath 2>$null | Select-Object -First 1)
        }

        if ($anyVsInstall) {
            $setupExe = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\setup.exe'
            if (-not (Test-Path -LiteralPath $setupExe)) {
                throw "Visual Studio Installer was found, but setup.exe is missing: $setupExe"
            }
            Write-Host '== Add the missing Visual C++ workload to the existing Visual Studio installation =='
            $vsArguments = @(
                'modify', '--installPath', $anyVsInstall,
                '--add', 'Microsoft.VisualStudio.Workload.VCTools',
                '--includeRecommended', '--quiet', '--wait', '--norestart'
            )
            & $setupExe @vsArguments
            if ($LASTEXITCODE -ne 0) {
                throw "Visual Studio Installer failed with exit code $LASTEXITCODE."
            }
        } else {
            Invoke-WingetInstall -PackageId 'Microsoft.VisualStudio.BuildTools' -ExtraArguments @(
                '--override',
                '--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended'
            )
        }
    }

    Refresh-ProcessPath

    Write-Host '== Install Blood 0.0.28 =='
    $bloodBin = Join-Path $env:LOCALAPPDATA 'Programs\Blood\bin'
    $bloodExe = Join-Path $bloodBin 'blood.exe'
    $bloodVersion = ''
    if (Test-Path -LiteralPath $bloodExe) {
        $bloodVersion = (& $bloodExe --version 2>&1 | Out-String).Trim()
    }

    if ($bloodVersion -notmatch '(?<![0-9.])v?0\.0\.28(?![0-9.])') {
        $installer = Join-Path $env:TEMP 'appisolation-blood-install-0.0.28.ps1'
        Invoke-WebRequest -Uri 'https://raw.githubusercontent.com/anomalyco/blood/v0.0.28/tools/install/install.ps1' -OutFile $installer
        & $installer -Version '0.0.28'
    }

    Refresh-ProcessPath

    foreach ($toolName in @('git', 'clang', 'lld-link', 'blood')) {
        if (-not (Get-Command $toolName -ErrorAction SilentlyContinue)) {
            throw "Required command '$toolName' is still not available. Close PowerShell, reopen it and rerun this script."
        }
    }

    $installedBloodVersion = (& blood --version 2>&1 | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or $installedBloodVersion -notmatch '(?<![0-9.])v?0\.0\.28(?![0-9.])') {
        throw "Expected Blood 0.0.28, got: $installedBloodVersion"
    }

    $vswhere = Get-VsWherePath
    if (-not $vswhere) {
        throw 'vswhere.exe is missing. Microsoft C++ Build Tools installation may not have completed.'
    }
    $vcInstall = (& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Workload.VCTools -property installationPath 2>$null | Select-Object -First 1)
    if (-not $vcInstall) {
        throw 'The Visual C++ Build Tools workload is not installed. Rerun this setup from an elevated PowerShell window and accept the installer prompt.'
    }

    $sdkRoot = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\Include'
    $sdkVersions = @()
    if (Test-Path -LiteralPath $sdkRoot) {
        $sdkVersions = @(Get-ChildItem -LiteralPath $sdkRoot -Directory -ErrorAction SilentlyContinue)
    }
    if ($sdkVersions.Count -eq 0) {
        throw 'Windows SDK headers were not found. Modify Visual Studio Build Tools and include a Windows 10/11 SDK.'
    }

    Write-Host '== Installed tool versions =='
    git --version
    clang --version | Select-Object -First 1
    lld-link --version | Select-Object -First 1
    blood --version

    Write-Host '== Build AppIsolation and run checks =='
    $expectedExe = Join-Path $root 'dist\AppIsolation.exe'
    if (Test-Path -LiteralPath $expectedExe) {
        Remove-Item -LiteralPath $expectedExe -Force
    }
    & (Join-Path $PSScriptRoot 'build.ps1')
    if ($LASTEXITCODE -and $LASTEXITCODE -ne 0) {
        throw "Build script returned exit code $LASTEXITCODE."
    }
    if (-not (Test-Path -LiteralPath $expectedExe -PathType Leaf)) {
        throw 'Build finished without creating dist\AppIsolation.exe.'
    }
    if ((Get-Item -LiteralPath $expectedExe).Length -le 0) {
        throw 'dist\AppIsolation.exe is empty.'
    }

    Write-Host ''
    Write-Host 'SETUP SUCCEEDED.'
    Write-Host "Application: $expectedExe"
    Write-Host 'The WMI runtime smoke test is intentionally not run here. Run it later from a NORMAL, non-elevated PowerShell session.'
} catch {
    $exitCode = 1
    Write-Error $_
} finally {
    try { Stop-Transcript | Out-Null } catch { }
}

try {
    & (Join-Path $PSScriptRoot 'collect-support-bundle.ps1')
} catch {
    Write-Warning "Could not create support bundle: $($_.Exception.Message)"
}

if ($exitCode -ne 0) {
    throw 'AppIsolation setup did not complete successfully. See diagnostics\setup.log.'
}
