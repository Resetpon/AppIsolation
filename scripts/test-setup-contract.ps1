#requires -Version 5.1
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$setupPath = Join-Path $PSScriptRoot 'setup-windows.ps1'
$buildPath = Join-Path $PSScriptRoot 'build.ps1'
$collectorPath = Join-Path $PSScriptRoot 'collect-support-bundle.ps1'
$wmiTestPath = Join-Path $PSScriptRoot 'test-wmi-process-source.ps1'
$wmiProbePath = Join-Path $PSScriptRoot 'probe-wmi-process-events.ps1'
$wmiBuildPath = Join-Path $PSScriptRoot 'build-wmi-process-source-smoke.ps1'
$etwProbeBuildPath = Join-Path $PSScriptRoot 'build-etw-system-process-provider-probe.ps1'
$etwProbeSourcePath = Join-Path $root 'tests/windows/etw_system_process_provider_probe.c'
$wmiSmokePath = Join-Path $root 'tests/windows/wmi_process_source_smoke_test.c'
$processSnapshotSourcePath = Join-Path $root 'native/process_snapshot_source.c'
$processSnapshotHeaderPath = Join-Path $root 'native/process_snapshot_source.h'
$processSnapshotSmokePath = Join-Path $root 'tests/windows/process_snapshot_source_smoke_test.c'
$processSnapshotBuildPath = Join-Path $PSScriptRoot 'build-process-snapshot-source-smoke.ps1'
$processSnapshotTestPath = Join-Path $PSScriptRoot 'test-process-snapshot-source.ps1'
$mainBloodPath = Join-Path $root 'main.blood'
$readmePath = Join-Path $root 'README.ru.md'
$gitIgnorePath = Join-Path $root '.gitignore'
$installBatPath = Join-Path $root 'INSTALL_WINDOWS.bat'

foreach ($path in @($setupPath, $buildPath, $collectorPath, $wmiTestPath, $wmiProbePath, $wmiBuildPath, $etwProbeBuildPath, $etwProbeSourcePath, $processSnapshotSourcePath, $processSnapshotHeaderPath, $processSnapshotSmokePath, $processSnapshotBuildPath, $processSnapshotTestPath, $readmePath, $gitIgnorePath, $installBatPath, $wmiSmokePath)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Setup contract test prerequisite is missing: $path"
    }
}

$setup = Get-Content -LiteralPath $setupPath -Raw
$build = Get-Content -LiteralPath $buildPath -Raw
$collector = Get-Content -LiteralPath $collectorPath -Raw
$wmiTest = Get-Content -LiteralPath $wmiTestPath -Raw
$wmiProbe = Get-Content -LiteralPath $wmiProbePath -Raw
$wmiBuild = Get-Content -LiteralPath $wmiBuildPath -Raw
$etwProbeBuild = Get-Content -LiteralPath $etwProbeBuildPath -Raw
$etwProbeSource = Get-Content -LiteralPath $etwProbeSourcePath -Raw
$wmiSmoke = Get-Content -LiteralPath $wmiSmokePath -Raw
$processSnapshotSource = Get-Content -LiteralPath $processSnapshotSourcePath -Raw
$processSnapshotHeader = Get-Content -LiteralPath $processSnapshotHeaderPath -Raw
$processSnapshotSmoke = Get-Content -LiteralPath $processSnapshotSmokePath -Raw
$processSnapshotBuild = Get-Content -LiteralPath $processSnapshotBuildPath -Raw
$processSnapshotTest = Get-Content -LiteralPath $processSnapshotTestPath -Raw
$mainBlood = Get-Content -LiteralPath $mainBloodPath -Raw
$readme = Get-Content -LiteralPath $readmePath -Raw
$gitIgnore = Get-Content -LiteralPath $gitIgnorePath -Raw
$installBat = Get-Content -LiteralPath $installBatPath -Raw

