[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ExecutablePath,
    [string]$SM5OnlyExecutablePath,
    [string]$OutputDirectory = [IO.Path]::GetTempPath(),
    [ValidatePattern('^[0-9]+x[0-9]+$')][string]$ExpectedPrimaryResolution,
    [ValidateSet('All', 'Display', 'Renderer')][string]$Suite = 'All',
    [ValidateSet('DX11', 'DX12SM6', 'DX12SM5', 'Vulkan')][string]$FreshDefault = 'DX12SM6',
    [ValidateSet('All', 'Fresh', 'StaleDX12', 'DX11', 'Vulkan', 'OlderAdapter', 'NoD3D12', 'SM5TargetList', 'MissingSM6')][string]$RendererCase = 'All'
)

$ErrorActionPreference = 'Stop'
$Game = (Resolve-Path -LiteralPath $ExecutablePath).Path
$Proof = Join-Path $OutputDirectory ('VideoSettings-' + [guid]::NewGuid().ToString('N').Substring(0, 10))
$Renderers = @{
    DX11    = @{ Name = 'DirectX 11 (SM5)'; Rhi = 'D3D11';  Shader = 'PCD3D_SM5';  Api = 'dx11';   Level = 'sm5' }
    DX12SM5 = @{ Name = 'DirectX 12 (SM5)'; Rhi = 'D3D12';  Shader = 'PCD3D_SM5';  Api = 'dx12';   Level = 'sm5' }
    DX12SM6 = @{ Name = 'DirectX 12 (SM6)'; Rhi = 'D3D12';  Shader = 'PCD3D_SM6';  Api = 'dx12';   Level = 'sm6' }
    Vulkan  = @{ Name = 'Vulkan (SM5)';     Rhi = 'Vulkan'; Shader = 'VULKAN_SM5'; Api = 'vulkan'; Level = 'sm5' }
}

function Get-VideoBinaryHash([string]$Path) {
    $Stream = [IO.File]::OpenRead($Path)
    $Sha = [Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($Sha.ComputeHash($Stream)) }
    finally { $Stream.Dispose(); $Sha.Dispose() }
}

# The old-data control must really lack SM6 while running the same game code.
$LegacyGame = $null
if ($Suite -ne 'Display' -and $RendererCase -in @('All', 'MissingSM6') -and $SM5OnlyExecutablePath) {
    $LegacyGame = (Resolve-Path -LiteralPath $SM5OnlyExecutablePath).Path
    $ControlRoot = Split-Path -Parent $LegacyGame
    $Native = 'MechPrototype\Binaries\Win64\MechPrototype.exe'
    $SourceHash = Get-VideoBinaryHash (Join-Path (Split-Path -Parent $Game) $Native)
    $ControlHash = Get-VideoBinaryHash (Join-Path $ControlRoot $Native)
    if ($ControlHash -ne $SourceHash) { throw 'The SM5-only control has a different game executable.' }
    $Ufs = Join-Path $ControlRoot 'Manifest_UFSFiles_Win64.txt'
    if (!(Select-String -LiteralPath $Ufs -Pattern 'Engine[/\\]GlobalShaderCache-PCD3D_SM5\.bin' -Quiet) -or
        (Select-String -LiteralPath $Ufs -Pattern 'GlobalShaderCache-PCD3D_SM6\.bin|ShaderArchive-Global-PCD3D_SM6' -Quiet)) {
        throw "Expected staged SM5 shaders and no staged SM6 shaders in $Ufs"
    }
} elseif ($Suite -ne 'Display' -and $RendererCase -eq 'MissingSM6') {
    throw 'MissingSM6 requires -SM5OnlyExecutablePath pointing to the same game binary packaged with SM5-only data.'
}

function New-VideoProfile([string]$Name, [string]$SavedRenderer) {
    $Profile = Join-Path (Join-Path $Proof $Name) 'User'
    $Config = Join-Path $Profile 'Saved\Config\Windows'
    [void][IO.Directory]::CreateDirectory($Config)
    $Ini = @'
[/Script/Engine.GameUserSettings]
Version=5
FullscreenMode=2
LastConfirmedFullscreenMode=2
ResolutionSizeX=1280
ResolutionSizeY=720
LastUserConfirmedResolutionSizeX=1280
LastUserConfirmedResolutionSizeY=720

[Switchyard.Verification]
UnrelatedPreference=preserved

[Switchyard.TimberWolf.Loadout]
Version=1
EngineType=CXL
EngineRating=375
WeaponGroups=2

[Switchyard.View]
CockpitVerticalFov=67
'@
    if ($SavedRenderer) {
        $Saved = $Renderers[$SavedRenderer]
        $Ini += "`r`n`r`n[D3DRHIPreference]`r`nPreferredRHI=$($Saved.Api)`r`nPreferredFeatureLevel=$($Saved.Level)"
    }
    Set-Content -LiteralPath (Join-Path $Config 'GameUserSettings.ini') -Value $Ini -Encoding ASCII
    return $Profile
}

