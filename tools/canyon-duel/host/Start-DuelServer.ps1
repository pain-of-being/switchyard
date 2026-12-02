<#
Canyon duel host. Runs at every boot as SYSTEM, from the scheduled task the instance user data registers.

It reads its settings from the instance's own tags (IMDSv2), runs the staged build named in server.json only when that
build admits pilots by ticket, and passes the private verifier key to the server process through its environment
alone. It reports a heartbeat for the duel API and stops the instance (shutdown = stop) when the duel has been idle,
the build is missing, the host has run too long, or anything here fails. The DuelMaintenance=1 tag holds the server
off for an hour of SSM inspection instead.
#>
$ErrorActionPreference = 'Stop'
$Root = 'C:\SwitchyardDuel'
$IdleMinutes = 20
# An operator can hold the duel open longer with the DuelIdleMinutes tag (ops.sh hold); the uptime cap still applies.
$HeldMinutesCap = 180
$LongestHours = 4
$BeatSeconds = 20
# A connected UE client sends several datagrams a second even when idle; the host's own DNS stays far below this.
$ActiveDatagramsPerSecond = 2
Import-Module AWSPowerShell -ErrorAction SilentlyContinue

function Meta([string]$Path) {
    $Token = Invoke-RestMethod -Method Put -Uri 'http://169.254.169.254/latest/api/token' -Headers @{'X-aws-ec2-metadata-token-ttl-seconds' = '300'}
    Invoke-RestMethod -Uri "http://169.254.169.254/latest/$Path" -Headers @{'X-aws-ec2-metadata-token' = $Token}
}

function Tag([string]$Name) {
    try { Meta "meta-data/tags/instance/$Name" } catch { '' }
}

function Note([string]$Text) {
    Add-Content -LiteralPath "$Root\host.log" -Value "$(Get-Date -Format o) $Text"
}

