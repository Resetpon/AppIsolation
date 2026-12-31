#requires -Version 5.1
[CmdletBinding()]
param(
    [ValidateRange(3, 60)]
    [int]$TimeoutSeconds = 15
)

$ErrorActionPreference = 'Stop'

function Get-EventPropertyValue {
    param(
        [Parameter(Mandatory = $true)]
        [object]$EventObject,
        [Parameter(Mandatory = $true)]
        [string]$Name
    )

    $property = $EventObject.Properties[$Name]
    if ($null -eq $property) { return $null }
    return $property.Value
}

function Wait-ForMatchingProcessEvent {
    param(
        [Parameter(Mandatory = $true)]
        [object]$Watcher,
        [Parameter(Mandatory = $true)]
        [uint32]$ExpectedProcessId,
        [Parameter(Mandatory = $true)]
        [int]$TimeoutSeconds
    )

    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    $lastError = $null

    while ([DateTime]::UtcNow -lt $deadline) {
        $remaining = [Math]::Max(1, [int]($deadline - [DateTime]::UtcNow).TotalMilliseconds)
        $Watcher.Options.Timeout = [TimeSpan]::FromMilliseconds($remaining)

        try {
            $eventObject = $Watcher.WaitForNextEvent()
        }
        catch {
            $lastError = $_.Exception.Message
            break
        }

        $processId = Get-EventPropertyValue -EventObject $eventObject -Name 'ProcessID'
        if ($null -ne $processId -and [uint32]$processId -eq $ExpectedProcessId) {
            $summary = [ordered]@{
                observed       = $true
                process_id     = [uint32]$processId
                parent_process_id = Get-EventPropertyValue -EventObject $eventObject -Name 'ParentProcessID'
                process_name   = Get-EventPropertyValue -EventObject $eventObject -Name 'ProcessName'
                session_id     = Get-EventPropertyValue -EventObject $eventObject -Name 'SessionID'
                time_created   = Get-EventPropertyValue -EventObject $eventObject -Name 'TIME_CREATED'
                exit_status    = Get-EventPropertyValue -EventObject $eventObject -Name 'ExitStatus'
                error          = $null
            }
            $eventObject.Dispose()
            return $summary
        }

        $eventObject.Dispose()
    }

    return [ordered]@{
        observed   = $false
        process_id = $ExpectedProcessId
        error      = $lastError
    }
}

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
$isAdministrator = $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

$startWatcher = $null
$stopWatcher = $null
$child = $null
$startSubscriptionStarted = $false
$stopSubscriptionStarted = $false
$startResult = $null
$stopResult = $null
$failure = $null
$childPid = [uint32]0

try {
    Add-Type -AssemblyName System.Management

    $scope = [System.Management.ManagementScope]::new('\\.\root\CIMV2')
    $startQuery = [System.Management.WqlEventQuery]::new('SELECT * FROM Win32_ProcessStartTrace')
    $stopQuery = [System.Management.WqlEventQuery]::new('SELECT * FROM Win32_ProcessStopTrace')

    $startWatcher = [System.Management.ManagementEventWatcher]::new($scope, $startQuery)
    $stopWatcher = [System.Management.ManagementEventWatcher]::new($scope, $stopQuery)

    # Start both subscriptions before creating the test process.
    $startWatcher.Start()
    $startSubscriptionStarted = $true
    $stopWatcher.Start()
    $stopSubscriptionStarted = $true

    $processInfo = [System.Diagnostics.ProcessStartInfo]::new()
    $processInfo.FileName = $env:ComSpec
    $processInfo.Arguments = '/d /c "ping -n 3 127.0.0.1 > nul"'
    $processInfo.UseShellExecute = $false
    $processInfo.CreateNoWindow = $true

    $child = [System.Diagnostics.Process]::Start($processInfo)
    if ($null -eq $child) { throw 'Could not start the short-lived test process.' }
    $childPid = [uint32]$child.Id
    if (-not $child.WaitForExit(10000)) {
        try { $child.Kill() } catch { }
        throw 'The short-lived test process did not exit within 10 seconds.'
    }

    $startResult = Wait-ForMatchingProcessEvent -Watcher $startWatcher -ExpectedProcessId $childPid -TimeoutSeconds $TimeoutSeconds
    $stopResult = Wait-ForMatchingProcessEvent -Watcher $stopWatcher -ExpectedProcessId $childPid -TimeoutSeconds $TimeoutSeconds
}
catch {
    $failure = $_.Exception.Message
}
finally {
    if ($null -ne $child) { $child.Dispose() }

    if ($null -ne $startWatcher) {
        if ($startSubscriptionStarted) {
            try { $startWatcher.Stop() } catch { if ($null -eq $failure) { $failure = $_.Exception.Message } }
        }
        try { $startWatcher.Dispose() } catch { if ($null -eq $failure) { $failure = $_.Exception.Message } }
    }

    if ($null -ne $stopWatcher) {
        if ($stopSubscriptionStarted) {
            try { $stopWatcher.Stop() } catch { if ($null -eq $failure) { $failure = $_.Exception.Message } }
        }
        try { $stopWatcher.Dispose() } catch { if ($null -eq $failure) { $failure = $_.Exception.Message } }
    }
}

$result = [ordered]@{
    test                         = 'WMI process lifecycle notification preflight'
    namespace                   = 'root\CIMV2'
    current_identity            = $identity.Name
    administrator_role_detected = $isAdministrator
    timeout_seconds             = $TimeoutSeconds
    start_subscription_started  = $startSubscriptionStarted
    stop_subscription_started   = $stopSubscriptionStarted
    sample_process_id           = $childPid
    start_event                 = $startResult
    stop_event                  = $stopResult
    setup_or_cleanup_error      = $failure
    passed                      = (
        $null -eq $failure -and
        $startSubscriptionStarted -and
        $stopSubscriptionStarted -and
        $null -ne $startResult -and $startResult.observed -and
        $null -ne $stopResult -and $stopResult.observed
    )
    limitations                 = @(
        'This is a one-shot diagnostic, not a production event collector.',
        'A successful subscription does not establish event completeness, low latency, or loss-free delivery.',
        'The test observes one short-lived child process and does not alter privileges, groups, services, or system policy.'
    )
}

$result | ConvertTo-Json -Depth 6
if (-not $result.passed) { exit 1 }
exit 0
