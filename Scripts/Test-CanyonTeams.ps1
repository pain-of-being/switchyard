[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ExecutablePath,
    [ValidateRange(1024,65535)][int]$Port = 17893,
    # Run an editor binary with -game on this project instead of a packaged executable.
    [string]$Project,
    # Run the four-pilot targeting scenario (-DuelTargetCheck) instead of the rules check.
    [switch]$Targeting
)

# The Canyon 2v2 rules on loopback: a -DuelTeams host and four pilots. The host checks seats, spawns and allied
# protection, then scripts three rounds (a team win, a drawn trade, a loss after the window). The pilot in seat 4
# leaves, the host checks warm-up, and a newcomer must open a fresh match. Every pilot must have read the same results.
# -Targeting instead runs the targeting scenario on the same four seats and passes only on its host's verdict.
$ErrorActionPreference = 'Stop'
# An editor loads uncooked content, so its trials get three times a package's time.
$Slow = if ($Project) { 3 } else { 1 }
$Root = Split-Path -Parent $PSScriptRoot
$Name = (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + $(if ($Targeting) { '-Targeting' } else { '-Teams' })
$Run = Join-Path $Root "Saved\CanyonDuel\Trials\$Name"
$null = New-Item -ItemType Directory -Path $Run -Force
$Bootstrap = (Resolve-Path -LiteralPath $ExecutablePath).Path
$Processes = [ordered]@{}
$Pilots = @('Pilot1','Pilot2','Pilot3','Pilot4')
$Check = if ($Targeting) { 'DuelTargetCheck' } else { 'DuelTeamsCheck' }
$FailPattern = if ($Targeting) { 'Duel target check FAILED' } else { 'Duel teams check FAILED' }
# Targeting runs write the duel trace on the host and every pilot, so client aim and the host's hits share one run.
$Trace = if ($Targeting) { ' -DuelTrace' } else { '' }
function Start-TeamProcess([string]$Role, [string]$Options) {
    $ProfilePath = Join-Path $Run $Role
    $null = New-Item -ItemType Directory -Path $ProfilePath -Force
    $Log = Join-Path $Run "$Role.log"
    & (Join-Path $PSScriptRoot 'Wait-GameFirewall.ps1') -ExecutablePath $Bootstrap
    $Info = New-Object System.Diagnostics.ProcessStartInfo
    $Info.FileName = $Bootstrap
    $Info.WorkingDirectory = Split-Path -Parent $Bootstrap
    $Info.UseShellExecute = $false
    $Info.CreateNoWindow = $true
    $Editor = if ($Project) { "`"$((Resolve-Path -LiteralPath $Project).Path)`" " } else { '' }
    $Game = if ($Project) { ' -game' } else { '' }
    $Info.Arguments = "$Editor$Options -nullrhi -nosound -unattended -NoSplash -NoCrashDialog -SkipHangar -NoVSync -ExecCmds=`"t.MaxFPS 65`" -USERDIR=`"$ProfilePath`" -ABSLOG=`"$Log`"$Game"
    $Processes[$Role] = [Diagnostics.Process]::Start($Info)
}
function Find-Line([string]$Role, [string]$Pattern) {
    $Log = Join-Path $Run "$Role.log"
    if (!(Test-Path -LiteralPath $Log)) { return $null }
    Select-String -LiteralPath $Log -Pattern $Pattern | Select-Object -First 1
}
# Waits for Pattern in any of Roles' logs and returns that role. A logged failure, or any early exit, ends the wait.
function Wait-Line([string[]]$Roles, [string]$Pattern, [int]$Timeout) {
    $Timer = [Diagnostics.Stopwatch]::StartNew()
    do {
        foreach ($Role in $Roles) { if (Find-Line $Role $Pattern) { return $Role } }
        foreach ($Role in @($Processes.Keys)) {
            if ($Failed = Find-Line $Role $FailPattern) { throw "$Role reported: $($Failed.Line). See $Run" }
        }
        foreach ($Role in @($Processes.Keys)) {
            if ($Processes[$Role].HasExited -and !($Role -eq $Leaver)) { throw "$Role exited early. See $(Join-Path $Run "$Role.log")" }
        }
        Start-Sleep -Milliseconds 350
    } while ($Timer.Elapsed.TotalSeconds -lt $Timeout)
    throw "Timed out waiting for '$Pattern'. See $Run"
}
# Each pilot's "Duel teams seen" rows: seat, team, board summary, outcome, headline and detail.
function Read-Seen([string]$Role) {
    foreach ($Row in (Select-String -LiteralPath (Join-Path $Run "$Role.log") -Pattern 'Duel teams seen \| seat (\d) team (\d) \| (match=\d+ round=\d+ .* result=-?\d+) \| (\w+) \| (.*) \| (.*)$')) {
        $G = $Row.Matches[0].Groups
        [pscustomobject]@{ Seat = [int]$G[1].Value; Team = [int]$G[2].Value; Summary = $G[3].Value; Outcome = $G[4].Value; Headline = $G[5].Value; Detail = $G[6].Value }
    }
}
$Leaver = $null
try {
    Write-Host "Canyon 2v2 in $Run"
    Start-TeamProcess Server "/Game/LocalPlaytests/CanyonNetwork2017?game=/Script/MechPrototype.RangeDuelGameMode?listen -port=$Port -DuelLoopbackTest -DuelHost -DuelTeams -$Check$Trace"
    $null = Wait-Line @('Server') 'Canyon duel host ready' (90 * $Slow)
    foreach ($Role in $Pilots) { Start-TeamProcess $Role "127.0.0.1:$Port -$Check$Trace" }
    if ($Targeting) {
        $null = Wait-Line @('Server') 'Duel target check PASSED' (240 * $Slow)
        foreach ($Role in @('Server') + $Pilots) {
            foreach ($Row in (Select-String -LiteralPath (Join-Path $Run "$Role.log") -Pattern 'Duel target check')) {
                Write-Host "$Role | $($Row.Line -replace '^\[[^\]]+\]\[[^\]]*\]LogTemp: \w+: ', '')"
            }
        }
        return
    }
    $Leaver = Wait-Line $Pilots 'Duel teams seen \| leaving seat 4' (240 * $Slow)
    if (!$Processes[$Leaver].WaitForExit(60000)) { throw "$Leaver did not leave." }
    $null = Wait-Line @('Server') 'Duel teams check \| warm-up ok' (60 * $Slow)
    Start-TeamProcess Fresh "127.0.0.1:$Port -DuelTeamsCheck"
    $null = Wait-Line @('Server') 'Duel teams check PASSED' (150 * $Slow)
    # Give every pilot a moment to read the fresh match.
    Start-Sleep -Seconds 4
    foreach ($Row in (Select-String -LiteralPath (Join-Path $Run 'Server.log') -Pattern 'Duel teams check (\||PASSED)|Canyon duel team \d spawns|Duel match \d|Duel round \d')) {
        Write-Host ($Row.Line -replace '^\[[^\]]+\]\[[^\]]*\]LogTemp: Display: ', '')
    }

    # Every pilot of the first match read the same three decided rounds, each from its own team's side.
    $Expected = @{ 1 = @('lost','won'); 2 = @('draw','draw'); 3 = @('won','lost') }
    $Decided = @{}
    $Stayed = $Pilots | Where-Object { $_ -ne $Leaver }
    foreach ($Role in $Pilots) {
        $Rows = @(Read-Seen $Role | Where-Object { $_.Seat -gt 0 })
        if (!$Rows) { throw "$Role never saw its seat." }
        $Seat = $Rows[0].Seat; $Team = $Rows[0].Team
        if ($Rows | Where-Object { $_.Seat -ne $Seat }) { throw "$Role changed seats." }
        $Results = @{}
        foreach ($Row in $Rows) {
            if ($Row.Summary -match '^match=1 round=(\d) .* result=(-1|0|1)$') { $Results[[int]$Matches[1]] = "$($Row.Summary) | $($Row.Outcome)" }
        }
        foreach ($Round in 1..3) {
            $Want = $Expected[$Round][$Team - 1]
            if (!$Results.ContainsKey($Round) -or $Results[$Round] -notmatch " \| $Want$") { throw "$Role (seat $Seat) did not read round $Round as $Want. Saw: $($Results[$Round])" }
        }
        $Decided[$Role] = ($Results.Keys | Sort-Object | ForEach-Object { ($Results[$_] -split ' \| ')[0] }) -join "`n"
        if (!($Rows | Where-Object { $_.Detail -like "Round * /  TEAM $Team  with *standing" })) { throw "$Role never saw its team detail." }
        if (!($Rows | Where-Object { $_.Headline -like 'TEAM 1 *TEAM 2*' })) { throw "$Role never saw the team headline." }
        Write-Host "$Role | seat $Seat team $Team | rounds 1-3 read as $($Expected[1][$Team-1]), $($Expected[2][$Team-1]), $($Expected[3][$Team-1])"
    }
    if (@($Decided.Values | Select-Object -Unique).Count -ne 1) { throw 'The pilots read different results.' }
    # Those who stayed saw the departure, then the fresh match with the newcomer.
    foreach ($Role in $Stayed) {
        $Rows = @(Read-Seen $Role)
        if (!($Rows | Where-Object { $_.Headline -like '* left  /  waiting for pilots  3 of 4 seated' })) { throw "$Role never saw the departure." }
        if (!($Rows | Where-Object { $_.Summary -match '^match=2 round=1 .* 0-0 .* draws=0 result=-2$' -and $_.Outcome -eq 'playing' })) { throw "$Role never saw the fresh match." }
    }
    $Fresh = @(Read-Seen Fresh | Where-Object { $_.Seat -gt 0 })
    if (!$Fresh -or $Fresh[0].Seat -ne 4 -or $Fresh[0].Team -ne 2 -or !($Fresh | Where-Object { $_.Summary -match '^match=2 round=1 ' })) {
        throw 'The newcomer did not take seat 4 on team 2 in a fresh match.'
    }
    foreach ($Role in @($Stayed) + 'Fresh') {
        $Line = Find-Line $Role 'Duel team result \| seat=(\d) outcome=(won|lost) score=2-0 rows=4'
        if (!$Line) { throw "$Role missed the four-pilot final result." }
        $Side = [int]$Line.Matches[0].Groups[1].Value % 2
        if ($Line.Matches[0].Groups[2].Value -ne @('won','lost')[$Side]) { throw "$Role saw the wrong team result." }
    }
    Write-Host 'Three votes held the four-pilot result. The fourth started a fresh match in the same seats.'
    Write-Host "$Leaver left seat 4; Fresh took it in match 2. All pilots read the same results:"
    Write-Host $Decided[$Pilots[0]]
} finally {
    foreach ($Role in @($Processes.Keys)) {
        $Process = $Processes[$Role]
        if (!$Process.WaitForExit(1500)) {
            $End = New-Object Diagnostics.ProcessStartInfo
            $End.FileName = Join-Path $env:SystemRoot 'System32\taskkill.exe'
            $End.Arguments = "/PID $($Process.Id) /T /F"
            $End.UseShellExecute = $false
            $End.CreateNoWindow = $true
            $End.RedirectStandardOutput = $true
            $End.RedirectStandardError = $true
            $Terminator = [Diagnostics.Process]::Start($End)
            $null = $Terminator.StandardOutput.ReadToEnd()
            $Reason = $Terminator.StandardError.ReadToEnd()
            $Terminator.WaitForExit()
            $Failed = $Terminator.ExitCode -ne 0 -and !$Process.WaitForExit(1500)
            $Terminator.Dispose()
            if ($Failed) { Write-Warning "Could not stop this trial's $Role process $($Process.Id). $Reason" }
        }
        $Process.Dispose()
    }
}
