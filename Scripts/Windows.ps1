[CmdletBinding()]
param(
    [ValidateSet('Test', 'Build', 'Play', 'PlayBot', 'Package')]
    [string]$Action = 'Play',
    [string]$EngineRoot = $env:UE_ROOT,
    [string]$ArtifactDirectory,
    # Which Timber Wolf bodies a package contains. The old hand-made body is always included.
    # Latest is the project's body: only it has every OmniPod housing the Mech Lab and AI roster use.
    [ValidateSet('All', '2017', 'Latest', 'Old')]
    [string]$TimberWolf = 'Latest'
    ,
    # Leave the Trump voice pack (cockpit voices, callouts, weapon layers and reactions) out of a package.
    [switch]$NoTrumpAudio
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Project = Join-Path $Root 'MechPrototype.uproject'

function Assert-Exit([string]$Step) {
    if ($LASTEXITCODE -ne 0) { throw "$Step exited with code $LASTEXITCODE" }
}

function Get-SourceHash([string]$Path) {
    $Stream = [IO.File]::OpenRead($Path)
    $Hasher = [Security.Cryptography.SHA256]::Create()
    try {
        return [BitConverter]::ToString($Hasher.ComputeHash($Stream)).Replace('-', '')
    } finally {
        $Stream.Dispose()
        $Hasher.Dispose()
    }
}

function Test-Chassis {
    $VsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (!(Test-Path $VsWhere)) { throw 'Install Visual Studio C++ Build Tools to run Windows tests.' }
    $VsPath = & $VsWhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$VsPath) { throw 'Visual Studio is missing the x64 C++ build tools.' }
    $DevCmd = Join-Path $VsPath 'VC\Auxiliary\Build\vcvars64.bat'
    $TempDir = New-Item -ItemType Directory (Join-Path ([IO.Path]::GetTempPath()) ("mech-tests-" + [Guid]::NewGuid()))
    Push-Location $TempDir.FullName
    try {
        $Batch = @"
@echo off
call "$DevCmd" >nul
if errorlevel 1 exit /b 1
for %%S in (chassis_model weapon_group weapon_definition mech_loadout bot_brain large_pulse) do (
    cl /nologo /std:c++17 /EHsc /W4 /WX /I"$Root\Source\MechPrototype" "$Root\tests\%%S_tests.cpp" "$Root\Source\MechPrototype\ChassisModel.cpp" /Fe:%%S-tests.exe
    if errorlevel 1 exit /b 1
    %%S-tests.exe
    if errorlevel 1 exit /b 1
)
"@
        Set-Content -LiteralPath 'run.cmd' -Encoding Default -Value $Batch
        # A bare name is not searched in the current folder when NoDefaultCurrentDirectoryInExePath is set.
        & $env:ComSpec /d /c .\run.cmd
        Assert-Exit 'Native chassis tests'
    } finally {
        Pop-Location
        Remove-Item -LiteralPath $TempDir.FullName -Recurse -Force
    }
}

if ($Action -eq 'Test') {
    Test-Chassis
    return
}

$Pin = (Get-Content -Raw (Join-Path $Root '.ue-version')).Trim()
if (!$EngineRoot) {
    $MajorMinor = ([version]$Pin).ToString(2)
    $EngineRoot = Join-Path $env:ProgramFiles "Epic Games\UE_$MajorMinor"
}
$VersionFile = Join-Path $EngineRoot 'Engine\Build\Build.version'
if (!(Test-Path $VersionFile)) { throw "Unreal $Pin is required. Install it in Epic's Library or set UE_ROOT to its install directory." }
$UE = Get-Content -Raw $VersionFile | ConvertFrom-Json
$Installed = "$($UE.MajorVersion).$($UE.MinorVersion).$($UE.PatchVersion)"
if ($Installed -ne $Pin) { throw "Project requires Unreal $Pin. UE_ROOT points to $Installed." }

$Build = Join-Path $EngineRoot 'Engine\Build\BatchFiles\Build.bat'
$Editor = Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor.exe'
$PlayMap = '/Game/LocalPlaytests/CanyonNetwork2017'
$ControlCourse = '/Game/Automation/ControlCourse'
if ($Action -ne 'Build' -and !(Test-Path -LiteralPath (Join-Path $Root 'Content\LocalPlaytests\CanyonNetwork2017.umap'))) {
    throw 'Import the October 2017 Canyon Network first. The local map import instructions are in README.md.'
}
if ($Action -eq 'Package') { Test-Chassis }
& $Build MechPrototypeEditor Win64 Development "-Project=$Project" -WaitMutex -NoHotReloadFromIDE
Assert-Exit 'Editor target build'
if ($Action -eq 'Build') { return }
if ($Action -eq 'Play' -or $Action -eq 'PlayBot') {
    $BotFlag = if ($Action -eq 'PlayBot') { ' -RangeBot -SkipHangar' } else { '' }
    & (Join-Path $PSScriptRoot 'Wait-GameFirewall.ps1') -ExecutablePath $Editor
    Start-Process -FilePath $Editor -WorkingDirectory $Root -ArgumentList ('"{0}" {1} -game{2}' -f $Project, $PlayMap, $BotFlag)
    return
}

