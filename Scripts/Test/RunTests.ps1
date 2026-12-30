[CmdletBinding()]
param(
    [string]$TestFilter = "CosmFoundry",
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [string]$ProjectFile,
    [switch]$BuildFirst,
    [switch]$Game,
    [switch]$RenderedGame,
    [string]$ModsDir,
    [string]$RoundTripSlot,
    [switch]$Surface,
    [string]$LoadSlot,
    [string]$Cvar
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
    throw "UE 5.8 editor not found. Set UE_5_8_ROOT or pass -EngineRoot. Tried: $($candidates -join ', ')"
}

$EngineRoot = Resolve-EngineRoot -Requested $EngineRoot
$EditorCmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

if ($BuildFirst) {
    $buildScript = Join-Path $ScriptDir "..\Build\Build.ps1"
    & $buildScript -ProjectFile $ProjectFile -EngineRoot $EngineRoot
    if ($LASTEXITCODE -ne 0) {
        Write-Host "Build failed; tests not started." -ForegroundColor Red
        exit $LASTEXITCODE
    }
}

$LogDir = Join-Path $RepoRoot "Saved\Logs"
$ReportDir = Join-Path $RepoRoot "Saved\TestReports"
$RunName = "Tests"
if ($RenderedGame) {
    $RunName = "RenderedGameplayTests"
    $ReportDir = Join-Path $ReportDir "RenderedGameplay"
} elseif ($Game) {
    $RunName = "GameplayTests"
    $ReportDir = Join-Path $ReportDir "Gameplay"
}
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
New-Item -ItemType Directory -Force -Path $ReportDir | Out-Null
$Stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$LogPath = Join-Path $LogDir "$RunName-$Stamp.log"
$ConsoleLogPath = Join-Path $LogDir "$RunName-$Stamp.console.log"

$testArgs = @(
    $ProjectFile,
    "-CosmStream",
    "-ExecCmds=$(if ($Cvar) { "$Cvar, " })Automation RunTests $TestFilter; Quit",
    "-unattended",
    "-nop4",
    "-NoSound",
    "-NoSplash",
    "-abslog=$LogPath",
    "-TestExit=Automation Test Queue Empty",
    "-ReportExportPath=$ReportDir"
)
if ($Game -or $RenderedGame) {
    $testArgs += @("-game", "-Deterministic", "-FPS=60")
}
if ($RenderedGame) {
    $testArgs += @("-RenderOffscreen", "-Windowed", "-ResX=1280", "-ResY=720")
} else {
    $testArgs += "-nullrhi"
}
if ($ModsDir) {
    $testArgs += "-CosmModsDir=$((Resolve-Path -LiteralPath $ModsDir).Path)"
}
if ($TestFilter -match "CosmFoundry\.(Monitor|Persistence)") { $testArgs += "-CosmStockMissions" }
if ($RoundTripSlot) {
    $testArgs += "-CosmRoundTripSlot=$RoundTripSlot"
}
if ($Surface) {
    $testArgs += "-CosmSurface"
}
if ($LoadSlot) {
    $testArgs += "-CosmLoadSlot=$LoadSlot"
}

Write-Host "CosmFoundry automation tests" -ForegroundColor Cyan
Write-Host "  Filter : $TestFilter"
Write-Host "  Project: $ProjectFile"
Write-Host "  Editor : $EditorCmd"
Write-Host "  Log    : $LogPath"
Write-Host "  Console: $ConsoleLogPath"
Write-Host "  Report : $ReportDir"
Write-Host ""

& (Join-Path $PSScriptRoot "StartTestMonitors.ps1") -SavedDir (Join-Path (Split-Path $ProjectFile -Parent) "Saved")
& $EditorCmd @testArgs 2>&1 | Tee-Object -FilePath $ConsoleLogPath
$exitCode = $LASTEXITCODE

# A startup failure can leave neither file, even when the process returns 0.
# Preserve the console fallback for runs that printed a complete report there.
$engineLog = Get-Item -LiteralPath $LogPath -ErrorAction SilentlyContinue
if (-not $engineLog -or $engineLog.Length -eq 0) {
    Write-Host "Unreal Editor produced no UE log (exit code $exitCode). Expected $LogPath" -ForegroundColor Yellow
    $consoleLog = Get-Item -LiteralPath $ConsoleLogPath -ErrorAction SilentlyContinue
    if (-not $consoleLog -or $consoleLog.Length -eq 0) {
        Write-Host "TESTS FAILED: no automation output. Console: $ConsoleLogPath" -ForegroundColor Red
        if ($exitCode -ne 0) { exit $exitCode }
        exit 1
    }
    Write-Host "Checking console output at $ConsoleLogPath"
    Copy-Item -LiteralPath $ConsoleLogPath -Destination $LogPath -Force
}

$failures = Select-String -LiteralPath $LogPath -Pattern "Result=\{Fail\}|LogAutomationController: Error|TEST COMPLETE\. EXIT CODE: [1-9]"
$success = Select-String -LiteralPath $LogPath -Pattern "TEST COMPLETE\. EXIT CODE: 0"
$passedTests = (Select-String -LiteralPath $LogPath -Pattern "Test Completed\. Result=\{Success\}" | Measure-Object).Count

if ($exitCode -ne 0 -or $failures -or -not $success -or $passedTests -eq 0) {
    Write-Host ""
    Write-Host "TESTS FAILED or did not complete (exit $exitCode). See $LogPath" -ForegroundColor Red
    if ($failures) {
        $failures | Select-Object -First 20 | ForEach-Object { Write-Host "  $($_.Line.Trim())" -ForegroundColor Red }
    }
    if (Test-Path $LogPath) {
        Write-Host "--- tail ---" -ForegroundColor DarkGray
        Get-Content $LogPath -Tail 30 | ForEach-Object { Write-Host $_ -ForegroundColor DarkGray }
    } elseif (Test-Path $ConsoleLogPath) {
        Write-Host "--- console tail ---" -ForegroundColor DarkGray
        Get-Content $ConsoleLogPath -Tail 30 | ForEach-Object { Write-Host $_ -ForegroundColor DarkGray }
    }
    exit 1
}

Copy-Item $LogPath (Join-Path $LogDir "$RunName-latest.log") -Force -ErrorAction SilentlyContinue
Copy-Item $ConsoleLogPath (Join-Path $LogDir "$RunName-latest.console.log") -Force -ErrorAction SilentlyContinue
Write-Host ""
Write-Host "TESTS PASSED: $passedTests test(s), $LogPath" -ForegroundColor Green
exit 0
