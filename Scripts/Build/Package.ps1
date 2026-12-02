[CmdletBinding()]
param(
    [ValidateSet("Development", "Shipping")]
    [string]$Configuration = "Development",
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [string]$ProjectFile,
    [string]$ArchiveDir,
    [string]$Maps = "/Engine/Maps/Entry",
    [switch]$SkipBuild,
    [switch]$SkipCook,
    [switch]$SkipStage,
    [switch]$SkipPak,
    [switch]$Clean,
    [string[]]$ExtraArgs = @()
)

$ErrorActionPreference = "Stop"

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
if (-not $ArchiveDir) {
    $ArchiveDir = Join-Path $RepoRoot "Saved\Package\Win64-$Configuration"
}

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
        $uat = Join-Path $candidate "Engine\Build\BatchFiles\RunUAT.bat"
        if (Test-Path $uat) { return (Resolve-Path $candidate).Path }
    }
    throw "UE 5.8 RunUAT not found. Set UE_5_8_ROOT or pass -EngineRoot. Tried: $($candidates -join ', ')"
}

$EngineRoot = Resolve-EngineRoot -Requested $EngineRoot
$RunUAT = Join-Path $EngineRoot "Engine\Build\BatchFiles\RunUAT.bat"
if (-not (Test-Path $RunUAT)) { throw "RunUAT.bat not found: $RunUAT" }

$binaryDir = Join-Path (Split-Path $ProjectFile) "Binaries\Win64"
$targetReceipts = @(
    (Join-Path $binaryDir "CosmFoundry.target"),
    (Join-Path $binaryDir "CosmFoundry-Win64-Development.target"),
    (Join-Path $binaryDir "CosmFoundry-Win64-Shipping.target")
)
if ($SkipBuild -and -not ($targetReceipts | Where-Object { Test-Path $_ }))
{
    throw "Game target receipt missing: $($targetReceipts -join ', '). Build the CosmFoundry (not Editor) target first, or omit -SkipBuild."
}

New-Item -ItemType Directory -Force -Path $ArchiveDir | Out-Null
$LogDir = Join-Path $RepoRoot "Saved\Logs"
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$Stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$LogPath = Join-Path $LogDir "Package-$Configuration-$Stamp.log"

$uatArgs = @(
    "BuildCookRun",
    "-project=$ProjectFile",
    "-noP4",
    "-nop4",
    "-platform=Win64",
    "-clientconfig=$Configuration",
    "-archivedirectory=$ArchiveDir",
    "-unattended",
    "-utf8output",
    "-NoUBA",
    "-ubtargs=-NoUBA",
    "-pak",
    "-archive"
)

if (-not $SkipBuild) { $uatArgs += "-build" }
if (-not $SkipCook) { $uatArgs += "-cook" } else { $uatArgs += "-skipcook" }
if (-not $SkipStage) { $uatArgs += "-stage" }
if ($SkipPak) { $uatArgs = $uatArgs | Where-Object { $_ -ne "-pak" } }
if ($Clean) { $uatArgs += "-clean" }
if ($Maps) { $uatArgs += "-map=$Maps" }
if ($ExtraArgs.Count -gt 0) { $uatArgs += $ExtraArgs }

Write-Host "CosmFoundry package (BuildCookRun)" -ForegroundColor Cyan
Write-Host "  Engine : $EngineRoot"
Write-Host "  Project: $ProjectFile"
Write-Host "  Config : $Configuration"
Write-Host "  Archive: $ArchiveDir"
Write-Host "  Log    : $LogPath"
Write-Host ""

& $RunUAT @uatArgs 2>&1 | Tee-Object -FilePath $LogPath
$exitCode = $LASTEXITCODE
Copy-Item $LogPath (Join-Path $LogDir "Package-latest.log") -Force -ErrorAction SilentlyContinue

if ($exitCode -ne 0) {
    Write-Host ""
    Write-Host "PACKAGE FAILED (exit $exitCode). See $LogPath" -ForegroundColor Red
    exit $exitCode
}

$errors = Select-String -Path $LogPath -Pattern "error C|error LNK|fatal error|BUILD FAILED|Cook failed" -ErrorAction SilentlyContinue
if ($errors) {
    Write-Host ""
    Write-Host "PACKAGE reported errors despite exit 0. See $LogPath" -ForegroundColor Red
    exit 1
}

$archiveSize = 0
if (Test-Path $ArchiveDir) {
    $archiveSize = (Get-ChildItem $ArchiveDir -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum
}

# UAT stages only Config/*.ini, not the project's star-system JSON. The
# runtime reads CosmSystem.json from ProjectConfigDir(), so copy it into the
# packaged project Config directory as a loose file.
$archiveExe = Get-ChildItem $ArchiveDir -Recurse -Filter "CosmFoundry.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
if ($archiveExe)
{
    $stagedConfigDir = Join-Path $archiveExe.Directory.FullName "CosmFoundry\Config"
    $sourceSystemJson = Join-Path (Split-Path $ProjectFile -Parent) "Config\CosmSystem.json"
    if (Test-Path $sourceSystemJson)
    {
        New-Item -ItemType Directory -Force -Path $stagedConfigDir | Out-Null
        Copy-Item $sourceSystemJson (Join-Path $stagedConfigDir "CosmSystem.json") -Force
    }
}
Write-Host ""
Write-Host ("PACKAGE SUCCEEDED: {0} ({1:N1} MB)" -f $ArchiveDir, ($archiveSize / 1MB)) -ForegroundColor Green
exit 0
