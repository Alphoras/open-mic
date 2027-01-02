# Installs into and removes from a stand-in build folder, never the real one.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$bin = Join-Path $root 'build\fake\bin'
if (Test-Path $bin) { Remove-Item (Split-Path $bin -Parent) -Recurse }
Get-ChildItem "$root\installed" -Filter '*build_fake_bin.json' -ErrorAction SilentlyContinue | Remove-Item # of a run that was broken off
New-Item -ItemType Directory -Force "$bin\plugins", "$bin\scripts\lib", "$bin\scripts\.data", "$bin\scripts\vi_emotes\poses" | Out-Null
'vise_core.dll', 'plugins\vise-luau.asi', 'plugins\vi-emotes-pose.asi', 'scripts\vi_emotes.luau', 'scripts\lib\audio.luau', 'scripts\vi_emotes\poses\livinglarge.vian' | ForEach-Object { Set-Content "$bin\$_" $_ }
$list = { Get-ChildItem $bin -Recurse -Force | ForEach-Object { "$($_.FullName) $($_.PSIsContainer ? '' : (Get-FileHash $_.FullName).Hash)" } | Sort-Object }
$bad = 0
function Check($ok, $what) { "$($ok ? 'PASS' : 'FAIL')  $what"; if (-not $ok) { $script:bad++ } }
$before = & $list
& "$root\install.ps1" -Bin $bin
Check ((Test-Path "$bin\plugins\festival.asi") -and (Test-Path "$bin\scripts\festival\songs\test_track\song.wav")) 'install puts the files in'
Check ((Get-ChildItem "$bin\scripts\vi_emotes\poses" -Filter 'fest-*.vian').Count -eq 30) 'the 30 movements are beside VI Emotes'' own'
# As the test build left it: its script (in the manifest) and the measured timing
$manifest = Get-ChildItem "$root\installed" -Filter '*build_fake_bin.json'
Set-Content "$bin\scripts\festival_test.luau" 'old'
$m = Get-Content -Raw $manifest | ConvertFrom-Json
$m.files += [pscustomobject]@{ path = 'scripts\festival_test.luau'; sha256 = (Get-FileHash "$bin\scripts\festival_test.luau").Hash }
$m | ConvertTo-Json -Depth 4 | Set-Content $manifest
Set-Content "$bin\scripts\.data\festival_test.json" '{"input_ms":-9}'
& "$root\install.ps1" -Bin $bin | Out-Null
Check (-not (Test-Path "$bin\scripts\festival_test.luau")) 'installing again takes the old test script out'
Check ((Get-Content "$bin\scripts\.data\festival.json") -eq '{"input_ms":-9}') 'the measured timing is kept'
& "$root\remove.ps1" -Bin $bin
Check (-not (Compare-Object $before (& $list))) 'remove leaves the folder exactly as it was'
$asi = "$bin\plugins\vi-emotes-pose.asi"; $script = "$bin\scripts\vi_emotes.luau"
Check ((Get-Content $asi) -eq 'plugins\vi-emotes-pose.asi') "a player's own VI Emotes plugin is left alone"
Remove-Item $asi, $script, "$bin\scripts\vi_emotes" -Recurse # a build without VI Emotes
& "$root\install.ps1" -Bin $bin -Release | Out-Null
Check (-not (Test-Path "$bin\scripts\lib\festival_debug.luau")) 'the version for other people has none of our own tools'
$sound = Get-ChildItem $bin -Recurse -File | Where-Object { $_.Extension -in '.m4a', '.wav', '.mp3', '.ogg', '.opus', '.awc', '.flac' } | ForEach-Object { $_.FullName.Substring($bin.Length + 1) } | Sort-Object
Check (($sound -join '|') -eq 'scripts\festival\crowd\cheer1.m4a|scripts\festival\crowd\cheer2.m4a|scripts\festival\crowd\cheer3.m4a|scripts\festival\crowd\loop.m4a') "no game music in it: only the crowd makes sound"
# Some of the band's bass and guitar movements exceed 2 MB. Only exempt exact copies.
$moves = Get-ChildItem "$root\clips\moves" -Filter '*.moves' -File
foreach ($move in $moves) {
    $copy = "$bin\scripts\festival\moves\$($move.Name)"
    Check ((Get-FileHash -LiteralPath $copy).Hash -eq (Get-FileHash -LiteralPath $move.FullName).Hash) "$($move.Name) matches the source"
}
$big = Get-ChildItem $bin -Recurse -File | Where-Object {
    $_.Length -gt 2MB -and !($_.DirectoryName -eq "$bin\scripts\festival\moves" -and $_.Name -in $moves.Name)
} | ForEach-Object Name
Check (@($big | Where-Object { $_ -notin 'loop.m4a', 'song.wav', 'vi-emotes-pose.asi' }).Count -eq 0) "nothing big that we do not know ($($big -join ', '))"
Check ((Get-ChildItem "$bin\scripts\lib" -Filter 'festival_radio_*.luau').Count -eq 523 -and (Test-Path "$bin\scripts\festival\radio_places.txt")) 'the charts and the places of all 523 songs are in it'
& "$root\remove.ps1" -Bin $bin | Out-Null
$bare = & $list
& "$root\install.ps1" -Bin $bin | Out-Null; $real = (Get-FileHash "$root\third_party\vi-emotes\vi-emotes-pose.asi").Hash
Check ((Get-FileHash $asi).Hash -eq $real -and (Test-Path "$bin\scripts\festival\licences\vi-emotes-LICENSE.txt")) 'without VI Emotes the plugin comes along, with its licence'
& "$root\install.ps1" -Bin $bin | Out-Null; & "$root\remove.ps1" -Bin $bin | Out-Null
Check (-not (Compare-Object $bare (& $list))) 'and goes again with the mod'
& "$root\install.ps1" -Bin $bin | Out-Null; Set-Content $script 'later'; Set-Content $asi 'newer'
& "$root\install.ps1" -Bin $bin | Out-Null; & "$root\remove.ps1" -Bin $bin | Out-Null
Check ((Get-Content $asi) -eq 'newer') 'VI Emotes installed later, with a newer plugin: theirs stays'
Remove-Item $asi, $script, "$bin\plugins\vi-emotes-pose.ini" -ErrorAction SilentlyContinue
& "$root\install.ps1" -Bin $bin | Out-Null; Set-Content $script 'later'; & "$root\remove.ps1" -Bin $bin | Out-Null
Check ((Get-FileHash $asi).Hash -eq $real) 'VI Emotes installed later, same plugin: it is not taken away with us'
Set-Content "$bin\plugins\festival.asi" 'someone else'
$refused = $false; try { & "$root\install.ps1" -Bin $bin } catch { $refused = $true }
Check ($refused -and (Get-Content "$bin\plugins\festival.asi") -eq 'someone else') "a file that is not ours is never overwritten"
exit $bad
