[CmdletBinding()]
param(
    [string]$RepoRoot
)

$ErrorActionPreference = "Stop"

if (-not $RepoRoot) {
    $ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
    $RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path
}
$RepoRoot = (Resolve-Path $RepoRoot).Path
& (Join-Path $PSScriptRoot '..\Test\StartTestMonitors.ps1') -SavedDir (Join-Path $RepoRoot 'Saved')
$ModulesRoot = Join-Path $RepoRoot "Docs\Modules"
$IndexPath = Join-Path $ModulesRoot "README.md"

if (-not (Test-Path $ModulesRoot)) {
    Write-Host "MODULE DOCS FAILED: missing $ModulesRoot" -ForegroundColor Red
    exit 1
}
if (-not (Test-Path $IndexPath)) {
    Write-Host "MODULE DOCS FAILED: missing $IndexPath" -ForegroundColor Red
    exit 1
}

$RequiredFiles = @(
    "REQUIREMENTS.md",
    "DESIGN.md",
    "TASKS.md",
    "TESTS.md",
    "STATUS.md"
)

$ExpectedModules = @(
    "01_CoreFramework",
    "02_PlanetTerrain",
    "03_PartSystem",
    "04_AssemblySystem",
    "05_PhysicsSimulation",
    "06_ResourceSystem",
    "07_FlightControl",
    "08_AgentEvaluation",
    "09_SignalSystem"
)

$Index = Get-Content $IndexPath -Raw
$Errors = New-Object System.Collections.Generic.List[string]

foreach ($Module in $ExpectedModules) {
    $ModuleDir = Join-Path $ModulesRoot $Module
    if (-not (Test-Path $ModuleDir)) {
        $Errors.Add("missing module directory: $Module")
        continue
    }
    if ($Index -notmatch [regex]::Escape("$Module/REQUIREMENTS.md")) {
        $Errors.Add("module index does not link to $Module/REQUIREMENTS.md")
    }
    foreach ($File in $RequiredFiles) {
        $Path = Join-Path $ModuleDir $File
        if (-not (Test-Path $Path)) {
            $Errors.Add("missing doc: $Module/$File")
            continue
        }
        $Info = Get-Item $Path
        if ($Info.Length -lt 200) {
            $Errors.Add("doc looks empty: $Module/$File ($($Info.Length) bytes)")
        }
        $Head = Get-Content $Path -TotalCount 1
        if ($Head -notmatch '^#\s+\S') {
            $Errors.Add("doc has no top-level heading: $Module/$File")
        }
    }
}

$ActualDirs = Get-ChildItem $ModulesRoot -Directory | Select-Object -ExpandProperty Name
foreach ($Dir in $ActualDirs) {
    if ($ExpectedModules -notcontains $Dir) {
        $Errors.Add("unexpected module directory (add it to Test-ModuleDocs.ps1): $Dir")
    }
}

if ($Errors.Count -gt 0) {
    Write-Host "MODULE DOCS FAILED:" -ForegroundColor Red
    $Errors | ForEach-Object { Write-Host "  $_" -ForegroundColor Red }
    exit 1
}

Write-Host "MODULE DOCS OK: $($ExpectedModules.Count) modules x $($RequiredFiles.Count) docs" -ForegroundColor Green
exit 0
