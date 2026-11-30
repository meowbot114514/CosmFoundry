[CmdletBinding()]
param(
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [string]$ProjectFile,
    [string]$TestFilter = "CosmFoundry"
)

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path
if (-not $ProjectFile) { $ProjectFile = Join-Path $RepoRoot "CosmFoundry.uproject" }

$buildScript = Join-Path $RepoRoot "Scripts\Build\Build.ps1"
$testScript = Join-Path $RepoRoot "Scripts\Test\RunTests.ps1"

Write-Host "=== CosmFoundry CI: build ===" -ForegroundColor Cyan
& $buildScript -ProjectFile $ProjectFile -EngineRoot $EngineRoot -Configuration Development -Target CosmFoundryEditor
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host ""
Write-Host "=== CosmFoundry CI: tests ===" -ForegroundColor Cyan
& $testScript -ProjectFile $ProjectFile -EngineRoot $EngineRoot -TestFilter $TestFilter
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host ""
Write-Host "=== CosmFoundry CI: PASSED ===" -ForegroundColor Green
exit 0
