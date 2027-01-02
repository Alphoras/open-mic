# Makes the zip for other people: pwsh tools\make_release.ps1 [-Version 1.1.1]. It lands in dist\.
# Inside are "plugins" and "scripts" to copy beside vise_core.dll, and a README. Nothing is installed.
param([string]$Version = '1.1.1', [switch]$Kerosene)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$Release = $true
. "$root\festival-files.ps1"
$all = [ordered]@{}
foreach ($set in $FestivalFiles, $FestivalMover) { foreach ($k in $set.Keys) { $all[$k] = $set[$k] } }

$sources = Get-ChildItem "$root\plugin\src", "$root\plugin\include" -File
$binaries = if ($Kerosene) { 'kerosene\OpenMic.asi', 'kerosene\OpenMicPose.asi', 'kerosene\festival.asi' } else { 'festival.asi' }
foreach ($binary in $binaries) {
    $built = Get-Item -LiteralPath "$root\build\$binary"
    $old = $sources | Where-Object LastWriteTime -gt $built.LastWriteTime
    if ($old) { throw "build\$binary is older than $($old.Name -join ', '). Run plugin\build.ps1 first." }
}

$dist = Join-Path $root 'dist'
$name = "Open-Mic-$Version"
if ($Kerosene) { $name += '-Kerosene' }
$dir = Join-Path $dist $name
New-Item -ItemType Directory -Force $dist | Out-Null
if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse }
foreach ($to in $all.Keys) {
    $dst = Join-Path $dir $to
    New-Item -ItemType Directory -Force (Split-Path $dst -Parent) | Out-Null
    Copy-Item -LiteralPath (Join-Path $root $all[$to]) -Destination $dst
}
$readme = if ($Kerosene) { 'kerosene_readme.txt' } else { 'player_readme.txt' }
(Get-Content -Raw "$PSScriptRoot\$readme").Replace('{VERSION}', $Version) | Set-Content -LiteralPath "$dir\README.txt" -Encoding utf8 -NoNewline

# Nothing may be in it that is not for other people
$bad = @()
foreach ($f in Get-ChildItem $dir -Recurse -File) {
    $rel = $f.FullName.Substring($dir.Length + 1)
    if ($f.Extension -notin '.asi', '.ini', '.luau', '.txt', '.ttf', '.png', '.m4a', '.vian', '.moves') { $bad += "$rel is of a kind nobody expects" }
    if ($f.Extension -eq '.m4a' -and $rel -notlike 'scripts\festival\crowd\*') { $bad += "$rel is a sound that is not the crowd's" }
    if ($rel -match 'debug|test_track|film_helper') { $bad += "$rel is a tool of ours" }
    $bytes = [IO.File]::ReadAllBytes($f.FullName)
    foreach ($text in [Text.Encoding]::Latin1.GetString($bytes), [Text.Encoding]::Unicode.GetString($bytes)) {
        if ($text -match '(?i)[a-z]:[\\/](users|games|program files)|\\Users\\|[\w.]+@(gmail|outlook|hotmail)\.' -or $text.Contains($env:USERNAME, 'OrdinalIgnoreCase')) { $bad += "$rel names something of this PC: $($Matches.Values -join ' ')" }
    }
}
if ($bad) { $bad | Sort-Object -Unique; throw 'No zip was made.' }

$zip = Join-Path $dist "$name.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip }
Compress-Archive -Path "$dir\*" -DestinationPath $zip -CompressionLevel Optimal
"$zip"
"$(@(Get-ChildItem $dir -Recurse -File).Count) files, $([Math]::Round((Get-Item $zip).Length / 1MB, 1)) MB; SHA-256 $((Get-FileHash $zip).Hash)"
