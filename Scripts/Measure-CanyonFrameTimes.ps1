<#
.SYNOPSIS
Frame times of a packaged October Canyon build, recorded with Unreal's CSV profiler. A measured run, not part of the visual suite.

.DESCRIPTION
Launch mode (-ExecutablePath) starts the package through Scripts\Launch-Playtest.ps1 -Cockpit in a fresh private profile: VSync off, no frame
limit, no fixed time step, dynamic resolution off, render scale 100 and every quality group at Epic, 2560x1440 by default. The CSV profiler
records from start-up and the game exits when -csvCaptureFrames frames are done, which finishes the file. Row 0 (engine start-up and map load)
and stalls of -LoadHitchMs or more that start in the first -LoadSettleSeconds of play are loading: excluded, but listed. -LeadSeconds more are
discarded and the next -MeasureSeconds are measured. The capture holds (lead + measure) x -ExpectedFps x 1.1 frames, so a real frame rate above
-ExpectedFps shortens the window; the summary warns when it is short.

Default: a person drives the route described in NOTES with game audio on (-NoSound for quiet). The trajectory is manual and never identical between runs.
-Stationary: non-interactive QA sample. Nobody drives, the game renders off-screen and silent (-WithSound for audio). It is labelled stationary
and unqualified and is not a route measurement. Analyze mode (-CsvPath, -LogPath, and -Drop to verify the start) summarises an existing capture;
an unfinished one is accepted with a warning.

Reported: FrameTime p50/p95/p99/max in ms (linear interpolation), samples, frames over -SlowFrameMs (33.3), game/render/RHI thread and GPU times,
GPU-time availability, API, shader platform, feature level, adapter, driver, output and internal resolution, quality preset, whether audio ran,
and the VSync, frame-cap and fixed-step state. Everything comes from the engine's CSV and game log, not from what was requested. The internal
resolution is derived (output x r.ScreenPercentage); the engine does not log the render size. -Rhi and -ShaderModel imply the API and shader
platform they must produce (or set -ExpectRhi and -ExpectShaderPlatform); a mismatch fails the run.

Telemetry over the measured window, from columns the engine writes: local video memory used against its budget (paired per frame), the graphics
and compute pipeline-state-cache miss counters per frame (never summed: they are not unique PSOs or driver compiles), how many slow frames had
misses, new-PSO encounter events, and the engine's hitch-flagged and runtime-creation PSO columns when present. Each says when it is unavailable.

-ReuseProfile runs a series (-Runs) in one private game profile. A new capture is accepted for a run only if its CSV was not in the profile before
the run, so a failed repeat cannot borrow an earlier capture; it is archived to runN\Capture. Private pipeline and shader cache files are listed
before and after each run. Receipts say "first pass, new private game profile" or "repeat, same private game profile". Driver, OS and shader-driver
caches are never touched and no run is called cold or warm.

Quality is hard-wired to Epic for this controlled baseline. No other preset is measured or qualified here. Without -ReuseProfile repeated runs
(-Runs) use a fresh game profile each time. Neither mode is a cold cache: driver, shader and pipeline caches are never cleared, and -CacheNote is
recorded verbatim.

.NOTES
Route (manual, about two minutes): the instructions are generated for the drop in use and printed before the run and saved in the summary.
The default drop is the Testing Grounds TrainingStart (904 m from the stone bridge deck, about 36 degrees to the right of the heading).
-Drop Skirmish_B_Bravo_4 starts 449.6 m from the deck, facing it within 2 degrees. Other drops get no distances. The game's own deployment log
line is recorded, and a requested drop the game did not use fails the run.

.EXAMPLE
.\Scripts\Measure-CanyonFrameTimes.ps1 -ExecutablePath .\Saved\DX12Candidates\...\Windows\MechPrototype.exe -Label rtx-d3d12-sm6 -Rhi D3D12 -ShaderModel SM6 -Drop Skirmish_B_Bravo_4 -ExpectedFps 144

.EXAMPLE
.\Scripts\Measure-CanyonFrameTimes.ps1 -ExecutablePath ...\Windows\MechPrototype.exe -Stationary -Rhi D3D12 -ShaderModel SM6

.EXAMPLE
.\Scripts\Measure-CanyonFrameTimes.ps1 -CsvPath 'Profile(20261121_001416).csv' -LogPath Game.log -LeadSeconds 12 -MeasureSeconds 25
#>
[CmdletBinding(DefaultParameterSetName = 'Launch')]
param(
    [Parameter(Mandatory, ParameterSetName = 'Launch')][string]$ExecutablePath,
    [Parameter(Mandatory, ParameterSetName = 'Analyze')][string]$CsvPath,
    [Parameter(ParameterSetName = 'Analyze')][string]$LogPath,
    # Launch: runs go under <OutputRoot>\<time>-<Label>\runN (default Saved\FrameTimes). Analyze: where the summary is written (default beside the CSV).
    [string]$OutputRoot,
    [ValidatePattern('^[A-Za-z0-9._-]*$')][string]$Label,
    [Parameter(ParameterSetName = 'Launch')][ValidateSet('Default', 'D3D11', 'D3D12', 'Vulkan')][string]$Rhi = 'Default',
    [Parameter(ParameterSetName = 'Launch')][ValidateSet('Default', 'SM5', 'SM6')][string]$ShaderModel = 'Default',
    # -graphicsadapter=N; -1 leaves the choice to the engine.
    [Parameter(ParameterSetName = 'Launch')][ValidateRange(-1, 15)][int]$GraphicsAdapter = -1,
    [ValidateSet('D3D11', 'D3D12', 'Vulkan')][string]$ExpectRhi,
    [ValidatePattern('^[A-Za-z0-9_]+$')][string]$ExpectShaderPlatform,
    [Parameter(ParameterSetName = 'Launch')][ValidateRange(640, 7680)][int]$ResX = 2560,
    [Parameter(ParameterSetName = 'Launch')][ValidateRange(360, 4320)][int]$ResY = 1440,
    [Parameter(ParameterSetName = 'Launch')][switch]$Fullscreen,
    # Render scale in percent, set with r.ScreenPercentage. 100 is native, so the internal resolution equals the output.
    [Parameter(ParameterSetName = 'Launch')][ValidateRange(25, 200)][int]$ScreenPercentage = 100,
    [ValidateRange(0, 600)][double]$LeadSeconds = 15,
    [ValidateRange(5, 1800)][double]$MeasureSeconds = 90,
    # Sizes the capture: frames = (lead + measured seconds) x this x 1.1. Set it at or above the highest frame rate you expect to see.
    [Parameter(ParameterSetName = 'Launch')][ValidateRange(10, 1000)][double]$ExpectedFps = 120,
    # Overrides the computed capture length.
    [Parameter(ParameterSetName = 'Launch')][ValidateRange(600, 1000000)][int]$CaptureFrames,
    [Parameter(ParameterSetName = 'Launch')][ValidateRange(1, 10)][int]$Runs = 1,
    [string]$CacheNote,
    # Launch: passed to Launch-Playtest.ps1 -Drop. Analyze: the drop that was requested for the capture, to verify against the game log.
    [ValidatePattern('^[A-Za-z0-9_]*$')][string]$Drop,
    # Audio: on for a driven run, off for -Stationary. -NoSound silences a driven run and -WithSound lets a stationary one play.
    [Parameter(ParameterSetName = 'Launch')][switch]$NoSound,
    [Parameter(ParameterSetName = 'Launch')][switch]$WithSound,
    # Do not wait for Enter before each run after the first.
    [Parameter(ParameterSetName = 'Launch')][switch]$NoPrompt,
    # Print the launch plan and write it, but start nothing.
    [Parameter(ParameterSetName = 'Launch')][switch]$DryRun,
    # One private game profile for every run of this invocation (a series): the first run is "first pass, new private game profile", the rest are
    # "repeat, same private game profile". Each run still has its own receipts, log and archived CSV. Without it every run gets its own fresh profile.
    [Parameter(ParameterSetName = 'Launch')][switch]$ReuseProfile,
    # Replaces Scripts\Launch-Playtest.ps1. For offline tests only; the default is the approved launcher.
    [Parameter(ParameterSetName = 'Launch')][string]$LauncherPath,
    # Non-interactive verification: nobody drives and the game renders off-screen. Labelled stationary and unqualified, never a route measurement.
    [Parameter(ParameterSetName = 'Launch')][switch]$Stationary,
    # Measure this explicit window of CSV rows (zero-based, inclusive) instead of lead and measure seconds.
    [ValidateRange(-1, 100000000)][int]$FromFrame = -1,
    [ValidateRange(-1, 100000000)][int]$ToFrame = -1,
    [ValidateRange(1, 1000)][double]$SlowFrameMs = 33.3,
    # Loading is row 0 plus every frame of at least this many ms that starts within the first -LoadSettleSeconds of play (streaming and
    # pipeline-compile stalls right after the load). They are excluded from the measurement but listed in the summary. 0 seconds turns this off.
    [ValidateRange(50, 100000)][double]$LoadHitchMs = 250,
    [ValidateRange(0, 600)][double]$LoadSettleSeconds = 15
)