# Identify the exact source snapshot even before the first commit.
$Inputs = @(Get-ChildItem (Join-Path $Root 'Source'), (Join-Path $Root 'Config'), (Join-Path $Root 'Content') -File -Recurse)
$Inputs += Get-Item $Project, (Join-Path $Root '.ue-version')
$Rows = [string[]]@($Inputs | ForEach-Object {
    $Relative = $_.FullName.Substring($Root.Length + 1).Replace('\', '/')
    '{0} {1}' -f $Relative, (Get-SourceHash $_.FullName)
})
[Array]::Sort($Rows, [StringComparer]::Ordinal)
$Hash = [Security.Cryptography.SHA256]::Create()
try {
    $Sum = $Hash.ComputeHash([Text.Encoding]::UTF8.GetBytes([string]::Join([char]10, $Rows)))
} finally { $Hash.Dispose() }
$SourceId = [BitConverter]::ToString($Sum).Replace('-', '').ToLowerInvariant()
$Stamp = [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmssfff')
$Tag = "Switchyard-$($SourceId.Substring(0, 12))-$Stamp"
if (!$ArtifactDirectory) { $ArtifactDirectory = Join-Path $Root 'Artifacts' }
$null = New-Item -ItemType Directory -Path $ArtifactDirectory -Force
$Out = New-Item -ItemType Directory -Path (Join-Path $ArtifactDirectory $Tag)
$PublicArtifacts = Join-Path $Root 'Artifacts'
$PublishMain = $Out.Parent.FullName -eq $PublicArtifacts
$StageRoot = Join-Path $Root "Saved\PlaytestStage\$Stamp"
$Uat = Join-Path $EngineRoot 'Engine\Build\BatchFiles\RunUAT.bat'
# Imported Timber Wolf versions to package. A package defaults to the first of these it contains, else the old body.
$TimberVersions = @(switch ($TimberWolf) { 'All' { '2017', 'Latest' } 'Old' { } default { $TimberWolf } })
foreach ($Version in $TimberVersions) {
    if (!(Test-Path -LiteralPath (Join-Path $Root "Content\LocalPlaytests\TimberWolf$Version\DA_TimberWolfHitModel.uasset"))) {
        throw "The $Version Timber Wolf is not imported. See ArtSource/Chassis/TimberWolf/README.md, or package with -TimberWolf Old."
    }
}
$GameIni = Join-Path $Root 'Config\DefaultGame.ini'
$GameIniText = [IO.File]::ReadAllText($GameIni)
$Excluded = @('2017', 'Latest' | Where-Object { $TimberVersions -notcontains $_ })
# Use the project map list by default. Supplying explicit maps below replaces that list.
$UatArgs = @('BuildCookRun', '-WaitForUATMutex', '-ubtargs=-WaitMutex', "-project=$Project", '-skipbuildeditor', '-nop4', '-platform=Win64', '-clientconfig=Development',
    '-build', '-cook', '-stage', '-pak', '-package', '-prereqs',
    '-nodebuginfo', "-stagingdirectory=$StageRoot", '-unattended', '-utf8output')
$LocalMaps = Join-Path $Root 'Content\LocalPlaytests'
$AuthoredAssets = Join-Path $LocalMaps 'AuthoredMaps'
$AuthoredMaps = @(if (Test-Path -LiteralPath $AuthoredAssets) {
    Get-ChildItem -LiteralPath $AuthoredAssets -Directory | Where-Object {
        $_.Name -cmatch '^[A-Za-z][A-Za-z0-9]{0,63}$' -and
            (Test-Path -LiteralPath (Join-Path $LocalMaps ($_.Name + '.umap')) -PathType Leaf)
    } | Sort-Object Name | ForEach-Object { '/Game/LocalPlaytests/' + $_.Name }
})
if ($AuthoredMaps.Count) {
    $StockMaps = @(Get-Content -LiteralPath (Join-Path $Root 'Config\DefaultGame.ini') | ForEach-Object {
        if ($_ -match '^\s*\+MapsToCook\s*=\s*\(\s*FilePath\s*=\s*"([^"]+)"\s*\)\s*$') { $Matches[1] }
    })
    if (!$StockMaps.Count) { throw 'Could not read MapsToCook from Config/DefaultGame.ini.' }
    $UatArgs += '-MapsToCook=' + (($StockMaps + $AuthoredMaps) -join '+')
}
$ForestShaderFailure = $null
try {
    # Leave excluded content out of this cook only, including anything an earlier cook left behind.
    $Cooked = $GameIniText
    foreach ($Version in $Excluded) {
        $Cooked = $Cooked -replace "(?m)^\+DirectoriesToAlwaysCook=\(Path=""/Game/LocalPlaytests/TimberWolf$Version""\)\r?\n", ''
        Remove-Item -LiteralPath (Join-Path $Root "Saved\Cooked\Windows\MechPrototype\Content\LocalPlaytests\TimberWolf$Version") -Recurse -Force -ErrorAction SilentlyContinue
    }
    if ($NoTrumpAudio) {
        # The pack sits inside the always-cooked audio folder, so it must be named as never cooked.
        $Cooked = $Cooked -replace '(?m)^(\+DirectoriesToAlwaysCook=\(Path="/Game/Switchyard/Audio"\)\r?\n)', ('$1+DirectoriesToNeverCook=(Path="/Game/Switchyard/Audio/Trump")' + [Environment]::NewLine)
        if ($Cooked -notmatch 'DirectoriesToNeverCook=\(Path="/Game/Switchyard/Audio/Trump"\)') { throw 'Could not exclude the Trump voice pack from the cook.' }
        Remove-Item -LiteralPath (Join-Path $Root 'Saved\Cooked\Windows\MechPrototype\Content\Switchyard\Audio\Trump') -Recurse -Force -ErrorAction SilentlyContinue
    }
    if ($Cooked -ne $GameIniText) { [IO.File]::WriteAllText($GameIni, $Cooked) }
    & $Uat @UatArgs | ForEach-Object {
        if (!$ForestShaderFailure -and $_ -match 'Failed to compile Material /Game/LocalPlaytests/Maps2017/ForestColony2017/Materials/') {
            $ForestShaderFailure = $_
        }
        $_
    }
    Assert-Exit 'Win64 build, cook and package'
} finally {
    [IO.File]::WriteAllText($GameIni, $GameIniText)
}
if ($ForestShaderFailure) { throw "Forest Colony would render a fallback material. $ForestShaderFailure" }

$Stage = Join-Path $StageRoot 'Windows'
if (!(Test-Path (Join-Path $Stage 'MechPrototype.exe'))) { throw "Missing staged executable under $Stage" }
$StagedFiles = Get-Content -LiteralPath (Join-Path $Stage 'Manifest_UFSFiles_Win64.txt') -Raw
if ($NoTrumpAudio -and $StagedFiles.Contains('Switchyard/Audio/Trump/')) { throw 'The Trump voice pack is still in this package (-NoTrumpAudio).' }
foreach ($Version in '2017', 'Latest') {
    $Packaged = $StagedFiles.Contains("LocalPlaytests/TimberWolf$Version/")
    if ($Packaged -ne ($TimberVersions -contains $Version)) {
        throw "The $Version Timber Wolf should $(if ($Packaged) { 'not ' })be in this package (-TimberWolf $TimberWolf)."
    }
}
$VersionLine = Select-String -LiteralPath (Join-Path $Root 'Config\DefaultGame.ini') -Pattern '^ProjectVersion=(.+)$'
if (!$VersionLine) { throw 'ProjectVersion is missing from DefaultGame.ini.' }
$Label = "$($VersionLine.Matches[0].Groups[1].Value.Trim()) / $($SourceId.Substring(0, 12))"
Set-Content (Join-Path $Stage 'MechPrototype\BuildInfo.txt') -Value $Label -Encoding ASCII
$Commit = git -C $Root rev-parse --verify --quiet HEAD
if ($LASTEXITCODE -eq 1) { $Commit = $null } else { Assert-Exit 'Read source revision' }
$Status = @(git -C $Root status --porcelain)
Assert-Exit 'Read repository status'
$RenderConfig = Get-Content -LiteralPath (Join-Path $Root 'Config\DefaultEngine.ini')
$DefaultRenderPath = if ($RenderConfig -match '^\s*DefaultGraphicsRHI\s*=\s*DefaultGraphicsRHI_DX12\s*$') {
    if ($RenderConfig -match '^\s*\+?D3D12TargetedShaderFormats\s*=\s*PCD3D_SM6\s*$') { 'D3D12-SM6' } else { 'D3D12-SM5' }
} elseif ($RenderConfig -match '^\s*DefaultGraphicsRHI\s*=\s*DefaultGraphicsRHI_Vulkan\s*$') { 'Vulkan' } else { 'D3D11-SM5' }
$CookedAssets = Get-Content -LiteralPath (Join-Path $Root 'Saved\Cooked\Windows\MechPrototype\Metadata\ReferencedSet.txt') -ErrorAction SilentlyContinue
foreach ($Map in $AuthoredMaps) {
    if ($CookedAssets -notcontains $Map) { throw "Authored map missing from the Windows cook: $Map" }
}
$ScannedCliff = $CookedAssets -contains '/Game/LocalPlaytests/TerrainScans/Cliff/SM_Cliff_Nanite'
$DetailedBank = $CookedAssets -contains '/Game/LocalPlaytests/TerrainScans/Riverbank/SM_RiverbankPilot'
$VisualFeatures = @(
    if ($RenderConfig -match '^\s*r\.DynamicGlobalIlluminationMethod\s*=\s*1\s*$') { 'LumenGI' }
    if ($RenderConfig -match '^\s*r\.ReflectionMethod\s*=\s*1\s*$') { 'LumenReflections' }
    if ($RenderConfig -match '^\s*r\.Shadow\.Virtual\.Enable\s*=\s*(1|True)\s*$') { 'VirtualShadowMaps' }
    if ($ScannedCliff -and $DetailedBank) { 'CanyonTerrainScans' }
)
$Manifest = [ordered]@{
    playtestChannel = if ($PublishMain) { 'main' } else { 'candidate' }
    buildId = $Label
    createdUtc = [DateTime]::UtcNow.ToString('o')
    defaultRenderPath = $DefaultRenderPath
    defaultVisualFeatures = $VisualFeatures
    canyonBenchmarkVersion = 1
    sourceCommit = $Commit
    workingTreeDirty = ($Status.Count -gt 0)
    sourceSha256 = $SourceId
    geometrySha256 = (Get-SourceHash (Join-Path $Root 'Source\MechPrototype\ChassisModel.h'))
    unrealEngine = $Installed
    engineChangelist = $UE.Changelist
    target = 'MechPrototype Win64 Development'
    timberWolfBodies = @($TimberVersions) + 'Old'
    timberWolfDefault = if ($TimberVersions) { $TimberVersions[0] } else { 'Old' }
    trumpAudio = !$NoTrumpAudio
    projectPlugins = @((Get-Content -Raw $Project | ConvertFrom-Json).Plugins | Where-Object { $_.Enabled } | ForEach-Object { $_.Name })
    buildCommand = 'RunUAT.bat ' + ($UatArgs -join ' ')
    handlingReference = 'MWO Timber Wolf, Clan XL 375, permanent pre-May-2017 doubled Basic and Elite efficiencies'
    handlingDataRevision = '386cf0e233bf898efb531e8f11f4567062bf6a70'
    armament = 'Timber Wolf and Victor factory weapons, a fittable Clan Gauss rifle and IS AC/5, optional Clan and Inner Sphere large pulse lasers, per-bay weapon groups and automatic AMS. Range curves and fitting weights use the October 2017 weapon catalogue.'
    chassisArt = 'Timber Wolf TBR-Prime and Victor Dragon Slayer with articulated chassis, independent fitted mounts, native hit surfaces and pilot cockpits'
    playableMap = $PlayMap
    rangeArt = 'Locally imported October 2017 Canyon Network with its original terrain, bridge collision and Testing Grounds spawns'
    knownLimitations = @('Private Canyon matches for online PvP', 'Range-tuned jump fit', 'Provisional chassis geometry', 'Optional equipment drill uses range-tuned timings')
}
$Manifest | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $Stage 'BuildManifest.json') -Encoding UTF8
Copy-Item (Join-Path $Root 'Playtest.txt') $Stage
Copy-Item (Join-Path $Root 'docs\weapon-presentation.md') $Stage
# Playtest.txt sends online pilots to the duel guide.
$StageDocs = New-Item -ItemType Directory -Path (Join-Path $Stage 'docs') -Force
Copy-Item -LiteralPath (Join-Path $Root 'docs\canyon-duel.md') -Destination $StageDocs.FullName
$StageScripts = New-Item -ItemType Directory -Path (Join-Path $Stage 'Scripts') -Force
foreach ($Script in 'Benchmark-Canyon.cmd', 'Benchmark-Canyon.ps1', 'Launch-Playtest.ps1', 'PlaytestBuilds.ps1', 'Wait-GameFirewall.ps1') {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $Script) -Destination $StageScripts.FullName
}
# Pilots open marked duel exchanges from Saved\DuelBookmarks with the same viewer as the checkout.
$StageReplay = New-Item -ItemType Directory -Path (Join-Path $Stage 'Replay') -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Replay-CanyonDuel.py') -Destination $StageReplay.FullName
& (Join-Path $EngineRoot 'Engine\Binaries\ThirdParty\Python3\Win64\python.exe') (Join-Path $Root 'tools\mech-ai\export_canyon_wingmate_review.py') (Join-Path $StageReplay.FullName 'CanyonWingmateReview.html')
Assert-Exit 'Canyon wingmate review export'
$ScanManifest = Get-Content -Raw (Join-Path $Root 'ArtSource\Range\Sources.json') | ConvertFrom-Json
$Credits = @('SWITCHYARD RANGE', 'Photographic source assets from Poly Haven', 'CC0 1.0 - https://polyhaven.com/license', '')
foreach ($Source in $ScanManifest.PSObject.Properties.Value) {
    $Credits += "$($Source.title) - $($Source.artists -join ', ')"
    $Credits += $Source.source
}
if ($ScannedCliff) {
    $Credits += 'Rock Face 02 - Dario Barresi, processed by Rico Cilliers', 'https://polyhaven.com/a/rock_face_02'
}
if ($CookedAssets -contains '/Game/LocalPlaytests/ForestColony2017') {
    $Credits += '', 'Forest Colony (2017) by Piranha Games. Additional scanned surfaces from Poly Haven (CC0).'
    $Forest = '/Game/LocalPlaytests/Maps2017/ForestColony2017'
    $Collections = @(
        if ($CookedAssets -contains "$Forest/Materials/M_ForestGround") { 'ForestGround' }
        if ($CookedAssets -contains "$Forest/Textures/T_FF_PineBark_Scan") { 'ForestFoliage' }
        if ($CookedAssets -contains "$Forest/Textures/T_FC_CliffRock_NR") { 'ForestCliffs' }
    )
    $Credited = @{}
    foreach ($Collection in $Collections) {
        $Sources = Get-Content -LiteralPath (Join-Path $Root "ArtSource\Maps\$Collection\Sources.json") -Raw | ConvertFrom-Json
        foreach ($Source in $Sources.PSObject.Properties.Value) {
            if ($Credited.ContainsKey($Source.source)) { continue }
            $Credited[$Source.source] = $true
            $Artists = if ($Source.artists) { $Source.artists -join ', ' } else { $Source.author }
            $Credits += "$($Source.title) - $Artists", $Source.source
        }
    }
}
$Credits += @('', 'Switchyard weapon models, synthesized firing layers and impact effects are original project work. The private 2017 build uses Canyon Network, mech interiors and audio from MechWarrior Online by Piranha Games.')
$HasMenuPlaylist = Test-Path -LiteralPath (Join-Path $Root 'Content\LocalPlaytests\MenuMusic\DA_MenuPlaylist.uasset')
if ($HasMenuPlaylist) {
    $Credits += @('', 'Local menu playlist. Music by Cymora-LoudMusic.',
        'Djent and Melodic Metalcore volumes 2, 15, 17 and 18, including Fractured Light.',
        'The supplied recordings were split at song boundaries and level-matched for playback.')
}
$Credits += @('', 'Bundled menu music by Alexander Nakarada (CreatorChords)',
    'Metal Interlude - https://creatorchords.com/music/metal-interlude/',
    'The Collapse - https://creatorchords.com/music/the-collapse/',
    'Creative Commons Attribution 4.0 International - https://creativecommons.org/licenses/by/4.0/',
    'The stereo menu loop trims the track edges, fades the endings and reduces the master gain.')
