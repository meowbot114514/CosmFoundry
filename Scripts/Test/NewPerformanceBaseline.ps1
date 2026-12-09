[CmdletBinding()]
param(
    [string]$ReportsRoot,
    [Parameter(Mandatory = $true)]
    [string]$Output,
    [int]$Runs = 3,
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

$thresholdData = $null
if ($Thresholds -and (Test-Path -LiteralPath $Thresholds)) {
    $thresholdData = Get-Content -LiteralPath $Thresholds -Raw | ConvertFrom-Json
}

$scenarioDirs = Get-ChildItem -LiteralPath $ReportsRoot -Directory | Where-Object {
    $_.Name -ne "Automation" -and $_.Name -ne "Comparison"
}
if ($Scenario -ne "all") {
    $scenarioDirs = @($scenarioDirs | Where-Object { $_.Name -ieq $Scenario })
}
if (-not $scenarioDirs) {
    throw "No scenario report directories found under $ReportsRoot."
}

$scenarios = [ordered]@{}
$firstMetadata = $null

foreach ($dir in $scenarioDirs) {
    $runDirs = Get-ChildItem -LiteralPath $dir.FullName -Directory |
        Where-Object { Test-Path (Join-Path $_.FullName "Summary.json") } |
        Sort-Object LastWriteTime -Descending |
        Select-Object -First $Runs
    if (-not $runDirs) { continue }

    $summaries = @()
    foreach ($runDir in $runDirs) {
        $summaries += Get-Content -LiteralPath (Join-Path $runDir.FullName "Summary.json") -Raw | ConvertFrom-Json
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
        $means = @()
        $lasts = @()
        $units = @()
        $types = @()
        $categories = @()
        foreach ($summary in $summaries) {
            $metric = Get-JsonValue $summary.metrics $metricName
            if (-not $metric) { continue }
            $p95s += [double]$metric.p95
            $means += [double]$metric.mean
            $lasts += [double]$metric.last
            $units += [string]$metric.unit
            $types += [string]$metric.type
            $categories += [string]$metric.category
        }
        if ($p95s.Count -eq 0) { continue }
        $medianP95 = ($p95s | Sort-Object)[[Math]::Floor($p95s.Count / 2)]
        $medianMean = ($means | Sort-Object)[[Math]::Floor($means.Count / 2)]
        $medianLast = ($lasts | Sort-Object)[[Math]::Floor($lasts.Count / 2)]
        $metrics[$metricName] = [ordered]@{
            direction = $direction
            unit = if ($units.Count) { $units[0] } else { "" }
            type = if ($types.Count) { $types[0] } else { "" }
            category = if ($categories.Count) { $categories[0] } else { "" }
            samples = $p95s.Count
            mean = $medianMean
            p95 = $medianP95
            last = $medianLast
        }
    }

    $scenarios[$dir.Name] = [ordered]@{
        result = [string]$summaries[0].result
        runs = $summaries.Count
        clock_mode = [string]$summaries[0].clock_mode
        metrics = $metrics
    }
}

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
    git_commit = if ($firstMetadata) { [string]$firstMetadata.git_commit } else { "" }
    runs_per_scenario = $Runs
    machine = $machine
    scenarios = $scenarios
}

$outputDir = Split-Path -Parent $Output
if ($outputDir) { New-Item -ItemType Directory -Force -Path $outputDir | Out-Null }
$baseline | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $Output -Encoding UTF8
Write-Host "Baseline written: $Output" -ForegroundColor Green
Write-Host ("Scenarios: {0}; metrics in first scenario: {1}" -f $scenarios.Count,
    $(if ($scenarios.Count -gt 0) { $scenarios.Values[0].metrics.Count } else { 0 }))