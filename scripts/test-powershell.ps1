#requires -Version 5.1
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$scriptFiles = Get-ChildItem -Path (Join-Path $root 'scripts') -Filter '*.ps1' -File

foreach ($file in $scriptFiles) {
    $tokens = $null
    $parseErrors = $null
    [void][System.Management.Automation.Language.Parser]::ParseFile(
        $file.FullName,
        [ref]$tokens,
        [ref]$parseErrors
    )

    if ($parseErrors.Count -gt 0) {
        foreach ($parseError in $parseErrors) {
            Write-Error ("{0}:{1}:{2}: {3}" -f $file.Name, $parseError.Extent.StartLineNumber,
                $parseError.Extent.StartColumnNumber, $parseError.Message)
        }
        throw ("PowerShell syntax validation failed for {0}." -f $file.Name)
    }

    Write-Host ("PowerShell syntax OK: {0}" -f $file.Name)
}
