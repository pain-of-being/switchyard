# Shared by the checkout launcher and the Win64 publisher.
function Read-PlaytestBuild([string]$Windows) {
    $Manifest = Get-Item -LiteralPath (Join-Path $Windows 'BuildManifest.json') -ErrorAction SilentlyContinue
    if (!$Manifest) { return }
    try { $Info = Get-Content -LiteralPath $Manifest.FullName -Raw | ConvertFrom-Json } catch { return }
    if ($Info.playableMap -notmatch '^/Game/[A-Za-z0-9_/]+$') { return }
    $Time = [DateTimeOffset]::MinValue
    $Dated = [DateTimeOffset]::TryParse([string]$Info.createdUtc, [CultureInfo]::InvariantCulture,
        [Globalization.DateTimeStyles]::AssumeUniversal, [ref]$Time)
    [pscustomobject]@{
        Windows = $Manifest.DirectoryName
        Exe = Join-Path $Manifest.DirectoryName 'MechPrototype.exe'
        Info = $Info
        Dated = $Dated
        Built = if ($Dated) { $Time.UtcDateTime } else { $Manifest.LastWriteTimeUtc }
    }
}

function Test-PublicPlaytest([string]$Tag, $Build) {
    return ($Build -and ($Build.Info.playtestChannel -eq 'main' -or
        (!$Build.Info.playtestChannel -and $Tag -like 'Switchyard-*')))
}

function Test-PlayableBuild($Build) {
    if (!$Build -or !(Test-Path -LiteralPath $Build.Exe -PathType Leaf)) { return $false }
    $Game = Join-Path $Build.Windows 'MechPrototype'
    if (!(Get-ChildItem -LiteralPath (Join-Path $Game 'Binaries\Win64') -Filter 'MechPrototype*.exe' -File -ErrorAction SilentlyContinue)) { return $false }
    $Containers = @(Get-ChildItem -LiteralPath (Join-Path $Game 'Content\Paks') -File -ErrorAction SilentlyContinue)
    $Indexes = @($Containers | Where-Object Extension -eq '.utoc')
    if ($Indexes -or $Containers.Extension -contains '.ucas') {
        foreach ($Index in $Indexes) {
            if (!(Test-Path -LiteralPath ([IO.Path]::ChangeExtension($Index.FullName, '.ucas')) -PathType Leaf)) { return $false }
        }
        return [bool]($Indexes | Where-Object BaseName -ne 'global')
    }
    return ($Containers.Extension -contains '.pak' -or
        (Test-Path -LiteralPath (Join-Path $Game ('Content/' + $Build.Info.playableMap.Substring(6) + '.umap')) -PathType Leaf))
}

function Remove-PlaytestLaunchers([string]$Windows) {
    # Retire just the entry points. Keep pilot saves, configuration and diagnostic output.
    foreach ($Subdir in '.', 'Scripts', 'MechPrototype', 'MechPrototype\Binaries', 'MechPrototype\Binaries\Win64') {
        $Dir = Get-Item -LiteralPath (Join-Path $Windows $Subdir) -ErrorAction SilentlyContinue
        if ($Dir -and ($Dir.Attributes -band [IO.FileAttributes]::ReparsePoint)) { return }
    }
    $Files = @('MechPrototype.exe', 'Scripts\Launch-Playtest.ps1', 'Scripts\Benchmark-Canyon.cmd', 'Scripts\Benchmark-Canyon.ps1')
    $Native = Get-ChildItem -LiteralPath (Join-Path $Windows 'MechPrototype\Binaries\Win64') -Filter 'MechPrototype*.exe' -File -ErrorAction SilentlyContinue
    foreach ($Path in (@($Files | ForEach-Object { Join-Path $Windows $_ }) + @($Native | ForEach-Object { $_.FullName }))) {
        if (![IO.File]::Exists($Path)) { continue }
        try { [IO.File]::Delete($Path) }
        catch [IO.IOException] { Write-Warning "Windows is still using $Path. Cleanup will retry on the next launch." }
        catch [UnauthorizedAccessException] { Write-Warning "Windows could not retire $Path. Cleanup will retry on the next launch." }
    }
}

function Update-PublishedPlaytest([string]$Artifacts) {
    $Builds = @(foreach ($Folder in (Get-ChildItem -LiteralPath $Artifacts -Directory -ErrorAction SilentlyContinue)) {
        if (Test-Path -LiteralPath (Join-Path $Folder.FullName ($Folder.Name + '.partial.zip'))) { continue }
        $Windows = Get-Item -LiteralPath (Join-Path $Folder.FullName 'Windows') -ErrorAction SilentlyContinue
        if (!$Windows -or (($Folder.Attributes -bor $Windows.Attributes) -band [IO.FileAttributes]::ReparsePoint)) { continue }
        $Build = Read-PlaytestBuild $Windows.FullName
        if (Test-PublicPlaytest $Folder.Name $Build) { $Build }
    })
    # Build time survives extraction. A legacy, undated manifest cannot outrank a dated release.
    $Ordered = @($Builds | Sort-Object Dated, Built, Windows -Descending)
    for ($i = 0; $i -lt $Ordered.Count; $i++) {
        if (Test-PlayableBuild $Ordered[$i]) { break }
    }
    if ($i -eq $Ordered.Count) { return }
    $Current = $Ordered[$i]
    $PilotIni = 'MechPrototype\Saved\Config\Windows\GameUserSettings.ini'
    $Destination = Join-Path $Current.Windows $PilotIni
    $Release = [IO.Directory]::GetParent($Current.Windows)
    $HasCurrentZip = [IO.File]::Exists((Join-Path $Release.FullName ($Release.Name + '.zip')))
    for ($i++; $i -lt $Ordered.Count; $i++) {
        $Earlier = $Ordered[$i].Windows
        $Previous = Join-Path $Earlier $PilotIni
        if (![IO.File]::Exists($Destination) -and [IO.File]::Exists($Previous)) {
            [void][IO.Directory]::CreateDirectory((Split-Path -Parent $Destination))
            try { [IO.File]::Copy($Previous, $Destination, $false) }
            catch [IO.IOException] { if (![IO.File]::Exists($Destination)) { throw } }
        }
        Remove-PlaytestLaunchers $Earlier
        if ($HasCurrentZip) {
            $Old = [IO.Directory]::GetParent($Earlier)
            $OldZip = Join-Path $Old.FullName ($Old.Name + '.zip')
            if ([IO.File]::Exists($OldZip)) {
                try { [IO.File]::Delete($OldZip) }
                catch [IO.IOException] { Write-Warning "The previous playtest ZIP is in use: $OldZip" }
                catch [UnauthorizedAccessException] { Write-Warning "Windows could not retire the previous playtest ZIP: $OldZip" }
            }
        }
    }
    return $Current
}