function Read-VideoSetting([string]$Profile, [string]$Section, [string]$Key) {
    $InSection = $false
    foreach ($Line in [IO.File]::ReadAllLines((Join-Path $Profile 'Saved\Config\Windows\GameUserSettings.ini'))) {
        $Line = $Line.Trim()
        if ($Line.StartsWith('[')) { $InSection = $Line -eq "[$Section]" }
        elseif ($InSection -and $Line.StartsWith("$Key=", [StringComparison]::OrdinalIgnoreCase)) {
            return $Line.Substring($Key.Length + 1)
        }
    }
}

function Assert-RendererPreference([string]$Profile, [string]$Expected) {
    $Api = Read-VideoSetting $Profile 'D3DRHIPreference' 'PreferredRHI'
    $Level = Read-VideoSetting $Profile 'D3DRHIPreference' 'PreferredFeatureLevel'
    $Saved = if ($Expected) { $Renderers[$Expected] } else { @{ Api = $null; Level = $null } }
    if ($Api -ne $Saved.Api -or $Level -ne $Saved.Level) {
        throw "Saved renderer is '$Api/$Level', expected '$($Saved.Api)/$($Saved.Level)'. See $Profile"
    }
}

function Invoke-VideoPhase([string]$Profile, [string]$Name, [string]$Options, [string]$GamePath = $Game) {
    $Folder = Split-Path -Parent $Profile
    $Log = Join-Path $Folder "$Name.log"
    $Shots = Join-Path $Folder 'Screenshots'
    [void][IO.Directory]::CreateDirectory($Shots)
    $Line = '/Game/LocalPlaytests/CanyonNetwork2017 -RangeSmoke -RangeVideoSettings -nosound -NoScreenMessages "-userdir={0}" "-abslog={1}" "-RangeShots={2}" {3}' -f $Profile, $Log, $Shots, $Options
    $Run = & (Join-Path $PSScriptRoot 'Launch-Playtest.ps1') -ExecutablePath $GamePath -ArgumentLine $Line -PassThru -Wait
    if ($Run.ExitCode -ne 0 -or !(Test-Path -LiteralPath $Log) -or
        !(Select-String -LiteralPath $Log -SimpleMatch 'Range smoke PASSED' -Quiet)) {
        throw "Video phase '$Name' failed (exit $($Run.ExitCode)). See $Log"
    }
    if ((Read-VideoSetting $Profile 'Switchyard.Verification' 'UnrelatedPreference') -ne 'preserved' -or
        (Read-VideoSetting $Profile 'Switchyard.TimberWolf.Loadout' 'Version') -ne '1' -or
        (Read-VideoSetting $Profile 'Switchyard.TimberWolf.Loadout' 'EngineType') -ne 'CXL' -or
        (Read-VideoSetting $Profile 'Switchyard.TimberWolf.Loadout' 'EngineRating') -ne '375' -or
        (Read-VideoSetting $Profile 'Switchyard.TimberWolf.Loadout' 'WeaponGroups') -ne '2') {
        throw "Video phase '$Name' changed an unrelated preference or the saved Timber Wolf fit. See $Profile"
    }
    return $Log
}