$Credits | Set-Content (Join-Path $Stage 'ArtCredits.txt') -Encoding UTF8

# Exercise the files a playtester actually receives. Keep first-run settings outside the archive.
$Candidate = Join-Path $Out.FullName "$Tag.partial.zip"
$TopLevel = @(Get-ChildItem -LiteralPath $Stage -Name)
& tar.exe -a -cf $Candidate -C $Stage @TopLevel
Assert-Exit 'Archive complete playtest bundle'
$Playtest = New-Item -ItemType Directory -Path (Join-Path $Out.FullName 'Windows')
& tar.exe -xf $Candidate -C $Playtest.FullName
Assert-Exit 'Extract playtest ZIP'

$Exe = Join-Path $Playtest.FullName 'MechPrototype.exe'
& (Join-Path $PSScriptRoot 'Wait-GameFirewall.ps1') -ExecutablePath $Exe
# Render unattended checks into a separate mixer so they can run quietly alongside a player's session.
# The release suite measures the old hand-made Timber Wolf; imported bodies get their own checks below.
function Start-PackagedCheck([string]$Arguments, [string]$TimberBody = 'Old') {
    Start-Process -FilePath $Exe -ArgumentList "$Arguments -TimberWolfBuild=$TimberBody -AllowAudio -AudioMixer -DeterministicAudio" -WorkingDirectory $Playtest.FullName -PassThru -Wait -WindowStyle Hidden
}
$DropLog = Join-Path $Out.FullName 'Canyon2017.log'
$DropArgs = '-VerifySurveyDrop -UseFixedTimeStep -fps=60 -unattended -RenderOffScreen -windowed "-userdir={0}" "-abslog={1}"' -f (Join-Path $Out.FullName 'SurveyUser'), $DropLog
$DropRun = Start-PackagedCheck $DropArgs
if ($DropRun.ExitCode -ne 0 -or !(Select-String -LiteralPath $DropLog -SimpleMatch "Bringing World $PlayMap.CanyonNetwork2017 up for play" -Quiet) -or
    !(Select-String -LiteralPath $DropLog -SimpleMatch '2017 team spawns supported 128/128' -Quiet) -or !(Select-String -LiteralPath $DropLog -SimpleMatch 'Map drop PASSED' -Quiet)) {
    throw "The extracted game did not start on the verified 2017 Canyon. See $DropLog"
}
if (Test-Path (Join-Path $Root 'Content\LocalPlaytests\TimberWolfCockpit\SM_TimberWolfCockpit.uasset')) {
    $CabinShots = (New-Item -ItemType Directory -Path (Join-Path $Out.FullName 'TimberWolfCockpit')).FullName
    $CabinLog = Join-Path $CabinShots 'Run.log'
    $CabinArgs = '{0} -SkipHangar -RangeSmoke -RangeCockpitView -RequireTimberWolfCockpit -UseFixedTimeStep -fps=60 -d3d11 -unattended -RenderOffScreen -windowed -ForceRes -ResX=1600 -ResY=900 "-userdir={1}" "-abslog={2}" "-RangeShots={3}"' -f $PlayMap, (Join-Path $Out.FullName 'CabinUser'), $CabinLog, $CabinShots
    $CabinRun = Start-PackagedCheck $CabinArgs
    if ($CabinRun.ExitCode -ne 0 -or !(Select-String -LiteralPath $CabinLog -SimpleMatch 'Cockpit visibility PASSED | SM_TimberWolfCockpit' -Quiet)) {
        throw "Packaged Timber Wolf cockpit check failed. See $CabinLog"
    }
}
# Fire each stock arm pair through the rendered pilot view on the playable map.
$BeamLog = Join-Path $Out.FullName 'LaserPairs.log'
$BeamShots = (New-Item -ItemType Directory -Path (Join-Path $Out.FullName 'LaserPairs')).FullName
$BeamArgs = '{0} -RangeSmoke -RangeBeamSides -UseFixedTimeStep -fps=60 -unattended -RenderOffScreen -windowed -ForceRes -ResX=1600 -ResY=900 "-userdir={1}" "-abslog={2}" "-RangeShots={3}"' -f $PlayMap, (Join-Path $Out.FullName 'BeamUser'), $BeamLog, $BeamShots
$BeamRun = Start-PackagedCheck $BeamArgs
if ($BeamRun.ExitCode -ne 0 -or !(Select-String -LiteralPath $BeamLog -SimpleMatch 'Range beam sides PASSED' -Quiet)) {
    throw "Packaged Timber Wolf laser visibility check failed. See $BeamLog"
}
& (Join-Path $PSScriptRoot 'Test-LaserPairs.ps1') -Log $BeamLog -Shots $BeamShots
$AirShots = (New-Item -ItemType Directory -Path (Join-Path $Out.FullName 'JumpJetAim')).FullName
$AirLog = Join-Path $AirShots 'Run.log'
$AirArgs = '{0} -SkipHangar -DragonSlayer -AirFit=Overlap -AirFree -AirAimPhotos -UseFixedTimeStep -fps=240 -RenderOffScreen -windowed -ForceRes -ResX=1280 -ResY=720 -d3d11 -nosound -unattended "-userdir={1}" "-RangeShots={2}" "-abslog={3}" -ExecCmds="t.IdleWhenNotForeground 0,sy.AuditAirAim"' -f $PlayMap, (Join-Path $Out.FullName 'AirUser'), $AirShots, $AirLog
$AirRun = Start-PackagedCheck $AirArgs
if ($AirRun.ExitCode -ne 0 -or !(Select-String -LiteralPath $AirLog -SimpleMatch 'Airborne aim audit PASSED' -Quiet)) {
    throw "Packaged jump-jet aiming check failed. See $AirLog"
}
& (Join-Path $PSScriptRoot 'Test-JumpJetAim.ps1') -Shots $AirShots
$SmokeLog = Join-Path $Out.FullName 'Smoke.log'
$SmokeUser = Join-Path $Out.FullName 'SmokeUser'
# Replay the recorded input timings at 60 Hz, including when screenshot readbacks stall the GPU.
$ArgsLine = '{3} -RangeSmoke -StandardAudio -UseFixedTimeStep -fps=60 -unattended -RenderOffScreen -windowed -ForceRes -ResX=1920 -ResY=1080 "-userdir={0}" "-abslog={1}" "-RangeShots={2}"' -f $SmokeUser, $SmokeLog, $Out.FullName, $ControlCourse
$Smoke = Start-PackagedCheck $ArgsLine
if ($Smoke.ExitCode -ne 0 -or !(Test-Path $SmokeLog) -or
    !(Select-String -LiteralPath $SmokeLog -SimpleMatch "Range smoke PASSED | $Label" -Quiet)) {
    throw "Extracted game smoke check failed. See $SmokeLog"
}
if (Select-String -LiteralPath $SmokeLog -Pattern '/Game/Switchyard.*(missing usage flag|Default Material will be used)|Failed to compile Material.*(TimberWolfFinish|WalkerFinish|YardSurface|Canyon|JetExhaust|CockpitOptics|ImpactMark|ImpactSprite)' -Quiet) {
    throw "A Switchyard material used a fallback. See $SmokeLog"
}
$SightLog = Join-Path $Out.FullName 'Sights.log'
$SightArgs = '{3} -RangeSightSmoke -UseFixedTimeStep -fps=60 -unattended -RenderOffScreen -windowed -ForceRes -ResX=1600 -ResY=1000 "-userdir={0}" "-abslog={1}" "-RangeShots={2}"' -f $SmokeUser, $SightLog, $Out.FullName, $ControlCourse
# Log actual sound starts during the hit drill using the offline mixer.
$SightArgs += ' -StandardAudio "-ini:Engine:[Audio]:UnfocusedVolumeMultiplier=1.0" "-ini:Engine:[Core.Log]:LogAudio=VeryVerbose"'
$SightRun = Start-PackagedCheck $SightArgs
if ($SightRun.ExitCode -ne 0 -or !(Select-String -LiteralPath $SightLog -SimpleMatch 'Range sights PASSED' -Quiet)) {
    throw "Packaged sight and convergence check failed. See $SightLog"
}
if (!(Select-String -LiteralPath $SightLog -SimpleMatch 'New ActiveSound Clan_ER_Laser_Large ' -Quiet) -or
    (Select-String -LiteralPath $SightLog -SimpleMatch 'New ActiveSound PulseArmorHit ' -Quiet)) {
    throw "Expected audible laser fire and silent hit confirmation in the sight drill. See $SightLog"
}
$ParityLog = Join-Path $Out.FullName 'Parity.log'
$ParityArgs = '{3} -RangeParitySmoke -UseFixedTimeStep -fps=60 -unattended -RenderOffScreen -windowed -ForceRes -ResX=1600 -ResY=1000 "-userdir={0}" "-abslog={1}" "-RangeShots={2}"' -f $SmokeUser, $ParityLog, $Out.FullName, $ControlCourse
$ParityRun = Start-PackagedCheck $ParityArgs
if ($ParityRun.ExitCode -ne 0 -or !(Test-Path $ParityLog) -or
    !(Select-String -LiteralPath $ParityLog -SimpleMatch 'Range parity PASSED' -Quiet)) {
    throw "Packaged cockpit parity check failed. See $ParityLog"
}
# A second launch with the same isolated settings verifies the pilot's applied fit survives a restart.
$LabUser = Join-Path $Out.FullName 'LabUser'
foreach ($Mode in 'RangeScaleSmoke', 'RangeMechLabSmoke', 'RangeMechLabReload') {
    $LabLog = Join-Path $Out.FullName "$Mode.log"
    $LabMap = if ($Mode -eq 'RangeMechLabSmoke') { $ControlCourse } else { $PlayMap }
    $LabArgs = '{4} -{0} -UseFixedTimeStep -fps=60 -unattended -RenderOffScreen -windowed -ForceRes -ResX=1280 -ResY=720 "-userdir={1}" "-abslog={2}" "-RangeShots={3}"' -f $Mode, $LabUser, $LabLog, $Out.FullName, $LabMap
    $LabRun = Start-PackagedCheck $LabArgs
    if ($LabRun.ExitCode -ne 0 -or !(Select-String -LiteralPath $LabLog -SimpleMatch "Range smoke PASSED | $Label" -Quiet)) {
        throw "Packaged Mech Lab check failed. See $LabLog"
    }
}
# Exercise the gameplay changes on the shipped terrain with fresh pilot settings.
$Drills = [ordered]@{
    'SensorCover' = '-RangeSensorCover'
    'TimberMovement' = '-RangeMovementSmoke'
    'VictorMovement' = '-RangeMovementSmoke -DragonSlayer'
    'TimberCanyonRoad' = '-RangeMovementSmoke -RangeCanyonRoad'
    'VictorCanyonRoad' = '-RangeMovementSmoke -RangeCanyonRoad -DragonSlayer'
    'TimberFalloff' = '-RangeWeaponFalloff'
    'VictorFalloff' = '-RangeWeaponFalloff -DragonSlayer'
    'ApprovedLasers' = '-SkipHangar -RangeApprovedLasers -StandardAudio'
    'ClanGauss' = '-SkipHangar -RangeClanGauss -StandardAudio'
    'ClanGaussReload' = '-SkipHangar -RangeClanGauss -RangeClanGaussReload -StandardAudio'
    'VictorLab' = '-RangeLabSystems -DragonSlayer'
    'VictorLabReload' = '-RangeLabSystemsReload'
    'AudioTrack' = '-SkipHangar -RangeAudioTrackSmoke'
    'AudioTrackReload' = '-SkipHangar -RangeAudioTrackSmoke -AudioTrackReload -TrumpAudio'
    'AudioTrackReloadTrump' = '-SkipHangar -RangeAudioTrackSmoke -AudioTrackReloadTrump'
}
# These drills switch to the Trump track, which a -NoTrumpAudio package does not contain.
if ($NoTrumpAudio) { foreach ($Key in @($Drills.Keys | Where-Object { $_ -like 'AudioTrack*' })) { $Drills.Remove($Key) } }
foreach ($Drill in $Drills.GetEnumerator()) {
    $Shots = (New-Item -ItemType Directory -Path (Join-Path $Out.FullName $Drill.Key)).FullName
    $Log = Join-Path $Shots 'Run.log'
    $ProfileName = $Drill.Key -replace 'Reload.*$', ''
    $DrillUser = Join-Path $Out.FullName ("User-" + $ProfileName)
    $Arguments = '{0} -RangeSmoke {1} -UseFixedTimeStep -fps=60 -unattended -RenderOffScreen -windowed -ForceRes -ResX=1600 -ResY=900 "-userdir={2}" "-abslog={3}" "-RangeShots={4}"' -f $PlayMap,$Drill.Value,$DrillUser,$Log,$Shots
    $Run = Start-PackagedCheck $Arguments
    if ($Run.ExitCode -ne 0 -or !(Test-Path -LiteralPath $Log) -or !(Select-String -LiteralPath $Log -SimpleMatch "Range smoke PASSED | $Label" -Quiet)) {
        throw "Packaged $($Drill.Key) check failed. See $Log"
    }
}
# Deploy a refitted chassis to Redwater from the packaged hangar, then restart with the same pilot.
foreach ($Mode in 'RangeHangarSmoke', 'RangeHangarReload') {
    $HangarLog = Join-Path $Out.FullName "$Mode.log"
    $HangarMode = if ($Mode -eq 'RangeHangarSmoke') { 'RangeHangarSmoke=/Game/Switchyard/Maps/SiltbreakCanyon' } else { $Mode }
    $HangarArgs = '-{0} -UseFixedTimeStep -fps=60 -unattended -RenderOffScreen -windowed -ForceRes -ResX=1280 -ResY=720 "-userdir={1}" "-abslog={2}" "-RangeShots={3}"' -f $HangarMode, (Join-Path $Out.FullName 'HangarUser'), $HangarLog, $Out.FullName
    $HangarRun = Start-PackagedCheck $HangarArgs
    if ($HangarRun.ExitCode -ne 0 -or !(Select-String -LiteralPath $HangarLog -SimpleMatch 'Hangar smoke PASSED' -Quiet)) {
        throw "Packaged mech bay or deployment check failed. See $HangarLog"
    }
}
$LabMusicLog = Join-Path $Out.FullName 'MechLabAudio.log'
# Keep the offscreen render light enough for the deterministic mixer to fill the silence capture.
$LabMusicArgs = '-RangeMenuMusic -MeasureMenuSilence -UseFixedTimeStep -fps=10 -unattended -RenderOffScreen -windowed -ForceRes -ResX=1280 -ResY=720 "-userdir={0}" "-abslog={1}"' -f (Join-Path $Out.FullName 'LabMusicUser'), $LabMusicLog
$LabMusicArgs += ' -ExecCmds="sg.ShadowQuality 0,sg.EffectsQuality 0,r.Shadow.Virtual.Enable 0,r.Lumen.DiffuseIndirect.Allow 0,r.Lumen.Reflections.Allow 0,r.ScreenPercentage 45,t.MaxFPS 60"'
if ($HasMenuPlaylist) { $LabMusicArgs += ' -RequireMenuPlaylist' }
$LabMusicRun = Start-PackagedCheck $LabMusicArgs
if ($LabMusicRun.ExitCode -ne 0 -or !(Select-String -LiteralPath $LabMusicLog -SimpleMatch 'muted Mech Lab produces a silent stereo master' -Quiet) -or
    !(Select-String -LiteralPath $LabMusicLog -SimpleMatch 'Hangar smoke PASSED' -Quiet)) {
    throw "Packaged Mech Lab audio check failed. See $LabMusicLog"
}
# Save Off, re-enable it after a cold start, then cold-start once more to verify On and the remembered gain.
$ToggleUser = Join-Path $Out.FullName 'MenuSettingsUser'
foreach ($Mode in 'RangeMenuMusicToggle', 'RangeMenuMusicReloadOff', 'RangeMenuMusicReload') {
    $SettingsLog = Join-Path $Out.FullName "$Mode.log"
    $SettingsArgs = '-RangeMenuMusic -{0} -unattended -RenderOffScreen -windowed -ForceRes -ResX=1280 -ResY=720 "-userdir={1}" "-abslog={2}"' -f $Mode, $ToggleUser, $SettingsLog
    $SettingsRun = Start-PackagedCheck $SettingsArgs
    if ($SettingsRun.ExitCode -ne 0 -or !(Select-String -LiteralPath $SettingsLog -SimpleMatch 'Hangar smoke PASSED' -Quiet)) {
        throw "Packaged menu music settings check failed. See $SettingsLog"
    }
}
foreach ($Screenshot in 'Scale-Prime.png', 'Scale-Bare.png', 'Scale-Cockpit.png', 'MechLab.png', 'HUD-Aligned.png', 'HUD-Target.png', 'HUD-LongLane.png', 'HUD-ArmorFacings.png', 'HUD-ComponentHealth.png', 'HUD-ArmLead.png', 'HUD-Twist.png', 'HUD-Weapons.png', 'HUD-Missiles.png', 'Art-TimberWolf.png', 'Art-TimberWolfWalk.png', 'Art-Detail.png', 'Art-Range.png',
    'Canyon-Jump.png', 'Canyon-Landing.png', 'Controls-Help.png', 'Controls-Grid.png', 'Controls-Thermal.png', 'Controls-Night.png', 'Controls-Scope.png', 'Controls-LockHeld.png',
    'Sight-Before.png', 'Sight-Hit.png', 'Sight-Settled.png', 'Sight-FreeArm.png', 'Sight-Chase.png', 'HUD-ThrottleChange.png', 'HUD-ThrottleSettled.png') {
    if (!(Test-Path -LiteralPath (Join-Path $Out.FullName $Screenshot) -PathType Leaf)) {
        throw "The cockpit check did not produce $Screenshot. See $SmokeLog"
    }
}
Add-Type -AssemblyName System.Drawing
# The enemy armor drawing appears only after the visible portion above the ridge has been scanned.
foreach ($Phase in 'Scanning','Partial','Hidden') {
    $Image = [Drawing.Bitmap]::new((Join-Path $Out.FullName "SensorCover\SensorCover-$Phase.png"))
    try {
        $Unit = [Math]::Min($Image.Width / 1152.0, $Image.Height / 720.0)
        $Rim = $Image.GetPixel([int][Math]::Round($Image.Width - 179*$Unit), [int][Math]::Round(52*$Unit))
        $Structure = $Image.GetPixel([int][Math]::Round($Image.Width - 183*$Unit), [int][Math]::Round(52*$Unit))
        $Rear = $Image.GetPixel([int][Math]::Round($Image.Width - 99*$Unit), [int][Math]::Round(49*$Unit))
        $PlateVisible = $Rim.G -gt $Rim.R+45 -and $Rim.B -gt $Rim.R+45 -and $Structure.B -ge $Structure.R+45 -and $Rear.B -ge $Rear.R+45
        if ($PlateVisible -ne ($Phase -eq 'Partial')) { throw "Enemy armor visibility failed in SensorCover-$Phase.png" }
    } finally { $Image.Dispose() }
}
# Orbit changes the view of the chassis and bay with the same Loadout controls drawn above it.
$BeforeOrbit = [Drawing.Bitmap]::new((Join-Path $Out.FullName 'HangarLoadout.png'))
$AfterOrbit = [Drawing.Bitmap]::new((Join-Path $Out.FullName 'HangarOrbit.png'))
try {
    $Changed = 0
    $Samples = 0
    for ($Y = 0.16; $Y -lt 0.90; $Y += 0.02) {
        for ($X = 0.68; $X -lt 0.96; $X += 0.01) {
            $PixelX = [int]($BeforeOrbit.Width * $X)
            $PixelY = [int]($BeforeOrbit.Height * $Y)
            $Before = $BeforeOrbit.GetPixel($PixelX, $PixelY)
            $After = $AfterOrbit.GetPixel($PixelX, $PixelY)
            $Difference = [Math]::Abs($After.R - $Before.R) + [Math]::Abs($After.G - $Before.G) + [Math]::Abs($After.B - $Before.B)
            if ($Difference -gt 24) { $Changed++ }
            $Samples++
        }
    }
    if ($Changed -lt $Samples * 0.06) { throw "The rendered hangar did not respond to orbit ($Changed of $Samples sampled pixels changed)." }
} finally {
    $BeforeOrbit.Dispose()
    $AfterOrbit.Dispose()
}
# Compare the square and both target torso plates across the same 52 m shot.
foreach ($Phase in 'Before', 'Hit', 'Settled') {
    $Image = [Drawing.Bitmap]::new((Join-Path $Out.FullName "Sight-$Phase.png"))
    try {
        $Unit = [Math]::Min($Image.Width / 1152.0, $Image.Height / 720.0)
        $Square = $Image.GetPixel([int][Math]::Round($Image.Width / 2 + 8 * $Unit), [int][Math]::Round($Image.Height / 2 + 8 * $Unit))
        $Rim = $Image.GetPixel([int][Math]::Round($Image.Width - 179 * $Unit), [int][Math]::Round(52 * $Unit))
        $Structure = $Image.GetPixel([int][Math]::Round($Image.Width - 183 * $Unit), [int][Math]::Round(52 * $Unit))
        $Rear = $Image.GetPixel([int][Math]::Round($Image.Width - 99 * $Unit), [int][Math]::Round(49 * $Unit))
        $HitColor = $Square.R -gt 200 -and $Square.G -lt 100 -and $Square.B -lt 110
        $IdleColor = $Square.R -lt 100 -and $Square.G -gt 160 -and $Square.B -gt 170
        $ArmorColor = switch ($Phase) {
            'Before'  { $Rim.G -gt $Rim.R + 45 -and $Rim.B -gt $Rim.R + 45 }
            'Hit'     { $Rim.R -gt 160 -and $Rim.G -lt $Rim.R - 70 -and $Rim.B -lt $Rim.R - 70 }
            'Settled' { $Rim.R -gt 180 -and $Rim.G -gt 95 -and $Rim.G -gt $Rim.B + 45 }
        }
        if (!$ArmorColor -or ($Phase -eq 'Hit' -and !$HitColor) -or ($Phase -ne 'Hit' -and !$IdleColor) -or
            $Structure.B -lt $Structure.R + 45 -or $Rear.B -lt $Rear.R + 45) {
            throw "Rendered reticle or selected armor flash failed in Sight-$Phase.png"
        }
    } finally { $Image.Dispose() }
}
# At Num5 the center of the cyan speed needle settles at 70% of the slanted tape.
foreach ($Phase in 'Change', 'Settled') {
    $Image = [Drawing.Bitmap]::new((Join-Path $Out.FullName "HUD-Throttle$Phase.png"))
    try {
        $Unit = [Math]::Min($Image.Width / 1152.0, $Image.Height / 720.0)
        $Fill, $Needle = foreach ($Level in 0.675, 0.70) {
            $X = [int][Math]::Round($Image.Width / 2 + (-133 + 12 * $Level) * $Unit)
            $Y = [int][Math]::Round($Image.Height + (-24 - 116 * $Level) * $Unit)
            $Image.GetPixel($X, $Y)
        }
        $CommandGreen = $Fill.G -gt $Fill.R + 20 -and $Fill.G -gt $Fill.B + 50
        $SpeedAmber = $Fill.R -gt $Fill.G + 35 -and $Fill.G -gt $Fill.B + 35
        $NeedleCyan = $Needle.G -gt $Needle.R + 50 -and $Needle.B -gt $Needle.R + 50
        if (($Phase -eq 'Change' -and !$CommandGreen) -or ($Phase -eq 'Settled' -and (!$SpeedAmber -or !$NeedleCyan))) {
            throw "Rendered throttle command or speed pointer failed in HUD-Throttle$Phase.png"
        }
    } finally { $Image.Dispose() }
}
# Sample along the vertical armor rail or through the inset structure face. The coordinates
# are in the Timber Wolf silhouette's own plane before the cockpit glass projection.
function Test-ArmorPatch($Image, $Plate, $Layer, $Expected) {
    $Unit = [Math]::Min($Image.Width / 1152.0, $Image.Height / 720.0)
    if ($Plate.Target) {
        $OriginX = $Image.Width - 218 * $Unit
        $OriginY = 33 * $Unit
        $Scale = 168 / 216.0 * $Unit
    } else {
        $OriginX = $Image.Width / 2.0 - 416 * $Unit
        $OriginY = $Image.Height - 136 * $Unit
        $Scale = 177 / 216.0 * $Unit
    }
    $Center = if ($Plate.Rear) { 152 } else { 49 }
    $Direction = if ($Plate.Hand -lt 0) { -1 } else { 1 }
    if ($Plate.Hand -eq 0) {
        $Rows = 18..26
        $Columns = if ($Layer -eq 'rim') { 5.25 } else { -1, 0, 1 }
    } else {
        $Rows = 12..20
        $Columns = if ($Layer -eq 'rim') { 20.95 } else { 13.5, 14.5, 15.5 }
    }
    $MatchedPixels, $Count, $SumR, $SumG, $SumB = 0, 0, 0, 0, 0
    foreach ($Y in $Rows) {
        foreach ($Column in $Columns) {
            $X = $Center + $Direction * $Column
            $Px = [int][Math]::Floor($OriginX + ($X + 0.14 * ($Y - 42)) * $Scale)
            $Py = [int][Math]::Floor($OriginY + (7.2 + $Y - 0.040 * ($X - 8)) * $Scale)
            $Color = $Image.GetPixel($Px, $Py)
            $R, $G, $B = $Color.R, $Color.G, $Color.B
            $SumR += $R
            $SumG += $G
            $SumB += $B
            $Count++
            # Armor is opaque cyan. A stripped rim is translucent and takes its tint from the sky or cockpit
            # behind the panel, so healthy and bare are split by how far both green and blue stand above red.
            $Cyan = [Math]::Min($G, $B) - $R
            $Matched = switch ($Expected) {
                'healthy' { $Cyan -ge 60 }
                'damaged' { $R -gt 160 -and $R -gt $G + 15 -and $R -gt $B + 70 }
                'bare'    { $R -lt 125 -and $Cyan -lt 60 }
            }
            if ($Matched) { $MatchedPixels++ }
        }
    }
    if ($MatchedPixels -lt [Math]::Ceiling($Count * 0.70)) {
        $Rgb = '{0:F0},{1:F0},{2:F0}' -f ($SumR / $Count), ($SumG / $Count), ($SumB / $Count)
        "$($Plate.Name) $Layer expected $Expected, matched $MatchedPixels/$Count pixels, mean RGB ($Rgb)"
    }
}

