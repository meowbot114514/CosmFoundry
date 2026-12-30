[CmdletBinding()]
param(
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [string]$ProjectFile
)

$ErrorActionPreference = "Stop"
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
        $editor = Join-Path $candidate "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
        if (Test-Path $editor) { return (Resolve-Path $candidate).Path }
    }
    throw "UE 5.8 editor not found. Set UE_5_8_ROOT or pass -EngineRoot."
}

$EngineRoot = Resolve-EngineRoot -Requested $EngineRoot
$EditorCmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$LogDir = Join-Path $RepoRoot "Saved\Logs"
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$Stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$LogPath = Join-Path $LogDir "AutoTransferSmoke-$Stamp.log"
$ConsoleLogPath = Join-Path $LogDir "AutoTransferSmoke-$Stamp.console.log"

$args = @(
    $ProjectFile,
    "-CosmStream",
    "-game",
    "-nullrhi",
    "-unattended",
    "-nop4",
    "-NoSound",
    "-NoSplash",
    "-ForceLogFlush",
    "-abslog=$LogPath",
    "-CosmAutoTransferSmoke"
)

Write-Host "CosmFoundry auto-transfer smoke" -ForegroundColor Cyan
Write-Host "  Project: $ProjectFile"
Write-Host "  Log    : $LogPath"
Write-Host ""

& (Join-Path $PSScriptRoot "StartTestMonitors.ps1") -SavedDir (Join-Path (Split-Path $ProjectFile -Parent) "Saved")
& $EditorCmd @args 2>&1 | Tee-Object -FilePath $ConsoleLogPath
$exitCode = $LASTEXITCODE

if (-not (Test-Path $LogPath) -and (Test-Path $ConsoleLogPath)) {
    Copy-Item $ConsoleLogPath $LogPath -Force
}

$pass = Select-String -Path $LogPath -Pattern "CosmSmoke: AutoTransfer PASS" -ErrorAction SilentlyContinue
$fail = Select-String -Path $LogPath -Pattern "CosmSmoke: AutoTransfer FAIL" -ErrorAction SilentlyContinue

if ($exitCode -ne 0 -or -not $pass -or $fail) {
    Write-Host ""
    Write-Host "AUTO-TRANSFER SMOKE FAILED (exit $exitCode). See $LogPath" -ForegroundColor Red
    if (Test-Path $LogPath) {
        Get-Content $LogPath -Tail 40 | ForEach-Object { Write-Host $_ -ForegroundColor DarkGray }
    }
    exit 1
}

Copy-Item $LogPath (Join-Path $LogDir "AutoTransferSmoke-latest.log") -Force -ErrorAction SilentlyContinue
Write-Host ""
Write-Host "AUTO-TRANSFER SMOKE PASSED: $LogPath" -ForegroundColor Green
exit 0