$ErrorActionPreference = 'Stop'
$Invariant = [Globalization.CultureInfo]::InvariantCulture
$Project = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$Route = if ($Stationary) { 'stationary' } elseif ($PSCmdlet.ParameterSetName -eq 'Analyze') { 'unknown' } else { 'manual-bridge-drive' }
$Banner = switch ($Route) {
    'stationary' { 'MEASURED RUN (instrumentation sample) - frame times, not part of the visual suite. STATIONARY: nobody drives, so this is NOT a western-bridge route measurement and is unqualified for any performance conclusion.' }
    'unknown' { 'ANALYSIS of an existing capture - frame times, not part of the visual suite. The route is not known from the file.' }
    default { 'MEASURED RUN - frame times, not part of the visual suite. Manual drive: not an identical automated trajectory.' }
}
$Trajectory = switch ($Route) {
    'stationary' { 'stationary player at ' + $(if ($Drop) { "drop $Drop" } else { 'the default drop' }) + '; no route was driven' }
    'unknown' { 'not determined from the capture alone' }
    default { 'manual drive of the western-bridge route from ' + $(if ($Drop) { "drop $Drop" } else { 'the default drop' }) + '; not an identical automated trajectory' }
}
$Qualification = switch ($Route) {
    'stationary' { 'unqualified: instrumentation check only. Not a completed bridge drive, and not a result for any other adapter than the one reported.' }
    'unknown' { 'not determined' }
    default { 'manual drive: compare runs like with like only (same route, settings and machine)' }
}
# What the engine must report. -Rhi and -ShaderModel imply it unless -ExpectRhi / -ExpectShaderPlatform say otherwise.
$WantRhi = $ExpectRhi
$WantPlatform = $ExpectShaderPlatform
if ($PSCmdlet.ParameterSetName -eq 'Launch' -and $Rhi -ne 'Default') {
    if (!$WantRhi) { $WantRhi = $Rhi }
    if (!$WantPlatform -and $ShaderModel -ne 'Default') {
        $Platforms = @{'D3D11|SM5' = 'PCD3D_SM5'; 'D3D12|SM5' = 'PCD3D_SM5'; 'D3D12|SM6' = 'PCD3D_SM6'; 'Vulkan|SM5' = 'VULKAN_SM5'}
        if (!$Platforms.ContainsKey("$Rhi|$ShaderModel")) { throw "-Rhi $Rhi with -ShaderModel $ShaderModel is not a path this project builds. Name the platform to expect with -ExpectShaderPlatform to try it anyway." }
        $WantPlatform = $Platforms["$Rhi|$ShaderModel"]
    }
}
if ($Stationary) {
    if (!$PSBoundParameters.ContainsKey('LeadSeconds')) { $LeadSeconds = 5 }
    if (!$PSBoundParameters.ContainsKey('MeasureSeconds')) { $MeasureSeconds = 20 }
    if (!$PSBoundParameters.ContainsKey('ExpectedFps')) { $ExpectedFps = 40 }
}
$TelemetryColumns = 'GPUMem/LocalUsedMB', 'GPUMem/LocalBudgetMB', 'GPUMem/SystemUsedMB', 'GPUMem/SystemBudgetMB', 'PSO/PSOMisses', 'PSO/PSOComputeMisses',
    'PSO/PSOMissesOnHitch', 'PSO/PSOPrevFrameMissesOnHitch', 'PSO/PSOComputeMissesOnHitch', 'PSO/PSOComputePrevFrameMissesOnHitch',
    'PSO/GraphicsPSOHitch', 'PSO/GraphicsPSOHitchTime', 'PSO/ComputePSOHitch', 'PSO/ComputePSOHitchTime'
$ThreadColumns = 'FrameTime', 'GameThreadTime', 'RenderThreadTime', 'RHIThreadTime', 'GPUTime', 'GameThreadTime_CriticalPath', 'RenderThreadTime_CriticalPath'
if ($ToFrame -ge 0 -and $FromFrame -lt 0) { throw '-ToFrame needs -FromFrame.' }
if ($NoSound -and $WithSound) { throw '-NoSound and -WithSound contradict each other.' }
$QualityGroups = 'sg.ViewDistanceQuality', 'sg.AntiAliasingQuality', 'sg.ShadowQuality', 'sg.GlobalIlluminationQuality', 'sg.ReflectionQuality',
                 'sg.PostProcessQuality', 'sg.TextureQuality', 'sg.EffectsQuality', 'sg.FoliageQuality', 'sg.ShadingQuality'
$PresetNames = @{'0' = 'Low'; '1' = 'Medium'; '2' = 'High'; '3' = 'Epic'; '4' = 'Cinematic'}

# ---- route -----------------------------------------------------------------------------------------------------------------------------

# Surveyed positions (UE cm, Saved\ClassicCanyon2017\Ground\Survey.json): the stone bridge deck and the starts this script describes.
$BridgeDeck = @{X = 27241.0; Y = -80820.0; Z = 4746.0}
$KnownStarts = @{
    '' = @{Label = 'the default Testing Grounds drop (TrainingStart)'; Site = 'TrainingStart'; X = -62065.56; Y = -66796.72; Z = 464.409; Yaw = -45.00001}
    'Skirmish_B_Bravo_4' = @{Label = 'drop Skirmish_B_Bravo_4'; Site = 'Drop_Skirmish_B_Bravo_4'; X = 28629.3; Y = -125762.201; Z = 3027.643; Yaw = 89.99999}
}

function Get-RouteInstructions([string]$DropName) {
    $Tail = 'Pass under the stone bridge (there is room underneath), then follow the river. Press F3 for the chase view for the last quarter of the window. Keep driving until the game closes itself.'
    $Key = if ($DropName) { $DropName } else { '' }
    if (!$KnownStarts.ContainsKey($Key)) {
        return "Start: drop $DropName (not surveyed by this script, so no distance or heading is stated). Press B for the relief map, press Numpad 5 (cruise, 47.7 km/h) and drive to the stone bridge. $Tail"
    }
    $K = $KnownStarts[$Key]
    $Dx = $BridgeDeck.X - $K.X
    $Dy = $BridgeDeck.Y - $K.Y
    $Metres = [math]::Sqrt($Dx * $Dx + $Dy * $Dy) / 100.
    $Rise = ($BridgeDeck.Z - $K.Z) / 100.
    $Turn = [math]::Atan2($Dy, $Dx) * 180. / [math]::PI - $K.Yaw
    while ($Turn -gt 180.) { $Turn -= 360. }
    while ($Turn -le -180.) { $Turn += 360. }
    $Where = if ([math]::Abs($Turn) -le 3.) { [string]::Format($Invariant, 'straight ahead (within {0:N1} degrees)', [math]::Abs($Turn)) }
             else { [string]::Format($Invariant, 'about {0:N0} degrees to the {1} of your heading', [math]::Abs($Turn), $(if ($Turn -gt 0) { 'right' } else { 'left' })) }
    $Seconds = $Metres / (47.7 / 3.6)
    [string]::Format($Invariant, 'Start: {0} at UE cm {1:0}, {2:0}, yaw {3:0}. The stone bridge deck is {4:0} m away at UE cm 27241, -80820 and {5:0} m higher, {6}. Press B for the relief map, press Numpad 5 (cruise, 47.7 km/h, about {7:0} s to the bridge) and steer with A/D; keep the mouse still. {8}',
        $K.Label, $K.X, $K.Y, $K.Yaw, $Metres, $Rise, $Where, $Seconds, $Tail)
}

# ---- CSV profile reading -------------------------------------------------------------------------------------------------------------

function Split-QuotedCsv([string]$Line) {
    $Fields = New-Object 'System.Collections.Generic.List[string]'
    $Text = New-Object Text.StringBuilder
    $Quoted = $false
    for ($i = 0; $i -lt $Line.Length; ++$i) {
        $c = $Line[$i]
        if ($c -eq '"') {
            if ($Quoted -and $i + 1 -lt $Line.Length -and $Line[$i + 1] -eq '"') { [void]$Text.Append('"'); ++$i } else { $Quoted = !$Quoted }
        } elseif ($c -eq ',' -and !$Quoted) { $Fields.Add($Text.ToString()); [void]$Text.Clear() }
        else { [void]$Text.Append($c) }
    }
    $Fields.Add($Text.ToString())
    , $Fields.ToArray()
}

