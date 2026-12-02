[CmdletBinding()]
param()

# Opens the Cataphract CTF-3D target study in October 2017 Canyon through the ordinary launcher. The main Win64 cook
# includes the study, so the launcher's usual build applies. Inside an extracted build, this opens that build.
$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'Launch-Playtest.ps1') -Latest -Cockpit -ArgumentLine '-CataphractStudy -CanyonMaxGraphics'