if ($Suite -in @('All', 'Display')) {
    # Keep the original physical-window checks, including timed Revert, viewport resize and FOV.
    $Profile = New-VideoProfile 'Display' ''
    Add-Content -LiteralPath (Join-Path $Profile 'Saved\Config\Windows\GameUserSettings.ini') -Value @'

[ScalabilityGroups]
sg.ResolutionQuality=55
sg.ShadowQuality=0
sg.TextureQuality=1
'@
    $SetLog = Invoke-VideoPhase $Profile 'Set' '-CanyonMaxGraphics'
    $Name = (Get-Content -LiteralPath (Join-Path $Profile 'Saved\KeptRenderer.txt') -Raw).Trim()
    $Key = @($Renderers.Keys | Where-Object { $Renderers[$_].Name -eq $Name })
    if ($Key.Count -ne 1) { throw "Unknown renderer from the menu: '$Name'. See $SetLog" }
    Assert-RendererPreference $Profile $Key[0]
    $Reload = Invoke-VideoPhase $Profile 'Reload' '-VideoReload'
    $Expected = $Renderers[$Key[0]]
    if (!(Select-String -LiteralPath $Reload -SimpleMatch "Using Preferred RHI: $($Expected.Rhi)" -Quiet) -or
        (Select-String -LiteralPath $Reload -Pattern 'Using Forced (?:RHI|Feature Level)' -Quiet)) {
        throw "The second start did not choose the saved renderer $Name by itself. See $Reload"
    }
    if ($ExpectedPrimaryResolution) {
        foreach ($Log in @($SetLog, $Reload)) {
            if (!(Select-String -LiteralPath $Log -Pattern "resolution: ${ExpectedPrimaryResolution}, work area:.*\[PRIMARY\]" -Quiet)) {
                throw "Expected a $ExpectedPrimaryResolution physical desktop. See $Log"
            }
        }
    }
    Write-Host "PASS display controls, confirmed window, $Name cold restart (exit 0). $Reload"
}

function Test-RendererPhase([string]$Profile, [string]$Phase, [string]$ExpectedActive,
                            [string]$ExpectedSaved, [string]$Extra = '', [switch]$Forced, [string]$GamePath = $Game) {
    $Options = "-RenderOffScreen -windowed -ResX=1280 -ResY=720 -unattended -VideoExpectRenderer=$ExpectedActive $Extra"
    $Log = Invoke-VideoPhase $Profile $Phase $Options $GamePath
    $Live = $Renderers[$ExpectedActive]
    if (!(Select-String -LiteralPath $Log -SimpleMatch "Video renderer | active $($Live.Rhi) | shader $($Live.Shader)" -Quiet)) {
        throw "The live API and shader platform did not match $ExpectedActive. See $Log"
    }
    $HasForcedApi = Select-String -LiteralPath $Log -SimpleMatch 'Using Forced RHI:' -Quiet
    $HasForcedLevel = Select-String -LiteralPath $Log -SimpleMatch 'Using Forced Feature Level' -Quiet
    if ($HasForcedApi -ne [bool]$Forced -or $HasForcedLevel -ne [bool]$Forced) {
        throw "Unexpected renderer override state for $Phase. See $Log"
    }
    Assert-RendererPreference $Profile $ExpectedSaved
    if ([float](Read-VideoSetting $Profile 'Switchyard.View' 'CockpitVerticalFov') -ne 67) {
        throw "The video menu or launch override changed the saved cockpit FOV. See $Profile"
    }
    $SavedLabel = if ($ExpectedSaved) { $ExpectedSaved } else { '(unset)' }
    Write-Host "PASS $Phase | $($Live.Rhi) / $($Live.Shader) | saved $SavedLabel | exit 0 | $Log"
}