# The first line is a header ("EVENTS" then one column per stat). New stats can appear during a capture and are appended on the right, so early
# rows are narrower than later ones and a finished file closes with a repeated header that lists every column: that one names the columns.
# Every data row starts with its events (no commas: the engine replaces them); the rest are numbers. A final line of [key],value pairs
# follows in a finished file.
function Read-CsvProfile([string]$Path) {
    $Columns = @{}
    foreach ($Name in ($ThreadColumns + $TelemetryColumns)) { $Columns[$Name] = New-Object 'System.Collections.Generic.List[double]' }
    $Events = New-Object 'System.Collections.Generic.List[object]'
    $Header = $null
    $Metadata = @{}
    $Finished = $false
    $Truncated = 0
    $Unparsed = 0
    $Rows = 0
    # First pass: the last header line names the columns.
    foreach ($Line in [IO.File]::ReadLines($Path)) { if ($Line.StartsWith('EVENTS,')) { $Header = $Line.Split(',') } }
    if (!$Header) { throw "$Path is not a CSV profile: no EVENTS header row." }
    $Index = @{}
    for ($i = 1; $i -lt $Header.Length; ++$i) { if ($Columns.ContainsKey($Header[$i]) -and !$Index.ContainsKey($Header[$i])) { $Index[$Header[$i]] = $i } }
    if (!$Index.ContainsKey('FrameTime')) { throw "$Path has no FrameTime column." }
    $Stream = New-Object IO.FileStream($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    $Reader = New-Object IO.StreamReader($Stream, (New-Object Text.UTF8Encoding($false)), $true)
    try {
        while ($null -ne ($Line = $Reader.ReadLine())) {
            if ($Line.Length -eq 0) { continue }
            if ($Line.StartsWith('[HasHeaderRowAtEnd]')) {
                $Finished = $true
                $Pairs = Split-QuotedCsv $Line
                for ($i = 0; $i + 1 -lt $Pairs.Length; $i += 2) { $Metadata[$Pairs[$i].Trim('[', ']')] = $Pairs[$i + 1] }
                continue
            }
            if ($Line.StartsWith('EVENTS,')) { continue }
            $Fields = $Line.Split(',')
            if ($Fields.Length -le $Index['FrameTime']) { ++$Truncated; continue }
            foreach ($Name in $Index.Keys) {
                $Value = 0.
                if ($Index[$Name] -lt $Fields.Length -and ![double]::TryParse($Fields[$Index[$Name]], [Globalization.NumberStyles]::Float, $Invariant, [ref]$Value)) { ++$Unparsed; $Value = 0. }
                $Columns[$Name].Add($Value)
            }
            if ($Fields[0].Length -gt 0) { $Events.Add([pscustomobject]@{Row = $Rows; Text = $Fields[0]}) }
            ++$Rows
        }
    } finally { $Reader.Dispose() }
    # A game that was killed mid-write leaves an unfinished file whose last line has no newline: that row is incomplete and is dropped.
    if (!$Finished -and $Rows -gt 0) {
        $File = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
        try { [void]$File.Seek(-1, [IO.SeekOrigin]::End); $LastByte = $File.ReadByte() } finally { $File.Dispose() }
        if ($LastByte -ne 10) {
            foreach ($Name in $Index.Keys) { $Columns[$Name].RemoveAt($Columns[$Name].Count - 1) }
            if ($Events.Count -and $Events[$Events.Count - 1].Row -eq $Rows - 1) { $Events.RemoveAt($Events.Count - 1) }
            --$Rows
            ++$Truncated
        }
    }
    [pscustomobject]@{Rows = $Rows; Columns = $Columns; Present = @($Index.Keys); Events = $Events; Metadata = $Metadata; Finished = $Finished
                      TruncatedRows = $Truncated; UnparsedCells = $Unparsed}
}

# What the game itself logged: the CSV profiler's own metadata lines and the console's cvar echoes (last value wins).
function Read-GameLog([string]$Path) {
    $Meta = @{}
    $Cvars = @{}
    $Forced = $null
    $Audio = 'not recorded'
    $Deployment = $null
    $UnknownDrop = $false
    foreach ($Line in [IO.File]::ReadLines($Path)) {
        if ($Line.Contains('Metadata set :')) {
            if ($Line -match 'Metadata set : ([A-Za-z0-9_.]+)="([^"]*)"') { $Meta[$Matches[1]] = $Matches[2] }
        } elseif ($Line.Contains(' = "')) {
            if ($Line -match '(?:^|\])([A-Za-z][A-Za-z0-9_.]*) = "([^"]*)"') { $Cvars[$Matches[1]] = $Matches[2] }
        } elseif ($Line.Contains('Using Forced RHI:')) {
            if ($Line -match 'Using Forced RHI: (\S+)') { $Forced = $Matches[1] }
        } elseif ($Line.Contains('Switchyard deployment |')) {
            if ($Line -match 'Switchyard deployment \| (\S+) \| ([^|]+?) \| yaw ([-\d.]+)') { $Deployment = [pscustomobject]@{Site = $Matches[1]; Location = $Matches[2].Trim(); Yaw = [double]::Parse($Matches[3], $Invariant)} }
        } elseif ($Line.Contains('Unknown drop ')) {
            if ($Line -match 'Unknown drop \S+, using TrainingStart') { $UnknownDrop = $true }
        } elseif ($Line.Contains('Audio Device Manager')) {
            if ($Line.Contains('not initializing due to all audio being disabled')) { $Audio = 'off' } elseif ($Line.Contains('Audio Device Manager Initialized')) { $Audio = 'on' }
        }
    }
    [pscustomobject]@{Metadata = $Meta; Cvars = $Cvars; ForcedRhi = $Forced; Audio = $Audio; Deployment = $Deployment; UnknownDrop = $UnknownDrop}
}

# ---- statistics ----------------------------------------------------------------------------------------------------------------------

function Get-Percentile([double[]]$Sorted, [double]$P) {
    $Rank = $P / 100. * ($Sorted.Length - 1)
    $Low = [int][math]::Floor($Rank)
    $High = [int][math]::Ceiling($Rank)
    $Sorted[$Low] + ($Sorted[$High] - $Sorted[$Low]) * ($Rank - $Low)
}

function Get-Stats($Values, [double]$SlowMs) {
    $Sorted = [double[]]$Values.ToArray()
    if (!$Sorted.Length) { return $null }
    [Array]::Sort($Sorted)
    $Sum = 0.
    $Slow = 0
    foreach ($v in $Sorted) { $Sum += $v; if ($v -gt $SlowMs) { ++$Slow } }
    [ordered]@{samples = $Sorted.Length; p50 = [math]::Round((Get-Percentile $Sorted 50), 3); p95 = [math]::Round((Get-Percentile $Sorted 95), 3)
               p99 = [math]::Round((Get-Percentile $Sorted 99), 3); max = [math]::Round($Sorted[-1], 3); min = [math]::Round($Sorted[0], 3)
               mean = [math]::Round($Sum / $Sorted.Length, 3); framesOverSlowMs = $Slow; percentOverSlowMs = [math]::Round(100. * $Slow / $Sorted.Length, 2)}
}

function Get-Slice($Values, [int]$First, [int]$Last) {
    # The comma keeps PowerShell from unrolling the list into loose numbers.
    if ($Last -lt $First) { return , (New-Object 'System.Collections.Generic.List[double]') }
    , $Values.GetRange($First, $Last - $First + 1)
}

# ---- telemetry over the measured window ----------------------------------------------------------------------------------------------

# Local (and, where the adapter reports one, non-local) video memory: the engine writes the used and budget values once per frame as MiB
# (RHI/Private/RHIStats.cpp UpdateD3DMemoryStatsAndCSV, called from FD3D12DynamicRHI::UpdateMemoryStats). A budget of 0 means no sample.
function Get-MemoryPair($Csv, [string]$UsedName, [string]$BudgetName, [int]$First, [int]$Last) {
    if ($Csv.Present -notcontains $UsedName -or $Csv.Present -notcontains $BudgetName) { return [ordered]@{status = 'unavailable'; detail = "The CSV has no $UsedName and $BudgetName columns."} }
    $Used = $Csv.Columns[$UsedName]
    $Budget = $Csv.Columns[$BudgetName]
    $Pairs = 0; $PeakUsed = -1.; $PeakRow = -1; $MinHeadroom = [double]::MaxValue; $MaxRatio = 0.; $MaxRatioRow = -1; $Over = 0
    for ($i = $First; $i -le $Last; ++$i) {
        if ($Budget[$i] -le 0) { continue }
        ++$Pairs
        if ($Used[$i] -gt $PeakUsed) { $PeakUsed = $Used[$i]; $PeakRow = $i }
        if ($Budget[$i] - $Used[$i] -lt $MinHeadroom) { $MinHeadroom = $Budget[$i] - $Used[$i] }
        if ($Used[$i] / $Budget[$i] -gt $MaxRatio) { $MaxRatio = $Used[$i] / $Budget[$i]; $MaxRatioRow = $i }
        if ($Used[$i] -gt $Budget[$i]) { ++$Over }
    }
    if (!$Pairs) { return [ordered]@{status = 'unavailable'; detail = "$BudgetName is 0 in every measured frame: the engine took no memory sample."} }
    [ordered]@{status = 'available'; pairedFrames = $Pairs; measuredFrames = $Last - $First + 1; peakUsedMiB = [math]::Round($PeakUsed, 1); budgetAtPeakUsedMiB = [math]::Round($Budget[$PeakRow], 1)
               peakUsedRow = $PeakRow; minimumHeadroomMiB = [math]::Round($MinHeadroom, 1); maxUsedOfBudgetPercent = [math]::Round(100. * $MaxRatio, 2); maxUsedOfBudgetRow = $MaxRatioRow
               framesOverBudget = $Over}
}

function Get-ColumnStats($Csv, [string]$Name, [int]$First, [int]$Last) {
    if ($Csv.Present -notcontains $Name) { return $null }
    $Sorted = [double[]](Get-Slice $Csv.Columns[$Name] $First $Last).ToArray()
    [Array]::Sort($Sorted)
    $Positive = 0
    foreach ($v in $Sorted) { if ($v -gt 0) { ++$Positive } }
    [ordered]@{min = $Sorted[0]; median = [math]::Round((Get-Percentile $Sorted 50), 3); max = $Sorted[-1]; framesAboveZero = $Positive; frames = $Sorted.Length}
}

function Count-PsoEvents($Events, [string]$Text, [int]$First, [int]$Last) {
    $Whole = 0; $InWindow = 0
    $Rows = New-Object 'System.Collections.Generic.List[int]'
    foreach ($E in $Events) {
        $N = [regex]::Matches($E.Text, [regex]::Escape($Text)).Count
        if (!$N) { continue }
        $Whole += $N
        if ($E.Row -ge $First -and $E.Row -le $Last) { $InWindow += $N }
        if ($Rows.Count -lt 5 -and !$Rows.Contains($E.Row)) { $Rows.Add($E.Row) }
    }
    [ordered]@{wholeCapture = $Whole; measuredWindow = $InWindow; firstRows = @($Rows)}
}

# PSO/PSOMisses and PSO/PSOComputeMisses are the graphics and compute pipeline-state-cache misses of that frame: PipelineStateCache.cpp
# FlushResources writes the frame's counter and then resets it to 0, so they are per-frame values, not cumulative. They are not unique PSOs and
# not driver compilations, so they are never summed. The ...OnHitch columns repeat the count only for frames the engine flagged as a hitch; -1 means
# none was flagged. PSO/GraphicsPSOHitch* and ComputePSOHitch* are written only when runtime PSO creation exceeds r.PSO.RuntimeCreationHitchThreshold.
function Get-PsoTelemetry($Csv, [int]$First, [int]$Last, [double]$SlowMs) {
    $Frame = $Csv.Columns['FrameTime']
    $Result = [ordered]@{graphicsMissesPerFrame = Get-ColumnStats $Csv 'PSO/PSOMisses' $First $Last; computeMissesPerFrame = Get-ColumnStats $Csv 'PSO/PSOComputeMisses' $First $Last}
    $Result.available = [bool]($Result.graphicsMissesPerFrame -or $Result.computeMissesPerFrame)
    if ($Result.graphicsMissesPerFrame -and $Result.computeMissesPerFrame) {
        $G = $Csv.Columns['PSO/PSOMisses']; $C = $Csv.Columns['PSO/PSOComputeMisses']
        $Slow = 0; $SlowG = 0; $SlowC = 0; $SlowAny = 0; $FastAny = 0
        for ($i = $First; $i -le $Last; ++$i) {
            $Any = ($G[$i] -gt 0) -or ($C[$i] -gt 0)
            if ($Frame[$i] -gt $SlowMs) { ++$Slow; if ($G[$i] -gt 0) { ++$SlowG }; if ($C[$i] -gt 0) { ++$SlowC }; if ($Any) { ++$SlowAny } } elseif ($Any) { ++$FastAny }
        }
        $Result.slowFrames = [ordered]@{slowFrameMs = $SlowMs; frames = $Slow; withGraphicsMisses = $SlowG; withComputeMisses = $SlowC; withAnyMisses = $SlowAny; framesNotSlowWithMisses = $FastAny
                                        note = 'counts of frames only; they show whether misses and slow frames share frames, not what caused either'}
    }
    $Flagged = [ordered]@{}
    foreach ($Pair in @(@('graphicsMissesOnHitch', 'PSO/PSOMissesOnHitch'), @('computeMissesOnHitch', 'PSO/PSOComputeMissesOnHitch'))) {
        if ($Csv.Present -notcontains $Pair[1]) { $Flagged[$Pair[0]] = 'unavailable: column not in the CSV'; continue }
        $Hit = 0; $Values = New-Object 'System.Collections.Generic.List[string]'
        for ($i = $First; $i -le $Last; ++$i) { $V = $Csv.Columns[$Pair[1]][$i]; if ($V -ge 0) { ++$Hit; if ($Values.Count -lt 5) { $Values.Add("row ${i}: $V") } } }
        $Flagged[$Pair[0]] = [ordered]@{framesFlaggedAsHitch = $Hit; firstFlagged = @($Values)}
    }
    $Result.hitchFlaggedByEngine = $Flagged
    $Runtime = [ordered]@{}
    foreach ($Name in 'PSO/GraphicsPSOHitch', 'PSO/GraphicsPSOHitchTime', 'PSO/ComputePSOHitch', 'PSO/ComputePSOHitchTime') {
        $Runtime[$Name] = if ($Csv.Present -contains $Name) { Get-ColumnStats $Csv $Name $First $Last } else { 'unavailable: column not in the CSV (written only when runtime PSO creation exceeds the hitch threshold)' }
    }
    $Result.runtimeCreationHitchColumns = $Runtime
    $Result.newPsoEncounterEvents = [ordered]@{graphics = Count-PsoEvents $Csv.Events 'Encountered new graphics PSO' $First $Last; compute = Count-PsoEvents $Csv.Events 'Encountered new compute PSO' $First $Last
                                               note = 'first encounters by the engine. Not a driver compile time.'}
    $Result.semantics = 'Per-frame UE pipeline-state-cache miss counters (reset every frame in PipelineStateCache.cpp FlushResources). Not cumulative, not unique PSOs, not driver compilations: never summed.'
    $Result
}

# ---- one run's measurement ---------------------------------------------------------------------------------------------------------

function New-Measurement($Csv, $Log, [string]$CsvFile, [string]$LogFile, $Context) {
    $Problems = New-Object 'System.Collections.Generic.List[string]'
    $Warnings = New-Object 'System.Collections.Generic.List[string]'
    foreach ($W in @($Context.extraWarnings)) { if ($W) { $Warnings.Add($W) } }
    $FrameTime = $Csv.Columns['FrameTime']
    $Count = $FrameTime.Count
    if (!$Csv.Finished) { $Warnings.Add('The profile is not finished (no closing metadata line): the game did not complete the capture, so the last rows may be missing. Renderer details come from the game log.') }
    if ($Csv.TruncatedRows) { $Warnings.Add("$($Csv.TruncatedRows) incomplete row(s) were skipped.") }
    if ($Csv.UnparsedCells) { $Warnings.Add("$($Csv.UnparsedCells) cell(s) could not be read as numbers and count as 0.") }

    # Row 0 is engine start-up and the map load. The first game frame is the row that carries the -ExecCmds events.
    $Start = 1
    $StartEvidence = 'default: row 0 holds engine start-up and the map load'
    foreach ($Event in $Csv.Events) {
        if ($Event.Row -gt 0 -and $Event.Text -match '(^|;)Cmd: ') { $Start = $Event.Row; $StartEvidence = "first row with an -ExecCmds event (Cmd: ...) is row $($Event.Row)"; break }
    }
    # Loading: row 0, then every long frame that starts in the first -LoadSettleSeconds of play (everything up to the last of them is loading).
    $LoadEnd = [math]::Min($Start, $Count)
    $LoadHitches = New-Object 'System.Collections.Generic.List[double]'
    $T = 0.
    for ($i = $Start; $i -lt $Count -and $T -lt $LoadSettleSeconds * 1000.; ++$i) {
        if ($FrameTime[$i] -ge $LoadHitchMs) { $LoadEnd = $i + 1; $LoadHitches.Add($FrameTime[$i]) }
        $T += $FrameTime[$i]
    }
    # A stall episode that began in the settle window is loading in full: stall frames that follow directly count too.
    while ($LoadEnd -gt $Start -and $LoadEnd -lt $Count -and $FrameTime[$LoadEnd] -ge $LoadHitchMs) { $LoadHitches.Add($FrameTime[$LoadEnd]); ++$LoadEnd }
    $LoadMs = 0.
    for ($i = 0; $i -lt $LoadEnd; ++$i) { $LoadMs += $FrameTime[$i] }

    $First = -1; $Last = -1; $LeadRows = 0; $LeadMs = 0.; $LeadMax = 0.
    if ($FromFrame -ge 0) {
        $First = $FromFrame
        $Last = if ($ToFrame -ge 0) { [math]::Min($ToFrame, $Count - 1) } else { $Count - 1 }
        if ($First -ge $Count) { $First = -1; $Last = -1 }
    } else {
        $T = 0.
        for ($i = $LoadEnd; $i -lt $Count; ++$i) {
            if ($T -lt $LeadSeconds * 1000.) { ++$LeadRows; $LeadMs += $FrameTime[$i]; if ($FrameTime[$i] -gt $LeadMax) { $LeadMax = $FrameTime[$i] } }
            elseif ($T -lt ($LeadSeconds + $MeasureSeconds) * 1000.) { if ($First -lt 0) { $First = $i }; $Last = $i }
            else { break }
            $T += $FrameTime[$i]
        }
    }
    $Interval = [ordered]@{rowsInCapture = $Count; loadingRows = $LoadEnd; loadingMs = [math]::Round($LoadMs, 1); gameplayStartRow = $Start
                           gameplayStartEvidence = $StartEvidence; loadingStallsAfterStart = $LoadHitches.Count
                           loadingStallsMs = @($LoadHitches | ForEach-Object { [math]::Round($_, 1) } | Select-Object -First 10)
                           loadHitchMs = $LoadHitchMs; loadSettleSeconds = $LoadSettleSeconds; leadSecondsRequested = $LeadSeconds; measureSecondsRequested = $MeasureSeconds
                           leadRows = $LeadRows; leadMs = [math]::Round($LeadMs, 1); leadMaxMs = [math]::Round($LeadMax, 1)
                           firstMeasuredRow = $First; lastMeasuredRow = $Last}
    $Stats = [ordered]@{}
    $Memory = $null
    $Pso = $null
    $Gpu = [ordered]@{status = 'not measured'; detail = 'No frames were measured.'}
    $Measured = 0
    if ($First -ge 0) {
        $Measured = $Last - $First + 1
        $Interval.measuredRows = $Measured
        $Seconds = 0.
        foreach ($v in (Get-Slice $FrameTime $First $Last)) { $Seconds += $v }
        $Seconds /= 1000.
        $Interval.measuredSeconds = [math]::Round($Seconds, 2)
        $Interval.explicitWindow = ($FromFrame -ge 0)
        if ($FromFrame -lt 0 -and $Seconds -lt 0.9 * $MeasureSeconds) {
            $Warnings.Add("The measured window is $([math]::Round($Seconds, 1)) s, shorter than the $MeasureSeconds s asked for: the capture's frames ran out early, so the real frame rate was above -ExpectedFps. Raise -ExpectedFps or set -CaptureFrames.")
        }
        foreach ($Name in $ThreadColumns) {
            if ($Csv.Present -contains $Name) { $Stats[$Name] = Get-Stats (Get-Slice $Csv.Columns[$Name] $First $Last) $SlowFrameMs }
        }
        $Memory = [ordered]@{local = Get-MemoryPair $Csv 'GPUMem/LocalUsedMB' 'GPUMem/LocalBudgetMB' $First $Last
                             nonLocal = Get-MemoryPair $Csv 'GPUMem/SystemUsedMB' 'GPUMem/SystemBudgetMB' $First $Last
                             semantics = 'MiB. The OS-reported usage of the local memory segment by this process and the current OS budget, one sample per frame, from the engine. Not adapter capacity, texture pool size or shader memory. A unified-memory adapter has no dedicated-VRAM figure.'}
        $Pso = Get-PsoTelemetry $Csv $First $Last $SlowFrameMs
        if ($Csv.Present -notcontains 'GPUTime') {
            $Gpu = [ordered]@{status = 'not recorded'; detail = 'This CSV has no GPUTime column.'}
        } else {
            $Positive = 0
            foreach ($v in (Get-Slice $Csv.Columns['GPUTime'] $First $Last)) { if ($v -gt 0) { ++$Positive } }
            if ($Positive -eq 0) {
                $Gpu = [ordered]@{status = 'unavailable'; detail = "GPUTime is 0 in all $Measured measured frames: the RHI reported no GPU frame time on this adapter/driver/API."}
            } else {
                $Gpu = [ordered]@{status = 'available'; detail = "GPUTime (the RHI's GPU frame time) is above 0 in $Positive of $Measured measured frames."; framesWithGpuTime = $Positive}
            }
        }
    } else {
        $Problems.Add("No frames fall in the measured window (the capture has $Count rows; loading ends at row $Start and the lead is $LeadSeconds s).")
    }

    # Renderer, adapter and resolution: the engine's metadata at the end of the CSV, else what the game logged.
    $Meta = @{}
    if ($Log) { foreach ($Key in $Log.Metadata.Keys) { $Meta[$Key] = $Log.Metadata[$Key] } }
    foreach ($Key in $Csv.Metadata.Keys) { $Meta[$Key] = $Csv.Metadata[$Key] }
    $Cvar = @{}
    if ($Log) { $Cvar = $Log.Cvars }
    function Pick($Name) { if ($Meta.ContainsKey($Name)) { $Meta[$Name] } else { $null } }
    $Renderer = [ordered]@{api = Pick 'rhiname'; verbatimRhiName = Pick 'verbatimrhiname'; featureLevel = Pick 'rhifeaturelevel'; shaderPlatform = Pick 'shaderplatform'
                           adapter = Pick 'gpu'; driver = Pick 'gpudriver'; forcedRhiLogLine = if ($Log) { $Log.ForcedRhi } else { $null }}
    if (!$Renderer.api) { $Warnings.Add('The renderer is not recorded: no CSV metadata and no game log (use -LogPath).') }
    # Two engine sources must agree on the API: the CSV/log metadata and the RHI the engine says it was forced to use.
    if ($Renderer.api -and $Renderer.forcedRhiLogLine -and $Renderer.api -ne $Renderer.forcedRhiLogLine) {
        $Problems.Add("The engine metadata reports $($Renderer.api) but the game log says it was forced to $($Renderer.forcedRhiLogLine).")
    }
    if ($WantRhi) {
        if (!$Renderer.api) { $Problems.Add("Cannot verify the expected API ${WantRhi}: the renderer is not recorded.") }
        elseif ($Renderer.api -ne $WantRhi) { $Problems.Add("Expected API $WantRhi, the engine reports $($Renderer.api).") }
    }
    if ($WantPlatform) {
        if (!$Renderer.shaderPlatform) { $Problems.Add("Cannot verify the expected shader platform ${WantPlatform}: it is not recorded.") }
        elseif ($Renderer.shaderPlatform -ne $WantPlatform) { $Problems.Add("Expected shader platform $WantPlatform, the engine reports $($Renderer.shaderPlatform).") }
    }
    # The timing comes only from the CSV rows. Their total must match the length the engine itself recorded for the capture.
    if (Pick 'captureduration') {
        $Total = 0.
        foreach ($v in $FrameTime) { $Total += $v }
        $Recorded = [double](Pick 'captureduration')
        if ($Recorded -gt 0 -and [math]::Abs($Total / 1000. - $Recorded) -gt 0.02 * $Recorded) {
            $Warnings.Add("The CSV rows add up to $([math]::Round($Total / 1000., 2)) s but the engine recorded a capture duration of $([math]::Round($Recorded, 2)) s.")
        }
    }

    $OutX = $null; $OutY = $null
    if ((Pick 'systemresolution.resx') -and (Pick 'systemresolution.resy')) { $OutX = [int](Pick 'systemresolution.resx'); $OutY = [int](Pick 'systemresolution.resy') }
    $Percent = $null
    if ($Cvar.ContainsKey('r.ScreenPercentage')) { $Percent = [double]::Parse($Cvar['r.ScreenPercentage'], $Invariant) }
    $Internal = $null
    if ($OutX -and $Percent -gt 0) { $Internal = '{0}x{1}' -f [int][math]::Round($OutX * $Percent / 100.), [int][math]::Round($OutY * $Percent / 100.) }
    $AaNames = @{'0' = 'none'; '1' = 'FXAA'; '2' = 'TAA'; '3' = 'MSAA'; '4' = 'TSR'}
    $Aa = $null
    if ($Cvar.ContainsKey('r.AntiAliasingMethod')) { $Aa = if ($AaNames.ContainsKey($Cvar['r.AntiAliasingMethod'])) { $AaNames[$Cvar['r.AntiAliasingMethod']] } else { 'method ' + $Cvar['r.AntiAliasingMethod'] } }
    $Resolution = [ordered]@{output = if ($OutX) { "${OutX}x$OutY" } else { $null }; requested = $Context.requestedResolution; internal = $Internal
                             internalSource = if ($Internal) { 'derived: output resolution x r.ScreenPercentage (echoed in the game log); the engine does not log the render size' } else { 'unknown' }
                             screenPercentage = $Percent; antiAliasing = $Aa
                             reconstruction = if ($Aa -eq 'TSR') { 'TSR (temporal super resolution)' } elseif ($Aa) { "no upscaler; $Aa at the internal resolution" } else { $null }}
    if (!$OutX) { $Warnings.Add('The output resolution is not recorded.') }
    elseif ($Context.requestedResolution -and $Resolution.output -ne $Context.requestedResolution) {
        $Problems.Add("The engine reports an output resolution of $($Resolution.output), not the requested $($Context.requestedResolution).")
    }
    if ($Context.launched -and !$Internal) { $Warnings.Add('The internal resolution is not known: r.ScreenPercentage was not found in the game log.') }

    $Groups = [ordered]@{}
    foreach ($Name in $QualityGroups) { if ($Cvar.ContainsKey($Name)) { $Groups[$Name] = $Cvar[$Name] } }
    $ActualPreset = 'not recorded'
    if ($Groups.Count) {
        $Levels = @($Groups.Values | Select-Object -Unique)
        $ActualPreset = if ($Levels.Count -eq 1 -and $PresetNames.ContainsKey($Levels[0])) { $PresetNames[$Levels[0]] } else { 'mixed' }
    }
    $Quality = [ordered]@{selected = $Context.selectedPreset; actual = $ActualPreset; groups = $Groups
                          note = 'Quality is hard-wired to Epic for this controlled baseline. No other preset is measured or qualified.'}
    if ($Context.launched -and $ActualPreset -eq 'not recorded') { $Warnings.Add('The quality groups were not found in the game log.') }
    elseif ($Context.launched -and $ActualPreset -ne 'Epic') { $Problems.Add("The quality groups are $ActualPreset, not the hard-wired Epic.") }
    $AudioRan = if ($Log) { $Log.Audio } else { 'not recorded' }
    $Audio = [ordered]@{requested = $Context.audioRequested; ran = $AudioRan}
    if ($Context.audioRequested -eq 'on' -and $AudioRan -eq 'off') { $Warnings.Add('Audio was requested but the game log says all audio was disabled.') }
    elseif ($Context.audioRequested -eq 'off' -and $AudioRan -eq 'on') { $Warnings.Add('Audio was switched off but the game log says the audio device started.') }

    $Deployment = if ($Log) { $Log.Deployment } else { $null }
    $DropRecord = [ordered]@{requested = $(if ($Context.drop) { $Context.drop } else { $null }); deployedSite = $(if ($Deployment) { $Deployment.Site } else { $null })
                             deployedAt = $(if ($Deployment) { $Deployment.Location } else { $null }); deployedYaw = $(if ($Deployment) { $Deployment.Yaw } else { $null })
                             source = 'the game log line "Switchyard deployment | site | location | yaw"'}
    if ($Context.drop) {
        if ($Log -and $Log.UnknownDrop) { $Problems.Add("The game did not know the requested drop $($Context.drop) and started at TrainingStart instead.") }
        elseif (!$Deployment) { $Problems.Add("Cannot verify the requested drop $($Context.drop): the game log has no deployment line.") }
        elseif ($Deployment.Site -ne "Drop_$($Context.drop)") { $Problems.Add("Requested drop $($Context.drop) but the game deployed at $($Deployment.Site).") }
    }

    $CommandLine = if ($Csv.Metadata.ContainsKey('commandline')) { $Csv.Metadata['commandline'] } else { $Context.commandLine }
    $Pacing = [ordered]@{vsync = if (Pick 'vsyncenabled') { if ((Pick 'vsyncenabled') -eq '0') { 'off' } else { 'on' } } elseif ($Cvar.ContainsKey('r.VSync')) { if ($Cvar['r.VSync'] -eq '0') { 'off' } else { 'on' } } else { 'not recorded' }
                         maxFps = if ($Cvar.ContainsKey('t.MaxFPS')) { $Cvar['t.MaxFPS'] } else { 'not recorded' }
                         dynamicResolutionMode = if ($Cvar.ContainsKey('r.DynamicRes.OperationMode')) { $Cvar['r.DynamicRes.OperationMode'] } else { 'not recorded' }
                         fixedTimeStepOrBenchmarkFlag = if ($CommandLine) { [bool]($CommandLine -match '(?i)-UseFixedTimeStep|-benchmark|-fps=') } else { $null }
                         frameGeneration = $Context.frameGeneration}
    if ($Pacing.vsync -eq 'on') { $Problems.Add('VSync is on.') }
    if ($Pacing.fixedTimeStepOrBenchmarkFlag) { $Problems.Add('The command line has a fixed time step, benchmark or -fps flag.') }
    if ($Pacing.maxFps -notin 'not recorded', '0') { $Problems.Add("t.MaxFPS is $($Pacing.maxFps), not uncapped.") }

    [ordered]@{
        banner = $Banner; kind = 'frame-time-measurement'; visualSuite = $false
        route = $Route; trajectory = $Trajectory; qualification = $Qualification; routeInstructions = $Context.routeInstructions
        label = $Context.label; run = $Context.run; package = $Context.package; machine = [ordered]@{cpu = Pick 'cpu'; os = Pick 'os'; engine = Pick 'engineversion'; config = Pick 'config'}
        cache = [ordered]@{state = 'not controlled: no driver, shader or pipeline cache was cleared or inspected by this script; no run is called cold or warm'; note = $CacheNote; position = $Context.position}
        capture = [ordered]@{csv = $CsvFile; log = $LogFile; finished = $Csv.Finished; captureDurationSeconds = if (Pick 'captureduration') { [double](Pick 'captureduration') } else { $null }
                             requestedFrames = $Context.captureFrames; commandLine = $CommandLine}
        interval = $Interval; milliseconds = $Stats; gpuTiming = $Gpu; videoMemory = $Memory; psoTelemetry = $Pso; renderer = $Renderer; resolution = $Resolution; quality = $Quality; audio = $Audio; drop = $DropRecord; pacing = $Pacing
        slowFrameThresholdMs = $SlowFrameMs; percentileMethod = 'linear interpolation between closest ranks'
        warnings = @($Warnings); problems = @($Problems)
    }
}

function Nz($Value) { if ($null -eq $Value -or "$Value" -eq '') { 'n/a' } else { $Value } }

function Format-Summary($M) {
    $L = New-Object 'System.Collections.Generic.List[string]'
    $L.Add($M.banner)
    $L.Add("label $(Nz $M.label)   run $(Nz $M.cache.position)   build $(Nz $M.package.buildId)   package $(Nz $M.package.exe)")
    $L.Add("route $($M.route): $($M.trajectory)")
    $D = $M.drop
    $L.Add("start: $(if ($D.requested) { 'requested drop ' + $D.requested } else { 'no drop requested (default start)' }); the game deployed at $(Nz $D.deployedSite) $(Nz $D.deployedAt) yaw $(Nz $D.deployedYaw)")
    if ($M.routeInstructions) { $L.Add("route instructions used: $($M.routeInstructions)") }
    $L.Add("qualification: $($M.qualification)")
    $L.Add("machine $($M.machine.cpu) | $($M.machine.os)")
    $R = $M.renderer
    $L.Add("renderer $($R.api) (feature level $($R.featureLevel), shader platform $($R.shaderPlatform))   adapter $($R.adapter)   driver $($R.driver)")
    $S = $M.resolution
    $L.Add("output $(Nz $S.output) (requested $(Nz $S.requested))   internal $(Nz $S.internal) (r.ScreenPercentage $(Nz $S.screenPercentage))   $(Nz $S.reconstruction)")
    $L.Add("internal resolution source: $(Nz $S.internalSource)")
    $L.Add("quality preset: $(Nz $M.quality.actual) (selected: $(Nz $M.quality.selected))   audio: requested $(Nz $M.audio.requested), ran $(Nz $M.audio.ran)")
    $P = $M.pacing
    $L.Add("VSync $($P.vsync)   t.MaxFPS $($P.maxFps)   dynamic resolution mode $($P.dynamicResolutionMode)   fixed step/benchmark flag $($P.fixedTimeStepOrBenchmarkFlag)   frame generation: $($P.frameGeneration)")
    $I = $M.interval
    $L.Add("loading excluded: $($I.loadingRows) row(s), $($I.loadingMs) ms ($($I.gameplayStartEvidence))")
    if ($I.loadingStallsAfterStart) { $L.Add("  of which $($I.loadingStallsAfterStart) stall(s) of $($I.loadHitchMs) ms or more in the first $($I.loadSettleSeconds) s of play: $($I.loadingStallsMs -join ', ') ms") }
    $L.Add("lead-in discarded: $($I.leadRows) frames, $($I.leadMs) ms (slowest $($I.leadMaxMs) ms)")
    if ($I.firstMeasuredRow -ge 0) {
        $L.Add("measured: $($I.measuredRows) frames over $($I.measuredSeconds) s (rows $($I.firstMeasuredRow)-$($I.lastMeasuredRow))")
        $F = $M.milliseconds['FrameTime']
        $L.Add(("FrameTime ms   p50 {0}   p95 {1}   p99 {2}   max {3}   over {4} ms: {5} of {6} ({7}%)" -f $F.p50, $F.p95, $F.p99, $F.max, $M.slowFrameThresholdMs, $F.framesOverSlowMs, $F.samples, $F.percentOverSlowMs))
        foreach ($Name in $M.milliseconds.Keys) {
            if ($Name -eq 'FrameTime') { continue }
            $T = $M.milliseconds[$Name]
            $L.Add(("{0,-29} p50 {1}   p95 {2}   p99 {3}   max {4}" -f ($Name + ' ms'), $T.p50, $T.p95, $T.p99, $T.max))
        }
    }
    $L.Add("GPU timing: $($M.gpuTiming.status). $($M.gpuTiming.detail)")
    if ($M.videoMemory) {
        $V = $M.videoMemory.local
        if ($V.status -eq 'available') {
            $L.Add("video memory (local segment, MiB): peak used $($V.peakUsedMiB) of a $($V.budgetAtPeakUsedMiB) budget (row $($V.peakUsedRow)); least headroom $($V.minimumHeadroomMiB); highest $($V.maxUsedOfBudgetPercent)% of budget; over budget in $($V.framesOverBudget) frames; $($V.pairedFrames) of $($V.measuredFrames) frames sampled")
        } else { $L.Add("video memory (local segment): $($V.status). $($V.detail)") }
        $N = $M.videoMemory.nonLocal
        if ($N.status -eq 'available') { $L.Add("video memory (non-local, MiB): peak used $($N.peakUsedMiB) of a $($N.budgetAtPeakUsedMiB) budget; highest $($N.maxUsedOfBudgetPercent)% of budget") }
    }
    if ($M.psoTelemetry) {
        $T = $M.psoTelemetry
        if (!$T.available) { $L.Add('PSO telemetry: unavailable. The CSV has no PSO miss columns.') }
        else {
            $G = $T.graphicsMissesPerFrame; $C = $T.computeMissesPerFrame
            $L.Add("PSO cache misses per frame (UE pipeline-state cache, not unique PSOs, never summed): graphics min/median/max $(if ($G) { "$($G.min)/$($G.median)/$($G.max) in $($G.framesAboveZero) of $($G.frames) frames" } else { 'unavailable' }); compute $(if ($C) { "$($C.min)/$($C.median)/$($C.max) in $($C.framesAboveZero) of $($C.frames) frames" } else { 'unavailable' })")
            if ($T.slowFrames) { $L.Add("  of $($T.slowFrames.frames) frames over $($T.slowFrames.slowFrameMs) ms: $($T.slowFrames.withGraphicsMisses) had graphics misses, $($T.slowFrames.withComputeMisses) compute misses; $($T.slowFrames.framesNotSlowWithMisses) other frames had misses (frame counts only, no cause implied)") }
            $E = $T.newPsoEncounterEvents
            $L.Add("  new-PSO first-encounter events: graphics $($E.graphics.measuredWindow) in the window ($($E.graphics.wholeCapture) in the whole capture), compute $($E.compute.measuredWindow) ($($E.compute.wholeCapture))")
            $H = $T.hitchFlaggedByEngine
            $L.Add("  frames the engine flagged as hitches: graphics $(if ($H.graphicsMissesOnHitch -is [string]) { 'n/a' } else { $H.graphicsMissesOnHitch.framesFlaggedAsHitch }), compute $(if ($H.computeMissesOnHitch -is [string]) { 'n/a' } else { $H.computeMissesOnHitch.framesFlaggedAsHitch })")
            $R = @($T.runtimeCreationHitchColumns.Keys | Where-Object { $T.runtimeCreationHitchColumns[$_] -isnot [string] })
            $L.Add("  runtime PSO creation hitch columns: $(if ($R.Count) { $R -join ', ' } else { 'unavailable (not in the CSV)' })")
        }
    }
    if ($M.cache.profile) {
        $Pf = $M.cache.profile
        $L.Add("private profile: $($Pf.use); $($Pf.capturesInProfileBefore.Count) capture(s) in it before this run, $($Pf.capturesInProfileAfter.Count) after; $($Pf.privateCacheFilesNote)")
    }
    $L.Add("cache: $($M.cache.state)$(if ($M.cache.note) { '. Note: ' + $M.cache.note })")
    foreach ($W in $M.warnings) { $L.Add("WARNING $W") }
    foreach ($Q in $M.problems) { $L.Add("PROBLEM $Q") }
    $L.Add($(if ($M.problems.Count) { 'RESULT: problems found, do not use this run as a measurement.' } else { 'RESULT: measurement recorded.' }))
    $L
}

function Save-Measurement($M, [string]$Directory, [string]$Name) {
    [void][IO.Directory]::CreateDirectory($Directory)
    $M | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $Directory "$Name.json") -Encoding UTF8
    Format-Summary $M | Set-Content -LiteralPath (Join-Path $Directory "$Name.txt") -Encoding UTF8
}

