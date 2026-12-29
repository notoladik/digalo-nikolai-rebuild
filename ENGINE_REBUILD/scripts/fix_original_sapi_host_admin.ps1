# Run from an elevated PowerShell.  The original ettsengines5.dll reads this
# setting from HKLM, so HKCU cannot override a stale WPsolaPath value.
$ErrorActionPreference = "Stop"
$hostPath = "C:\Program Files (x86)\Elan\ettsengine.exe"
$keys = @(
    "HKLM\SOFTWARE\ELAN Speech\Speech Engine",
    "HKLM\SOFTWARE\WOW6432Node\ELAN Speech\Speech Engine"
)

if (!(Test-Path -LiteralPath $hostPath)) {
    throw "Original host was not found: $hostPath"
}

foreach ($key in $keys) {
    reg.exe add $key /v WPsolaPath /t REG_SZ /d $hostPath /f | Out-Host
    if ($LASTEXITCODE -ne 0) {
        throw "cannot update $key (reg.exe exit $LASTEXITCODE)"
    }
    reg.exe query $key /v WPsolaPath | Out-Host
}
Write-Output "original SAPI host path fixed: $hostPath"
