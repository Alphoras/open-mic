# Use two independent stand-ins with paths that would collide if spaces became underscores.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$temp = Join-Path $root "build\test-$([guid]::NewGuid())"
$first = Join-Path $temp 'My mods'
$second = Join-Path $temp 'My_mods'
$Kerosene = $Release = $true
. "$root\festival-files.ps1"

function Check($ok, $what) {
    if (-not $ok) { throw "FAIL $what" }
    "PASS $what"
}
function Refuses($folder, $reason) {
    try { & "$root\install.ps1" -Kerosene -Bin $folder }
    catch {
        if ($_.Exception.Message -notlike "*$reason*") { throw }
        return $true
    }
    return $false
}

try {
    foreach ($folder in $first, $second) {
        New-Item -ItemType Directory -Path $folder -Force | Out-Null
        foreach ($file in 'Kerosene.asi', 'ViceHook.dll', 'Other.asi') { Set-Content -LiteralPath "$folder\$file" $file }
        Check (Refuses $folder 'ViceLuau.asi') 'requires ViceLuau'
        Set-Content -LiteralPath "$folder\ViceLuau.asi" 'ViceLuau'
    }
    Set-Content -LiteralPath "$first\OpenMicPose.asi" 'other plugin'
    Check (Refuses $first 'OpenMicPose.asi') 'refuses a pose loader owned by someone else'
    Check ((Get-Content "$first\OpenMicPose.asi") -eq 'other plugin' -and !(Test-Path "$first\scripts")) 'conflict leaves target intact'
    Remove-Item -LiteralPath "$first\OpenMicPose.asi"

    # Force a copy error after several files have already been written.
    New-Item -ItemType Directory -Path "$first\scripts" | Out-Null
    Set-Content -LiteralPath "$first\scripts\lib" 'file where a directory is expected'
    $failed = $false
    try { & "$root\install.ps1" -Kerosene -Bin $first } catch { $failed = $true }
    Check ($failed -and !(Test-Path "$first\scripts\festival.luau") -and !(Test-Path (Get-FestivalManifest $first))) 'failed install rolls back'
    Remove-Item -LiteralPath "$first\scripts\lib"

    foreach ($folder in $first, $second) {
        & "$root\install.ps1" -Kerosene -Bin $folder
        foreach ($file in 'OpenMic.asi', 'OpenMicPose.asi', 'festival.asi', 'plugins\vi-emotes-pose.asi', 'scripts\lib\festival_kerosene.luau') {
            Check (Test-Path -LiteralPath "$folder\$file" -PathType Leaf) "$file is installed"
        }
        Check (!(Test-Path "$folder\plugins\festival.asi") -and !(Test-Path "$folder\scripts\lib\festival_debug.luau")) 'one engine and no debug tools'
    }
    Remove-Item "$first\OpenMic.asi"
    & "$root\install.ps1" -Kerosene -Bin $first
    Check (Test-Path "$first\OpenMic.asi") 'reinstall repairs a missing file'
    New-Item -ItemType Directory -Path "$first\scripts\.data" -Force | Out-Null
    Set-Content "$first\scripts\.data\festival.json" '{}'
    Set-Content "$first\scripts\festival.luau" 'edited'
    Check (Refuses $first 'edited') 'upgrade protects edits'
    & "$root\remove.ps1" -Kerosene -Bin $first
    Check ((Get-Content "$first\scripts\festival.luau") -eq 'edited' -and (Get-Content "$first\scripts\.data\festival.json") -eq '{}') 'keeps edits and scores'
    Check (!(Test-Path "$first\OpenMic.asi") -and (Test-Path "$second\OpenMic.asi")) 'removes only the chosen copy'
    & "$root\remove.ps1" -Kerosene -Bin $second
    Check ((Get-Content "$second\Other.asi") -eq 'Other.asi' -and !(Test-Path "$second\festival.asi")) 'leaves unrelated mods alone'
} finally {
    foreach ($folder in $first, $second) {
        $manifest = Get-FestivalManifest $folder
        if (Test-Path -LiteralPath $manifest) { Remove-Item -LiteralPath $manifest }
    }
    if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Force -Recurse }
}
