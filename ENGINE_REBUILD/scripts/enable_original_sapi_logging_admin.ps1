# Run from an elevated PowerShell.  The original SAPI adapter reads its
# SapiInterface\LOGGING settings from HKLM, not HKCU.
param(
    [switch]$Disable
)

$ErrorActionPreference = "Stop"
# Keep this path ASCII-only: the legacy ANSI adapter receives registry
# strings through the active console code page and cannot reliably open a
# Cyrillic path passed by reg.exe.
$logPath = "D:\ELAN_SAPI_TRACE.log"
$keys = @(
    "HKLM\SOFTWARE\ELAN Speech\Speech Engine\SapiInterface\LOGGING",
    "HKLM\SOFTWARE\WOW6432Node\ELAN Speech\Speech Engine\SapiInterface\LOGGING"
)

foreach ($key in $keys) {
    if ($Disable) {
        reg.exe delete $key /f | Out-Null
        if ($LASTEXITCODE -notin @(0, 1)) {
            throw "cannot disable logging at $key (reg.exe exit $LASTEXITCODE)"
        }
        Write-Output "disabled: $key"
        continue
    }

    reg.exe add $key /ve /t REG_DWORD /d 2 /f | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "cannot set logging mode at $key" }
    reg.exe add $key /v File /t REG_SZ /d $logPath /f | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "cannot set logging file at $key" }
    reg.exe add $key /v Level /t REG_DWORD /d 4 /f | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "cannot set logging level at $key" }
    reg.exe add $key /v TimeTag /t REG_DWORD /d 1 /f | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "cannot set logging timestamp at $key" }
    Write-Output "enabled: $key -> $logPath"
}
