# Unpacks the zip for other people into a stand-in build without VI Emotes and looks at what is there.
param([string]$Version = '1.1.1', [switch]$Kerosene)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$suffix = if ($Kerosene) { '-Kerosene' } else { '' }
$zip = "$root\dist\Open-Mic-$Version$suffix.zip"
$to = "$root\build\unzipped$suffix"
if (Test-Path $to) { Remove-Item $to -Recurse -Force }
Expand-Archive -LiteralPath $zip -DestinationPath $to
$script:bad = 0
function Check($ok, $what) { "$($ok ? 'PASS' : 'FAIL')  $what"; if (-not $ok) { $script:bad++ } }
$top = if ($Kerosene) { 'festival.asi|OpenMic.asi|OpenMicPose.asi|plugins|README.txt|scripts' } else { 'plugins|README.txt|scripts' }
$plugins = if ($Kerosene) { 'vi-emotes-pose.asi|vi-emotes-pose.ini' } else { 'festival.asi|vi-emotes-pose.asi|vi-emotes-pose.ini' }
Check (((Get-ChildItem $to | ForEach-Object Name | Sort-Object) -join '|') -eq $top) "top level: $top"
Check (((Get-ChildItem "$to\plugins" | ForEach-Object Name | Sort-Object) -join '|') -eq $plugins) "plugins: $plugins"
$Release = $true; . "$root\festival-files.ps1"
$n = 0; foreach ($set in $FestivalFiles, $FestivalMover) { foreach ($k in $set.Keys) { if (-not (Test-Path -LiteralPath "$to\$k") -or (Get-FileHash -LiteralPath "$to\$k").Hash -ne (Get-FileHash -LiteralPath "$root\$($set[$k])").Hash) { "  differs: $k"; $n++ } } }
Check ($n -eq 0) 'every file is there and is the newest one'
Check (@(Get-ChildItem $to -Recurse -File).Count -eq $FestivalFiles.Count + $FestivalMover.Count + 1) 'and no other file'
Check (@(Get-ChildItem $to -Recurse -File | Where-Object { $_.Extension -in '.wav', '.mp3', '.ogg', '.opus', '.awc', '.flac', '.rpf' -or ($_.Extension -eq '.m4a' -and $_.Directory.Name -ne 'crowd') }).Count -eq 0) 'no game music'
Check ((Get-ChildItem "$to\scripts\lib" -Filter 'festival_radio_*.luau').Count -eq 523) 'the charts of all 523 songs'
# Whatever the scripts ask for has to be in the zip, or be VISE's own
$have = Get-ChildItem "$to\scripts\lib" | ForEach-Object BaseName
$want = Get-ChildItem "$to\scripts" -Recurse -Filter *.luau | Where-Object Name -notlike 'festival_radio_*' | ForEach-Object { [regex]::Matches((Get-Content -Raw $_.FullName), 'require\)?[(,]\s*"([\w./]+)"') } | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique
$none = $want | Where-Object { $_ -notin $have -and ($Kerosene -or $_ -ne 'festival_kerosene') }
Check (-not ($none | Where-Object { $_ -like 'festival_*' -and $_ -notin 'festival_debug', 'festival_test_track' })) "no script asks for a file of ours that is missing (not in the zip: $($none -join ', '))"
foreach ($l in 'CREDITS.txt', 'licences\VISE-LICENSE.txt', 'licences\vi-emotes-LICENSE.txt', 'licences\vi-emotes-LICENSE-VISE.txt', 'fonts\Roboto-LICENSE.txt', 'fonts\Barlow-LICENSE.txt', 'fonts\Lexend-LICENSE.txt') { Check ((Get-Item "$to\scripts\festival\$l").Length -gt 1000) "$l is in it, in full" }
exit $script:bad
