[CmdletBinding()]
param(
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [switch]$BuildFirst,
    [switch]$StaticRotation
)
$ErrorActionPreference = 'Stop'
$Runner = Join-Path $PSScriptRoot 'RunTests.cmd'
$Extra = @()
if ($EngineRoot) { $Extra += @('-EngineRoot', $EngineRoot) }
if ($BuildFirst) { $Extra += '-BuildFirst' }
& $Runner @Extra -TestFilter CosmFoundry.Planetary+CosmFoundry.Vessel.GearSurface
if ($LASTEXITCODE -ne 0) { throw 'Planetary tests failed' }
$Extra = @($Extra | Where-Object { $_ -ne '-BuildFirst' })
& $Runner @Extra -TestFilter CosmFoundry.Planetary.SurfaceEpoch -Cvar 'cosm.PlanetRotation 0'
if ($LASTEXITCODE -ne 0) { throw 'Static planet query failed' }
$Cases = 'CosmFoundry.Rendered.ObserverAnchor+CosmFoundry.Rendered.RotatingTerrain+CosmFoundry.Flight.Landing.PadStability+CosmFoundry.Flight.Landing.FourLegSupport+CosmFoundry.Flight.Landing.SlopeSupport+CosmFoundry.Rendered.SurfaceHandoff+CosmFoundry.Rendered.SurfaceAudit'
if ($StaticRotation) {
    $Cases = 'CosmFoundry.Rendered.SurfaceHandoff'
    $Extra += @('-Cvar', 'cosm.PlanetRotation 0')
}
& $Runner @Extra -RenderedGame -TestFilter $Cases
if ($LASTEXITCODE -ne 0) { throw 'Surface gameplay tests failed' }
$Log = Join-Path $PSScriptRoot '../../Saved/Logs/RenderedGameplayTests-latest.log'
Select-String -LiteralPath $Log -Pattern 'PQS probe sample=|CosmSurfaceProbe ut=|Observer applied rate|Pad stability:|Gear compression|PQS slope|Handoff [0-9]|G3 GPU|G3 snow|G3 shell|G3 site|G4 ' |
    ForEach-Object { $_.Line }

# Sample one pixel per 8x8 block. For 111 vs 109 km, project near pixels
# onto the far view using the local tangent plane. Diagnostic, not a pixel gate.
Add-Type -AssemblyName System.Drawing
$sites = @{}
foreach ($line in (Get-Content -LiteralPath $Log)) {
    if ($line -match 'G3 site=(\d+) heightM=([-0-9.]+)') {
        $sites[$Matches[1]] = [double]::Parse($Matches[2], [Globalization.CultureInfo]::InvariantCulture) / 1000
    }
}
if ($sites.Count -ne 2) { throw 'Missing surface registration heights' }
$folder = Join-Path $PSScriptRoot '../../Saved/Screenshots/WindowsEditor'
foreach ($pair in '01_111,11_111','02_110,10_110','03_109,09_109','04_100,08_100','05_95,07_95','12_111,16_111','13_109,15_109','01_111,03_109','12_111,13_109') {
    $names = $pair.Split(',')
    $scale = 1.0
    if ($pair -like '*_111,*_109') {
        $heightKm = $sites[$names[0].Substring(0,2)]
        $scale = (109 - $heightKm) / (111 - $heightKm)
    }
    $left = [Drawing.Bitmap]::new((Join-Path $folder "G3_$($names[0])km.png"))
    $right = [Drawing.Bitmap]::new((Join-Path $folder "G3_$($names[1])km.png"))
    try {
        if ($left.Size -ne $right.Size) { throw 'Handoff frame dimensions differ' }
        $err = 0.0
        $samples = 0
        for ($y = 4; $y -lt $left.Height; $y += 8) {
            for ($x = 4; $x -lt $left.Width; $x += 8) {
                $sx = [Math]::Round(($x - $left.Width/2) * $scale + $left.Width/2)
                $sy = [Math]::Round(($y - $left.Height/2) * $scale + $left.Height/2)
                $a = $left.GetPixel($sx, $sy)
                $b = $right.GetPixel($x, $y)
                $err += [Math]::Abs($a.R - $b.R) + [Math]::Abs($a.G - $b.G) + [Math]::Abs($a.B - $b.B)
                ++$samples
            }
        }
        "G3 {0} RGB MAE {1:F3}/255 ({2} samples)" -f $pair, ($err / (3 * $samples)), $samples
    } finally {
        $left.Dispose()
        $right.Dispose()
    }
}
