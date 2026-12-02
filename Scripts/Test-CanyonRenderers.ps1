<#
Packaged renderer matrix for October Canyon: one package on D3D11/SM5, D3D12/SM5, D3D12/SM6 and Vulkan/SM5.

Each lane forces its API and shader model and runs the package through Launch-Playtest.ps1, off-screen, with a fresh
profile and log per run:
  Graphics  -RangeGraphics films the cockpit, close and medium poses at every preset and logs the live RHI, feature
            level and shader platform.
  Cockpit   -RangeCockpitView -RequireTimberWolfCockpit checks the seated Timber Wolf cabin from the pilot's seat.
  Beams     -RangeBeamSides fires each arm's lasers in the pilot view, and Test-LaserPairs.ps1 checks the frames.
A lane passes only when every check ran on exactly the requested API, feature level and shader platform, reached the
Canyon cockpit and produced valid frames. A renderer the engine refused or adjusted is UNSUPPORTED, anything else is a
FAIL, and neither counts as a pass. A lane whose renderer will not start skips its remaining checks. A lane whose
checks so far all pass but are not all three is PARTIAL.

Results go to <OutputDirectory>\<Lane>\<Check>\ (Run.log, Run.json, frames and profile) and <Lane>\Result.json. A
rerun moves the earlier check aside as <Check>.replaced-<time>. Summary.txt and Summary.json re-judge every lane in the
folder against this executable, build and resolution: a run of another candidate is reported as MISMATCH, kept on
disk and never counted, and the matrix is complete only when all four lanes pass all three checks on this candidate.

  .\Test-CanyonRenderers.ps1 -ExecutablePath <MechPrototype.exe> -OutputDirectory <folder> [-Lane D3D12-SM6] [-Check Graphics]

-Lane takes lane names or D3D11, D3D12 and Vulkan for all of an API's lanes. -PlanOnly prints the launches and
-AnalyzeOnly judges runs already in the folder; neither starts the game.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ExecutablePath,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string[]]$Lane = @('All'),
    [string[]]$Check = @('Graphics', 'Cockpit', 'Beams'),
    [ValidatePattern('^[0-9]+x[0-9]+$')][string]$Resolution = '1600x900',
    [ValidateRange(60, 3600)][int]$TimeoutSeconds = 420,
    [switch]$PlanOnly,
    [switch]$AnalyzeOnly
)

$ErrorActionPreference = 'Stop'
$Launcher = Join-Path $PSScriptRoot 'Launch-Playtest.ps1'
$Map = '/Game/LocalPlaytests/CanyonNetwork2017'
$Specs = [ordered]@{
    'D3D11-SM5'  = @{Api = 'D3D11'; Level = 'SM5'; LevelIndex = 3; Platform = 'PCD3D_SM5'; Flags = '-d3d11 -sm5'}
    'D3D12-SM5'  = @{Api = 'D3D12'; Level = 'SM5'; LevelIndex = 3; Platform = 'PCD3D_SM5'; Flags = '-d3d12 -sm5'}
    'D3D12-SM6'  = @{Api = 'D3D12'; Level = 'SM6'; LevelIndex = 4; Platform = 'PCD3D_SM6'; Flags = '-d3d12 -sm6'}
    'Vulkan-SM5' = @{Api = 'Vulkan'; Level = 'SM5'; LevelIndex = 3; Platform = 'VULKAN_SM5'; Flags = '-vulkan -sm5'}
}
$Checks = 'Graphics', 'Cockpit', 'Beams'
$Poses = 'Cockpit', 'Close', 'Medium'
$Presets = '0Low', '1Medium', '2High', '3Epic', '4Cinematic'
# The engine's words when it refuses or adjusts a forced renderer, in its own log or an unattended dialog.
$Refusal = 'is not supported on your system|does not support|not configured to support|not supported by this project|' +
           'Falling back to Feature Level|Defaulting to Feature Level|Unable to launch with RHI'
$ResX, $ResY = $Resolution.Split('x') | ForEach-Object { [int]$_ }

