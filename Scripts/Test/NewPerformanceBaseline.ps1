[CmdletBinding()]
param(
    [string]$ReportsRoot,
    [Parameter(Mandatory = $true)]
    [string]$Output,
    [string[]]$SummaryPaths,
    [ValidateRange(1,1000)][int]$Runs = 3,
    [string]$Scenario = "all",
    [string]$Thresholds
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path
if (-not $ReportsRoot) {
    $ReportsRoot = Join-Path $RepoRoot "Saved\TestReports\Performance"
}
$ReportsRoot = (Resolve-Path -LiteralPath $ReportsRoot).Path

function Get-JsonValue($Object, [string]$Name) {
    if (-not $Object) { return $null }
    $Property = $Object.PSObject.Properties[$Name]
    if ($Property) { return $Property.Value }
    return $null
}

function Get-MetricDirection([string]$Name, $MetricConfig) {
    if ($MetricConfig -and $MetricConfig.direction) { return [string]$MetricConfig.direction }
    if ($Name -match '(_ms|_mb|_s|_bytes)$') { return "lower" }
    return "neutral"
}

if (!$Thresholds) { $Thresholds = Join-Path $ScriptDir 'Performance\Thresholds.json' }
$thresholdData = Get-Content -LiteralPath $Thresholds -Raw | ConvertFrom-Json

$selection = @{}
foreach ($item in $SummaryPaths) { $selection[(Resolve-Path -LiteralPath $item).Path] = $true }
$scenarioDirs = Get-ChildItem -LiteralPath $ReportsRoot -Directory | Where-Object {
    $_.Name -ne "Automation" -and $_.Name -ne "Comparison"
}
if ($Scenario -ne "all") {
    $scenarioDirs = @($scenarioDirs | Where-Object { $_.Name -ieq $Scenario })
}
if (-not $scenarioDirs) {
    throw "No scenario report directories found under $ReportsRoot."
}

function Get-RunMedian($Values) {
    $sorted = @($Values | Sort-Object)
    $mid = [int][Math]::Floor($sorted.Count / 2)
    if ($sorted.Count % 2) { return $sorted[$mid] }
    return ($sorted[$mid-1] + $sorted[$mid]) / 2.0
}
$scenarios = [ordered]@{}
$firstMetadata = $null

foreach ($dir in $scenarioDirs) {
    $runDirs = Get-ChildItem -LiteralPath $dir.FullName -Directory |
        Where-Object {
            $path = Join-Path $_.FullName "Summary.json"
            (Test-Path -LiteralPath $path) -and (!$selection.Count -or $selection.ContainsKey($path))
        } |
        Sort-Object LastWriteTime -Descending |
        Select-Object -First $Runs
    if (-not $runDirs) { continue }

    $summaries = @()
    foreach ($runDir in $runDirs) {
        $run = Get-Content -LiteralPath (Join-Path $runDir.FullName "Summary.json") -Raw | ConvertFrom-Json
        if ($run.result -ne "PASS" -or $run.dropped_samples -gt 0 -or $run.scenario_id -ne $dir.Name -or !$run.metrics) {
            throw "Unusable baseline input: $($runDir.FullName)"
        }
        foreach ($key in @("cpu_name","gpu_name","platform","rhi","engine_version","build_configuration","resolution_x","resolution_y","clock_mode","frame_cap","git_commit","measure_seconds","warmup_seconds","seed")) {
            if ($summaries.Count -and $summaries[0].$key -ne $run.$key) { throw "Mixed $key for $($dir.Name)" }
        }
        $summaries += $run
    }
    if ($summaries.Count -eq 0) { continue }
    if (-not $firstMetadata) { $firstMetadata = $summaries[0] }

    $metricNames = @()
    foreach ($summary in $summaries) {
        $metricNames += $summary.metrics.PSObject.Properties.Name
    }
    $metricNames = $metricNames | Sort-Object -Unique

    $metrics = [ordered]@{}
    foreach ($metricName in $metricNames) {
        $metricConfig = $null
        if ($thresholdData -and $thresholdData.metrics) {
            $metricConfig = Get-JsonValue $thresholdData.metrics $metricName
        }
        $direction = Get-MetricDirection $metricName $metricConfig
        if ($direction -eq "neutral") { continue }

        $p95s = @()
        $peaks = @()
        $p99s = @()
        $means = @()
        $lasts = @()
        $units = @()
        $types = @()
        $categories = @()
        foreach ($summary in $summaries) {
            $metric = Get-JsonValue $summary.metrics $metricName
            if (-not $metric) { continue }
            $p95s += [double]$metric.p95
            if ($null -ne $metric.max) { $peaks += [double]$metric.max }
            if ($null -ne $metric.p99) { $p99s += [double]$metric.p99 }
            $means += [double]$metric.mean
            $lasts += [double]$metric.last
            $units += [string]$metric.unit
            $types += [string]$metric.type
            $categories += [string]$metric.category
        }
        if ($p95s.Count -eq 0) { continue }
        $medianP95 = Get-RunMedian $p95s
        $medianMean = Get-RunMedian $means
        $medianLast = Get-RunMedian $lasts
        $metrics[$metricName] = [ordered]@{
            direction = $direction
            unit = if ($units.Count) { $units[0] } else { "" }
            type = if ($types.Count) { $types[0] } else { "" }
            category = if ($categories.Count) { $categories[0] } else { "" }
            samples = $p95s.Count
            mean = $medianMean
            p95 = $medianP95
            p99 = if ($p99s.Count) { Get-RunMedian $p99s } else { $null }
            max = if ($peaks.Count) { Get-RunMedian $peaks } else { $null }
            last = $medianLast
        }
    }

    $scenarios[$dir.Name] = [ordered]@{
        machine = ($summaries[0] | Select-Object cpu_name,gpu_name,platform,rhi,engine_version,build_configuration,resolution_x,resolution_y)
        result = [string]$summaries[0].result
        runs = $summaries.Count
        clock_mode = [string]$summaries[0].clock_mode
        frame_cap = $summaries[0].frame_cap
        measure_seconds = $summaries[0].measure_seconds
        warmup_seconds = $summaries[0].warmup_seconds
        seed = $summaries[0].seed
        metrics = $metrics
    }
}

if (!$scenarios.Count) { throw "No valid scenarios to baseline" }
$machine = [ordered]@{
    cpu_name = if ($firstMetadata) { [string]$firstMetadata.cpu_name } else { "" }
    platform = if ($firstMetadata) { [string]$firstMetadata.platform } else { "" }
    rhi = if ($firstMetadata) { [string]$firstMetadata.rhi } else { "" }
    resolution_x = if ($firstMetadata) { [int]$firstMetadata.resolution_x } else { 0 }
    resolution_y = if ($firstMetadata) { [int]$firstMetadata.resolution_y } else { 0 }
    engine_version = if ($firstMetadata) { [string]$firstMetadata.engine_version } else { "" }
    build_configuration = if ($firstMetadata) { [string]$firstMetadata.build_configuration } else { "" }
}

$baseline = [ordered]@{
    schema_version = 1
    baseline_id = "baseline-" + (Get-Date -Format "yyyyMMdd-HHmmss")
    created_utc = (Get-Date).ToUniversalTime().ToString("o")
    # Old exports without Git metadata could absorb the following UE option.
    git_commit = if ($firstMetadata.git_commit -notlike '-CosmPerf*') { [string]$firstMetadata.git_commit } else { "" }
    runs_per_scenario = $Runs
    machine = $machine
    scenarios = $scenarios
}

$outputDir = Split-Path -Parent $Output
if ($outputDir) { New-Item -ItemType Directory -Force -Path $outputDir | Out-Null }
$baseline | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $Output -Encoding UTF8
Write-Host "Baseline written: $Output" -ForegroundColor Green
Write-Host ("Scenarios: {0}; metrics in first scenario: {1}" -f $scenarios.Count,
    $(if ($scenarios.Count -gt 0) { $scenarios[0].metrics.Count } else { 0 }))