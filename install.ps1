# Puts Open Mic into a game folder that has VISE: pwsh install.ps1 -Bin <the folder that has vise_core.dll>
# It adds files only: nothing of the build, VISE or VI Emotes is changed.
# -Release leaves our own tools out (the number row, the test track).
param([string]$Bin = $env:OPENMIC_BIN, [switch]$Release, [switch]$Kerosene)
$ErrorActionPreference = 'Stop'
if ($Kerosene -and -not $Bin) { throw 'Use -Bin <the folder containing Kerosene.asi>.' }
if (-not $Bin) { throw 'Say which build: -Bin <the folder that has vise_core.dll>. Or put it in the environment variable OPENMIC_BIN.' }
if ($Kerosene) { $Release = $true }
. "$PSScriptRoot\festival-files.ps1"
$Bin = (Resolve-Path -LiteralPath $Bin).Path.TrimEnd('\')
Assert-FestivalTarget $Bin

$manifest = Get-FestivalManifest $Bin
$lock = if ($Kerosene) { Lock-FestivalTarget $Bin }
try {
$ours = @{}
if (Test-Path -LiteralPath $manifest) { (Get-Content -Raw $manifest | ConvertFrom-Json).files | ForEach-Object { $ours[$_.path] = $_.sha256 } }
# VI Emotes' plugin moves the band. A player's own copy, whatever its version, stays as it is; ours goes in where there is none.
$mover = "$Bin\plugins\vi-emotes-pose.asi"
$theirs = (Test-Path -LiteralPath $mover) -and ((Test-Path -LiteralPath "$Bin\scripts\vi_emotes.luau") -or -not $ours.ContainsKey('plugins\vi-emotes-pose.asi') -or
    (Get-FileHash -LiteralPath $mover).Hash -ne $ours['plugins\vi-emotes-pose.asi'])
if ($Kerosene) {
    if (Test-Path -LiteralPath "$Bin\plugins\festival.asi") { throw 'Remove the VISE installation of Open Mic first.' }
    if (Test-Path -LiteralPath "$Bin\vi-emotes-pose.asi") { throw 'A separate root-level pose plugin is already installed.' }
    if ($theirs -or (Test-Path -LiteralPath "$Bin\scripts\vi_emotes.luau")) { throw 'A separate VI Emotes installation is present. Check its loader before installing Open Mic.' }
}
if ($theirs) { $FestivalMover.Keys | ForEach-Object { $ours.Remove($_) } }
else { foreach ($to in $FestivalMover.Keys) { if ($Kerosene -or $ours.ContainsKey($to) -or -not (Test-Path -LiteralPath (Join-Path $Bin $to))) { $FestivalFiles[$to] = $FestivalMover[$to] } } }
foreach ($to in $FestivalFiles.Keys) {
    if (-not (Test-Path -LiteralPath (Join-Path $FestivalRoot $FestivalFiles[$to]))) { throw "Missing $($FestivalFiles[$to]). Build it with plugin\build.ps1." }
    if ($Kerosene -and $ours.ContainsKey($to) -and (Test-Path -LiteralPath (Join-Path $Bin $to)) -and
        (Get-FileHash -LiteralPath (Join-Path $Bin $to)).Hash -ne $ours[$to]) { throw "$to was edited after installation." }
    if ((Test-Path -LiteralPath (Join-Path $Bin $to)) -and -not $ours.ContainsKey($to)) { throw "$to is already there and is not from this installer. Nothing was changed." }
}
# Files an older version put there and this one no longer has
$gone = $ours.Keys | Where-Object { -not $FestivalFiles.Contains($_) }
if ($Kerosene) {
    # Back up owned files before an upgrade. On a locked destination or a failed
    # copy, restore the previous install and leave its manifest usable.
    $backup = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString())
    $touched = [Collections.Generic.List[string]]::new()
    $restoreErrors = @()
    New-Item -ItemType Directory -Force (Split-Path $manifest -Parent), $backup | Out-Null
    try {
        $files = foreach ($to in $FestivalFiles.Keys) {
            $src = Join-Path $FestivalRoot $FestivalFiles[$to]
            $dst = Join-Path $Bin $to
            $hash = (Get-FileHash -LiteralPath $src).Hash
            if ($hash -ne $ours[$to] -or -not (Test-Path -LiteralPath $dst)) {
                New-Item -ItemType Directory -Force (Split-Path $dst -Parent) | Out-Null
                if (Test-Path -LiteralPath $dst) { Copy-Item -LiteralPath $dst -Destination "$backup\$($touched.Count)" }
                $touched.Add($dst)
                Copy-Item -LiteralPath $src -Destination $dst -Force
                if ((Get-FileHash -LiteralPath $dst).Hash -ne $hash) { throw "Incomplete copy of $to" }
            }
            [pscustomobject]@{ path = $to; sha256 = $hash }
        }
        foreach ($g in $gone) {
            $dst = Join-Path $Bin $g
            if ((Test-Path -LiteralPath $dst) -and (Get-FileHash -LiteralPath $dst).Hash -eq $ours[$g]) {
                Copy-Item -LiteralPath $dst -Destination "$backup\$($touched.Count)"
                Remove-Item -LiteralPath $dst
                $touched.Add($dst)
            }
        }
        [pscustomobject]@{ bin = $Bin; installed = (Get-Date).ToString('s'); files = @($files) } |
            ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$manifest.tmp"
        [IO.File]::Move("$manifest.tmp", $manifest, $true)
    } catch {
        $problem = $_
        for ($i = $touched.Count - 1; $i -ge 0; $i--) {
            try {
                if (Test-Path -LiteralPath "$backup\$i") { Copy-Item -LiteralPath "$backup\$i" -Destination $touched[$i] -Force }
                elseif (Test-Path -LiteralPath $touched[$i]) { Remove-Item -LiteralPath $touched[$i] }
            } catch { $restoreErrors += $touched[$i] }
        }
        if ($restoreErrors) { throw "$problem. Check $($restoreErrors -join ', '). Backups: $backup" }
        throw
    } finally {
        if (-not $restoreErrors) { Remove-Item -LiteralPath $backup -Recurse -Force }
    }
    "Open Mic installed in $Bin ($(@($files).Count) files). Open Kerosene > Addons > Open Mic."
    return
}
$files = foreach ($to in $FestivalFiles.Keys) {
    $dst = Join-Path $Bin $to
    New-Item -ItemType Directory -Force (Split-Path $dst -Parent) | Out-Null
    Copy-Item -LiteralPath (Join-Path $FestivalRoot $FestivalFiles[$to]) -Destination $dst -Force
    [pscustomobject]@{ path = $to; sha256 = (Get-FileHash -LiteralPath $dst).Hash }
}
foreach ($g in $gone) {
    $old = Join-Path $Bin $g
    if ((Test-Path -LiteralPath $old) -and (Get-FileHash -LiteralPath $old).Hash -eq $ours[$g]) {
        Remove-Item -LiteralPath $old
        $d = Split-Path $old -Parent
        if ($d -like '*\festival\songs\*' -and -not (Get-ChildItem -LiteralPath $d -Force)) { Remove-Item -LiteralPath $d } # the folder of a song that is no longer copied
    }
}
# The timing measured with the test build still counts
$old, $new = "$Bin\scripts\.data\festival_test.json", "$Bin\scripts\.data\festival.json"
if ((Test-Path -LiteralPath $old) -and -not (Test-Path -LiteralPath $new)) { Copy-Item -LiteralPath $old -Destination $new }
New-Item -ItemType Directory -Force (Split-Path $manifest -Parent) | Out-Null
[pscustomobject]@{ bin = $Bin; installed = (Get-Date).ToString('s'); files = @($files) } | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifest
"The band is moved by $(if ($theirs) { 'the VI Emotes plugin that was already there' } else { 'the VI Emotes plugin that comes with this mod' })."
"Festival is installed in $Bin ($(@($files).Count) files). In game: go to a microphone on the map, hold L2 (or the right mouse button) and look at the stage."
} finally {
    if ($lock) { $lock.Dispose() }
}
