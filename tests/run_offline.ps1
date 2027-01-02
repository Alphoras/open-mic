# Runs the mod outside the game, silently, on a build's own copy of vise-luau.asi (-Bin or OPENMIC_BIN) and VISE's source
# (-Vise or VISE_SOURCE). Nothing in the build is changed: its files are copied into build\rig.
param([string]$Bin = ($env:OPENMIC_BIN ?? "$PSScriptRoot\..\..\LMB\bin"), [string]$Vise = ($env:VISE_SOURCE ?? "$PSScriptRoot\..\..\Forge\vise-authorized"),
      [string]$Audio = ($env:OPENMIC_AUDIO ?? "$PSScriptRoot\..\..\..\Game\audio.rpf"), # the game's own file, only read
      [string]$Package, # an unpacked release: the mod is taken from there and from nowhere else (modes page and bare)
      [string]$Script, [string[]]$Modes = @('song', 'clean', 'alone', 'solo', 'fetch', 'freeze', 'pause', 'stop', 'knocked', 'timing', 'radio', 'watch', 'tour', 'retour', 'page', 'drink', 'bare', 'break', 'wanted', 'oldpose', 'newpose') + (0..7 | ForEach-Object { "stage$_" }) + "stage0fixed" + 'guitar' + 'strum' + 'guitarbreak')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$Bin, $Vise = (Resolve-Path $Bin).Path, (Resolve-Path $Vise).Path
$rig = Join-Path $root 'build\rig'
New-Item -ItemType Directory -Force "$rig\obj" | Out-Null

