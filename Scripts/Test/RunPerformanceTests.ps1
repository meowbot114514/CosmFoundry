[CmdletBinding()]
param(
    [string]$Scenario = "all",
    [int]$Iterations = 0,
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [string]$ProjectFile,
    [switch]$BuildFirst,
    [switch]$NoNullRHI,
    [switch]$FullShell,
    [ValidateRange(0,3600)][int]$MeasureSeconds = 0,
    [string]$Baseline,
    [string]$Thresholds,
    [string]$CandidateBaseline,
    [switch]$FailOnWarning,
    [switch]$NoCompare
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path
if (-not $ProjectFile) {
    $ProjectFile = Join-Path $RepoRoot "CosmFoundry.uproject"
}
$ProjectFile = (Resolve-Path $ProjectFile).Path

$projectRoot = Split-Path $ProjectFile -Parent
if (!$Thresholds) { $Thresholds = Join-Path $ScriptDir 'Performance\Thresholds.json' }
if ($FullShell -and $Scenario -ne 'PERF-020') { throw '-FullShell requires -Scenario PERF-020' }
if ($MeasureSeconds -gt 0 -and $MeasureSeconds -lt 6) { throw 'Use at least six seconds for a complete view cycle.' }

$gitCmdDir = "C:\Program Files\Git\cmd"
if (Test-Path (Join-Path $gitCmdDir "git.exe")) {
    $env:Path = "$gitCmdDir;$env:Path"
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
        $editor = Join-Path $candidate "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
        if (Test-Path $editor) { return (Resolve-Path $candidate).Path }
    }
    throw "UE 5.8 editor not found. Set UE_5_8_ROOT or pass -EngineRoot. Tried: $($candidates -join ', ')"
}

$EngineRoot = Resolve-EngineRoot -Requested $EngineRoot
$EditorCmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"

