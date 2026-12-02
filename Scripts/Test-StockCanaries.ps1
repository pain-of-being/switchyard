# Import the selected donor reports in a private UE project, fly each fit, then reopen its saved bay.
param(
    [Parameter(Mandatory)][string]$StagingProject,
    [Parameter(Mandatory)][string]$Reports,
    [ValidateSet('Locust','Piranha','Sunder')][string[]]$Chassis = @('Locust','Piranha','Sunder'),
    [string]$EngineRoot = $env:UE_ROOT
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$project = (Resolve-Path -LiteralPath $StagingProject).Path
$stage = Split-Path $project
if ($stage -eq $root) { throw 'Choose a staging project. These imports replace assets under Content/LocalPlaytests.' }
$reportsRoot = (Resolve-Path -LiteralPath $Reports).Path
$results = (New-Item -ItemType Directory -Force (Join-Path $reportsRoot 'NativeChecks')).FullName
$profiles = Join-Path $stage ("Saved\StockCanaryProfiles\" + [guid]::NewGuid())
if (!$EngineRoot) { $EngineRoot = Join-Path $env:ProgramFiles 'Epic Games\UE_5.8' }
$bin = Join-Path $EngineRoot 'Engine\Binaries\Win64'
$env:UE_SKIP_UBT_SDK_SETUP = '1'
$editor = Join-Path $bin 'UnrealEditor.exe'
$commandlet = Join-Path $bin 'UnrealEditor-Cmd.exe'
foreach ($exe in $editor,$commandlet) { & "$PSScriptRoot\Wait-GameFirewall.ps1" -ExecutablePath $exe }

function RunEditor($exe, $flags, $log, $expected) {
    $args = "`"$project`" $flags -unattended -NoSplash -NoCrashDialog -nosound `"-abslog=$log`""
    $process = Start-Process -FilePath $exe -ArgumentList $args -WorkingDirectory $stage -WindowStyle Hidden -PassThru
    if (!$process.WaitForExit(540000)) { Stop-Process -Id $process.Id; throw "Unreal timed out. See $log" }
    if ($process.ExitCode -ne 0 -or !(Select-String -LiteralPath $log -Pattern $expected -Quiet)) { throw "Unreal check failed. See $log" }
}
foreach ($name in $Chassis) {
    $variant = (Get-Content -Raw -LiteralPath "$reportsRoot\$name\$name.json" | ConvertFrom-Json).variant
    # A junction to live content would defeat the staging boundary.
    foreach ($dir in 'Content','Content\LocalPlaytests',"Content\LocalPlaytests\$name") {
        $path = Join-Path $stage $dir
        if ((Test-Path $path) -and ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Use a private writable import directory: $path"
        }
    }
    RunEditor $commandlet "-run=pythonscript `"-script=$PSScriptRoot\ImportStockChassis.py`" -StockChassis=$name `"-StockReports=$reportsRoot`" -d3d11 -sm5" "$results\Import-$name.log" 'STOCK CHASSIS NATIVE IMPORT COMPLETE'
    $map = if ($name -eq 'Locust') { '/Game/LocalPlaytests/CanyonNetwork2017' } else { '/Game/Automation/ControlCourse' }
    $play = "$map -game -RangeSmoke -RangeStockBatch -PilotChassis=$variant -UseFixedTimeStep -fps=60 -d3d11 -sm5 -RenderOffScreen -windowed -ForceRes -ResX=1440 -ResY=900 `"-userdir=$profiles\$name`" `"-RangeShots=$results`""
    RunEditor $editor "$play -RangeStockCanary" "$results\Fly-$variant.log" "Stock chassis batch \| $([regex]::Escape($variant)) \| PASSED"
    RunEditor $editor "$play -RangeStockCanaryReload" "$results\Reload-$variant.log" "Stock canary reload PASSED \| $([regex]::Escape($variant))"
    Write-Output "$variant imported, flown and reloaded."
}
