[CmdletBinding()]
param(
    [string]$Target = "CosmFoundryEditor",
    [ValidateSet("Win64")]
    [string]$Platform = "Win64",
    [ValidateSet("Debug", "DebugGame", "Development", "Shipping")]
    [string]$Configuration = "Development",
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [string]$ProjectFile,
    [switch]$Clean,
    [switch]$UseUBA
)

$ErrorActionPreference = "Stop"

# UnrealBuildTool uses `git status` for adaptive non-unity builds. Make the
# Git for Windows installation visible even when the shell PATH was not
# refreshed after installation.
$gitCmdDir = "C:\Program Files\Git\cmd"
if (Test-Path (Join-Path $gitCmdDir "git.exe")) {
    $env:Path = "$gitCmdDir;$env:Path"
}

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path
if (-not $ProjectFile) {
    $ProjectFile = Join-Path $RepoRoot "CosmFoundry.uproject"
}
$ProjectFile = (Resolve-Path $ProjectFile).Path

function Resolve-EngineRoot {
    param([string]$Requested)
    $candidates = @()
    if ($Requested) { $candidates += $Requested }
    if ($env:UE_5_8_ROOT) { $candidates += $env:UE_5_8_ROOT }
    $candidates += @(
        "E:\UE\UE_5.8",
        "C:\Program Files\Epic Games\UE_5.8",
        "D:\UE\UE_5.8"
    )
    foreach ($candidate in $candidates) {
        $bat = Join-Path $candidate "Engine\Build\BatchFiles\Build.bat"
        if (Test-Path $bat) { return (Resolve-Path $candidate).Path }
    }
    throw "UE 5.8 not found. Set UE_5_8_ROOT or pass -EngineRoot. Tried: $($candidates -join ', ')"
}

$EngineRoot = Resolve-EngineRoot -Requested $EngineRoot
$BuildBat = Join-Path $EngineRoot "Engine\Build\BatchFiles\Build.bat"
if (-not (Test-Path $BuildBat)) { throw "Build.bat not found: $BuildBat" }

$LogDir = Join-Path $RepoRoot "Saved\Logs"
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$Stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$LogPath = Join-Path $LogDir "Build-$Target-$Configuration-$Stamp.log"

if ($Clean) {
    Write-Host "Cleaning project build output..." -ForegroundColor Yellow
    $projectDirs = @(
        (Join-Path $RepoRoot "Binaries"),
        (Join-Path $RepoRoot "Intermediate")
    )
    foreach ($dir in $projectDirs) {
        if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
    }
    Get-ChildItem (Join-Path $RepoRoot "Plugins") -Directory -ErrorAction SilentlyContinue | ForEach-Object {
        foreach ($name in @("Binaries", "Intermediate")) {
            $dir = Join-Path $_.FullName $name
            if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
        }
    }
}

$buildArgs = @(
    $Target,
    $Platform,
    $Configuration,
    "-project=$ProjectFile",
    "-DisableLiveCoding"
)
if (-not $UseUBA) { $buildArgs += "-NoUBA" }

Write-Host "CosmFoundry build" -ForegroundColor Cyan
Write-Host "  Engine : $EngineRoot"
Write-Host "  Project: $ProjectFile"
Write-Host "  Target : $Target $Platform $Configuration"
Write-Host "  Log    : $LogPath"
Write-Host ""

& $BuildBat @buildArgs 2>&1 | Tee-Object -FilePath $LogPath
$exitCode = $LASTEXITCODE
Copy-Item $LogPath (Join-Path $LogDir "Build-latest.log") -Force -ErrorAction SilentlyContinue

if ($exitCode -ne 0) {
    Write-Host ""
    Write-Host "BUILD FAILED (exit $exitCode). See $LogPath" -ForegroundColor Red
    exit $exitCode
}

$errors = Select-String -Path $LogPath -Pattern "error C|error LNK|fatal error" -ErrorAction SilentlyContinue
if ($errors) {
    Write-Host ""
    Write-Host "BUILD reported errors despite exit 0. See $LogPath" -ForegroundColor Red
    exit 1
}

Write-Host ""
Write-Host "BUILD SUCCEEDED: $LogPath" -ForegroundColor Green
exit 0
