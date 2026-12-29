# Builds the Nikolai TTS (console tool + SAPI5 voice) for x64 and x86 with
# CMake + Visual Studio. Run from a Developer PowerShell.
#   .\build_windows.ps1              build only
#   .\build_windows.ps1 -Register    build and register both DLLs (run elevated)
param(
    [switch]$Register,
    [string]$DataDir = (Join-Path (Split-Path -Parent $PSScriptRoot) "Elan")
)

$ErrorActionPreference = "Stop"
$Root = $PSScriptRoot
$targets = @("nikolai_sapi5", "nikolai_sapi5_test", "nikolai_tts_cli")

$cmakeExe = "cmake"
$vsCmake = "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if (Test-Path $vsCmake) {
    $cmakeExe = $vsCmake
}

foreach ($arch in @(@{Name = "x64"; Cm = "x64"}, @{Name = "x86"; Cm = "Win32"})) {
    $build = Join-Path $Root ("build-" + $arch.Name)
    & $cmakeExe -S $Root -B $build -G "Visual Studio 17 2022" -A $arch.Cm
    if ($LASTEXITCODE -ne 0) { throw "cmake configure failed ($($arch.Name))" }
    & $cmakeExe --build $build --config Release --target @targets
    if ($LASTEXITCODE -ne 0) { throw "build failed ($($arch.Name))" }
}

$dll64 = Join-Path $Root "build-x64\adapters\sapi5\Release\nikolai_sapi5.dll"
$dll32 = Join-Path $Root "build-x86\adapters\sapi5\Release\nikolai_sapi5.dll"
Write-Host "x64: $dll64"
Write-Host "x86: $dll32"

if ($Register) {
    $data = [IO.Path]::GetFullPath($DataDir)
    & "$env:windir\System32\regsvr32.exe" /s "/i:$data" $dll64
    if (Test-Path "$env:windir\SysWOW64\regsvr32.exe") {
        & "$env:windir\SysWOW64\regsvr32.exe" /s "/i:$data" $dll32
    }
    Write-Host "registered, voice data: $data"
    & (Join-Path $Root "build-x64\adapters\sapi5\Release\nikolai_sapi5_test.exe") list
}
