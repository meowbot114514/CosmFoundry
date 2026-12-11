# Performance Test Runner

`Scripts/Test/RunPerformanceTests.ps1` runs the scenario JSON files in
`Scripts/Test/Performance/Scenarios/`.

```powershell
# All scenarios
.\Scripts\Test\RunPerformanceTests.ps1

# One scenario, three iterations
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario PERF-000 -Iterations 3

# Build first, then run
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario PERF-007 -BuildFirst
```

Each scenario declares:

| Field | Meaning |
|---|---|
| `scenario_id` | Stable report/scenario ID (`PERF-000`, `PERF-007`, ...) |
| `name` | Human-readable name |
| `test` | Unreal automation test to run |
| `clock_mode` | `realtime` (uncapped) or `fixed` (`-Deterministic -FPS=frame_cap`) |
| `frame_cap` | FPS cap used by `fixed`; 0/omitted means uncapped |
| `mode` | `Counters` / `Trace` (currently the tests start `Counters`) |
| `measure_seconds` | Passed as `-CosmPerfMeasureSeconds=` |
| `iterations` | Default iteration count |
| `seed` | Passed as `-CosmPerfSeed=` |
| `arguments` | Extra editor arguments (e.g. `-nullrhi`) |

A scenario can declare `variants` for a ladder:

```json
"variants": [
  { "id": "n1",  "arguments": [ "-CosmPerfVesselCount=1" ] },
  { "id": "n10", "arguments": [ "-CosmPerfVesselCount=10" ] }
]
```

Each variant runs as its own scenario ID (for example `PERF-002-n10`) and
produces its own report, so the comparator can track each step independently.

The runner passes Git commit/branch and scenario/seed/clock/time overrides to
the editor. The C++ test writes the actual report under:

```text
Saved/TestReports/Performance/<scenario_id>/<run_id>/
```

The runner also writes its own summary CSV under:

```text
Saved/TestReports/Performance/Automation/Runner-<timestamp>.csv
```

Exit code is non-zero if any run fails, does not print
`TEST COMPLETE. EXIT CODE: 0`, or produces a report whose result is not
`PASS`/`WARNING`.

> - `PERF-000`: 3 s baseline run in the normal Entry world.
> - `PERF-002` covers 1, 10, 50, 100, 500 and 10,000 data-oriented rail records.
> - `PERF-003`: 1x/10x/100x/1000x/100000x warp sweep on a rails vessel.
> - `PERF-004`: 1/10/50 real manual vessels at 20 km.
> - `PERF-005`: 120/240/480 m/s Dustmoon SOI entry.
> - `PERF-006`: full auto-transfer to Dustmoon capture.
> - `PERF-007`: dynamic PQS plus fixed LOD 4/6 at 10 km.
> - `PERF-008`: dynamic PQS descent from 100/50/10 km.
> - `PERF-009`: 10/50/200 origin-rebase teleports.
> - `PERF-010`: radar colony buildings and build-manager tick.
> - `PERF-011`: 60 s world soak.
>
> `PERF-001 PackagedFrameBaseline` remains the existing
> `RunPackagedChecks.ps1` path (600 frames, 120 warmup, median/P95) and is not
> replaced by these smoke scenarios.

## Baseline / comparison

```powershell
# Capture a local baseline from the latest three runs of every scenario.
.\Scripts\Test\NewPerformanceBaseline.ps1 -Scenario all -Runs 3 `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json `
  -Output .\Tests\PerformanceBaselines\local.json

# Run and compare immediately.
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario PERF-003 `
  -Baseline .\Tests\PerformanceBaselines\local.json `
  -Thresholds .\Scripts\Test\Performance\Thresholds.json

# Compare existing reports.
.\Scripts\Test\ComparePerformance.ps1 `
  -Baseline .\Tests\PerformanceBaselines\local.json `
  -Current .\Saved\TestReports\Performance
```

Comparison uses P95 by default, reads per-metric direction/thresholds from
`Thresholds.json`, and reports `Passed=False` with fail/warning counts.
`RunPerformanceTests.ps1 -Baseline ...` turns that into a non-zero runner exit
code; standalone `ComparePerformance.ps1` writes `Compare-*.json` for tooling.