if ($Suite -in @('All', 'Renderer')) {
    foreach ($Case in @('Fresh', 'StaleDX12', 'DX11', 'Vulkan', 'OlderAdapter', 'NoD3D12', 'SM5TargetList', 'MissingSM6')) {
        if ($RendererCase -ne 'All' -and $Case -ne $RendererCase) { continue }
        switch ($Case) {
            'Fresh' {
                $Profile = New-VideoProfile $Case ''
                Test-RendererPhase $Profile 'ProjectDefault' $FreshDefault '' "-VideoExpectNextRenderer=$FreshDefault"
                # A forced run plus an unrelated Apply must leave a fresh install without a saved choice.
                Test-RendererPhase $Profile 'UnselectedOverride' 'DX11' '' "-d3d11 -sm5 -VideoExpectNextRenderer=$FreshDefault" -Forced
            }
            'StaleDX12' {
                $Profile = New-VideoProfile $Case 'DX12SM5'
                Test-RendererPhase $Profile 'SelectSM6' 'DX12SM5' 'DX12SM6' '-VideoChooseRenderer=DX12SM6'
                Test-RendererPhase $Profile 'Restart' 'DX12SM6' 'DX12SM6'
                Test-RendererPhase $Profile 'ForceSM5' 'DX12SM5' 'DX12SM6' '-d3d12 -sm5' -Forced
                Test-RendererPhase $Profile 'ManualDX11' 'DX11' 'DX12SM6' '-d3d11 -sm5' -Forced
            }
            { $_ -in @('DX11', 'Vulkan') } {
                $Profile = New-VideoProfile $Case 'DX12SM6'
                Test-RendererPhase $Profile 'LeaveModern' 'DX12SM6' $Case "-VideoChooseRenderer=$Case"
                Test-RendererPhase $Profile 'Restart' $Case $Case
            }
            'NoD3D12' {
                $Profile = New-VideoProfile $Case ''
                # Development-only UE adapter rejection. Keep the setting off disk and let UE choose the fallback.
                $Block = '-textconfig -ini:Engine:[SystemSettings]:RHI.BlockIHVD3D12="Intel,NVIDIA,AMD,Qualcomm,Microsoft"'
                Test-RendererPhase $Profile 'AutomaticDX11' 'DX11' '' "$Block -VideoExpectUnavailable=DX12SM6 -VideoExpectNextRenderer=DX11"
                $Log = Join-Path (Split-Path -Parent $Profile) 'AutomaticDX11.log'
                foreach ($Expected in @('Adapter was blocked by RHI.BlockIHVD3D12',
                        'attempting to fall back to RHI D3D12 with Feature Level SM5',
                        'attempting to fall back to RHI D3D11 with Feature Level SM5')) {
                    if (!(Select-String -LiteralPath $Log -SimpleMatch $Expected -Quiet)) { throw "Missing '$Expected'. See $Log" }
                }
                Test-RendererPhase $Profile 'ForcedVulkan' 'Vulkan' '' "$Block -vulkan -sm5 -VideoExpectUnavailable=DX12SM5 -VideoExpectNextRenderer=DX11" -Forced
            }
            { $_ -in @('OlderAdapter', 'SM5TargetList', 'MissingSM6') } {
                if ($Case -eq 'MissingSM6' -and !$LegacyGame) {
                    Write-Host 'SKIP real SM5-only cooked data control (supply -SM5OnlyExecutablePath).'
                    continue
                }
                $GamePath = if ($Case -eq 'MissingSM6') { $LegacyGame } else { $Game }
                $Profile = New-VideoProfile $Case 'DX12SM6'
                $Restriction = if ($Case -eq 'OlderAdapter') {
                    '-ForceDisableSM6'
                } elseif ($Case -eq 'MissingSM6') {
                    # Advertise SM6 on the real old cook. Its missing mounted shader cache must independently exclude it.
                    '-textconfig -ini:Engine:[/Script/WindowsTargetPlatform.WindowsTargetSettings]:+D3D12TargetedShaderFormats=PCD3D_SM6'
                } else {
                    # Apply just the missing format to the cooked engine config for this process.
                    '-textconfig -ini:Engine:[/Script/WindowsTargetPlatform.WindowsTargetSettings]:-D3D12TargetedShaderFormats=PCD3D_SM6'
                }
                if ($Case -in @('OlderAdapter', 'MissingSM6')) {
                    $Fresh = New-VideoProfile "${Case}Fresh" ''
                    $Default = if ($Case -eq 'MissingSM6') {
                        # Only change the old package's default API; its actual target list and mounted SM5 data agree.
                        '-textconfig -ini:Engine:[/Script/WindowsTargetPlatform.WindowsTargetSettings]:DefaultGraphicsRHI=DefaultGraphicsRHI_DX12'
                    } else { $Restriction }
                    Test-RendererPhase $Fresh 'AutomaticSM5' 'DX12SM5' '' "$Default -VideoExpectUnavailable=DX12SM6 -VideoExpectNextRenderer=DX12SM5" -GamePath $GamePath
                    if ($Case -eq 'OlderAdapter') {
                        $Log = Join-Path (Split-Path -Parent $Fresh) 'AutomaticSM5.log'
                        if (!(Select-String -LiteralPath $Log -SimpleMatch 'attempting to fall back to RHI D3D12 with Feature Level SM5' -Quiet)) {
                            throw "The engine did not fall back from SM6 on this adapter. See $Log"
                        }
                    }
                }
                $Limits = "-d3d11 -sm5 -VideoExpectUnavailable=DX12SM6 $Restriction"
                Test-RendererPhase $Profile 'UnrelatedApply' 'DX11' 'DX12SM6' $Limits -Forced -GamePath $GamePath
                Test-RendererPhase $Profile 'SelectLegacy' 'DX11' 'DX12SM5' "$Limits -VideoChooseRenderer=DX12SM5" -Forced -GamePath $GamePath
                Test-RendererPhase $Profile 'Restart' 'DX12SM5' 'DX12SM5' $Restriction -GamePath $GamePath
            }
        }
    }
}
Write-Output "Verified $Suite video settings. $Proof"
