[CmdletBinding()]
param(
    [string]$Scenario = "all",
    [int]$Iterations = 0,
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [string]$ProjectFile,
    [switch]$BuildFirst,
    [switch]$NoNullRHI,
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
    $gitCommit = (& git -C $RepoRoot rev-parse HEAD 2>$null)
    $gitBranch = (& git -C $RepoRoot rev-parse --abbrev-ref HEAD 2>$null)
}
catch {
    # Metadata stays empty rather than guessed.
}

$Stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$LogDir = Join-Path $RepoRoot "Saved\Logs"
$ReportRoot = Join-Path $RepoRoot "Saved\TestReports\Performance\Automation"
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
        if ($matrix.Count -and $scenarioId -notin $matrix) { continue }
        $measure = if ($variant.measure_seconds) {
            [double]$variant.measure_seconds
        } elseif ($config.measure_seconds) {
            [double]$config.measure_seconds
        } else {
            3.0
        }
        $measureText = $measure.ToString("0.###", [Globalization.CultureInfo]::InvariantCulture)
        $variantArgs = @($config.arguments) + @($variant.arguments)

        for ($i = 1; $i -le $runIterations; ++$i) {
            $runStamp = Get-Date -Format "yyyyMMdd-HHmmss"
            $label = "$scenarioId-$runStamp-$i"
            $logPath = Join-Path $LogDir "Perf-$label.log"
            $consolePath = Join-Path $LogDir "Perf-$label.console.log"
            $automationReport = Join-Path $ReportRoot $label
            New-Item -ItemType Directory -Force -Path $automationReport | Out-Null

            $editorArgs = @(
                $ProjectFile,
                "-game",
                "-unattended",
                "-nop4",
                "-NoSound",
                "-NoSplash",
                "-ForceLogFlush",
                "-abslog=$logPath",
                "-ExecCmds=Automation RunTests $($config.test); Quit",
                "-TestExit=Automation Test Queue Empty",
                "-ReportExportPath=$automationReport",
                "-CosmIsolatedPerf",
                "-CosmPerfScenario=$scenarioId",
                "-CosmPerfMeasureSeconds=$measureText",
                "-CosmPerfSeed=$seed",
                "-CosmPerfClockMode=$clockMode",
                "-CosmPerfFrameCap=$frameCap",
                "-CosmPerfGitCommit=$gitCommit",
                "-CosmPerfGitBranch=$gitBranch"
            )
            if (-not $NoNullRHI) {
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
            & $EditorCmd @editorArgs 2>&1 | Tee-Object -FilePath $consolePath
            $exitCode = $LASTEXITCODE

            $completed = $false
            if (Test-Path -LiteralPath $logPath) {
                $completed = [bool](Select-String -LiteralPath $logPath -Pattern "TEST COMPLETE\. EXIT CODE: 0" -Quiet)
            }

            $summaryPath = $null
            $runId = ""
            $result = "UNKNOWN"
            $dropped = 0
            $scenarioReportDir = Join-Path $RepoRoot "Saved\TestReports\Performance\$scenarioId"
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

            $passed = ($exitCode -eq 0 -and $completed -and ($result -eq "PASS" -or $result -eq "WARNING"))
            if (-not $passed) { $failed = $true }
            if ($summaryPath) { $summaryPaths += $summaryPath }

            $results += [PSCustomObject]@{
                Scenario = $scenarioId
                BaseScenario = $config.scenario_id
                Variant = $variantId
                Iteration = $i
                RunId = $runId
                Result = $result
                DroppedSamples = $dropped
                ExitCode = $exitCode
                TestCompleted = $completed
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