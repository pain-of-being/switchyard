[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$ExecutablePath,
    [ValidateRange(1, 300)][int]$TimeoutSeconds = 60
)

$ErrorActionPreference = 'Stop'
if ($env:OS -ne 'Windows_NT') { return }
$ConfigPath = Join-Path $env:ProgramFiles 'MechPrototypeFirewall\config.json'
# Other developers do not need the optional, machine-local firewall helper.
if (!(Test-Path -LiteralPath $ConfigPath)) { return }
$Config = Get-Content -LiteralPath $ConfigPath -Raw | ConvertFrom-Json
$ProjectScope = if ($Config.GameProjectRoot) { $Config.GameProjectRoot } else { $Config.ProjectRoot }
$WatchedRoot = [IO.Path]::GetFullPath($ProjectScope).TrimEnd('\')
$Exe = (Resolve-Path -LiteralPath $ExecutablePath).Path
if ([IO.Path]::GetFileName($Exe) -ine 'MechPrototype.exe') { return }
$InScope = $Exe.StartsWith($WatchedRoot + '\', [StringComparison]::OrdinalIgnoreCase)
if (!$InScope -and $Config.TemporaryBuildRoot -and $Config.TemporaryBuildPrefix) {
    $TempRoot = [IO.Path]::GetFullPath($Config.TemporaryBuildRoot).TrimEnd('\')
    if ($Exe.StartsWith($TempRoot + '\', [StringComparison]::OrdinalIgnoreCase)) {
        $FirstFolder = $Exe.Substring($TempRoot.Length + 1).Split('\')[0]
        $InScope = $FirstFolder.StartsWith($Config.TemporaryBuildPrefix, [StringComparison]::OrdinalIgnoreCase) -and
            $FirstFolder.Length -gt $Config.TemporaryBuildPrefix.Length
    }
}
if (!$InScope) { throw "The firewall helper does not cover this build location: $Exe. Register the agent build folder before launching; do not skip the firewall check." }
if (!$Exe.EndsWith('\Binaries\Win64\MechPrototype.exe', [StringComparison]::OrdinalIgnoreCase)) {
    $Exe = Join-Path (Split-Path -Parent $Exe) 'MechPrototype\Binaries\Win64\MechPrototype.exe'
}
if (!(Test-Path -LiteralPath $Exe -PathType Leaf)) { throw "Cannot find the game's runtime executable: $Exe" }

$Hasher = [Security.Cryptography.SHA256]::Create()
try { $Digest = [BitConverter]::ToString($Hasher.ComputeHash([Text.Encoding]::UTF8.GetBytes($Exe.ToLowerInvariant()))).Replace('-', '').Substring(0, 24) }
finally { $Hasher.Dispose() }
$RuleNames = @(('MechPrototype-Dev-' + $Digest + '-TCP'), ('MechPrototype-Dev-' + $Digest + '-UDP'))
Import-Module NetSecurity
$Timer = [Diagnostics.Stopwatch]::StartNew()
$Announced = $false
do {
    $Rules = @(Get-NetFirewallRule -PolicyStore ActiveStore -Name $RuleNames -ErrorAction SilentlyContinue)
    $Ready = $Rules.Count -eq 2
    foreach ($Rule in $Rules) {
        if ($Rule.Enabled -ne 'True' -or $Rule.Direction -ne 'Inbound' -or $Rule.Action -ne 'Allow' -or
            (([int]$Rule.Profile -band 6) -ne 6) -or $Rule.EnforcementStatus -notcontains 'Enforced') {
            $Ready = $false
            break
        }
        $App = $Rule | Get-NetFirewallApplicationFilter
        $Port = $Rule | Get-NetFirewallPortFilter
        if ($App.Program -ine $Exe -or $Rule.Name -notlike ('*-' + $Port.Protocol)) { $Ready = $false; break }
    }
    if ($Ready) {
        # A prompt-created deny rule can briefly coexist with the new allow rules.
        $Blocks = @(Get-NetFirewallApplicationFilter -PolicyStore ActiveStore -Program $Exe |
            Get-NetFirewallRule | Where-Object {
                $_.Enabled -eq 'True' -and $_.Direction -eq 'Inbound' -and
                $_.Action -eq 'Block' -and ([int]$_.Profile -band 6)
            })
        if (!$Blocks.Count) { return }
    }
    if (!$Announced) { Write-Host 'Waiting for this build''s firewall exceptions before launch...'; $Announced = $true }
    if ($Timer.Elapsed.TotalSeconds -ge $TimeoutSeconds) {
        throw "Firewall exceptions are not ready for $Exe. The game was not started. Check the 'MechPrototype Development Firewall' scheduled task."
    }
    Start-Sleep -Milliseconds 250
} while ($true)
