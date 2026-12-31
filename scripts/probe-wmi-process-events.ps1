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
    while ([DateTime]::UtcNow -lt $deadline) {
        $eventObject = $Watcher.WaitForNextEvent()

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
        error      = 'No matching event was observed before the timeout.'
    }
}

function Get-WmiExceptionDetails {
    param(
        [Parameter(Mandatory = $true)]
        [System.Exception]$Exception
    )

    $baseException = $Exception.GetBaseException()
    $hresult = [BitConverter]::ToUInt32(
        [BitConverter]::GetBytes([int]$baseException.HResult), 0
    )
    $managementStatus = $null
    $managementException = $null
    if ($Exception.GetType().FullName -eq 'System.Management.ManagementException') {
        $managementException = $Exception
    } elseif ($baseException.GetType().FullName -eq 'System.Management.ManagementException') {
        $managementException = $baseException
    }
    if ($null -ne $managementException) {
        $errorCodeProperty = $managementException.PSObject.Properties['ErrorCode']
        if ($null -ne $errorCodeProperty) {
            $managementStatus = [string]$errorCodeProperty.Value
        }
    }

    return [ordered]@{
        exception_type       = $Exception.GetType().FullName
        base_exception_type  = $baseException.GetType().FullName
        message              = $baseException.Message
        hresult_signed       = [int]$baseException.HResult
        hresult_hex          = ('0x{0:X8}' -f $hresult)
        management_status    = $managementStatus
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
$failureStage = $null
$failureDetails = $null
$currentStage = 'Load System.Management'
$childPid = [uint32]0

try {
    Add-Type -AssemblyName System.Management

    $currentStage = 'Create WMI scope and event watchers'
    $scope = [System.Management.ManagementScope]::new('\\.\root\CIMV2')
    $startQuery = [System.Management.WqlEventQuery]::new('SELECT * FROM Win32_ProcessStartTrace')
    $stopQuery = [System.Management.WqlEventQuery]::new('SELECT * FROM Win32_ProcessStopTrace')

    $startWatcher = [System.Management.ManagementEventWatcher]::new($scope, $startQuery)
    $stopWatcher = [System.Management.ManagementEventWatcher]::new($scope, $stopQuery)
    $startWatcher.Options.Timeout = [TimeSpan]::FromSeconds($TimeoutSeconds)
    $stopWatcher.Options.Timeout = [TimeSpan]::FromSeconds($TimeoutSeconds)

    # Keep the two permission boundaries separate in the diagnostic output.
    $currentStage = 'Start Win32_ProcessStartTrace subscription'
    $startWatcher.Start()
    $startSubscriptionStarted = $true

    $currentStage = 'Start Win32_ProcessStopTrace subscription'
    $stopWatcher.Start()
    $stopSubscriptionStarted = $true

    $currentStage = 'Launch short-lived test process'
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

    $currentStage = 'Wait for matching Win32_ProcessStartTrace event'
    $startResult = Wait-ForMatchingProcessEvent -Watcher $startWatcher -ExpectedProcessId $childPid -TimeoutSeconds $TimeoutSeconds
    if (-not $startResult.observed) {
        throw 'No matching process-start event was observed before the timeout.'
    }

    $currentStage = 'Wait for matching Win32_ProcessStopTrace event'
    $stopResult = Wait-ForMatchingProcessEvent -Watcher $stopWatcher -ExpectedProcessId $childPid -TimeoutSeconds $TimeoutSeconds
    if (-not $stopResult.observed) {
        throw 'No matching process-stop event was observed before the timeout.'
    }
}
catch {
    $failureStage = $currentStage
    $failureDetails = Get-WmiExceptionDetails -Exception $_.Exception
    $failure = $failureDetails.message
}
finally {
    if ($null -ne $child) { $child.Dispose() }

    if ($null -ne $startWatcher) {
        if ($startSubscriptionStarted) {
            try { $currentStage = 'Stop Win32_ProcessStartTrace subscription'; $startWatcher.Stop() }
            catch {
                if ($null -eq $failure) {
                    $failureStage = $currentStage
                    $failureDetails = Get-WmiExceptionDetails -Exception $_.Exception
                    $failure = $failureDetails.message
                }
            }
        }
        try { $startWatcher.Dispose() }
        catch {
            if ($null -eq $failure) {
                $failureStage = 'Dispose Win32_ProcessStartTrace watcher'
                $failureDetails = Get-WmiExceptionDetails -Exception $_.Exception
                $failure = $failureDetails.message
            }
        }
    }

    if ($null -ne $stopWatcher) {
        if ($stopSubscriptionStarted) {
            try { $currentStage = 'Stop Win32_ProcessStopTrace subscription'; $stopWatcher.Stop() }
            catch {
                if ($null -eq $failure) {
                    $failureStage = $currentStage
                    $failureDetails = Get-WmiExceptionDetails -Exception $_.Exception
                    $failure = $failureDetails.message
                }
            }
        }
        try { $stopWatcher.Dispose() }
        catch {
            if ($null -eq $failure) {
                $failureStage = 'Dispose Win32_ProcessStopTrace watcher'
                $failureDetails = Get-WmiExceptionDetails -Exception $_.Exception
                $failure = $failureDetails.message
            }
        }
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
    failure_stage              = $failureStage
    failure_exception_type      = if ($null -ne $failureDetails) { $failureDetails.exception_type } else { $null }
    failure_base_exception_type = if ($null -ne $failureDetails) { $failureDetails.base_exception_type } else { $null }
    failure_hresult_signed      = if ($null -ne $failureDetails) { $failureDetails.hresult_signed } else { $null }
    failure_hresult_hex         = if ($null -ne $failureDetails) { $failureDetails.hresult_hex } else { $null }
    failure_management_status   = if ($null -ne $failureDetails) { $failureDetails.management_status } else { $null }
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