function Get-PackageInfo([string]$Exe) {
    $Dir = Split-Path -Parent $Exe
    $BuildId = $null
    $Manifest = Join-Path $Dir 'BuildManifest.json'
    if (Test-Path -LiteralPath $Manifest) { try { $BuildId = (Get-Content -Raw -LiteralPath $Manifest | ConvertFrom-Json).buildId } catch { } }
    $Info = Join-Path $Dir 'MechPrototype\BuildInfo.txt'
    if (!$BuildId -and (Test-Path -LiteralPath $Info)) { $BuildId = (Get-Content -LiteralPath $Info -TotalCount 1) }
    # No upscaler or frame-generation component should ship in this package. The check is by file name only.
    $Components = @(Get-ChildItem -LiteralPath $Dir -Recurse -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match '(?i)dlss|nvngx|streamline|sl\.interposer|fsr|xess|framegen|ffx_' } | Select-Object -First 5 -ExpandProperty Name)
    $FrameGen = if ($Components.Count) { 'component files are in the package (' + ($Components -join ', ') + '); this script does not switch frame generation on, but it was not verified off' }
                else { 'not present: no DLSS, Streamline, FSR, XeSS or frame-generation file is in the package (checked by file name)' }
    [ordered]@{exe = $Exe; buildId = $BuildId; frameGeneration = $FrameGen}
}

