# Performance Baselines

Baselines are machine-specific. Generate one on the same machine, build
configuration, RHI and resolution used for comparison:

```powershell
.\Scripts\Test\NewPerformanceBaseline.ps1 `
  -Scenario all -Runs 3 `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json `
  -Output .\Tests\PerformanceBaselines\local.json
```

Then compare a run:

```powershell
.\Scripts\Test\RunPerformanceTests.ps1 `
  -Scenario PERF-003 `
  -Baseline .\Tests\PerformanceBaselines\local.json `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json
```

Or compare existing reports directly:

```powershell
.\Scripts\Test\ComparePerformance.ps1 `
  -Baseline .\Tests\PerformanceBaselines\local.json `
  -Current .\Saved\TestReports\Performance
```

Do not treat a baseline captured on another CPU/RHI as a hard gate; the
comparator reports a machine mismatch as WARNING. Use the same `clock_mode`
and frame cap for baseline and current runs.