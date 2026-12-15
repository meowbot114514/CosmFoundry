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

## P9 复测与批准

```powershell
.\Scripts\Test\TestPerformanceGate.ps1
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario smoke -Iterations 3 -CandidateBaseline Saved\Candidate\smoke.json -Thresholds Scripts\Test\Performance\Thresholds.json
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario smoke -Baseline Saved\Candidate\smoke.json -Thresholds Scripts\Test\Performance\Thresholds.json
```

smoke 包括轨道飞行器 100 艘、时间加速和动态 PQS。all 运行所有场景文件及各自变体。性能进程使用 -CosmIsolatedPerf 忽略独立窗口心跳。-NoNullRHI 会同时过滤场景 JSON 中的 -nullrhi。

候选基线只收本次 Runner 生成的报告，拒绝失败、告警、丢样或同场景混用不同环境的输入。多次运行按中位数汇总。CI 默认单次采样，正式校准建议至少三次。不要将基线与候选路径设为同一文件。

比较器检查每场景 CPU、GPU、RHI、分辨率、引擎版本、构建配置和时钟模式。环境不一致时跳过耗时比较并告警，场景自身失败仍阻断。缺失基线或指标产生警告，-FailOnWarning 将警告升级为非零退出。工作流上传对比报告，并向 GitHub Step Summary 写入最多 30 项异常。运行编号和批准流程见 [CI 说明](../../../Docs/Performance/CI.md)。