# A -File invocation passes a comma list as one string.
function Split-List([string[]]$Values) { @($Values | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ }) }
$Wanted = foreach ($Name in (Split-List $Lane)) {
    if ($Name -eq 'All') { $Specs.Keys }
    elseif ($Name -in 'D3D11', 'D3D12', 'Vulkan') { $Specs.Keys | Where-Object { $_ -like "$Name-*" } }
    elseif ($Specs.Keys -contains $Name) { $Specs.Keys | Where-Object { $_ -eq $Name } }
    else { throw "Unknown lane '$Name'. Use $($Specs.Keys -join ', '), D3D11, D3D12, Vulkan or All." }
}
$Lanes = @($Specs.Keys | Where-Object { $Wanted -contains $_ })
$Selected = foreach ($Name in (Split-List $Check)) {
    if ($Checks -notcontains $Name) { throw "Unknown check '$Name'. Use $($Checks -join ', ')." }
    $Name
}
$Selected = @($Checks | Where-Object { $Selected -contains $_ })

$Game = $ExecutablePath
if (Test-Path -LiteralPath $ExecutablePath -PathType Leaf) { $Game = (Resolve-Path -LiteralPath $ExecutablePath).Path }
elseif (!$AnalyzeOnly) { throw "No packaged game at $ExecutablePath" }
if ([IO.Path]::GetFileName($Game) -ine 'MechPrototype.exe') { throw 'Choose a packaged MechPrototype.exe.' }
$Build = 'unknown build'
$Manifest = Join-Path (Split-Path -Parent $Game) 'BuildManifest.json'
if (Test-Path -LiteralPath $Manifest) { $Build = (Get-Content -LiteralPath $Manifest -Raw | ConvertFrom-Json).buildId }
$Out = [IO.Path]::GetFullPath($OutputDirectory)

function Get-Launch($Spec, [string]$Name, [string]$Run) {
    $Common = '{0} -unattended -RenderOffScreen -windowed -ForceRes -ResX={1} -ResY={2} -NoScreenMessages "-userdir={3}" "-abslog={4}" "-RangeShots={5}"' -f
        $Spec.Flags, $ResX, $ResY, (Join-Path $Run 'Profile'), (Join-Path $Run 'Run.log'), $Run
    # The smoke checks render into a separate mixer, as Windows.ps1 runs them beside a player's session.
    $Quiet = '-AllowAudio -AudioMixer -DeterministicAudio'
    switch ($Name) {
        'Graphics' { @{Cockpit = $true; Line = "-RangeGraphics -nosound $Common"} }
        'Cockpit' { @{Cockpit = $true; Line = "-RangeSmoke -RangeCockpitView -RequireTimberWolfCockpit -UseFixedTimeStep -fps=60 $Common $Quiet"} }
        'Beams' { @{Cockpit = $false; Line = "$Map -RangeSmoke -RangeBeamSides -UseFixedTimeStep -fps=60 $Common $Quiet"} }
    }
}

function Invoke-Check($Spec, [string]$LaneName, [string]$Name) {
    $Run = Join-Path (Join-Path $Out $LaneName) $Name
    if (Test-Path -LiteralPath $Run) {
        Move-Item -LiteralPath $Run -Destination ('{0}.replaced-{1}' -f $Run, (Get-Date -Format 'yyyyMMdd-HHmmss'))
    }
    [void][IO.Directory]::CreateDirectory($Run)
    $Launch = Get-Launch $Spec $Name $Run
    $Options = @{ExecutablePath = $Game; ArgumentLine = $Launch.Line; PassThru = $true; Hidden = $true; Cockpit = $Launch.Cockpit}
    $Started = Get-Date
    $Boot = @(& $Launcher @Options) | Where-Object { $_ -is [Diagnostics.Process] } | Select-Object -Last 1
    if (!$Boot) { throw "Launch-Playtest.ps1 did not start $LaneName $Name" }
    [void]$Boot.Handle  # keeps the exit code readable
    $Finished = $Boot.WaitForExit($TimeoutSeconds * 1000)
    if (!$Finished) {
        # Only this run's own processes: the packaged launcher and the game it started.
        Get-CimInstance Win32_Process -Filter "ParentProcessId = $($Boot.Id)" | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
        Stop-Process -Id $Boot.Id -Force -ErrorAction SilentlyContinue
    }
    [ordered]@{lane = $LaneName; check = $Name; executable = $Game; build = $Build; resolution = $Resolution; arguments = $Launch.Line
               launcherCockpit = $Launch.Cockpit; started = $Started.ToString('o'); seconds = [Math]::Round(((Get-Date) - $Started).TotalSeconds, 1); timedOut = !$Finished
               exitCode = $(if ($Finished) { $Boot.ExitCode } else { $null })} |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $Run 'Run.json') -Encoding UTF8
}

