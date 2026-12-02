[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Log,
    [Parameter(Mandatory)][string]$Shots
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$Lines = Get-Content -LiteralPath $Log

foreach ($Scene in 'Spawn', 'Target') {
    foreach ($Pair in 'ERLarge', 'ERMedium') {
        $Name = "$Scene-$Pair"
        $Paths = @{}
        foreach ($Line in $Lines) {
            if ($Line -match "Beam sides \| $Name \| mount \d+ Muzzle_(LA|RA)_\S+ .* \| path(.+)$") {
                $Paths[$Matches[1]] = $Matches[2]
            }
        }
        $Lit = [Drawing.Bitmap]::new((Join-Path $Shots "Beams-$Name.png"))
        try {
            $Clear = [Drawing.Bitmap]::new((Join-Path $Shots "Clear-$Name.png"))
            try {
                if ($Lit.Size -ne $Clear.Size) { throw "$Name has different clear and firing viewport sizes." }
                $Channel = if ($Pair -eq 'ERLarge') { 'B' } else { 'G' }
                $Scale = $Lit.Height / 900.0
                foreach ($Arm in 'LA', 'RA') {
                    if (!$Paths.ContainsKey($Arm)) { throw "Missing $Name projected path for $Arm." }
                    # Use the middle of each arm's own trace, above the HUD and before the beams converge.
                    $Points = @(foreach ($Match in [regex]::Matches($Paths[$Arm], ' ([\d.]+):(-?[\d.]+),(-?[\d.]+),')) {
                        $M = [double]$Match.Groups[1].Value
                        if ($M -ge 20 -and $M -le 80) {
                            [PSCustomObject]@{ X=[double]$Match.Groups[2].Value; Y=[double]$Match.Groups[3].Value }
                        }
                    })
                    if ($Points.Count -lt 2) { throw "$Name $Arm has no measurable stretch from 20 to 80 metres." }
                    $Near = $Points[0]
                    $Dx = $Points[-1].X - $Near.X
                    $Dy = $Points[-1].Y - $Near.Y
                    $Length = [Math]::Sqrt($Dx * $Dx + $Dy * $Dy)
                    if ($Length -lt 20 * $Scale) { throw "$Name $Arm has too little projected length." }
                    $Visible = 0
                    for ($I = 0; $I -lt 17; $I++) {
                        $X = $Near.X + $Dx * $I / 16.0
                        $Y = $Near.Y + $Dy * $I / 16.0
                        # Count pixels that gained beam colour relative to the same pose before firing.
                        $Bright = 0
                        for ($Offset = -7; $Offset -le 7; $Offset++) {
                            $Px = [int][Math]::Round($X - $Dy / $Length * $Offset * $Scale)
                            $Py = [int][Math]::Round($Y + $Dx / $Length * $Offset * $Scale)
                            if ($Px -lt 0 -or $Py -lt 0 -or $Px -ge $Lit.Width -or $Py -ge $Lit.Height) { continue }
                            $Gain = [int]$Lit.GetPixel($Px, $Py).$Channel - [int]$Clear.GetPixel($Px, $Py).$Channel
                            if ($Gain -ge 42) { $Bright++ }
                        }
                        if ($Bright -ge 5) { $Visible++ }
                    }
                    if ($Visible -lt 11) { throw "$Name $Arm beam visible at only $Visible/17 image samples." }
                    Write-Output "$Name $Arm beam visible at $Visible/17 image samples."
                }
            } finally { $Clear.Dispose() }
        } finally { $Lit.Dispose() }
    }
}
