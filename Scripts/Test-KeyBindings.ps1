[CmdletBinding()]
param([Parameter(Mandatory)][string]$ExecutablePath)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Trial = Join-Path $Root ("Saved\KeyBindingChecks\" + [guid]::NewGuid().ToString('N'))
$Profile = Join-Path $Trial 'Pilot'
$Config = Join-Path $Profile 'Saved\Config\Windows\GameUserSettings.ini'
[void][IO.Directory]::CreateDirectory((Split-Path -Parent $Config))
[IO.File]::WriteAllText($Config, "[/Script/Engine.GameUserSettings]`r`nVersion=5`r`n`r`n[Switchyard.Verification]`r`nKeyBindingNeighbor=keep`r`n")
$Game = (Resolve-Path -LiteralPath $ExecutablePath).Path

foreach ($Phase in @('Apply', 'Reload', 'Restored')) {
    $Log = Join-Path $Trial "$Phase.log"
    $Mode = switch ($Phase) { 'Reload' { '-KeyBindingsReload' } 'Restored' { '-KeyBindingsRestored' } default { '' } }
    $Line = '/Game/LocalPlaytests/CanyonNetwork2017 -RangeSmoke -RangeKeyBindings {0} -nosound -RenderOffscreen -Windowed -ResX=1280 -ResY=800 -d3d11 -sm5 -unattended -nosplash "-userdir={1}" "-abslog={2}"' -f $Mode, $Profile, $Log
    $GameProcess = & (Join-Path $PSScriptRoot 'Launch-Playtest.ps1') -ExecutablePath $Game -ArgumentLine $Line -Wait -PassThru -Hidden
    if ($GameProcess.ExitCode -ne 0 -or !(Test-Path -LiteralPath $Log) -or !(Select-String -LiteralPath $Log -SimpleMatch 'Range smoke PASSED' -Quiet)) {
        throw "Key binding phase $Phase failed. See $Log"
    }
    $Saved = Get-Content -LiteralPath $Config -Raw
    if ($Saved -notmatch '(?m)^KeyBindingNeighbor=keep\s*$') { throw "Unrelated preference missing after $Phase. See $Config" }
    foreach ($Pair in @{Target='Q:0'; TargetOverlay='R:0'; ThrottlePreset7='E:0'; SteerLeft='PageDown:0'}.GetEnumerator()) {
        $Present = $Saved -match ('(?m)^{0}={1}\s*$' -f $Pair.Key, $Pair.Value)
        if ($Present -ne ($Phase -eq 'Apply')) { throw "Unexpected saved $($Pair.Key) after $Phase. See $Config" }
    }
    $Count = Select-String -LiteralPath $Log -Pattern 'Controls \| (\d+) checks, 0 failed' | Select-Object -Last 1
    if (!$Count) { throw "Missing input checks in $Log" }
    Write-Output ("{0} passed {1} native checks." -f $Phase, $Count.Matches[0].Groups[1].Value)
}
Write-Output "Private profile and logs: $Trial"
