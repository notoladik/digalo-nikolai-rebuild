$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Source = Join-Path $Root "tools\original_ana_probe.cpp"
$Output = Join-Path $Root "build\original_ana_probe.exe"
$VcVars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"

if (!(Test-Path -LiteralPath $VcVars)) {
    throw "Visual Studio x86 environment was not found: $VcVars"
}
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Output) | Out-Null
$compile = 'call "' + $VcVars + '" && cl /nologo /EHsc /O2 /utf-8 "' +
    $Source + '" /Fe:"' + $Output + '"'
& cmd.exe /d /c $compile
if ($LASTEXITCODE -ne 0) { throw "x86 ANA probe build failed with exit code $LASTEXITCODE" }
Write-Output "built: $Output"