function Measure-Frame([string]$Path) {
    $Image = [Drawing.Bitmap]::new($Path)
    try {
        $Count = 64 * 36
        $Samples = New-Object 'int[]' ($Count * 3)
        $Sum = 0.; $Squares = 0.; $Black = 0; $White = 0; $Hud = 0; $K = 0
        for ($Y = 0; $Y -lt 36; $Y++) {
            for ($X = 0; $X -lt 64; $X++) {
                $P = $Image.GetPixel([int](($X + .5) * $Image.Width / 64), [int](($Y + .5) * $Image.Height / 36))
                $Luma = .2126 * $P.R + .7152 * $P.G + .0722 * $P.B
                $Sum += $Luma
                $Squares += $Luma * $Luma
                if ($Luma -lt 10) { $Black++ } elseif ($Luma -gt 250) { $White++ }
                # The cockpit HUD's cyan, with green and blue both well above red.
                $Cyan = [Math]::Min($P.G, $P.B)
                if ($Cyan - $P.R -ge 60 -and $Cyan -ge 100) { $Hud++ }
                $Samples[$K++] = $P.R; $Samples[$K++] = $P.G; $Samples[$K++] = $P.B
            }
        }
        $Mean = $Sum / $Count
        [pscustomobject]@{Width = $Image.Width; Height = $Image.Height; Mean = $Mean; Spread = [Math]::Sqrt([Math]::Max(0., $Squares / $Count - $Mean * $Mean))
                          Black = $Black / $Count; White = $White / $Count; Hud = $Hud / $Count; Samples = $Samples}
    } finally { $Image.Dispose() }
}

function Get-Difference($A, $B) {
    $Total = 0
    for ($i = 0; $i -lt $A.Samples.Length; $i++) { $Total += [Math]::Abs($A.Samples[$i] - $B.Samples[$i]) }
    $Total / $A.Samples.Length
}

# Real Canyon frames on all three APIs: brightness spread 57-68, at most 3% black, no white.
function Test-Frame($Frame, [string]$Name) {
    if ($Frame.Width -ne $ResX -or $Frame.Height -ne $ResY) { "$Name is $($Frame.Width)x$($Frame.Height), not $Resolution" }
    if ($Frame.Spread -lt 15) { '{0} is flat (brightness spread {1:N1})' -f $Name, $Frame.Spread }
    if ($Frame.Black -gt .25) { '{0} is {1:P0} black' -f $Name, $Frame.Black }
    if ($Frame.White -gt .25) { '{0} is {1:P0} white' -f $Name, $Frame.White }
}

