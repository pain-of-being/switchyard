# Exercise normal package discovery without opening the game or using the pilot's profile.
$ErrorActionPreference = 'Stop'
$Fixture = Join-Path ([IO.Path]::GetTempPath()) ('sy-launch-test-' + [Guid]::NewGuid().ToString('N') + ' with spaces')
$Scripts = Join-Path $Fixture 'Scripts'
$Launcher = Join-Path $Scripts 'Launch-Playtest.ps1'
$Benchmark = Join-Path $Scripts 'Benchmark-Canyon.ps1'
$Map = '/Game/LocalPlaytests/CanyonNetwork2017'

function New-TestBuild([string]$Name, [string]$Utc, [string]$Renderer, [string[]]$Features, [int]$BenchmarkVersion) {
    $Windows = Join-Path $Fixture "Artifacts\Switchyard-$Name\Windows"
    foreach ($File in 'MechPrototype.exe', 'MechPrototype\Binaries\Win64\MechPrototype.exe', 'MechPrototype\Content\Paks\Game.pak') {
        $Path = Join-Path $Windows $File
        [void][IO.Directory]::CreateDirectory((Split-Path -Parent $Path))
        [IO.File]::WriteAllText($Path, '')
    }
    $Info = @{ playableMap = $Map }
    if ($Utc) { $Info.createdUtc = $Utc }
    if ($Renderer) { $Info.defaultRenderPath = $Renderer }
    if ($Features) { $Info.defaultVisualFeatures = $Features }
    if ($BenchmarkVersion) { $Info.canyonBenchmarkVersion = $BenchmarkVersion }
    $Info | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $Windows 'BuildManifest.json')
    return (Join-Path $Windows 'MechPrototype.exe')
}

function Start-Process($FilePath, $WorkingDirectory, $Wait, $PassThru, $ArgumentList, $WindowStyle) {
    if ($ArgumentList -match '-CanyonBenchmarkOutput="([^"]+)"') {
        $Run = $Matches[1]
        $Profile = Join-Path $Run 'User'
        $Log = Join-Path $Run 'CanyonBenchmark.log'
        $ExpectedArgs = "$Map -SkipHangar -CanyonBenchmark -CanyonMaxGraphics " +
            ('-CanyonBenchmarkOutput="{0}" -userdir="{1}" -abslog="{2}"' -f $Run, $Profile, $Log)
        $Physical = [CanyonBenchmarkDisplay]::PhysicalDesktopSize()
        if ($ExpectOffscreen) { $ExpectedArgs += ' -RenderOffScreen -windowed' }
        $ExpectedArgs += " -ForceRes -ResX=$($Physical.Width) -ResY=$($Physical.Height)"
        if ($FilePath -ne $ExpectedBenchmarkExe -or !$Wait -or !$PassThru -or $ArgumentList -ne $ExpectedArgs) {
            throw "Unexpected benchmark invocation for $FilePath with $ArgumentList."
        }
        $Ini = Get-Content -LiteralPath (Join-Path $Profile 'Saved\Config\Windows\GameUserSettings.ini')
        $Mode = if ($ExpectOffscreen) { 2 } else { 1 }
        if ($Ini -notcontains "FullscreenMode=$Mode" -or $Ini -notcontains "ResolutionSizeX=$($Physical.Width)" -or
            $Ini -notcontains "ResolutionSizeY=$($Physical.Height)") { throw 'Expected an isolated physical desktop-sized profile.' }
        if ($FakeResult -in @('Complete', 'WrongSize')) {
            [IO.File]::WriteAllLines((Join-Path $Run 'Summary.csv'), @('Section,Frames,Seconds,AverageFPS','Fixture,60,1,60','Overall,60,1,60'))
            $Viewport = if ($FakeResult -eq 'WrongSize') { '1x1' } else { "$($Physical.Width)x$($Physical.Height)" }
            [IO.File]::WriteAllText($Log, "LogTemp: Display: Canyon benchmark | build Fixture | GPU Mock | viewport $Viewport | quality tier 4")
        }
        if ($FakeResult -eq 'BootstrapCanceled') {
            [IO.File]::WriteAllText($Log, '[2026.01.01-00.00.00:000][ 42]LogTemp: Display: Canyon benchmark canceled.')
        }
        return [pscustomobject]@{ ExitCode = $(if ($FakeResult -eq 'Canceled') { 2 } else { 0 }) }
    }
    [pscustomobject]@{ Path = $FilePath; Arguments = $ArgumentList; Directory = $WorkingDirectory }
}