# Rim expectations after the armor-only hit and after penetration, followed by the
# structure expectation after penetration. Every plate starts healthy in both layers.
$Plates = @(
    @{ Name = 'pilot LT front';  Target = $false; Rear = $false; Hand = -1; States = 'healthy','healthy','damaged' }
    @{ Name = 'pilot LT rear';   Target = $false; Rear = $true;  Hand = -1; States = 'bare','bare','damaged' }
    @{ Name = 'pilot RT front';  Target = $false; Rear = $false; Hand =  1; States = 'healthy','healthy','healthy' }
    @{ Name = 'pilot RT rear';   Target = $false; Rear = $true;  Hand =  1; States = 'healthy','healthy','healthy' }
    @{ Name = 'target CT front'; Target = $true;  Rear = $false; Hand =  0; States = 'healthy','healthy','damaged' }
    @{ Name = 'target CT rear';  Target = $true;  Rear = $true;  Hand =  0; States = 'damaged','bare','damaged' }
    @{ Name = 'target RT front'; Target = $true;  Rear = $false; Hand = -1; States = 'damaged','damaged','healthy' }
    @{ Name = 'target RT rear';  Target = $true;  Rear = $true;  Hand =  1; States = 'healthy','healthy','healthy' }
    @{ Name = 'target LT front'; Target = $true;  Rear = $false; Hand =  1; States = 'healthy','healthy','healthy' }
    @{ Name = 'target LT rear';  Target = $true;  Rear = $true;  Hand = -1; States = 'healthy','healthy','healthy' }
)
$ArmorCaptures = 'HUD-Target.png', 'HUD-ArmorFacings.png', 'HUD-ComponentHealth.png'
$ArmorErrors = @(
    for ($CaptureIndex = 0; $CaptureIndex -lt $ArmorCaptures.Count; $CaptureIndex++) {
        $Capture = $ArmorCaptures[$CaptureIndex]
        $Image = [Drawing.Bitmap]::new((Join-Path $Out.FullName $Capture))
        try {
            foreach ($Plate in $Plates) {
                $Rim = if ($CaptureIndex -gt 0) { $Plate.States[$CaptureIndex - 1] } else { 'healthy' }
                $Fill = if ($CaptureIndex -eq 2) { $Plate.States[2] } else { 'healthy' }
                $Issues = @(
                    Test-ArmorPatch $Image $Plate 'rim' $Rim
                    Test-ArmorPatch $Image $Plate 'fill' $Fill
                )
                foreach ($Issue in $Issues) {
                    "$Capture  $Issue"
                }
            }
        } finally { $Image.Dispose() }
    }
)
if ($ArmorErrors.Count) { throw ("Rendered armor and structure failed:`n" + ($ArmorErrors -join "`n")) }
foreach ($Mode in 'Thermal', 'Night') {
    # A live key can switch HUD state even when a post-process material was omitted from the cook.
    # Sample above the horizon, away from the instruments.
    $Image = [Drawing.Bitmap]::new((Join-Path $Out.FullName "Controls-$Mode.png"))
    try {
        $MatchesPalette = 0
        $Samples = 0
        for ($Y = 0.14; $Y -lt 0.34; $Y += 0.025) {
            for ($X = 0.32; $X -lt 0.65; $X += 0.027) {
                $Pixel = $Image.GetPixel([int]($Image.Width * $X), [int]($Image.Height * $Y))
                $Samples++
                if ($Mode -eq 'Thermal') {
                    if ([Math]::Abs($Pixel.R - $Pixel.B) -lt 12 -and $Pixel.G -lt 145) { $MatchesPalette++ }
                } elseif ($Pixel.G -gt $Pixel.R + 16 -and $Pixel.G -gt $Pixel.B + 12 -and $Pixel.G -lt 247) {
                    $MatchesPalette++
                }
            }
        }
        if ($MatchesPalette -lt $Samples * 0.8) { throw "$Mode optics failed the rendered palette check ($MatchesPalette/$Samples)." }
    } finally { $Image.Dispose() }
}
# Each packaged imported Timber Wolf: donor hit shapes, the Mech Lab with its donor racks and, where the
# version has every housing, all OmniPod layouts.
foreach ($Version in $TimberVersions) {
    $TimberChecks = [ordered]@{ Hits = @($PlayMap, '-RangeSmoke -RangeNativeTimberWolfHits -SkipHangar'); MechLab = @($ControlCourse, '-RangeMechLabSmoke') }
    if ($Version -eq 'Latest') { $TimberChecks.Pods = @($PlayMap, '-RangeSmoke -RangeNativeTimberWolfPods -SkipHangar') }
    foreach ($Check in $TimberChecks.GetEnumerator()) {
        $Shots = (New-Item -ItemType Directory -Path (Join-Path $Out.FullName "TimberWolf$Version-$($Check.Key)")).FullName
        $Log = Join-Path $Shots 'Run.log'
        $CheckArgs = '{0} {1} -UseFixedTimeStep -fps=60 -unattended -RenderOffScreen -windowed -ForceRes -ResX=1280 -ResY=720 -nosound "-userdir={2}" "-abslog={3}" "-RangeShots={4}"' -f $Check.Value[0], $Check.Value[1], (Join-Path $Shots 'User'), $Log, $Shots
        $Run = Start-PackagedCheck $CheckArgs $Version
        if ($Run.ExitCode -ne 0 -or !(Select-String -LiteralPath $Log -SimpleMatch 'Range smoke PASSED' -Quiet)) {
            throw "Packaged $Version Timber Wolf $($Check.Key) check failed. See $Log"
        }
    }
}
$Zip = Join-Path $Out.FullName "$Tag.zip"
Move-Item -LiteralPath $Candidate -Destination $Zip
. (Join-Path $PSScriptRoot 'PlaytestBuilds.ps1')
if ($PublishMain) {
    $Current = Update-PublishedPlaytest $PublicArtifacts
    if (!$Current) { throw 'The published Win64 package could not be resolved by the playtest launcher.' }
    Write-Output "Current playtest: $($Current.Info.buildId)"
}
Remove-PlaytestLaunchers $Stage
Write-Output "Win64 range verified. Playtest ZIP: $Zip"
