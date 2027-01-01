#requires -Version 5.1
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
    # Preserve transient caller PATH entries while making newly installed tools visible.
    $machinePath = [Environment]::GetEnvironmentVariable('Path', 'Machine')
    $userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
    $extraPaths = @(
        (Join-Path $env:ProgramFiles 'LLVM\bin'),
        (Join-Path $env:LOCALAPPDATA 'Programs\Blood\bin'),
        (Join-Path $env:ProgramFiles 'Git\cmd'),
        (Join-Path $env:ProgramFiles 'Git\bin')
    )
    $seen = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
    $ordered = [System.Collections.Generic.List[string]]::new()
    foreach ($entry in @($env:Path -split ';') + @($machinePath -split ';') + @($userPath -split ';') + $extraPaths) {
        if ([string]::IsNullOrWhiteSpace($entry)) { continue }
        $candidate = $entry.Trim()
        if ($seen.Add($candidate)) { $ordered.Add($candidate) }
    }
    $env:Path = $ordered -join ';'
}

function Get-VsWherePath {
    $candidate = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $candidate) { return $candidate }
    return $null
}

function Invoke-VisualStudioModify {
    param(
        [Parameter(Mandatory)][string]$ProductId,
        [Parameter(Mandatory)][string]$InstallPath,
        [Parameter(Mandatory)][string[]]$Components
    )

    # Use the product-matched Visual Studio 2022 bootstrapper. The bootstrapper
    # supports --wait; setup.exe does not and can return before modification ends.
    $edition = switch ($ProductId) {
        'Microsoft.VisualStudio.Product.Community' { 'community' }
        'Microsoft.VisualStudio.Product.Professional' { 'professional' }
        'Microsoft.VisualStudio.Product.Enterprise' { 'enterprise' }
        'Microsoft.VisualStudio.Product.BuildTools' { 'buildtools' }
        default { throw "Unsupported Visual Studio product ID: $ProductId" }
    }

    $bootstrapperUri = "https://aka.ms/vs/17/release/vs_$edition.exe"
    $bootstrapperPath = Join-Path $env:TEMP "appisolation-vs2022-$edition.exe"
    if (-not (Test-Path -LiteralPath $bootstrapperPath -PathType Leaf)) {
        Write-Host "Downloading the official Visual Studio 2022 $edition bootstrapper."
        Invoke-WebRequest -UseBasicParsing -Uri $bootstrapperUri -OutFile $bootstrapperPath
    }

    $signature = Get-AuthenticodeSignature -FilePath $bootstrapperPath
    if ($signature.Status -ne 'Valid' -or
        $null -eq $signature.SignerCertificate -or
        $signature.SignerCertificate.Subject -notmatch 'CN=Microsoft Corporation') {
        Remove-Item -LiteralPath $bootstrapperPath -Force -ErrorAction SilentlyContinue
        throw "The Visual Studio bootstrapper signature is not valid or is not issued to Microsoft: $bootstrapperPath"
    }

    $arguments = @(
        'modify',
        '--installPath', $InstallPath,
        '--channelId', 'VisualStudio.17.Release'
    )
    foreach ($component in $Components) {
        if ([string]::IsNullOrWhiteSpace($component)) {
            throw 'A Visual Studio component ID cannot be empty.'
        }
        $arguments += @('--add', $component)
    }
    $arguments += @('--includeRecommended', '--quiet', '--norestart', '--wait')

    Write-Host "== Modify Visual Studio $ProductId and wait for completion =="
    & $bootstrapperPath @arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Visual Studio 2022 bootstrapper failed with exit code $LASTEXITCODE for $ProductId."
    }
}

