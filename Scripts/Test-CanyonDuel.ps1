[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ExecutablePath,
    [ValidateSet('Clean', 'TargetJitter', 'ShooterJitter', 'Rematch', 'Series', 'SeriesExit', 'Rejoin', 'Missile', 'Cloud', 'NoTicket')][string]$Case = 'Clean',
    [ValidateRange(1024,65535)][int]$Port = 17871,
    [string]$AccountFile,
    [ValidatePattern('^[a-zA-Z0-9.-]+:[0-9]{1,5}$')][string]$Address,
    [ValidateSet('Shooter','Target')][string]$ImpairPilot,
    [switch]$Gauss,
    [switch]$Stalker,
    [ValidatePattern('^[A-Za-z0-9-]+$')][string]$ShooterChassis,
    [ValidatePattern('^[A-Za-z0-9-]+$')][string]$TargetChassis,
    [switch]$Bookmark,
    [switch]$RenderShooter,
    [switch]$RenderTarget,
    # Each pilot cold-starts its first round; later rounds and rematches start ready.
    [switch]$ColdStart,
    # Run an editor binary with -game on this project instead of a packaged executable.
    [string]$Project
)

$ErrorActionPreference = 'Stop'
if ($Stalker -and $Gauss) { throw 'The stock STK-3F has no Gauss rifle. Choose either -Stalker or -Gauss.' }
if ($ShooterChassis -or $TargetChassis) {
    if ($Stalker -or $Gauss) { throw 'Choose stock chassis labels or a preset drill loadout.' }
    if (!$ShooterChassis) { $ShooterChassis = 'TBR-PRIME' }
    if (!$TargetChassis) { $TargetChassis = 'TBR-PRIME' }
}
# An editor loads uncooked content, so its trials get three times a package's time.
$Slow = if ($Project) { 3 } else { 1 }
$Root = Split-Path -Parent $PSScriptRoot
$Name = (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '-' + $Case
$Run = Join-Path $Root "Saved\CanyonDuel\Trials\$Name"
$null = New-Item -ItemType Directory -Path $Run -Force
$Bootstrap = (Resolve-Path -LiteralPath $ExecutablePath).Path
$Processes = @{}
$Accounts = $null
if ($Case -eq 'Cloud') {
    if (!$AccountFile) { throw 'Supply a private JSON file with Shooter and Target QA credentials.' }
    $Accounts = Get-Content -LiteralPath $AccountFile -Raw | ConvertFrom-Json
}
function Start-DuelProcess([string]$Role, [string]$Options) {
    $ProfilePath = Join-Path $Run $Role
    $null = New-Item -ItemType Directory -Path $ProfilePath -Force
    $Log = Join-Path $Run "$Role.log"
    & (Join-Path $PSScriptRoot 'Wait-GameFirewall.ps1') -ExecutablePath $Bootstrap
    $Info = New-Object System.Diagnostics.ProcessStartInfo
    $Info.FileName = $Bootstrap
    $Info.WorkingDirectory = Split-Path -Parent $Bootstrap
    $Info.UseShellExecute = $false
    $Info.CreateNoWindow = $true
    $Graphics = if (($RenderShooter -and $Role -eq 'Shooter') -or ($RenderTarget -and $Role -eq 'Target')) {
        $Picture = if ($Role -eq 'Target') { 'Incoming.png' } else { 'Cockpit.png' }
        "-d3d11 -sm5 -RenderOffscreen -windowed -ResX=1280 -ResY=720 -DuelPicture=`"$(Join-Path $Run $Picture)`""
    } else { '-nullrhi' }
    $Editor = if ($Project) { "`"$((Resolve-Path -LiteralPath $Project).Path)`" " } else { '' }
    $Game = if ($Project) { ' -game' } else { '' }
    $Info.Arguments = "$Editor$Options $Graphics -nosound -unattended -NoSplash -NoCrashDialog -SkipHangar -NoVSync -ExecCmds=`"t.MaxFPS 65`" -USERDIR=`"$ProfilePath`" -ABSLOG=`"$Log`"$Game"
    if ($Accounts) {
        $Info.EnvironmentVariables['SWITCHYARD_DUEL_QA_EMAIL'] = $Accounts.$Role.email
        $Info.EnvironmentVariables['SWITCHYARD_DUEL_QA_PASSWORD'] = $Accounts.$Role.password
    }
    $Processes[$Role] = [Diagnostics.Process]::Start($Info)
}
function Watch-Line([string]$Role,[string]$Pattern,[int]$Timeout) {
    $Log = Join-Path $Run "$Role.log"
    $Timer = [Diagnostics.Stopwatch]::StartNew()
    do {
        if ((Test-Path -LiteralPath $Log) -and (Select-String -LiteralPath $Log -Pattern $Pattern -Quiet)) { return }
        if ($Processes[$Role].HasExited) { throw "$Role exited before its check. See $Log" }
        Start-Sleep -Milliseconds 350
    } while ($Timer.Elapsed.TotalSeconds -lt $Timeout)
    throw "$Role timed out. See $Log"
}
try {
    Write-Host "Canyon duel $Case in $Run"
    $Trace = if ($Bookmark) { '-DuelBookmarkTrial' } else { '-DuelTrace' }
    if ($Case -eq 'NoTicket') {
        if (!$Address) { throw 'Specify the running cloud duel address.' }
        Start-DuelProcess Guest $Address
        Watch-Line Guest 'Join tickets come from the hangar' 90
        Write-Host 'The match refused an unsigned connection.'
        return
    }
    if ($Case -ne 'Cloud') {
        $Clock = if ($Case -in 'Series','SeriesExit') { '-DuelRoundSeconds=12' } else { '' }
        $Lane = if (($Stalker -or $ShooterChassis) -and $Case -eq 'Missile') { '-DuelArmedLRMLane' } else { '' }
        Start-DuelProcess Server "/Game/LocalPlaytests/CanyonNetwork2017?game=/Script/MechPrototype.RangeDuelGameMode?listen -port=$Port -DuelLoopbackTest -DuelHost $Trace $Clock $Lane"
        Watch-Line Server 'Canyon duel host ready' (90 * $Slow)
    }
    foreach ($Role in @('Shooter','Target')) {
        $Travel = if ($Case -eq 'Cloud') { '-DuelSignIn' } else { "127.0.0.1:$Port" }
        $Impair = if ($Case -eq ($Role + 'Jitter') -or $Role -eq $ImpairPilot) { '-PktLagMin=20 -PktLagMax=75 -PktLoss=2 -DuelStall' } else { '' }
        $Weapon = if ($Gauss) { '-DuelGauss' } else { '' }
        if ($Case -in 'Series','SeriesExit') { $Weapon = '-DuelRematch -DuelSeries' }
        if ($Case -eq 'SeriesExit') { $Weapon += ' -DuelSeriesExit' }
        if ($Case -eq 'Rematch') { $Weapon = '-DuelRematch' }
        # Rejoin: the Shooter wins round one, the Target wounds it in round two and leaves, then a fresh pilot joins.
        if ($Case -eq 'Rejoin') { $Weapon = '-DuelRematch -DuelRejoin' }
        # Missile: the Shooter locks and launches one stock LRM salvo, then keeps its aim and mech moving.
        if ($Case -eq 'Missile') { $Weapon = '-DuelMissile' }
        if ($Stalker) { $Weapon += ' -DuelStalker' }
        if ($ColdStart) { $Weapon += ' -ColdStart' }
        if ($ShooterChassis) {
            $Weapon += if ($Role -eq 'Shooter') { " -DuelDrillFit=$ShooterChassis -DuelDrillPeer=$TargetChassis" } else { " -DuelDrillFit=$TargetChassis -DuelDrillPeer=$ShooterChassis" }
        }
        Start-DuelProcess $Role "$Travel $Trace -DuelDrill=$Role $Impair $Weapon"
    }
    $Limit = if ($Case -eq 'Cloud') { 550 } elseif ($Case -in 'Series','SeriesExit') { 120 * $Slow } else { 65 * $Slow }
    $Order = if ($Case -eq 'Rejoin') { @('Target','Fresh','Shooter') } else { @('Shooter','Target') }
    foreach ($Role in $Order) {
        if ($Role -eq 'Fresh') {
            # A new pilot takes the seat the Target left; the Shooter must see a fresh 0-0 pairing.
            Start-DuelProcess Fresh "127.0.0.1:$Port -DuelTrace -DuelDrill=Fresh -DuelRematch"
        }
        Watch-Line $Role 'Duel drill (PASSED|FAILED)' $(if ($Role -eq 'Shooter' -and $Case -eq 'Rejoin') { 120 * $Slow } else { $Limit })
        $Log = Join-Path $Run "$Role.log"
        $Receipt = Select-String -LiteralPath $Log -Pattern 'Duel drill (PASSED|FAILED)' | Select-Object -Last 1
        Write-Host $Receipt.Line
        if ($Receipt.Line -notmatch 'PASSED') { throw "$Role did not pass." }
    }
    if ($ColdStart) {
        foreach ($Role in @('Shooter','Target')) {
            $Log = Join-Path $Run "$Role.log"
            $Starts = @(Select-String -LiteralPath $Log -Pattern 'Cold start \| .* \| powering up \| duel 1')
            $Released = Select-String -LiteralPath $Log -Pattern 'Cold start \| .* \| legs released after ([\d.]+) s \| report complete' | Select-Object -First 1
            if ($Starts.Count -ne 1) { throw "$Role cold-started $($Starts.Count) times; expected only its first round." }
            if (!$Released) { throw "$Role never finished its startup report. See $Log" }
            Write-Host "$Role cold-started once and moved off after $($Released.Matches[0].Groups[1].Value) s."
        }
    }
    if ($Stalker -and $Case -ne 'Cloud') {
        $Fits = @(Select-String -LiteralPath (Join-Path $Run 'Server.log') -Pattern 'Canyon duel fit accepted \| STALKER STK-3F \| 10 weapons')
        if ($Fits.Count -lt 2) { throw 'The authority did not reconstruct both stock Stalker fits.' }
    }
    if ($Bookmark) {
        $Roles = if ($Case -eq 'Cloud') { 'Shooter','Target' } else { 'Shooter','Target','Server' }
        $Ids = foreach ($Role in $Roles) {
            $Clips = @(Get-ChildItem -LiteralPath (Join-Path $Run $Role) -Filter '*.duelclip' -Recurse)
            if ($Clips.Count -ne 1) { throw "$Role wrote $($Clips.Count) bookmark clips; expected one." }
            $Header = Get-Content -LiteralPath $Clips[0].FullName -TotalCount 1
            if ($Header -notmatch 'Duel bookmark \| id=([a-f0-9-]+) pilot=(\d+) .*side=(server|client) observer=(-?\d+)') {
                throw "$Role wrote an incomplete bookmark."
            }
            $Id = $Matches[1]
            $MarkedBy = $Matches[2]
            $Side = $Matches[3]
            $Observer = $Matches[4]
            if ($Role -eq 'Target' -and ($Side -ne 'client' -or $Observer -ne $MarkedBy)) { throw 'The damaged pilot did not mark the exchange.' }
            if ($Role -eq 'Shooter' -and ($Observer -eq $MarkedBy -or !(Select-String -LiteralPath $Clips[0].FullName -Pattern 'Duel seen \|.*contact=MECH' -Quiet))) { throw 'The firing pilot did not save its sight of the opponent.' }
            if ($Role -eq 'Server' -and ($Side -ne 'server' -or !(Select-String -LiteralPath $Clips[0].FullName -Pattern 'Duel shot \|.*contact=MECH' -Quiet))) { throw 'The host clip contains no mech contact.' }
            $Id
        }
        if (@($Ids | Select-Object -Unique).Count -ne 1) { throw 'The bookmark IDs differ between processes.' }
        Write-Host "One victim keypress marked the same exchange on $($Roles.Count) participating processes."
    }
    if ($Case -in 'Series','SeriesExit') {
        $Scores = foreach ($Role in 'Shooter','Target') {
            $Line = Select-String -LiteralPath (Join-Path $Run "$Role.log") -Pattern 'Duel series result \| (.+)$' | Select-Object -First 1
            if (!$Line) { throw "$Role missed the result screen." }
            $Line.Matches[0].Groups[1].Value
        }
        if ($Scores[0] -ne $Scores[1]) { throw 'Final scores or damage totals differ between the two clients.' }
        $HostLog = Join-Path $Run 'Server.log'
        $ExpectedVotes = if ($Case -eq 'Series') { 2 } else { 1 }
        $ExpectedRestarts = if ($Case -eq 'Series') { 1 } else { 0 }
        if (@(Select-String -LiteralPath $HostLog -Pattern 'Duel rematch vote \|').Count -ne $ExpectedVotes -or
            @(Select-String -LiteralPath $HostLog -Pattern 'Duel series finished \|').Count -ne 1 -or
            @(Select-String -LiteralPath $HostLog -Pattern 'Duel rematch started \|').Count -ne $ExpectedRestarts) {
            throw "Unexpected count of scored series, votes or restarts in $Case."
        }
        if ($Case -eq 'SeriesExit' -and !(Select-String -LiteralPath (Join-Path $Run 'Shooter.log') -Pattern 'survivor left from preserved result' -Quiet)) {
            throw 'The remaining pilot lost the result after the opponent left.'
        }
        Write-Host "Both pilots saw $($Scores[0])."
    }
    if ($Case -in 'Rematch','Rejoin') {
        # Both pilots must have read the same attributed score for the decided round.
        $Scores = foreach ($Role in @('Shooter','Target')) {
            $Line = (Select-String -LiteralPath (Join-Path $Run "$Role.log") -Pattern 'Duel score seen \| ([^|]+) \|' | Select-Object -First 1)
            if (!$Line) { throw "$Role logged no decided round." }
            $Line.Matches[0].Groups[1].Value.Trim()
        }
        if ($Scores[0] -ne $Scores[1]) { throw "The pilots saw different scores: '$($Scores[0])' and '$($Scores[1])'." }
        Write-Host "Both pilots saw: $($Scores[0])"
    }
    if ($Case -eq 'Missile' -and !$Bookmark) {
        # Each arrival must pair with its own tube's launch (pilot, command, mount, tube) after commands and view moved on,
        # and no missile report may borrow the arrival input.
        $Server = Join-Path $Run 'Server.log'
        $Launches = @{}
        foreach ($Row in (Select-String -LiteralPath $Server -Pattern 'Duel missile launch \| pilot=(-?\d+) cmd=(\d+) mount=(\d+) tube=(-?\d+) view=([\d.]+)')) {
            $G = $Row.Matches[0].Groups
            $Launches["$($G[1].Value)/$($G[2].Value)/$($G[3].Value)/$($G[4].Value)"] = $true
        }
        $Paired = @{}
        foreach ($Row in (Select-String -LiteralPath $Server -Pattern 'Duel missile arrival \| pilot=(-?\d+) cmd=(\d+) mount=(\d+) tube=(-?\d+) launchView=([\d.]+) arrivalCmd=(\d+) arrivalView=([\d.]+)')) {
            $G = $Row.Matches[0].Groups
            $Key = "$($G[1].Value)/$($G[2].Value)/$($G[3].Value)/$($G[4].Value)"
            if ([int]$G[2].Value -gt 0 -and $Launches.ContainsKey($Key) -and [int]$G[6].Value -gt [int]$G[2].Value -and
                [double]$G[7].Value -gt [double]$G[5].Value) { $Paired["mount $($G[3].Value) tube $($G[4].Value)"] = $Row.Line }
        }
        $Borrowed = @(Select-String -LiteralPath $Server -Pattern 'Duel shot \|.* sample=(fresh|held) pair=\d+ round=\d+ flight=missile')
        $Reports = @(Select-String -LiteralPath $Server -Pattern 'Duel shot \|.* sample=arrival pair=\d+ round=\d+ flight=missile tube=')
        Write-Host "$($Launches.Count) missile launch(es); $($Paired.Count) tube(s) paired arrival to launch; $($Reports.Count) missile shot report(s) with launch provenance."
        if ($Paired.Count -lt 2) { throw "Fewer than two tubes paired arrival to launch. See $Run" }
        if ($Stalker) {
            foreach ($Mount in 14,15) {
                foreach ($Tube in 0..9) {
                    if (!$Paired.ContainsKey("mount $Mount tube $Tube")) { throw "Missing Stalker LRM launch/arrival for mount $Mount tube $Tube." }
                }
            }
        }
        if ($Borrowed.Count) { throw "A missile report used the arrival input. See $Run" }
    }
    if ($RenderShooter -and !(Test-Path -LiteralPath (Join-Path $Run 'Cockpit.png'))) { throw "Missing cockpit image in $Run" }
    if ($RenderTarget -and !(Test-Path -LiteralPath (Join-Path $Run 'Incoming.png'))) { throw "Missing incoming-hit image in $Run" }
    if ($Gauss -and $Case -ne 'Cloud' -and !$Bookmark) {
        $Seen = @{}
        foreach ($Row in (Select-String -LiteralPath (Join-Path $Run 'Shooter.log') -Pattern 'Duel seen \| pilot=(\d+) cmd=(\d+) mount=1 ')) {
            $Groups = $Row.Matches[0].Groups
            $Seen[$Groups[1].Value + '/' + $Groups[2].Value] = $true
        }
        $Shots = @(Select-String -LiteralPath (Join-Path $Run 'Server.log') -Pattern 'Duel shot \| pilot=(\d+) cmd=(\d+) mount=1 ')
        if (!$Shots.Count) { throw 'The authority fired no Gauss projectile.' }
        foreach ($Row in $Shots) {
            $Groups = $Row.Matches[0].Groups
            if (!$Seen.ContainsKey($Groups[1].Value + '/' + $Groups[2].Value)) {
                throw "The server discharged the Gauss rifle without the matching client release. See $Run"
            }
        }
        Write-Host "$($Shots.Count) Gauss discharge(s) matched the pilot's exact release command."
    }
} finally {
    foreach ($Role in @('Shooter','Target','Fresh','Guest','Server')) {
        $Process = $Processes[$Role]
        if (!$Process) { continue }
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
