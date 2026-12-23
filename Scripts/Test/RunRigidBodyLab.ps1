[CmdletBinding()]
param(
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [switch]$BuildFirst,
    [string]$Station = "all",
    [switch]$Static
)
$ErrorActionPreference = 'Stop'

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir '..\..')).Path
$Runner = Join-Path $ScriptDir 'RunTests.cmd'
$LogDir = Join-Path $RepoRoot 'Saved\Logs'
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$LogPath = Join-Path $LogDir "RigidBodyLab-$Stamp.log"
Set-Content -LiteralPath $LogPath -Value "RigidBodyLab script run $Stamp station=$Station static=$Static" -Encoding UTF8

function Invoke-LabStep {
    param([string]$Label, [string[]]$Arguments)
    Write-Host "== $Label ==" -ForegroundColor Cyan
    Add-Content -LiteralPath $LogPath -Value "== $Label ==" -Encoding UTF8
    & $Runner @Arguments 2>&1 | ForEach-Object {
        $line = $_.ToString()
        Write-Host $line
        Add-Content -LiteralPath $LogPath -Value $line -Encoding UTF8
    }
    if ($LASTEXITCODE -ne 0) {
        $failureCopy = Join-Path $LogDir "RigidBodyLab-failure-$Stamp.log"
        Copy-Item -LiteralPath $LogPath -Destination $failureCopy -Force
        throw "Rigid Body Lab step failed: $Label (see $failureCopy)"
    }
}

$Common = @()
if ($EngineRoot) { $Common += @('-EngineRoot', $EngineRoot) }
$CoreArgs = @($Common)
if ($BuildFirst) { $CoreArgs += '-BuildFirst' }
$CoreArgs += @('-TestFilter', 'CosmFoundry.Vessel+CosmFoundry.Contact+CosmFoundry.Multibody+CosmFoundry.Damage')
Invoke-LabStep -Label 'pure core tests (Vessel/Contact/Multibody/Damage)' -Arguments $CoreArgs

if ($Static) {
    Write-Host "Static mode: core tests passed; rendered RigidBodyLab skipped." -ForegroundColor Green
    Write-Host "Lab log: $LogPath" -ForegroundColor Green
    exit 0
}

$PreviousStation = $env:COSM_RIGID_BODY_LAB_STATION
try {
    $env:COSM_RIGID_BODY_LAB_STATION = $Station
    $RenderedArgs = @($Common) + @('-RenderedGame', '-TestFilter', 'CosmFoundry.Rendered.RigidBodyLab')
    Invoke-LabStep -Label 'rendered Rigid Body Lab stations and screenshots' -Arguments $RenderedArgs
} finally {
    if ($null -eq $PreviousStation) { Remove-Item Env:COSM_RIGID_BODY_LAB_STATION -ErrorAction SilentlyContinue }
    else { $env:COSM_RIGID_BODY_LAB_STATION = $PreviousStation }
}

$ShotDir = Join-Path $RepoRoot 'Saved\Screenshots\RigidBodyLab'
$Shots = @(Get-ChildItem -LiteralPath $ShotDir -Filter '*.png' -ErrorAction SilentlyContinue | Sort-Object Name)
if ($Shots.Count -eq 0) { throw "No lab screenshots found in $ShotDir" }
Write-Host "Screenshots ($($Shots.Count)):" -ForegroundColor Cyan
foreach ($shot in $Shots) {
    $line = "  $($shot.Name)  $($shot.Length) bytes"
    Write-Host $line
    Add-Content -LiteralPath $LogPath -Value $line -Encoding UTF8
}
Write-Host "RIGID BODY LAB PASSED. Log: $LogPath" -ForegroundColor Green
exit 0
