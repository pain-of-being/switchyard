[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('Import','Verify','Travel')][string]$Action,
    [Parameter(Mandatory)][ValidatePattern('^[A-Za-z][A-Za-z0-9]*2017$')][string]$World,
    [ValidateSet('all','materials','level','scenery','collision','forest-details','forest-water','forest-wreck')][string]$Stage = 'all',
    [string]$EngineRoot = $env:UE_ROOT
)

$ErrorActionPreference = 'Stop'
if ($World -eq 'CanyonNetwork2017') { throw 'Use the dedicated Canyon tools for the default world.' }
$projectDir = Split-Path -Parent $PSScriptRoot
$projectFile = Join-Path $projectDir 'MechPrototype.uproject'
if (!$EngineRoot) { $EngineRoot = Join-Path $env:ProgramFiles 'Epic Games\UE_5.8' }
$binaries = Join-Path $EngineRoot 'Engine\Binaries\Win64'
$evidence = Join-Path $projectDir "Saved\MapProof2017\$World"
New-Item -ItemType Directory -Force -Path $evidence | Out-Null
$log = Join-Path $evidence ($Action + '.log')
$package = "/Game/LocalPlaytests/$World"

if ($Action -eq 'Travel') {
    $exe = Join-Path $binaries 'UnrealEditor.exe'
    # The normal hangar test needs a fresh player inventory on each run.
    $profile = Join-Path $evidence ('Player-' + [guid]::NewGuid().ToString('N'))
    $arguments = '"{0}" /Game/LocalPlaytests/CanyonNetwork2017 -game "-RangeHangarSmoke={1}" "-userdir={2}" "-abslog={3}" -RenderOffScreen -windowed -ForceRes -ResX=1440 -ResY=900 -unattended' -f $projectFile,$package,$profile,$log
    $marker = 'Hangar smoke PASSED'
} else {
    $exe = Join-Path $binaries 'UnrealEditor-Cmd.exe'
    $script = if ($Action -eq 'Import') { 'Import2017Map.py' } else { 'Verify2017Map.py' }
    $arguments = '"{0}" /Engine/Maps/Entry -run=pythonscript "-script={1}" "-abslog={2}" -unattended -nullrhi -nosound -nop4' -f $projectFile,(Join-Path $PSScriptRoot $script),$log
    $marker = if ($Action -eq 'Import') { 'NATIVE 2017 MAP IMPORT PASSED' } else { 'NATIVE 2017 MAP VALIDATION PASSED' }
}

& (Join-Path $PSScriptRoot 'Wait-GameFirewall.ps1') -ExecutablePath $exe
$prior = @{}
$settings = @{SWITCHYARD_MAP_IMPORT=$World; SWITCHYARD_MAP_EVIDENCE=$evidence; SWITCHYARD_MAP_STAGE=$Stage; UE_SKIP_UBT_SDK_SETUP='1'}
try {
    foreach ($key in $settings.Keys) {
        $prior[$key] = [Environment]::GetEnvironmentVariable($key, 'Process')
        [Environment]::SetEnvironmentVariable($key, $settings[$key], 'Process')
    }
    $process = Start-Process $exe -ArgumentList $arguments -WorkingDirectory $projectDir -PassThru -WindowStyle Hidden
    $process.WaitForExit()
    if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $log) -or
        !(Select-String -LiteralPath $log -SimpleMatch $marker -Quiet)) {
        throw "$Action failed for $World. See $log"
    }
    if ($Action -eq 'Travel' -and !(Select-String -LiteralPath $log -SimpleMatch "LoadMap: $package" -Quiet)) {
        throw "The hangar did not travel to $package. See $log"
    }
    Write-Output "$World $Action passed. $log"
} finally {
    foreach ($key in $prior.Keys) { [Environment]::SetEnvironmentVariable($key,$prior[$key],'Process') }
}
