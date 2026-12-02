[CmdletBinding()]
param(
    [string]$ExecutablePath,
    [switch]$Offscreen
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot

if (!('CanyonBenchmarkDisplay' -as [type])) {
    Add-Type -ReferencedAssemblies System.Windows.Forms, System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Windows.Forms;

public static class CanyonBenchmarkDisplay
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct DisplayMode
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string DeviceName;
        public ushort SpecVersion, DriverVersion, Size, DriverExtra;
        public uint Fields;
        public int PositionX, PositionY;
        public uint Orientation, FixedOutput;
        public short Color, Duplex, YResolution, TTOption, Collate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string FormName;
        public ushort LogPixels;
        public uint BitsPerPixel, Width, Height, DisplayFlags, Frequency;
        public uint ICMMethod, ICMIntent, MediaType, DitherType, Reserved1, Reserved2, PanningWidth, PanningHeight;
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern bool EnumDisplaySettings(string deviceName, int mode, ref DisplayMode settings);

    public static Size PhysicalDesktopSize()
    {
        var primary = Screen.PrimaryScreen;
        var mode = new DisplayMode { Size = (ushort)Marshal.SizeOf(typeof(DisplayMode)) };
        // ENUM_CURRENT_SETTINGS returns physical pixels independently of the PowerShell host's DPI awareness.
        if (primary == null || !EnumDisplaySettings(primary.DeviceName, -1, ref mode) || mode.Width == 0 || mode.Height == 0)
            throw new InvalidOperationException("Windows could not read the primary display's current physical resolution.");
        return new Size((int)mode.Width, (int)mode.Height);
    }
}
'@
}
$Desktop = [CanyonBenchmarkDisplay]::PhysicalDesktopSize()
$WindowMode = if ($Offscreen) { 2 } else { 1 }
$Stamp = [DateTime]::UtcNow.ToString("yyyyMMdd-HHmmssfff'Z'", [CultureInfo]::InvariantCulture)
$RunName = $Stamp + '-' + [Guid]::NewGuid().ToString('N').Substring(0, 8)
$RunPath = Join-Path $Root "Saved\CanyonBenchmarks\$RunName"
try {
    $Run = (New-Item -ItemType Directory -Path $RunPath).FullName
} catch [UnauthorizedAccessException] {
    $RunPath = Join-Path $env:LOCALAPPDATA "MechPrototype\Saved\CanyonBenchmarks\$RunName"
    $Run = (New-Item -ItemType Directory -Path $RunPath).FullName
}
$Log = Join-Path $Run 'CanyonBenchmark.log'
$Profile = Join-Path $Run 'User'
$Config = [IO.Directory]::CreateDirectory((Join-Path $Profile 'Saved\Config\Windows')).FullName
@"
[/Script/Engine.GameUserSettings]
Version=5
FullscreenMode=$WindowMode
LastConfirmedFullscreenMode=$WindowMode
ResolutionSizeX=$($Desktop.Width)
ResolutionSizeY=$($Desktop.Height)
LastUserConfirmedResolutionSizeX=$($Desktop.Width)
LastUserConfirmedResolutionSizeY=$($Desktop.Height)
"@ | Set-Content -LiteralPath (Join-Path $Config 'GameUserSettings.ini') -Encoding ASCII

$Options = @{
    ArgumentLine = '/Game/LocalPlaytests/CanyonNetwork2017 -SkipHangar -CanyonBenchmark -CanyonMaxGraphics -CanyonBenchmarkOutput="{0}" -userdir="{1}" -abslog="{2}"' -f $Run, $Profile, $Log
    Latest = $true
    RequireCanyonBenchmark = $true
    PassThru = $true
    Wait = $true
}
if ($ExecutablePath) { $Options.ExecutablePath = $ExecutablePath }
if ($Offscreen) { $Options.ArgumentLine += ' -RenderOffScreen -windowed' }
$Options.ArgumentLine += " -ForceRes -ResX=$($Desktop.Width) -ResY=$($Desktop.Height)"

Write-Host "Canyon benchmark | Cinematic | $($Desktop.Width) x $($Desktop.Height) desktop"
Write-Host 'The six views take about 90 seconds plus loading. The game closes when finished. Press Escape to cancel.'
Write-Host "Saving this run in $Run"
$Game = & (Join-Path $PSScriptRoot 'Launch-Playtest.ps1') @Options
if (!$Game) { throw "The game did not start. See $Run." }
$Summary = Join-Path $Run 'Summary.csv'
$HasSummary = Test-Path -LiteralPath $Summary -PathType Leaf
$Canceled = $Game.ExitCode -eq 2
if (!$Canceled -and !$HasSummary -and (Test-Path -LiteralPath $Log -PathType Leaf)) {
    # The packaged bootstrap can return zero after the game requests status 2 on Escape.
    $Canceled = Select-String -LiteralPath $Log -Pattern 'Canyon benchmark canceled\.\s*$' -Quiet
}
if ($Canceled) {
    Write-Host "Benchmark canceled. The game log is in $Log"
    exit 2
}
if ($Game.ExitCode -ne 0) { throw "The game exited with code $($Game.ExitCode). See $Log." }

if (!$HasSummary) { throw "The game closed before writing a completed benchmark. See $Log." }
$Rows = @(Import-Csv -LiteralPath $Summary)
if ($Rows.Count -lt 2 -or ($Rows[0].PSObject.Properties.Name -join ',') -ne 'Section,Frames,Seconds,AverageFPS' -or $Rows[-1].Section -cne 'Overall') {
    throw "The benchmark report is incomplete. See $Log."
}
$Requested = "$($Desktop.Width)x$($Desktop.Height)"
$ViewportLine = if (Test-Path -LiteralPath $Log -PathType Leaf) {
    Select-String -LiteralPath $Log -Pattern 'Canyon benchmark \| build .*? \| viewport (\d+x\d+) \|' -List
}
if (!$ViewportLine) { throw "The game log did not confirm the measured viewport. See $Log." }
$Measured = $ViewportLine.Matches[0].Groups[1].Value
if ($Measured -ne $Requested) { throw "The game measured $Measured after requesting $Requested. See $Log for this run." }
$Rows | Format-Table Section, Frames, Seconds, AverageFPS -AutoSize | Out-Host
Write-Host "The overall average was $($Rows[-1].AverageFPS) FPS at $Measured."
Write-Host 'The FPS report and the game log with the GPU, renderer and resolution are in this folder.'
Write-Output $Run
