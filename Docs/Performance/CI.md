# Performance CI

> 交接上下文、未完成项与复现命令见 [HANDOFF.md](HANDOFF.md)。

## P9 工作流

推送到 main 或性能分支并命中路径过滤时，运行 smoke 三场景。定时任务运行 all，手动运行可选 smoke、all 或 PERF 编号。桌面测试、比较器测试、监测与性能 API 测试也在工作流内。多个性能作业串行执行。

要启用跨运行门禁，手动传入已批准的工作流 run ID 到 baseline，或给仓库变量 PERF_BASELINE_RUN 设置该 ID。工作流从该次运行下载 performance-baseline 制品。留空时只做绝对断言并告警。需要在制品过期前更新引用。候选结果独立上传，工作流不会自动批准自己的结果。若夜间要比较完整矩阵，应选择同机 all 运行的制品。

实际本地命令与基线规则见 [Runner 说明](../../Scripts/Test/Performance/README.md)。以下云端记录属于旧版本。

## Historical run

| 项 | 值 |
|---|---|
| Workflow | `Performance Smoke` (`.github/workflows/performance.yml`) |
| Run | [48301322485](https://github.com/meowbot114514/CosmFoundry/actions/runs/48301322485) |
| Commit | `6ffa0cd1549e5d9f6fd361f3ff82f3379dd454c1` |
| Runner | self-hosted Windows, labels `self-hosted`, `Windows`, `ue5` |
| Result | **success** |
| Scenario | `PERF-003`（1/10/100/1000/100000× TimeWarp） |
| Artifact | `performance-reports`（156 KB） |

Steps:

```text
Verify engine             success   UE 5.8 auto-detected
Build editor              success
Performance API tests     success   4/4
Performance scenarios     success   PERF-003
Upload reports and logs   success
```

Artifact contents:

```text
Saved/Logs/Perf-PERF-003-<stamp>-1.log
Saved/TestReports/Performance/Automation/Runner-<stamp>.csv
Saved/TestReports/Performance/PERF-003/<run_id>/{Summary,Metadata,Assertions}.json
Saved/TestReports/Performance/PERF-003/<run_id>/{Metrics,MetricSummary}.csv
```

## How to rerun

```powershell
# workflow_dispatch, or push to the feature branch
.\Scripts\Test\RunPerformanceTests.ps1 -Scenario PERF-003
```

The workflow accepts `scenario` and optional `baseline` inputs. It uses
Windows PowerShell on the runner, auto-detects UE 5.8 from `UE_5_8_ROOT` or
the standard `E:\UE\UE_5.8` / `C:\UE\UE_5.8` / `D:\UE\UE_5.8` paths, and
uploads logs/reports even when a step fails.

## 双监控与渲染专项

自托管 Windows runner 需要登录到可见的交互桌面，并能显示 Aero Monitor 与 Flight Monitor 诊断窗口。每次启动测试前由脚本检查两个实时窗口，无法显示时中止。服务会话需要改为交互会话后再运行。

推送默认执行 `smoke`，定时任务选择 `all`，其中包含 PERF-012 至 PERF-021。手动工作流可以指定 `special` 只跑这十项。运行机须支持真实 RHI 与 1920×1080 离屏渲染。检查 Runner CSV 中的 `LiveTelemetry`、`AeroRecording`、分辨率和丢样数。本页既有流水线运行记录早于本次扩展，新的专项数据来自[本地验证](SPECIAL_SCENARIOS.md)。

## Runner note

The registered `CosmFoundry-UE58-User` VM runner was offline. Starting
`CosmFoundry-UE58` failed in VirtualBox hardening with
`Error -104 in supR3HardenedWinReSpawn` / `Error relaunching VirtualBox VM process: 5`,
so the run used an ephemeral self-hosted runner on the host with the same
`ue5` label and `UE_5_8_ROOT=E:\UE\UE_5.8`.

Windows PowerShell execution policy on that host was temporarily set to
`CurrentUser=Bypass` for the run, then restored to `RemoteSigned`. The
successful run above used Bypass; re-running under `RemoteSigned` was not
repeated. `RemoteSigned` should allow the locally checked-out scripts, but
that needs confirmation on the next run. `pwsh` is not installed on this
host, so the workflow deliberately uses `shell: powershell`.

## Known gaps

1. The packaged 600-frame baseline is still external (`RunPackagedChecks.ps1`).
2. The updated smoke and nightly jobs still need a hosted workflow run on the UE runner.
3. Threshold calibration is local, not multi-machine.
4. The VM runner needs the VirtualBox hardening issue fixed before it can be
   used again.