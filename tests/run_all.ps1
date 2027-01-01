# Every check that runs without the game, side by side.
param([string]$Bin = ($env:OPENMIC_BIN ?? "$PSScriptRoot\..\..\Tequila\native"), [string]$Show = '^===|^PASS|FAIL|passed|ERROR|\[Festival\]|cameras|crowd:|fastest|bar line')
$t = $PSScriptRoot
$jobs = [ordered]@{
    rig       = Start-ThreadJob { & pwsh -NoProfile -Command "& '$using:t\run_offline.ps1' -Bin '$using:Bin'; exit `$LASTEXITCODE" 2>&1 | Out-String -Width 230 -Stream }
    installer = Start-ThreadJob { & pwsh -NoProfile -File "$using:t\test_install.ps1" 2>&1 }
}
$null = Wait-Job @($jobs.Values)
foreach ($k in $jobs.Keys) { "## $k"; Receive-Job $jobs[$k] | Where-Object { "$_" -match $Show } }