# ---- analyze mode ------------------------------------------------------------------------------------------------------------------

if ($PSCmdlet.ParameterSetName -eq 'Analyze') {
    $CsvFile = (Resolve-Path -LiteralPath $CsvPath).Path
    $Csv = Read-CsvProfile $CsvFile
    $LogFile = $null
    $Log = $null
    if ($LogPath) { $LogFile = (Resolve-Path -LiteralPath $LogPath).Path; $Log = Read-GameLog $LogFile }
    $Context = @{label = $(if ($Label) { $Label } else { [IO.Path]::GetFileNameWithoutExtension($CsvFile) }); run = $null; position = 'analysis of an existing capture'
                 package = [ordered]@{exe = $null; buildId = $null}; requestedResolution = $null; launched = $false; captureFrames = $null; commandLine = $null
                 frameGeneration = 'not determined from a CSV alone'; audioRequested = 'n/a'; selectedPreset = 'n/a (analysis of an existing capture)'
                 drop = $Drop; routeInstructions = $null}
    $M = New-Measurement $Csv $Log $CsvFile $LogFile $Context
    $Directory = if ($OutputRoot) { $OutputRoot } else { Split-Path -Parent $CsvFile }
    Save-Measurement $M $Directory ('FrameTimes-' + [IO.Path]::GetFileNameWithoutExtension($CsvFile).Replace('(', '').Replace(')', ''))
    Format-Summary $M | ForEach-Object { Write-Host $_ }
    exit $(if ($M.problems.Count) { 1 } else { 0 })
}