function Read-Renderer([string]$Text, $Spec) {
    $Using = [regex]::Matches($Text, 'LogRHI: Using (\w+) RHI: (\S+)')
    $Chosen = [regex]::Matches($Text, 'LogRHI: RHI (\S+) with Feature Level (\S+) is supported and will be used')
    $Problems = @()
    if (!$Using.Count) { $Problems += 'no renderer choice in the log' }
    else {
        $Last = $Using[$Using.Count - 1].Groups
        if ($Last[1].Value -ne 'Forced' -or $Last[2].Value -ne $Spec.Api) { $Problems += "engine used $($Last[1].Value.ToLower()) RHI $($Last[2].Value), not forced $($Spec.Api)" }
    }
    if (!$Chosen.Count) { $Problems += 'the engine never confirmed a renderer and feature level' }
    else {
        $Last = $Chosen[$Chosen.Count - 1].Groups
        if ($Last[1].Value -ne $Spec.Api -or $Last[2].Value -ne $Spec.Level) { $Problems += "engine ran $($Last[1].Value) $($Last[2].Value), not $($Spec.Api) $($Spec.Level)" }
    }
    foreach ($Cache in [regex]::Matches($Text, 'MechPrototype_(\w+)\.stable\.upipelinecache')) {
        # The cook names Vulkan's format SF_VULKAN_SM5; the runtime calls the platform VULKAN_SM5.
        if (($Cache.Groups[1].Value -replace '^SF_', '') -ne $Spec.Platform) { $Problems += "pipeline cache for $($Cache.Groups[1].Value), not $($Spec.Platform)"; break }
    }
    $Refused = [regex]::Match($Text, "(?m)^.*(LogRHI|Message dialog closed).*($Refusal).*$")
    [pscustomobject]@{Problems = $Problems; Refused = $(if ($Refused.Success) { ($Refused.Value -replace '^\[[^\]]*\]\[[^\]]*\]', '').Trim() } else { $null })}
}

function Get-OtherCandidate($Record) {
    $Size = $Record.resolution
    if (!$Size -and $Record.arguments -match '-ResX=(\d+) -ResY=(\d+)') { $Size = "$($Matches[1])x$($Matches[2])" }
    $SameGame = $false
    try { $SameGame = $Record.executable -and [string]::Equals([IO.Path]::GetFullPath([string]$Record.executable), [IO.Path]::GetFullPath($Game), [StringComparison]::OrdinalIgnoreCase) } catch { }
    $Differences = @()
    if (!$SameGame) { $Differences += "executable $(if ($Record.executable) { $Record.executable } else { 'unrecorded' })" }
    if ($Record.build -ne $Build) { $Differences += "build $(if ($Record.build) { $Record.build } else { 'unrecorded' })" }
    if ($Size -ne $Resolution) { $Differences += "resolution $(if ($Size) { $Size } else { 'unrecorded' })" }
    $Differences -join ', '
}

