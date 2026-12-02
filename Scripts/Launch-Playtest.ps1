[CmdletBinding()]
param(
    [string]$ExecutablePath,
    [string]$ArgumentLine,
    [switch]$Wait,
    [switch]$PassThru,
    [switch]$Hidden,
    [switch]$Cockpit,
    [ValidatePattern('^[A-Za-z0-9_]*$')][string]$Drop,
    [switch]$ClassicLaserMix,
    [switch]$RequireCanyonBenchmark,
    [switch]$Latest
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Map = '/Game/LocalPlaytests/CanyonNetwork2017'
$Travel = if ($Drop) { "${Map}?Drop=$Drop" } else { $Map }
. (Join-Path $PSScriptRoot 'PlaytestBuilds.ps1')

$Artifacts = Join-Path $Root 'Artifacts'
$InsideRelease = $false
$Parent = [IO.Directory]::GetParent($Root)
if ($Parent -and $Parent.Parent -and $Parent.Parent.Name -eq 'Artifacts' -and
    (Test-Path -LiteralPath (Join-Path $Parent.Parent.Parent.FullName 'MechPrototype.uproject') -PathType Leaf)) {
    $Artifacts = $Parent.Parent.FullName
    $InsideRelease = $true
}
# Former shortcuts can still supply the path to a build that has already been retired.
$PublishedPath = $false
if ($ExecutablePath -and !$Latest) {
    $Requested = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($ExecutablePath)
    $Prefix = $Artifacts + [IO.Path]::DirectorySeparatorChar
    if ($Requested.StartsWith($Prefix, [StringComparison]::OrdinalIgnoreCase) -and
        $Requested.Substring($Prefix.Length) -match '^([^\\]+)\\Windows\\(?:MechPrototype\\Binaries\\Win64\\)?MechPrototype\.exe$') {
        $Tag = $Matches[1]
        $Release = Join-Path $Artifacts $Tag
        if (!(Test-Path -LiteralPath (Join-Path $Release ($Tag + '.partial.zip')))) {
            $PublishedPath = Test-PublicPlaytest $Tag (Read-PlaytestBuild (Join-Path $Release 'Windows'))
        }
    }
}
if ($Latest -or !$ExecutablePath -or $PublishedPath -or $InsideRelease) {
    if ($InsideRelease -or (Test-Path -LiteralPath $Artifacts -PathType Container)) {
        $Build = Update-PublishedPlaytest $Artifacts
    } else {
        # A standalone portable ZIP has its own manifest and executable beside Scripts.
        $Build = Read-PlaytestBuild $Root
        if (!(Test-PlayableBuild $Build)) { $Build = $null }
    }
    if (!$Build) { throw 'There is no complete published Win64 playtest. Package or extract the current build under Artifacts.' }
    $ExecutablePath = $Build.Exe
}
if ($RequireCanyonBenchmark) {
    $Package = (Get-Item -LiteralPath $ExecutablePath).Directory
    if ($Package.Name -eq 'Win64' -and $Package.Parent.Name -eq 'Binaries') { $Package = $Package.Parent.Parent.Parent }
    $Check = Read-PlaytestBuild $Package.FullName
    if (!$Check -or ($Check.Info.canyonBenchmarkVersion -as [int]) -lt 1) {
        throw 'This build does not include the Canyon benchmark.'
    }
}
if ($Cockpit -or $Drop) { $ArgumentLine = "$Travel -SkipHangar $ArgumentLine".TrimEnd() }
if ($ClassicLaserMix) { $ArgumentLine = "$ArgumentLine -ClassicLaserMix".Trim() }
if ($Hidden -and $ArgumentLine -match '(?i)(?:^|\s)-RangeMenuMusic(?:\s|$)' -and $ArgumentLine -notmatch '(?i)(?:^|\s)-DeterministicAudio(?:\s|$)') {
    $ArgumentLine += ' -AllowAudio -AudioMixer -DeterministicAudio'
}
$Exe = (Resolve-Path -LiteralPath $ExecutablePath).Path
if ([IO.Path]::GetFileName($Exe) -ine 'MechPrototype.exe') { throw 'Choose a MechPrototype.exe playtest.' }
$WorkingDirectory = Split-Path -Parent $Exe
& (Join-Path $PSScriptRoot 'Wait-GameFirewall.ps1') -ExecutablePath $Exe
$Start = @{FilePath=$Exe; WorkingDirectory=$WorkingDirectory; Wait=[bool]$Wait; PassThru=[bool]$PassThru}
if ($ArgumentLine) { $Start.ArgumentList = $ArgumentLine }
if ($Hidden) { $Start.WindowStyle = 'Hidden' }
Start-Process @Start
