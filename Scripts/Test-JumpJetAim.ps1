[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Shots,
    [ValidateRange(30, 1000)][int]$Fps = 240
)

$ErrorActionPreference = 'Stop'
$Frame = 1.0 / $Fps
$Previous = $null
$Transitions = 0
$QuietFrames = 0
$PeakAngle = 0.
$PeakSpeed = 0.
foreach ($Sight in Import-Csv -LiteralPath (Join-Path $Shots 'sights.csv')) {
    $Powered = [int]$Sight.jets -eq 1 -and [int]$Sight.ground -eq 0 -and [double]$Sight.vz -gt 0
    $Right = [double]$Sight.arm_right_deg
    $Up = [double]$Sight.arm_up_deg
    if ([Math]::Abs($Right - [double]$Sight.torso_right_deg) -gt .00001 -or
        [Math]::Abs($Up - [double]$Sight.torso_up_deg) -gt .00001) {
        throw "The two sights disagree on the jump offset at $($Sight.t) s."
    }
    if (!$Powered) {
        if ([Math]::Abs($Right) -gt .00001 -or [Math]::Abs($Up) -gt .00001) {
            throw "The sight is still deflected after cutting thrust at $($Sight.t) s."
        }
        $QuietFrames++
        $Previous = $null
        continue
    }
    $PeakAngle = [Math]::Max($PeakAngle, [Math]::Sqrt($Right * $Right + $Up * $Up))
    if ($Previous) {
        $Dt = [double]$Sight.t - [double]$Previous.t
        if ([Math]::Abs($Dt - $Frame) -gt .01 * $Frame) { throw "Unexpected capture interval $Dt s." }
        $Dx = $Right - [double]$Previous.arm_right_deg
        $Dy = $Up - [double]$Previous.arm_up_deg
        if ($Dx * $Dx + $Dy * $Dy -lt 1e-12) {
            throw "The firing sight stayed still across two powered frames at $($Sight.t) s."
        }
        $Transitions++
        $PeakSpeed = [Math]::Max($PeakSpeed, [Math]::Sqrt($Dx * $Dx + $Dy * $Dy) / $Dt)
    }
    $Previous = $Sight
}
if ($Transitions -lt 10 -or $QuietFrames -lt 2) { throw 'Missing powered ascent or jet-cut samples.' }
# This fixture uses the Victor. The 3.3125 chassis scalar is tuned to a 0.828125-degree sight radius.
if ($PeakAngle -lt .15 -or $PeakAngle -gt .830) { throw "Unexpected powered reticle travel of $PeakAngle degrees." }
if ($PeakSpeed -gt 18.) { throw "Powered reticle moved at $PeakSpeed degrees per second." }

# Reconstruct each torso beam from its measured plate contact and the raw torso axis.
function Get-TorsoBeamOffset($Row) {
    $X = [double]$Row.torso_x
    $Y = [double]$Row.torso_y
    $Z = [double]$Row.torso_z
    $Dx = [double]$Row.hit_x - [double]$Row.eye_x
    $Dy = [double]$Row.hit_y - [double]$Row.eye_y
    $Dz = [double]$Row.hit_z - [double]$Row.eye_z
    $Horizontal = [Math]::Sqrt($X * $X + $Y * $Y)
    $Forward = $Dx * $X + $Dy * $Y + $Dz * $Z
    $Right = ($Dy * $X - $Dx * $Y) / $Horizontal
    $Up = $Dz * $Horizontal - ($Dx * $X + $Dy * $Y) * $Z / $Horizontal
    return @(($Right / $Forward), ($Up / $Forward))
}

$Rows = @(Import-Csv -LiteralPath (Join-Path $Shots 'shots.csv'))
$BurnOffsets = @{}
$MaxSeparation = 0.
foreach ($Row in $Rows) {
    $Dx = [double]$Row.hit_u - [double]$Row.ret_u
    $Dy = [double]$Row.hit_v - [double]$Row.ret_v
    $Separation = [Math]::Sqrt($Dx * $Dx + $Dy * $Dy)
    if ($Row.kind -eq 'MixedBeam' -and [int]$Row.jets -eq 1 -and [double]$Row.vz_cm_s -gt 0) {
        $Offset = Get-TorsoBeamOffset $Row
        if (!$BurnOffsets.ContainsKey($Row.mount)) {
            if ($Separation -gt .5) { throw "Mount $($Row.mount) missed the sight at ignition." }
            $BurnOffsets[$Row.mount] = $Offset
        }
        $Start = $BurnOffsets[$Row.mount]
        if ([Math]::Abs($Offset[0] - $Start[0]) -gt .00002 -or [Math]::Abs($Offset[1] - $Start[1]) -gt .00002) {
            throw "Mount $($Row.mount) changed its angular offset during the powered burn."
        }
        $MaxSeparation = [Math]::Max($MaxSeparation, $Separation)
    } elseif ($Separation -gt .5) {
        throw "The $($Row.kind) impact at $($Row.t) s missed the firing sight by more than half a pixel."
    }
}
$Bolt = @($Rows | Where-Object { $_.kind -eq 'PPC' -and [int]$_.receipt -eq 1 })
if ($Bolt.Count -ne 1) { throw 'Expected one PPC impact.' }
$Release = $Bolt[0]
$Beams = @($Rows | Where-Object { $_.kind -eq 'MixedBeam' })
$Overlap = @($Beams | Where-Object { $_.t -eq $Release.t -and [int]$_.jets -eq 1 } | Select-Object -ExpandProperty mount -Unique)
$Cut = @($Beams | Where-Object { [int]$_.jets -eq 0 -and [double]$_.vz_cm_s -gt 0 } | Select-Object -ExpandProperty mount -Unique)
if ($Overlap.Count -ne 2 -or $Cut.Count -ne 2) { throw 'Both lasers must burn through PPC release and the upward coast.' }
if ($BurnOffsets.Count -ne 2 -or $MaxSeparation -lt 2.) { throw 'Missing two steady burns under a visibly shaking sight.' }
Write-Output ("Jump aim passed at {0} Hz. Peak deflection {1:N3} degrees, peak speed {2:N1} deg/s, separation from the held burns {3:N1} px. The PPC hit its release ray." -f $Fps, $PeakAngle, $PeakSpeed, $MaxSeparation)