function Report([hashtable]$State) {
    $State.time = [int][DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
    $State.instance = $Instance
    Write-S3Object -BucketName $Bucket -Key "$Prefix/state/host.json" -Content ($State | ConvertTo-Json -Compress) -ContentType 'application/json' | Out-Null
}

function Sync-Bookmarks {
    $Inbox = Join-Path $Root 'DuelBookmarks'
    if (!(Test-Path -LiteralPath $Inbox -PathType Container)) { return }
    foreach ($Clip in (Get-ChildItem -LiteralPath $Inbox -File -Filter '*-server--1.duelclip')) {
        if ($Clip.Name -notmatch '^([a-f0-9]{8}-(?:[a-f0-9]{4}-){3}[a-f0-9]{12})-server--1\.duelclip$') { continue }
        $Id = $Matches[1]
        try {
            $Header = Get-Content -LiteralPath $Clip.FullName -TotalCount 1
            if ($Header -notmatch "^Duel bookmark \| id=$Id .* side=server observer=-1 ") { continue }
            Write-S3Object -BucketName $Bucket -Key "$Prefix/bookmarks/$($Clip.Name)" -File $Clip.FullName -ContentType 'text/plain' -ErrorAction Stop | Out-Null
            $Sent = [IO.Directory]::CreateDirectory((Join-Path $Inbox 'Sent')).FullName
            Move-Item -LiteralPath $Clip.FullName -Destination (Join-Path $Sent $Clip.Name) -Force
        } catch { Note "bookmark $Id still pending: $_" }
    }
}

function Datagrams() {
    $Lines = (& netstat.exe -s -p UDP) -match 'Datagrams Received\s+=\s+(\d+)'
    if ($Lines) { [int64](($Lines[0] -split '=')[1].Trim()) } else { 0L }
}

function Stop-Host([string]$Why) {
    Note "stopping: $Why"
    try { Report @{ready = $false; phase = $Why; players = 0} } catch { Note "could not report: $_" }
    if ($script:Game -and -not $script:Game.HasExited) { $script:Game.Kill() }
    & shutdown.exe /s /t 5 /c "Switchyard duel: $Why" /d p:0:0
    exit 0
}

[void][IO.Directory]::CreateDirectory("$Root\logs")
$Game = $null
try {
    $Instance = Meta 'meta-data/instance-id'
    $Bucket = Tag 'DuelBucket'
    $Prefix = Tag 'DuelPrefix'
    $Port = [int](Tag 'DuelPort')
    Set-DefaultAWSRegion -Region (Meta 'meta-data/placement/region')
    $Booted = Get-Date
    Note "boot on $Instance"
    Report @{ready = $false; phase = 'booting'; players = 0}

    if ((Tag 'DuelMaintenance') -eq '1') {
        Report @{ready = $false; phase = 'maintenance'; players = 0}
        Start-Sleep -Seconds 3600
        Stop-Host 'maintenance hour over'
    }

    # Only a build that admits pilots by ticket may run: there is no unauthenticated fallback.
    try {
        Read-S3Object -BucketName $Bucket -Key "$Prefix/server.json" -File "$Root\server.json" | Out-Null
        $Server = Get-Content -Raw -LiteralPath "$Root\server.json" | ConvertFrom-Json
    } catch { Stop-Host 'no-build' }
    if ($Server.admission -ne 'RangeDuelAdmission' -or -not $Server.version -or -not $Server.files -or -not $Server.executable) { Stop-Host 'no-build' }
    $Capacity = if ($Server.arguments -match '(?:^|\s)-DuelTeams(?:\s|$)') { 4 } else { 2 }

    # A build is a file list over content-addressed blobs. Each blob is checked against its SHA-256 as it arrives, and
    # blobs shared with the previous build are kept, so a new executable is the only download.
    $Build = "$Root\game\$($Server.version)"
    if (-not (Test-Path -LiteralPath "$Build\.complete")) {
        Report @{ready = $false; phase = 'downloading'; players = 0; version = $Server.version}
        Get-ChildItem -LiteralPath "$Root\game" -Directory -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force
        Read-S3Object -BucketName $Bucket -Key "$Prefix/$($Server.files)" -File "$Root\files.json" | Out-Null
        $Files = @((Get-Content -Raw -LiteralPath "$Root\files.json" | ConvertFrom-Json).files.PSObject.Properties)
        [void][IO.Directory]::CreateDirectory("$Root\blobs")
        foreach ($Entry in $Files) {
            $Blob = "$Root\blobs\$($Entry.Value)"
            if (-not (Test-Path -LiteralPath $Blob)) {
                Read-S3Object -BucketName $Bucket -Key "$Prefix/blobs/$($Entry.Value)" -File "$Blob.part" | Out-Null
                if ((Get-FileHash -Algorithm SHA256 -LiteralPath "$Blob.part").Hash -ne $Entry.Value) { throw "blob $($Entry.Value) failed its hash check" }
                Move-Item -LiteralPath "$Blob.part" -Destination $Blob -Force
            }
            $Dest = Join-Path $Build $Entry.Name.Replace('/', '\')
            [void][IO.Directory]::CreateDirectory((Split-Path -Parent $Dest))
            New-Item -ItemType HardLink -Path $Dest -Value $Blob | Out-Null
        }
        $Keep = @($Files | ForEach-Object { $_.Value })
        Get-ChildItem -LiteralPath "$Root\blobs" -File | Where-Object { $Keep -notcontains $_.Name } | Remove-Item -Force
        Set-Content -LiteralPath "$Build\.complete" -Value $Server.version
        Note "assembled build $($Server.version) from $($Files.Count) files"
    }
    $Exe = Join-Path $Build $Server.executable.Replace('/', '\')
    if (-not (Test-Path -LiteralPath $Exe)) { Stop-Host 'no-build' }

    # Client builds expect the desktop media stack and the UE runtime prerequisites, which Windows Server lacks.
    if (-not (Get-WindowsFeature Server-Media-Foundation).Installed) {
        Report @{ready = $false; phase = 'preparing'; players = 0; version = $Server.version}
        if ((Install-WindowsFeature Server-Media-Foundation).RestartNeeded -eq 'Yes') {
            Note 'installed Media Foundation; restarting'
            Restart-Computer -Force
            exit 0
        }
    }
    $Redist = Join-Path $Build 'Engine\Extras\Redist\en-us\vc_redist.x64.exe'
    if ((Test-Path -LiteralPath $Redist) -and -not (Test-Path -LiteralPath "$Root\redist.done")) {
        $Setup = Start-Process -FilePath $Redist -ArgumentList '/install', '/quiet', '/norestart' -Wait -PassThru
        Note "Visual C++ runtime setup exited with $($Setup.ExitCode)"
        if ($Setup.ExitCode -in 0, 1638, 3010) { Set-Content -LiteralPath "$Root\redist.done" -Value $Setup.ExitCode }
    }

    if (-not (Get-NetFirewallRule -DisplayName 'Switchyard duel UDP' -ErrorAction SilentlyContinue)) {
        New-NetFirewallRule -DisplayName 'Switchyard duel UDP' -Direction Inbound -Protocol UDP -LocalPort $Port -Action Allow | Out-Null
    }
    $Key = (Get-SECSecretValue -SecretId (Tag 'DuelSecret')).SecretString

    $Restarts = 0
    $LastActive = Get-Date
    $Players = 0
    $Read = 0L
    $Log = $null
    $IssuedSeen = 0
    $LastIssuedCheck = [DateTime]::MinValue
    $Received = Datagrams
    $Sampled = Get-Date
    while ($true) {
        if (-not $Game -or $Game.HasExited) {
            if ($Game) {
                $Restarts++
                Note "server exited with $($Game.ExitCode); restart $Restarts"
                if ($Restarts -gt 3) { Stop-Host 'server keeps exiting' }
            }
            $Log = "$Root\logs\server-$(Get-Date -Format yyyyMMdd-HHmmss).log"
            $Info = New-Object System.Diagnostics.ProcessStartInfo
            $Info.FileName = $Exe
            $Info.Arguments = "$($Server.arguments) -port=$Port `"-abslog=$Log`""
            $Info.WorkingDirectory = Split-Path -Parent $Exe
            $Info.UseShellExecute = $false
            # The key exists only in the server's environment, never on its command line or on disk.
            $Info.EnvironmentVariables['SWITCHYARD_DUEL_VERIFIER'] = $Key
            $Info.EnvironmentVariables['SWITCHYARD_DUEL_AUDIENCE'] = $Instance
            $Game = [System.Diagnostics.Process]::Start($Info)
            $Players = 0
            $HasSeatReport = $false
            $Read = 0L
            Note "server started ($($Server.version))"
        }

        # Seats: the game's own "Duel players | N" line, else joins and closes on the game net driver.
        if ($Log -and (Test-Path -LiteralPath $Log)) {
            $Stream = [IO.File]::Open($Log, 'Open', 'Read', 'ReadWrite')
            try {
                [void]$Stream.Seek($Read, 'Begin')
                $Reader = New-Object IO.StreamReader $Stream
                while ($null -ne ($Line = $Reader.ReadLine())) {
                    if ($Line -match 'Duel players \| (\d+)') { $Players = [int]$Matches[1]; $HasSeatReport = $true }
                    elseif (!$HasSeatReport -and $Line -match 'LogNet: Join succeeded') { $Players++ }
                    elseif (!$HasSeatReport -and $Line -match 'UNetConnection::Close.*GameNetDriver') { $Players = [Math]::Max(0, $Players - 1) }
                }
                $Read = $Stream.Position
            } finally { $Stream.Dispose() }
        }
        $Now = Get-Date
        $Total = Datagrams
        $Rate = ($Total - $Received) / [Math]::Max(1, ($Now - $Sampled).TotalSeconds)
        $Received = $Total
        $Sampled = $Now
        # Log-based seat counts can miss a leave; live game traffic keeps a match up regardless.
        if ($Players -gt 0 -or $Rate -ge $ActiveDatagramsPerSecond) { $LastActive = $Now }
        if (($Now - $LastIssuedCheck).TotalSeconds -ge 60) {
            $LastIssuedCheck = $Now
            $Held = 0
            $IdleMinutes = if ([int]::TryParse((Tag 'DuelIdleMinutes'), [ref]$Held) -and $Held -ge 5) { [Math]::Min($Held, $HeldMinutesCap) } else { 20 }
            try {
                Read-S3Object -BucketName $Bucket -Key "$Prefix/state/issued.json" -File "$Root\issued.json" | Out-Null
                $Issued = [int](Get-Content -Raw -LiteralPath "$Root\issued.json" | ConvertFrom-Json).time
                if ($Issued -gt $IssuedSeen) { $IssuedSeen = $Issued; $LastActive = $Now }
            } catch { }
            # A newly released build takes over once nobody is playing; the reboot keeps the public address.
            try {
                Read-S3Object -BucketName $Bucket -Key "$Prefix/server.json" -File "$Root\next.json" | Out-Null
                $Next = Get-Content -Raw -LiteralPath "$Root\next.json" | ConvertFrom-Json
                if ($Next.version -and $Next.version -ne $Server.version -and $Players -eq 0 -and $Rate -lt $ActiveDatagramsPerSecond) {
                    Note "switching to build $($Next.version)"
                    Report @{ready = $false; phase = 'updating'; players = 0; version = $Next.version}
                    $Game.Kill()
                    Restart-Computer -Force
                    exit 0
                }
            } catch { }
        }
        Sync-Bookmarks
        $Listening = [bool](Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue)
        Report @{ready = $Listening; phase = 'running'; players = $Players; capacity = $Capacity; version = $Server.version; datagramsPerSecond = [Math]::Round($Rate, 1)}
        if (($Now - $LastActive).TotalMinutes -ge $IdleMinutes) { Stop-Host 'idle' }
        if (($Now - $Booted).TotalHours -ge $LongestHours) { Stop-Host 'uptime cap' }
        Start-Sleep -Seconds $BeatSeconds
    }
} catch {
    Note "host error: $_"
    Stop-Host 'host-error'
}
