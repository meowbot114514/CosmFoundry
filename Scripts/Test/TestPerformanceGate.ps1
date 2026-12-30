$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'StartTestMonitors.ps1')
$root = Join-Path $PSScriptRoot ("..\..\Saved\GateChecks\" + [guid]::NewGuid().ToString('N'))
$baseline = Join-Path $root "approved.json"
function Write-GateSample([string]$Id, [double]$Ms, [string]$Rhi='D3D12', [string]$Result='PASS',
    [int]$Cap=60, [int]$Draws=100, [int]$Peak=256, [int]$Drops=0) {
    $folder = Join-Path $root "PERF-TEST\$Id"
    New-Item -Path $folder -ItemType Directory -Force | Out-Null
    $path = Join-Path $folder 'Summary.json'
    @{
        scenario_id='PERF-TEST'; result=$Result; rhi=$Rhi; cpu_name='CPU'; clock_mode='fixed'
        frame_cap=$Cap; seed=1; measure_seconds=7; warmup_seconds=2; dropped_samples=$Drops
        metrics=@{
            'test_ms'=@{mean=$Ms; p95=$Ms; last=$Ms; unit='ms'}
            'cosm.render.draw_p95'=@{p95=100; last=$Draws; unit='count'}
            'cosm.engine.memory.current_mb'=@{p95=128; last=128; max=$Peak; unit='MiB'}
        }
    } | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $path -Encoding utf8
    return $path
}
$a = Write-GateSample a 8
$b = Write-GateSample b 12
$old = Write-GateSample unselected 1000
& "$PSScriptRoot\NewPerformanceBaseline.ps1" -ReportsRoot $root -Output $baseline -Runs 2 -SummaryPaths @($a,$b)
$data = Get-Content -LiteralPath $baseline -Raw | ConvertFrom-Json
if ($data.scenarios.'PERF-TEST'.metrics.test_ms.p95 -ne 10) { throw "Incorrect median or stale input" }
function Test-GateSample([string]$Path,[bool]$Expected,[bool]$Mismatch=$false,[switch]$Strict) {
    $report = & "$PSScriptRoot\ComparePerformance.ps1" -Baseline $baseline -Current $Path -FailOnWarning:$Strict -Output "$root\compare.json"
    if ($report.Passed -ne $Expected -or $report.MachineMismatch -ne $Mismatch) { throw "Unexpected gate result for $Path" }
}
Test-GateSample (Write-GateSample same 10) $true
Test-GateSample (Write-GateSample slower 15) $false
Test-GateSample (Write-GateSample warning 11) $false -Strict
Test-GateSample (Write-GateSample foreign 50 Vulkan) $true $true
Test-GateSample (Write-GateSample broken 10 Vulkan FAIL) $false $true
Test-GateSample (Write-GateSample cap 10 -Cap 30) $true $true
Test-GateSample (Write-GateSample draws 10 -Draws 150) $false
Test-GateSample (Write-GateSample peak 10 -Peak 512) $false
$dropped = Write-GateSample overflow 10 -Drops 1
Test-GateSample $dropped $false -Strict
$refused = $false
try {
    & "$PSScriptRoot\NewPerformanceBaseline.ps1" -ReportsRoot $root -Output "$root\invalid.json" -Runs 1 -SummaryPaths @($dropped)
} catch {
    if ($_.Exception.Message -notlike 'Unusable baseline input:*') { throw }
    $refused = $true
}
if (!$refused) { throw 'Dropped samples must not enter the baseline' }
Write-Host 'Performance gate tests passed.'
