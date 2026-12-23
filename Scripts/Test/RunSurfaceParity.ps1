[CmdletBinding()]
param(
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [switch]$BuildFirst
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
$Cases = 'CosmFoundry.Rendered.ObserverAnchor+CosmFoundry.Rendered.RotatingTerrain+CosmFoundry.Flight.Landing.PadStability+CosmFoundry.Flight.Landing.FourLegSupport+CosmFoundry.Flight.Landing.SlopeSupport+CosmFoundry.Rendered.SurfaceHandoff'
& $Runner @Extra -RenderedGame -TestFilter $Cases
if ($LASTEXITCODE -ne 0) { throw 'Surface gameplay tests failed' }
$Log = Join-Path $PSScriptRoot '../../Saved/Logs/RenderedGameplayTests-latest.log'
Select-String -LiteralPath $Log -Pattern 'PQS probe sample=|CosmSurfaceProbe ut=|Observer applied rate|Pad stability:|Gear compression|PQS slope|Handoff [0-9]' |
    ForEach-Object { $_.Line }

# Same-altitude pairs, sampling one pixel per 8x8 block. Diagnostic only.
Add-Type -AssemblyName System.Drawing
$folder = Join-Path $PSScriptRoot '../../Saved/Screenshots/WindowsEditor'
foreach ($pair in '01_111,11_111','02_110,10_110','03_109,09_109','04_100,08_100','05_95,07_95') {
    $names = $pair.Split(',')
    $left = [Drawing.Bitmap]::new((Join-Path $folder "G3_$($names[0])km.png"))
    $right = [Drawing.Bitmap]::new((Join-Path $folder "G3_$($names[1])km.png"))
    try {
        if ($left.Size -ne $right.Size) { throw 'Handoff frame dimensions differ' }
        $err = 0.0
        $samples = 0
        for ($y = 4; $y -lt $left.Height; $y += 8) {
            for ($x = 4; $x -lt $left.Width; $x += 8) {
                $a = $left.GetPixel($x, $y)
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
