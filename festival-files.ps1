# Shared by install.ps1 and remove.ps1: what goes where, and the checks both need.
$FestivalRoot = $PSScriptRoot
$FestivalFiles = [ordered]@{
    'plugins\festival.asi'                         = 'build\festival.asi'
    'scripts\festival.luau'                        = 'scripts\festival.luau'
    'scripts\lib\festival_undressed.luau'         = 'scripts\lib\festival_undressed.luau'
    'scripts\lib\festival_stage.luau'              = 'scripts\lib\festival_stage.luau'
    'scripts\lib\festival_band_places.luau'        = 'scripts\lib\festival_band_places.luau'
    'scripts\lib\festival_places.luau'             = 'scripts\lib\festival_places.luau'
    'scripts\lib\festival_stage_things.luau'       = 'scripts\lib\festival_stage_things.luau'
    'scripts\lib\festival_look.luau'               = 'scripts\lib\festival_look.luau'
    'scripts\lib\festival_locale.luau'             = 'scripts\lib\festival_locale.luau'
    'scripts\lib\festival_song_page.luau'          = 'scripts\lib\festival_song_page.luau'
    'scripts\lib\festival_screens.luau'            = 'scripts\lib\festival_screens.luau'
    'scripts\lib\festival_guitar.luau'             = 'scripts\lib\festival_guitar.luau'
    'scripts\lib\festival_meters.luau'             = 'scripts\lib\festival_meters.luau'
    'scripts\lib\festival_effects.luau'           = 'scripts\lib\festival_effects.luau'
    'scripts\lib\festival_faces.luau'             = 'scripts\lib\festival_faces.luau'
    'scripts\lib\festival_native.luau'             = 'scripts\lib\festival_native.luau'
    'scripts\lib\festival_focus.luau'              = 'scripts\lib\festival_focus.luau'
    'scripts\festival\road.png'                    = 'scripts\festival\road.png'
}
foreach ($n in 'Roboto-Medium.ttf', 'Roboto-LICENSE.txt', 'BarlowCondensed-SemiBold.ttf', 'Barlow-LICENSE.txt', 'Lexend.ttf', 'Lexend-LICENSE.txt') { $FestivalFiles["scripts\festival\fonts\$n"] = "scripts\festival\fonts\$n" }
foreach ($n in 'back', 'shade', 'line', 'chosen', 'slant_left', 'slant_right', 'heart', 'star', 'mic', 'icon', 'pad_cross', 'pad_circle', 'pad_square', 'pad_triangle', 'pad_up', 'pad_down', 'pad_left', 'pad_right') { $FestivalFiles["scripts\festival\ui\$n.png"] = "scripts\festival\ui\$n.png" }
foreach ($n in 'loop', 'cheer1', 'cheer2', 'cheer3') { $FestivalFiles["scripts\festival\crowd\$n.m4a"] = "scripts\festival\crowd\$n.m4a" }
$FestivalFiles['scripts\festival\CREDITS.txt'] = 'CREDITS.txt'
$FestivalFiles['scripts\festival\licences\LICENSE.txt'] = 'LICENSE'
$FestivalFiles['scripts\festival\licences\VISE-LICENSE.txt'] = 'plugin\include\VISE-LICENSE.txt' # festival.asi is built with its header
foreach ($n in 'LICENSE.txt', 'LICENSE-VISE.txt') { $FestivalFiles["scripts\festival\licences\vi-emotes-$n"] = "third_party\vi-emotes\$n" }
# What moves the band: VI Emotes' own plugin, unchanged. It goes in only where VI Emotes is not there already.
$FestivalMover = [ordered]@{
    'plugins\vi-emotes-pose.asi' = 'third_party\vi-emotes\vi-emotes-pose.asi'
    'plugins\vi-emotes-pose.ini' = 'third_party\vi-emotes\vi-emotes-pose.ini'
}
if (-not $Release) { $FestivalFiles['scripts\lib\festival_debug.luau'] = 'scripts\lib\festival_debug.luau' } # our own tools on the number row
if (-not $Release) { # the track the timing is measured with; it is never in the list
    $FestivalFiles['scripts\lib\festival_test_track.luau'] = 'songs\test_track\chart.luau'
    $FestivalFiles['scripts\festival\songs\test_track\song.wav'] = 'songs\test_track\song.wav'
}
$songs = 'scripts\lib\festival_songs.luau'
if (Test-Path -LiteralPath (Join-Path $PSScriptRoot $songs)) { $FestivalFiles[$songs] = $songs }
# The radio's songs: a chart each, and the list of where they lie in the player's own audio.rpf. None of the music.
# A song that has no place in that list yet is played from its copy, on this PC only: never in a release.
$radio = Join-Path $PSScriptRoot 'songs\radio'
if (Test-Path -LiteralPath "$radio\places.txt") {
    $FestivalFiles['scripts\festival\radio_places.txt'] = 'songs\radio\places.txt'
    $placed = @{}; Get-Content -LiteralPath "$radio\places.txt" | ForEach-Object { $placed[($_ -split ' ')[0]] = $true }
    Get-ChildItem -LiteralPath $radio -Directory | Where-Object Name -ne 'radio_74_21' | Sort-Object Name | ForEach-Object {
        $FestivalFiles["scripts\lib\festival_$($_.Name).luau"] = "songs\radio\$($_.Name)\chart.luau"
        if (-not $placed[$_.Name] -and -not $Release) { $FestivalFiles["scripts\festival\songs\$($_.Name)\song.m4a"] = "songs\radio\$($_.Name)\song.m4a" }
    }
}
# The band's own movements go beside VI Emotes' clips, where its plugin looks for them. All are named fest-*.
Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'clips\out') -Filter 'fest-*.vian' | Sort-Object Name | ForEach-Object {
    $FestivalFiles["scripts\vi_emotes\poses\$($_.Name)"] = "clips\out\$($_.Name)"
}
if ($Kerosene) {
    $FestivalFiles.Remove('plugins\festival.asi')
    $FestivalFiles['festival.asi'] = 'build\kerosene\festival.asi'
    $FestivalFiles['OpenMic.asi'] = 'build\kerosene\OpenMic.asi'
    $FestivalFiles['scripts\lib\festival_kerosene.luau'] = 'scripts\lib\festival_kerosene.luau'
    $FestivalFiles['scripts\lib\festival_highway.luau'] = 'scripts\lib\festival_highway.luau'
    $FestivalFiles['OpenMicPose.asi'] = 'build\kerosene\OpenMicPose.asi'
}
# What those of a song are put together from while you play
Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'clips\moves') -Filter '*.moves' | Sort-Object Name | ForEach-Object {
    $FestivalFiles["scripts\festival\moves\$($_.Name)"] = "clips\moves\$($_.Name)"
}
function Get-FestivalManifest([string]$Bin) {
    if ($Kerosene) {
        # A launcher named "A B" and one named "A_B" need separate manifests.
        $path = [Text.Encoding]::UTF8.GetBytes($Bin.ToUpperInvariant())
        $key = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($path))
        return Join-Path $FestivalRoot "installed\kerosene-$key.json"
    }
    $name = ($Bin -replace '[:\\/ ]+', '_').Trim('_')
    Join-Path $FestivalRoot "installed\$name.json"
}
function Lock-FestivalTarget([string]$Bin) {
    $lock = Join-Path $Bin '.OpenMic-install.lock'
    [IO.FileStream]::new($lock, 'OpenOrCreate', 'Write', 'None', 4096, 'DeleteOnClose')
}
function Assert-FestivalTarget([string]$Bin) {
    if ($Kerosene) {
        foreach ($f in 'Kerosene.asi', 'ViceHook.dll', 'ViceLuau.asi') {
            if (-not (Test-Path -LiteralPath (Join-Path $Bin $f) -PathType Leaf)) { throw "Missing $f in $Bin" }
        }
        if (Get-Process -Name game_scarlett_master,darner,GTA6,GTAVI -ErrorAction SilentlyContinue) { throw 'Close the game first.' }
        return
    }
    foreach ($f in 'vise_core.dll', 'plugins\vise-luau.asi') {
        if (-not (Test-Path -LiteralPath (Join-Path $Bin $f))) { throw "$Bin has no $f, so it is not a build with VISE." }
    }
    $top = (Split-Path $Bin -Parent).TrimEnd('\') + '\'
    $running = Get-Process | Where-Object { $_.Path -and $_.Path.StartsWith($top, 'OrdinalIgnoreCase') }
    if ($running) { throw "Close the game first: $(($running.ProcessName | Sort-Object -Unique) -join ', ') is running from $top" }
}
