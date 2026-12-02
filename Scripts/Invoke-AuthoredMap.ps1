[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('Import', 'Verify')][string]$Action,
    [Parameter(Mandatory)][string]$Recipe,
    [string]$EngineRoot = $env:UE_ROOT
)

$ErrorActionPreference = 'Stop'
$recipePath = (Resolve-Path -LiteralPath $Recipe).Path
$root = Split-Path -Parent $PSScriptRoot
$project = Join-Path $root 'MechPrototype.uproject'
if (!$EngineRoot) { $EngineRoot = Join-Path $env:ProgramFiles 'Epic Games\UE_5.8' }
$exe = Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$script = Join-Path $PSScriptRoot 'ImportAuthoredMap.py'
$logDir = Join-Path $root 'Saved\AuthoredMapImports'
$null = New-Item -ItemType Directory -Force -Path $logDir
$log = Join-Path $logDir ('{0}-{1}.log' -f $Action, [guid]::NewGuid().ToString('N'))
$arguments = '"{0}" /Engine/Maps/Entry -run=pythonscript "-script={1}" "-abslog={2}" -unattended -nullrhi -nosound -nop4' -f $project,$script,$log
$marker = 'AUTHORED MAP {0} PASSED' -f $Action.ToUpperInvariant()

& (Join-Path $PSScriptRoot 'Wait-GameFirewall.ps1') -ExecutablePath $exe
$priorRecipe = $env:SWITCHYARD_AUTHORED_MAP
$priorAction = $env:SWITCHYARD_AUTHORED_MAP_ACTION
$priorSdkSetup = $env:UE_SKIP_UBT_SDK_SETUP
try {
    $env:SWITCHYARD_AUTHORED_MAP = $recipePath
    $env:SWITCHYARD_AUTHORED_MAP_ACTION = $Action
    $env:UE_SKIP_UBT_SDK_SETUP = "1"
    $process = Start-Process $exe -ArgumentList $arguments -WorkingDirectory $root -PassThru -WindowStyle Hidden
    $process.WaitForExit()
    if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath $log) -or
        !(Select-String -LiteralPath $log -SimpleMatch $marker -Quiet)) {
        throw "$Action failed. See $log"
    }
    (Select-String -LiteralPath $log -SimpleMatch $marker).Line
} finally {
    $env:SWITCHYARD_AUTHORED_MAP = $priorRecipe
    $env:SWITCHYARD_AUTHORED_MAP_ACTION = $priorAction
    $env:UE_SKIP_UBT_SDK_SETUP = $priorSdkSetup
}