function Test-Check($Spec, [string]$LaneName, [string]$Name) {
    $Run = Join-Path (Join-Path $Out $LaneName) $Name
    $Result = [ordered]@{check = $Name; status = 'NOT RUN'; seconds = $null; problems = @(); evidence = [ordered]@{}}
    $RecordPath = Join-Path $Run 'Run.json'
    if (!(Test-Path -LiteralPath $RecordPath)) { return $Result }
    $Record = Get-Content -LiteralPath $RecordPath -Raw | ConvertFrom-Json
    $Result.seconds = $Record.seconds
    # A run of another executable, build or resolution stays on disk but is not evidence for this candidate.
    $Other = Get-OtherCandidate $Record
    if ($Other) { $Result.status = 'MISMATCH'; $Result.problems = @("kept, not counted: ran $Other"); return $Result }
    if ($Record.skipped) { $Result.status = 'SKIPPED'; $Result.problems = @($Record.skipped); return $Result }
    $LogPath = Join-Path $Run 'Run.log'
    $Text = if (Test-Path -LiteralPath $LogPath) { [IO.File]::ReadAllText($LogPath) } else { '' }
    $Problems = New-Object 'System.Collections.Generic.List[string]'
    if ($Record.timedOut) { $Problems.Add("still running after $($Record.seconds) s, stopped") }
    elseif ($Record.exitCode -ne 0) { $Problems.Add("exit code $($Record.exitCode)") }
    if (!$Text) { $Problems.Add('no log') }
    $Renderer = Read-Renderer $Text $Spec
    foreach ($Problem in $Renderer.Problems) { $Problems.Add($Problem) }
    if (!$Text.Contains("Bringing World $Map.CanyonNetwork2017 up for play")) { $Problems.Add('October Canyon never loaded') }
    if (!$Text.Contains('Switchyard deployment | TrainingStart')) { $Problems.Add('the pilot never deployed at TrainingStart') }

    switch ($Name) {
        'Graphics' {
            $Audit = [regex]::Match($Text, 'Graphics \| map (\S+) \| RHI (\S+) \| adapter (.+?) \| feature level (\d+) \| shader platform (\S+)')
            if (!$Audit.Success) { $Problems.Add('the graphics fixture never reported its renderer') }
            else {
                $G = $Audit.Groups
                $Result.evidence.rhi = $G[2].Value
                $Result.evidence.featureLevel = [int]$G[4].Value
                $Result.evidence.shaderPlatform = $G[5].Value
                $Result.evidence.adapter = $G[3].Value
                if ($G[1].Value -ne 'CanyonNetwork2017') { $Problems.Add("fixture ran on $($G[1].Value)") }
                if ($G[2].Value -ne $Spec.Api -or [int]$G[4].Value -ne $Spec.LevelIndex -or $G[5].Value -ne $Spec.Platform) {
                    $Problems.Add("fixture reports $($G[2].Value), feature level $($G[4].Value), $($G[5].Value); expected $($Spec.Api), $($Spec.LevelIndex), $($Spec.Platform)")
                }
            }
            $Backend = [regex]::Match($Text, 'Graphics \| backend active (\S+) \| preferred (\S+)')
            if ($Backend.Success) { $Result.evidence.menuBackend = '{0} (preferred {1})' -f $Backend.Groups[1].Value, $Backend.Groups[2].Value }
            if ($Text -match 'Graphics capture timed out|Graphics fixture could not set camera pose') { $Problems.Add($Matches[0]) }
            if (!$Text.Contains('Graphics fixture done')) { $Problems.Add('the graphics fixture did not finish') }
            $Frames = @{}
            foreach ($Pose in $Poses) {
                foreach ($Preset in $Presets) {
                    $Shot = "Gfx-$Pose-$Preset.png"
                    $Path = Join-Path $Run $Shot
                    if (!(Test-Path -LiteralPath $Path)) { $Problems.Add("missing $Shot"); continue }
                    $Frame = Measure-Frame $Path
                    $Frames["$Pose-$Preset"] = $Frame
                    foreach ($Problem in (Test-Frame $Frame $Shot)) { $Problems.Add($Problem) }
                    # Only the cockpit pose shows the HUD: 3.7% of real cockpit frames, none elsewhere.
                    if ($Pose -eq 'Cockpit' -and $Frame.Hud -lt .01) { $Problems.Add(('{0} shows no cockpit HUD ({1:P1} HUD cyan)' -f $Shot, $Frame.Hud)) }
                }
            }
            $Result.evidence.frames = $Frames.Count
            # Distinct poses at Epic differ by 23-38 levels in real frames; a stale or frozen capture would not.
            foreach ($Pair in @(('Cockpit', 'Close'), ('Close', 'Medium'), ('Cockpit', 'Medium'))) {
                $A = $Frames["$($Pair[0])-3Epic"]; $B = $Frames["$($Pair[1])-3Epic"]
                if ($A -and $B -and $A.Samples.Length -eq $B.Samples.Length) {
                    $Change = Get-Difference $A $B
                    if ($Change -lt 8) { $Problems.Add(('{0} and {1} Epic frames are nearly identical ({2:N1})' -f $Pair[0], $Pair[1], $Change)) }
                }
            }
        }
        'Cockpit' {
            if (!$Text.Contains('Cockpit visibility PASSED | SM_TimberWolfCockpit')) { $Problems.Add('the Timber Wolf cockpit check did not pass') }
            $Path = Join-Path $Run 'Cockpit-1x.png'
            if (!(Test-Path -LiteralPath $Path)) { $Problems.Add('missing Cockpit-1x.png') }
            else { foreach ($Problem in (Test-Frame (Measure-Frame $Path) 'Cockpit-1x.png')) { $Problems.Add($Problem) } }
        }
        'Beams' {
            if (!$Text.Contains('Range beam sides PASSED')) { $Problems.Add('the laser pair check did not pass') }
            elseif ($Text) {
                try {
                    & (Join-Path $PSScriptRoot 'Test-LaserPairs.ps1') -Log $LogPath -Shots $Run *>&1 |
                        Set-Content -LiteralPath (Join-Path $Run 'LaserPairs.txt') -Encoding UTF8
                } catch { $Problems.Add("rendered laser pairs: $($_.Exception.Message)") }
            }
        }
    }
    $Result.problems = @($Problems)
    $Result.status = if ($Renderer.Refused) { 'UNSUPPORTED' } elseif ($Problems.Count) { 'FAIL' } else { 'PASS' }
    if ($Renderer.Refused) { $Result.problems = @("engine: $($Renderer.Refused)") + $Result.problems }
    $Result
}

