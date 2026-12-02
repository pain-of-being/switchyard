[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ExecutablePath,
    [string]$OutputDirectory = [IO.Path]::GetTempPath()
)

$ErrorActionPreference = 'Stop'
$Game = (Resolve-Path -LiteralPath $ExecutablePath).Path
$Proof = Join-Path $OutputDirectory ('RendererRecovery-' + [guid]::NewGuid().ToString('N').Substring(0, 10))
$Profile = Join-Path $Proof 'User'
$Config = Join-Path $Profile 'Saved\Config\Windows'
$Ini = Join-Path $Config 'GameUserSettings.ini'
$Marker = Join-Path $Profile 'Saved\DX12Startup.pending'
$Launcher = Join-Path $PSScriptRoot 'Launch-Playtest.ps1'
[void][IO.Directory]::CreateDirectory($Config)
@'
[/Script/Engine.GameUserSettings]
Version=5

[D3DRHIPreference]
PreferredRHI=dx12
PreferredFeatureLevel=sm6

[Switchyard.Verification]
UnrelatedPreference=preserved
'@ | Set-Content -LiteralPath $Ini -Encoding ASCII

function Invoke-StartupCheck([string]$Name, [string]$Api, [string]$Model, [string]$Flags, [string]$UserDir = $Profile) {
    $Log = Join-Path $Proof "$Name.log"
    $ArgsLine = '/Game/LocalPlaytests/CanyonNetwork2017 -SkipHangar -seconds=2 -unattended -RenderOffScreen -nosound -windowed -ResX=960 -ResY=540 "-userdir={0}" "-abslog={1}" {2}' -f $UserDir, $Log, $Flags
    $Run = & $Launcher -ExecutablePath $Game -ArgumentLine $ArgsLine -Wait -PassThru -Hidden
    if ($Run.ExitCode -ne 0) { throw "$Name exited with $($Run.ExitCode). See $Log" }
    $Text = Get-Content -Raw -LiteralPath $Log
    foreach ($Expected in @("RHI $Api with Feature Level $Model is supported and will be used",
            ('shaderplatform="PCD3D_{0}"' -f $Model), 'LoadMap(/Game/LocalPlaytests/CanyonNetwork2017)',
            'Switchyard range started')) {
        if (!$Text.Contains($Expected)) { throw "$Name missing '$Expected'. See $Log" }
    }
    Write-Host "$Name reached Canyon on $Api / $Model"
    return $Text
}

function Assert-Preference([string]$Rhi, [string]$Model, [string]$SettingsFile = $Ini) {
    $Lines = Get-Content -LiteralPath $SettingsFile
    $ExpectedLines = @("PreferredRHI=$Rhi", "PreferredFeatureLevel=$Model")
    if ($SettingsFile -eq $Ini) { $ExpectedLines += 'UnrelatedPreference=preserved' }
    foreach ($Expected in $ExpectedLines) {
        if ($Lines -notcontains $Expected) { throw "Missing '$Expected' in $SettingsFile" }
    }
}

$Completed = 'Canyon renderer startup complete after gameplay viewport draw'
$Recovered = 'Canyon recovered an interrupted DX12 startup'

$Fresh = Join-Path $Proof 'Fresh'
$FreshBoot = Invoke-StartupCheck 'FreshNormal' D3D12 SM6 '' $Fresh
$FreshIni = Join-Path $Fresh 'Saved\Config\Windows\GameUserSettings.ini'
if (!$FreshBoot.Contains('Using Default RHI: D3D12') -or !$FreshBoot.Contains($Completed) -or
    (Test-Path -LiteralPath (Join-Path $Fresh 'Saved\DX12Startup.pending')) -or
    ((Test-Path -LiteralPath $FreshIni) -and (Select-String -LiteralPath $FreshIni -Pattern '^(PreferredRHI|PreferredFeatureLevel)=' -Quiet))) {
    throw "A fresh default boot did not complete with its renderer preference unset. See $Proof"
}

# A first boot can leave only the pre-RHI marker. No GameUserSettings.ini or settings version exists yet.
$FirstCrash = Join-Path $Proof 'InterruptedFresh'
$FirstSaved = Join-Path $FirstCrash 'Saved'
$FirstMarker = Join-Path $FirstSaved 'DX12Startup.pending'
$FirstIni = Join-Path $FirstSaved 'Config\Windows\GameUserSettings.ini'
[void][IO.Directory]::CreateDirectory($FirstSaved)
[IO.File]::WriteAllBytes($FirstMarker, [byte[]]@())
$FirstRecovery = Invoke-StartupCheck 'RecoverFirstBoot' D3D11 SM5 '' $FirstCrash
if (!$FirstRecovery.Contains($Recovered) -or !$FirstRecovery.Contains($Completed) -or (Test-Path -LiteralPath $FirstMarker)) {
    throw "An interrupted first boot failed to recover on DX11. See $Proof"
}
Assert-Preference dx11 sm5 $FirstIni
$FirstRestart = Invoke-StartupCheck 'RestartAfterFirstRecovery' D3D11 SM5 '' $FirstCrash
if (!$FirstRestart.Contains('Using Preferred RHI: D3D11') -or $FirstRestart.Contains($Recovered)) {
    throw "DX11 recovery did not survive a second launch. See $Proof"
}
Assert-Preference dx11 sm5 $FirstIni

$Clean = Invoke-StartupCheck 'Normal' D3D12 SM6 ''
if (!$Clean.Contains($Completed) -or (Test-Path -LiteralPath $Marker)) { throw "A completed boot left recovery armed. See $Proof" }
Assert-Preference dx12 sm6

# An exclusive handle has the same sharing semantics as another process starting with this profile.
$Sibling = [IO.File]::Open($Marker, [IO.FileMode]::CreateNew, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
try {
    $Concurrent = Invoke-StartupCheck 'LiveSibling' D3D12 SM6 ''
    if (!$Concurrent.Contains('Canyon renderer startup already in progress for this profile')) { throw "Live sibling missed. See $Proof" }
    Assert-Preference dx12 sm6
} finally {
    $Sibling.Dispose()
}

# The closed, surviving marker now reproduces an interruption before any gameplay viewport drew.
$Forced = Invoke-StartupCheck 'ExplicitDX11' D3D11 SM5 '-d3d11 -sm5'
if ($Forced.Contains($Recovered) -or !(Test-Path -LiteralPath $Marker)) { throw "An explicit override consumed recovery. See $Proof" }
Assert-Preference dx12 sm6

$Safe = Invoke-StartupCheck 'Recover' D3D11 SM5 ''
if (!$Safe.Contains($Recovered) -or !$Safe.Contains($Completed) -or (Test-Path -LiteralPath $Marker)) {
    throw "The safe launch did not finish recovery. See $Proof"
}
Assert-Preference dx11 sm5
$Restart = Invoke-StartupCheck 'Restart' D3D11 SM5 ''
if ($Restart.Contains($Recovered)) { throw "Recovery repeated on the next launch. See $Proof" }
Assert-Preference dx11 sm5
Write-Output "Renderer recovery PASSED. Logs in $Proof"