function Assert-Choice([string]$Expected) {
    $Choice = & $Launcher -PassThru
    if ($Choice.Path -ne $Expected) { throw "Expected $Expected, selected $($Choice.Path)." }
    if ($Choice.Arguments) { throw "Normal launch overrode the saved graphics profile: $($Choice.Arguments)" }
    if ($Choice.Directory -ne (Split-Path -Parent $Expected)) { throw 'Wrong package working directory.' }
}

try {
    [void][IO.Directory]::CreateDirectory($Scripts)
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Launch-Playtest.ps1') -Destination $Launcher
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Benchmark-Canyon.ps1') -Destination $Benchmark
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'PlaytestBuilds.ps1') -Destination $Scripts
    Set-Content -LiteralPath (Join-Path $Scripts 'Wait-GameFirewall.ps1') -Value 'param([string]$ExecutablePath)'
    $Legacy = New-TestBuild 'Legacy'
    Assert-Choice $Legacy
    $PilotIni = 'MechPrototype\Saved\Config\Windows\GameUserSettings.ini'
    $LegacyPilot = Join-Path (Split-Path -Parent $Legacy) $PilotIni
    [void][IO.Directory]::CreateDirectory((Split-Path -Parent $LegacyPilot))
    [IO.File]::WriteAllText($LegacyPilot, 'Pilot=Victor')
    $Reference = New-TestBuild 'NewerReference' '2026-05-01T13:00:00Z' 'D3D12-SM6'
    Assert-Choice $Reference
    $Lighting = @('LumenGI', 'LumenReflections')
    $Lit = New-TestBuild 'Lighting' '2026-04-15T14:00:00Z' 'D3D12-SM6' $Lighting
    Assert-Choice $Reference
    $VirtualShadows = $Lighting + 'VirtualShadowMaps'
    $BaseTerrain = New-TestBuild 'WithoutTerrainScans' '2026-04-21T16:00:00Z' 'D3D12-SM6' $VirtualShadows
    Assert-Choice $Reference
    $Full = $VirtualShadows + 'CanyonTerrainScans'
    $Latest = New-TestBuild 'LatestComplete' '2026-05-03T16:00:00Z' 'D3D11-SM5'
    $Older = New-TestBuild 'ReextractedToday' '2026-04-03T09:00:00Z' 'D3D12-SM6' $Full 1
    (Get-Item -LiteralPath (Join-Path (Split-Path -Parent $Older) 'BuildManifest.json')).LastWriteTimeUtc = [datetime]::UtcNow.AddDays(1)
    Assert-Choice $Latest

    $null = New-TestBuild 'Partial' '2026-06-01T14:00:00Z' 'D3D12-SM6' $Full
    [IO.File]::WriteAllText((Join-Path $Fixture 'Artifacts\Switchyard-Partial\Switchyard-Partial.partial.zip'), '')
    $Incomplete = New-TestBuild 'StillCopying' '2026-06-02T14:00:00Z' 'D3D12-SM6' $Full
    Remove-Item -LiteralPath (Join-Path (Split-Path -Parent $Incomplete) 'MechPrototype\Binaries\Win64\MechPrototype.exe')
    $IndexOnly = New-TestBuild 'MissingContainer' '2026-06-02T15:00:00Z' 'D3D12-SM6' $Full
    [IO.File]::WriteAllText((Join-Path (Split-Path -Parent $IndexOnly) 'MechPrototype\Content\Paks\Game.utoc'), '')
    $GlobalOnly = New-TestBuild 'MissingGameContent' '2026-06-02T16:00:00Z' 'D3D12-SM6' $Full
    $Paks = Join-Path (Split-Path -Parent $GlobalOnly) 'MechPrototype\Content\Paks'
    foreach ($File in 'global.utoc','global.ucas','Game.ucas') {
        [IO.File]::WriteAllText((Join-Path $Paks $File), '')
    }
    $Other = New-TestBuild 'Study' '2026-06-03T14:00:00Z' 'D3D12-SM6' $Full
    $Manifest = Join-Path (Split-Path -Parent $Other) 'BuildManifest.json'
    $Info = Get-Content -LiteralPath $Manifest -Raw | ConvertFrom-Json
    $Info | Add-Member -NotePropertyName playtestChannel -NotePropertyValue 'study'
    $Info.playableMap = '/Game/UnrelatedStudy'
    $Info | ConvertTo-Json | Set-Content -LiteralPath $Manifest
    Assert-Choice $Latest

    $Alias = Join-Path $Fixture 'Artifacts/Switchyard-ZShortcut'
    [void](New-Item -ItemType Junction -Path $Alias -Target (Split-Path -Parent (Split-Path -Parent $Latest)))
    try { Assert-Choice $Latest } finally { [IO.Directory]::Delete($Alias) }
    $LatestPilot = Join-Path (Split-Path -Parent $Latest) $PilotIni
    if ((Get-Content -LiteralPath $LatestPilot -Raw) -ne 'Pilot=Victor' -or !(Test-Path -LiteralPath $LegacyPilot)) {
        throw 'Publishing failed to carry forward the original pilot.'
    }
    [IO.File]::WriteAllText($LatestPilot, 'Pilot=Locust')
    $Saved = & $Launcher -Latest -ExecutablePath $Legacy -PassThru
    if ($Saved.Path -ne $Latest -or $Saved.Arguments -or (Get-Content -LiteralPath $LatestPilot -Raw) -ne 'Pilot=Locust') {
        throw 'The old shortcut or profile displaced the active release.'
    }
    if ((Test-Path -LiteralPath $Older) -or !(Test-Path -LiteralPath $Other) -or !(Test-Path -LiteralPath $Incomplete)) {
        throw 'Retirement touched the wrong executables.'
    }
    $Private = Join-Path $Fixture 'Private/MechPrototype.exe'
    [void][IO.Directory]::CreateDirectory((Split-Path -Parent $Private))
    Copy-Item -LiteralPath $Latest -Destination $Private
    if ((& $Launcher -ExecutablePath $Private -ArgumentLine '-RangeSmoke' -PassThru).Path -ne $Private -or
        (& $Launcher -Latest $Private -PassThru).Path -ne $Latest) { throw 'Unexpected private candidate or public shortcut selection.' }
    $Diagnostic = & $Launcher -ArgumentLine '-RangeSmoke' -PassThru
    if ($Diagnostic.Arguments -ne '-RangeSmoke') { throw 'The launcher changed the diagnostic arguments.' }
    $Insertion = & $Launcher -Cockpit -PassThru
    if ($Insertion.Arguments -ne "$Map -SkipHangar") { throw 'The launcher changed the cockpit shortcut arguments.' }
    $Explicit = & $Launcher -ExecutablePath $Legacy -PassThru -Cockpit -Drop 'Skirmish_B_Bravo_4' -ArgumentLine '-vulkan -sm5'
    if ($Explicit.Path -ne $Latest -or $Explicit.Arguments -ne "${Map}?Drop=Skirmish_B_Bravo_4 -SkipHangar -vulkan -sm5") {
        throw 'The retired shortcut did not carry its drop or renderer arguments to the current build.'
    }
    $Unsupported = $false
    try { $null = & $Launcher -ExecutablePath $Latest -RequireCanyonBenchmark -PassThru }
    catch { if ($_.Exception.Message -notmatch 'does not include the Canyon benchmark') { throw }; $Unsupported = $true }
    if (!$Unsupported) { throw 'Launched an explicit package that cannot run the benchmark.' }
    $FakeResult = 'Complete'
    $ExpectOffscreen = $false
    $LatestDir = Split-Path -Parent $Latest
    $LatestManifest = Join-Path $LatestDir 'BuildManifest.json'
    $Info = Get-Content -LiteralPath $LatestManifest -Raw | ConvertFrom-Json
    $Info | Add-Member -NotePropertyName canyonBenchmarkVersion -NotePropertyValue 1
    $Info | ConvertTo-Json | Set-Content -LiteralPath $LatestManifest
    $ExpectedBenchmarkExe = $Latest
    $CheckoutRun = & $Benchmark -ExecutablePath $Older 6>$null
    if (!(Test-Path -LiteralPath (Join-Path $CheckoutRun 'Summary.csv'))) { throw 'Missing checkout benchmark result.' }

    # A downloaded portable package operates without a project checkout.
    $Portable = Join-Path $Fixture 'Standalone'
    [void][IO.Directory]::CreateDirectory($Portable)
    foreach ($Item in 'MechPrototype.exe', 'BuildManifest.json', 'MechPrototype') {
        Copy-Item -LiteralPath (Join-Path $LatestDir $Item) -Destination $Portable -Recurse
    }
    Copy-Item -LiteralPath $Scripts -Destination $Portable -Recurse
    $Benchmark = Join-Path $Portable 'Scripts/Benchmark-Canyon.ps1'
    $ExpectedBenchmarkExe = Join-Path $Portable 'MechPrototype.exe'
    $ExpectOffscreen = $true
    $PortableRun = & $Benchmark -Offscreen 6>$null
    if ($PortableRun -eq $CheckoutRun -or !(Test-Path -LiteralPath (Join-Path $PortableRun 'Summary.csv'))) { throw 'Unexpected portable benchmark result.' }
    $FakeResult = 'Canceled'
    $CanceledRun = & $Benchmark -Offscreen 6>$null
    if ($CanceledRun -or $LASTEXITCODE -ne 2) { throw 'The launcher reported a score for a canceled run.' }
    $FakeResult = 'BootstrapCanceled'
    $CanceledRun = & $Benchmark -Offscreen 6>$null
    if ($CanceledRun -or $LASTEXITCODE -ne 2) { throw 'The launcher lost the cancel status from a successful bootstrap exit.' }
    $FakeResult = 'Incomplete'
    $Rejected = $false
    try { $null = & $Benchmark -Offscreen 6>$null }
    catch { if ($_.Exception.Message -notmatch 'closed before writing a completed benchmark') { throw }; $Rejected = $true }
    if (!$Rejected) { throw 'The benchmark reused an earlier score after an incomplete run.' }
    $FakeResult = 'WrongSize'
    $Rejected = $false
    try { $null = & $Benchmark -Offscreen 6>$null }
    catch { if ($_.Exception.Message -notmatch 'game measured 1x1 after requesting') { throw }; $Rejected = $true }
    if (!$Rejected) { throw 'The benchmark reported a native-resolution score for a smaller measured viewport.' }
    $Physical = [CanyonBenchmarkDisplay]::PhysicalDesktopSize()
    Write-Output "PASS: latest-only publication, retired shortcuts, pilot migration, visible and offscreen benchmarks at $($Physical.Width) x $($Physical.Height), and incomplete runs."
} finally {
    if ([IO.Directory]::Exists($Fixture)) { Remove-Item -LiteralPath $Fixture -Recurse -Force }
}