# PASS needs all three checks passing on this candidate. PARTIAL: the checks run so far pass, others are missing.
function Get-LaneResult([string]$LaneName, [switch]$Save) {
    $Spec = $Specs[$LaneName]
    $Results = @(foreach ($Name in $Checks) { if (Test-Path -LiteralPath (Join-Path (Join-Path (Join-Path $Out $LaneName) $Name) 'Run.json')) { Test-Check $Spec $LaneName $Name } })
    $Current = @($Results | Where-Object { $_.status -ne 'MISMATCH' })
    $States = @($Current | ForEach-Object { $_.status })
    $Status = if (!$Results.Count) { 'NOT RUN' }
              elseif (!$Current.Count) { 'MISMATCH' }
              elseif ($States -contains 'UNSUPPORTED') { 'UNSUPPORTED' }
              elseif ($States -contains 'FAIL' -or $States -contains 'SKIPPED') { 'FAIL' }
              elseif (@($States | Where-Object { $_ -eq 'PASS' }).Count -lt $Checks.Count) { 'PARTIAL' }
              else { 'PASS' }
    $Row = [ordered]@{lane = $LaneName; api = $Spec.Api; featureLevel = $Spec.Level; shaderPlatform = $Spec.Platform; flags = $Spec.Flags
                      status = $Status; executable = $Game; build = $Build; resolution = $Resolution; checks = $Results}
    if ($Save -and $Results.Count) { $Row | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path (Join-Path $Out $LaneName) 'Result.json') -Encoding UTF8 }
    $Row
}

