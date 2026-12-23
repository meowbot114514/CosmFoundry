[CmdletBinding()]
param(
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [switch]$BuildFirst
)
$ErrorActionPreference = 'Stop'

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir '..\..')).Path
$Runner = Join-Path $ScriptDir 'RunTests.cmd'
$LogDir = Join-Path $RepoRoot 'Saved\Logs'
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$LogPath = Join-Path $LogDir "RigidBodyRollback-$Stamp.log"
Set-Content -LiteralPath $LogPath -Value "RigidBodyRollback script run $Stamp" -Encoding UTF8

$PadFilter = 'CosmFoundry.Flight.Landing.PadStability+CosmFoundry.Flight.Landing.FourLegSupport'
$DamageFilter = 'CosmFoundry.Flight.Landing.HardContact+CosmFoundry.Flight.Landing.RepeatImpact+CosmFoundry.Flight.LocalFracture+CosmFoundry.Flight.BraceRetainsBranch+CosmFoundry.Flight.FractureFleetRoundTrip+CosmFoundry.Flight.StructuralLoads'
$BaselineFilter = $PadFilter + '+' + $DamageFilter

$Steps = @(
    @{ Label = 'baseline (FixedStep=1, Solver=1, DamageWindow=1)'; Filter = $BaselineFilter; Cvar = ''; Expected = 8 },
    @{ Label = 'rollback FixedStep=0 (PadStability+FourLegSupport)'; Filter = $PadFilter; Cvar = 'cosm.RigidBody.FixedStep 0'; Expected = 2 },
    @{ Label = 'rollback Solver=0 (PadStability+FourLegSupport)'; Filter = $PadFilter; Cvar = 'cosm.RigidBody.Solver 0'; Expected = 2 },
    @{ Label = 'rollback DamageWindow=0 (HardContact+RepeatImpact+LocalFracture+BraceRetainsBranch+FractureFleetRoundTrip+StructuralLoads)'; Filter = $DamageFilter; Cvar = 'cosm.RigidBody.DamageWindow 0'; Expected = 6 }
)

$StepNo = 0
try {
    foreach ($Step in $Steps) {
        $StepNo++
        $Arguments = @('-Game')
        if ($EngineRoot) { $Arguments = @('-EngineRoot', $EngineRoot) + $Arguments }
        if ($BuildFirst -and $StepNo -eq 1) { $Arguments += '-BuildFirst' }
        $Arguments += @('-TestFilter', $Step.Filter)
        if ($Step.Cvar) { $Arguments += @('-Cvar', $Step.Cvar) }

        $Header = "== [$StepNo/$($Steps.Count)] $($Step.Label) =="
        Write-Host $Header -ForegroundColor Cyan
        Add-Content -LiteralPath $LogPath -Value $Header -Encoding UTF8

        $Output = & $Runner @Arguments 2>&1 | ForEach-Object {
            $Line = $_.ToString()
            Add-Content -LiteralPath $LogPath -Value $Line -Encoding UTF8
            $Line
        }
        $ExitCode = $LASTEXITCODE
        $Output | Select-Object -Last 2 | ForEach-Object { Write-Host $_ }

        $Passed = -1
        $PassedLine = $Output | Where-Object { $_ -match 'TESTS PASSED:\s+(\d+) test' } | Select-Object -Last 1
        if ($PassedLine -and $PassedLine -match 'TESTS PASSED:\s+(\d+) test') { $Passed = [int]$Matches[1] }
        $GameplayLogLine = $Output | Where-Object { $_ -match 'GameplayTests-\d+-\d+\.log' } | Select-Object -First 1

        if ($ExitCode -ne 0 -or $Passed -ne $Step.Expected) {
            throw "step failed: $($Step.Label) exit=$ExitCode passed=$Passed expected=$($Step.Expected)"
        }
        $Summary = "[$StepNo/$($Steps.Count)] PASS expected=$($Step.Expected) passed=$Passed cvar='$($Step.Cvar)' latestLog=$($GameplayLogLine -replace '^.*(GameplayTests-\d+-\d+\.log).*$','$1')"
        Write-Host $Summary -ForegroundColor Green
        Add-Content -LiteralPath $LogPath -Value $Summary -Encoding UTF8
    }
} catch {
    $FailureCopy = Join-Path $LogDir "RigidBodyRollback-failure-$Stamp.log"
    Copy-Item -LiteralPath $LogPath -Destination $FailureCopy -Force
    Add-Content -LiteralPath $FailureCopy -Value "FAILED: $($_.Exception.Message)" -Encoding UTF8
    Write-Host "RIGID BODY ROLLBACK FAILED: $($_.Exception.Message)" -ForegroundColor Red
    Write-Host "Failure log: $FailureCopy" -ForegroundColor Red
    exit 1
}

Write-Host "RIGID BODY ROLLBACK PASSED ($($Steps.Count)/$($Steps.Count) matrix rows). Log: $LogPath" -ForegroundColor Green
exit 0
