# Takes Festival out of a build again: only the files install.ps1 put there, and its saved timing and best score.
param([string]$Bin = $env:OPENMIC_BIN, [switch]$Kerosene)
$ErrorActionPreference = 'Stop'
if ($Kerosene -and -not $Bin) { throw 'Use -Bin <the folder containing Kerosene.asi>.' }
if (-not $Bin) { throw 'Say which build: -Bin <the folder that has vise_core.dll>. Or put it in the environment variable OPENMIC_BIN.' }
. "$PSScriptRoot\festival-files.ps1"
$Bin = (Resolve-Path -LiteralPath $Bin).Path.TrimEnd('\')
Assert-FestivalTarget $Bin
$manifest = Get-FestivalManifest $Bin
$lock = if ($Kerosene) { Lock-FestivalTarget $Bin }
try {
if (-not (Test-Path -LiteralPath $manifest)) { "Festival is not installed in $Bin."; return }
$kept = @()
foreach ($f in (Get-Content -Raw $manifest | ConvertFrom-Json).files) {
    $p = Join-Path $Bin $f.path
    if (-not (Test-Path -LiteralPath $p)) { continue }
    if ($FestivalMover.Contains($f.path) -and (Test-Path -LiteralPath "$Bin\scripts\vi_emotes.luau")) { continue } # VI Emotes came later and needs it
    if ((Get-FileHash -LiteralPath $p).Hash -ne $f.sha256) { $kept += $f.path; continue }
    Remove-Item -LiteralPath $p
}
foreach ($d in 'festival.json', 'festival_test.json', 'festival_radio.txt') { # written by our own scripts
    $data = Join-Path $Bin "scripts\.data\$d"
    if (-not $Kerosene -and (Test-Path -LiteralPath $data)) { Remove-Item -LiteralPath $data }
}
Get-ChildItem -LiteralPath (Join-Path $Bin 'scripts\vi_emotes\poses') -Filter 'fest-now-*.vian' -ErrorAction SilentlyContinue | Remove-Item # made by our plugin for the last songs
$songs = Join-Path $Bin 'scripts\festival\songs'
$folders = @(if (Test-Path -LiteralPath $songs) { Get-ChildItem -LiteralPath $songs -Directory | ForEach-Object { "scripts\festival\songs\$($_.Name)" } })
foreach ($d in $folders + 'scripts\festival\songs' + 'scripts\festival\ui' + 'scripts\festival\fonts' + 'scripts\festival\crowd' + 'scripts\festival\moves' + 'scripts\festival\licences' + 'scripts\festival' + 'scripts\vi_emotes\poses' + 'scripts\vi_emotes') { # only empty ones go
    $p = Join-Path $Bin $d
    if ((Test-Path -LiteralPath $p) -and -not (Get-ChildItem -LiteralPath $p -Force)) { Remove-Item -LiteralPath $p }
}
Remove-Item -LiteralPath $manifest
if ($kept) { Write-Warning "Left in place because they were edited after installing: $($kept -join ', ')" }
"Festival is removed from $Bin."
} finally {
    if ($lock) { $lock.Dispose() }
}
