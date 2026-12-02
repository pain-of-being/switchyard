[CmdletBinding()]
param([string]$EngineRoot = $env:UE_ROOT)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
if (!$EngineRoot) {
    $Version = [version](Get-Content -Raw -LiteralPath (Join-Path $Root '.ue-version')).Trim()
    $EngineRoot = Join-Path $env:ProgramFiles ("Epic Games\UE_" + $Version.ToString(2))
}
& (Join-Path $PSScriptRoot 'Windows.ps1') -Action Build -EngineRoot $EngineRoot

$Editor = Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor.exe'
$Project = Join-Path $Root 'MechPrototype.uproject'
$GameArgs = '"{0}" /Game/Switchyard/Maps/SiltbreakCanyon?Deploy -game -windowed -ResX=1280 -ResY=720 "-ini:Game:[/Script/EngineSettings.GeneralProjectSettings]:ProjectDisplayedTitle=Mech Prototype | Redwater Canyon"' -f $Project
Start-Process -FilePath $Editor -WorkingDirectory $Root -ArgumentList $GameArgs
