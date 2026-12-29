param(
    [string]$StadPath = "..\Elan\nicolai16.dat",
    [string]$LegacyBank = "..\ENGINE_SAPI5_REWRITE\nikolai_voice_bank.bin",
    [string]$Mode = "ELAN TTS Russian"
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Build = Join-Path $Root "build"
New-Item -ItemType Directory -Force -Path $Build | Out-Null

$sources = @(
    (Join-Path $Root "core\stad_container.cpp"),
    (Join-Path $Root "core\mode_info.cpp"),
    (Join-Path $Root "core\acoustic_index.cpp"),
    (Join-Path $Root "core\resource_manifest.cpp"),
    (Join-Path $Root "core\pitch_control.cpp"),
    (Join-Path $Root "core\voice_engine.cpp"),
    (Join-Path $Root "core\engine_probe.cpp")
)
$output = Join-Path $Build "engine_probe.exe"
& g++ -std=c++17 -O2 -I (Join-Path $Root "core") @sources -o $output
if ($LASTEXITCODE -ne 0) { throw "g++ failed with exit code $LASTEXITCODE" }

$decoderSources = @(
    (Join-Path $Root "core\stad_container.cpp"),
    (Join-Path $Root "core\acoustic_index.cpp"),
    (Join-Path $Root "core\segment_decoder.cpp"),
    (Join-Path $Root "core\decoder_probe.cpp")
)
$decoder = Join-Path $Build "decoder_probe.exe"
& g++ -std=c++17 -O2 -I (Join-Path $Root "core") @decoderSources -o $decoder
if ($LASTEXITCODE -ne 0) { throw "decoder build failed with exit code $LASTEXITCODE" }

$resolvedStad = [IO.Path]::GetFullPath((Join-Path $Root $StadPath))
$resolvedBank = [IO.Path]::GetFullPath((Join-Path $Root $LegacyBank))
& $output $resolvedStad $resolvedBank $Mode
$engineExit = $LASTEXITCODE
& $decoder $resolvedStad
$decoderExit = $LASTEXITCODE

$alawSources = @(
    (Join-Path $Root "core\stad_container.cpp"),
    (Join-Path $Root "core\acoustic_index.cpp"),
    (Join-Path $Root "core\segment_decoder.cpp"),
    (Join-Path $Root "core\alaw_audio.cpp"),
    (Join-Path $Root "core\alaw_probe.cpp")
)
$alawProbe = Join-Path $Build "alaw_probe.exe"
& g++ -std=c++17 -O2 -I (Join-Path $Root "core") @alawSources -o $alawProbe
if ($LASTEXITCODE -ne 0) { throw "A-law probe build failed with exit code $LASTEXITCODE" }

$phonesSources = @(
    (Join-Path $Root "core\stad_container.cpp"),
    (Join-Path $Root "core\acoustic_index.cpp"),
    (Join-Path $Root "core\segment_decoder.cpp"),
    (Join-Path $Root "core\alaw_audio.cpp"),
    (Join-Path $Root "core\diphone_synth.cpp"),
    (Join-Path $Root "core\phones_probe.cpp")
)
$phonesProbe = Join-Path $Build "phones_probe.exe"
& g++ -std=c++17 -O2 -I (Join-Path $Root "core") @phonesSources -o $phonesProbe
if ($LASTEXITCODE -ne 0) { throw "phones probe build failed with exit code $LASTEXITCODE" }

$textSources = @(
    (Join-Path $Root "core\stad_container.cpp"),
    (Join-Path $Root "core\acoustic_index.cpp"),
    (Join-Path $Root "core\segment_decoder.cpp"),
    (Join-Path $Root "core\alaw_audio.cpp"),
    (Join-Path $Root "core\diphone_synth.cpp"),
    (Join-Path $Root "core\russian_frontend.cpp"),
    (Join-Path $Root "core\text_probe.cpp")
)
$textProbe = Join-Path $Build "text_probe.exe"
& g++ -std=c++17 -O2 -I (Join-Path $Root "core") @textSources -o $textProbe
if ($LASTEXITCODE -ne 0) { throw "text probe build failed with exit code $LASTEXITCODE" }
if ($engineExit -ne 0) { exit $engineExit }
exit $decoderExit
