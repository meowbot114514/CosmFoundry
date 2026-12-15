$ErrorActionPreference = 'Stop'
$root = Join-Path $PSScriptRoot ("..\..\Saved\GateChecks\" + [guid]::NewGuid().ToString('N'))
$baseline = Join-Path $root "approved.json"
function Write-GateSample([string]$Id, [double]$Ms, [string]$Rhi='D3D12', [string]$Result='PASS') {
    $folder = Join-Path $root "PERF-TEST\$Id"
    New-Item -Path $folder -ItemType Directory -Force | Out-Null
    $path = Join-Path $folder 'Summary.json'
    @{
        scenario_id='PERF-TEST'; result=$Result; rhi=$Rhi; cpu_name='CPU'; clock_mode='fixed'
        metrics=@{'test_ms'=@{mean=$Ms; p95=$Ms; last=$Ms; unit='ms'}}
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
Write-Host 'Performance gate tests passed.'