if ($BuildFirst) {
    $buildScript = Join-Path $RepoRoot "Scripts\Build\Build.ps1"
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $buildScript `
        -ProjectFile $ProjectFile -EngineRoot $EngineRoot -Target CosmFoundryEditor -Configuration Development -UseUBA
    if ($LASTEXITCODE -ne 0) {
        Write-Host "Build failed; performance tests not started." -ForegroundColor Red
        exit $LASTEXITCODE
    }
}

$scenarioDir = Join-Path $RepoRoot "Scripts\Test\Performance\Scenarios"
$allScenarios = Get-ChildItem -LiteralPath $scenarioDir -Filter "*.json" | Sort-Object Name
$matrix = @()
if ($Scenario -eq "smoke") {
    $matrix = @("PERF-002-n100", "PERF-003", "PERF-007-dynamic")
    $selected = @($allScenarios | Where-Object { $matrix -contains $_.BaseName -or ($matrix -like "$($_.BaseName)-*") })
}
elseif ($Scenario -eq "special") {
    $ids = @(12..21 | ForEach-Object { 'PERF-{0:D3}' -f $_ })
    $selected = @($allScenarios | Where-Object { $_.BaseName -in $ids })
    if ($selected.Count -ne $ids.Count) {
        throw "Incomplete special matrix. Missing: $(($ids | Where-Object { $_ -notin $selected.BaseName }) -join ', ')"
    }
    # The legacy background-swarm benchmark already publishes PERF-014.
    $matrix = @($ids | ForEach-Object { if ($_ -eq 'PERF-014') { 'PERF-014-entry' } else { $_ } })
}
elseif ($Scenario -eq "all") {
    $selected = $allScenarios
}
else {
    $requested = $Scenario
    if (Test-Path -LiteralPath $requested) {
        $selected = @(Get-Item -LiteralPath $requested)
    }
    else {
        $selected = @($allScenarios | Where-Object {
            $_.BaseName -ieq $requested -or $_.Name -ieq $requested
        })
    }
}
if (-not $selected -or $selected.Count -eq 0) {
    throw "No performance scenario matched '$Scenario'. Available: $((Get-ChildItem $scenarioDir -Filter *.json).BaseName -join ', ')"
}

if ($Baseline -and $CandidateBaseline -and [IO.Path]::GetFullPath($Baseline) -eq [IO.Path]::GetFullPath($CandidateBaseline)) {
    throw "Candidate must not overwrite the comparison baseline"
}
$gitCommit = ""
$gitBranch = ""
try {
    $gitCommit = (& git -C $projectRoot rev-parse HEAD 2>$null)
    $gitBranch = (& git -C $projectRoot rev-parse --abbrev-ref HEAD 2>$null)
}
catch {
    # Metadata stays empty rather than guessed.
}

$Stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$LogDir = Join-Path $projectRoot "Saved\Logs"
$ReportRoot = Join-Path $projectRoot "Saved\TestReports\Performance\Automation"
New-Item -ItemType Directory -Force -Path $LogDir, $ReportRoot | Out-Null

$results = @()
$summaryPaths = @()
$failed = $false

function Get-VariantList($Config) {
    $variants = @($Config.variants)
    if (-not $variants -or $variants.Count -eq 0) {
        return @([PSCustomObject]@{ id = ""; arguments = @(); measure_seconds = $null })
    }
    return $variants
}

foreach ($file in $selected) {
    $config = Get-Content -LiteralPath $file.FullName -Raw | ConvertFrom-Json
    if (-not $config.scenario_id -or -not $config.test) {
        throw "Scenario $($file.Name) is missing scenario_id or test."
    }
    $clockMode = if ($config.clock_mode) { [string]$config.clock_mode } else { "realtime" }
    $frameCap = if ($config.frame_cap) { [int]$config.frame_cap } else { 0 }
    if ($clockMode -eq "fixed" -and $frameCap -le 0) { $frameCap = 60 }
    if ($clockMode -notin @("realtime", "fixed")) {
        throw "Scenario $($file.Name): clock_mode must be realtime or fixed."
    }

    $runIterations = $Iterations
    if ($runIterations -le 0) {
        $runIterations = if ($config.iterations) { [int]$config.iterations } else { 1 }
    }
    $runIterations = [Math]::Max(1, $runIterations)
    $seed = if ($config.seed) { [int]$config.seed } else { 0 }

    foreach ($variant in (Get-VariantList $config)) {
        $variantId = if ($variant.id) { [string]$variant.id } else { "" }
        $scenarioId = if ($variantId) {
            "$($config.scenario_id)-$variantId"
        } else {
            [string]$config.scenario_id
        }
        if ($FullShell) {
            $scenarioId += '-full'
        }
        if ($matrix.Count -and $scenarioId -notin $matrix) { continue }
        $measure = if ($variant.measure_seconds) {
            [double]$variant.measure_seconds
        } elseif ($config.measure_seconds) {
            [double]$config.measure_seconds
        } else {
            3.0
        }
        if ($MeasureSeconds -gt 0 -and $config.rendered) { $measure = $MeasureSeconds }
        $measureText = $measure.ToString("0.###", [Globalization.CultureInfo]::InvariantCulture)
        $variantArgs = @($config.arguments) + @($variant.arguments)

        for ($i = 1; $i -le $runIterations; ++$i) {
            $runStamp = Get-Date -Format "yyyyMMdd-HHmmss"
            $label = "$scenarioId-$runStamp-$i"
            $logPath = Join-Path $LogDir "Perf-$label.log"
            $consolePath = Join-Path $LogDir "Perf-$label.console.log"
            $automationReport = Join-Path $ReportRoot $label
            New-Item -ItemType Directory -Force -Path $automationReport | Out-Null

            $setupCommands = if ($FullShell) { "cosm.Planet.ShellLOD 0, " } else { "" }
            $editorArgs = @(
                $ProjectFile,
                "-CosmStream",
                "-game",
                "-unattended",
                "-nop4",
                "-NoSound",
                "-NoSplash",
                "-ForceLogFlush",
                "-abslog=$logPath",
                "-ExecCmds=$($setupCommands)Automation RunTests $($config.test); Quit",
                "-TestExit=Automation Test Queue Empty",
                "-ReportExportPath=$automationReport",
                "-CosmIsolatedPerf",
                "-CosmPerfScenario=$scenarioId",
                "-CosmPerfMeasureSeconds=$measureText",
                "-CosmPerfSeed=$seed",
                "-CosmPerfClockMode=$clockMode",
                "-CosmPerfFrameCap=$frameCap"
            )
            # UE parses the next switch as the value of an empty key in exported worktrees.
            if ($gitCommit) { $editorArgs += "-CosmPerfGitCommit=$gitCommit" }
            if ($gitBranch) { $editorArgs += "-CosmPerfGitBranch=$gitBranch" }
            if ($config.rendered) {
                $warmup = ([double]$config.warmup_seconds).ToString("0.###", [Globalization.CultureInfo]::InvariantCulture)
                $editorArgs += "-CosmPerfWarmupSeconds=$warmup"
            }
            if (-not $NoNullRHI -and !$config.rendered) {
                $editorArgs += "-nullrhi"
            }
            if ($clockMode -eq "fixed") {
                $editorArgs += @("-Deterministic", "-FPS=$frameCap")
            }
            foreach ($extra in $variantArgs) {
                if ($extra -and !($NoNullRHI -and $extra -eq "-nullrhi")) { $editorArgs += $extra }
            }

            Write-Host ""
            Write-Host "=== $scenarioId iteration $i/$runIterations ===" -ForegroundColor Cyan
            Write-Host "  Test  : $($config.test)"
            Write-Host "  Clock : $clockMode (FPS=$frameCap)"
            Write-Host "  Log   : $logPath"

            $runStart = Get-Date
            & (Join-Path $PSScriptRoot "StartTestMonitors.ps1") -SavedDir (Join-Path (Split-Path $ProjectFile -Parent) "Saved")
            & $EditorCmd @editorArgs 2>&1 | Tee-Object -FilePath $consolePath
            $exitCode = $LASTEXITCODE

            $completed = $false
            if (Test-Path -LiteralPath $logPath) {
                $completed = [bool](Select-String -LiteralPath $logPath -Pattern "TEST COMPLETE\. EXIT CODE: 0" -Quiet)
            }

            $summary = $null
            $summaryPath = $null
            $runId = ""
            $result = "UNKNOWN"
            $dropped = 0
            $scenarioReportDir = Join-Path $projectRoot "Saved\TestReports\Performance\$scenarioId"
            if (Test-Path -LiteralPath $scenarioReportDir) {
                $latest = Get-ChildItem -LiteralPath $scenarioReportDir -Directory |
                    Sort-Object LastWriteTime -Descending | Select-Object -First 1
                if ($latest -and (Test-Path (Join-Path $latest.FullName "Summary.json"))) {
                    $candidate = Join-Path $latest.FullName "Summary.json"
                    if ((Get-Item -LiteralPath $candidate).LastWriteTime -ge $runStart) {
                        $summaryPath = $candidate
                        $summary = Get-Content -LiteralPath $summaryPath -Raw | ConvertFrom-Json
                        $runId = $summary.run_id
                        $result = $summary.result
                        $dropped = $summary.dropped_samples
                    }
                }
            }

            $live = $completed -and [bool](Select-String -LiteralPath $logPath -Pattern 'CosmMonitor: first telemetry write saved=1 moved=1' -Quiet)
            $aero = $completed -and [bool](Select-String -LiteralPath $logPath -Pattern 'AeroRecorder: vessel geometry' -Quiet)
            $passed = ($exitCode -eq 0 -and $completed -and $dropped -eq 0 -and ($result -eq "PASS" -or $result -eq "WARNING"))

            if ($config.rendered -and $passed -and (!$live -or (!$aero -and $config.scenario_id -match '^PERF-01[2-6]$'))) {
                Write-Host "Required monitor stream missing for $scenarioId (live=$live aero=$aero)" -ForegroundColor Red
                $passed = $false
            }
            if ($config.rendered -and $passed -and ($summary.resolution_x -ne 1920 -or $summary.resolution_y -ne 1080)) {
                Write-Host "Invalid measurement viewport $($summary.resolution_x)x$($summary.resolution_y), expected 1920x1080" -ForegroundColor Red
                $passed = $false
            }
            if ($passed -and (Select-String -LiteralPath $logPath -Pattern 'Failed to compile Material|LogAutomationController: Error:' -Quiet)) {
                Write-Host "Invalid measurement with shader fallback or test error" -ForegroundColor Red
                $passed = $false
            }
            if ($passed -and ($summary.scenario_id -ne $scenarioId -or !$summary.measured_frames)) {
                Write-Host "Wrong scenario or empty measurement in $summaryPath" -ForegroundColor Red
                $passed = $false
            }
            if (!$passed) { $failed = $true } else { $summaryPaths += $summaryPath }
            $results += [PSCustomObject]@{
                Scenario = $scenarioId
                BaseScenario = $config.scenario_id
                FullShell = $FullShell.IsPresent
                Variant = $variantId
                Iteration = $i
                RunId = $runId
                Result = $result
                DroppedSamples = $dropped
                ExitCode = $exitCode
                TestCompleted = $completed
                LiveTelemetry = $live
                AeroRecording = $aero
                Passed = $passed
                Width = $summary.resolution_x
                Height = $summary.resolution_y
                Frames = $summary.measured_frames
                WallP95ms = $summary.metrics.'cosm.live.wall_ms'.p95
                WallP99ms = $summary.metrics.'cosm.live.wall_ms'.p99
                CpuGameP95ms = $summary.metrics.'cosm.engine.frame.game_thread_ms'.p95
                CpuRenderP95ms = $summary.metrics.'cosm.engine.frame.render_thread_ms'.p95
                GpuP95ms = $summary.metrics.'cosm.engine.frame.gpu_frame_ms'.p95
                DrawCallsP95 = $summary.metrics.'cosm.render.draw_p95'.last
                PrimitivesP95 = $summary.metrics.'cosm.render.primitive_p95'.last
                PeakProcessMiB = $summary.metrics.'cosm.engine.memory.current_mb'.max
                PeakTextureMiB = $summary.metrics.'cosm.render.texture_memory_mb'.max
                ClockMode = $clockMode
                FrameCap = $frameCap
                Summary = $summaryPath
                Log = $logPath
            }

            if (-not $passed) {
                Write-Host "FAILED: $scenarioId iteration $i (exit=$exitCode, completed=$completed, result=$result)" -ForegroundColor Red
                if (Test-Path -LiteralPath $logPath) {
                    Get-Content -LiteralPath $logPath -Tail 25 | ForEach-Object { Write-Host $_ -ForegroundColor DarkGray }
                }
            }
            else {
                Write-Host "PASS: $runId ($result)" -ForegroundColor Green
            }
        }
    }
}

$csvPath = Join-Path $ReportRoot "Runner-$Stamp.csv"
$results | Export-Csv -NoTypeInformation -Path $csvPath
Write-Host ""
Write-Host "Performance runner summary: $csvPath"
$results | Format-Table -AutoSize

if (!$results.Count -or ($matrix.Count -and @($matrix | Where-Object { $_ -notin $results.Scenario }).Count)) {
    throw "Incomplete performance matrix: $Scenario"
}
if ($CandidateBaseline -and !$failed) {
    $argsForBaseline = @{
        Output = $CandidateBaseline
        ReportsRoot = Split-Path $ReportRoot -Parent
        SummaryPaths = $summaryPaths
        Runs = [Math]::Max(1,$Iterations)
        Thresholds = $Thresholds
    }
    & (Join-Path $ScriptDir "NewPerformanceBaseline.ps1") @argsForBaseline
}
if ($Baseline -and -not $NoCompare) {
    if (!$summaryPaths.Count) { throw "No fresh results to compare" }
    $compareScript = Join-Path $ScriptDir "ComparePerformance.ps1"
    if (-not (Test-Path -LiteralPath $compareScript)) {
        throw "Baseline requested but ComparePerformance.ps1 is missing."
    }
    $compareArgs = @{
        Baseline = $Baseline
        SummaryPaths = $summaryPaths
        FailOnWarning = $FailOnWarning
    }
    if ($Thresholds) { $compareArgs.Thresholds = $Thresholds }
    $compareResult = & $compareScript @compareArgs
    if ($env:GITHUB_STEP_SUMMARY) {
        "### Performance comparison" | Out-File $env:GITHUB_STEP_SUMMARY -Encoding utf8 -Append
        "Failures $($compareResult.FailCount) / warnings $($compareResult.WarningCount)" | Out-File $env:GITHUB_STEP_SUMMARY -Encoding utf8 -Append
        $report = Get-Content -LiteralPath $compareResult.Output -Raw | ConvertFrom-Json
        foreach ($row in @($report.results | Where-Object Status -ne 'PASS' | Select-Object -First 30)) {
            "- $($row.Status) $($row.Scenario) $($row.Metric) $($row.DeltaPercent)% $($row.Detail)" | Out-File $env:GITHUB_STEP_SUMMARY -Encoding utf8 -Append
        }
    }
    if ($compareResult.WarningCount -gt 0) { Write-Warning "Performance warnings: $($compareResult.WarningCount)" }
    if ($compareResult -and $compareResult.Passed -eq $false) {
        $failed = $true
    }
}

if ($failed) {
    exit 1
}
exit 0