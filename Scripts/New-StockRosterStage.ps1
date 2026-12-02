# Make an independent asset-import destination using the currently built Editor module.
[CmdletBinding()]
param([string]$StageDirectory = (Join-Path $env:TEMP ("sy-stock-roster-" + [Guid]::NewGuid().ToString("N"))))
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$dest = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($StageDirectory)
$comparison = [StringComparison]::OrdinalIgnoreCase
if (($dest.Equals($root, $comparison) -or $dest.StartsWith($root + '\', $comparison)) -and
    !$dest.StartsWith((Join-Path $root 'Saved') + '\', $comparison)) {
    throw 'Use a staging directory outside the project or inside its Saved directory.'
}
if (Test-Path -LiteralPath $dest) { throw "Choose a new staging directory: $dest" }
$sourceBin = Join-Path $root 'Binaries\Win64'
$manifest = Get-Item -LiteralPath (Join-Path $sourceBin 'UnrealEditor.modules')
$dllName = (Get-Content -LiteralPath $manifest.FullName -Raw | ConvertFrom-Json).Modules.MechPrototype
if (!$dllName -or [IO.Path]::GetFileName($dllName) -ne $dllName) { throw "Invalid Editor module in $manifest" }
$dll = Get-Item -LiteralPath (Join-Path $sourceBin $dllName)

$local = Join-Path $dest 'Content\LocalPlaytests'
$bin = Join-Path $dest 'Binaries\Win64'
$null = New-Item -ItemType Directory -Path (Join-Path $local 'StockRoster'), $bin -Force
Copy-Item -LiteralPath (Join-Path $root 'MechPrototype.uproject') -Destination $dest
Copy-Item -LiteralPath (Join-Path $root 'Config') -Destination $dest -Recurse
Copy-Item -LiteralPath $manifest.FullName, $dll.FullName -Destination $bin

# Only StockRoster is written by the batch importer. Keep both of its parent directories private.
function Share-Content($source, $destination, $except) {
    foreach ($entry in Get-ChildItem -LiteralPath $source) {
        if ($entry.Name -eq $except) { continue }
        $target = Join-Path $destination $entry.Name
        if ($entry.PSIsContainer) {
            $null = New-Item -ItemType Junction -Path $target -Target $entry.FullName
        } else {
            Copy-Item -LiteralPath $entry.FullName -Destination $target
        }
    }
}
Share-Content (Join-Path $root 'Content') (Join-Path $dest 'Content') 'LocalPlaytests'
Share-Content (Join-Path $root 'Content\LocalPlaytests') $local 'StockRoster'
Join-Path $dest 'MechPrototype.uproject'
