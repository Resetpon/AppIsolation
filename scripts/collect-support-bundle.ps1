[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$diagnosticsDir = Join-Path $root 'diagnostics'
New-Item -ItemType Directory -Force -Path $diagnosticsDir | Out-Null

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
$workDir = Join-Path $diagnosticsDir ("support-" + $stamp)
New-Item -ItemType Directory -Force -Path $workDir | Out-Null

$reportPath = Join-Path $workDir 'system-report.txt'
$os = Get-CimInstance Win32_OperatingSystem
$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
$admin = ([Security.Principal.WindowsPrincipal]::new(
    [Security.Principal.WindowsIdentity]::GetCurrent()
)).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
$vswherePath = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsInstallPath = $null
if (Test-Path -LiteralPath $vswherePath) {
    $vsInstallPath = (& $vswherePath -latest -products '*' -requires Microsoft.VisualStudio.Workload.VCTools -property installationPath 2>$null | Select-Object -First 1)
}
$sdkIncludePath = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\Include'
$sdk26100 = @()
if (Test-Path -LiteralPath $sdkIncludePath) {
    $sdk26100 = @(Get-ChildItem -LiteralPath $sdkIncludePath -Directory -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match '^10\.0\.26100\.' } |
        Select-Object -ExpandProperty Name)
}

function Get-ToolVersion {
    param([string]$Name, [string[]]$Arguments = @('--version'))
    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if (-not $command) { return ($Name + ': NOT FOUND') }
    try {
        $output = & $command.Source @Arguments 2>&1 | Out-String
        return ($Name + ':' + [Environment]::NewLine + $output.Trim())
    } catch {
        return ($Name + ': ERROR ' + $_.Exception.Message)
    }
}

@(
    'AppIsolation support report'
    "Collected UTC: $([DateTime]::UtcNow.ToString('o'))"
    "Windows: $($os.Caption)"
    "Windows version/build: $($os.Version) / $($os.BuildNumber)"
    "OS architecture: $($os.OSArchitecture)"
    "CPU: $($cpu.Name)"
    "PowerShell: $($PSVersionTable.PSVersion)"
    "Current shell elevated: $admin"
    "Visual Studio C++ Build Tools: $(if ($vsInstallPath) { $vsInstallPath } else { 'NOT FOUND' })"
    "Windows 11 SDK 26100: $(if ($sdk26100.Count -gt 0) { $sdk26100 -join ', ' } else { 'NOT FOUND' })"
    ''
    (Get-ToolVersion 'git')
    ''
    (Get-ToolVersion 'clang')
    ''
    (Get-ToolVersion 'lld-link')
    ''
    (Get-ToolVersion 'blood')
) | Set-Content -LiteralPath $reportPath -Encoding UTF8

$gitReport = Join-Path $workDir 'git-state.txt'
if (Test-Path -LiteralPath (Join-Path $root '.git')) {
    $gitBranch = (& git -C $root branch --show-current 2>&1 | Out-String).Trim()
    $gitCommit = (& git -C $root rev-parse --short HEAD 2>&1 | Out-String).Trim()
    $gitStatus = (& git -C $root status --short --branch 2>&1 | Out-String).Trim()
    @("Branch: $gitBranch", "Commit: $gitCommit", '', $gitStatus) |
        Set-Content -LiteralPath $gitReport -Encoding UTF8
} else {
    'Git repository metadata not found.' | Set-Content -LiteralPath $gitReport -Encoding UTF8
}

$setupLog = Join-Path $diagnosticsDir 'setup.log'
if (Test-Path -LiteralPath $setupLog) {
    $content = Get-Content -LiteralPath $setupLog -Raw
    if ($env:USERDOMAIN -and $env:USERNAME) {
        $domainIdentity = $env:USERDOMAIN + '\' + $env:USERNAME
        $content = $content.Replace($domainIdentity, '<USER>')
    }
    if ($env:USERPROFILE) { $content = $content.Replace($env:USERPROFILE, '%USERPROFILE%') }
    if ($env:USERNAME) { $content = $content.Replace($env:USERNAME, '<USER>') }
    if ($env:COMPUTERNAME) { $content = $content.Replace($env:COMPUTERNAME, '<COMPUTER>') }
    Set-Content -LiteralPath (Join-Path $workDir 'setup.log') -Value $content -Encoding UTF8
}

$wmiResult = Join-Path $diagnosticsDir 'wmi-process-smoke.json'
if (Test-Path -LiteralPath $wmiResult) {
    Copy-Item -LiteralPath $wmiResult -Destination (Join-Path $workDir 'wmi-process-smoke.json') -Force
} else {
    'WMI runtime smoke test has not been run yet.' |
        Set-Content -LiteralPath (Join-Path $workDir 'wmi-test-not-run.txt') -Encoding UTF8
}

$snapshotResult = Join-Path $diagnosticsDir 'process-snapshot-smoke.json'
if (Test-Path -LiteralPath $snapshotResult) {
    Copy-Item -LiteralPath $snapshotResult -Destination (Join-Path $workDir 'process-snapshot-smoke.json') -Force
} else {
    'Toolhelp polling runtime smoke test has not been run yet.' |
        Set-Content -LiteralPath (Join-Path $workDir 'process-snapshot-test-not-run.txt') -Encoding UTF8
}

$zipPath = Join-Path $diagnosticsDir ("AppIsolation-support-" + $stamp + ".zip")
Compress-Archive -Path (Join-Path $workDir '*') -DestinationPath $zipPath -CompressionLevel Optimal
Remove-Item -LiteralPath $workDir -Recurse -Force
Write-Host "Support bundle created: $zipPath"
