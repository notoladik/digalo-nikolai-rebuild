param(
    [switch]$Remove
)

$ErrorActionPreference = "Stop"
$Tokens = @(
    "HKCU\Software\Microsoft\Speech\Voices\Tokens\ELAN_Nikolai_Original",
    "HKCU\Software\WOW6432Node\Microsoft\Speech\Voices\Tokens\ELAN_Nikolai_Original"
)

if ($Remove) {
    foreach ($token in $Tokens) {
        reg.exe delete $token /f | Out-Null
    }
    exit 0
}

foreach ($Token in $Tokens) {
    $values = @(
        @('/ve', '/t', 'REG_SZ', '/d', 'ELAN TTS Russian (Nicolai 16Khz) [original adapter]'),
        @('/v', '419', '/t', 'REG_SZ', '/d', 'ELAN TTS Russian (Nicolai 16Khz) [original adapter]'),
        @('/v', 'CLSID', '/t', 'REG_SZ', '/d', '{97C64D6B-4F2E-4EBA-8272-21780A562176}'),
        @('/v', 'VoiceData', '/t', 'REG_SZ', '/d', 'NICOLAI16')
    )
    reg.exe add $Token /f | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "cannot create $Token (reg.exe exit $LASTEXITCODE)" }
    foreach ($value in $values) {
        reg.exe add $Token @value /f | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "cannot write $Token (reg.exe exit $LASTEXITCODE)" }
    }

    $attributes = "$Token\Attributes"
    reg.exe add $attributes /f | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "cannot create $attributes (reg.exe exit $LASTEXITCODE)" }
    foreach ($pair in @(
        @('Name', 'ELAN TTS Russian (Nicolai 16Khz) [original adapter]'),
        @('Language', '419'),
        @('Gender', 'Male'),
        @('Age', 'Adult'),
        @('Vendor', 'ELAN Speech')
    )) {
        reg.exe add $attributes /v $pair[0] /t REG_SZ /d $pair[1] /f | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "cannot write $attributes (reg.exe exit $LASTEXITCODE)" }
    }
    # The original adapter calls ISpDataKey::GetDWORD for this field.
    reg.exe add $attributes /v SamplesPerSec /t REG_DWORD /d 16000 /f | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "cannot write $attributes SamplesPerSec (reg.exe exit $LASTEXITCODE)" }
    Write-Output "created: $Token"
}
