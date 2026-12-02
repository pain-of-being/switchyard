#requires -Version 7.3
$ErrorActionPreference = 'Stop'
$distro = if ($env:COOK_WSL_DISTRO) { $env:COOK_WSL_DISTRO } else { 'Ubuntu-24.04' }
$package = Split-Path -Parent $PSScriptRoot
$bootstrap = Join-Path $package 'setup-ubuntu.sh'
if (-not (Test-Path -LiteralPath $bootstrap)) { $bootstrap = Join-Path $PSScriptRoot 'setup-ubuntu.sh' }
if (-not (Test-Path -LiteralPath $bootstrap)) { throw 'Cannot locate the Ubuntu setup package.' }

$installed = ((& wsl.exe --list --quiet 2>$null) -join "`n").Replace([string][char]0, '')
if ($installed -notmatch ('(?m)^\s*' + [regex]::Escape($distro) + '\s*$')) {
    Write-Host 'Installing Ubuntu. This requires the pending Windows restart to have completed.'
    & wsl.exe --install --distribution $distro --no-launch --web-download
    if ($LASTEXITCODE -ne 0) { throw 'Ubuntu installation did not finish. Check the WSL message above.' }
}
Write-Host 'If Ubuntu asks, choose your Linux username and password. Type exit when its shell opens.'
& wsl.exe --distribution $distro
if ($LASTEXITCODE -ne 0) { throw 'Ubuntu could not start. Restart Windows if WSL was just enabled.' }
$uid = (& wsl.exe --distribution $distro --exec id -u).Trim()
if ($uid -eq '0') { throw 'Ubuntu is still using root. Complete its normal first-run user setup before continuing.' }
$linuxPath = (& wsl.exe --distribution $distro --exec wslpath -u $bootstrap).Trim()
if ($LASTEXITCODE -ne 0) { throw 'Could not resolve the Ubuntu setup path.' }
& wsl.exe --distribution $distro --exec bash $linuxPath
if ($LASTEXITCODE -ne 0) { throw 'Ubuntu tool setup is incomplete. Review the last error and rerun cook-setup.' }
$terminalPath = Join-Path $env:LOCALAPPDATA 'Packages\Microsoft.WindowsTerminal_8wekyb3d8bbwe\LocalState\settings.json'
if (Test-Path -LiteralPath $terminalPath) {
    $terminal = Get-Content -LiteralPath $terminalPath -Raw | ConvertFrom-Json -AsHashtable
    $terminal.defaultProfile = '{b246c117-33b3-4c9d-a406-b60f14968530}'
    $terminal | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath $terminalPath -Encoding utf8NoBOM
}
Write-Host 'Ubuntu tools installed. Sign into Codex and Claude in Ubuntu before using Cook.'
