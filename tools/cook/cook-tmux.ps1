#requires -Version 7.3
# Direct transport for an external Windows coordinator. Arguments remain literal.
$distro = if ($env:COOK_WSL_DISTRO) { $env:COOK_WSL_DISTRO } else { 'Ubuntu-24.04' }
& wsl.exe --distribution $distro --exec tmux @args
exit $LASTEXITCODE
