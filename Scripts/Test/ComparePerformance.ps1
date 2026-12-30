[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$Baseline,
    [string]$Current,
    [string[]]$SummaryPaths,
    [string]$Thresholds,
    [string]$Output,
    [switch]$FailOnWarning
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path

function Get-JsonValue($Object, [string]$Name) {
    if (-not $Object) { return $null }
    $Property = $Object.PSObject.Properties[$Name]
    if ($Property) { return $Property.Value }
    return $null
}

function Get-MetricDirection([string]$Name, $MetricConfig) {
    if ($MetricConfig -and $MetricConfig.direction) {
        return [string]$MetricConfig.direction
    }
    if ($Name -match '(_ms|_mb|_s|_bytes)$') { return "lower" }
    if ($Name -match '(_ratio|_percent|_count)$') { return "neutral" }
    return "neutral"
}

function Get-MetricAggregate($MetricConfig) {
    if ($MetricConfig -and $MetricConfig.aggregate) {
        return [string]$MetricConfig.aggregate
    }
    return "p95"
}

function Get-Numeric($Object, [string]$Name) {
    $Value = Get-JsonValue $Object $Name
    if ($null -eq $Value) { return $null }
    return [double]$Value
}

$baselineData = Get-Content -LiteralPath $Baseline -Raw | ConvertFrom-Json
if (-not $baselineData.scenarios) {
    throw "Baseline has no scenarios: $Baseline"
}

if (!$Thresholds) { $Thresholds = Join-Path $ScriptDir 'Performance\Thresholds.json' }
$thresholdData = Get-Content -LiteralPath $Thresholds -Raw | ConvertFrom-Json

$defaults = [PSCustomObject]@{
    warning_relative = 0.05
    fail_relative = 0.15
    aggregate = "p95"
}
if ($thresholdData -and $thresholdData.defaults) {
    $defaults = $thresholdData.defaults
}

$resolvedSummaries = @()
if ($SummaryPaths -and $SummaryPaths.Count -gt 0) {
    foreach ($path in $SummaryPaths) {
        if ($path -and (Test-Path -LiteralPath $path)) {
            $resolvedSummaries += (Resolve-Path -LiteralPath $path).Path
        }
    }
}
elseif ($Current) {
    $currentPath = (Resolve-Path -LiteralPath $Current).Path
    if (Test-Path -LiteralPath $currentPath -PathType Leaf) {
        $resolvedSummaries += $currentPath
    }
    else {
        $summaries = Get-ChildItem -LiteralPath $currentPath -Recurse -Filter "Summary.json" -File |
            Sort-Object LastWriteTime -Descending
        $latestByScenario = @{}
        foreach ($summary in $summaries) {
            $data = Get-Content -LiteralPath $summary.FullName -Raw | ConvertFrom-Json
            $sid = [string]$data.scenario_id
            if (-not $latestByScenario.ContainsKey($sid)) {
                $latestByScenario[$sid] = $summary.FullName
            }
        }
        $resolvedSummaries += $latestByScenario.Values
    }
}
if ($resolvedSummaries.Count -eq 0) {
    throw "No Summary.json found for comparison."
}

$comparison = [System.Collections.Generic.List[object]]::new()
$failCount = 0
$warningCount = 0
$machineMismatch = $false

foreach ($summaryPath in $resolvedSummaries) {
    $currentData = Get-Content -LiteralPath $summaryPath -Raw | ConvertFrom-Json
    $scenarioId = [string]$currentData.scenario_id
    $baselineScenario = Get-JsonValue $baselineData.scenarios $scenarioId
    if (-not $baselineScenario) {
        $missingStatus = "WARNING"
        if ($currentData.result -eq "FAIL") { $failCount++; $missingStatus="FAIL" } else { $warningCount++ }
        $comparison.Add([PSCustomObject]@{
            Scenario = $scenarioId
            Metric = "(scenario)"
            Base = $null
            Current = $null
            DeltaPercent = $null
            Status = $missingStatus
            Detail = "No baseline for this scenario."
        })
        continue
    }

    if ($currentData.result -eq "FAIL") {
        $failCount++
        $comparison.Add([PSCustomObject]@{
            Scenario = $scenarioId
            Metric = "(result)"
            Base = $baselineScenario.result
            Current = $currentData.result
            DeltaPercent = $null
            Status = "FAIL"
            Detail = "Current run result is FAIL."
        })
    }
    elseif ($currentData.result -eq "WARNING") {
        $warningCount++
        $comparison.Add([PSCustomObject]@{
            Scenario = $scenarioId
            Metric = "(result)"
            Base = $baselineScenario.result
            Current = $currentData.result
            DeltaPercent = $null
            Status = "WARNING"
            Detail = "Current run result is WARNING."
        })
    }

    $baseMachine = if ($baselineScenario.machine) { $baselineScenario.machine } else { $baselineData.machine }
    $mismatch = @()
    foreach ($key in @("cpu_name","gpu_name","platform","rhi","engine_version","build_configuration","resolution_x","resolution_y")) {
        if ($baseMachine.$key -and $baseMachine.$key -ne $currentData.$key) { $mismatch += $key }
    }
    if ($baselineScenario.clock_mode -and $baselineScenario.clock_mode -ne $currentData.clock_mode) { $mismatch += "clock_mode" }
    foreach ($key in 'frame_cap','seed','measure_seconds','warmup_seconds') {
        if ($null -ne $baselineScenario.$key -and $baselineScenario.$key -ne $currentData.$key) { $mismatch += $key }
    }
    if ($mismatch.Count) {
        $machineMismatch = $true
        $warningCount++
        $comparison.Add([PSCustomObject]@{
            Scenario = $scenarioId
            Metric = "(environment)"
            Status = "WARNING"
            Detail = "Incompatible environment, skipped timings: $($mismatch -join ', ')"
        })
    }

    if ([int]$currentData.dropped_samples -gt 0) {
        $warningCount++
        $comparison.Add([PSCustomObject]@{
            Scenario = $scenarioId
            Metric = "(dropped_samples)"
            Base = 0
            Current = $currentData.dropped_samples
            DeltaPercent = $null
            Status = "WARNING"
            Detail = "Current run dropped performance samples."
        })
    }

    if ($mismatch.Count) { continue }
    $baseMetrics = $baselineScenario.metrics
    if (-not $baseMetrics) { continue }
    foreach ($baseMetricProp in $baseMetrics.PSObject.Properties) {
        $metricName = $baseMetricProp.Name
        $baseMetric = $baseMetricProp.Value
        $metricConfig = $null
        if ($thresholdData -and $thresholdData.metrics) {
            $metricConfig = Get-JsonValue $thresholdData.metrics $metricName
        }
        $direction = Get-MetricDirection $metricName $metricConfig
        if ($direction -eq "neutral") { continue }

        $aggregate = Get-MetricAggregate $metricConfig
        $baseValue = Get-Numeric $baseMetric $aggregate
        if ($null -eq $baseValue -or $baseValue -eq 0.0) {
            continue
        }
        $minAbsolute = if ($metricConfig -and $null -ne $metricConfig.min_absolute) {
            [double]$metricConfig.min_absolute
        } elseif ($metricName -match '_ms$') {
            0.01
        } else {
            0.0
        }
        if ($baseValue -lt $minAbsolute) {
            continue
        }

        $currentMetric = Get-JsonValue $currentData.metrics $metricName
        if (-not $currentMetric) {
            $warningCount++
            $comparison.Add([PSCustomObject]@{
                Scenario = $scenarioId
                Metric = $metricName
                Base = $baseValue
                Current = $null
                DeltaPercent = $null
                Status = "WARNING"
                Detail = "Metric missing from current report."
            })
            continue
        }
        $currentValue = Get-Numeric $currentMetric $aggregate
        if ($null -eq $currentValue) {
            $warningCount++
            $comparison.Add([PSCustomObject]@{
                Scenario = $scenarioId
                Metric = $metricName
                Base = $baseValue
                Current = $null
                DeltaPercent = $null
                Status = "WARNING"
                Detail = "Current metric has no $aggregate value."
            })
            continue
        }

        $relative = ($currentValue - $baseValue) / [Math]::Abs($baseValue)
        $regression = if ($direction -eq "higher") { -$relative } else { $relative }
        $warningRelative = if ($metricConfig -and $null -ne $metricConfig.warning_relative) {
            [double]$metricConfig.warning_relative
        } else {
            [double]$defaults.warning_relative
        }
        $failRelative = if ($metricConfig -and $null -ne $metricConfig.fail_relative) {
            [double]$metricConfig.fail_relative
        } else {
            [double]$defaults.fail_relative
        }

        $status = "PASS"
        $detail = "$direction is better; $aggregate compared"
        if ($regression -ge $failRelative) {
            $status = "FAIL"
            $failCount++
        }
        elseif ($regression -ge $warningRelative) {
            $status = "WARNING"
            $warningCount++
        }

        $comparison.Add([PSCustomObject]@{
            Scenario = $scenarioId
            Metric = $metricName
            Base = [Math]::Round($baseValue, 6)
            Current = [Math]::Round($currentValue, 6)
            DeltaPercent = [Math]::Round($relative * 100.0, 2)
            Status = $status
            Detail = $detail
        })
    }
}

if ($comparison.Count -eq 0) {
    throw "No comparable metrics found."
}

$comparison | Format-Table -AutoSize | Out-Host

$outputPath = $Output
if (-not $outputPath) {
    $outDir = Join-Path $RepoRoot "Saved\TestReports\Performance\Comparison"
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $outputPath = Join-Path $outDir ("Compare-" + (Get-Date -Format "yyyyMMdd-HHmmss") + ".json")
}
else {
    $outDir = Split-Path -Parent $outputPath
    if ($outDir) { New-Item -ItemType Directory -Force -Path $outDir | Out-Null }
}
$report = [PSCustomObject]@{
    schema_version = 1
    baseline = (Resolve-Path -LiteralPath $Baseline).Path
    generated_utc = (Get-Date).ToUniversalTime().ToString("o")
    machine_mismatch = $machineMismatch
    fail_count = $failCount
    warning_count = $warningCount
    results = $comparison
}
$report | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $outputPath -Encoding UTF8
Write-Host ""
Write-Host "Comparison report: $outputPath" -ForegroundColor Cyan
Write-Host "FAIL=$failCount WARNING=$warningCount" -ForegroundColor $(if ($failCount -gt 0) { "Red" } elseif ($warningCount -gt 0) { "Yellow" } else { "Green" })

$passed = ($failCount -eq 0)
if ($FailOnWarning -and $warningCount -gt 0) { $passed = $false }
return [PSCustomObject]@{
    Passed = $passed
    FailCount = $failCount
    WarningCount = $warningCount
    MachineMismatch = $machineMismatch
    Output = $outputPath
}