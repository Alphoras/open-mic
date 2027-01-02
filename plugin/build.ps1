# Builds build\festival.asi with Microsoft's C++ Build Tools 2022, and the programs for the tests.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$out = Join-Path $root 'build'
$vcvars = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) { throw "The C++ Build Tools were not found: $vcvars" }
New-Item -ItemType Directory -Force $out | Out-Null

$flags = '/nologo /std:c++20 /O2 /MT /EHsc /W4 /WX /permissive- /utf-8 /DUNICODE /D_UNICODE'
$libs = 'ole32.lib avrt.lib mfplat.lib mfreadwrite.lib mfuuid.lib hid.lib setupapi.lib user32.lib'
$lines = @(
    '@echo off'
    "call `"$vcvars`" >nul || exit /b 1"
    "cd /d `"$out`" || exit /b 1"
    "cl $flags /LD /I`"$PSScriptRoot\include`" `"$PSScriptRoot\src\festival.cpp`" /Fe:festival.asi /link /IMPLIB:festival.lib $libs || exit /b 1"
    "cl $flags /I`"$PSScriptRoot\include`" `"$root\tests\engine_test.cpp`" /Fe:engine_test.exe /link $libs || exit /b 1"
    "cl $flags /I`"$PSScriptRoot\include`" `"$root\tests\radio_test.cpp`" /Fe:radio_test.exe /link $libs || exit /b 1"
    "cl $flags /I`"$PSScriptRoot\include`" `"$root\tests\moves_test.cpp`" /Fe:moves_test.exe /link $libs || exit /b 1"
)
$cmd = Join-Path $out 'build.cmd'
Set-Content -Path $cmd -Value $lines -Encoding ascii
& $env:ComSpec /c "`"$cmd`""
if ($LASTEXITCODE -ne 0) { throw 'The build failed.' }
Get-Item (Join-Path $out 'festival.asi') | Select-Object Name, Length, LastWriteTime