$exitCode = 0
try {
    Write-Host '=== AppIsolation Windows 11 development setup ==='
    Write-Host 'This installs the pinned Blood compiler, LLVM and Microsoft C++ Build Tools.'
    Write-Host 'Visual Studio Build Tools may request UAC elevation. No security settings are changed.'

    if (-not [Environment]::Is64BitOperatingSystem -or -not [Environment]::Is64BitProcess) {
        throw 'Run this installer from 64-bit PowerShell on a 64-bit Windows installation.'
    }
    if ($env:PROCESSOR_ARCHITECTURE -ne 'AMD64') {
        throw "AppIsolation currently targets Windows x64. Detected architecture: $env:PROCESSOR_ARCHITECTURE"
    }
    $osInfo = Get-CimInstance -ClassName Win32_OperatingSystem -ErrorAction Stop
    if ([int]$osInfo.BuildNumber -lt 22000 -or [int]$osInfo.ProductType -ne 1) {
        throw "Windows 11 desktop x64 is required. Detected: $($osInfo.Caption), build $($osInfo.BuildNumber)."
    }

    if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
        throw 'WinGet was not found. Install or update Microsoft App Installer from the Microsoft Store, then reopen PowerShell.'
    }

    # The current PowerShell process may not have inherited a newly installed LLVM PATH.
    # Refresh before probing commands so an existing C:\Program Files\LLVM install is reused.
    Refresh-ProcessPath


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
    $anyVsInstall = $null
    $vsProductId = $null
    $vcWorkloadId = $null
    if ($vswhere) {
        $anyVsInstall = (& $vswhere -latest -products '*' -property installationPath 2>$null | Select-Object -First 1)
        $vsProductId = (& $vswhere -latest -products '*' -property productId 2>$null | Select-Object -First 1)
        if ($anyVsInstall) {
            # Workload IDs differ by Visual Studio product:
            # Community/Professional/Enterprise use NativeDesktop; standalone Build Tools use VCTools.
            if ($vsProductId -eq 'Microsoft.VisualStudio.Product.BuildTools') {
                $vcWorkloadId = 'Microsoft.VisualStudio.Workload.VCTools'
            } else {
                $vcWorkloadId = 'Microsoft.VisualStudio.Workload.NativeDesktop'
            }
            $vcInstall = (& $vswhere -latest -products '*' -requires $vcWorkloadId -property installationPath 2>$null | Select-Object -First 1)
        }
    }

    if (-not $vcInstall) {
        if ($anyVsInstall) {
            Write-Host "== Add the missing C++ workload ($vcWorkloadId) to $vsProductId =="
            Invoke-VisualStudioModify -ProductId $vsProductId -InstallPath $anyVsInstall -Components @(
                $vcWorkloadId,
                'Microsoft.VisualStudio.Component.Windows11SDK.26100'
            )
        } else {
            $vcWorkloadId = 'Microsoft.VisualStudio.Workload.VCTools'
            Invoke-WingetInstall -PackageId 'Microsoft.VisualStudio.BuildTools' -ExtraArguments @(
                '--override',
                '--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --add Microsoft.VisualStudio.Component.Windows11SDK.26100 --includeRecommended'
            )
        }
    }

    Refresh-ProcessPath

    Write-Host '== Verify Clang toolchain =='
    $clangOutput = (& clang --version 2>&1 | Out-String)
    if ($LASTEXITCODE -ne 0) {
        throw 'Could not query Clang. Install LLVM 16 or newer.'
    }
    $clangVersionMatch = [regex]::Match($clangOutput, '(?im)\bclang version\s+(\d+)\.')
    if (-not $clangVersionMatch.Success) {
        throw 'Could not determine the installed Clang version. Install LLVM 16 or newer.'
    }
    $clangMajor = [int]$clangVersionMatch.Groups[1].Value
    if ($clangMajor -lt 16) {
        Write-Host "Clang $clangMajor is too old; upgrading LLVM through WinGet."
        & winget upgrade --id LLVM.LLVM --exact --source winget --accept-package-agreements --accept-source-agreements
        if ($LASTEXITCODE -ne 0) {
            throw 'LLVM upgrade failed. Update LLVM.LLVM with WinGet and rerun setup.'
        }
        Refresh-ProcessPath
        $clangOutput = (& clang --version 2>&1 | Out-String)
        if ($LASTEXITCODE -ne 0) {
            throw 'Could not query Clang after the LLVM upgrade.'
        }
        $clangVersionMatch = [regex]::Match($clangOutput, '(?im)\bclang version\s+(\d+)\.')
        if (-not $clangVersionMatch.Success) {
            throw 'Could not verify Clang after the LLVM upgrade.'
        }
        $clangMajor = [int]$clangVersionMatch.Groups[1].Value
        if ($clangMajor -lt 16) { throw "Clang 16 or newer is required; found version $clangMajor." }
    }
    Write-Host "Clang major version: $clangMajor"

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
    $vsProductId = (& $vswhere -latest -products '*' -property productId 2>$null | Select-Object -First 1)
    if ($vsProductId -eq 'Microsoft.VisualStudio.Product.BuildTools') {
        $vcWorkloadId = 'Microsoft.VisualStudio.Workload.VCTools'
    } else {
        $vcWorkloadId = 'Microsoft.VisualStudio.Workload.NativeDesktop'
    }
    $vcInstall = (& $vswhere -latest -products '*' -requires $vcWorkloadId -property installationPath 2>$null | Select-Object -First 1)
    if (-not $vcInstall) {
        throw "The required C++ workload ($vcWorkloadId) was not found in $vsProductId. Open Visual Studio Installer, modify this installation, and add the 'Desktop development with C++' workload."
    }

    $sdkRoot = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10'
    $sdkIncludeRoot = Join-Path $sdkRoot 'Include'
    $sdkLibRoot = Join-Path $sdkRoot 'Lib'
    $sdkComponent = 'Microsoft.VisualStudio.Component.Windows11SDK.26100'
    $sdkVersion = $null

    if (Test-Path -LiteralPath $sdkIncludeRoot) {
        $sdkCandidates = @(Get-ChildItem -LiteralPath $sdkIncludeRoot -Directory -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match '^10\.0\.26100\.' } |
            Sort-Object Name -Descending)
        foreach ($candidate in $sdkCandidates) {
            $includeVersion = $candidate.FullName
            $libVersion = Join-Path $sdkLibRoot $candidate.Name
            $requiredSdkFiles = @(
                (Join-Path $includeVersion 'um\Windows.h'),
                (Join-Path $includeVersion 'shared\windef.h'),
                (Join-Path $includeVersion 'ucrt\corecrt.h'),
                (Join-Path $libVersion 'um\x64\Kernel32.Lib'),
                (Join-Path $libVersion 'ucrt\x64\libucrt.lib')
            )
            if (@($requiredSdkFiles | Where-Object { -not (Test-Path -LiteralPath $_) }).Count -eq 0) {
                $sdkVersion = $candidate.Name
                break
            }
        }
    }

    if (-not $sdkVersion) {
        Write-Host "== Add the required Windows 11 SDK component: $sdkComponent =="
        Invoke-VisualStudioModify -ProductId $vsProductId -InstallPath $vcInstall -Components @($sdkComponent)

        if (Test-Path -LiteralPath $sdkIncludeRoot) {
            $sdkCandidates = @(Get-ChildItem -LiteralPath $sdkIncludeRoot -Directory -ErrorAction SilentlyContinue |
                Where-Object { $_.Name -match '^10\.0\.26100\.' } |
                Sort-Object Name -Descending)
            foreach ($candidate in $sdkCandidates) {
                $includeVersion = $candidate.FullName
                $libVersion = Join-Path $sdkLibRoot $candidate.Name
                $requiredSdkFiles = @(
                    (Join-Path $includeVersion 'um\Windows.h'),
                    (Join-Path $includeVersion 'shared\windef.h'),
                    (Join-Path $includeVersion 'ucrt\corecrt.h'),
                    (Join-Path $libVersion 'um\x64\Kernel32.Lib'),
                    (Join-Path $libVersion 'ucrt\x64\libucrt.lib')
                )
                if (@($requiredSdkFiles | Where-Object { -not (Test-Path -LiteralPath $_) }).Count -eq 0) {
                    $sdkVersion = $candidate.Name
                    break
                }
            }
        }
    }

    if (-not $sdkVersion) {
        throw 'The Windows 11 SDK 26100 headers and x64 libraries were not found after Visual Studio installation.'
    }

    $vcToolsRoot = Join-Path $vcInstall 'VC\Tools\MSVC'
    $x64Compiler = @(Get-ChildItem -Path (Join-Path $vcToolsRoot '*\bin\Hostx64\x64\cl.exe') -File -ErrorAction SilentlyContinue)
    if ($x64Compiler.Count -eq 0) {
        throw 'The MSVC x64 compiler (Hostx64\x64\cl.exe) is missing from the selected Visual Studio installation.'
    }

    Write-Host "Windows 11 SDK: $sdkVersion"
    Write-Host "MSVC x64 compiler: $($x64Compiler[0].FullName)"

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
    Write-Host "SETUP FAILED: $($_.Exception.Message)" -ForegroundColor Red
    Write-Host ($_ | Out-String)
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
