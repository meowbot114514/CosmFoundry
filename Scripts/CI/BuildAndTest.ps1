[CmdletBinding()]
param(
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [string]$ProjectFile,
    [string]$TestFilter = "CosmFoundry",
    [switch]$AllowDirty
)

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path
if (-not $ProjectFile) { $ProjectFile = Join-Path $RepoRoot "CosmFoundry.uproject" }

$gitCmdDir = "C:\Program Files\Git\cmd"
if (Test-Path (Join-Path $gitCmdDir "git.exe")) {
    $env:Path = "$gitCmdDir;$env:Path"
}
$git = "git"

function Assert-CleanGit {
    param([string]$Phase)
    $dirty = & $git -C $RepoRoot status --porcelain
    if ($dirty) {
        Write-Host "Git working tree is dirty at $Phase. Generated files must not be committed." -ForegroundColor Red
        $dirty | Select-Object -First 40 | ForEach-Object { Write-Host "  $_" -ForegroundColor DarkGray }
        exit 1
    }
    $trackedGenerated = & $git -C $RepoRoot ls-files | Where-Object {
        $_ -match '\.(cosmplanet|cosmhydro)$'
    }
    if ($trackedGenerated) {
        Write-Host "Generated planet caches are tracked by Git:" -ForegroundColor Red
        $trackedGenerated | ForEach-Object { Write-Host "  $_" -ForegroundColor DarkGray }
        exit 1
    }
}

if (-not $AllowDirty) {
    Assert-CleanGit -Phase "CI start"
}

$buildScript = Join-Path $RepoRoot "Scripts\Build\Build.ps1"
$testScript = Join-Path $RepoRoot "Scripts\Test\RunTests.ps1"
$docsScript = Join-Path $RepoRoot "Scripts\CI\Test-ModuleDocs.ps1"

Write-Host "=== CosmFoundry CI: module docs ===" -ForegroundColor Cyan
& $docsScript -RepoRoot $RepoRoot
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "=== CosmFoundry CI: build ===" -ForegroundColor Cyan
& $buildScript -ProjectFile $ProjectFile -EngineRoot $EngineRoot -Configuration Development -Target CosmFoundryEditor
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host ""
Write-Host "=== CosmFoundry CI: tests ===" -ForegroundColor Cyan
& $testScript -ProjectFile $ProjectFile -EngineRoot $EngineRoot -TestFilter $TestFilter
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if (-not $AllowDirty) {
    Assert-CleanGit -Phase "CI end"
}

Write-Host ""
Write-Host "=== CosmFoundry CI: PASSED ===" -ForegroundColor Green
exit 0