# ---- launch mode -------------------------------------------------------------------------------------------------------------------

$Exe = (Resolve-Path -LiteralPath $ExecutablePath).Path
if ([IO.Path]::GetFileName($Exe) -ine 'MechPrototype.exe') { throw 'Choose a packaged MechPrototype.exe.' }
$Launcher = if ($LauncherPath) { (Resolve-Path -LiteralPath $LauncherPath).Path } else { Join-Path $PSScriptRoot 'Launch-Playtest.ps1' }
if (!(Test-Path -LiteralPath $Launcher)) { throw "Cannot find $Launcher" }
$Package = Get-PackageInfo $Exe
if (!$Label) { $Label = Split-Path -Leaf (Split-Path -Parent (Split-Path -Parent $Exe)) -ErrorAction SilentlyContinue }
$Label = ($Label -replace '[^A-Za-z0-9._-]', '-')
$Frames = if ($CaptureFrames) { $CaptureFrames } else { [int][math]::Ceiling([math]::Round(($LeadSeconds + $MeasureSeconds) * $ExpectedFps * 1.1, 6)) + 60 }
$SessionRoot = if ($OutputRoot) { $OutputRoot } else { Join-Path $Project 'Saved\FrameTimes' }
$Session = Join-Path $SessionRoot ((Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + $Label)

$Settings = @"
[/Script/Engine.GameUserSettings]
Version=5
FullscreenMode=$(if ($Fullscreen) { 0 } else { 2 })
LastConfirmedFullscreenMode=$(if ($Fullscreen) { 0 } else { 2 })
PreferredFullscreenMode=$(if ($Fullscreen) { 0 } else { 1 })
ResolutionSizeX=$ResX
ResolutionSizeY=$ResY
LastUserConfirmedResolutionSizeX=$ResX
LastUserConfirmedResolutionSizeY=$ResY
bUseVSync=False
bUseDynamicResolution=False
FrameRateLimit=0.000000

[ScalabilityGroups]
sg.ResolutionQuality=100
sg.ViewDistanceQuality=3
sg.AntiAliasingQuality=3
sg.ShadowQuality=3
sg.GlobalIlluminationQuality=3
sg.ReflectionQuality=3
sg.PostProcessQuality=3
sg.TextureQuality=3
sg.EffectsQuality=3
sg.FoliageQuality=3
sg.ShadingQuality=3
sg.LandscapeQuality=3
"@

function Get-ArgumentLine([string]$Profile, [string]$GameLog, [int]$RunNumber) {
    $Flags = @()
    if ($Rhi -ne 'Default') { $Flags += '-' + $Rhi.ToLowerInvariant() }
    if ($ShaderModel -ne 'Default') { $Flags += '-' + $ShaderModel.ToLowerInvariant() }
    if ($GraphicsAdapter -ge 0) { $Flags += "-graphicsadapter=$GraphicsAdapter" }
    $Flags += $(if ($Fullscreen) { '-fullscreen' } else { '-windowed' })
    $Flags += "-ResX=$ResX", "-ResY=$ResY", '-ForceRes', '-novsync', '-NoScreenMessages'
    if ($Stationary) { $Flags += '-unattended', '-RenderOffScreen' }
    if (!$AudioOn) { $Flags += '-nosound' }
    $Flags += "-userdir=`"$Profile`"", "-abslog=`"$GameLog`"", "-csvCaptureFrames=$Frames", '-ExitAfterCsvProfiling', '-csvCompression=0'
    $Flags += "-csvMetadata=`"kind=frame-time-measurement,drive=$Route,label=$Label,run=$RunNumber,lead=$LeadSeconds,measure=$MeasureSeconds`""
    # Set the cap and render scale, then echo the values (and the anti-aliasing method) into the log so the summary can report them.
    $Commands = "t.MaxFPS 0,r.VSync 0,r.DynamicRes.OperationMode 0,r.ScreenPercentage $ScreenPercentage,t.MaxFPS,r.VSync,r.DynamicRes.OperationMode,r.ScreenPercentage,r.AntiAliasingMethod,$($QualityGroups -join ',')"
    $Flags += "-ExecCmds=`"$Commands`""
    $Flags -join ' '
}

$AudioOn = if ($Stationary) { [bool]$WithSound } else { !$NoSound }
$RouteText = if ($Stationary) { 'none: stationary sample, nobody drives' } else { Get-RouteInstructions $Drop }
$SelectedPreset = 'Epic (hard-wired for this controlled baseline)'
$Results = @()
$SharedProfile = Join-Path $Session 'Profile'
$SeededSettings = $null

# Name, size and last-write time of the files in a folder, so a run can be told apart from what was there before it.
function Get-SettingsHash([string]$Path) {
    $Hasher = [Security.Cryptography.SHA256]::Create()
    try { [BitConverter]::ToString($Hasher.ComputeHash([IO.File]::ReadAllBytes($Path))).Replace('-', '') }
    finally { $Hasher.Dispose() }
}

function Get-Inventory([string]$Folder, [string[]]$Filters, [switch]$Recurse) {
    $Items = @()
    if (Test-Path -LiteralPath $Folder) {
        foreach ($Filter in $Filters) {
            $Items += @(Get-ChildItem -LiteralPath $Folder -Filter $Filter -File -Recurse:$Recurse -ErrorAction SilentlyContinue | ForEach-Object {
                [pscustomobject]@{path = $_.FullName.Substring($Folder.Length).TrimStart('\'); bytes = $_.Length; lastWriteUtc = $_.LastWriteTimeUtc.ToString('o')
                                  key = ('{0}|{1}|{2}' -f $_.FullName, $_.Length, $_.LastWriteTimeUtc.Ticks)}
            })
        }
    }
    , @($Items | Sort-Object path)
}

function Write-Failure([string]$Run, [string[]]$FailureProblems, $Detail) {
    $Record = [ordered]@{banner = $Banner; kind = 'frame-time-measurement'; status = 'failed: no measurement was made for this run'; problems = $FailureProblems}
    foreach ($Key in $Detail.Keys) { $Record[$Key] = $Detail[$Key] }
    [void][IO.Directory]::CreateDirectory($Run)
    $Record | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $Run 'Failure.json') -Encoding UTF8
    foreach ($Q in $FailureProblems) { Write-Host "PROBLEM $Q" }
}

for ($Number = 1; $Number -le $Runs; ++$Number) {
    $Run = Join-Path $Session "run$Number"
    $Profile = if ($ReuseProfile) { $SharedProfile } else { Join-Path $Run 'Profile' }
    $GameLog = Join-Path $Run 'Game.log'
    $ProfileUse = if (!$ReuseProfile) { 'fresh private game profile for this run' } elseif ($Number -eq 1) { 'first pass, new private game profile' } else { 'repeat, same private game profile' }
    $ArgLine = Get-ArgumentLine $Profile $GameLog $Number
    $ExpectedSeconds = [math]::Round($Frames / $ExpectedFps, 0)
    $Plan = [ordered]@{banner = $Banner; route = $Route; routeInstructions = $RouteText; audio = $(if ($AudioOn) { 'on' } else { 'off' }); qualityPreset = $SelectedPreset; expectRhi = $WantRhi; expectShaderPlatform = $WantPlatform; run = $Number; of = $Runs; package = $Package; launcher = 'Scripts\Launch-Playtest.ps1 -Cockpit'; drop = $Drop
                       profile = $Profile; profileShared = [bool]$ReuseProfile; profileUse = $ProfileUse
                       argumentLine = $ArgLine; captureFrames = $Frames; expectedCaptureSecondsAtExpectedFps = $ExpectedSeconds
                       requestedResolution = "${ResX}x$ResY"; cacheNote = $CacheNote}
    if ($DryRun) {
        [void][IO.Directory]::CreateDirectory($Run)
        $Plan | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $Run 'Plan.json') -Encoding UTF8
        Write-Host "DRY RUN run $Number of ${Runs} ($ProfileUse): $Exe -Cockpit$(if ($Drop) { " -Drop $Drop" }) $ArgLine"
        Write-Host "  capture $Frames frames, about $ExpectedSeconds s at $ExpectedFps fps; plan written to $Run\Plan.json"
        continue
    }
    if ($Number -gt 1 -and !$NoPrompt -and !$Stationary) { [void](Read-Host "Run $Number of $Runs is next. Press Enter when you are ready to drive") }
    [void][IO.Directory]::CreateDirectory((Join-Path $Profile 'Saved\Config\Windows'))
    [void][IO.Directory]::CreateDirectory($Run)
    $SettingsFile = Join-Path $Profile 'Saved\Config\Windows\GameUserSettings.ini'
    $ProfileWarnings = @()
    if (!$ReuseProfile -or $Number -eq 1) {
        # Seeded once. A repeat in a shared profile keeps whatever the previous pass left, and says so if that differs from the seed.
        Set-Content -LiteralPath $SettingsFile -Value $Settings -Encoding ASCII
        $SeededSettings = Get-SettingsHash $SettingsFile
    } elseif (!(Test-Path -LiteralPath $SettingsFile)) {
        $ProfileWarnings += 'GameUserSettings.ini is missing from the shared private profile on this repeat.'
    } elseif ((Get-SettingsHash $SettingsFile) -ne $SeededSettings) {
        $ProfileWarnings += 'GameUserSettings.ini in the shared private profile differs from the seeded file (the previous pass changed it). Resolution, quality, VSync and frame cap are passed and checked again on this pass.'
    }
    $CsvFolder = Join-Path $Profile 'Saved\Profiling\CSV'
    $CacheFilters = @('*.upipelinecache', '*.ushaderprecache')
    $BeforeCsv = Get-Inventory $CsvFolder @('*.csv')
    $BeforeCache = Get-Inventory (Join-Path $Profile 'Saved') $CacheFilters -Recurse
    Write-Host ''
    Write-Host $Banner
    Write-Host "Run $Number of $Runs ($ProfileUse). Capture starts with the first frame and lasts $Frames frames (about $ExpectedSeconds s at $ExpectedFps fps), then the game closes itself."
    if ($Stationary) { Write-Host 'Stationary sample: nothing to press. The game renders off-screen and exits by itself.' }
    else { Write-Host "Drive from the first second. $RouteText" }
    $LaunchArguments = @{ExecutablePath = $Exe; Cockpit = $true; ArgumentLine = $ArgLine; PassThru = $true}
    if ($Drop) { $LaunchArguments.Drop = $Drop }
    if ($Stationary) { $LaunchArguments.Hidden = $true }
    $Boot = @(& $Launcher @LaunchArguments) | Where-Object { $_ -is [System.Diagnostics.Process] } | Select-Object -Last 1
    if (!$Boot) { throw 'Launch-Playtest.ps1 did not return the game process.' }
    [void]$Boot.Handle
    # The packaged root executable starts the game binary as a child, which does the rendering.
    $Game = $null
    for ($i = 0; $i -lt 120 -and !$Game; ++$i) {
        Start-Sleep -Milliseconds 500
        $Child = Get-CimInstance Win32_Process -Filter "ParentProcessId = $($Boot.Id) and Name = 'MechPrototype.exe'" | Select-Object -First 1
        if ($Child) { $Game = Get-Process -Id $Child.ProcessId -ErrorAction SilentlyContinue } elseif ($Boot.HasExited) { break }
    }
    if (!$Game) { $Game = $Boot }
    $Ours = @(@($Boot.Id, $Game.Id) | Select-Object -Unique)
    # Start-up and the map load, beyond three times the expected capture, before a launch is treated as hung. Only this run's own processes are closed.
    $Limit = [int](180 + 3 * $ExpectedSeconds)
    $Closed = 'capture complete, the game exited by itself'
    if (!$Game.WaitForExit($Limit * 1000)) { $Closed = "stopped by the watchdog after $Limit s"; Stop-Process -Id $Ours -Force -ErrorAction SilentlyContinue }
    [void]$Boot.WaitForExit(30000)

    # Only a CSV that was not in the profile before this run can belong to it: a failed repeat must never be given an older capture.
    $AfterCsv = Get-Inventory $CsvFolder @('*.csv')
    $AfterCache = Get-Inventory (Join-Path $Profile 'Saved') $CacheFilters -Recurse
    $Known = @{}
    foreach ($Item in $BeforeCsv) { $Known[$Item.key] = $true }
    $NewCsv = @($AfterCsv | Where-Object { !$Known.ContainsKey($_.key) })
    $ProfileRecord = [ordered]@{use = $ProfileUse; directory = $Profile; shared = [bool]$ReuseProfile; pass = $Number
                                settingsFile = [ordered]@{path = $SettingsFile; seededSha256 = $SeededSettings; note = 'written once at the first pass of a shared profile'}
                                capturesInProfileBefore = @($BeforeCsv | ForEach-Object { [ordered]@{path = $_.path; bytes = $_.bytes; lastWriteUtc = $_.lastWriteUtc} })
                                capturesInProfileAfter = @($AfterCsv | ForEach-Object { [ordered]@{path = $_.path; bytes = $_.bytes; lastWriteUtc = $_.lastWriteUtc} })
                                privateCacheFilesBefore = @($BeforeCache | ForEach-Object { [ordered]@{path = $_.path; bytes = $_.bytes; lastWriteUtc = $_.lastWriteUtc} })
                                privateCacheFilesAfter = @($AfterCache | ForEach-Object { [ordered]@{path = $_.path; bytes = $_.bytes; lastWriteUtc = $_.lastWriteUtc} })
                                privateCacheFilesNote = $(if (!$AfterCache.Count) { 'none: the private profile holds no *.upipelinecache or *.ushaderprecache file after this run' }
                                                         else { "$($AfterCache.Count) file(s) after this run, $($BeforeCache.Count) before. Listed, not interpreted: a file's presence is not evidence that the engine loaded it." })}
    if (!$NewCsv.Count) {
        $Why = if ($AfterCsv.Count) { "$($AfterCsv.Count) older capture(s) are in the profile but none is new, so none was used" } else { "no CSV profile was written under $CsvFolder" }
        Write-Failure $Run @("Run ${Number}: $Closed, and this launch produced no new capture ($Why).") ([ordered]@{run = $Number; closed = $Closed; profile = $ProfileRecord})
        $Results += [pscustomobject]@{Run = $Number; Problems = 1; Summary = $null; Failure = (Join-Path $Run 'Failure.json')}
        continue
    }
    $Chosen = $NewCsv | Sort-Object lastWriteUtc -Descending | Select-Object -First 1
    if ($NewCsv.Count -gt 1) { $ProfileWarnings += "$($NewCsv.Count) new captures appeared in this run; the newest ($($Chosen.path)) was used." }
    $SourceCsv = Join-Path $CsvFolder $Chosen.path
    $Csv = Read-CsvProfile $SourceCsv
    $AnalysisCsv = $SourceCsv
    if ($ReuseProfile) {
        if (!$Csv.Finished) {
            Write-Failure $Run @("Run ${Number}: the new capture $($Chosen.path) did not complete (no closing metadata), so it was not archived or measured.") ([ordered]@{run = $Number; closed = $Closed; profile = $ProfileRecord})
            $Results += [pscustomobject]@{Run = $Number; Problems = 1; Summary = $null; Failure = (Join-Path $Run 'Failure.json')}
            continue
        }
        $Archive = Join-Path $Run 'Capture'
        [void][IO.Directory]::CreateDirectory($Archive)
        $AnalysisCsv = Join-Path $Archive (Split-Path -Leaf $SourceCsv)
        Copy-Item -LiteralPath $SourceCsv -Destination $AnalysisCsv -Force
        if ((Get-Item -LiteralPath $AnalysisCsv).Length -ne $Chosen.bytes) { throw "The archived copy of $SourceCsv is not the same size as the capture." }
    }
    $Log = if (Test-Path -LiteralPath $GameLog) { Read-GameLog $GameLog } else { $null }
    $Context = @{label = $Label; run = $Number; package = $Package
                 position = $(if ($ReuseProfile) { "${Number} of ${Runs}: ${ProfileUse}. Driver, OS and shader-driver caches uncontrolled; not labelled cold or warm" } else { "$Number of $Runs (launch $Number in this invocation, fresh game profile)" })
                 requestedResolution = "${ResX}x$ResY"; launched = $true; captureFrames = $Frames; commandLine = $ArgLine; frameGeneration = $Package.frameGeneration
                 audioRequested = $(if ($AudioOn) { 'on' } else { 'off' }); selectedPreset = $SelectedPreset
                 drop = $Drop; routeInstructions = $RouteText; extraWarnings = $ProfileWarnings}
    $M = New-Measurement $Csv $Log $AnalysisCsv $GameLog $Context
    $M.capture.closed = $Closed
    $M.capture.sourceCsv = $SourceCsv
    $M.capture.archivedToRunFolder = [bool]$ReuseProfile
    $M.cache.profile = $ProfileRecord
    Save-Measurement $M $Run 'FrameTimes'
    Format-Summary $M | ForEach-Object { Write-Host $_ }
    Write-Host "Summary: $Run\FrameTimes.txt and .json"
    $Results += [pscustomobject]@{Run = $Number; Problems = $M.problems.Count; Summary = (Join-Path $Run 'FrameTimes.json'); Failure = $null}
}

if (!$DryRun) {
    [ordered]@{banner = $Banner; label = $Label; package = $Package; cacheNote = $CacheNote; reuseProfile = [bool]$ReuseProfile; sharedProfile = $(if ($ReuseProfile) { $SharedProfile } else { $null })
               runs = @($Results)} | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $Session 'Session.json') -Encoding UTF8
    Write-Host "Session: $Session"
    exit $(if (@($Results | Where-Object { $_.Problems }).Count) { 1 } else { 0 })
}