$exe = Join-Path $rig 'offline_rig.exe'
$src = Join-Path $PSScriptRoot 'offline_rig.cpp'
if (-not (Test-Path $exe) -or (Get-Item $exe).LastWriteTime -lt (Get-Item $src).LastWriteTime) {
    $vcvars = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    # The core's sources, as its CMakeLists lists them
    $list = [regex]::Match((Get-Content -Raw "$Vise\core\CMakeLists.txt"), '(?s)add_library\(vise_offline_core STATIC(.*?)\n\)').Groups[1].Value
    $core = [regex]::Matches($list, 'src/\w+\.cpp') | ForEach-Object Value | Where-Object { $_ -ne 'src/shvi_bridge.cpp' } |
        ForEach-Object { "`"$Vise\core\$($_ -replace '/', '\')`"" }
    $core += "`"$Vise\compat\scripthookvi\src\shvi_bridge.cpp`"", "`"$Vise\compat\common\compat_overlay.cpp`""
    $inc = 'sdk\include', 'sdk\compat', 'core\include', 'plugins\luau\include', 'compat\common', 'compat\scripthookvi\include' |
        ForEach-Object { "/I`"$Vise\$_`"" }
    $flags = "/nologo /std:c++20 /O1 /MT /EHsc /MP6 /W0 /permissive- /utf-8 /DNOMINMAX /DWIN32_LEAN_AND_MEAN $($inc -join ' ')"
    $rsp = Join-Path $rig 'core.rsp'
    Set-Content $rsp -Encoding ascii -Value (@("$flags /c /Fo`"$rig\obj\\`"") + $core)
    $cmd = Join-Path $rig 'build.cmd'
    # VISE's core is built once; after that only the rig itself is compiled.
    Set-Content $cmd -Encoding ascii -Value '@echo off', "call `"$vcvars`" >nul 2>&1",
        "if not exist `"$rig\core.lib`" (cl `"@$rsp`" && lib /nologo /OUT:`"$rig\core.lib`" `"$rig\obj\*.obj`") || exit /b 1",
        "cl $flags /Z7 /Fo`"$rig\rig.obj`" /Fe`"$exe`" `"$src`" /link `"$rig\core.lib`" windowscodecs.lib ole32.lib user32.lib advapi32.lib shell32.lib winmm.lib /DEBUG /OPT:REF"
    & $env:ComSpec /c "`"$cmd`"" | Where-Object { $_ -notmatch '^\w+\.cpp$|Generating Code|Compiling' }
    if ($LASTEXITCODE -ne 0) { throw 'The rig did not build.' }
}

# Each mode gets its own folder, so they can run side by side.
$jobs = foreach ($m in $Modes) {
    $d = Join-Path $rig $(if ($Package) { "zip-$m" } else { $m })
    if ($Package -and (Test-Path "$d\bin")) { Remove-Item "$d\bin" -Recurse -Force }
    New-Item -ItemType Directory -Force "$d\bin\plugins", "$d\bin\scripts\lib", "$d\bin\scripts\festival\songs\test_track" | Out-Null
    Copy-Item "$Bin\plugins\vise-luau.asi", "$root\build\festival.asi" "$d\bin\plugins" -Force
    Copy-Item $(if ($Script) { $Script } else { "$root\scripts\festival.luau" }) "$d\bin\scripts\festival.luau" -Force
    Copy-Item "$root\scripts\lib\*.luau" "$d\bin\scripts\lib" -Force
    New-Item -ItemType Directory -Force "$d\bin\scripts\vi_emotes\poses" | Out-Null
    Get-ChildItem "$d\bin\scripts\vi_emotes\poses" -Filter "fest-*.vian" | Remove-Item; Copy-Item "$root\clips\out\*.vian" "$d\bin\scripts\vi_emotes\poses" -Force
    New-Item -ItemType Directory -Force "$d\bin\scripts\festival\moves" | Out-Null; Copy-Item "$root\clips\moves\*.moves", "$root\clips\moves\*.drums" "$d\bin\scripts\festival\moves" -Force
    Copy-Item "$root\songs\test_track\chart.luau" "$d\bin\scripts\lib\festival_test_track.luau" -Force
    New-Item -ItemType Directory -Force "$d\bin\scripts\festival\fonts" | Out-Null; Copy-Item "$root\scripts\festival\fonts\*.ttf" "$d\bin\scripts\festival\fonts" -Force
    New-Item -ItemType Directory -Force "$d\bin\scripts\festival\crowd" | Out-Null; Copy-Item "$root\scripts\festival\crowd\*.m4a" "$d\bin\scripts\festival\crowd" -Force
    Copy-Item "$root\songs\test_track\song.wav" "$d\bin\scripts\festival\songs\test_track" -Force
    Copy-Item "$root\songs\radio\places.txt" "$d\bin\scripts\festival\radio_places.txt" -Force
    if ($Package) { # only what other people get, and the short song the page is tried with
        Get-ChildItem "$d\bin\scripts" | Remove-Item -Recurse -Force; Remove-Item "$d\bin\plugins\festival.asi"
        Copy-Item "$Package\scripts" "$d\bin" -Recurse -Force; Copy-Item "$Package\plugins\festival.asi" "$d\bin\plugins"
        if ($m -eq 'page') { New-Item -ItemType Directory -Force "$d\bin\scripts\festival\songs\test_track" | Out-Null; Copy-Item "$root\songs\test_track\song.wav" "$d\bin\scripts\festival\songs\test_track"; Copy-Item "$root\songs\test_track\chart.luau" "$d\bin\scripts\lib\festival_test_track.luau" }
    } elseif ($m -in 'radio', 'page', 'drink', 'bare') { # the songs as they are installed
        . "$root\festival-files.ps1"
        foreach ($k in $FestivalFiles.Keys | Where-Object { $_ -match 'radio_|festival_songs|radio_places' }) { $to = "$d\bin\$k"; New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null; if ($k -like '*.m4a') { if (Test-Path $to) { Remove-Item $to }; New-Item -ItemType HardLink -Path $to -Target (Join-Path $root $FestivalFiles[$k]) | Out-Null } else { Copy-Item (Join-Path $root $FestivalFiles[$k]) $to -Force } } # linked, not copied: two gigabytes
    } else { Set-Content "$d\bin\scripts\lib\festival_songs.luau" 'return { { id = "test_track", station = "Practice", title = "Test Track", bpm = 120, length = 14, wav = "festival/songs/test_track/song.wav", chart = function() return require("festival_test_track") end } }' }
    if ($true) { Get-ChildItem "$Bin\scripts\lib\*.luau" -Exclude "festival_*", "vi_emotes*" | Copy-Item -Destination "$d\bin\scripts\lib" -Force } # the icons on the map
    if ($m -in 'page', 'bare' -and -not $Package) { Remove-Item "$d\bin\scripts\lib\festival_debug.luau" } # as other people get it
    if ($m -in 'radio', 'page', 'drink') { $f = "$d\bin\scripts\lib\festival_songs.luau"; $t = (Get-Content -Raw $f).TrimEnd(); Set-Content $f ($t.Substring(0, $t.Length - 1) + '{ id = "test_track", station = "Practice", title = "Test Track", bpm = 120, length = 14, wav = "festival/songs/test_track/song.wav", chart = function() return require("festival_test_track") end } }') } # a short song to play to the end
    $env:OPENMIC_AUDIO = if ($m -eq 'bare') { '' } else { $Audio }
    Remove-Item "$d\bin\scripts\.data", "$d\bin\scripts\festival_test.luau" -Recurse -Force -ErrorAction SilentlyContinue # saves of the last run
    if ($m -eq 'retour') { New-Item -ItemType Directory -Force "$d\bin\scripts\.data" | Out-Null; Copy-Item "$PSScriptRoot\data\tour_picks_2026-12-31.json" "$d\bin\scripts\.data\festival.json" -Force } # 8, 10 and 16 are left
    if ($m -eq 'tour') { New-Item -ItemType Directory -Force "$d\bin\scripts\.data" | Out-Null; Set-Content "$d\bin\scripts\.data\festival.json" '{"own_stages":1}' } # every place is still to be seen
    if ($m -match '^stage(\d)') { New-Item -ItemType Directory -Force "$d\bin\scripts\.data" | Out-Null; Copy-Item "$PSScriptRoot\data\tour_picks_final.json" "$d\bin\scripts\.data\festival.json" -Force; Copy-Item "$PSScriptRoot\data\kept.txt" $d -Force; Set-Content "$d\kit.txt" (Get-Content "$PSScriptRoot\data\kits.txt")[[int]$Matches[1]] }
    if ($m -in 'guitar', 'strum', 'guitarbreak') { # the strum bar counts as held down all the time; for the menu Delete is the guitar's Back button
        New-Item -ItemType Directory -Force "$d\bin\scripts\.data" | Out-Null
        Set-Content "$d\bin\scripts\.data\festival.json" (@{ buttons_name = 'Guitar'; strumming = ($m -eq 'strum') } | ConvertTo-Json -Compress)
        $pad = 'local vise = setmetatable({ input = setmetatable({ is_down = function(k) return k ~= "DELETE" and vise.input.is_down(k) end, pad_is_down = function(b) return b == "DPAD_DOWN" or b == "SHARE" and vise.input.is_down("DELETE") end }, { __index = vise.input }) }, { __index = vise }) '
        if ($m -eq 'strum') { Copy-Item "$PSScriptRoot\guitar_test.luau" "$d\bin\scripts\lib\festival_guitar_test.luau" -Force; $pad += 'require("festival_guitar_test") ' }
        $f = "$d\bin\scripts\festival.luau"; Set-Content $f ($pad + (Get-Content -Raw $f)) -NoNewline
    }
    if ($m -in 'page', 'drink', 'bare', 'break') { # near the first stage, Practice played last; and a prompt that the P key presses
        New-Item -ItemType Directory -Force "$d\bin\scripts\.data" | Out-Null
        $saved = Get-Content -Raw "$PSScriptRoot\data\tour_picks_final.json" | ConvertFrom-Json; $saved | Add-Member song test_track -Force; $saved | Add-Member level medium -Force
        if ($m -eq 'page') { $saved = $saved | Select-Object -ExcludeProperty 'stage_*' } # the stages that come with the mod
        if ($m -eq 'bare') { $saved = [pscustomobject]@{} } # somebody new
        Set-Content "$d\bin\scripts\.data\festival.json" ($saved | ConvertTo-Json -Compress); Copy-Item "$PSScriptRoot\data\kept.txt" $d -Force
        # the game's short signal never comes, as when scripts miss that frame: only the button being down is seen
        $fake = "local vise = setmetatable({ gameui = setmetatable({ prompt = function() return 1 end, prompt_pressed = function() return false end, prompt_hide = function() return true end }, { __index = vise.gameui }) }, { __index = vise }) "
        # sized text, written so that render_frames.py can draw it as it will look
        $sized = 'local vise = setmetatable({ ui = setmetatable({ draw_text_px = function(x, y, t, px, r, g, b, a, weight, align) vise.ui.draw_text(x, y, string.format("@%.1f|%d|%.1f|%s", px, weight, align, t), r, g, b, a) return true end }, { __index = vise.ui }) }, { __index = vise }) '
        $f = "$d\bin\scripts\festival.luau"; Set-Content $f ($sized + (Get-Content -Raw $f)) -NoNewline
        $f = "$d\bin\scripts\lib\festival_native.luau"; Set-Content $f ($fake + "`n" + (Get-Content -Raw $f)) -NoNewline
    }
    if ($m -notin 'timing', 'radio' -and -not ($Package -and $m -eq 'bare')) { python "$PSScriptRoot\shorten_song.py" "$d\bin\scripts" $(if ($m -in 'song', 'guitar', 'strum') { 34 } else { 14 }); if ($LASTEXITCODE) { throw 'The song was not shortened.' } }
    $p = Start-Process $exe -ArgumentList $(if ($m -eq 'guitarbreak') { 'break' } else { $m }), "`"$d\bin`"", "`"$Bin\profiles\natives.1.0.2.1.json`"", "`"$PSScriptRoot\data\rig_bones.txt`"" -WorkingDirectory $d `
        -RedirectStandardOutput "$d\out.txt" -RedirectStandardError "$d\err.txt" -PassThru -WindowStyle Hidden
    $null = $p.Handle
    [pscustomobject]@{ Mode = (Split-Path $d -Leaf); Process = $p; Out = "$d\out.txt" }
}
$failed = 0
foreach ($j in $jobs) {
    if (-not $j.Process.WaitForExit(80000)) { $j.Process.Kill() }
    "=== $($j.Mode) (exit $($j.Process.ExitCode))"
    Get-Content $j.Out
    if ($j.Process.ExitCode -ne 0) { $failed++ }
}
exit $failed