$checks = @(
    @{ Name = 'Rejects truncated Toolhelp snapshots as Activity comparison inputs'; Passed = ($mainBlood.Contains('next_inventory.truncated') -and $mainBlood.Contains('s.has_snapshot = true')) }
    @{ Name = 'Does not replace a complete Activity baseline with a truncated process table'; Passed = ($mainBlood.Contains('if !s.has_snapshot {') -and $mainBlood.Contains('no Activity comparison baseline was created')) }
    @{ Name = 'Activity exposes explicit Toolhelp polling Start/Stop controls'; Passed = ($mainBlood.Contains('StartProcessSnapshotSource') -and $mainBlood.Contains('StopProcessSnapshotSource')) }
    @{ Name = 'Activity creates a dedicated PROCESS_SNAPSHOT queue and starts the native worker at the configured interval'; Passed = ($mainBlood.Contains('ProcessSnapshotSource.start(') -and $mainBlood.Contains('s.snapshot_interval_ms') -and $mainBlood.Contains('5u32,')) }
    @{ Name = 'Activity polls worker metrics and drains its queue in bounded batches'; Passed = ($mainBlood.Contains('ProcessSnapshotSource.get_status(') -and $mainBlood.Contains('drain_snapshot_event_queue(') -and $mainBlood.Contains('OBSERVED_EVENT_TRANSFER_BATCH_CAPACITY')) }
    @{ Name = 'Activity captures final worker counters before native stop releases the context'; Passed = (($mainBlood.Split('ProcessSnapshotSource.get_status(').Count - 1) -ge 2) -and $mainBlood.Contains('Capture the latest counters before stop releases the native context') }
    @{ Name = 'Activity preserves worker handles after stop failure and destroys the queue only after successful stop'; Passed = ($mainBlood.Contains('ProcessSnapshotSource.stop(') -and $mainBlood.Contains('Keep both handles valid after timeout/failure') -and $mainBlood.Contains('EventPipeline.destroy(s.snapshot_queue_handle)')) }
    @{ Name = 'Activity suppresses manual process deltas while the Toolhelp worker is active'; Passed = $mainBlood.Contains('s.snapshot_source_handle != 0u64 || s.snapshot_queue_handle != 0u64') }
    @{ Name = 'Activity displays polling interval, sample loss, queue drops and last successful sample'; Passed = ($mainBlood.Contains('snapshot_last_success_display') -and $mainBlood.Contains('format_snapshot_last_success(') -and $mainBlood.Contains('snapshot_missed_samples') -and $mainBlood.Contains('snapshot_queue_dropped')) }
    @{ Name = 'Pins the Blood compiler to 0.0.28'; Passed = $setup.Contains('0.0.28') }
    @{ Name = 'Installs Git and LLVM through WinGet'; Passed = ($setup.Contains('Git.Git') -and $setup.Contains('LLVM.LLVM')) }
    @{ Name = 'Requires 64-bit Windows 11 x64'; Passed = ($setup.Contains('Is64BitOperatingSystem') -and $setup.Contains('PROCESSOR_ARCHITECTURE') -and $setup.Contains('BuildNumber')) }
    @{ Name = 'Requires Clang 16 or newer'; Passed = ($setup.Contains('clang version') -and $setup.Contains('$clangMajor -lt 16')) }
    @{ Name = 'Installs the Visual C++ workload'; Passed = $setup.Contains('Microsoft.VisualStudio.Workload.VCTools') }
    @{ Name = 'Uses the Community C++ workload ID for existing Visual Studio IDE editions'; Passed = ($setup.Contains('Microsoft.VisualStudio.Workload.NativeDesktop') -and $setup.Contains('Microsoft.VisualStudio.Product.BuildTools')) }
    @{ Name = 'Selects the standalone Build Tools workload ID only for the Build Tools product'; Passed = ($setup.Contains('$vsProductId -eq ''Microsoft.VisualStudio.Product.BuildTools''') -and $setup.Contains('$vcWorkloadId = ''Microsoft.VisualStudio.Workload.VCTools''') -and $setup.Contains('$vcWorkloadId = ''Microsoft.VisualStudio.Workload.NativeDesktop''')) }
    @{ Name = 'Verifies the same product-specific C++ workload after modification'; Passed = ($setup.Contains('-requires $vcWorkloadId -property installationPath') -and $setup.Contains('required C++ workload')) }
    @{ Name = 'Uses the official Visual Studio 2022 bootstrapper for product modifications'; Passed = ($setup.Contains('https://aka.ms/vs/17/release/vs_$edition.exe') -and $setup.Contains('Invoke-VisualStudioModify')) }
    @{ Name = 'Uses the product-matched Community, Professional, Enterprise or Build Tools bootstrapper'; Passed = ($setup.Contains("'Microsoft.VisualStudio.Product.Community' { 'community' }") -and $setup.Contains("'Microsoft.VisualStudio.Product.Professional' { 'professional' }") -and $setup.Contains("'Microsoft.VisualStudio.Product.Enterprise' { 'enterprise' }") -and $setup.Contains("'Microsoft.VisualStudio.Product.BuildTools' { 'buildtools' }")) }
    @{ Name = 'Verifies the downloaded bootstrapper Authenticode signature and Microsoft signer'; Passed = ($setup.Contains('Get-AuthenticodeSignature') -and $setup.Contains("SignerCertificate.Subject -notmatch 'CN=Microsoft Corporation'")) }
    @{ Name = 'Uses the Visual Studio 2022 Release channel for modifications'; Passed = $setup.Contains("'--channelId', 'VisualStudio.17.Release'") }
    @{ Name = 'Passes --wait to the bootstrapper and checks its completion exit code'; Passed = ($setup.Contains("'--includeRecommended', '--quiet', '--norestart', '--wait'") -and $setup.Contains('& $bootstrapperPath @arguments') -and $setup.Contains('Visual Studio 2022 bootstrapper failed with exit code')) }
    @{ Name = 'Does not invoke setup.exe directly for Visual Studio modifications'; Passed = (-not $setup.Contains('$setupExe')) }
    @{ Name = 'Uses the same waited bootstrapper helper for C++ workload and SDK additions'; Passed = (($setup.Split('Invoke-VisualStudioModify').Count - 1) -ge 3) }

    @{ Name = 'Installs Windows 11 SDK 26100'; Passed = $setup.Contains('Microsoft.VisualStudio.Component.Windows11SDK.26100') }
    @{ Name = 'Checks the MSVC x64 compiler and SDK libraries'; Passed = ($setup.Contains('Hostx64') -and $setup.Contains('libucrt.lib') -and $setup.Contains('Kernel32.Lib')) }
    @{ Name = 'Preserves the current PowerShell PATH'; Passed = ($setup.Contains('$env:Path -split') -and $setup.Contains('HashSet[string]')) }
    @{ Name = 'Refreshes machine/user PATH before checking whether Git and LLVM are installed'; Passed = (($setup.IndexOf('    Refresh-ProcessPath') -ge 0) -and ($setup.IndexOf('    Refresh-ProcessPath') -lt $setup.IndexOf('    if (-not (Get-Command git')) -and ($setup.IndexOf('    Refresh-ProcessPath') -lt $setup.IndexOf('    if (-not (Get-Command clang'))) }
    @{ Name = 'Includes the standard LLVM installation directory in PATH refresh'; Passed = ($setup.Contains('Join-Path $env:ProgramFiles') -and $setup.Contains('LLVM\bin')) }
    @{ Name = 'Creates a setup transcript and support bundle'; Passed = ($setup.Contains('Start-Transcript') -and $setup.Contains('collect-support-bundle.ps1')) }
    @{ Name = 'Uses collision-resistant support archive names'; Passed = $collector.Contains('yyyyMMdd-HHmmss-fff') }
    @{ Name = 'Redacts account and computer identifiers in setup logs'; Passed = ($collector.Contains('USERPROFILE') -and $collector.Contains('USERDOMAIN') -and $collector.Contains('COMPUTERNAME')) }
    @{ Name = 'Does not enumerate the process environment into diagnostics'; Passed = ($collector -notmatch 'Get-ChildItem\s+Env:') }
    @{ Name = 'Build uses fail-fast native command execution'; Passed = ($build.Contains('Invoke-CheckedNative') -and $build.Contains('$LASTEXITCODE')) }
    @{ Name = 'Build defaults Blood to the generic CPU target only when BLOOD_CPU is unset'; Passed = ($build.Contains("[Environment]::SetEnvironmentVariable('BLOOD_CPU', 'generic', 'Process')") -and $build.Contains('[string]::IsNullOrWhiteSpace($previousBloodCpu)')) }
    @{ Name = 'Build preserves an explicitly configured BLOOD_CPU value'; Passed = ($build.Contains('Using explicitly configured BLOOD_CPU=$previousBloodCpu') -and $build.Contains('$usingGenericBloodCpu')) }
    @{ Name = 'Build restores the process BLOOD_CPU environment after success or failure'; Passed = ($build.Contains('finally {') -and $build.Contains('[Environment]::SetEnvironmentVariable(''BLOOD_CPU'', $null, ''Process'')')) }
    @{ Name = 'Build refreshes machine/user PATH and includes the standard LLVM directory before resolving Clang'; Passed = ($build.Contains('function Refresh-ToolchainPath') -and $build.Contains('Join-Path $env:ProgramFiles ''LLVM\bin''') -and ($build.IndexOf('Refresh-ToolchainPath') -lt $build.IndexOf('$clangCommand = Get-Command clang'))) }
    @{ Name = 'Build runs Blood check, tests, lint and Windows build'; Passed = ($build.Contains("'check'") -and $build.Contains("'test'") -and $build.Contains("'lint'") -and $build.Contains("'build'")) }
    @{ Name = 'Build compiles the native WMI smoke harness'; Passed = $build.Contains('build-wmi-process-source-smoke.ps1') }
    @{ Name = 'Build compiles the unprivileged Toolhelp polling smoke harness'; Passed = $build.Contains('build-process-snapshot-source-smoke.ps1') }
    @{ Name = 'Snapshot source validates the 500–60000 ms interval'; Passed = ($processSnapshotSource.Contains('interval_ms < 500u') -and $processSnapshotSource.Contains('interval_ms > 60000u')) }
    @{ Name = 'Snapshot source uses the existing process snapshot and diff APIs'; Passed = ($processSnapshotSource.Contains('ai_process_snapshot(') -and $processSnapshotSource.Contains('ai_process_diff(')) }
    @{ Name = 'Snapshot source rejects truncated baselines and preserves source-loss state'; Passed = ($processSnapshotSource.Contains('current_count > AI_PROCESS_MAX_ROWS') -and $processSnapshotSource.Contains('source_loss_pending')) }
    @{ Name = 'Snapshot source retains resources when stop times out'; Passed = ($processSnapshotSource.Contains('WAIT_TIMEOUT) return AI_PROCESS_SNAPSHOT_SOURCE_STOP_TIMEOUT') -and $processSnapshotSource.Contains('ai_ps_remove_context(index, context)')) }
    @{ Name = 'Snapshot smoke harness refuses an elevated token and checks exact child PID start/stop'; Passed = ($processSnapshotSmoke.Contains('CheckTokenMembership') -and $processSnapshotSmoke.Contains('events[i].pid != pid') -and $processSnapshotSmoke.Contains('AI_EVENT_PROCESS_START') -and $processSnapshotSmoke.Contains('AI_EVENT_PROCESS_STOP')) }
    @{ Name = 'Toolhelp smoke runner refuses an elevated PowerShell session and executes the native harness'; Passed = ($processSnapshotTest.Contains('WindowsBuiltInRole]::Administrator') -and $processSnapshotTest.Contains('non-elevated') -and $processSnapshotTest.Contains('ProcessSnapshotSourceSmokeTest.exe')) }
    @{ Name = 'Toolhelp smoke runner saves machine results for the support bundle'; Passed = ($processSnapshotTest.Contains('process-snapshot-smoke.json') -and $processSnapshotTest.Contains('Tee-Object')) }
    @{ Name = 'Support bundle includes the Toolhelp polling runtime result'; Passed = ($collector.Contains('process-snapshot-smoke.json') -and $collector.Contains('Toolhelp polling runtime smoke test has not been run yet')) }
    @{ Name = 'Snapshot smoke build initializes the MSVC x64 environment'; Passed = ($processSnapshotBuild.Contains('VsDevCmd.bat') -and $processSnapshotBuild.Contains('-host_arch=x64 -arch=x64') -and $processSnapshotBuild.Contains('-ladvapi32')) }
    @{ Name = 'Build compiles the opt-in ETW System Process Provider access probe'; Passed = $build.Contains('build-etw-system-process-provider-probe.ps1') }
    @{ Name = 'ETW probe build initializes the MSVC x64 environment'; Passed = ($etwProbeBuild.Contains('VsDevCmd.bat') -and $etwProbeBuild.Contains('-host_arch=x64 -arch=x64') -and $etwProbeBuild.Contains("'INCLUDE', 'LIB'")) }
    @{ Name = 'ETW probe refuses an elevated token'; Passed = ($etwProbeSource.Contains('CheckTokenMembership') -and $etwProbeSource.Contains('Refusing to run: use a non-elevated PowerShell session')) }
    @{ Name = 'ETW probe uses a unique system-logger session and System Process Provider'; Passed = ($etwProbeSource.Contains('CoCreateGuid') -and $etwProbeSource.Contains('EVENT_TRACE_SYSTEM_LOGGER_MODE') -and $etwProbeSource.Contains('StartTraceW') -and $etwProbeSource.Contains('EnableTraceEx2') -and $etwProbeSource.Contains('ControlTraceW')) }
    @{ Name = 'ETW probe does not claim to test event delivery'; Passed = $etwProbeSource.Contains('\"event_delivery_tested\":false') }
    @{ Name = 'WMI smoke harness checks a 12-child parallel burst'; Passed = ($wmiSmoke.Contains('#define TEST_CHILD_COUNT 12u') -and $wmiSmoke.Contains('AI_EVENT_PROCESS_START') -and $wmiSmoke.Contains('AI_EVENT_PROCESS_STOP')) }
    @{ Name = 'WMI runtime test explicitly rejects an elevated shell'; Passed = ($wmiTest.Contains('WindowsBuiltInRole]::Administrator') -and $wmiTest.Contains('non-elevated')) }
    @{ Name = 'WMI preflight reports the exact failing stage'; Passed = ($wmiProbe.Contains('failure_stage') -and $wmiProbe.Contains('Start Win32_ProcessStartTrace subscription') -and $wmiProbe.Contains('Start Win32_ProcessStopTrace subscription')) }
    @{ Name = 'WMI preflight reports HRESULT and ManagementStatus diagnostics'; Passed = ($wmiProbe.Contains('failure_hresult_hex') -and $wmiProbe.Contains('failure_management_status') -and $wmiProbe.Contains('Get-WmiExceptionDetails')) }
    @{ Name = 'WMI preflight preserves the original WaitForNextEvent exception'; Passed = ($wmiProbe.Contains('$Watcher.WaitForNextEvent()') -and -not $wmiProbe.Contains('$lastError = $_.Exception.Message')) }
    @{ Name = 'WMI smoke build initializes the MSVC x64 environment before invoking Clang'; Passed = ($wmiBuild.Contains('VsDevCmd.bat') -and $wmiBuild.Contains('-host_arch=x64 -arch=x64') -and $wmiBuild.Contains("'INCLUDE', 'LIB'")) }
    @{ Name = 'README documents the full bootstrap command'; Passed = ($readme.Contains('scripts\setup-windows.ps1') -and $readme.Contains('scripts\collect-support-bundle.ps1')) }
    @{ Name = 'Existing repository bootstrap verifies origin and refuses dirty worktrees'; Passed = ($readme.Contains('remote get-url origin') -and $readme.Contains('status --porcelain') -and $readme.Contains('unexpected Git origin')) }
    @{ Name = 'Local diagnostics are excluded from Git'; Passed = $gitIgnore.Contains('diagnostics/') }
    @{ Name = 'Double-click installer delegates to the canonical setup script'; Passed = ($installBat.Contains('setup-windows.ps1') -and $installBat.Contains('-ExecutionPolicy Bypass') -and $installBat.Contains('%ERRORLEVEL%')) }
)

$failed = 0
foreach ($check in $checks) {
    if ($check.Passed) {
        Write-Host ("Setup contract OK: {0}" -f $check.Name)
    } else {
        Write-Host ("Setup contract FAILED: {0}" -f $check.Name) -ForegroundColor Red
        $failed++
    }
}

if ($failed -gt 0) {
    throw ("{0} Windows setup contract check(s) failed." -f $failed)
}

Write-Host ("Windows setup contract passed: {0} checks." -f $checks.Count)
