#requires -Version 7.3
# PowerShell entry point; all agents and tmux run inside one WSL distro.
$ErrorActionPreference = 'Stop'
$distro = if ($env:COOK_WSL_DISTRO) { $env:COOK_WSL_DISTRO } else { 'Ubuntu-24.04' }
$installed = ((& wsl.exe --list --quiet 2>$null) -join "`n").Replace([string][char]0, '')
if ($installed -notmatch ('(?m)^\s*' + [regex]::Escape($distro) + '\s*$')) {
    Write-Error 'Ubuntu setup is pending. Restart Windows, then run cook-setup in PowerShell.'
    exit 1
}
if ($PWD.Provider.Name -ne 'FileSystem') { throw 'Run cook from a project directory.' }
& wsl.exe --distribution $distro --cd $PWD.ProviderPath --exec bash -lc 'exec "$HOME/.local/bin/cook" "$@"' cook @args
exit $LASTEXITCODE
