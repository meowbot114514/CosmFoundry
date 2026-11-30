[CmdletBinding()]
param(
    [string]$TestFilter = "CosmFoundry",
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [string]$ProjectFile,
    [switch]$BuildFirst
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
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
New-Item -ItemType Directory -Force -Path $ReportDir | Out-Null
$Stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$LogPath = Join-Path $LogDir "Tests-$Stamp.log"
$ConsoleLogPath = Join-Path $LogDir "Tests-$Stamp.console.log"

$testArgs = @(
    $ProjectFile,
    "-ExecCmds=Automation RunTests $TestFilter; Quit",
    "-unattended",
    "-nop4",
    "-nullrhi",
    "-NoSound",
    "-NoSplash",
    "-abslog=$LogPath",
    "-TestExit=Automation Test Queue Empty",
    "-ReportExportPath=$ReportDir"
)

Write-Host "CosmFoundry automation tests" -ForegroundColor Cyan
Write-Host "  Filter : $TestFilter"
Write-Host "  Project: $ProjectFile"
Write-Host "  Editor : $EditorCmd"
Write-Host "  Log    : $LogPath"
Write-Host "  Console: $ConsoleLogPath"
Write-Host "  Report : $ReportDir"
Write-Host ""

& $EditorCmd @testArgs 2>&1 | Tee-Object -FilePath $ConsoleLogPath
$exitCode = $LASTEXITCODE

if (-not (Test-Path $LogPath) -and (Test-Path $ConsoleLogPath)) {
    Copy-Item $ConsoleLogPath $LogPath -Force
}

$failures = Select-String -Path $LogPath -Pattern "Result=\{Fail\}|LogAutomationController: Error|TEST COMPLETE\. EXIT CODE: [1-9]" -ErrorAction SilentlyContinue
$success = Select-String -Path $LogPath -Pattern "TEST COMPLETE\. EXIT CODE: 0" -ErrorAction SilentlyContinue
$passedTests = (Select-String -Path $LogPath -Pattern "Test Completed\. Result=\{Success\}" -ErrorAction SilentlyContinue | Measure-Object).Count

if ($exitCode -ne 0 -or $failures -or -not $success) {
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

Copy-Item $LogPath (Join-Path $LogDir "Tests-latest.log") -Force -ErrorAction SilentlyContinue
Copy-Item $ConsoleLogPath (Join-Path $LogDir "Tests-latest.console.log") -Force -ErrorAction SilentlyContinue
Write-Host ""
Write-Host "TESTS PASSED: $passedTests test(s), $LogPath" -ForegroundColor Green
exit 0