if ($PlanOnly) {
    Write-Output "Plan for $Game ($Build), $Resolution, results under $Out (nothing is started)"
    foreach ($LaneName in $Lanes) {
        foreach ($Name in $Selected) {
            $Launch = Get-Launch $Specs[$LaneName] $Name (Join-Path (Join-Path $Out $LaneName) $Name)
            Write-Output ("{0} {1}: Launch-Playtest.ps1 -ExecutablePath `"{2}`"{3} -Hidden -PassThru -ArgumentLine '{4}'" -f
                          $LaneName, $Name, $Game, $(if ($Launch.Cockpit) { ' -Cockpit' } else { '' }), $Launch.Line)
        }
    }
    return
}

Add-Type -AssemblyName System.Drawing
$Exit = 0
$Rows = [ordered]@{}
foreach ($LaneName in $Lanes) {
    if (!$AnalyzeOnly) {
        $Spec = $Specs[$LaneName]
        $Unavailable = $null
        foreach ($Name in $Selected) {
            if ($Unavailable) {
                $Run = Join-Path (Join-Path $Out $LaneName) $Name
                if (Test-Path -LiteralPath $Run) { Move-Item -LiteralPath $Run -Destination ('{0}.replaced-{1}' -f $Run, (Get-Date -Format 'yyyyMMdd-HHmmss')) }
                [void][IO.Directory]::CreateDirectory($Run)
                [ordered]@{lane = $LaneName; check = $Name; executable = $Game; build = $Build; resolution = $Resolution; skipped = "not run: $Unavailable"} |
                    ConvertTo-Json | Set-Content -LiteralPath (Join-Path $Run 'Run.json') -Encoding UTF8
                continue
            }
            Write-Host "$LaneName $Name ..."
            Invoke-Check $Spec $LaneName $Name
            $Judged = Test-Check $Spec $LaneName $Name
            Write-Host ("$LaneName $Name $($Judged.status) in $($Judged.seconds) s" + $(if ($Judged.problems) { ': ' + ($Judged.problems -join '; ') } else { '' }))
            if ($Judged.status -eq 'UNSUPPORTED') { $Unavailable = "$($Specs[$LaneName].Api) $($Specs[$LaneName].Level) was refused in $Name" }
        }
    }
    $Rows[$LaneName] = Get-LaneResult $LaneName -Save
    # This invocation succeeds when its own lanes and checks passed; the matrix line below says what is complete.
    $Passed = @($Rows[$LaneName].checks | Where-Object { $_.status -eq 'PASS' } | ForEach-Object { $_.check })
    if (@($Selected | Where-Object { $Passed -notcontains $_ }).Count) { $Exit = 1 }
}

# Every lane in the folder, re-judged against this candidate, so retries add up to one matrix and runs of another
# candidate are reported rather than counted.
foreach ($LaneName in $Specs.Keys) { if (!$Rows.Contains($LaneName)) { $Rows[$LaneName] = Get-LaneResult $LaneName } }
$All = @(foreach ($LaneName in $Specs.Keys) { $Rows[$LaneName] })
$Reference = $null
$ReferenceCheck = $Rows['D3D11-SM5'].checks | Where-Object { $_.check -eq 'Graphics' -and $_.status -eq 'PASS' }
if ($ReferenceCheck) { $Reference = Measure-Frame (Join-Path $Out 'D3D11-SM5\Graphics\Gfx-Cockpit-3Epic.png') }
$Lines = @("Canyon renderer matrix: $Game ($Build), $Resolution")
foreach ($Row in $All) {
    $Ran = @($Row.checks | ForEach-Object { if ($_.status -eq 'PASS') { $_.check } else { "$($_.check) $($_.status)" } })
    $Seconds = 0.
    foreach ($Result in ($Row.checks | Where-Object { $_.status -ne 'MISMATCH' })) { if ($Result.seconds) { $Seconds += $Result.seconds } }
    $Graphics = $Row.checks | Where-Object { $_.check -eq 'Graphics' -and $_.status -ne 'MISMATCH' }
    $Seen = if ($Graphics -and $Graphics.evidence.rhi) { "$($Graphics.evidence.rhi) fl$($Graphics.evidence.featureLevel) $($Graphics.evidence.shaderPlatform)" } else { 'renderer not observed' }
    $Note = ''
    if ($Reference -and $Row.lane -ne 'D3D11-SM5' -and $Graphics -and $Graphics.status -eq 'PASS') {
        $Note = ', Epic cockpit differs from D3D11 by {0:N1}' -f (Get-Difference (Measure-Frame (Join-Path $Out "$($Row.lane)\Graphics\Gfx-Cockpit-3Epic.png")) $Reference)
    }
    $Lines += '{0,-11} {1,-11} {2}; {3}; {4:N0} s{5}' -f $Row.lane, $Row.status, $Seen, $(if ($Ran) { $Ran -join ', ' } else { 'no runs' }), $Seconds, $Note
    foreach ($Failed in ($Row.checks | Where-Object { $_.status -ne 'PASS' })) { $Lines += "            $($Failed.check): $($Failed.problems -join '; ')" }
    $Missing = @($Checks | Where-Object { @($Row.checks | Where-Object { $_.status -ne 'MISMATCH' } | ForEach-Object { $_.check }) -notcontains $_ })
    if ($Row.status -eq 'PARTIAL') { $Lines += "            not yet run on this candidate: $($Missing -join ', ')" }
}
$Complete = @($All | Where-Object { $_.status -eq 'PASS' }).Count
$Lines += "Matrix: $Complete of $($Specs.Count) lanes complete, every check passing on this executable, build and resolution."
$Lines | Set-Content -LiteralPath (Join-Path $Out 'Summary.txt') -Encoding UTF8
[ordered]@{executable = $Game; build = $Build; resolution = $Resolution; completeLanes = $Complete; lanes = $All} |
    ConvertTo-Json -Depth 7 | Set-Content -LiteralPath (Join-Path $Out 'Summary.json') -Encoding UTF8
$Lines
exit $Exit
